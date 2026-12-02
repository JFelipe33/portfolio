/* apisensd: the ApiSens service on the Raspberry Pi (F5-F6).
 * Every poll_s seconds it GETs /env/temp and /env/weight from the nodes over
 * CoAPS (acq), decodes (cbor) and checks (validate) the value, stores it
 * (store), runs the alert rules (rules), records node-state changes and alerts
 * as events, and mirrors each node's alert onto that node's RGB LED with
 * PUT /act/alert. A second thread serves the web page and its JSON
 * API (http, web_api) from the live state below, so the web keeps answering
 * while a node times out. SIGTERM/SIGINT stop it cleanly. Logs go to stdout
 * (journald under systemd).
 *
 *   apisensd [-c config] [-d database] [-k psk_file] [-i identity] [-n cycles]
 *            [-p http_port] [-w web_dir] [-M] [-u user.conf] [-f configured_flag]
 *            [-t technician_pin_file] [-W wifi_key_request_file] [-R reset_request_file]
 * After S-01: -t opens the technician area (no file = closed); -W is where the
 * web leaves a new Wi-Fi key for the root helper ("" = no key change).
 * F8: without the "configured" flag the web opens the bring-up wizard; the
 * wizard's settings go to user.conf (on top of the kit's config) and apply at
 * the next cycle.
 */
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "apisens/acq.h"
#include "apisens/cbor.h"
#include "apisens/config.h"
#include "apisens/http.h"
#include "apisens/notify.h"
#include "apisens/rules.h"
#include "apisens/scale.h"
#include "apisens/store.h"
#include "apisens/validate.h"
#include "apisens/web_api.h"

#define TIMEOUT_MS     4000
#define LED_REFRESH_S  60.0 /* the node's alert expires after 300 s without a refresh */

static volatile sig_atomic_t stop;
/* F10: one line per reading filled the Pi's small journal in ~30 min and
 * pushed out boot and failure messages. Now: events (state changes, alerts,
 * LED, reboots) always, a summary every SUMMARY_S, every reading only with -v.
 */
static bool verbose;
#define SUMMARY_S 600.0

static void on_signal(int sig)
{
	(void)sig;
	stop = 1;
}

struct node {
	const char *kind;      /* "temp" | "weight" */
	const char *path;      /* CoAP path */
	const char *key;       /* CBOR key */
	const char *unit;
	const char *addr;      /* from the config */
	struct ap_range range;
	struct ap_node_health health;
	struct ap_rule rules[AP_LIVE_RULES];
	struct ap_rule_state rstate[AP_LIVE_RULES];
	const char *rule_name[AP_LIVE_RULES];
	int n_rules;
	/* LED mirror of the alert */
	bool led_confirmed;    /* what the node last acknowledged */
	double led_sent_s;     /* monotonic time of the last acknowledged PUT */
	bool led_known;        /* false until the first PUT succeeds */
	/* /sys/health (F7) */
	double health_next_s;
	double last_up_s;
};

#define HEALTH_PERIOD_S 60.0

static char boot_id[40] = "unknown";
static struct ap_live live = { .mu = PTHREAD_MUTEX_INITIALIZER };

static int64_t mono_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int64_t wall_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_REALTIME, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* RF-14 without a battery clock (RTC). At start, the Pi's clock may be behind the
 * data already stored (power cut: systemd restores an old saved time); it is
 * moved up to the newest row, so the error is at most the time it was off.
 * While running, a correction of the clock (phone or network time) re-dates the
 * rows of this boot from the monotonic clock (ap_store_redate_boot).
 */
#define CLOCK_JUMP_MS 2000

static void event(struct ap_store *db, const char *node, const char *kind, const char *detail);

static bool clock_synced(void)
{
	return access("/run/systemd/timesync/synchronized", F_OK) == 0;
}

static void clock_floor(struct ap_store *db)
{
	int64_t now = wall_ms(), newest = ap_store_next_wall_ms(db, now);
	struct timespec ts = { .tv_sec = (time_t)(newest / 1000), .tv_nsec = (long)(newest % 1000) * 1000000 };
	char d[128];

	if (clock_synced() || newest <= now + 1000) {
		return;
	}
	if (clock_settime(CLOCK_REALTIME, &ts) != 0) {
		printf("AVISO reloj %.0f s detras del ultimo dato y sin permiso para ajustarlo\n",
		       (newest - now) / 1000.0);
		return;
	}
	snprintf(d, sizeof(d), "reloj adelantado %.0f s hasta el ultimo dato guardado (sin hora de red)",
		 (newest - now) / 1000.0);
	event(db, "apisensd", "clock", d);
}

static void read_boot_id(void)
{
	FILE *f = fopen("/proc/sys/kernel/random/boot_id", "r");

	if (f) {
		if (fgets(boot_id, sizeof(boot_id), f) != NULL) {
			boot_id[strcspn(boot_id, "\n")] = '\0';
		}
		fclose(f);
	}
}

static void event(struct ap_store *db, const char *node, const char *kind, const char *detail)
{
	struct ap_event_row e = { 0 };

	snprintf(e.node, sizeof(e.node), "%s", node);
	snprintf(e.kind, sizeof(e.kind), "%s", kind);
	snprintf(e.detail, sizeof(e.detail), "%s", detail);
	snprintf(e.boot_id, sizeof(e.boot_id), "%s", boot_id);
	e.mono_ms = mono_ms();
	e.wall_ms = ap_store_next_wall_ms(db, wall_ms());
	if (ap_store_add_event(db, &e) != 0) {
		printf("ERROR no se pudo guardar el evento %s %s\n", kind, detail);
	}
	printf("EVENTO %s %s: %s\n", node, kind, detail);
}

/* One request to one node: returns what validate needs and, if OK, the value */
static enum ap_resp poll_node(struct ap_acq *acq, struct node *n, double *value,
			      uint32_t *max_age, char *why, size_t why_len)
{
	struct ap_acq_result r;
	struct ap_cbor_item items[4];
	size_t cnt;
	int e;

	if (ap_acq_get(acq, n->addr, AP_ACQ_PORT_COAPS, n->path, TIMEOUT_MS, &r) != 0 ||
	    r.status != AP_ACQ_RESPONSE) {
		snprintf(why, why_len, "%s", ap_acq_status_str(r.status));
		return AP_RESP_TIMEOUT;
	}
	if (r.code_class == 5 && r.code_detail == 3) {
		snprintf(why, why_len, "5.03 %.*s", (int)r.len, (const char *)r.payload);
		return AP_RESP_UNAVAILABLE;
	}
	if (r.code_class != 2 || r.code_detail != 5 || r.content_format != 60) {
		snprintf(why, why_len, "%d.%02d cf=%d", r.code_class, r.code_detail, r.content_format);
		return AP_RESP_BAD;
	}
	e = ap_cbor_decode_map(r.payload, r.len, items, 4, &cnt);
	if (e != AP_CBOR_OK || ap_cbor_get_number(items, cnt, n->key, value) != 0) {
		snprintf(why, why_len, "CBOR %s", ap_cbor_strerror(e));
		return AP_RESP_BAD;
	}
	if (ap_validate_value(*value, n->range) != AP_VALID) {
		snprintf(why, why_len, "valor fuera de rango %g", *value);
		return AP_RESP_BAD;
	}
	*max_age = r.max_age_s;
	return AP_RESP_OK;
}

/* Keep the node's LED in step with its alerts: send on a change, and refresh
 * while the alert lasts. A failed PUT is retried next cycle.
 */
static void sync_led(struct ap_acq *acq, struct ap_store *db, struct node *n, double now_s)
{
	bool want = false;
	const uint8_t on[] = { 0xA1, 0x61, 'a', 0x01 }, off[] = { 0xA1, 0x61, 'a', 0x00 };
	struct ap_acq_result r;

	for (int k = 0; k < n->n_rules; k++) {
		want |= n->rstate[k].active;
	}
	if (n->led_known && want == n->led_confirmed &&
	    (!want || now_s - n->led_sent_s < LED_REFRESH_S)) {
		return;
	}
	if (ap_acq_put_cbor(acq, n->addr, AP_ACQ_PORT_COAPS, "act/alert", want ? on : off, 4,
			    TIMEOUT_MS, &r) != 0 ||
	    r.status != AP_ACQ_RESPONSE || r.code_class != 2 || r.code_detail != 4) {
		printf("%s LED: PUT /act/alert %s sin confirmar (%s)\n", n->kind, want ? "1" : "0",
		       ap_acq_status_str(r.status));
		return;
	}
	if (!n->led_known || n->led_confirmed != want) {
		event(db, n->kind, "led", want ? "LED del nodo en alerta (rojo intermitente)"
					       : "LED del nodo sin alerta");
	}
	n->led_known = true;
	n->led_confirmed = want;
	n->led_sent_s = now_s;
}

/* Every HEALTH_PERIOD_S: GET /sys/health (batt, rssi, up, hsfail, ver). An
 * uptime lower than the last one means the node rebooted: count it and log it.
 */
static void poll_health(struct ap_acq *acq, struct ap_store *db, int i, struct node *n,
			double now_s)
{
	struct ap_acq_result r;
	struct ap_cbor_item it[8];
	size_t cnt;
	double batt = NAN, rssi = NAN, up = NAN, hs = NAN;
	const char *ver = "";
	bool rebooted;

	if (now_s < n->health_next_s) {
		return;
	}
	n->health_next_s = now_s + HEALTH_PERIOD_S;
	if (ap_acq_get(acq, n->addr, AP_ACQ_PORT_COAPS, "sys/health", TIMEOUT_MS, &r) != 0 ||
	    r.status != AP_ACQ_RESPONSE || r.code_class != 2 ||
	    ap_cbor_decode_map(r.payload, r.len, it, 8, &cnt) != AP_CBOR_OK) {
		n->health_next_s = now_s + HEALTH_PERIOD_S / 4; /* try again sooner */
		return;
	}
	(void)ap_cbor_get_number(it, cnt, "batt", &batt);
	(void)ap_cbor_get_number(it, cnt, "rssi", &rssi);
	(void)ap_cbor_get_number(it, cnt, "up", &up);
	(void)ap_cbor_get_number(it, cnt, "hsfail", &hs);
	for (size_t k = 0; k < cnt; k++) {
		if (it[k].type == AP_CBOR_TEXT && strcmp(it[k].key, "ver") == 0) {
			ver = it[k].text;
		}
	}
	rebooted = isfinite(up) && n->last_up_s > 0 && up < n->last_up_s;
	if (isfinite(up)) {
		n->last_up_s = up;
	}
	if (rebooted) {
		char d[96];

		snprintf(d, sizeof(d), "el nodo se reinicio (uptime %.0f s)", up);
		event(db, n->kind, "node_reboot", d);
	}

	struct ap_live_node *l = &live.nodes[i];

	pthread_mutex_lock(&live.mu);
	l->have_health = true;
	l->batt_mv = batt;
	l->rssi_dbm = rssi;
	l->up_s = up;
	l->hsfail = hs;
	snprintf(l->ver, sizeof(l->ver), "%s", ver);
	l->reboots += rebooted;
	l->health_wall_ms = wall_ms();
	pthread_mutex_unlock(&live.mu);
}

static void publish(int i, const struct node *n, bool have, double v, uint32_t max_age,
		    double now_s, const char *problem)
{
	struct ap_live_node *l = &live.nodes[i];

	pthread_mutex_lock(&live.mu);
	l->state = n->health.state;
	if (have) {
		l->have_value = true;
		l->value = v;
		l->value_mono_s = now_s;
		l->value_wall_ms = wall_ms();
		l->max_age_s = max_age;
	}
	if (problem) {
		snprintf(l->last_problem, sizeof(l->last_problem), "%s", problem);
		l->problem_wall_ms = wall_ms();
	} else {
		l->last_problem[0] = '\0';
	}
	for (int k = 0; k < n->n_rules; k++) {
		l->alert_active[k] = n->rstate[k].active;
	}
	l->led_alert_confirmed = n->led_known && n->led_confirmed;
	pthread_mutex_unlock(&live.mu);
}

/* E6: the weight node's reading is handed to the scale logic (wizards,
 * reference and its alert), defined further down.
 */
static void scale_on_weight(struct ap_store *db, struct node *n, bool ok, double v, uint32_t max_age,
			    double now_s);
static bool scale_fast(void);

/* One node: GET its value, store it, run its rules, keep its LED and health.
 * For the weight node the rules are the scale's (reference band, E6); while a
 * calibration wizard measures, only /env/weight is asked (no LED, no health)
 * so the node's budget of 8 requests per 10 s is never exceeded.
 */
static void poll_one(struct ap_acq *acq, struct ap_store *db, struct node *n, int i,
		     const struct ap_config *cfg)
{
	double v = NAN;
	uint32_t max_age = 0;
	char why[96] = "";
	double now_s = mono_ms() / 1000.0;
	enum ap_resp resp;
	bool weight = strcmp(n->kind, "weight") == 0;
	bool quiet = weight && scale_fast();

	if (n->addr[0] == '\0') {
		return;
	}
	resp = poll_node(acq, n, &v, &max_age, why, sizeof(why));
	if (ap_node_update(&n->health, resp, now_s, cfg->timeout_limit)) {
		char d[128];

		snprintf(d, sizeof(d), "%s (%s)", ap_node_state_str(n->health.state),
			 resp == AP_RESP_OK ? "dato valido" : why);
		event(db, n->kind, "node_state", d);
	}
	if (resp != AP_RESP_OK) {
		if (verbose) {
			printf("%s sin dato: %s\n", n->kind, why);
		}
		if (weight) {
			scale_on_weight(db, n, false, NAN, 0, now_s);
		}
		publish(i, n, false, 0, 0, now_s, why);
		if (resp != AP_RESP_TIMEOUT && !quiet) {
			sync_led(acq, db, n, now_s); /* reachable: keep its LED right */
			poll_health(acq, db, i, n, now_s);
		}
		return;
	}

	struct ap_reading_row row = { 0 };

	snprintf(row.node, sizeof(row.node), "%s", n->addr);
	snprintf(row.kind, sizeof(row.kind), "%s", n->kind);
	snprintf(row.boot_id, sizeof(row.boot_id), "%s", boot_id);
	row.value = v;
	row.max_age_s = max_age;
	row.mono_ms = mono_ms();
	row.wall_ms = ap_store_next_wall_ms(db, wall_ms());
	if (ap_store_add_reading(db, &row) != 0) {
		printf("ERROR no se pudo guardar la lectura de %s\n", n->kind);
	}
	if (verbose) {
		printf("%s %.3f %s (Max-Age %u s)\n", n->kind, v, n->unit, max_age);
	}

	if (weight) {
		scale_on_weight(db, n, true, v, max_age, now_s);
	} else {
		for (int k = 0; k < n->n_rules; k++) {
			enum ap_rule_change chg;
			char d[128];

			if (ap_rule_eval(&n->rules[k], &n->rstate[k], now_s, v, &chg) != 0 ||
			    chg == AP_ALERT_NONE) {
				continue;
			}
			snprintf(d, sizeof(d), "%s: %.3f %s (limite %.3f)", n->rule_name[k], v, n->unit,
				 n->rules[k].limit);
			event(db, n->kind, chg == AP_ALERT_RAISED ? "alert_raised" : "alert_cleared", d);
		}
	}
	if (!quiet) {
		sync_led(acq, db, n, now_s);
	}
	publish(i, n, true, v, max_age, now_s, NULL);
	if (!quiet) {
		poll_health(acq, db, i, n, now_s);
	}
}
/* ---------- «Ajustar cero» (E5) ----------
 * The web leaves a request in live.tare; here it goes to the weight node as
 * PUT /cal/zero {"op": 1|0} over the same DTLS-PSK session as the readings (only
 * a holder of the kit key can change the tare). While a job runs, every cycle
 * asks GET /cal/zero. If an exchange gets no answer the job is "unconfirmed"
 * and the next cycles keep asking: the node finishes the job on its own, so the
 * answer after reconnecting says which tare is really in use.
 */
static const char *const tare_names[] = { "sin ajuste", "midiendo", "guardada", "inestable",
					  "cancelada", "fallida" };

/* Status map from the node into live.tare (mutex held by the caller) */
static int tare_parse(const struct ap_acq_result *r, struct ap_live_tare *t)
{
	struct ap_cbor_item it[16];
	size_t cnt;
	double v;

	if (r->status != AP_ACQ_RESPONSE || r->code_class != 2 ||
	    ap_cbor_decode_map(r->payload, r->len, it, 16, &cnt) != AP_CBOR_OK ||
	    ap_cbor_get_number(it, cnt, "st", &v) != 0) {
		return -1;
	}
	t->st = (int)v;
	t->id = ap_cbor_get_number(it, cnt, "id", &v) == 0 ? (unsigned)v : 0;
	t->n = ap_cbor_get_number(it, cnt, "n", &v) == 0 ? (unsigned)v : 0;
	t->need = ap_cbor_get_number(it, cnt, "need", &v) == 0 ? (unsigned)v : 0;
	t->max = ap_cbor_get_number(it, cnt, "max", &v) == 0 ? (unsigned)v : 0;
	t->sd = ap_cbor_get_number(it, cnt, "sd", &v) == 0 ? v : NAN;
	t->tr = ap_cbor_get_number(it, cnt, "tr", &v) == 0 ? v : NAN;
	t->sdx = ap_cbor_get_number(it, cnt, "sdx", &v) == 0 ? v : NAN;
	t->trx = ap_cbor_get_number(it, cnt, "trx", &v) == 0 ? v : NAN;
	t->r0 = ap_cbor_get_number(it, cnt, "r0", &v) == 0 ? v : NAN;
	t->prev = ap_cbor_get_number(it, cnt, "prev", &v) == 0 ? v : NAN;
	t->nw = ap_cbor_get_number(it, cnt, "new", &v) == 0 ? v : NAN;
	t->k = ap_cbor_get_number(it, cnt, "k", &v) == 0 ? v : NAN;
	t->have = true;
	t->wall_ms = wall_ms();
	return 0;
}

static void tare_step(struct ap_acq *acq, struct ap_store *db, const struct node *n)
{
	static const uint8_t start[] = { 0xA1, 0x62, 'o', 'p', 0x01 }, cancel[] = { 0xA1, 0x62, 'o', 'p', 0x00 };
	struct ap_live_tare *t = &live.tare;
	struct ap_acq_result r;
	enum ap_tare_req req;
	bool follow, asked, ok;
	int st_before, rc;

	if (n->addr[0] == '\0') {
		return;
	}
	pthread_mutex_lock(&live.mu);
	req = t->request;
	t->request = AP_TARE_REQ_NONE;
	follow = t->following;
	st_before = t->have ? t->st : -1;
	pthread_mutex_unlock(&live.mu);

	if (req == AP_TARE_REQ_NONE && !follow) {
		return;
	}
	/* While following, ask every other cycle (~10 s, one window on the node):
	 * at every cycle, with /env/weight and the LED, the node's budget of 8
	 * requests per 10 s answered 4.29 in the E5 tests.
	 */
	static unsigned skip;

	if (req == AP_TARE_REQ_NONE && st_before != -1 && (skip++ % 2) != 0) {
		return;
	}
	if (req != AP_TARE_REQ_NONE) {
		rc = ap_acq_put_cbor(acq, n->addr, AP_ACQ_PORT_COAPS, "cal/zero",
				     req == AP_TARE_REQ_START ? start : cancel, sizeof(start), TIMEOUT_MS, &r);
		asked = true;
		event(db, "weight", "tare", req == AP_TARE_REQ_START ? "ajuste de cero pedido desde la web"
								  : "cancelacion del ajuste de cero pedida");
	} else {
		rc = ap_acq_get(acq, n->addr, AP_ACQ_PORT_COAPS, "cal/zero", TIMEOUT_MS, &r);
		asked = false;
	}

	pthread_mutex_lock(&live.mu);
	ok = rc == 0 && tare_parse(&r, t) == 0;
	if (!ok) {
		/* PUT sent but no answer: the node may have started; keep asking */
		t->unconfirmed = true;
		t->following = follow || req == AP_TARE_REQ_START;
		snprintf(t->note, sizeof(t->note), "sin respuesta de la báscula (%s): se confirmará al reconectar",
			 rc == 0 ? ap_acq_status_str(r.status) : "error local");
	} else {
		bool was_unconfirmed = t->unconfirmed;

		t->unconfirmed = false;
		t->following = t->st == 1;
		snprintf(t->note, sizeof(t->note), "%s%s", was_unconfirmed ? "reconectado: " : "",
			 t->st == 1 ? "la báscula está midiendo" : "respuesta de la báscula");
	}
	struct ap_live_tare now = *t;
	pthread_mutex_unlock(&live.mu);

	if (!ok) {
		printf("weight tare: %s /cal/zero sin respuesta (%s)\n", asked ? "PUT" : "GET",
		       rc == 0 ? ap_acq_status_str(r.status) : "error local");
		return;
	}
	/* the first answer after apisensd starts only learns the tare in use: no event */
	if (now.st >= 2 && (follow || asked) && now.st != st_before && st_before != -1) {
		char d[160];

		if (now.st == 2) {
			snprintf(d, sizeof(d), "cero #%u guardado: r0 %.2f -> %.2f uV (k %.3f sin cambio)", now.id,
				 now.prev, now.nw, now.k);
		} else {
			snprintf(d, sizeof(d), "cero #%u %s: se conserva r0 %.2f uV (ruido %.2f uV, tendencia %.2f uV)",
				 now.id, now.st >= 0 && now.st < 6 ? tare_names[now.st] : "?", now.r0, now.sd, now.tr);
		}
		event(db, "weight", "tare", d);
	}
}

/* ---------- «Calibración de la báscula» (E6) ----------
 * Three wizards run here, in the poll loop, so a reload of the page or a second
 * phone sees the same state: Modo Usuario (new tare and factor, verification,
 * save both on the node), Modo Desarrollador (precision run with the saved
 * calibration, 5 cycles per mass) and «Establecer nueva referencia» (weight of
 * the hive to compare against). Every measurement waits for steadiness with the
 * rule of «Ajustar cero» (E5): windows of SCALE_WIN_N fresh readings (one every
 * SCALE_FAST_S: 10 s), the last SCALE_NEED quiet (sd) and flat (spread of the
 * means). Only readings the node took at most 1 s before (Max-Age >= 59) count,
 * and each poll gives a new one. While a wizard measures, only /env/weight is
 * asked, every 2 s: 5 requests per 10 s, under the node's limit of 8.
 * The calibration math works on raw uV, rebuilt from the calibrated weight with
 * the tare and factor the node reported at the start (r = w * k + r0).
 */
#define SCALE_FAST_S        2.0
#define SCALE_WIN_N         5
#define SCALE_NEED          3
#define SCALE_MAX_WIN       9     /* 90 s */
#define SCALE_REF_MAX_WIN   18    /* 3 min for the hive */
#define SCALE_SD_MAX_UV     2.0
#define SCALE_TREND_MAX_UV  1.5
#define SCALE_STALE_S       20.0  /* no fresh reading for this long: pause */
#define SCALE_FRESH_MAXAGE  59
#define SCALE_CYCLES_DEV    5
#define SCALE_CYCLES_USER   2
/* sanity checks of each step (provisional): an «empty» reading beyond EMPTY_TOL_G,
 * or a mass read more than MASS_TOL off, means the platform was not as asked */
#define SCALE_EMPTY_TOL_G   100.0
#define SCALE_MASS_TOL      0.5   /* calibration step: the factor in use may be off */
#define SCALE_CHECK_TOL     0.15  /* checks and precision run: 4 of 5 «546 g» cycles were the 687 g mass (E6) */
/* provisional until the real hive and base are tested (E6) */
#define REF_PLACE_KG        0.5
#define REF_PLACE_HOLD_S    20.0
/* E8 weight alerts (provisional): the jump must happen within WMON_JUMP_S
 * (against the mean of the WMON_BASE_S before it) and then hold weight_window_s;
 * «Exceso de peso» after WMON_MAX_HOLD_S above weight_max_kg */
#define WMON_JUMP_S         30.0
#define WMON_BASE_S         20.0
#define WMON_MAX_HOLD_S     10.0
#define WMON_MAX_HYST_KG    0.05
#define WMON_GAP_S          20.0

enum sc_phase {
	SC_IDLE = 0,
	U_ASK_EMPTY, U_MEAS_EMPTY, U_INPUT_MASS, U_MEAS_MASS, U_VERIFY_MENU,
	V_ASK_EMPTY, V_MEAS_EMPTY, V_ASK_PLACE, V_MEAS_LOAD, V_ASK_REMOVE, V_MEAS_RETURN,
	U_REVIEW, U_SAVING,
	D_ASK_EMPTY, D_MEAS_ZERO, D_ASK_PLACE, D_MEAS_LOAD, D_ASK_REMOVE, D_MEAS_RETURN,
	R_ASK, R_LEARN, R_REVIEW,
	SC_PAUSED, SC_DONE,
};

static struct {
	struct ap_live_scale s;     /* what the web sees (published under live.mu) */
	struct ap_stab stab;
	struct ap_refmon ref;
	struct ap_wmon wm;          /* E8: exceso and cambio brusco */
	struct ap_scale_row cur;    /* row being measured */
	double last_fresh_s;        /* last fresh weight reading (monotonic s) */
	double measure_since_s;
	int resume_phase;           /* where «Repetir» goes back to */
	bool save_unconfirmed;
	char ref_path[600];
	char csv_path[600];
} sc;

static bool sc_measuring_phase(int p)
{
	return p == U_MEAS_EMPTY || p == U_MEAS_MASS || p == V_MEAS_EMPTY || p == V_MEAS_LOAD ||
	       p == V_MEAS_RETURN || p == D_MEAS_ZERO || p == D_MEAS_LOAD || p == D_MEAS_RETURN ||
	       p == R_LEARN;
}

static bool scale_fast(void)
{
	return sc.s.mode != 0 && sc_measuring_phase(sc.s.phase);
}

/* web snapshot: everything but the command fields, which the web writes */
static void sc_publish(void)
{
	pthread_mutex_lock(&live.mu);
	char cmd[16], list[64];
	double m = live.scale.cmd_mass_g, cg = live.scale.cmd_cal_g;

	memcpy(cmd, live.scale.cmd, sizeof(cmd));
	memcpy(list, live.scale.cmd_list, sizeof(list));
	live.scale = sc.s;
	memcpy(live.scale.cmd, cmd, sizeof(cmd));
	memcpy(live.scale.cmd_list, list, sizeof(list));
	live.scale.cmd_mass_g = m;
	live.scale.cmd_cal_g = cg;
	pthread_mutex_unlock(&live.mu);
}

static void sc_say(const char *title, const char *prompt)
{
	snprintf(sc.s.title, sizeof(sc.s.title), "%s", title);
	snprintf(sc.s.prompt, sizeof(sc.s.prompt), "%s", prompt);
}

static void sc_go(int phase)
{
	sc.s.phase = phase;
	sc.s.measuring = sc_measuring_phase(phase);
	sc.s.paused = phase == SC_PAUSED;
	sc.s.done = phase == SC_DONE;
	if (sc.s.measuring) {
		double k = fabs(sc.s.act_k);
		bool kg = sc.s.mode == 3;

		ap_stab_init(&sc.stab, SCALE_WIN_N, SCALE_NEED, kg ? SCALE_REF_MAX_WIN : SCALE_MAX_WIN,
			     kg ? SCALE_SD_MAX_UV / k : SCALE_SD_MAX_UV,
			     kg ? SCALE_TREND_MAX_UV / k : SCALE_TREND_MAX_UV);
		sc.s.windows = 0;
		sc.s.need = SCALE_NEED;
		sc.s.max_windows = kg ? SCALE_REF_MAX_WIN : SCALE_MAX_WIN;
		sc.s.sd_g = sc.s.trend_g = NAN;
		sc.s.sd_max_g = SCALE_SD_MAX_UV / k * 1000;
		sc.s.trend_max_g = SCALE_TREND_MAX_UV / k * 1000;
		sc.measure_since_s = mono_ms() / 1000.0;
	}
}

static void sc_finish(struct ap_store *db, int result, const char *title, const char *prompt)
{
	char d[200];

	sc.s.result = result;
	sc.s.finished_ms = wall_ms();
	sc_say(title, prompt);
	sc_go(SC_DONE);
	snprintf(d, sizeof(d), "%s: %s", sc.s.mode == 1 ? "Modo Usuario" : sc.s.mode == 2 ? "Modo Desarrollador"
				     : "referencia", title);
	event(db, "weight", "scale", d);
}

static void sc_pause(struct ap_store *db, const char *why, int resume)
{
	char d[200];

	sc.resume_phase = resume;
	snprintf(sc.s.note, sizeof(sc.s.note), "%s", why);
	sc_say("En pausa", why);
	sc_go(SC_PAUSED);
	snprintf(d, sizeof(d), "pausa: %s", why);
	event(db, "weight", "scale", d);
}

/* tare and factor in use on the node (GET /cal/zero) */
static int sc_node_cal(struct ap_acq *acq, const struct node *n, double *r0, double *k, int *zero_st)
{
	struct ap_acq_result r;
	struct ap_cbor_item it[16];
	size_t cnt;
	double v;

	if (ap_acq_get(acq, n->addr, AP_ACQ_PORT_COAPS, "cal/zero", TIMEOUT_MS, &r) != 0 ||
	    r.status != AP_ACQ_RESPONSE || r.code_class != 2 ||
	    ap_cbor_decode_map(r.payload, r.len, it, 16, &cnt) != AP_CBOR_OK ||
	    ap_cbor_get_number(it, cnt, "r0", r0) != 0 || ap_cbor_get_number(it, cnt, "k", k) != 0 ||
	    !isfinite(*r0) || !isfinite(*k)) {
		return -1;
	}
	*zero_st = ap_cbor_get_number(it, cnt, "st", &v) == 0 ? (int)v : 0;
	return 0;
}

static double sc_g(double raw) /* candidate (Usuario) or active (Desarrollador) calibration */
{
	double kg = NAN;
	bool user = sc.s.mode == 1;

	(void)ap_scale_mass(user ? sc.s.cand_r0 : sc.s.act_r0, user ? sc.s.cand_k : sc.s.act_k, raw, &kg);
	return kg * 1000;
}

static void ref_save(void)
{
	char tmp[620];
	FILE *f;

	snprintf(tmp, sizeof(tmp), "%s.tmp", sc.ref_path);
	f = fopen(tmp, "w");
	if (f == NULL) {
		printf("ERROR no se pudo guardar la referencia en %s\n", sc.ref_path);
		return;
	}
	fprintf(f, "# referencia de la colmena (E6)\nhave=%d\nref_kg=%.6f\nwall_ms=%lld\nplaced_shown=%d\n",
		sc.ref.have_ref ? 1 : 0, sc.ref.ref_kg, (long long)sc.s.ref_wall_ms, sc.ref.placed_shown ? 1 : 0);
	if (fflush(f) != 0 || fsync(fileno(f)) != 0 || fclose(f) != 0 || rename(tmp, sc.ref_path) != 0) {
		printf("ERROR no se pudo guardar la referencia en %s\n", sc.ref_path);
	}
}

static void ref_load(void)
{
	FILE *f = fopen(sc.ref_path, "r");
	char line[128];
	int have = 0, placed = 0;
	double kg = NAN;
	long long ms = 0;

	if (f == NULL) {
		return;
	}
	while (fgets(line, sizeof(line), f)) {
		(void)(sscanf(line, "have=%d", &have) || sscanf(line, "ref_kg=%lf", &kg) ||
		       sscanf(line, "wall_ms=%lld", &ms) || sscanf(line, "placed_shown=%d", &placed));
	}
	fclose(f);
	sc.ref.placed_shown = placed != 0;
	if (have && isfinite(kg)) {
		ap_refmon_set_ref(&sc.ref, kg);
		sc.s.ref_wall_ms = ms;
		printf("Referencia de la colmena recuperada: %.3f kg (%s)\n", kg, sc.ref_path);
	}
}

static void sc_write_csv(void)
{
	FILE *f = fopen(sc.csv_path, "w");

	if (f == NULL) {
		return;
	}
	fprintf(f, "masa_ingresada_g,masa_calibracion,ciclo,tara_r0_uV,factor_k_uV_por_kg,"
		   "hora_cero,cero_uV,cero_g,hora_carga,carga_uV,peso_medido_g,error_g,error_abs_g,"
		   "hora_retorno,retorno_uV,retorno_g,retorno_a_cero_g,variacion_senal_uV,deriva_uV\n");
	for (int i = 0; i < sc.s.n_rows; i++) {
		const struct ap_scale_row *r = &sc.s.rows[i];
		char t0[24], t1[24], t2[24];
		const int64_t ts[3] = { r->t_zero_ms, r->t_load_ms, r->t_ret_ms };
		char *out[3] = { t0, t1, t2 };

		if (r->kind != 'd') {
			continue;
		}
		for (int j = 0; j < 3; j++) {
			time_t t = (time_t)(ts[j] / 1000);
			struct tm tm;

			localtime_r(&t, &tm);
			strftime(out[j], 24, "%Y-%m-%d %H:%M:%S", &tm);
		}
		fprintf(f, "%.0f,%s,%d,%.3f,%.4f,%s,%.2f,%.1f,%s,%.2f,%.1f,%+.1f,%.1f,%s,%.2f,%.1f,%+.1f,%.2f,%.2f\n",
			r->mass_g, r->cal_mass ? "si" : "no", r->cycle, r->r0_uv, r->k, t0, r->zero_uv, r->zero_g, t1,
			r->load_uv, r->load_g, r->err_g, fabs(r->err_g), t2, r->ret_uv, r->ret_g, r->shift_g, r->sd_uv,
			r->trend_uv);
	}
	fclose(f);
}

/* Prompt for the step in progress (Spanish, plain words). Modo Usuario shows
 * grams only; Modo Desarrollador adds the cycle count (its diagnostics in uV go
 * in the rows and the CSV).
 */
static void sc_prompt_for(int p)
{
	char t[64], q[240];
	bool dev = sc.s.mode == 2;

	if (dev) {
		snprintf(t, sizeof(t), "%.0f g · ciclo %d de %d", sc.s.cur_mass_g, sc.s.cur_cycle, SCALE_CYCLES_DEV);
	} else if (p >= V_ASK_EMPTY && p <= V_MEAS_RETURN) {
		snprintf(t, sizeof(t), "Comprobación con %.0f g · ciclo %d de %d", sc.s.cur_mass_g, sc.s.cur_cycle,
			 SCALE_CYCLES_USER);
	} else {
		t[0] = '\0';
	}
	switch (p) {
	case U_ASK_EMPTY: case V_ASK_EMPTY: case D_ASK_EMPTY:
		sc_say(t[0] ? t : "Calibrar la báscula", "Deja la plataforma vacía y pulsa «Continuar».");
		break;
	case U_MEAS_EMPTY: case V_MEAS_EMPTY: case D_MEAS_ZERO: case V_MEAS_RETURN: case D_MEAS_RETURN:
	case U_MEAS_MASS: case V_MEAS_LOAD: case D_MEAS_LOAD:
		sc_say(t[0] ? t : "Calibrar la báscula", "Esperando que el peso se estabilice. No toques la plataforma.");
		break;
	case U_INPUT_MASS:
		sc_say("Calibrar la báscula", "Coloca la masa. Escribe su peso conocido en gramos y pulsa «Continuar».");
		break;
	case U_VERIFY_MENU:
		sc_say("Masa tomada", "Retira la masa. Puedes guardar ya o comprobar con otra masa conocida "
				      "(hasta 2 ciclos por masa).");
		break;
	case V_ASK_PLACE: case D_ASK_PLACE:
		snprintf(q, sizeof(q), "Coloca la masa de %.0f g y pulsa «Continuar».", sc.s.cur_mass_g);
		sc_say(t, q);
		break;
	case V_ASK_REMOVE: case D_ASK_REMOVE:
		sc_say(t, "Retira la masa, deja la plataforma vacía y pulsa «Continuar».");
		break;
	case U_REVIEW:
		sc_say("Calibración lista para guardar", "Revisa el resultado. «Guardar» la deja en la báscula; "
							 "«Cancelar» conserva la calibración actual.");
		break;
	case U_SAVING:
		sc_say("Guardando…", "Guardando la calibración en la báscula.");
		break;
	case R_ASK:
		sc_say("Nueva referencia", "¿La colmena está completamente colocada y ya terminaste de acomodarla? "
					   "Pulsa «Continuar» y no la toques.");
		break;
	case R_LEARN:
		sc_say("Estableciendo peso de referencia…", "No toques la colmena. Si se mueve, la medición vuelve a "
							    "empezar.");
		break;
	case R_REVIEW:
		snprintf(q, sizeof(q), "Peso obtenido: %.2f kg. «Guardar» lo deja como referencia; «Cancelar» "
				       "conserva la anterior.", sc.s.ref_cand_kg);
		sc_say("Confirmar la referencia", q);
		break;
	default:
		break;
	}
}

static void sc_to(int p)
{
	sc_prompt_for(p);
	sc_go(p);
}

static int sc_parse_masses(const char *list, double *out, int cap)
{
	char buf[64], *save = NULL, *tok;
	int n = 0;

	snprintf(buf, sizeof(buf), "%s", list);
	for (tok = strtok_r(buf, ",; ", &save); tok && n < cap; tok = strtok_r(NULL, ",; ", &save)) {
		char *end;
		double g = strtod(tok, &end);

		if (end == tok || *end != '\0' || !(g > 0) || g > 12000) {
			return -1;
		}
		out[n++] = g;
	}
	return n > 0 ? n : -1;
}

static void sc_start(struct ap_acq *acq, struct ap_store *db, const struct node *wn, int mode,
		     double cal_g, const char *list)
{
	double r0, k;
	int zst;
	bool tare_busy;
	char d[160];

	pthread_mutex_lock(&live.mu);
	tare_busy = live.tare.following;
	pthread_mutex_unlock(&live.mu);
	if (wn->addr[0] == '\0' || tare_busy) {
		snprintf(sc.s.note, sizeof(sc.s.note), "%s", tare_busy ? "Espere a que termine «Ajustar cero»."
								      : "No hay báscula instalada.");
		return;
	}
	if (sc_node_cal(acq, wn, &r0, &k, &zst) != 0 || zst == 1) {
		snprintf(sc.s.note, sizeof(sc.s.note), "%s", zst == 1 ? "La báscula está ajustando el cero."
								 : "La báscula no responde: intente de nuevo.");
		return;
	}
	if (mode == 2) {
		double m[6];
		int n = sc_parse_masses(list, m, 6);

		if (n < 0) {
			snprintf(sc.s.note, sizeof(sc.s.note), "Escribe las masas en gramos (entre 1 y 12000) separadas por comas.");
			return;
		}
		memset(&sc.s.rows, 0, sizeof(sc.s.rows));
		sc.s.n_rows = 0;
		memcpy(sc.s.masses_g, m, sizeof(m));
		sc.s.n_masses = n;
		sc.s.mass_idx = 0;
		sc.s.cal_mass_g = cal_g;
	} else if (mode == 1) {
		memset(&sc.s.rows, 0, sizeof(sc.s.rows));
		sc.s.n_rows = 0;
		sc.s.cand_r0 = sc.s.cand_k = NAN;
	}
	sc.s.mode = mode;
	sc.s.act_r0 = r0;
	sc.s.act_k = k;
	sc.s.result = 0;
	sc.s.note[0] = '\0';
	sc.s.started_ms = wall_ms();
	sc.s.finished_ms = 0;
	sc.s.cur_cycle = 1;
	sc.s.cycles_per_mass = mode == 2 ? SCALE_CYCLES_DEV : SCALE_CYCLES_USER;
	if (mode == 2) {
		sc.s.cur_mass_g = sc.s.masses_g[0];
	}
	ap_refmon_reset_timers(&sc.ref);
	snprintf(d, sizeof(d), "%s iniciado (r0 %.2f uV, k %.3f uV/kg en uso)",
		 mode == 1 ? "Modo Usuario" : mode == 2 ? "Modo Desarrollador" : "aprendizaje de referencia", r0, k);
	event(db, "weight", "scale", d);
	sc_to(mode == 1 ? U_ASK_EMPTY : mode == 2 ? D_ASK_EMPTY : R_ASK);
}

/* After «Continuar» on an ASK step */
static void sc_next(double mass_g)
{
	switch (sc.s.phase) {
	case U_ASK_EMPTY: sc_to(U_MEAS_EMPTY); break;
	case U_INPUT_MASS:
		if (!(mass_g > 0) || mass_g > 12000) {
			snprintf(sc.s.note, sizeof(sc.s.note), "Escribe un peso conocido entre 1 y 12000 g.");
			return;
		}
		sc.s.cal_mass_g = sc.s.cur_mass_g = mass_g;
		sc_to(U_MEAS_MASS);
		break;
	case V_ASK_EMPTY: sc_to(V_MEAS_EMPTY); break;
	case V_ASK_PLACE: sc_to(V_MEAS_LOAD); break;
	case V_ASK_REMOVE: sc_to(V_MEAS_RETURN); break;
	case D_ASK_EMPTY: sc_to(D_MEAS_ZERO); break;
	case D_ASK_PLACE: sc_to(D_MEAS_LOAD); break;
	case D_ASK_REMOVE: sc_to(D_MEAS_RETURN); break;
	case R_ASK: sc_to(R_LEARN); break;
	default: return;
	}
	sc.s.note[0] = '\0';
}

static void sc_add_row(void)
{
	if (sc.s.n_rows < AP_SCALE_ROWS) {
		sc.s.rows[sc.s.n_rows++] = sc.cur;
	}
}

/* A measurement became steady: value in raw uV (kg for the reference) */
static void sc_measured(struct ap_store *db, double v)
{
	int64_t now = wall_ms();
	char d[200];

	switch (sc.s.phase) {
	case U_MEAS_EMPTY:
		sc.s.cand_r0 = v;
		sc_to(U_INPUT_MASS);
		break;
	case U_MEAS_MASS: {
		/* with the factor in use, does the reading look like the mass typed? */
		double est_g = (v - sc.s.cand_r0) / sc.s.act_k * 1000;

		if (fabs(fabs(est_g) - sc.s.cal_mass_g) > SCALE_MASS_TOL * sc.s.cal_mass_g) {
			snprintf(d, sizeof(d), "El peso no coincide con la masa indicada (marca unos %.0f g y escribiste %.0f g). "
					       "Revisa la masa e inténtalo de nuevo.", fabs(est_g), sc.s.cal_mass_g);
			sc_pause(db, d, U_INPUT_MASS);
			return;
		}
	}
		if (!ap_scale_factor(sc.s.cand_r0, v, sc.s.cal_mass_g / 1000, &sc.s.cand_k)) {
			sc_pause(db, "El peso no cambió al colocar la masa. Coloca la masa e inténtalo de nuevo.",
				 U_INPUT_MASS);
			return;
		}
		memset(&sc.cur, 0, sizeof(sc.cur));
		sc.cur.kind = 'c';
		sc.cur.mass_g = sc.s.cal_mass_g;
		sc.cur.cycle = 1;
		sc.cur.cal_mass = true;
		sc.cur.zero_g = 0;
		sc.cur.load_g = (v - sc.s.cand_r0) / sc.s.act_k * 1000; /* with the calibration in use */
		sc.cur.err_g = sc.cur.load_g - sc.cur.mass_g;
		sc.cur.t_load_ms = now;
		sc.cur.zero_uv = sc.s.cand_r0;
		sc.cur.load_uv = v;
		sc_add_row();
		snprintf(d, sizeof(d), "candidato: r0 %.2f uV, k %.3f uV/kg con %.0f g", sc.s.cand_r0, sc.s.cand_k,
			 sc.s.cal_mass_g);
		event(db, "weight", "scale", d);
		sc_to(U_VERIFY_MENU);
		break;
	case V_MEAS_EMPTY: case D_MEAS_ZERO:
		memset(&sc.cur, 0, sizeof(sc.cur));
		sc.cur.kind = sc.s.mode == 2 ? 'd' : 'v';
		sc.cur.mass_g = sc.s.cur_mass_g;
		sc.cur.cycle = sc.s.cur_cycle;
		sc.cur.cal_mass = fabs(sc.s.cur_mass_g - sc.s.cal_mass_g) < 0.5;
		sc.cur.zero_g = sc_g(v);
		sc.cur.t_zero_ms = now;
		sc.cur.zero_uv = v;
		sc.cur.sd_uv = sc.stab.sd_worst;
		sc.cur.trend_uv = sc.stab.trend;
		sc.cur.r0_uv = sc.s.mode == 1 ? sc.s.cand_r0 : sc.s.act_r0;
		sc.cur.k = sc.s.mode == 1 ? sc.s.cand_k : sc.s.act_k;
		if (fabs(sc.cur.zero_g) > SCALE_EMPTY_TOL_G) {
			snprintf(d, sizeof(d), "La plataforma no está vacía (marca %.0f g). Retira todo e inténtalo de nuevo.",
				 sc.cur.zero_g);
			sc_pause(db, d, sc.s.phase == V_MEAS_EMPTY ? V_ASK_EMPTY : D_ASK_EMPTY);
			return;
		}
		sc_to(sc.s.phase == V_MEAS_EMPTY ? V_ASK_PLACE : D_ASK_PLACE);
		break;
	case V_MEAS_LOAD: case D_MEAS_LOAD:
		sc.cur.load_g = sc_g(v);
		sc.cur.err_g = sc.cur.load_g - sc.cur.mass_g;
		sc.cur.t_load_ms = now;
		sc.cur.load_uv = v;
		sc.cur.sd_uv = fmax(sc.cur.sd_uv, sc.stab.sd_worst);
		sc.cur.trend_uv = fmax(sc.cur.trend_uv, sc.stab.trend);
		if (fabs(sc.cur.err_g) > SCALE_CHECK_TOL * sc.cur.mass_g) {
			snprintf(d, sizeof(d), "El peso medido (%.0f g) no coincide con la masa de %.0f g. Revisa la masa e inténtalo de nuevo.",
				 sc.cur.load_g, sc.cur.mass_g);
			sc_pause(db, d, sc.s.phase == V_MEAS_LOAD ? V_ASK_PLACE : D_ASK_PLACE);
			return;
		}
		sc_to(sc.s.phase == V_MEAS_LOAD ? V_ASK_REMOVE : D_ASK_REMOVE);
		break;
	case V_MEAS_RETURN: case D_MEAS_RETURN:
		sc.cur.ret_g = sc_g(v);
		sc.cur.shift_g = sc.cur.ret_g - sc.cur.zero_g;
		sc.cur.t_ret_ms = now;
		sc.cur.ret_uv = v;
		sc.cur.sd_uv = fmax(sc.cur.sd_uv, sc.stab.sd_worst);
		sc.cur.trend_uv = fmax(sc.cur.trend_uv, sc.stab.trend);
		if (fabs(sc.cur.ret_g) > SCALE_EMPTY_TOL_G) {
			snprintf(d, sizeof(d), "La plataforma no quedó vacía (marca %.0f g). Retira la masa e inténtalo de nuevo.",
				 sc.cur.ret_g);
			sc_pause(db, d, sc.s.phase == V_MEAS_RETURN ? V_ASK_REMOVE : D_ASK_REMOVE);
			return;
		}
		sc_add_row();
		snprintf(d, sizeof(d), "%s %.0f g ciclo %d: cero %.1f g, peso %.1f g (error %+.1f g), retorno %.1f g",
			 sc.cur.kind == 'd' ? "precision" : "verificacion", sc.cur.mass_g, sc.cur.cycle, sc.cur.zero_g,
			 sc.cur.load_g, sc.cur.err_g, sc.cur.ret_g);
		event(db, "weight", "scale", d);
		if (sc.s.phase == V_MEAS_RETURN) {
			sc_to(U_VERIFY_MENU);
			break;
		}
		if (++sc.s.cur_cycle > SCALE_CYCLES_DEV) {
			sc.s.cur_cycle = 1;
			if (++sc.s.mass_idx >= sc.s.n_masses) {
				sc_write_csv();
				sc_finish(db, 1, "Prueba de precisión terminada",
					  "Las 5 colocaciones de cada masa quedaron registradas. Puede descargar el CSV.");
				break;
			}
			sc.s.cur_mass_g = sc.s.masses_g[sc.s.mass_idx];
		}
		sc_to(D_ASK_EMPTY);
		break;
	case R_LEARN:
		sc.s.ref_cand_kg = v;
		sc_to(R_REVIEW);
		break;
	default:
		break;
	}
}

static void sc_cancel(struct ap_store *db)
{
	if (sc.s.mode == 0 || sc.s.phase == SC_DONE || sc.s.phase == U_SAVING) {
		return;
	}
	if (sc.s.mode == 2 && sc.s.n_rows > 0) {
		sc_write_csv(); /* what was measured stays downloadable */
	}
	sc_finish(db, -1, "Cancelado",
		  sc.s.mode == 3 ? "Se conserva la referencia anterior." :
		  sc.s.mode == 1 ? "Se conserva la calibración activa de la báscula." :
				   "Prueba interrumpida: los ciclos completos quedan en el informe.");
}

/* Modo Usuario: PUT /cal/set {"r0": f64, "k": f64}, then confirm what is in use */
static void be64(uint8_t *b, double d)
{
	uint64_t u;

	memcpy(&u, &d, sizeof(u));
	for (int i = 7; i >= 0; i--) {
		b[i] = (uint8_t)(u & 0xFF);
		u >>= 8;
	}
}

static bool sc_same(double a, double b)
{
	return fabs(a - b) <= 1e-3 * fmax(1.0, fabs(b)); /* the node reports float32 */
}

static void sc_save_step(struct ap_acq *acq, struct ap_store *db, const struct node *wn)
{
	uint8_t body[24] = { 0xA2, 0x62, 'r', '0', 0xFB }; /* 5 + 8 + 3 + 8 bytes */
	struct ap_acq_result r;
	double r0 = NAN, k = NAN;
	int zst = 0;

	if (!sc.save_unconfirmed) {
		be64(body + 5, sc.s.cand_r0);
		body[13] = 0x61;
		body[14] = 'k';
		body[15] = 0xFB;
		be64(body + 16, sc.s.cand_k);
		if (ap_acq_put_cbor(acq, wn->addr, AP_ACQ_PORT_COAPS, "cal/set", body, sizeof(body), TIMEOUT_MS,
				    &r) == 0 && r.status == AP_ACQ_RESPONSE) {
			if (r.code_class != 2) {
				printf("weight: /cal/set respondio %d.%02d\n", r.code_class, r.code_detail);
				sc_finish(db, -2, "No se guardó", "La báscula no aceptó la calibración y conserva la anterior.");
				return;
			}
		}
		sc.save_unconfirmed = true; /* answer or not: confirm with GET /cal/zero */
	}
	if (sc_node_cal(acq, wn, &r0, &k, &zst) != 0) {
		snprintf(sc.s.note, sizeof(sc.s.note), "Sin respuesta de la báscula: se confirmará qué calibración "
						       "quedó activa cuando vuelva la comunicación.");
		return; /* next tick asks again */
	}
	sc.save_unconfirmed = false;
	if (sc_same(r0, sc.s.cand_r0) && sc_same(k, sc.s.cand_k)) {
		printf("weight: calibracion guardada r0 %.3f uV, k %.4f uV/kg\n", r0, k);
		sc_finish(db, 1, "Calibración guardada", "La báscula quedó calibrada. Ya puedes usarla.");
	} else {
		printf("weight: la bascula conserva r0 %.3f uV, k %.4f uV/kg\n", r0, k);
		sc_finish(db, -2, "No se guardó", "La báscula conserva la calibración anterior. Inténtalo de nuevo.");
	}
}

static void sc_command(struct ap_acq *acq, struct ap_store *db, const struct node *wn)
{
	char cmd[16], list[64];
	double mass, cal;

	pthread_mutex_lock(&live.mu);
	memcpy(cmd, live.scale.cmd, sizeof(cmd));
	memcpy(list, live.scale.cmd_list, sizeof(list));
	mass = live.scale.cmd_mass_g;
	cal = live.scale.cmd_cal_g;
	live.scale.cmd[0] = '\0';
	pthread_mutex_unlock(&live.mu);
	cmd[sizeof(cmd) - 1] = '\0';
	list[sizeof(list) - 1] = '\0';
	if (cmd[0] == '\0') {
		return;
	}
	bool idle = sc.s.mode == 0 || sc.s.phase == SC_DONE;

	if (strcmp(cmd, "usuario") == 0 && idle) {
		sc_start(acq, db, wn, 1, 0, "");
	} else if (strcmp(cmd, "desarrollador") == 0 && idle) {
		sc_start(acq, db, wn, 2, cal, list);
	} else if (strcmp(cmd, "referencia") == 0 && idle) {
		sc_start(acq, db, wn, 3, 0, "");
	} else if (strcmp(cmd, "next") == 0) {
		sc_next(mass);
	} else if (strcmp(cmd, "verify") == 0 && sc.s.phase == U_VERIFY_MENU) {
		int done = 0;

		for (int i = 0; i < sc.s.n_rows; i++) {
			done += fabs(sc.s.rows[i].mass_g - mass) < 0.5;
		}
		if (!(mass > 0) || mass > 12000) {
			snprintf(sc.s.note, sizeof(sc.s.note), "Escribe un peso conocido entre 1 y 12000 g.");
		} else if (done >= SCALE_CYCLES_USER) {
			snprintf(sc.s.note, sizeof(sc.s.note), "Ya hiciste %d ciclos con %.0f g: usa otra masa o guarda.", SCALE_CYCLES_USER, mass);
		} else {
			sc.s.cur_mass_g = mass;
			sc.s.cur_cycle = done + 1;
			sc.s.note[0] = '\0';
			sc_to(V_ASK_EMPTY);
		}
	} else if (strcmp(cmd, "finish") == 0 && sc.s.phase == U_VERIFY_MENU) {
		sc_to(U_REVIEW);
	} else if (strcmp(cmd, "save") == 0 && sc.s.phase == U_REVIEW) {
		sc.save_unconfirmed = false;
		sc_to(U_SAVING);
	} else if (strcmp(cmd, "save") == 0 && sc.s.phase == R_REVIEW) {
		char d[160];

		ap_refmon_set_ref(&sc.ref, sc.s.ref_cand_kg);
		ap_wmon_ack_step(&sc.wm); /* a new reference also closes a «cambio brusco» */
		sc.s.ref_wall_ms = wall_ms();
		ref_save();
		snprintf(d, sizeof(d), "Referencia guardada: %.3f kg. La tara y el factor no cambiaron.", sc.s.ref_cand_kg);
		sc_finish(db, 1, "Referencia establecida", d);
	} else if (strcmp(cmd, "retry") == 0 && sc.s.phase == SC_PAUSED) {
		sc.s.note[0] = '\0';
		sc_to(sc.resume_phase);
	} else if (strcmp(cmd, "cancel") == 0) {
		sc_cancel(db);
	} else if (strcmp(cmd, "close") == 0 && sc.s.phase == SC_DONE) {
		sc.s.mode = 0;
		sc_go(SC_IDLE);
		sc.s.title[0] = sc.s.prompt[0] = sc.s.note[0] = '\0';
	} else if (strcmp(cmd, "sin_referencia") == 0 && idle) {
		/* E8 (technician/test): forget the reference, so «Colmena colocada» can show again */
		ap_refmon_init(&sc.ref);
		sc.s.ref_wall_ms = 0;
		sc.s.placed_hint = false;
		ref_save();
		event(db, "weight", "scale", "referencia quitada (sin referencia activa)");
	} else if (strcmp(cmd, "dismiss") == 0) {
		sc.s.placed_hint = false;
	}
}

/* Each fresh weight reading (from poll_one) */
static void scale_on_weight(struct ap_store *db, struct node *n, bool ok, double v, uint32_t max_age,
			    double now_s)
{
	bool fresh = ok && max_age >= SCALE_FRESH_MAXAGE && isfinite(v);

	if (fresh) {
		sc.last_fresh_s = now_s;
	}
	sc.s.live_g = ok ? v * 1000 : NAN;
	if (sc.s.mode != 0 && sc_measuring_phase(sc.s.phase) && fresh) {
		double x = sc.s.mode == 3 ? v : v * sc.s.act_k + sc.s.act_r0;
		int res = ap_stab_add(&sc.stab, x);
		double scale_g = sc.s.mode == 3 ? 1000 : 1000 / fabs(sc.s.act_k);

		sc.s.windows = sc.stab.n_win;
		sc.s.sd_g = sc.stab.sd_worst * scale_g;
		sc.s.trend_g = sc.stab.trend * scale_g;
		if (res == AP_STAB_STABLE) {
			sc_measured(db, sc.stab.value);
		} else if (res == AP_STAB_GAVE_UP) {
			int back = sc.s.phase == U_MEAS_EMPTY ? U_ASK_EMPTY : sc.s.phase == U_MEAS_MASS ? U_INPUT_MASS
				 : sc.s.mode == 2 ? D_ASK_EMPTY /* the cycle starts again */
				 : sc.s.mode == 3 ? R_ASK : V_ASK_EMPTY;

			sc_pause(db, "La lectura sigue cambiando. Deja la plataforma quieta e inténtalo de nuevo.", back);
		}
	}

	/* E8: «Colmena colocada» (no reference yet), «Exceso de peso» and «Cambio
	 * brusco de peso». The reference is kept by hand and only shown (gradual
	 * gain); nothing is evaluated while a wizard or «Ajustar cero» runs, and a
	 * missing reading never compares across the gap.
	 */
	bool tare_busy;

	pthread_mutex_lock(&live.mu);
	tare_busy = live.tare.following;
	struct ap_wmon_params wp = { .step_kg = live.cfg.weight_rate_kg, .jump_s = WMON_JUMP_S,
				     .base_s = WMON_BASE_S, .hold_s = live.cfg.weight_window_s,
				     .max_kg = live.cfg.weight_max_kg, .max_hold_s = WMON_MAX_HOLD_S,
				     .max_hyst_kg = WMON_MAX_HYST_KG, .gap_s = WMON_GAP_S };
	pthread_mutex_unlock(&live.mu);
	sc.s.dev_kg = wp.step_kg;
	sc.s.hold_s = wp.hold_s;
	sc.s.max_kg = wp.max_kg;
	sc.s.jump_s = wp.jump_s;
	if ((sc.s.mode != 0 && sc.s.phase != SC_DONE) || tare_busy) {
		ap_refmon_reset_timers(&sc.ref);
		ap_wmon_reset_history(&sc.wm);
	} else if (!fresh) {
		ap_refmon_reset_timers(&sc.ref);
	} else {
		char d[180];

		if (!sc.ref.have_ref) {
			struct ap_ref_params p = { .place_kg = REF_PLACE_KG, .place_hold_s = REF_PLACE_HOLD_S };

			if (ap_refmon_step(&sc.ref, &p, now_s, v) == AP_REF_PLACED) {
				sc.s.placed_hint = true;
				ref_save();
				snprintf(d, sizeof(d), "Colmena colocada: aumento sostenido de %.2f kg; use «Establecer nueva "
						       "referencia»", v - sc.ref.base_kg);
				event(db, "weight", "placed", d);
			}
		}
		/* «Exceso de peso» is a fixed limit and always on; without a reference the
		 * hive is being installed, so «Cambio brusco» waits for it */
		wp.step_off = !sc.ref.have_ref;
		int e = ap_wmon_step(&sc.wm, &wp, now_s, v);

		if (e & AP_WM_OVER_RAISED) { /* first: it is shown before a sudden change */
			snprintf(d, sizeof(d), "%s: %.3f kg (limite %.2f kg)", n->rule_name[0], v, wp.max_kg);
			event(db, "weight", "alert_raised", d);
		}
		if (e & AP_WM_OVER_CLEARED) {
			snprintf(d, sizeof(d), "%s: %.3f kg (bajo %.2f kg)", n->rule_name[0], v, wp.max_kg - wp.max_hyst_kg);
			event(db, "weight", "alert_cleared", d);
		}
		if (e & AP_WM_STEP_RAISED) {
			snprintf(d, sizeof(d), "%s: %+.3f kg desde %.3f kg en menos de %.0f s, mantenido %.0f s (limite %.2f kg)",
				 n->rule_name[1], sc.wm.step_delta, sc.wm.step_alert_base, wp.jump_s, wp.hold_s, wp.step_kg);
			event(db, "weight", "alert_raised", d);
		}
		if (e & AP_WM_STEP_CLEARED) {
			snprintf(d, sizeof(d), "%s: volvio a %.3f kg (cerca de %.3f kg)", n->rule_name[1], v,
				 sc.wm.step_alert_base);
			event(db, "weight", "alert_cleared", d);
		}
	}
	n->rstate[0].active = sc.wm.over_alert;
	n->rstate[1].active = sc.wm.step_alert;
	sc.s.over_alert = sc.wm.over_alert;
	sc.s.step_alert = sc.wm.step_alert;
	sc.s.step_delta_kg = sc.wm.step_alert ? sc.wm.step_delta : NAN;
	sc.s.ref_have = sc.ref.have_ref;
	sc.s.ref_kg = sc.ref.ref_kg;
	sc.s.ref_diff_kg = sc.ref.have_ref && ok ? v - sc.ref.ref_kg : NAN;
}
/* Every loop tick (1 s): commands, saving, lost readings; then publish */
static void scale_tick(struct ap_acq *acq, struct ap_store *db, const struct node *wn)
{
	double now_s = mono_ms() / 1000.0;

	if (wn->addr[0] != '\0') {
		sc_command(acq, db, wn);
		if (sc.s.phase == U_SAVING) {
			sc_save_step(acq, db, wn);
		}
		if (sc.s.mode != 0 && sc_measuring_phase(sc.s.phase) &&
		    now_s - fmax(sc.last_fresh_s, sc.measure_since_s) > SCALE_STALE_S) {
			int back = sc.s.phase == U_MEAS_EMPTY ? U_ASK_EMPTY : sc.s.phase == U_MEAS_MASS ? U_INPUT_MASS
				 : sc.s.mode == 2 ? D_ASK_EMPTY : sc.s.mode == 3 ? R_ASK : V_ASK_EMPTY;

			sc_pause(db, "Se perdió la conexión con la báscula. Revisa que esté encendida e inténtalo de nuevo.", back);
		}
	}
	sc_publish();
}

static void scale_init(const char *dbpath)
{
	char dir[512];
	const char *slash = strrchr(dbpath, '/');

	snprintf(dir, sizeof(dir), "%.*s", slash ? (int)(slash - dbpath) : 1, slash ? dbpath : ".");
	snprintf(sc.ref_path, sizeof(sc.ref_path), "%s/reference.conf", dir);
	snprintf(sc.csv_path, sizeof(sc.csv_path), "%s/precision.csv", dir);
	ap_refmon_init(&sc.ref);
	ap_wmon_init(&sc.wm);
	sc.s.sd_g = sc.s.trend_g = sc.s.live_g = sc.s.ref_diff_kg = NAN;
	ref_load();
	sc.s.ref_have = sc.ref.have_ref;
	sc.s.ref_kg = sc.ref.ref_kg;
	sc_publish();
}

const char *ap_scale_csv_path(void)
{
	return sc.csv_path;
}
/* One log line every SUMMARY_S with what the readings used to say (F10) */
static void summary(double last_cycle_ms)
{
	char s[256];
	size_t o = 0;

	pthread_mutex_lock(&live.mu);
	for (int i = 0; i < live.n_nodes && o < sizeof(s); i++) {
		const struct ap_live_node *l = &live.nodes[i];

		if (!l->addr[0]) {
			continue;
		}
		if (l->state == AP_NODE_OK && l->have_value) {
			o += (size_t)snprintf(s + o, sizeof(s) - o, "%s %.2f %s; ", l->kind, l->value, l->unit);
		} else {
			o += (size_t)snprintf(s + o, sizeof(s) - o, "%s %s; ", l->kind, ap_node_state_str(l->state));
		}
	}
	if (o < sizeof(s)) {
		snprintf(s + o, sizeof(s) - o, "%llu ciclos, el mas lento %.0f ms, ultimo %.0f ms",
			 (unsigned long long)live.cycles, live.max_cycle_ms, last_cycle_ms);
	}
	pthread_mutex_unlock(&live.mu);
	printf("RESUMEN %s\n", s);
}

int main(int argc, char **argv)
{
	const char *conf = "/etc/apisens/apisens.conf", *dbpath = "/var/lib/apisens/apisens.db";
	const char *keyfile = "/etc/apisens/psk", *identity = "apisens-kit";
	const char *webdir = "/usr/share/apisens/web";
	const char *user_conf = "/var/lib/apisens/user.conf", *flag = "/var/lib/apisens/configured";
	const char *pin_file = NULL, *wifi_req = NULL; /* both from the unit (F8) */
	const char *reset_req = NULL;                  /* F9: label key back after a reset */
	bool do_reset = false;
	long cycles = -1;
	unsigned port = 8080;
	bool metrics_on = true;
	struct ap_metrics prev = { 0 };
	struct ap_config cfg;
	struct ap_store *db = NULL;
	struct ap_acq *acq = NULL;
	struct ap_http_server *http = NULL;
	struct ap_web web = { 0 };
	uint8_t key[64];
	size_t key_len;
	int opt, bad;
	struct sigaction sa = { .sa_handler = on_signal };

	setvbuf(stdout, NULL, _IOLBF, 0); /* one log line at a time into journald */
	while ((opt = getopt(argc, argv, "c:d:k:i:n:p:w:Mu:f:t:W:R:v")) != -1) {
		switch (opt) {
		case 'v': verbose = true; break; /* every reading in the log */
		case 'R': reset_req = optarg[0] ? optarg : NULL; break;
		case 't': pin_file = optarg; break;
		case 'W': wifi_req = optarg[0] ? optarg : NULL; break;
		case 'u': user_conf = optarg; break;
		case 'f': flag = optarg; break;
		case 'M': metrics_on = false; break; /* no resource sampling (to measure its own cost) */
		case 'c': conf = optarg; break;
		case 'd': dbpath = optarg; break;
		case 'k': keyfile = optarg; break;
		case 'i': identity = optarg; break;
		case 'n': cycles = atol(optarg); break;
		case 'p': port = (unsigned)atoi(optarg); break;
		case 'w': webdir = optarg; break;
		default:
			fprintf(stderr, "Uso: %s [-c conf] [-d db] [-k psk] [-i identidad] [-n ciclos] "
					"[-p puerto_web] [-w carpeta_web] [-M sin metricas] [-u user.conf] "
					"[-f bandera_configured] [-t pin_tecnico] [-W pedido_clave_wifi] "
					"[-R pedido_clave_etiqueta] [-v cada lectura en el log]\n", argv[0]);
			return 2;
		}
	}

	ap_config_defaults(&cfg);
	if (ap_config_load(conf, &cfg, &bad) != 0) {
		fprintf(stderr, "Configuracion %s invalida o ausente (linea %d)\n", conf, bad);
		return 1;
	}
	/* the user's part (F8): a missing file is normal before the bring-up */
	if (access(user_conf, F_OK) == 0 && ap_config_load_user(user_conf, &cfg, &bad) != 0) {
		printf("AVISO %s invalido (linea %d): se usan los valores del kit\n", user_conf, bad);
	}
	if (ap_acq_read_key(keyfile, key, sizeof(key), &key_len) != 0) {
		fprintf(stderr, "No se pudo leer la clave %s\n", keyfile);
		return 1;
	}
	if (ap_acq_open(&acq, identity, key, key_len) != 0) {
		memset(key, 0, sizeof(key));
		fprintf(stderr, "No se pudo iniciar libcoap con DTLS\n");
		return 1;
	}
	memset(key, 0, sizeof(key));
	if (ap_store_open(dbpath, &db) != 0) {
		fprintf(stderr, "No se pudo abrir la base %s\n", dbpath);
		ap_acq_close(acq);
		return 1;
	}
	read_boot_id();
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);

	struct node nodes[AP_LIVE_NODES] = {
		{ .kind = "temp", .path = "env/temp", .key = "t", .unit = "C", .addr = cfg.node_temp,
		  .range = AP_RANGE_TEMP, .n_rules = 2,
		  .rules = { { .type = AP_RULE_ABOVE, .limit = cfg.temp_max_c, .hysteresis = cfg.temp_hyst_c },
			     { .type = AP_RULE_BELOW, .limit = cfg.temp_min_c, .hysteresis = cfg.temp_hyst_c } },
		  .rule_name = { "temperatura alta", "temperatura baja" } },
		{ .kind = "weight", .path = "env/weight", .key = "w", .unit = "kg", .addr = cfg.node_weight,
		  /* names only: the scale evaluates them (ap_wmon, scale_on_weight) with the live settings */
		  .range = AP_RANGE_WEIGHT, .n_rules = 2,
		  .rule_name = { "exceso de peso", "cambio brusco de peso" } },
	};

	/* live state the web reads */
	snprintf(live.apiary, sizeof(live.apiary), "%s", cfg.apiary);
	snprintf(live.hive, sizeof(live.hive), "%s", cfg.hive);
	snprintf(live.boot_id, sizeof(live.boot_id), "%s", boot_id);
	live.poll_s = cfg.poll_s;
	live.started_mono_s = ap_web_now_mono_s();
	live.metrics_enabled = metrics_on;
	live.n_nodes = AP_LIVE_NODES;
	for (int i = 0; i < AP_LIVE_NODES; i++) {
		struct ap_live_node *l = &live.nodes[i];

		snprintf(l->kind, sizeof(l->kind), "%s", nodes[i].kind);
		snprintf(l->unit, sizeof(l->unit), "%s", nodes[i].unit);
		snprintf(l->addr, sizeof(l->addr), "%s", nodes[i].addr);
		l->n_rules = nodes[i].n_rules;
		for (int k = 0; k < nodes[i].n_rules; k++) {
			snprintf(l->rule_name[k], sizeof(l->rule_name[k]), "%s", nodes[i].rule_name[k]);
		}
	}
	live.cfg = cfg;
	live.configured = ap_is_configured(flag);
	live.tare.st = -1;
	live.tare.following = true; /* ask once at start: which tare is in use, a job left running? */
	live.tare.sd = live.tare.tr = live.tare.sdx = live.tare.trx = NAN;
	live.tare.r0 = live.tare.prev = live.tare.nw = live.tare.k = NAN;
	scale_init(dbpath);
	web.live = &live;
	web.db_path = dbpath;
	web.docroot = webdir;
	web.user_conf = user_conf;
	web.flag_path = flag;
	web.wifi_request = wifi_req;
	web.wifi_ifaddr = "/sys/class/net/wlan0/address";
	if (pin_file && ap_auth_load(&web.auth, pin_file) != 0) {
		printf("AVISO PIN de tecnico %s ausente o invalido: area tecnica cerrada\n", pin_file);
	}
	if (port > 0 && port < 65536 && ap_http_start((uint16_t)port, ap_web_handle, &web, &http) != 0) {
		printf("ERROR web no iniciada en el puerto %u (%s); el servicio sigue sin web\n", port,
		       strerror(errno));
		http = NULL;
	}

	printf("apisensd iniciado: %s / %s, cada %u s, nodos temp=[%s] peso=[%s], web :%u (%s), %s, boot %s\n",
	       cfg.apiary, cfg.hive, cfg.poll_s, cfg.node_temp, cfg.node_weight, port, webdir,
	       live.configured ? "configurado" : "MODO INSTALACION (sin configurar)", boot_id);
	clock_floor(db);
	event(db, "apisensd", "service", "iniciado");
	int64_t clock_off = wall_ms() - mono_ms();
	/* F10: tell systemd we run (Type=notify); then WATCHDOG=1 every cycle */
	(void)ap_notify(live.configured ? "READY=1\nSTATUS=Leyendo los sensores"
					: "READY=1\nSTATUS=Modo instalacion: esperando el asistente");
	double next_summary_s = ap_web_now_mono_s() + SUMMARY_S;

	struct timespec next;
	double due_s[AP_LIVE_NODES] = { 0 };

	clock_gettime(CLOCK_MONOTONIC, &next);
	while (!stop && cycles != 0) {
		double c0 = ap_web_now_mono_s(), cms;
		bool reload;
		int64_t off = wall_ms() - mono_ms();

		if (llabs(off - clock_off) > CLOCK_JUMP_MS) { /* the clock was corrected */
			char d[128];
			int n = ap_store_redate_boot(db, boot_id, wall_ms(), mono_ms());

			snprintf(d, sizeof(d), "reloj corregido %+.0f s; %d registros de este arranque re-fechados",
				 (off - clock_off) / 1000.0, n);
			event(db, "apisensd", "clock", d);
		}
		clock_off = off;

		/* settings saved from the web: new names and thresholds take effect now */
		pthread_mutex_lock(&live.mu);
		do_reset = live.reset; /* F9: the web asked for a factory reset */
		reload = live.reload;
		if (reload) {
			live.reload = false;
			snprintf(cfg.apiary, sizeof(cfg.apiary), "%s", live.cfg.apiary);
			snprintf(cfg.hive, sizeof(cfg.hive), "%s", live.cfg.hive);
			cfg.temp_max_c = live.cfg.temp_max_c;
			cfg.temp_min_c = live.cfg.temp_min_c;
			cfg.temp_hyst_c = live.cfg.temp_hyst_c;
			cfg.weight_rate_kg = live.cfg.weight_rate_kg;
			cfg.weight_window_s = live.cfg.weight_window_s;
			cfg.weight_max_kg = live.cfg.weight_max_kg;
		}
		pthread_mutex_unlock(&live.mu);
		if (do_reset) {
			printf("Restablecimiento de fabrica pedido desde la web\n");
			break;
		}
		if (reload) {
			char d[256]; /* the event keeps the first 127 characters */

			nodes[0].rules[0].limit = cfg.temp_max_c;
			nodes[0].rules[0].hysteresis = cfg.temp_hyst_c;
			nodes[0].rules[1].limit = cfg.temp_min_c;
			nodes[0].rules[1].hysteresis = cfg.temp_hyst_c;
			snprintf(d, sizeof(d), "ajustes desde la web: %s / %s, temp %.1f-%.1f C, peso: brusco %.2f kg en %.0f s, "
				 "exceso %.2f kg", cfg.apiary, cfg.hive, cfg.temp_min_c, cfg.temp_max_c, cfg.weight_rate_kg,
				 cfg.weight_window_s, cfg.weight_max_kg);
			event(db, "apisensd", "config", d);
		}

		/* E6: a 1-s tick. Each node has its own due time: the temperature every
		 * poll_s; the weight every poll_s, or every SCALE_FAST_S while a scale
		 * wizard measures (and then nothing else goes to that node).
		 */
		bool full_cycle = false;
		double now_s = ap_web_now_mono_s();

		for (int i = 0; i < AP_LIVE_NODES && !stop; i++) {
			double every = (i == 1 && scale_fast()) ? SCALE_FAST_S : (double)cfg.poll_s;

			if (now_s < due_s[i]) {
				continue;
			}
			poll_one(acq, db, &nodes[i], i, &cfg);
			due_s[i] = (now_s - due_s[i] > every) ? now_s + every : due_s[i] + every;
			if (i == 1 && !scale_fast() && !stop) {
				tare_step(acq, db, &nodes[1]);
			}
			full_cycle |= i == 0 || nodes[0].addr[0] == '\0';
		}
		scale_tick(acq, db, &nodes[1]);
		(void)ap_notify("WATCHDOG=1"); /* the loop is alive (F10) */
		if (!full_cycle) {
			goto sleep_tick;
		}
		cms = (ap_web_now_mono_s() - c0) * 1000.0;
		if (metrics_on) {
			struct ap_metrics m;

			ap_metrics_sample(&m, &prev, dbpath);
			prev = m;
			pthread_mutex_lock(&live.mu);
			live.metrics = m;
			pthread_mutex_unlock(&live.mu);
		}
		pthread_mutex_lock(&live.mu);
		live.cycles++;
		if (cms > live.max_cycle_ms) {
			live.max_cycle_ms = cms;
		}
		pthread_mutex_unlock(&live.mu);
		if (ap_web_now_mono_s() >= next_summary_s) {
			summary(cms);
			next_summary_s += SUMMARY_S;
		}
		if (cycles > 0) {
			cycles--;
		}
sleep_tick:
		next.tv_sec += 1;
		while (!stop && cycles != 0 &&
		       clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL) == EINTR) {
		}
		struct timespec now;

		clock_gettime(CLOCK_MONOTONIC, &now);
		if (now.tv_sec > next.tv_sec + 2) { /* fell behind: don't burst */
			next = now;
		}
	}

	(void)ap_notify("STOPPING=1");
	ap_http_stop(http);
	ap_store_close(web.db);
	if (do_reset) {
		/* F9, RF-10: the user's data goes (history, settings, the
		 * "configured" flag, a pending Wi-Fi key, the hive's reference weight
		 * and the last precision report); the kit stays (config, PSK, Thread
		 * network, firmware, the scale's calibration in the node). systemd
		 * starts us again (Restart=always) in installation mode with an empty base.
		 */
		char wal[512], shm[512];
		const char *wipe[] = { dbpath, wal, shm, user_conf, flag, wifi_req, sc.ref_path, sc.csv_path };
		size_t left = 0;

		ap_store_close(db);
		snprintf(wal, sizeof(wal), "%s-wal", dbpath);
		snprintf(shm, sizeof(shm), "%s-shm", dbpath);
		(void)ap_factory_reset(wipe, sizeof(wipe) / sizeof(wipe[0]), &left);
		if (reset_req) { /* ask the root helper to put the label's Wi-Fi key back */
			FILE *f = fopen(reset_req, "w");

			if (f == NULL || fputs("reset\n", f) < 0 || fclose(f) != 0) {
				printf("ERROR no se pudo pedir la clave Wi-Fi de la etiqueta (%s)\n", reset_req);
			}
		}
		ap_acq_close(acq);
		printf("RESTABLECIDO DE FABRICA: historial, ajustes y bandera borrados (%zu sin borrar); "
		       "el servicio se reinicia en modo instalacion\n", left);
		return left ? 1 : 0;
	}
	event(db, "apisensd", "service", stop ? "detenido por senal" : "fin de ciclos");
	ap_store_close(db);
	ap_acq_close(acq);
	printf("apisensd detenido\n");
	return 0;
}
