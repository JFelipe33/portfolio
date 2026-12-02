/* U-06 (RF-06, RF-14): SQLite store — insert, query, WAL mode, data kept
 * after closing and reopening (a restart), and new rows never dated before
 * old ones when the clock is behind (RF-14). Runs in a throwaway directory.
 */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "apisens/store.h"
#include "minitest.h"

static char dir[] = "/tmp/apisens_u06_XXXXXX";
static char db[256];

static struct ap_reading_row reading(const char *kind, double v, int64_t wall, int64_t mono)
{
	struct ap_reading_row r = { 0 };

	snprintf(r.node, sizeof(r.node), "%s", kind);
	snprintf(r.kind, sizeof(r.kind), "%s", kind);
	snprintf(r.boot_id, sizeof(r.boot_id), "boot-a");
	r.value = v;
	r.wall_ms = wall;
	r.mono_ms = mono;
	r.max_age_s = 60;
	return r;
}

TEST(open_creates_schema_in_wal)
{
	struct ap_store *s = NULL;
	const char *mode;

	CHECK_EQ_INT(ap_store_open(db, &s), 0);
	CHECK(s != NULL);
	mode = ap_store_journal_mode(s);
	CHECK(mode != NULL);
	if (mode) {
		CHECK_STR(mode, "wal");
	}
	CHECK_EQ_INT(ap_store_count(s, "readings"), 0);
	CHECK_EQ_INT(ap_store_count(s, "events"), 0);
	CHECK_EQ_INT(ap_store_count(s, "readings; DROP TABLE readings"), -1);
	ap_store_close(s);
}

/* F8 self-test: the write check takes a write lock and leaves no row */
TEST(check_writable_adds_nothing)
{
	struct ap_store *s = NULL;

	CHECK_EQ_INT(ap_store_open(db, &s), 0);
	CHECK_EQ_INT(ap_store_check_writable(s), 0);
	CHECK_EQ_INT(ap_store_check_writable(s), 0); /* the lock was released */
	CHECK_EQ_INT(ap_store_count(s, "events"), 0);
	CHECK_EQ_INT(ap_store_count(s, "readings"), 0);
	CHECK_EQ_INT(ap_store_check_writable(NULL), -1);
	ap_store_close(s);
}

TEST(insert_and_query_newest_first)
{
	struct ap_store *s = NULL;
	struct ap_reading_row out[5];
	struct ap_reading_row a = reading("temp", 23.75, 1000, 10);
	struct ap_reading_row b = reading("temp", 24.00, 2000, 20);
	struct ap_reading_row w = reading("weight", 2.5, 1500, 15);

	CHECK_EQ_INT(ap_store_open(db, &s), 0);
	CHECK_EQ_INT(ap_store_add_reading(s, &a), 0);
	CHECK_EQ_INT(ap_store_add_reading(s, &w), 0);
	CHECK_EQ_INT(ap_store_add_reading(s, &b), 0);
	CHECK_EQ_INT(ap_store_count(s, "readings"), 3);
	CHECK_EQ_INT(ap_store_last_readings(s, "temp", out, 5), 2);
	CHECK_NEAR(out[0].value, 24.00, 0); /* newest first */
	CHECK_NEAR(out[1].value, 23.75, 0);
	CHECK_EQ_INT(out[0].wall_ms, 2000);
	CHECK_STR(out[0].boot_id, "boot-a");
	CHECK_EQ_INT(out[0].max_age_s, 60);
	CHECK_EQ_INT(ap_store_last_readings(s, "weight", out, 1), 1);
	CHECK_NEAR(out[0].value, 2.5, 0);
	CHECK_EQ_INT(ap_store_last_readings(s, "humedad", out, 5), 0);
	ap_store_close(s);
}

TEST(data_survives_reopen)
{
	struct ap_store *s = NULL;
	struct ap_event_row e = { 0 }, out[3];

	CHECK_EQ_INT(ap_store_open(db, &s), 0); /* "restart": same file */
	CHECK_EQ_INT(ap_store_count(s, "readings"), 3);
	snprintf(e.node, sizeof(e.node), "weight");
	snprintf(e.kind, sizeof(e.kind), "alert_raised");
	snprintf(e.detail, sizeof(e.detail), "rate +1.02 kg in 10 s");
	snprintf(e.boot_id, sizeof(e.boot_id), "boot-b");
	e.wall_ms = 3000;
	e.mono_ms = 5;
	CHECK_EQ_INT(ap_store_add_event(s, &e), 0);
	ap_store_close(s);

	CHECK_EQ_INT(ap_store_open(db, &s), 0);
	CHECK_EQ_INT(ap_store_count(s, "events"), 1);
	CHECK_EQ_INT(ap_store_last_events(s, out, 3), 1);
	CHECK_STR(out[0].kind, "alert_raised");
	CHECK_STR(out[0].detail, "rate +1.02 kg in 10 s");
	CHECK_STR(out[0].boot_id, "boot-b");
	ap_store_close(s);
}

TEST(clock_behind_never_dates_new_rows_earlier)
{
	struct ap_store *s = NULL;
	struct ap_reading_row r;
	int64_t t;

	CHECK_EQ_INT(ap_store_open(db, &s), 0);
	/* newest row is the event at 3000 ms; the Pi booted with its clock in 1970 */
	t = ap_store_next_wall_ms(s, 500);
	CHECK_EQ_INT(t, 3001);
	r = reading("temp", 24.1, t, 1);
	CHECK_EQ_INT(ap_store_add_reading(s, &r), 0);
	CHECK_EQ_INT(ap_store_next_wall_ms(s, 500), 3002);
	CHECK_EQ_INT(ap_store_next_wall_ms(s, 9000), 9000); /* clock fixed: used as is */
	ap_store_close(s);
}

/* RF-14: the clock is corrected while running (phone or network time): the rows
 * of this boot get their true time back from the monotonic clock; other boots stay
 */
TEST(redate_this_boot_after_clock_fix)
{
	struct ap_store *s = NULL;
	struct ap_reading_row r, out[16];
	int n;

	CHECK_EQ_INT(ap_store_open(db, &s), 0);
	r = reading("redate", 1.0, 50000, 10000); /* an earlier boot: must not change */
	snprintf(r.boot_id, sizeof(r.boot_id), "boot-old");
	CHECK_EQ_INT(ap_store_add_reading(s, &r), 0);
	/* this boot, clock 9 min behind: rows at mono 20 s and 25 s dated 60000/65000 */
	r = reading("redate", 2.0, 60000, 20000);
	snprintf(r.boot_id, sizeof(r.boot_id), "boot-now");
	CHECK_EQ_INT(ap_store_add_reading(s, &r), 0);
	r = reading("redate", 2.1, 65000, 25000);
	snprintf(r.boot_id, sizeof(r.boot_id), "boot-now");
	CHECK_EQ_INT(ap_store_add_reading(s, &r), 0);
	/* at mono 30 s the true time is 600000 ms */
	CHECK_EQ_INT(ap_store_redate_boot(s, "boot-now", 600000, 30000), 2);
	n = ap_store_last_readings(s, "redate", out, 16);
	CHECK_EQ_INT(n, 3);
	CHECK_EQ_INT(out[0].wall_ms, 595000); /* 600000 - (30000 - 25000) */
	CHECK_EQ_INT(out[1].wall_ms, 590000);
	CHECK_EQ_INT(out[2].wall_ms, 50000);  /* earlier boot untouched */
	CHECK_EQ_INT(ap_store_redate_boot(NULL, "boot-now", 1, 1), -1);
	ap_store_close(s);
}

TEST(rejects_bad_input)
{
	struct ap_store *s = NULL;
	struct ap_reading_row r = reading("temp", 1, 1, 1);

	CHECK_EQ_INT(ap_store_open(NULL, &s), -1);
	CHECK_EQ_INT(ap_store_open("/nonexistent-dir/x.db", &s), -1);
	CHECK(s == NULL);
	CHECK_EQ_INT(ap_store_open(db, &s), 0);
	r.kind[0] = '\0';
	CHECK_EQ_INT(ap_store_add_reading(s, &r), -1);
	CHECK_EQ_INT(ap_store_add_reading(NULL, &r), -1);
	CHECK_EQ_INT(ap_store_count(s, "readings"), 7); /* the 7 of the tests above: nothing half-written */
	ap_store_close(s);
	ap_store_close(NULL);
}

int main(void)
{
	char p[300];
	int rc;

	if (mkdtemp(dir) == NULL) {
		perror("mkdtemp");
		return 2;
	}
	snprintf(db, sizeof(db), "%s/apisens.db", dir);
	printf("U-06 store (%s)\n", db);
	RUN(open_creates_schema_in_wal);
	RUN(check_writable_adds_nothing);
	RUN(insert_and_query_newest_first);
	RUN(data_survives_reopen);
	RUN(clock_behind_never_dates_new_rows_earlier);
	RUN(redate_this_boot_after_clock_fix);
	RUN(rejects_bad_input);
	rc = MT_REPORT("U-06");
	unlink(db);
	snprintf(p, sizeof(p), "%s-wal", db);
	unlink(p);
	snprintf(p, sizeof(p), "%s-shm", db);
	unlink(p);
	rmdir(dir);
	return rc;
}
