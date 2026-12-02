#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sqlite3.h>

#include "apisens/store.h"

#define SCHEMA_VERSION 1

struct ap_store {
	sqlite3 *db;
	sqlite3_stmt *ins_reading, *ins_event, *max_wall;
};

static const char schema[] =
	"CREATE TABLE IF NOT EXISTS meta(key TEXT PRIMARY KEY, value TEXT NOT NULL);"
	"CREATE TABLE IF NOT EXISTS readings("
	"  id INTEGER PRIMARY KEY AUTOINCREMENT,"
	"  node TEXT NOT NULL, kind TEXT NOT NULL, value REAL NOT NULL,"
	"  wall_ms INTEGER NOT NULL, mono_ms INTEGER NOT NULL, boot_id TEXT NOT NULL,"
	"  max_age_s INTEGER NOT NULL);"
	"CREATE INDEX IF NOT EXISTS readings_kind_wall ON readings(kind, wall_ms);"
	"CREATE TABLE IF NOT EXISTS events("
	"  id INTEGER PRIMARY KEY AUTOINCREMENT,"
	"  node TEXT NOT NULL, kind TEXT NOT NULL, detail TEXT NOT NULL,"
	"  wall_ms INTEGER NOT NULL, mono_ms INTEGER NOT NULL, boot_id TEXT NOT NULL);"
	"CREATE INDEX IF NOT EXISTS events_wall ON events(wall_ms);"
	"INSERT OR IGNORE INTO meta(key, value) VALUES('schema_version', '1');";

static int exec(sqlite3 *db, const char *sql)
{
	char *err = NULL;
	int rc = sqlite3_exec(db, sql, NULL, NULL, &err);

	if (rc != SQLITE_OK) {
		fprintf(stderr, "store: %s\n", err ? err : sqlite3_errmsg(db));
		sqlite3_free(err);
		return -1;
	}
	return 0;
}

void ap_store_close(struct ap_store *s)
{
	if (s == NULL) {
		return;
	}
	sqlite3_finalize(s->ins_reading);
	sqlite3_finalize(s->ins_event);
	sqlite3_finalize(s->max_wall);
	sqlite3_close(s->db);
	free(s);
}

static int check_version(sqlite3 *db)
{
	sqlite3_stmt *st;
	int ok = 0;

	if (sqlite3_prepare_v2(db, "SELECT value FROM meta WHERE key='schema_version'", -1, &st,
			       NULL) != SQLITE_OK) {
		return -1;
	}
	if (sqlite3_step(st) == SQLITE_ROW) {
		ok = atoi((const char *)sqlite3_column_text(st, 0)) == SCHEMA_VERSION;
	}
	sqlite3_finalize(st);
	return ok ? 0 : -1;
}

int ap_store_open(const char *path, struct ap_store **out)
{
	struct ap_store *s;

	if (path == NULL || out == NULL) {
		return -1;
	}
	*out = NULL;
	s = calloc(1, sizeof(*s));
	if (s == NULL) {
		return -1;
	}
	if (sqlite3_open_v2(path, &s->db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL) !=
	    SQLITE_OK) {
		fprintf(stderr, "store: %s: %s\n", path, s->db ? sqlite3_errmsg(s->db) : "no memory");
		ap_store_close(s);
		return -1;
	}
	sqlite3_busy_timeout(s->db, 2000);
	if (exec(s->db, "PRAGMA journal_mode=WAL; PRAGMA synchronous=FULL; PRAGMA foreign_keys=ON;") ||
	    exec(s->db, "BEGIN;") || exec(s->db, schema) || exec(s->db, "COMMIT;") ||
	    check_version(s->db) != 0 ||
	    sqlite3_prepare_v2(s->db,
			       "INSERT INTO readings(node,kind,value,wall_ms,mono_ms,boot_id,max_age_s)"
			       " VALUES(?,?,?,?,?,?,?)", -1, &s->ins_reading, NULL) != SQLITE_OK ||
	    sqlite3_prepare_v2(s->db,
			       "INSERT INTO events(node,kind,detail,wall_ms,mono_ms,boot_id)"
			       " VALUES(?,?,?,?,?,?)", -1, &s->ins_event, NULL) != SQLITE_OK ||
	    sqlite3_prepare_v2(s->db,
			       "SELECT max(m) FROM (SELECT max(wall_ms) AS m FROM readings"
			       " UNION ALL SELECT max(wall_ms) FROM events)", -1, &s->max_wall,
			       NULL) != SQLITE_OK) {
		ap_store_close(s);
		return -1;
	}
	*out = s;
	return 0;
}

/* One INSERT in its own transaction; on any failure the transaction rolls back */
static int run_insert(struct ap_store *s, sqlite3_stmt *st)
{
	int rc;

	if (exec(s->db, "BEGIN IMMEDIATE;") != 0) {
		sqlite3_reset(st);
		sqlite3_clear_bindings(st);
		return -1;
	}
	rc = sqlite3_step(st);
	sqlite3_reset(st);
	sqlite3_clear_bindings(st);
	if (rc != SQLITE_DONE) {
		fprintf(stderr, "store: insert: %s\n", sqlite3_errmsg(s->db));
		exec(s->db, "ROLLBACK;");
		return -1;
	}
	return exec(s->db, "COMMIT;");
}

int ap_store_add_reading(struct ap_store *s, const struct ap_reading_row *r)
{
	sqlite3_stmt *st;

	if (s == NULL || r == NULL || r->node[0] == '\0' || r->kind[0] == '\0') {
		return -1;
	}
	st = s->ins_reading;
	sqlite3_bind_text(st, 1, r->node, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(st, 2, r->kind, -1, SQLITE_TRANSIENT);
	sqlite3_bind_double(st, 3, r->value);
	sqlite3_bind_int64(st, 4, r->wall_ms);
	sqlite3_bind_int64(st, 5, r->mono_ms);
	sqlite3_bind_text(st, 6, r->boot_id, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(st, 7, r->max_age_s);
	return run_insert(s, st);
}

int ap_store_add_event(struct ap_store *s, const struct ap_event_row *e)
{
	sqlite3_stmt *st;

	if (s == NULL || e == NULL || e->kind[0] == '\0') {
		return -1;
	}
	st = s->ins_event;
	sqlite3_bind_text(st, 1, e->node, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(st, 2, e->kind, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(st, 3, e->detail, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(st, 4, e->wall_ms);
	sqlite3_bind_int64(st, 5, e->mono_ms);
	sqlite3_bind_text(st, 6, e->boot_id, -1, SQLITE_TRANSIENT);
	return run_insert(s, st);
}

int ap_store_redate_boot(struct ap_store *s, const char *boot_id, int64_t now_wall_ms, int64_t now_mono_ms)
{
	static const char *const sql[] = {
		"UPDATE readings SET wall_ms = ?1 - (?2 - mono_ms) WHERE boot_id = ?3",
		"UPDATE events SET wall_ms = ?1 - (?2 - mono_ms) WHERE boot_id = ?3",
	};
	int changed = 0;

	if (s == NULL || boot_id == NULL || exec(s->db, "BEGIN") != 0) {
		return -1;
	}
	for (size_t i = 0; i < sizeof(sql) / sizeof(sql[0]); i++) {
		sqlite3_stmt *st;

		if (sqlite3_prepare_v2(s->db, sql[i], -1, &st, NULL) != SQLITE_OK) {
			exec(s->db, "ROLLBACK");
			return -1;
		}
		sqlite3_bind_int64(st, 1, now_wall_ms);
		sqlite3_bind_int64(st, 2, now_mono_ms);
		sqlite3_bind_text(st, 3, boot_id, -1, SQLITE_TRANSIENT);
		if (sqlite3_step(st) != SQLITE_DONE) {
			sqlite3_finalize(st);
			exec(s->db, "ROLLBACK");
			return -1;
		}
		changed += sqlite3_changes(s->db);
		sqlite3_finalize(st);
	}
	return exec(s->db, "COMMIT") == 0 ? changed : -1;
}

int64_t ap_store_next_wall_ms(struct ap_store *s, int64_t now_ms)
{
	int64_t newest = 0;
	bool have = false;

	if (s == NULL) {
		return now_ms;
	}
	if (sqlite3_step(s->max_wall) == SQLITE_ROW &&
	    sqlite3_column_type(s->max_wall, 0) != SQLITE_NULL) {
		newest = sqlite3_column_int64(s->max_wall, 0);
		have = true;
	}
	sqlite3_reset(s->max_wall);
	return (have && now_ms <= newest) ? newest + 1 : now_ms;
}

static void copy_text(char *dst, size_t n, const unsigned char *src)
{
	snprintf(dst, n, "%s", src ? (const char *)src : "");
}

int ap_store_last_readings(struct ap_store *s, const char *kind, struct ap_reading_row *out,
			   size_t cap)
{
	sqlite3_stmt *st;
	int n = 0;

	if (s == NULL || kind == NULL || out == NULL ||
	    sqlite3_prepare_v2(s->db,
			       "SELECT id,node,kind,value,wall_ms,mono_ms,boot_id,max_age_s FROM readings"
			       " WHERE kind=? ORDER BY wall_ms DESC, id DESC LIMIT ?", -1, &st,
			       NULL) != SQLITE_OK) {
		return -1;
	}
	sqlite3_bind_text(st, 1, kind, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(st, 2, (sqlite3_int64)cap);
	while ((size_t)n < cap && sqlite3_step(st) == SQLITE_ROW) {
		struct ap_reading_row *r = &out[n++];

		r->id = sqlite3_column_int64(st, 0);
		copy_text(r->node, sizeof(r->node), sqlite3_column_text(st, 1));
		copy_text(r->kind, sizeof(r->kind), sqlite3_column_text(st, 2));
		r->value = sqlite3_column_double(st, 3);
		r->wall_ms = sqlite3_column_int64(st, 4);
		r->mono_ms = sqlite3_column_int64(st, 5);
		copy_text(r->boot_id, sizeof(r->boot_id), sqlite3_column_text(st, 6));
		r->max_age_s = (uint32_t)sqlite3_column_int64(st, 7);
	}
	sqlite3_finalize(st);
	return n;
}

int ap_store_last_events(struct ap_store *s, struct ap_event_row *out, size_t cap)
{
	sqlite3_stmt *st;
	int n = 0;

	if (s == NULL || out == NULL ||
	    sqlite3_prepare_v2(s->db,
			       "SELECT id,node,kind,detail,wall_ms,mono_ms,boot_id FROM events"
			       " ORDER BY wall_ms DESC, id DESC LIMIT ?", -1, &st, NULL) != SQLITE_OK) {
		return -1;
	}
	sqlite3_bind_int64(st, 1, (sqlite3_int64)cap);
	while ((size_t)n < cap && sqlite3_step(st) == SQLITE_ROW) {
		struct ap_event_row *e = &out[n++];

		e->id = sqlite3_column_int64(st, 0);
		copy_text(e->node, sizeof(e->node), sqlite3_column_text(st, 1));
		copy_text(e->kind, sizeof(e->kind), sqlite3_column_text(st, 2));
		copy_text(e->detail, sizeof(e->detail), sqlite3_column_text(st, 3));
		e->wall_ms = sqlite3_column_int64(st, 4);
		e->mono_ms = sqlite3_column_int64(st, 5);
		copy_text(e->boot_id, sizeof(e->boot_id), sqlite3_column_text(st, 6));
	}
	sqlite3_finalize(st);
	return n;
}

int64_t ap_store_count(struct ap_store *s, const char *table)
{
	sqlite3_stmt *st;
	int64_t n = -1;
	const char *sql;

	if (s == NULL || table == NULL) {
		return -1;
	}
	if (strcmp(table, "readings") == 0) {
		sql = "SELECT count(*) FROM readings";
	} else if (strcmp(table, "events") == 0) {
		sql = "SELECT count(*) FROM events";
	} else {
		return -1; /* never paste a name into SQL */
	}
	if (sqlite3_prepare_v2(s->db, sql, -1, &st, NULL) != SQLITE_OK) {
		return -1;
	}
	if (sqlite3_step(st) == SQLITE_ROW) {
		n = sqlite3_column_int64(st, 0);
	}
	sqlite3_finalize(st);
	return n;
}

const char *ap_store_journal_mode(struct ap_store *s)
{
	static char mode[16];
	sqlite3_stmt *st;
	const char *ret = NULL;

	if (s == NULL || sqlite3_prepare_v2(s->db, "PRAGMA journal_mode", -1, &st, NULL) != SQLITE_OK) {
		return NULL;
	}
	if (sqlite3_step(st) == SQLITE_ROW) {
		copy_text(mode, sizeof(mode), sqlite3_column_text(st, 0));
		ret = mode;
	}
	sqlite3_finalize(st);
	return ret;
}

int ap_store_check_writable(struct ap_store *s)
{
	if (s == NULL || exec(s->db, "BEGIN IMMEDIATE;") != 0) {
		return -1;
	}
	return exec(s->db, "ROLLBACK;") == 0 ? 0 : -1;
}
