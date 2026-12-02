/* U-05 (RF-09, RF-10): configuration round trip, rejection of bad files, the
 * "configured" flag, and the factory-reset wipe (database with its WAL files,
 * site Wi-Fi, configuration and flag), all in a throwaway directory.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "apisens/config.h"
#include "minitest.h"

static char dir[] = "/tmp/apisens_u05_XXXXXX";

static void path(char *out, size_t n, const char *name)
{
	snprintf(out, n, "%s/%s", dir, name);
}

static void write_file(const char *p, const char *text)
{
	FILE *f = fopen(p, "w");

	if (f) {
		fputs(text, f);
		fclose(f);
	}
}

static bool exists(const char *p)
{
	struct stat st;

	return stat(p, &st) == 0;
}

TEST(defaults_are_valid)
{
	struct ap_config c;

	ap_config_defaults(&c);
	CHECK_EQ_INT(ap_config_check(&c), 0);
	CHECK_EQ_INT(c.poll_s, 5);
	CHECK_EQ_INT(c.timeout_limit, 3);
}

TEST(save_and_load_round_trip)
{
	char p[256], t[256];
	struct ap_config a, b;
	int bad = -1;

	path(p, sizeof(p), "apisens.conf");
	path(t, sizeof(t), "apisens.conf.tmp");
	ap_config_defaults(&a);
	snprintf(a.apiary, sizeof(a.apiary), "Apiario La Vega");
	snprintf(a.hive, sizeof(a.hive), "Colmena 7");
	a.temp_max_c = 37.25;
	a.weight_rate_kg = 0.8;
	a.poll_s = 10;
	CHECK_EQ_INT(ap_config_save(p, &a), 0);
	CHECK(!exists(t)); /* temporary file renamed away */
	ap_config_defaults(&b);
	CHECK_EQ_INT(ap_config_load(p, &b, &bad), 0);
	CHECK_EQ_INT(bad, 0);
	CHECK_STR(b.apiary, "Apiario La Vega");
	CHECK_STR(b.hive, "Colmena 7");
	CHECK_NEAR(b.temp_max_c, 37.25, 0);
	CHECK_NEAR(b.weight_rate_kg, 0.8, 0);
	CHECK_EQ_INT(b.poll_s, 10);
}

TEST(partial_file_keeps_defaults_and_comments)
{
	char p[256];
	struct ap_config c;
	int bad;

	path(p, sizeof(p), "partial.conf");
	write_file(p, "# just one change\n\n   hive =  Colmena Norte  \n");
	CHECK_EQ_INT(ap_config_load(p, &c, &bad), 0);
	CHECK_STR(c.hive, "Colmena Norte"); /* trimmed */
	CHECK_STR(c.apiary, "Apiario");      /* default */
	CHECK_NEAR(c.temp_max_c, 38.0, 0);
}

TEST(bad_files_are_rejected_with_line)
{
	char p[256];
	struct ap_config c;
	int bad;

	path(p, sizeof(p), "bad.conf");
	ap_config_defaults(&c);
	snprintf(c.hive, sizeof(c.hive), "sin cambios");

	write_file(p, "hive = A\ntemp_max = 40\n"); /* typo in the key */
	CHECK_EQ_INT(ap_config_load(p, &c, &bad), -2);
	CHECK_EQ_INT(bad, 2);
	CHECK_STR(c.hive, "sin cambios"); /* caller's config untouched */

	write_file(p, "temp_max_c = caliente\n");
	CHECK_EQ_INT(ap_config_load(p, &c, &bad), -2);
	CHECK_EQ_INT(bad, 1);

	write_file(p, "poll_s = -5\n");
	CHECK_EQ_INT(ap_config_load(p, &c, &bad), -2);

	write_file(p, "solo texto sin igual\n");
	CHECK_EQ_INT(ap_config_load(p, &c, &bad), -2);

	write_file(p, "temp_min_c = 40\ntemp_max_c = 30\n"); /* each line fine, together not */
	CHECK_EQ_INT(ap_config_load(p, &c, &bad), -2);
	CHECK_EQ_INT(bad, 0);

	write_file(p, "weight_rate_kg = 0\n");
	CHECK_EQ_INT(ap_config_load(p, &c, &bad), -2);

	path(p, sizeof(p), "missing.conf");
	errno = 0;
	CHECK_EQ_INT(ap_config_load(p, &c, &bad), -1);
	CHECK_EQ_INT(errno, ENOENT);
}

TEST(save_refuses_unstorable_values)
{
	char p[256];
	struct ap_config c;

	path(p, sizeof(p), "refuse.conf");
	ap_config_defaults(&c);
	snprintf(c.hive, sizeof(c.hive), "dos\nlineas");
	CHECK_EQ_INT(ap_config_save(p, &c), -2);
	snprintf(c.hive, sizeof(c.hive), "con # comentario");
	CHECK_EQ_INT(ap_config_save(p, &c), -2);
	snprintf(c.hive, sizeof(c.hive), "%s", "");
	CHECK_EQ_INT(ap_config_save(p, &c), -2);
	ap_config_defaults(&c);
	c.poll_s = 0;
	CHECK_EQ_INT(ap_config_save(p, &c), -2);
	c.poll_s = 5;
	c.temp_hyst_c = NAN;
	CHECK_EQ_INT(ap_config_save(p, &c), -2);
	CHECK(!exists(p));
}

TEST(node_addresses)
{
	char p[256];
	struct ap_config a, b;
	int bad;

	path(p, sizeof(p), "nodes.conf");
	ap_config_defaults(&a);
	CHECK_STR(a.node_temp, ""); /* no node until the kit is paired */
	snprintf(a.node_temp, sizeof(a.node_temp), "fd6a:f7a3:45ff:3c65:d25d:af48:a054:a798");
	CHECK_EQ_INT(ap_config_save(p, &a), 0);
	CHECK_EQ_INT(ap_config_load(p, &b, &bad), 0);
	CHECK_STR(b.node_temp, "fd6a:f7a3:45ff:3c65:d25d:af48:a054:a798");
	CHECK_STR(b.node_weight, "");   /* empty survives the round trip */

	write_file(p, "node_weight = 10.0.0.1\n"); /* IPv4 is not a Thread address */
	CHECK_EQ_INT(ap_config_load(p, &b, &bad), -2);
	write_file(p, "node_temp = fd6a::zz\n");
	CHECK_EQ_INT(ap_config_load(p, &b, &bad), -2);
	snprintf(a.node_weight, sizeof(a.node_weight), "no-es-ipv6");
	CHECK_EQ_INT(ap_config_save(p, &a), -2);
	unlink(p);
}

TEST(user_file_on_top_of_kit)
{
	char kit[256], user[256];
	struct ap_config c, u;
	int bad;
	FILE *f;
	char text[512] = "";

	path(kit, sizeof(kit), "kit.conf");
	path(user, sizeof(user), "user.conf");
	write_file(kit, "poll_s = 5\nnode_temp = fd6a::1\nhive = Colmena de fabrica\n");
	write_file(user, "hive = Colmena 3\ntemp_max_c = 36.5\n");
	ap_config_defaults(&c);
	CHECK_EQ_INT(ap_config_load(kit, &c, &bad), 0);
	CHECK_EQ_INT(ap_config_load_user(user, &c, &bad), 0);
	CHECK_STR(c.hive, "Colmena 3");        /* user wins */
	CHECK_NEAR(c.temp_max_c, 36.5, 0);
	CHECK_STR(c.node_temp, "fd6a::1");     /* kit part kept */
	CHECK_EQ_INT(c.poll_s, 5);

	write_file(user, "node_temp = fd6a::bad\n"); /* the user can't re-pair nodes */
	u = c;
	CHECK_EQ_INT(ap_config_load_user(user, &u, &bad), -2);
	CHECK_EQ_INT(bad, 1);
	CHECK_STR(u.node_temp, "fd6a::1");

	write_file(user, "temp_min_c = 40\n");   /* min above the kit's max: rejected as a whole */
	CHECK_EQ_INT(ap_config_load_user(user, &u, &bad), -2);

	snprintf(c.apiary, sizeof(c.apiary), "La Vega");
	CHECK_EQ_INT(ap_config_save_user(user, &c), 0);
	f = fopen(user, "r");
	if (f) {
		size_t n = fread(text, 1, sizeof(text) - 1, f);

		text[n] = '\0';
		fclose(f);
	}
	CHECK(strstr(text, "apiary = La Vega") != NULL);
	CHECK(strstr(text, "node_temp") == NULL);   /* only user keys are written */
	CHECK(strstr(text, "poll_s") == NULL);
	unlink(kit);
	unlink(user);
}

TEST(configured_flag)
{
	char f[256];

	path(f, sizeof(f), "configured");
	CHECK(!ap_is_configured(f));
	CHECK_EQ_INT(ap_set_configured(f), 0);
	CHECK(ap_is_configured(f));
	CHECK_EQ_INT(ap_set_configured(f), 0); /* idempotent */
	CHECK(!ap_is_configured(NULL));
	CHECK(!ap_is_configured(dir));         /* a directory is not the flag */
}

TEST(factory_reset_wipes_everything)
{
	char conf[256], db[256], wal[256], shm[256], wifi[256], flag[256], keep[256];
	const char *wipe[7];
	size_t left = 99;

	path(conf, sizeof(conf), "apisens.conf");
	path(db, sizeof(db), "apisens.db");
	path(wal, sizeof(wal), "apisens.db-wal");
	path(shm, sizeof(shm), "apisens.db-shm");
	path(wifi, sizeof(wifi), "wifi-sitio.conf");
	path(flag, sizeof(flag), "configured");
	path(keep, sizeof(keep), "kit-pareado.conf"); /* the kit pairing is NOT user data (ADR-006) */
	write_file(db, "x");
	write_file(wal, "x");
	write_file(shm, "x");
	write_file(keep, "x");
	/* wifi file deliberately missing: reset must not fail because of it */
	CHECK(exists(conf) && exists(flag));

	wipe[0] = conf; wipe[1] = db; wipe[2] = wal; wipe[3] = shm;
	wipe[4] = wifi; wipe[5] = flag; wipe[6] = NULL;
	CHECK_EQ_INT(ap_factory_reset(wipe, 7, &left), 0);
	CHECK_EQ_INT(left, 0);
	CHECK(!exists(conf) && !exists(db) && !exists(wal) && !exists(shm) && !exists(flag));
	CHECK(!ap_is_configured(flag)); /* back to bring-up */
	CHECK(exists(keep));
	CHECK_EQ_INT(ap_factory_reset(wipe, 7, &left), 0); /* twice is fine */

	wipe[0] = dir; /* a directory can't be unlinked: reported, not hidden */
	CHECK_EQ_INT(ap_factory_reset(wipe, 1, &left), -1);
	CHECK_EQ_INT(left, 1);
	unlink(keep);
}

static void cleanup(void)
{
	const char *names[] = { "partial.conf", "bad.conf", "refuse.conf" };
	char p[256];

	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		path(p, sizeof(p), names[i]);
		unlink(p);
	}
	rmdir(dir);
}

int main(void)
{
	int rc;

	if (mkdtemp(dir) == NULL) {
		perror("mkdtemp");
		return 2;
	}
	printf("U-05 config (%s)\n", dir);
	RUN(defaults_are_valid);
	RUN(save_and_load_round_trip);
	RUN(partial_file_keeps_defaults_and_comments);
	RUN(bad_files_are_rejected_with_line);
	RUN(save_refuses_unstorable_values);
	RUN(node_addresses);
	RUN(user_file_on_top_of_kit);
	RUN(configured_flag);
	RUN(factory_reset_wipes_everything);
	rc = MT_REPORT("U-05");
	cleanup();
	return rc;
}
