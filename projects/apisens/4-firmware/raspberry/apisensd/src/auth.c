#include <ctype.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "apisens/auth.h"

static bool pin_ok(const char *p)
{
	size_t n = strlen(p);

	if (n < 4 || n > 16) {
		return false;
	}
	for (size_t i = 0; i < n; i++) {
		if (!isalnum((unsigned char)p[i])) {
			return false;
		}
	}
	return true;
}

int ap_auth_set_pin(struct ap_auth *a, const char *pin)
{
	memset(a, 0, sizeof(*a));
	if (pin == NULL || !pin_ok(pin)) {
		return -1;
	}
	snprintf(a->pin, sizeof(a->pin), "%s", pin);
	a->enabled = true;
	return 0;
}

int ap_auth_load(struct ap_auth *a, const char *path)
{
	char line[64] = "";
	FILE *f;
	int rc;

	memset(a, 0, sizeof(*a));
	if (path == NULL || (f = fopen(path, "r")) == NULL) {
		return -1;
	}
	if (fgets(line, sizeof(line), f) == NULL) {
		line[0] = '\0';
	}
	fclose(f);
	line[strcspn(line, "\r\n")] = '\0';
	rc = ap_auth_set_pin(a, line);
	memset(line, 0, sizeof(line));
	return rc;
}

/* Same time whatever the position of the first difference */
static bool equal_ct(const char *x, const char *y)
{
	size_t nx = strlen(x), ny = strlen(y);
	unsigned char d = (unsigned char)(nx != ny);

	for (size_t i = 0; i < nx; i++) {
		d |= (unsigned char)(x[i] ^ y[i % (ny ? ny : 1)]);
	}
	return d == 0;
}

static int random_token(char *out)
{
	unsigned char r[AP_AUTH_TOKEN_LEN / 2];
	int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
	ssize_t n;

	if (fd < 0) {
		return -1;
	}
	n = read(fd, r, sizeof(r));
	close(fd);
	if (n != (ssize_t)sizeof(r)) {
		return -1;
	}
	for (size_t i = 0; i < sizeof(r); i++) {
		snprintf(out + 2 * i, 3, "%02x", r[i]);
	}
	return 0;
}

double ap_auth_lock_left(const struct ap_auth *a, double now_s)
{
	return a->locked_until_s > now_s ? a->locked_until_s - now_s : 0;
}

enum ap_auth_result ap_auth_login(struct ap_auth *a, const char *pin, double now_s, char *token)
{
	int slot = 0;

	if (!a->enabled) {
		return AP_AUTH_DISABLED;
	}
	if (ap_auth_lock_left(a, now_s) > 0) {
		return AP_AUTH_LOCKED;
	}
	if (pin == NULL || !equal_ct(pin, a->pin)) {
		if (++a->fails >= AP_AUTH_MAX_FAILS) {
			a->fails = 0;
			a->locked_until_s = now_s + AP_AUTH_LOCK_S;
		}
		return AP_AUTH_WRONG;
	}
	a->fails = 0;
	for (int i = 0; i < AP_AUTH_SESSIONS; i++) { /* a free or expired slot, else the oldest */
		if (a->s[i].expires_s <= now_s) {
			slot = i;
			break;
		}
		if (a->s[i].expires_s < a->s[slot].expires_s) {
			slot = i;
		}
	}
	if (random_token(a->s[slot].token) != 0) {
		a->s[slot].expires_s = 0;
		return AP_AUTH_WRONG;
	}
	a->s[slot].expires_s = now_s + AP_AUTH_TTL_S;
	snprintf(token, AP_AUTH_TOKEN_LEN + 1, "%s", a->s[slot].token);
	return AP_AUTH_OK;
}

bool ap_auth_check(struct ap_auth *a, const char *token, double now_s)
{
	if (!a->enabled || token == NULL || strlen(token) != AP_AUTH_TOKEN_LEN) {
		return false;
	}
	for (int i = 0; i < AP_AUTH_SESSIONS; i++) {
		if (a->s[i].expires_s > now_s && equal_ct(token, a->s[i].token)) {
			return true;
		}
	}
	return false;
}

void ap_auth_logout(struct ap_auth *a, const char *token)
{
	for (int i = 0; token && i < AP_AUTH_SESSIONS; i++) {
		if (a->s[i].expires_s > 0 && strcmp(token, a->s[i].token) == 0) {
			memset(&a->s[i], 0, sizeof(a->s[i]));
		}
	}
}
