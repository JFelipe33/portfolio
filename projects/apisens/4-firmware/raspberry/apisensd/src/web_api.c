#include <arpa/inet.h>
#include <ctype.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#include "apisens/web_api.h"

double ap_web_now_mono_s(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static int64_t now_wall_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_REALTIME, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void json_reply(struct ap_http_resp *resp)
{
	resp->status = 200;
	resp->content_type = "application/json; charset=utf-8";
	resp->no_cache = true;
}

#define TECH_COOKIE "apisens_tech"

/* The browser carries a valid technician session cookie */
static bool is_tech(struct ap_web *w, const struct ap_http_req *req)
{
	char tok[AP_AUTH_TOKEN_LEN + 1];

	return ap_http_cookie(req->cookie, TECH_COOKIE, tok, sizeof(tok)) != NULL &&
	       ap_auth_check(&w->auth, tok, ap_web_now_mono_s());
}

/* Captive portal (F8, S-01): true when Host is a DNS name (a phone checking
 * for Internet: connectivitycheck.gstatic.com, captive.apple.com, ...) and not
 * an IP literal, "localhost" or a ".local" name. "" (HTTP/1.0) is not a name.
 */
bool ap_web_host_is_foreign(const char *host)
{
	char h[128];
	struct in_addr a4;
	size_t n;

	if (host == NULL || host[0] == '\0' || host[0] == '[') {
		return false;
	}
	snprintf(h, sizeof(h), "%s", host);
	h[strcspn(h, ":")] = '\0'; /* drop ":port" */
	for (char *c = h; *c; c++) {
		*c = (char)tolower((unsigned char)*c);
	}
	n = strlen(h);
	if (n == 0 || inet_pton(AF_INET, h, &a4) == 1 || strcmp(h, "localhost") == 0 ||
	    (n > 6 && strcmp(h + n - 6, ".local") == 0)) {
		return false;
	}
	return true;
}

static void status(struct ap_web *w, struct ap_http_resp *resp)
{
	struct ap_live *l = w->live;
	struct ap_buf *b = &resp->body;
	double now = ap_web_now_mono_s();
	int alerts = 0;

	pthread_mutex_lock(&l->mu);
	ap_buf_printf(b, "{\"apiary\":");
	ap_buf_json_str(b, l->apiary);
	ap_buf_printf(b, ",\"hive\":");
	ap_buf_json_str(b, l->hive);
	ap_buf_printf(b, ",\"configured\":%s,\"now_ms\":%lld,\"uptime_s\":%.0f,\"poll_s\":%u,\"boot_id\":",
		      l->configured ? "true" : "false", (long long)now_wall_ms(), now - l->started_mono_s,
		      l->poll_s);
	ap_buf_json_str(b, l->boot_id);
	ap_buf_printf(b, ",\"nodes\":[");
	for (int i = 0; i < l->n_nodes; i++) {
		struct ap_live_node *n = &l->nodes[i];
		double age = n->have_value ? now - n->value_mono_s : -1;
		bool fresh = n->have_value && age >= 0 && age <= n->max_age_s;

		ap_buf_printf(b, "%s{\"kind\":", i ? "," : "");
		ap_buf_json_str(b, n->kind);
		ap_buf_printf(b, ",\"unit\":");
		ap_buf_json_str(b, n->unit);
		ap_buf_printf(b, ",\"installed\":%s,\"state\":", n->addr[0] ? "true" : "false");
		ap_buf_json_str(b, ap_node_state_str(n->state));
		if (n->have_value && isfinite(n->value)) {
			ap_buf_printf(b, ",\"value\":%.3f,\"value_ms\":%lld,\"age_s\":%.0f", n->value,
				      (long long)n->value_wall_ms, age);
		} else {
			ap_buf_printf(b, ",\"value\":null,\"value_ms\":null,\"age_s\":null");
		}
		ap_buf_printf(b, ",\"fresh\":%s,\"led_alert\":%s,\"problem\":", fresh ? "true" : "false",
			      n->led_alert_confirmed ? "true" : "false");
		ap_buf_json_str(b, n->last_problem);
		ap_buf_printf(b, ",\"alerts\":[");
		for (int k = 0; k < n->n_rules; k++) {
			ap_buf_printf(b, "%s{\"name\":", k ? "," : "");
			ap_buf_json_str(b, n->rule_name[k]);
			ap_buf_printf(b, ",\"active\":%s}", n->alert_active[k] ? "true" : "false");
			alerts += n->alert_active[k];
		}
		ap_buf_printf(b, "]}");
	}
	ap_buf_printf(b, "],\"active_alerts\":%d}", alerts);
	pthread_mutex_unlock(&l->mu);
	json_reply(resp);
}

static bool open_db(struct ap_web *w)
{
	if (w->db == NULL && ap_store_open(w->db_path, &w->db) != 0) {
		w->db = NULL;
	}
	return w->db != NULL;
}

static long query_long(const struct ap_http_req *req, const char *key, long def, long max)
{
	char v[16];
	char *end;
	long n;

	if (ap_http_query(req->query, key, v, sizeof(v)) == NULL) {
		return def;
	}
	n = strtol(v, &end, 10);
	if (end == v || *end != '\0' || n < 1) {
		return def;
	}
	return n > max ? max : n;
}

static void readings(struct ap_web *w, const struct ap_http_req *req, struct ap_http_resp *resp)
{
	char kind[16];
	long limit = query_long(req, "limit", 120, 2000);
	struct ap_reading_row *rows;
	int n;

	if (ap_http_query(req->query, "kind", kind, sizeof(kind)) == NULL ||
	    (strcmp(kind, "temp") != 0 && strcmp(kind, "weight") != 0)) {
		resp->status = 400;
		return;
	}
	if (!open_db(w)) {
		resp->status = 503;
		return;
	}
	rows = calloc((size_t)limit, sizeof(*rows));
	if (rows == NULL) {
		resp->status = 500;
		return;
	}
	n = ap_store_last_readings(w->db, kind, rows, (size_t)limit);
	if (n < 0) {
		free(rows);
		resp->status = 500;
		return;
	}
	ap_buf_printf(&resp->body, "{\"kind\":");
	ap_buf_json_str(&resp->body, kind);
	ap_buf_printf(&resp->body, ",\"points\":[");
	for (int i = n - 1; i >= 0; i--) { /* oldest first, for charts */
		ap_buf_printf(&resp->body, "%s[%lld,%.4f]", i == n - 1 ? "" : ",",
			      (long long)rows[i].wall_ms, rows[i].value);
	}
	ap_buf_printf(&resp->body, "]}");
	free(rows);
	json_reply(resp);
}

static void events(struct ap_web *w, const struct ap_http_req *req, struct ap_http_resp *resp)
{
	long limit = query_long(req, "limit", 20, 200);
	struct ap_event_row *rows;
	int n;

	if (!open_db(w)) {
		resp->status = 503;
		return;
	}
	rows = calloc((size_t)limit, sizeof(*rows));
	if (rows == NULL) {
		resp->status = 500;
		return;
	}
	n = ap_store_last_events(w->db, rows, (size_t)limit);
	if (n < 0) {
		free(rows);
		resp->status = 500;
		return;
	}
	ap_buf_printf(&resp->body, "{\"events\":[");
	for (int i = 0; i < n; i++) {
		ap_buf_printf(&resp->body, "%s{\"t\":%lld,\"node\":", i ? "," : "",
			      (long long)rows[i].wall_ms);
		ap_buf_json_str(&resp->body, rows[i].node);
		ap_buf_printf(&resp->body, ",\"kind\":");
		ap_buf_json_str(&resp->body, rows[i].kind);
		ap_buf_printf(&resp->body, ",\"detail\":");
		ap_buf_json_str(&resp->body, rows[i].detail);
		ap_buf_printf(&resp->body, "}");
	}
	ap_buf_printf(&resp->body, "]}");
	free(rows);
	json_reply(resp);
}

static void num_or_null(struct ap_buf *b, const char *key, double v, const char *fmt)
{
	ap_buf_printf(b, ",\"%s\":", key);
	if (isfinite(v)) {
		ap_buf_printf(b, fmt, v);
	} else {
		ap_buf_printf(b, "null");
	}
}

static void metrics(struct ap_web *w, struct ap_http_resp *resp)
{
	struct ap_live *l = w->live;
	struct ap_buf *b = &resp->body;
	const struct ap_metrics *m = &l->metrics;
	double now = ap_web_now_mono_s();

	pthread_mutex_lock(&l->mu);
	ap_buf_printf(b, "{\"enabled\":%s,\"valid\":%s", l->metrics_enabled ? "true" : "false",
		      m->valid ? "true" : "false");
	ap_buf_printf(b, ",\"sample_ms_ago\":%.0f", m->valid ? (now - m->mono_s) * 1000 : -1);
	num_or_null(b, "cpu_pct", m->cpu_pct, "%.1f");
	num_or_null(b, "proc_cpu_pct", m->proc_cpu_pct, "%.2f");
	ap_buf_printf(b, ",\"ncpu\":%u,\"load\":[%.2f,%.2f,%.2f],\"uptime_s\":%.0f", m->ncpu, m->load1,
		      m->load5, m->load15, m->uptime_s);
	num_or_null(b, "soc_temp_c", m->soc_temp_c, "%.1f");
	ap_buf_printf(b, ",\"mem\":{\"total_kb\":%llu,\"avail_kb\":%llu,\"swap_total_kb\":%llu,"
			 "\"swap_free_kb\":%llu}",
		      (unsigned long long)m->mem.total_kb, (unsigned long long)m->mem.avail_kb,
		      (unsigned long long)m->mem.swap_total_kb, (unsigned long long)m->mem.swap_free_kb);
	ap_buf_printf(b, ",\"proc\":{\"rss_kb\":%llu,\"rss_peak_kb\":%llu,\"threads\":%u}",
		      (unsigned long long)m->rss_kb, (unsigned long long)m->rss_peak_kb, m->threads);
	ap_buf_printf(b, ",\"disk\":{\"total_b\":%llu,\"free_b\":%llu,\"db_b\":%llu}",
		      (unsigned long long)m->disk_total_b, (unsigned long long)m->disk_free_b,
		      (unsigned long long)m->db_bytes);
	ap_buf_printf(b, ",\"ifs\":[");
	for (int i = 0; i < AP_MAX_IFS; i++) {
		const struct ap_if_snapshot *s = &m->ifs[i];

		ap_buf_printf(b, "%s{\"name\":", i ? "," : "");
		ap_buf_json_str(b, s->name);
		ap_buf_printf(b, ",\"present\":%s,\"operstate\":", s->present ? "true" : "false");
		ap_buf_json_str(b, s->operstate);
		ap_buf_printf(b, ",\"rx_bytes\":%llu,\"rx_packets\":%llu,\"rx_errs\":%llu,\"rx_drop\":%llu,"
				 "\"tx_bytes\":%llu,\"tx_packets\":%llu,\"tx_errs\":%llu,\"tx_drop\":%llu,"
				 "\"rx_bps\":%.1f,\"tx_bps\":%.1f}",
			      (unsigned long long)s->dev.rx_bytes, (unsigned long long)s->dev.rx_packets,
			      (unsigned long long)s->dev.rx_errs, (unsigned long long)s->dev.rx_drop,
			      (unsigned long long)s->dev.tx_bytes, (unsigned long long)s->dev.tx_packets,
			      (unsigned long long)s->dev.tx_errs, (unsigned long long)s->dev.tx_drop,
			      s->rx_bps, s->tx_bps);
	}
	ap_buf_printf(b, "],\"ports\":[");
	for (int i = 0; i < m->n_socks; i++) {
		ap_buf_printf(b, "%s{\"proto\":\"%s%s\",\"port\":%u,\"apisensd\":%s}", i ? "," : "",
			      m->socks[i].proto == 6 ? "tcp" : "udp", m->socks[i].v6 ? "6" : "",
			      m->socks[i].port, m->sock_mine[i] ? "true" : "false");
	}
	ap_buf_printf(b, "],\"otbr_running\":%s,\"wpan0\":", m->otbr_running ? "true" : "false");
	ap_buf_json_str(b, m->ifs[1].operstate);
	ap_buf_printf(b, ",\"cycles\":%llu,\"max_cycle_ms\":%.0f", (unsigned long long)l->cycles,
		      l->max_cycle_ms);
	num_or_null(b, "sample_ms", m->sample_ms, "%.2f");
	ap_buf_printf(b, ",\"nodes\":[");
	for (int i = 0; i < l->n_nodes; i++) {
		const struct ap_live_node *n = &l->nodes[i];

		ap_buf_printf(b, "%s{\"kind\":", i ? "," : "");
		ap_buf_json_str(b, n->kind);
		ap_buf_printf(b, ",\"installed\":%s,\"state\":", n->addr[0] ? "true" : "false");
		ap_buf_json_str(b, ap_node_state_str(n->state));
		ap_buf_printf(b, ",\"health\":");
		if (n->have_health) {
			ap_buf_printf(b, "{\"batt_mv\":%.0f,\"rssi_dbm\":%.0f,\"up_s\":%.0f,\"hsfail\":%.0f,"
					 "\"ver\":",
				      n->batt_mv, n->rssi_dbm, n->up_s, n->hsfail);
			ap_buf_json_str(b, n->ver);
			ap_buf_printf(b, ",\"reboots\":%u,\"age_s\":%.0f}", n->reboots,
				      (now_wall_ms() - n->health_wall_ms) / 1000.0);
		} else {
			ap_buf_printf(b, "null");
		}
		ap_buf_printf(b, "}");
	}
	ap_buf_printf(b, "]}");
	pthread_mutex_unlock(&l->mu);
	json_reply(resp);
}

/* ---------- bring-up (F8) ---------- */

static bool clock_synced(void)
{
	return access("/run/systemd/timesync/synchronized", F_OK) == 0;
}

static void json_error(struct ap_http_resp *resp, int status, const char *msg)
{
	resp->status = status;
	resp->content_type = "application/json; charset=utf-8";
	resp->no_cache = true;
	ap_buf_printf(&resp->body, "{\"ok\":false,\"error\":");
	ap_buf_json_str(&resp->body, msg);
	ap_buf_printf(&resp->body, "}");
}

static void setup_get(struct ap_web *w, struct ap_http_resp *resp)
{
	struct ap_live *l = w->live;
	struct ap_buf *b = &resp->body;

	pthread_mutex_lock(&l->mu);
	ap_buf_printf(b, "{\"configured\":%s,\"apiary\":", l->configured ? "true" : "false");
	ap_buf_json_str(b, l->cfg.apiary);
	ap_buf_printf(b, ",\"hive\":");
	ap_buf_json_str(b, l->cfg.hive);
	ap_buf_printf(b, ",\"temp_max_c\":%g,\"temp_min_c\":%g,\"temp_hyst_c\":%g,"
			 "\"weight_rate_kg\":%g,\"weight_window_s\":%g,\"weight_max_kg\":%g",
		      l->cfg.temp_max_c, l->cfg.temp_min_c, l->cfg.temp_hyst_c, l->cfg.weight_rate_kg,
		      l->cfg.weight_window_s, l->cfg.weight_max_kg);
	pthread_mutex_unlock(&l->mu);
	ap_buf_printf(b, ",\"clock_synced\":%s,\"now_ms\":%lld}", clock_synced() ? "true" : "false",
		      (long long)now_wall_ms());
	json_reply(resp);
}

/* One form field into a double; absent keeps the old value. -1 if present but bad. */
static int form_double(const char *body, const char *key, double *v)
{
	char s[32], *end;
	double d;

	if (ap_http_query(body, key, s, sizeof(s)) == NULL) {
		return 0;
	}
	d = strtod(s, &end);
	if (end == s || *end != '\0' || !isfinite(d)) {
		return -1;
	}
	*v = d;
	return 0;
}

static void setup_post(struct ap_web *w, const struct ap_http_req *req, struct ap_http_resp *resp)
{
	struct ap_live *l = w->live;
	struct ap_config c;
	char text[AP_CFG_TEXT];

	pthread_mutex_lock(&l->mu);
	c = l->cfg;
	pthread_mutex_unlock(&l->mu);
	if (ap_http_query(req->body, "apiary", text, sizeof(text)) != NULL) {
		snprintf(c.apiary, sizeof(c.apiary), "%s", text);
	}
	if (ap_http_query(req->body, "hive", text, sizeof(text)) != NULL) {
		snprintf(c.hive, sizeof(c.hive), "%s", text);
	}
	if (form_double(req->body, "temp_max_c", &c.temp_max_c) || form_double(req->body, "temp_min_c", &c.temp_min_c) ||
	    form_double(req->body, "temp_hyst_c", &c.temp_hyst_c) ||
	    form_double(req->body, "weight_rate_kg", &c.weight_rate_kg) ||
	    form_double(req->body, "weight_window_s", &c.weight_window_s) ||
	    form_double(req->body, "weight_max_kg", &c.weight_max_kg)) {
		json_error(resp, 400, "Algún número no es válido.");
		return;
	}
	if (ap_config_check(&c) != 0) {
		json_error(resp, 400,
			   "Revise los datos: los nombres no pueden estar vacíos ni llevar '#', la "
			   "temperatura mínima debe ser menor que la máxima y los valores de peso, mayores que 0.");
		return;
	}
	if (ap_config_save_user(w->user_conf, &c) != 0) {
		json_error(resp, 500, "No se pudo guardar la configuración en el equipo.");
		return;
	}
	pthread_mutex_lock(&l->mu);
	l->cfg = c;
	l->reload = true;
	snprintf(l->apiary, sizeof(l->apiary), "%s", c.apiary);
	snprintf(l->hive, sizeof(l->hive), "%s", c.hive);
	pthread_mutex_unlock(&l->mu);
	ap_buf_printf(&resp->body, "{\"ok\":true}");
	json_reply(resp);
}

/* RF-14: take the phone's clock when the Pi has nothing better, and never move
 * the clock to before data already stored.
 */
static void time_post(struct ap_web *w, const struct ap_http_req *req, struct ap_http_resp *resp)
{
	char s[24], *end;
	long long phone;
	int64_t now = now_wall_ms(), newest_ok;
	const char *why = NULL;
	bool set = false;

	if (ap_http_query(req->body, "ms", s, sizeof(s)) == NULL ||
	    (phone = strtoll(s, &end, 10), end == s || *end != '\0')) {
		json_error(resp, 400, "Falta la hora del celular.");
		return;
	}
	if (clock_synced()) {
		why = "la hora del equipo ya está sincronizada por la red";
	} else if (llabs(phone - now) <= 30000) {
		why = "la hora del equipo ya coincide con la del celular";
	} else if (open_db(w) && (newest_ok = ap_store_next_wall_ms(w->db, phone)) != phone) {
		why = "la hora del celular es anterior a datos ya guardados; no se cambia";
	} else {
		struct timespec ts = { .tv_sec = (time_t)(phone / 1000), .tv_nsec = (long)(phone % 1000) * 1000000 };

		if (clock_settime(CLOCK_REALTIME, &ts) == 0) {
			set = true;
			why = "hora tomada del celular";
		} else {
			why = "el servicio no tiene permiso para cambiar la hora";
		}
	}
	ap_buf_printf(&resp->body, "{\"ok\":true,\"set\":%s,\"diff_s\":%.0f,\"reason\":", set ? "true" : "false",
		      (phone - now) / 1000.0);
	ap_buf_json_str(&resp->body, why);
	ap_buf_printf(&resp->body, "}");
	json_reply(resp);
}

/* Names, details and hints are in the beekeeper's words (S-01); "raw" keeps the
 * technical cause and is only sent to a technician session.
 */
struct check {
	const char *name;
	int level; /* 0 ok, 1 warning (does not block), 2 failure (blocks) */
	char detail[128];
	const char *hint;
	char raw[96];
};

static int run_selftest(struct ap_web *w, struct check *ck, int cap, bool finish)
{
	struct ap_live *l = w->live;
	int n = 0;
	struct ap_event_row e = { 0 };
	struct statvfs v;

	pthread_mutex_lock(&l->mu);
	{
		bool radio = l->metrics_enabled ? (l->metrics.otbr_running && l->metrics.ifs[1].present)
						: access("/sys/class/net/wpan0", F_OK) == 0;

		ck[n] = (struct check){ "Radio de los sensores", radio ? 0 : 2, "",
					"Apague y encienda el equipo. Si sigue igual, llame a soporte.", "" };
		snprintf(ck[n].detail, sizeof(ck[n].detail), "%s", radio ? "funciona" : "no responde");
		snprintf(ck[n].raw, sizeof(ck[n].raw), "otbr-agent %s, wpan0 %s",
			 l->metrics.otbr_running ? "en marcha" : "detenido",
			 l->metrics.ifs[1].present ? l->metrics.ifs[1].operstate : "ausente");
		n++;
	}
	for (int i = 0; i < l->n_nodes && n < cap - 3; i++) {
		struct ap_live_node *nd = &l->nodes[i];
		bool is_temp = strcmp(nd->kind, "temp") == 0;

		if (!nd->addr[0]) {
			continue;
		}
		ck[n].name = is_temp ? "Sensor de temperatura" : "Báscula (peso)";
		snprintf(ck[n].raw, sizeof(ck[n].raw), "%s [%s] estado %s%s%s", nd->kind, nd->addr,
			 ap_node_state_str(nd->state), nd->last_problem[0] ? ": " : "", nd->last_problem);
		if (nd->state == AP_NODE_OK) {
			ck[n].level = 0;
			if (is_temp) {
				snprintf(ck[n].detail, sizeof(ck[n].detail), "mide %.1f °C", nd->value);
			} else {
				snprintf(ck[n].detail, sizeof(ck[n].detail), "mide %.2f kg", nd->value);
			}
			ck[n].hint = "";
		} else if (nd->state == AP_NODE_NO_DATA) {
			ck[n].level = 1;
			snprintf(ck[n].detail, sizeof(ck[n].detail), "conectado, pero todavía no mide");
			ck[n].hint = is_temp ? "Revise que la sonda esté bien conectada al sensor."
					     : "La báscula necesita calibración: llame a soporte. Puede terminar igual.";
		} else {
			ck[n].level = 2;
			snprintf(ck[n].detail, sizeof(ck[n].detail), "%s",
				 nd->state == AP_NODE_UNKNOWN ? "todavía no contesta" : "no contesta");
			ck[n].hint = "Revise que el sensor esté enchufado (luz encendida) y a menos de 10 m del "
				     "equipo; espere un minuto y pulse «Repetir prueba».";
		}
		n++;
	}
	pthread_mutex_unlock(&l->mu);

	/* Only "Terminar" (POST) leaves a row; a GET checks the base can take a
	 * write transaction without writing anything.
	 */
	ck[n] = (struct check){ "Memoria del historial", 2, "",
				"Apague y encienda el equipo. Si sigue igual, llame a soporte.", "" };
	snprintf(ck[n].raw, sizeof(ck[n].raw), "SQLite %s", w->db_path);
	if (open_db(w)) {
		int wr;

		if (finish) {
			snprintf(e.node, sizeof(e.node), "apisensd");
			snprintf(e.kind, sizeof(e.kind), "selftest");
			snprintf(e.detail, sizeof(e.detail), "autoprueba del asistente (Terminar)");
			e.wall_ms = ap_store_next_wall_ms(w->db, now_wall_ms());
			wr = ap_store_add_event(w->db, &e);
		} else {
			wr = ap_store_check_writable(w->db);
		}
		if (wr == 0) {
			ck[n].level = 0;
			snprintf(ck[n].detail, sizeof(ck[n].detail), "funciona");
		}
	}
	if (ck[n].level) {
		snprintf(ck[n].detail, sizeof(ck[n].detail), "no se puede guardar");
	}
	n++;

	{
		time_t t = time(NULL);
		struct tm tm;
		bool plausible = localtime_r(&t, &tm) && tm.tm_year + 1900 >= 2026;

		ck[n] = (struct check){ "Fecha y hora", clock_synced() || plausible ? 0 : 2, "",
					"Abra esta página desde su celular: el equipo toma la hora del celular.", "" };
		snprintf(ck[n].detail, sizeof(ck[n].detail), "%02d/%02d/%04d %02d:%02d", tm.tm_mday, tm.tm_mon + 1,
			 tm.tm_year + 1900, tm.tm_hour, tm.tm_min);
		snprintf(ck[n].raw, sizeof(ck[n].raw), "%s",
			 clock_synced() ? "sincronizada por red (timesyncd)" : "sin red de hora");
		n++;
	}

	ck[n] = (struct check){ "Espacio para el historial", 2, "",
				"La memoria del equipo está llena: llame a soporte.", "" };
	if (statvfs(w->db_path, &v) == 0 || statvfs("/", &v) == 0) {
		double free_mb = (double)v.f_bavail * v.f_frsize / (1024 * 1024);

		ck[n].level = free_mb >= 100 ? 0 : 2;
		snprintf(ck[n].detail, sizeof(ck[n].detail), "%s", free_mb >= 100 ? "suficiente" : "casi lleno");
		snprintf(ck[n].raw, sizeof(ck[n].raw), "%.0f MiB libres", free_mb);
	}
	n++;
	return n;
}

static void selftest(struct ap_web *w, const struct ap_http_req *req, struct ap_http_resp *resp,
		     bool finish)
{
	struct check ck[8];
	int n = run_selftest(w, ck, 8, finish), worst = 0;
	struct ap_buf *b = &resp->body;
	bool done = false, configured, tech = is_tech(w, req);

	for (int i = 0; i < n; i++) {
		worst = ck[i].level > worst ? ck[i].level : worst;
	}
	if (finish && worst < 2) {
		done = ap_set_configured(w->flag_path) == 0;
		if (done) {
			pthread_mutex_lock(&w->live->mu);
			w->live->configured = true;
			pthread_mutex_unlock(&w->live->mu);
		}
	}
	pthread_mutex_lock(&w->live->mu);
	configured = w->live->configured; /* the device's state, after this call */
	pthread_mutex_unlock(&w->live->mu);
	/* "configured": the device is configured; "finished": this call set the flag */
	ap_buf_printf(b, "{\"ok\":%s,\"blocking\":%s,\"configured\":%s,\"finished\":%s,\"checks\":[",
		      worst < 2 ? "true" : "false", worst >= 2 ? "true" : "false",
		      configured ? "true" : "false", done ? "true" : "false");
	for (int i = 0; i < n; i++) {
		ap_buf_printf(b, "%s{\"name\":", i ? "," : "");
		ap_buf_json_str(b, ck[i].name);
		ap_buf_printf(b, ",\"level\":%d,\"detail\":", ck[i].level);
		ap_buf_json_str(b, ck[i].detail);
		ap_buf_printf(b, ",\"hint\":");
		ap_buf_json_str(b, ck[i].level ? ck[i].hint : "");
		if (tech) {
			ap_buf_printf(b, ",\"raw\":");
			ap_buf_json_str(b, ck[i].raw);
		}
		ap_buf_printf(b, "}");
	}
	ap_buf_printf(b, "]}");
	json_reply(resp);
	if (finish && worst >= 2) {
		resp->status = 409; /* the wizard shows what to fix */
	}
}

/* ---------- beekeeper's alerts (F8, S-01) ---------- */

/* node_state detail = "<state> (<why>)"; true if it is a failure the beekeeper sees */
static bool node_failure(const char *detail, const char **text)
{
	if (strncmp(detail, "unreachable", 11) == 0) {
		*text = "sin conexión";
		return true;
	}
	if (strncmp(detail, "no_data", 7) == 0) {
		*text = "sin medición";
		return true;
	}
	return false;
}

/* rows are newest first. A failure is shown as raised; an "ok" only when the
 * node's previous state (the next older node_state row) was a failure, so a
 * service start does not show a false «de nuevo conectado».
 */
static bool node_alert_text(const struct ap_event_row *rows, int n, int i, char *what, size_t cap,
			    bool *raised)
{
	const char *sensor = strcmp(rows[i].node, "temp") == 0 ? "temperatura" : "peso";
	const char *fail;

	if (node_failure(rows[i].detail, &fail)) {
		snprintf(what, cap, "sensor de %s %s", sensor, fail);
		*raised = true;
		return true;
	}
	if (strncmp(rows[i].detail, "ok", 2) != 0) {
		return false;
	}
	for (int k = i + 1; k < n; k++) {
		if (strcmp(rows[k].kind, "node_state") != 0 || strcmp(rows[k].node, rows[i].node) != 0) {
			continue;
		}
		if (!node_failure(rows[k].detail, &fail)) {
			return false;
		}
		snprintf(what, cap, "sensor de %s de nuevo %s", sensor,
			 strcmp(fail, "sin conexión") == 0 ? "conectado" : "con medición");
		*raised = false;
		return true;
	}
	return false;
}

static void alerts(struct ap_web *w, struct ap_http_resp *resp)
{
	struct ap_event_row rows[200];
	int n, shown = 0;

	if (!open_db(w)) {
		resp->status = 503;
		return;
	}
	n = ap_store_last_events(w->db, rows, sizeof(rows) / sizeof(rows[0]));
	if (n < 0) {
		resp->status = 500;
		return;
	}
	ap_buf_printf(&resp->body, "{\"alerts\":[");
	for (int i = 0; i < n && shown < 10; i++) {
		bool raised = strcmp(rows[i].kind, "alert_raised") == 0;
		bool node_ev = false;
		char what[80];

		if (strcmp(rows[i].kind, "node_state") == 0) {
			/* Plan tema 4: a node that stops answering (or answers without a
			 * measurement) is shown to the beekeeper too, and so is its return */
			if (!node_alert_text(rows, n, i, what, sizeof(what), &raised)) {
				continue;
			}
			node_ev = true;
		} else if (!raised && strcmp(rows[i].kind, "alert_cleared") != 0) {
			continue;
		} else {
			/* detail = "<rule name>: <value> ..."; the page only needs the rule */
			snprintf(what, sizeof(what), "%s", rows[i].detail);
			what[strcspn(what, ":")] = '\0';
		}
		ap_buf_printf(&resp->body, "%s{\"t\":%lld,\"node\":", shown ? "," : "",
			      (long long)rows[i].wall_ms);
		ap_buf_json_str(&resp->body, rows[i].node);
		ap_buf_printf(&resp->body, ",\"raised\":%s,\"what\":", raised ? "true" : "false");
		ap_buf_json_str(&resp->body, what);
		ap_buf_printf(&resp->body, "%s}", node_ev ? ",\"node_event\":true" : "");
		shown++;
	}
	ap_buf_printf(&resp->body, "]}");
	json_reply(resp);
}

/* ---------- the device's own Wi-Fi (F8) ---------- */

/* "ApiSens-" + the last 4 hex digits of wlan0's MAC, as tools/ap_test.sh names it */
static void wifi_ssid(struct ap_web *w, char *out, size_t cap)
{
	char mac[32] = "";
	FILE *f = w->wifi_ifaddr ? fopen(w->wifi_ifaddr, "r") : NULL;
	char hex[16] = "";
	size_t k = 0;

	if (f) {
		if (fgets(mac, sizeof(mac), f) == NULL) {
			mac[0] = '\0';
		}
		fclose(f);
	}
	for (const char *c = mac; *c && k < sizeof(hex) - 1; c++) {
		if (isxdigit((unsigned char)*c)) {
			hex[k++] = (char)toupper((unsigned char)*c);
		}
	}
	hex[k] = '\0';
	snprintf(out, cap, "ApiSens-%s", k >= 4 ? hex + k - 4 : "XXXX");
}

static void wifi_get(struct ap_web *w, struct ap_http_resp *resp)
{
	char ssid[32];

	wifi_ssid(w, ssid, sizeof(ssid));
	ap_buf_printf(&resp->body, "{\"ssid\":");
	ap_buf_json_str(&resp->body, ssid);
	ap_buf_printf(&resp->body, ",\"can_change\":%s}", w->wifi_request ? "true" : "false");
	json_reply(resp);
}

/* WPA2 passphrase: 8 to 63 printable ASCII characters */
bool ap_web_wifi_key_ok(const char *k)
{
	size_t n = k ? strlen(k) : 0;

	if (n < 8 || n > 63) {
		return false;
	}
	for (size_t i = 0; i < n; i++) {
		if ((unsigned char)k[i] < 0x20 || (unsigned char)k[i] > 0x7e) {
			return false;
		}
	}
	return true;
}

/* apisensd has no right to touch the network: it leaves the new key in a
 * private file that a root helper (apisens-ap-key.path) applies and deletes.
 */
static void wifi_post(struct ap_web *w, const struct ap_http_req *req, struct ap_http_resp *resp)
{
	char key[80], key2[80], tmp[512];
	int fd, ok;
	struct ap_event_row e = { 0 };

	if (w->wifi_request == NULL) {
		json_error(resp, 403, "Este equipo no permite cambiar la clave desde la página.");
		return;
	}
	if (ap_http_query(req->body, "key", key, sizeof(key)) == NULL || !ap_web_wifi_key_ok(key)) {
		json_error(resp, 400, "La clave debe tener entre 8 y 63 letras, números o signos (sin tildes ni ñ).");
		memset(key, 0, sizeof(key));
		return;
	}
	if (ap_http_query(req->body, "key2", key2, sizeof(key2)) == NULL || strcmp(key, key2) != 0) {
		json_error(resp, 400, "Las dos claves no coinciden.");
		memset(key, 0, sizeof(key));
		memset(key2, 0, sizeof(key2));
		return;
	}
	memset(key2, 0, sizeof(key2));
	snprintf(tmp, sizeof(tmp), "%s.tmp", w->wifi_request);
	fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	ok = fd >= 0 && write(fd, key, strlen(key)) == (ssize_t)strlen(key) && write(fd, "\n", 1) == 1 &&
	     fsync(fd) == 0;
	if (fd >= 0) {
		ok = close(fd) == 0 && ok;
	}
	memset(key, 0, sizeof(key));
	if (!ok || rename(tmp, w->wifi_request) != 0) {
		unlink(tmp);
		json_error(resp, 500, "No se pudo guardar la clave nueva.");
		return;
	}
	if (open_db(w)) {
		snprintf(e.node, sizeof(e.node), "apisensd");
		snprintf(e.kind, sizeof(e.kind), "wifi_key");
		snprintf(e.detail, sizeof(e.detail), "cambio de la clave Wi-Fi pedido desde la web");
		e.wall_ms = ap_store_next_wall_ms(w->db, now_wall_ms());
		(void)ap_store_add_event(w->db, &e);
	}
	ap_buf_printf(&resp->body, "{\"ok\":true}");
	json_reply(resp);
}

/* ---------- factory reset (F9, RF-10, ADR-006) ---------- */

/* Only flags it: the poll loop owns the database and does the wipe, after this
 * answer has reached the phone. The word must be typed: no reset by accident.
 */
static void reset_post(struct ap_web *w, const struct ap_http_req *req, struct ap_http_resp *resp)
{
	char word[16] = "";

	(void)ap_http_query(req->body, "confirm", word, sizeof(word));
	for (char *c = word; *c; c++) {
		*c = (char)toupper((unsigned char)*c);
	}
	if (strcmp(word, "BORRAR") != 0) {
		json_error(resp, 400, "Para borrar todo, escriba BORRAR en el recuadro.");
		return;
	}
	pthread_mutex_lock(&w->live->mu);
	w->live->reset = true;
	pthread_mutex_unlock(&w->live->mu);
	ap_buf_printf(&resp->body, "{\"ok\":true}");
	json_reply(resp);
}

/* ---------- «Ajustar cero» (E5) ---------- */

static const char *tare_st_str(int st)
{
	static const char *const s[] = { "idle", "measuring", "saved", "unstable", "cancelled", "failed" };

	return st >= 0 && st < 6 ? s[st] : "none";
}

static void tare_get(struct ap_web *w, struct ap_http_resp *resp)
{
	struct ap_live *l = w->live;
	struct ap_live_tare *t = &l->tare;
	struct ap_buf *b = &resp->body;

	pthread_mutex_lock(&l->mu);
	ap_buf_printf(b, "{\"pending\":");
	ap_buf_json_str(b, t->request == AP_TARE_REQ_START ? "start"
			   : t->request == AP_TARE_REQ_CANCEL ? "cancel" : "");
	ap_buf_printf(b, ",\"following\":%s,\"unconfirmed\":%s,\"have\":%s,\"state\":",
		      t->following ? "true" : "false", t->unconfirmed ? "true" : "false",
		      t->have ? "true" : "false");
	ap_buf_json_str(b, tare_st_str(t->have ? t->st : -1));
	ap_buf_printf(b, ",\"id\":%u,\"windows\":%u,\"need\":%u,\"max\":%u", t->id, t->n, t->need, t->max);
	num_or_null(b, "sd_uv", t->sd, "%.2f");
	num_or_null(b, "trend_uv", t->tr, "%.2f");
	num_or_null(b, "sd_max_uv", t->sdx, "%.2f");
	num_or_null(b, "trend_max_uv", t->trx, "%.2f");
	num_or_null(b, "r0_uv", t->r0, "%.2f");
	num_or_null(b, "prev_uv", t->prev, "%.2f");
	num_or_null(b, "new_uv", t->nw, "%.2f");
	num_or_null(b, "k_uv_per_kg", t->k, "%.3f");
	ap_buf_printf(b, ",\"note\":");
	ap_buf_json_str(b, t->note);
	ap_buf_printf(b, ",\"node_ms\":%lld,\"weight_installed\":%s}", (long long)t->wall_ms,
		      l->n_nodes > 1 && l->nodes[1].addr[0] ? "true" : "false");
	pthread_mutex_unlock(&l->mu);
	json_reply(resp);
}

/* Only flags it: the poll loop owns the CoAP session. Starting needs the word
 * VACIA, as the reset needs BORRAR: the page asks for it after the beekeeper
 * confirms the platform is empty.
 */
static void tare_post(struct ap_web *w, const struct ap_http_req *req, struct ap_http_resp *resp,
		      bool start)
{
	struct ap_live *l = w->live;
	char word[16] = "";
	bool busy;

	if (start) {
		(void)ap_http_query(req->body, "confirm", word, sizeof(word));
		for (char *c = word; *c; c++) {
			*c = (char)toupper((unsigned char)*c);
		}
		if (strcmp(word, "VACIA") != 0) {
			json_error(resp, 400, "Confirme que la plataforma está vacía.");
			return;
		}
	}
	pthread_mutex_lock(&l->mu);
	if (l->n_nodes < 2 || l->nodes[1].addr[0] == '\0') {
		pthread_mutex_unlock(&l->mu);
		json_error(resp, 409, "No hay báscula instalada.");
		return;
	}
	busy = start && ((l->tare.following && l->tare.have && l->tare.st == 1) ||
			 (l->scale.mode != 0 && !l->scale.done));
	if (!busy) {
		l->tare.request = start ? AP_TARE_REQ_START : AP_TARE_REQ_CANCEL;
		snprintf(l->tare.note, sizeof(l->tare.note), "%s",
			 start ? "pedido enviado a la báscula" : "cancelación enviada a la báscula");
	}
	pthread_mutex_unlock(&l->mu);
	if (busy) {
		json_error(resp, 409, "Ya hay un ajuste de cero o un asistente de calibración en curso.");
		return;
	}
	ap_buf_printf(&resp->body, "{\"ok\":true}");
	json_reply(resp);
}

/* ---------- «Calibración de la báscula» (E6) ---------- */

static void json_num(struct ap_buf *b, const char *key, double v, const char *fmt, bool comma)
{
	ap_buf_printf(b, "%s\"%s\":", comma ? "," : "", key);
	if (isfinite(v)) {
		ap_buf_printf(b, fmt, v);
	} else {
		ap_buf_printf(b, "null");
	}
}

static void scale_get(struct ap_web *w, struct ap_http_resp *resp)
{
	static const char *const modes[] = { "", "usuario", "desarrollador", "referencia" };
	struct ap_live *l = w->live;
	struct ap_live_scale *s = &l->scale;
	struct ap_buf *b = &resp->body;

	pthread_mutex_lock(&l->mu);
	ap_buf_printf(b, "{\"mode\":");
	ap_buf_json_str(b, s->mode >= 0 && s->mode < 4 ? modes[s->mode] : "");
	ap_buf_printf(b, ",\"phase\":%d,\"measuring\":%s,\"paused\":%s,\"done\":%s,\"result\":%d,\"title\":",
		      s->phase, s->measuring ? "true" : "false", s->paused ? "true" : "false",
		      s->done ? "true" : "false", s->result);
	ap_buf_json_str(b, s->title);
	ap_buf_printf(b, ",\"prompt\":");
	ap_buf_json_str(b, s->prompt);
	ap_buf_printf(b, ",\"note\":");
	ap_buf_json_str(b, s->note);
	ap_buf_printf(b, ",\"windows\":%d,\"need\":%d,\"max_windows\":%d", s->windows, s->need, s->max_windows);
	json_num(b, "sd_g", s->sd_g, "%.1f", true);
	json_num(b, "trend_g", s->trend_g, "%.1f", true);
	json_num(b, "sd_max_g", s->sd_max_g, "%.1f", true);
	json_num(b, "trend_max_g", s->trend_max_g, "%.1f", true);
	json_num(b, "live_g", s->live_g, "%.1f", true);
	json_num(b, "act_r0_uv", s->act_r0, "%.3f", true);
	json_num(b, "act_k", s->act_k, "%.4f", true);
	json_num(b, "cand_r0_uv", s->cand_r0, "%.3f", true);
	json_num(b, "cand_k", s->cand_k, "%.4f", true);
	json_num(b, "cal_mass_g", s->cal_mass_g, "%.0f", true);
	json_num(b, "cur_mass_g", s->cur_mass_g, "%.0f", true);
	ap_buf_printf(b, ",\"cycle\":%d,\"cycles_per_mass\":%d,\"mass_idx\":%d,\"masses_g\":[", s->cur_cycle,
		      s->cycles_per_mass, s->mass_idx);
	for (int i = 0; i < s->n_masses && i < 6; i++) {
		ap_buf_printf(b, "%s%.0f", i ? "," : "", s->masses_g[i]);
	}
	ap_buf_printf(b, "],\"rows\":[");
	for (int i = 0; i < s->n_rows && i < AP_SCALE_ROWS; i++) {
		const struct ap_scale_row *r = &s->rows[i];

		ap_buf_printf(b, "%s{\"kind\":\"%c\",\"mass_g\":%.0f,\"cycle\":%d,\"cal\":%s", i ? "," : "", r->kind,
			      r->mass_g, r->cycle, r->cal_mass ? "true" : "false");
		json_num(b, "zero_g", r->zero_g, "%.1f", true);
		json_num(b, "load_g", r->load_g, "%.1f", true);
		json_num(b, "ret_g", r->ret_g, "%.1f", true);
		json_num(b, "err_g", r->err_g, "%.1f", true);
		json_num(b, "shift_g", r->shift_g, "%.1f", true);
		if (r->kind == 'd') { /* Modo Desarrollador only: diagnostics in uV */
			json_num(b, "zero_uv", r->zero_uv, "%.2f", true);
			json_num(b, "load_uv", r->load_uv, "%.2f", true);
			json_num(b, "ret_uv", r->ret_uv, "%.2f", true);
			json_num(b, "sd_uv", r->sd_uv, "%.2f", true);
			json_num(b, "trend_uv", r->trend_uv, "%.2f", true);
			json_num(b, "r0_uv", r->r0_uv, "%.3f", true);
			json_num(b, "k", r->k, "%.4f", true);
		}
		ap_buf_printf(b, ",\"t_load_ms\":%lld}", (long long)r->t_load_ms);
	}
	ap_buf_printf(b, "]");
	json_num(b, "ref_cand_kg", s->ref_cand_kg, "%.3f", true);
	ap_buf_printf(b, ",\"ref\":{\"have\":%s", s->ref_have ? "true" : "false");
	json_num(b, "kg", s->ref_have ? s->ref_kg : NAN, "%.3f", true);
	ap_buf_printf(b, ",\"wall_ms\":%lld", (long long)s->ref_wall_ms);
	json_num(b, "diff_kg", s->ref_diff_kg, "%.3f", true);
	ap_buf_printf(b, ",\"alert\":%s,\"placed_hint\":%s", s->ref_alert ? "true" : "false",
		      s->placed_hint ? "true" : "false");
	json_num(b, "dev_kg", s->dev_kg, "%.2f", true);
	json_num(b, "hold_s", s->hold_s, "%.0f", true);
	json_num(b, "jump_s", s->jump_s, "%.0f", true);
	json_num(b, "max_kg", s->max_kg, "%.2f", true);
	json_num(b, "step_delta_kg", s->step_delta_kg, "%.3f", true);
	ap_buf_printf(b, ",\"over_alert\":%s,\"step_alert\":%s", s->over_alert ? "true" : "false",
		      s->step_alert ? "true" : "false");
	ap_buf_printf(b, ",\"provisional\":true}");
	ap_buf_printf(b, ",\"pending\":%s,\"weight_installed\":%s}", s->cmd[0] ? "true" : "false",
		      l->n_nodes > 1 && l->nodes[1].addr[0] ? "true" : "false");
	pthread_mutex_unlock(&l->mu);
	json_reply(resp);
}

static void scale_post(struct ap_web *w, const struct ap_http_req *req, struct ap_http_resp *resp)
{
	static const char *const ok_actions[] = { "usuario", "desarrollador", "referencia", "next", "verify",
						  "finish", "save", "retry", "cancel", "close", "dismiss",
						  "sin_referencia" };
	struct ap_live *l = w->live;
	char act[16] = "", num[24] = "", cal[24] = "", list[64] = "";
	bool known = false, busy;

	(void)ap_http_query(req->body, "action", act, sizeof(act));
	for (size_t i = 0; i < sizeof(ok_actions) / sizeof(ok_actions[0]); i++) {
		known |= strcmp(act, ok_actions[i]) == 0;
	}
	if (!known) {
		json_error(resp, 400, "Acción no válida.");
		return;
	}
	(void)ap_http_query(req->body, "mass_g", num, sizeof(num));
	(void)ap_http_query(req->body, "cal_g", cal, sizeof(cal));
	(void)ap_http_query(req->body, "masses", list, sizeof(list));
	pthread_mutex_lock(&l->mu);
	busy = l->tare.following && (strcmp(act, "usuario") == 0 || strcmp(act, "desarrollador") == 0 ||
				     strcmp(act, "referencia") == 0);
	if (!busy) {
		snprintf(l->scale.cmd, sizeof(l->scale.cmd), "%s", act);
		l->scale.cmd_mass_g = num[0] ? strtod(num, NULL) : NAN;
		l->scale.cmd_cal_g = cal[0] ? strtod(cal, NULL) : NAN;
		snprintf(l->scale.cmd_list, sizeof(l->scale.cmd_list), "%s", list);
	}
	pthread_mutex_unlock(&l->mu);
	if (busy) {
		json_error(resp, 409, "Espere a que termine «Ajustar cero».");
		return;
	}
	ap_buf_printf(&resp->body, "{\"ok\":true}");
	json_reply(resp);
}

static void scale_csv(struct ap_http_resp *resp)
{
	FILE *f = fopen(ap_scale_csv_path(), "r");
	char line[256];

	if (f == NULL) {
		resp->status = 404;
		return;
	}
	while (fgets(line, sizeof(line), f)) {
		ap_buf_printf(&resp->body, "%s", line);
	}
	fclose(f);
	resp->status = 200;
	resp->content_type = "text/csv; charset=utf-8";
	resp->no_cache = true;
}

/* ---------- technician (F8) ---------- */

static void tech_get(struct ap_web *w, const struct ap_http_req *req, struct ap_http_resp *resp)
{
	ap_buf_printf(&resp->body, "{\"enabled\":%s,\"tech\":%s}", w->auth.enabled ? "true" : "false",
		      is_tech(w, req) ? "true" : "false");
	json_reply(resp);
}

static void tech_login(struct ap_web *w, const struct ap_http_req *req, struct ap_http_resp *resp)
{
	char pin[32] = "", tok[AP_AUTH_TOKEN_LEN + 1];
	double now = ap_web_now_mono_s();
	enum ap_auth_result r;

	(void)ap_http_query(req->body, "pin", pin, sizeof(pin));
	r = ap_auth_login(&w->auth, pin, now, tok);
	memset(pin, 0, sizeof(pin));
	switch (r) {
	case AP_AUTH_OK:
		snprintf(resp->set_cookie, sizeof(resp->set_cookie),
			 TECH_COOKIE "=%s; Path=/; HttpOnly; SameSite=Strict; Max-Age=%d", tok, (int)AP_AUTH_TTL_S);
		ap_buf_printf(&resp->body, "{\"ok\":true}");
		json_reply(resp);
		break;
	case AP_AUTH_LOCKED: {
		char m[96];

		snprintf(m, sizeof(m), "Demasiados intentos. Espere %.0f s.", ap_auth_lock_left(&w->auth, now) + 0.5);
		json_error(resp, 429, m);
		break;
	}
	case AP_AUTH_DISABLED:
		json_error(resp, 403, "El acceso técnico no está activado en este equipo.");
		break;
	default:
		json_error(resp, 401, "PIN incorrecto.");
	}
}

static void tech_logout(struct ap_web *w, const struct ap_http_req *req, struct ap_http_resp *resp)
{
	char tok[AP_AUTH_TOKEN_LEN + 1];

	if (ap_http_cookie(req->cookie, TECH_COOKIE, tok, sizeof(tok)) != NULL) {
		ap_auth_logout(&w->auth, tok);
	}
	snprintf(resp->set_cookie, sizeof(resp->set_cookie),
		 TECH_COOKIE "=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0");
	ap_buf_printf(&resp->body, "{\"ok\":true}");
	json_reply(resp);
}

void ap_web_handle(const struct ap_http_req *req, struct ap_http_resp *resp, void *ctx)
{
	struct ap_web *w = ctx;
	bool post = strcmp(req->method, "POST") == 0;

	/* captive portal: any name (a phone's Internet check) goes to the page */
	if (!post && ap_web_host_is_foreign(req->host)) {
		resp->status = 302;
		snprintf(resp->location, sizeof(resp->location), "http://%s:%u/",
			 req->local_ip[0] && !strchr(req->local_ip, ':') ? req->local_ip : "10.42.0.1",
			 req->local_port ? req->local_port : 8080u);
		resp->no_cache = true;
		return;
	}
	if (post) {
		if (strcmp(req->path, "/api/setup") == 0) {
			setup_post(w, req, resp);
		} else if (strcmp(req->path, "/api/time") == 0) {
			time_post(w, req, resp);
		} else if (strcmp(req->path, "/api/setup/finish") == 0) {
			selftest(w, req, resp, true);
		} else if (strcmp(req->path, "/api/wifi/key") == 0) {
			wifi_post(w, req, resp);
		} else if (strcmp(req->path, "/api/tech/login") == 0) {
			tech_login(w, req, resp);
		} else if (strcmp(req->path, "/api/tech/logout") == 0) {
			tech_logout(w, req, resp);
		} else if (strcmp(req->path, "/api/reset") == 0) {
			reset_post(w, req, resp);
		} else if (strcmp(req->path, "/api/tare/start") == 0) {
			tare_post(w, req, resp, true);
		} else if (strcmp(req->path, "/api/tare/cancel") == 0) {
			tare_post(w, req, resp, false);
		} else if (strcmp(req->path, "/api/scale") == 0) {
			scale_post(w, req, resp);
		} else {
			resp->status = 405;
		}
		return;
	}
	if (strcmp(req->path, "/api/setup") == 0) {
		setup_get(w, resp);
	} else if (strcmp(req->path, "/api/selftest") == 0) {
		selftest(w, req, resp, false);
	} else if (strcmp(req->path, "/api/status") == 0) {
		status(w, resp);
	} else if (strcmp(req->path, "/api/readings") == 0) {
		readings(w, req, resp);
	} else if (strcmp(req->path, "/api/alerts") == 0) {
		alerts(w, resp);
	} else if (strcmp(req->path, "/api/wifi") == 0) {
		wifi_get(w, resp);
	} else if (strcmp(req->path, "/api/tech") == 0) {
		tech_get(w, req, resp);
	} else if (strcmp(req->path, "/api/tare") == 0) {
		tare_get(w, resp);
	} else if (strcmp(req->path, "/api/scale") == 0) {
		scale_get(w, resp);
	} else if (strcmp(req->path, "/api/scale/report.csv") == 0) {
		scale_csv(resp);
	} else if (strcmp(req->path, "/api/metrics") == 0 || strcmp(req->path, "/api/events") == 0) {
		if (!is_tech(w, req)) {
			json_error(resp, 401, "Solo para el técnico: ingrese el PIN.");
		} else if (req->path[5] == 'm') {
			metrics(w, resp);
		} else {
			events(w, req, resp);
		}
	} else if (strncmp(req->path, "/api/", 5) == 0) {
		resp->status = 404;
	} else if (strcmp(req->path, "/") == 0) {
		ap_http_static(w->docroot, "index.html", resp);
	} else {
		ap_http_static(w->docroot, req->path + 1, resp);
	}
}
