/* U-09 (F8, RNF-06): technician PIN. Right PIN gives a token that is accepted
 * until it expires or the technician logs out; wrong PINs don't; 5 wrong in a
 * row lock the login for 60 s; no PIN file closes the area; bad PIN files are
 * refused.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "apisens/auth.h"
#include "minitest.h"

TEST(right_pin_gives_a_session)
{
	struct ap_auth a;
	char t1[AP_AUTH_TOKEN_LEN + 1], t2[AP_AUTH_TOKEN_LEN + 1];

	CHECK_EQ_INT(ap_auth_set_pin(&a, "482913"), 0);
	CHECK(a.enabled);
	CHECK_EQ_INT(ap_auth_login(&a, "482913", 100, t1), AP_AUTH_OK);
	CHECK_EQ_INT((int)strlen(t1), AP_AUTH_TOKEN_LEN);
	CHECK(ap_auth_check(&a, t1, 101));
	CHECK_EQ_INT(ap_auth_login(&a, "482913", 102, t2), AP_AUTH_OK);
	CHECK(strcmp(t1, t2) != 0); /* random, one per login */
	CHECK(ap_auth_check(&a, t1, 103) && ap_auth_check(&a, t2, 103));
	CHECK(!ap_auth_check(&a, t1, 100 + AP_AUTH_TTL_S + 1)); /* expired */
	ap_auth_logout(&a, t2);
	CHECK(!ap_auth_check(&a, t2, 104));
	CHECK(ap_auth_check(&a, t1, 104));
}

TEST(wrong_tokens_and_pins)
{
	struct ap_auth a;
	char t[AP_AUTH_TOKEN_LEN + 1], fake[AP_AUTH_TOKEN_LEN + 1];

	CHECK_EQ_INT(ap_auth_set_pin(&a, "4829"), 0);
	CHECK_EQ_INT(ap_auth_login(&a, "4828", 10, t), AP_AUTH_WRONG);
	CHECK_EQ_INT(ap_auth_login(&a, "48290", 10, t), AP_AUTH_WRONG); /* longer */
	CHECK_EQ_INT(ap_auth_login(&a, "482", 10, t), AP_AUTH_WRONG);   /* prefix */
	CHECK_EQ_INT(ap_auth_login(&a, "", 10, t), AP_AUTH_WRONG);
	CHECK_EQ_INT(ap_auth_login(&a, NULL, 10, t), AP_AUTH_WRONG);
	memset(fake, 'a', AP_AUTH_TOKEN_LEN);
	fake[AP_AUTH_TOKEN_LEN] = '\0';
	CHECK(!ap_auth_check(&a, fake, 10));
	CHECK(!ap_auth_check(&a, "", 10));
	CHECK(!ap_auth_check(&a, NULL, 10));
}

TEST(five_wrong_lock_the_login)
{
	struct ap_auth a;
	char t[AP_AUTH_TOKEN_LEN + 1];

	CHECK_EQ_INT(ap_auth_set_pin(&a, "123456"), 0);
	for (int i = 0; i < AP_AUTH_MAX_FAILS; i++) {
		CHECK_EQ_INT(ap_auth_login(&a, "000000", 50 + i, t), AP_AUTH_WRONG);
	}
	CHECK_EQ_INT(ap_auth_login(&a, "123456", 55, t), AP_AUTH_LOCKED); /* even the right one */
	CHECK(ap_auth_lock_left(&a, 55) > 50);
	CHECK_EQ_INT(ap_auth_login(&a, "123456", 54 + AP_AUTH_LOCK_S + 1, t), AP_AUTH_OK);
	CHECK(ap_auth_lock_left(&a, 54 + AP_AUTH_LOCK_S + 1) == 0);
}

TEST(sessions_are_bounded)
{
	struct ap_auth a;
	char t[AP_AUTH_SESSIONS + 1][AP_AUTH_TOKEN_LEN + 1];

	CHECK_EQ_INT(ap_auth_set_pin(&a, "abcd12"), 0);
	for (int i = 0; i <= AP_AUTH_SESSIONS; i++) {
		CHECK_EQ_INT(ap_auth_login(&a, "abcd12", 10 + i, t[i]), AP_AUTH_OK);
	}
	CHECK(!ap_auth_check(&a, t[0], 20));                /* the oldest was replaced */
	CHECK(ap_auth_check(&a, t[AP_AUTH_SESSIONS], 20));
}

TEST(pin_file)
{
	struct ap_auth a;
	char dir[] = "/tmp/apisens_u09_XXXXXX", path[64];
	char t[AP_AUTH_TOKEN_LEN + 1];
	FILE *f;

	CHECK(mkdtemp(dir) != NULL);
	snprintf(path, sizeof(path), "%s/tech_pin", dir);
	CHECK_EQ_INT(ap_auth_load(&a, path), -1); /* missing: area closed */
	CHECK(!a.enabled);
	CHECK_EQ_INT(ap_auth_login(&a, "1234", 1, t), AP_AUTH_DISABLED);
	f = fopen(path, "w");
	fputs("731904\n", f);
	fclose(f);
	CHECK_EQ_INT(ap_auth_load(&a, path), 0);
	CHECK_EQ_INT(ap_auth_login(&a, "731904", 1, t), AP_AUTH_OK);
	f = fopen(path, "w");
	fputs("12 34\n", f); /* spaces: invalid */
	fclose(f);
	CHECK_EQ_INT(ap_auth_load(&a, path), -1);
	CHECK(!a.enabled);
	CHECK_EQ_INT(ap_auth_set_pin(&a, "123"), -1);                  /* too short */
	CHECK_EQ_INT(ap_auth_set_pin(&a, "12345678901234567"), -1);    /* too long */
	unlink(path);
	rmdir(dir);
}

int main(void)
{
	printf("U-09 auth (PIN de tecnico)\n");
	RUN(right_pin_gives_a_session);
	RUN(wrong_tokens_and_pins);
	RUN(five_wrong_lock_the_login);
	RUN(sessions_are_bounded);
	RUN(pin_file);
	return MT_REPORT("U-09");
}
