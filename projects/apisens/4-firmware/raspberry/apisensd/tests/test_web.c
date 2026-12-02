/* U-10 (F8, after S-01): web routes for the beekeeper and the technician.
 * Captive-portal redirect for foreign Host names, technician-only routes
 * (401 without the PIN cookie, 200 with it), login/logout, plain-language
 * self-test without technical detail for the beekeeper, the alerts-only list,
 * and the Wi-Fi key request file. Calls ap_web_handle directly with a
 * throwaway SQLite base (needs libsqlite3-dev, like U-06).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "apisens/web_api.h"
#include "minitest.h"

static char dir[] = "/tmp/apisens_u10_XXXXXX";
static char db[128], req_file[256], mac[128], pin[128];
static struct ap_live live = { .mu = PTHREAD_MUTEX_INITIALIZER };
static struct ap_web web;

static int call(const char *raw, struct ap_http_resp *resp)
{
	struct ap_http_req r;

	memset(resp, 0, sizeof(*resp));
	resp->status = 500;
	if (ap_http_parse(raw, strlen(raw), &r) != 0) {
		return -1;
	}
	const char *body = strstr(raw, "\r\n\r\n");

	if (body) {
		snprintf(r.body, sizeof(r.body), "%s", body + 4);
		r.body_len = strlen(r.body);
	}
	snprintf(r.local_ip, sizeof(r.local_ip), "10.42.0.1");
	ap_web_handle(&r, resp, &web);
	if (resp->body.data == NULL) {
		ap_buf_printf(&resp->body, "%s", "");
	}
	return resp->status;
}

static void put(const char *path, const char *text)
{
	FILE *f = fopen(path, "w");

	if (f) {
		fputs(text, f);
		fclose(f);
	}
}

TEST(host_names)
{
	CHECK(ap_web_host_is_foreign("connectivitycheck.gstatic.com"));
	CHECK(ap_web_host_is_foreign("captive.apple.com"));
	CHECK(ap_web_host_is_foreign("www.msftconnecttest.com:80"));
	CHECK(!ap_web_host_is_foreign("10.42.0.1:8080"));
	CHECK(!ap_web_host_is_foreign("192.168.137.152:8080"));
	CHECK(!ap_web_host_is_foreign("[fd6a::1]:8080"));
	CHECK(!ap_web_host_is_foreign("localhost:8080"));
	CHECK(!ap_web_host_is_foreign("Bernando.LOCAL:8080"));
	CHECK(!ap_web_host_is_foreign(""));
	CHECK(!ap_web_host_is_foreign(NULL));
}

TEST(wifi_key_rules)
{
	CHECK(ap_web_wifi_key_ok("colmena2026"));
	CHECK(ap_web_wifi_key_ok("12345678"));
	CHECK(!ap_web_wifi_key_ok("1234567"));
	CHECK(!ap_web_wifi_key_ok("contraseña1")); /* ñ is not ASCII */
	CHECK(!ap_web_wifi_key_ok(NULL));
	CHECK(!ap_web_wifi_key_ok("0123456789012345678901234567890123456789012345678901234567890123"));
}

TEST(captive_redirect)
{
	struct ap_http_resp r;

	CHECK_EQ_INT(call("GET /generate_204 HTTP/1.1\r\nHost: connectivitycheck.gstatic.com\r\n\r\n", &r), 302);
	CHECK_STR(r.location, "http://10.42.0.1:8080/");
	ap_buf_free(&r.body);
	CHECK_EQ_INT(call("GET /hotspot-detect.html HTTP/1.1\r\nHost: captive.apple.com\r\n\r\n", &r), 302);
	ap_buf_free(&r.body);
	CHECK_EQ_INT(call("GET /api/status HTTP/1.1\r\nHost: 10.42.0.1:8080\r\n\r\n", &r), 200);
	CHECK(strstr(r.body.data, "\"configured\":") != NULL);
	ap_buf_free(&r.body);
}

TEST(technician_routes)
{
	struct ap_http_resp r;
	char raw[512], cookie[200];
	char *p;

	CHECK_EQ_INT(call("GET /api/metrics HTTP/1.1\r\nHost: 10.42.0.1:8080\r\n\r\n", &r), 401);
	ap_buf_free(&r.body);
	CHECK_EQ_INT(call("GET /api/events HTTP/1.1\r\n\r\n", &r), 401);
	ap_buf_free(&r.body);
	CHECK_EQ_INT(call("GET /api/tech HTTP/1.1\r\n\r\n", &r), 200);
	CHECK(strstr(r.body.data, "\"enabled\":true,\"tech\":false") != NULL);
	ap_buf_free(&r.body);
	CHECK_EQ_INT(call("POST /api/tech/login HTTP/1.1\r\n\r\npin=111111", &r), 401);
	CHECK(r.set_cookie[0] == '\0');
	ap_buf_free(&r.body);
	CHECK_EQ_INT(call("POST /api/tech/login HTTP/1.1\r\n\r\npin=905214", &r), 200);
	CHECK(strncmp(r.set_cookie, "apisens_tech=", 13) == 0);
	CHECK(strstr(r.set_cookie, "HttpOnly") != NULL);
	snprintf(cookie, sizeof(cookie), "%s", r.set_cookie);
	cookie[strcspn(cookie, ";")] = '\0';
	ap_buf_free(&r.body);
	snprintf(raw, sizeof(raw), "GET /api/metrics HTTP/1.1\r\nCookie: x=1; %s\r\n\r\n", cookie);
	CHECK_EQ_INT(call(raw, &r), 200);
	ap_buf_free(&r.body);
	snprintf(raw, sizeof(raw), "GET /api/events HTTP/1.1\r\nCookie: %s\r\n\r\n", cookie);
	CHECK_EQ_INT(call(raw, &r), 200);
	ap_buf_free(&r.body);
	snprintf(raw, sizeof(raw), "GET /api/selftest HTTP/1.1\r\nCookie: %s\r\n\r\n", cookie);
	CHECK_EQ_INT(call(raw, &r), 200);
	CHECK(strstr(r.body.data, "\"raw\":") != NULL); /* technician sees the cause */
	ap_buf_free(&r.body);
	CHECK_EQ_INT(call("GET /api/selftest HTTP/1.1\r\n\r\n", &r), 200);
	CHECK(strstr(r.body.data, "\"raw\":") == NULL); /* the beekeeper does not */
	CHECK(strstr(r.body.data, "Radio de los sensores") != NULL);
	CHECK(strstr(r.body.data, "Thread") == NULL && strstr(r.body.data, "MiB") == NULL);
	ap_buf_free(&r.body);
	snprintf(raw, sizeof(raw), "POST /api/tech/logout HTTP/1.1\r\nCookie: %s\r\n\r\n", cookie);
	CHECK_EQ_INT(call(raw, &r), 200);
	CHECK(strstr(r.set_cookie, "Max-Age=0") != NULL);
	ap_buf_free(&r.body);
	p = strchr(cookie, '=');
	CHECK(p != NULL);
	snprintf(raw, sizeof(raw), "GET /api/metrics HTTP/1.1\r\nCookie: %s\r\n\r\n", cookie);
	CHECK_EQ_INT(call(raw, &r), 401); /* the old token no longer works */
	ap_buf_free(&r.body);
}

TEST(alerts_only)
{
	struct ap_http_resp r;
	struct ap_store *s = NULL;
	struct ap_event_row e = { 0 };
	const char *kinds[] = { "node_state", "alert_raised", "led", "alert_cleared" };
	const char *details[] = { "ok (dato valido)", "temperatura alta: 38.400 C (limite 38.000)",
				  "LED del nodo en alerta", "temperatura alta: 37.400 C (limite 38.000)" };

	CHECK_EQ_INT(ap_store_open(db, &s), 0);
	for (int i = 0; i < 4; i++) {
		snprintf(e.node, sizeof(e.node), "temp");
		snprintf(e.kind, sizeof(e.kind), "%s", kinds[i]);
		snprintf(e.detail, sizeof(e.detail), "%s", details[i]);
		e.wall_ms = 1000 + i;
		CHECK_EQ_INT(ap_store_add_event(s, &e), 0);
	}
	ap_store_close(s);
	CHECK_EQ_INT(call("GET /api/alerts HTTP/1.1\r\n\r\n", &r), 200);
	CHECK(strstr(r.body.data, "{\"t\":1003,\"node\":\"temp\",\"raised\":false,\"what\":\"temperatura alta\"}") != NULL);
	CHECK(strstr(r.body.data, "{\"t\":1001,\"node\":\"temp\",\"raised\":true,\"what\":\"temperatura alta\"}") != NULL);
	CHECK(strstr(r.body.data, "LED") == NULL && strstr(r.body.data, "node_state") == NULL);
	ap_buf_free(&r.body);
}

/* Plan tema 4: a node that fails, and its return, reach «Avisos recientes» */
TEST(node_alerts)
{
	struct ap_http_resp r;
	struct ap_store *s = NULL;
	struct ap_event_row e = { 0 };
	const char *nodes[] = { "weight", "weight", "weight", "temp", "temp", "temp" };
	const char *details[] = { "ok (dato valido)", "unreachable (timeout)", "ok (dato valido)",
				  "ok (dato valido)", "no_data (5.03)", "ok (dato valido)" };

	CHECK_EQ_INT(ap_store_open(db, &s), 0);
	for (int i = 0; i < 6; i++) {
		snprintf(e.node, sizeof(e.node), "%s", nodes[i]);
		snprintf(e.kind, sizeof(e.kind), "node_state");
		snprintf(e.detail, sizeof(e.detail), "%s", details[i]);
		e.wall_ms = 2000 + i;
		CHECK_EQ_INT(ap_store_add_event(s, &e), 0);
	}
	ap_store_close(s);
	CHECK_EQ_INT(call("GET /api/alerts HTTP/1.1\r\n\r\n", &r), 200);
	CHECK(strstr(r.body.data, "{\"t\":2001,\"node\":\"weight\",\"raised\":true,"
				  "\"what\":\"sensor de peso sin conexión\",\"node_event\":true}") != NULL);
	CHECK(strstr(r.body.data, "{\"t\":2002,\"node\":\"weight\",\"raised\":false,"
				  "\"what\":\"sensor de peso de nuevo conectado\",\"node_event\":true}") != NULL);
	CHECK(strstr(r.body.data, "\"t\":2004,\"node\":\"temp\",\"raised\":true,"
				  "\"what\":\"sensor de temperatura sin medición\"") != NULL);
	CHECK(strstr(r.body.data, "\"what\":\"sensor de temperatura de nuevo con medición\"") != NULL);
	/* an "ok" after another "ok" (service start) is not shown */
	CHECK(strstr(r.body.data, "\"t\":2000,") == NULL && strstr(r.body.data, "\"t\":2003,") == NULL);
	ap_buf_free(&r.body);
}

TEST(wifi_key_request)
{
	struct ap_http_resp r;
	char got[80] = "";
	struct stat st;
	FILE *f;

	CHECK_EQ_INT(call("GET /api/wifi HTTP/1.1\r\n\r\n", &r), 200);
	CHECK(strstr(r.body.data, "\"ssid\":\"ApiSens-BBBC\"") != NULL);
	ap_buf_free(&r.body);
	CHECK_EQ_INT(call("POST /api/wifi/key HTTP/1.1\r\n\r\nkey=corta&key2=corta", &r), 400);
	ap_buf_free(&r.body);
	CHECK_EQ_INT(call("POST /api/wifi/key HTTP/1.1\r\n\r\nkey=colmena2026&key2=colmena2027", &r), 400);
	ap_buf_free(&r.body);
	CHECK(access(req_file, F_OK) != 0);
	CHECK_EQ_INT(call("POST /api/wifi/key HTTP/1.1\r\n\r\nkey=colmena+2026&key2=colmena+2026", &r), 200);
	ap_buf_free(&r.body);
	CHECK_EQ_INT(stat(req_file, &st), 0);
	CHECK_EQ_INT((int)(st.st_mode & 0777), 0600);
	f = fopen(req_file, "r");
	if (f) {
		if (fgets(got, sizeof(got), f) == NULL) {
			got[0] = '\0';
		}
		fclose(f);
	}
	CHECK_STR(got, "colmena 2026\n");
	unlink(req_file);
}

/* F9 (RF-10): the reset needs the word; the web only flags it */
TEST(factory_reset_request)
{
	struct ap_http_resp r;

	live.reset = false;
	CHECK_EQ_INT(call("POST /api/reset HTTP/1.1\r\n\r\n", &r), 400);
	ap_buf_free(&r.body);
	CHECK_EQ_INT(call("POST /api/reset HTTP/1.1\r\n\r\nconfirm=SI", &r), 400);
	ap_buf_free(&r.body);
	CHECK_EQ_INT(call("GET /api/reset HTTP/1.1\r\n\r\n", &r), 404); /* never by GET */
	ap_buf_free(&r.body);
	CHECK(!live.reset);
	CHECK_EQ_INT(call("POST /api/reset HTTP/1.1\r\n\r\nconfirm=borrar", &r), 200);
	CHECK(strstr(r.body.data, "\"ok\":true") != NULL);
	ap_buf_free(&r.body);
	CHECK(live.reset);
	live.reset = false;
}

/* E6: defined in apisensd.c, which this test does not link */
const char *ap_scale_csv_path(void)
{
	return "/nonexistent/precision.csv";
}

/* E5 «Ajustar cero»: the web only leaves a request for the poll loop */
TEST(tare_request)
{
	struct ap_http_resp r;

	live.tare.request = AP_TARE_REQ_NONE;
	CHECK_EQ_INT(call("POST /api/tare/start HTTP/1.1\r\n\r\nconfirm=VACIA", &r), 409); /* no scale */
	ap_buf_free(&r.body);
	live.n_nodes = 2;
	snprintf(live.nodes[1].addr, sizeof(live.nodes[1].addr), "fd00::1");
	CHECK_EQ_INT(call("POST /api/tare/start HTTP/1.1\r\n\r\n", &r), 400); /* not confirmed */
	ap_buf_free(&r.body);
	CHECK_EQ_INT(call("GET /api/tare/start HTTP/1.1\r\n\r\n", &r), 404); /* never by GET */
	ap_buf_free(&r.body);
	CHECK_EQ_INT((int)live.tare.request, (int)AP_TARE_REQ_NONE);
	CHECK_EQ_INT(call("POST /api/tare/start HTTP/1.1\r\n\r\nconfirm=vacia", &r), 200);
	ap_buf_free(&r.body);
	CHECK_EQ_INT((int)live.tare.request, (int)AP_TARE_REQ_START);
	CHECK_EQ_INT(call("GET /api/tare HTTP/1.1\r\n\r\n", &r), 200);
	CHECK(strstr(r.body.data, "\"pending\":\"start\"") != NULL);
	ap_buf_free(&r.body);
	live.tare.request = AP_TARE_REQ_NONE;
	live.tare.following = true;
	live.tare.have = true;
	live.tare.st = 1; /* measuring: a second start is refused, cancel is taken */
	CHECK_EQ_INT(call("POST /api/tare/start HTTP/1.1\r\n\r\nconfirm=VACIA", &r), 409);
	ap_buf_free(&r.body);
	CHECK_EQ_INT(call("POST /api/tare/cancel HTTP/1.1\r\n\r\n", &r), 200);
	ap_buf_free(&r.body);
	CHECK_EQ_INT((int)live.tare.request, (int)AP_TARE_REQ_CANCEL);
	memset(&live.tare, 0, sizeof(live.tare));
	live.nodes[1].addr[0] = '\0';
	live.n_nodes = 0;
}

int main(void)
{
	int rc;

	if (mkdtemp(dir) == NULL) {
		perror("mkdtemp");
		return 2;
	}
	snprintf(db, sizeof(db), "%s/web.db", dir);
	snprintf(req_file, sizeof(req_file), "%s/ap_key.request", dir);
	snprintf(mac, sizeof(mac), "%s/address", dir);
	snprintf(pin, sizeof(pin), "%s/tech_pin", dir);
	put(mac, "2c:cf:67:a5:bb:bc\n");
	put(pin, "905214\n");
	ap_config_defaults(&live.cfg);
	live.n_nodes = 0;
	web.live = &live;
	web.db_path = db;
	web.docroot = dir;
	web.user_conf = "/nonexistent/user.conf";
	web.flag_path = "/nonexistent/configured";
	web.wifi_request = req_file;
	web.wifi_ifaddr = mac;
	if (ap_auth_load(&web.auth, pin) != 0) {
		fprintf(stderr, "no PIN\n");
		return 2;
	}
	printf("U-10 web (apicultor, tecnico, portal, clave Wi-Fi)\n");
	RUN(host_names);
	RUN(wifi_key_rules);
	RUN(captive_redirect);
	RUN(technician_routes);
	RUN(alerts_only);
	RUN(node_alerts);
	RUN(wifi_key_request);
	RUN(factory_reset_request);
	RUN(tare_request);
	rc = MT_REPORT("U-10");
	ap_store_close(web.db);
	unlink(db);
	snprintf(req_file, sizeof(req_file), "%s-wal", db);
	unlink(req_file);
	snprintf(req_file, sizeof(req_file), "%s-shm", db);
	unlink(req_file);
	unlink(mac);
	unlink(pin);
	rmdir(dir);
	return rc;
}
