/* web_api (RF-07, RF-13): what the web page reads.
 *   GET /                 index.html from the web folder
 *   GET /<file>           static file (plain name only)
 *   GET /api/status       live state: apiary, nodes, last values, freshness, alerts
 *   GET /api/readings?kind=temp|weight&limit=N   history, oldest first (N <= 2000)
 *   GET /api/events?limit=N                      newest events first (N <= 200)
 *   GET /api/metrics      CPU, memory, disk, network RX/TX, ports, OTBR/RCP, node health (F7)
 *   GET  /api/setup       bring-up state and the user's settings (F8)
 *   POST /api/setup       save apiary, hive and thresholds (form) -> user.conf
 *   POST /api/time        ms=<phone clock>: set the Pi's clock if it has no better source
 *   GET  /api/selftest    checks with a hint for each failure
 *   POST /api/setup/finish  create the "configured" flag if the self-test passes
 *   GET  /api/alerts      recent alerts only, for the beekeeper's page (F8, S-01);
 *                         also a sensor that loses connection or measurement, and its return
 *   GET  /api/wifi        name of the device's own Wi-Fi network
 *   POST /api/wifi/key    key=<new key>: ask the root helper to change the AP key
 *   GET  /api/tech        is the technician area open, is this browser logged in
 *   POST /api/tech/login  pin=<PIN> -> session cookie; POST /api/tech/logout
 *   POST /api/reset       confirm=BORRAR: factory reset (F9, RF-10); the poll loop
 *                         deletes the user's data and exits, systemd restarts it
 *                         in installation mode
 *   GET  /api/tare        «Ajustar cero» (E5): what the weight node last said
 *   POST /api/tare/start  confirm=VACIA: ask the node for a new zero (it checks
 *                         the readings are steady before saving; k is kept)
 *   POST /api/tare/cancel cancel it before the node saves
 *   GET  /api/scale       «Calibración de la báscula» (E6): wizard state, rows, reference
 *   POST /api/scale       action=usuario|desarrollador|referencia|next|verify|finish|save|
 *                         retry|cancel|close|dismiss|quitar_referencia [mass_g=] [masses=546,687,806] [cal_g=806]
 *   GET  /api/scale/report.csv  the last Modo Desarrollador run as CSV
 * Technician only (cookie): /api/events, /api/metrics and the "raw" detail of
 * the self-test. Captive portal: a request whose Host is a name (a phone's
 * connectivity check, redirected from port 80 on the AP) gets a 302 to the page.
 * The poll loop writes struct ap_live under its mutex; the web thread only reads
 * it, and opens its own read connection to the SQLite database.
 */
#ifndef APISENS_WEB_API_H_
#define APISENS_WEB_API_H_

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

#include "apisens/auth.h"
#include "apisens/config.h"
#include "apisens/http.h"
#include "apisens/metrics.h"
#include "apisens/store.h"
#include "apisens/validate.h"

#define AP_LIVE_NODES 2
#define AP_LIVE_RULES 2

struct ap_live_node {
	char kind[16];     /* "temp" | "weight" */
	char unit[8];      /* "C" | "kg" */
	char addr[46];     /* "" = not installed */
	enum ap_node_state state;
	bool have_value;
	double value;
	int64_t value_wall_ms;
	double value_mono_s;
	uint32_t max_age_s;
	int n_rules;
	char rule_name[AP_LIVE_RULES][32];
	bool alert_active[AP_LIVE_RULES];
	bool led_alert_confirmed; /* the node's LED shows the alert (PUT /act/alert acked) */
	char last_problem[96];
	int64_t problem_wall_ms;
	/* /sys/health of the node (F7) */
	bool have_health;
	double batt_mv, rssi_dbm, up_s, hsfail;
	char ver[16];
	unsigned reboots;          /* uptime went backwards since apisensd started */
	int64_t health_wall_ms;
};

/* «Ajustar cero» (E5): the web asks, the poll loop talks to the weight node's
 * /cal/zero over CoAPS and leaves here what the node last said.
 */
enum ap_tare_req { AP_TARE_REQ_NONE = 0, AP_TARE_REQ_START, AP_TARE_REQ_CANCEL };

struct ap_live_tare {
	enum ap_tare_req request; /* web -> poll loop, cleared when sent */
	bool following;           /* a job was started: keep asking until it ends */
	bool unconfirmed;         /* the last exchange got no answer: ask again */
	bool have;                /* at least one status from the node */
	int st;                   /* node state: 0 idle, 1 measuring, 2 saved, 3 unstable,
				   * 4 cancelled, 5 failed; -1 = none yet */
	unsigned id, n, need, max;
	double sd, tr, sdx, trx;  /* uV */
	double r0, prev, nw, k;   /* tare in use, before, measured; factor (uV, uV/kg) */
	char note[128];           /* what the loop last did, for the page */
	int64_t wall_ms;          /* when the node last answered */
};

/* «Calibración de la báscula» (E6): the wizards (Modo Usuario, Modo
 * Desarrollador, nueva referencia) run in the poll loop; the web reads this
 * snapshot and leaves commands in cmd[] (see apisensd.c for the phases).
 */
#define AP_SCALE_ROWS 40

struct ap_scale_row {
	char kind;            /* 'c' calibration mass and 'v' verification (Usuario),
			       * 'd' precision run (Desarrollador) */
	double mass_g;
	int cycle;
	bool cal_mass;        /* this mass calibrated the scale */
	double zero_g;        /* empty platform before placing */
	double load_g;        /* with the mass (Usuario: estimated with the candidate) */
	double ret_g;         /* empty again after removing it */
	double err_g;         /* load - mass */
	double shift_g;       /* ret - zero: how far the zero moved */
	int64_t t_zero_ms, t_load_ms, t_ret_ms;
	/* Modo Desarrollador diagnostics (uV, the calibration of the series) */
	double zero_uv, load_uv, ret_uv;
	double sd_uv, trend_uv;   /* worst window sd and spread of the cycle's three readings */
	double r0_uv, k;          /* tare (uV) and factor (uV/kg) used */
};

struct ap_live_scale {
	int mode;             /* 0 none, 1 usuario, 2 desarrollador, 3 referencia */
	int phase;
	char title[64];
	char prompt[240];
	char note[200];
	bool measuring, paused, done;
	int windows, max_windows, need;
	double sd_g, trend_g, sd_max_g, trend_max_g, live_g;
	/* calibration */
	double act_r0, act_k;     /* in use on the node when the wizard started */
	double cand_r0, cand_k;   /* candidate (Modo Usuario) */
	double cal_mass_g, cur_mass_g;
	int cur_cycle, cycles_per_mass;
	double masses_g[6];
	int n_masses, mass_idx;
	int n_rows;
	struct ap_scale_row rows[AP_SCALE_ROWS];
	double ref_cand_kg;
	int result;               /* 1 done/saved, -1 cancelled, -2 failed or not confirmed */
	int64_t started_ms, finished_ms;
	/* reference of the hive (persistent, E6) */
	bool ref_have;
	double ref_kg;
	int64_t ref_wall_ms;
	bool placed_hint;         /* «Colmena colocada» to show (once) */
	bool ref_alert;
	double ref_diff_kg;
	double dev_kg, hold_s;    /* «cambio brusco»: jump (kg) and hold time (s), provisional */
	double jump_s, max_kg;    /* E8: time the jump must happen in; «exceso de peso» limit */
	bool over_alert, step_alert;
	double step_delta_kg;
	/* web -> poll loop */
	char cmd[16];
	double cmd_mass_g, cmd_cal_g;
	char cmd_list[64];
};

struct ap_live {
	pthread_mutex_t mu;
	char apiary[48], hive[48];
	unsigned poll_s;
	char boot_id[40];
	double started_mono_s;
	int n_nodes;
	struct ap_live_node nodes[AP_LIVE_NODES];
	bool metrics_enabled;
	struct ap_metrics metrics;   /* last sample (F7) */
	uint64_t cycles;
	double max_cycle_ms;         /* slowest poll cycle so far */
	/* bring-up (F8) */
	bool configured;             /* the "configured" flag exists */
	bool reload;                 /* the web saved user.conf: the poll loop re-applies cfg */
	struct ap_config cfg;        /* kit + user configuration in force */
	/* factory reset (F9) */
	bool reset;                  /* the web asked for it: the poll loop wipes and exits */
	/* zero adjustment of the scale (E5) */
	struct ap_live_tare tare;
	/* calibration wizards and reference (E6) */
	struct ap_live_scale scale;
};

struct ap_web {
	struct ap_live *live;
	const char *db_path;
	const char *docroot;
	const char *user_conf;       /* /var/lib/apisens/user.conf */
	const char *flag_path;       /* /var/lib/apisens/configured */
	struct ap_store *db; /* opened lazily by the web thread */
	struct ap_auth auth;         /* technician PIN and sessions (web thread only) */
	const char *wifi_request;    /* file the root helper watches for a new AP key */
	const char *wifi_ifaddr;     /* /sys/class/net/wlan0/address: the SSID comes from it */
};

/* ap_http_handler for struct ap_web */
void ap_web_handle(const struct ap_http_req *req, struct ap_http_resp *resp, void *ctx);

/* Captive portal: Host is a DNS name that is not ours (tests: U-10) */
bool ap_web_host_is_foreign(const char *host);
/* New Wi-Fi key acceptable for WPA2-PSK: 8-63 printable ASCII */
bool ap_web_wifi_key_ok(const char *key);

/* E6: path of the last Modo Desarrollador report (apisensd.c) */
const char *ap_scale_csv_path(void);

/* Monotonic seconds (same clock as the ap_live times) */
double ap_web_now_mono_s(void);

#endif
