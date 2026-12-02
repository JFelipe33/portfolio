#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "apisens/config.h"

void ap_config_defaults(struct ap_config *c)
{
	memset(c, 0, sizeof(*c));
	snprintf(c->apiary, sizeof(c->apiary), "Apiario");
	snprintf(c->hive, sizeof(c->hive), "Colmena 1");
	c->temp_max_c = 38.0;  /* brood nest is kept near 35 °C */
	c->temp_min_c = 10.0;
	c->temp_hyst_c = 0.5;
	c->weight_rate_kg = 0.5;
	c->weight_window_s = 60;
	c->weight_max_kg = 9.0; /* E8: «Exceso de peso», provisional (celda de 10 kg) */
	c->poll_s = 5;
	c->timeout_limit = 3;
}

static char *trim(char *s)
{
	char *e;

	while (isspace((unsigned char)*s)) {
		s++;
	}
	e = s + strlen(s);
	while (e > s && isspace((unsigned char)e[-1])) {
		*--e = '\0';
	}
	return s;
}

static bool text_ok(const char *s)
{
	size_t n = strlen(s);

	return n > 0 && n < AP_CFG_TEXT && strpbrk(s, "\n\r#") == NULL;
}

/* "" (node not installed) or a textual IPv6 address */
static bool addr_ok(const char *s)
{
	struct in6_addr a;

	return s[0] == '\0' || (strlen(s) < 46 && inet_pton(AF_INET6, s, &a) == 1);
}

int ap_config_check(const struct ap_config *c)
{
	if (c == NULL || !text_ok(c->apiary) || !text_ok(c->hive)) {
		return -2;
	}
	if (!isfinite(c->temp_max_c) || !isfinite(c->temp_min_c) || c->temp_min_c >= c->temp_max_c ||
	    !isfinite(c->temp_hyst_c) || c->temp_hyst_c < 0 ||
	    !isfinite(c->weight_rate_kg) || c->weight_rate_kg <= 0 ||
	    !isfinite(c->weight_window_s) || c->weight_window_s <= 0 ||
	    !isfinite(c->weight_max_kg) || c->weight_max_kg <= 0 || c->weight_max_kg > 12 ||
	    c->poll_s < 1 || c->poll_s > 3600 || c->timeout_limit < 1 || c->timeout_limit > 100 ||
	    !addr_ok(c->node_temp) || !addr_ok(c->node_weight)) {
		return -2;
	}
	return 0;
}

static int parse_double(const char *v, double *out)
{
	char *end;
	double d;

	errno = 0;
	d = strtod(v, &end);
	if (end == v || *end != '\0' || errno != 0 || !isfinite(d)) {
		return -1;
	}
	*out = d;
	return 0;
}

static int parse_uint(const char *v, unsigned *out)
{
	char *end;
	unsigned long u;

	if (*v == '-' || *v == '+') {
		return -1;
	}
	errno = 0;
	u = strtoul(v, &end, 10);
	if (end == v || *end != '\0' || errno != 0 || u > 1000000UL) {
		return -1;
	}
	*out = (unsigned)u;
	return 0;
}

static int set_key(struct ap_config *c, const char *k, const char *v)
{
	if (strcmp(k, "apiary") == 0 || strcmp(k, "hive") == 0) {
		char *dst = k[0] == 'a' ? c->apiary : c->hive;

		if (!text_ok(v)) {
			return -1;
		}
		snprintf(dst, AP_CFG_TEXT, "%s", v);
		return 0;
	}
	if (strcmp(k, "temp_max_c") == 0) return parse_double(v, &c->temp_max_c);
	if (strcmp(k, "temp_min_c") == 0) return parse_double(v, &c->temp_min_c);
	if (strcmp(k, "temp_hyst_c") == 0) return parse_double(v, &c->temp_hyst_c);
	if (strcmp(k, "weight_rate_kg") == 0) return parse_double(v, &c->weight_rate_kg);
	if (strcmp(k, "weight_window_s") == 0) return parse_double(v, &c->weight_window_s);
	if (strcmp(k, "weight_max_kg") == 0) return parse_double(v, &c->weight_max_kg);
	if (strcmp(k, "node_temp") == 0 || strcmp(k, "node_weight") == 0) {
		char *dst = k[5] == 't' ? c->node_temp : c->node_weight;

		if (!addr_ok(v)) {
			return -1;
		}
		snprintf(dst, 46, "%s", v);
		return 0;
	}
	if (strcmp(k, "poll_s") == 0) return parse_uint(v, &c->poll_s);
	if (strcmp(k, "timeout_limit") == 0) return parse_uint(v, &c->timeout_limit);
	return -1; /* unknown key */
}

/* Keys the user may change from the web (user.conf); the rest belongs to the kit */
static bool user_key(const char *k)
{
	static const char *const keys[] = { "apiary", "hive", "temp_max_c", "temp_min_c",
					    "temp_hyst_c", "weight_rate_kg", "weight_window_s",
						    "weight_max_kg" };

	for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
		if (strcmp(k, keys[i]) == 0) {
			return true;
		}
	}
	return false;
}

static int load_impl(const char *path, struct ap_config *c, int *bad_line, bool overlay,
		     bool user_only)
{
	char line[256];
	struct ap_config tmp;
	int lineno = 0;
	FILE *f;

	if (bad_line) {
		*bad_line = 0;
	}
	if (path == NULL || c == NULL) {
		errno = EINVAL;
		return -1;
	}
	f = fopen(path, "r");
	if (f == NULL) {
		return -1;
	}
	if (overlay) {
		tmp = *c;
	} else {
		ap_config_defaults(&tmp);
	}
	while (fgets(line, sizeof(line), f) != NULL) {
		char *s, *eq;

		lineno++;
		if (strchr(line, '\n') == NULL && !feof(f)) { /* line too long */
			goto bad;
		}
		s = trim(line);
		if (*s == '\0' || *s == '#') {
			continue;
		}
		eq = strchr(s, '=');
		if (eq == NULL) {
			goto bad;
		}
		*eq = '\0';
		s = trim(s);
		if ((user_only && !user_key(s)) || set_key(&tmp, s, trim(eq + 1)) != 0) {
			goto bad;
		}
	}
	if (ferror(f)) {
		fclose(f);
		return -1;
	}
	fclose(f);
	if (ap_config_check(&tmp) != 0) { /* e.g. min >= max across two lines */
		lineno = 0;
		goto bad_closed;
	}
	*c = tmp; /* only replace the caller's config when the whole file is good */
	return 0;
bad:
	fclose(f);
bad_closed:
	if (bad_line) {
		*bad_line = lineno;
	}
	return -2;
}

int ap_config_load(const char *path, struct ap_config *c, int *bad_line)
{
	return load_impl(path, c, bad_line, false, false);
}

int ap_config_load_user(const char *path, struct ap_config *c, int *bad_line)
{
	return load_impl(path, c, bad_line, true, true);
}

static int save_impl(const char *path, const struct ap_config *c, bool user_only);

int ap_config_save(const char *path, const struct ap_config *c)
{
	return save_impl(path, c, false);
}

int ap_config_save_user(const char *path, const struct ap_config *c)
{
	return save_impl(path, c, true);
}

static int save_impl(const char *path, const struct ap_config *c, bool user_only)
{
	char tmp[4096];
	FILE *f;
	int fd, ok;

	if (path == NULL || ap_config_check(c) != 0) {
		return -2;
	}
	if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp)) {
		errno = ENAMETOOLONG;
		return -1;
	}
	fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	if (fd < 0) {
		return -1;
	}
	f = fdopen(fd, "w");
	if (f == NULL) {
		close(fd);
		unlink(tmp);
		return -1;
	}
	ok = fprintf(f,
		     "# ApiSens %s configuration (written by apisensd)\n"
		     "apiary = %s\nhive = %s\n"
		     "temp_max_c = %.17g\ntemp_min_c = %.17g\ntemp_hyst_c = %.17g\n"
		     "weight_rate_kg = %.17g\nweight_window_s = %.17g\nweight_max_kg = %.17g\n",
		     user_only ? "user" : "kit", c->apiary, c->hive, c->temp_max_c, c->temp_min_c,
		     c->temp_hyst_c, c->weight_rate_kg, c->weight_window_s, c->weight_max_kg) > 0;
	if (ok && !user_only) {
		ok = fprintf(f, "poll_s = %u\ntimeout_limit = %u\nnode_temp = %s\nnode_weight = %s\n",
			     c->poll_s, c->timeout_limit, c->node_temp, c->node_weight) > 0;
	}
	ok = ok && fflush(f) == 0 && fsync(fd) == 0;
	ok = (fclose(f) == 0) && ok;
	if (!ok || rename(tmp, path) != 0) {
		int e = errno;

		unlink(tmp);
		errno = e;
		return -1;
	}
	return 0;
}

bool ap_is_configured(const char *flag_path)
{
	struct stat st;

	return flag_path != NULL && stat(flag_path, &st) == 0 && S_ISREG(st.st_mode);
}

int ap_set_configured(const char *flag_path)
{
	int fd;

	if (flag_path == NULL) {
		errno = EINVAL;
		return -1;
	}
	fd = open(flag_path, O_WRONLY | O_CREAT, 0600);
	if (fd < 0) {
		return -1;
	}
	if (fsync(fd) != 0) {
		close(fd);
		return -1;
	}
	return close(fd);
}

int ap_factory_reset(const char *const *paths, size_t n, size_t *left)
{
	size_t remaining = 0;

	for (size_t i = 0; paths != NULL && i < n; i++) {
		if (paths[i] == NULL) {
			continue;
		}
		if (unlink(paths[i]) != 0 && errno != ENOENT) {
			remaining++;
		}
	}
	if (left) {
		*left = remaining;
	}
	return remaining ? -1 : 0;
}
