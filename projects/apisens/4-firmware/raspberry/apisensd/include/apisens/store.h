/* store (RF-06, RF-14): readings and events in SQLite, WAL mode,
 * one transaction per write, synchronous=FULL so a power cut loses at most the
 * write in progress and never corrupts the file. Every row keeps the wall
 * time (ms since 1970), the monotonic time (ms since boot) and the boot_id,
 * so rows stay ordered even if the Pi's clock was wrong at boot (RF-14).
 */
#ifndef APISENS_STORE_H_
#define APISENS_STORE_H_

#include <stddef.h>
#include <stdint.h>

struct ap_store; /* opaque */

#define AP_STORE_TEXT 48

struct ap_reading_row {
	int64_t id;
	char node[AP_STORE_TEXT];  /* e.g. "temp" or the node's ML-EID */
	char kind[16];             /* "temp" | "weight" */
	double value;
	int64_t wall_ms;
	int64_t mono_ms;
	char boot_id[40];
	uint32_t max_age_s;
};

struct ap_event_row {
	int64_t id;
	char node[AP_STORE_TEXT];
	char kind[24];             /* "alert_raised", "alert_cleared", "node_state", ... */
	char detail[128];
	int64_t wall_ms;
	int64_t mono_ms;
	char boot_id[40];
};

/* Opens (creating if needed) and checks the schema. 0 on success. */
int ap_store_open(const char *path, struct ap_store **out);
void ap_store_close(struct ap_store *s);

int ap_store_add_reading(struct ap_store *s, const struct ap_reading_row *r);
int ap_store_add_event(struct ap_store *s, const struct ap_event_row *e);

/* Wall time for a new row: now_ms, or 1 ms after the newest stored row if the
 * clock is behind it (RF-14: new data never dated before old data).
 */
int64_t ap_store_next_wall_ms(struct ap_store *s, int64_t now_ms);

/* The wall clock was corrected (phone or network time): re-date the rows of
 * this boot from their monotonic time, which the correction does not touch:
 * wall = now_wall_ms - (now_mono_ms - mono_ms). Rows of earlier boots stay.
 * Returns the number of rows changed, or -1.
 */
int ap_store_redate_boot(struct ap_store *s, const char *boot_id, int64_t now_wall_ms, int64_t now_mono_ms);

/* Newest readings of one kind (newest first), up to cap; returns how many, or -1 */
int ap_store_last_readings(struct ap_store *s, const char *kind, struct ap_reading_row *out,
			   size_t cap);
int ap_store_last_events(struct ap_store *s, struct ap_event_row *out, size_t cap);

/* Rows in a table ("readings" or "events"), or -1 */
int64_t ap_store_count(struct ap_store *s, const char *table);

/* 0 if a write transaction can start (BEGIN IMMEDIATE, then ROLLBACK): checks
 * the base is writable without adding a row (self-test, F8). -1 otherwise.
 */
int ap_store_check_writable(struct ap_store *s);

/* "wal" when WAL is active (checked by U-06), NULL on error. Static buffer. */
const char *ap_store_journal_mode(struct ap_store *s);

#endif
