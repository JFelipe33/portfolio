/* U-07 (RF-07, ADR-003): HTTP request parsing, query strings, JSON escaping,
 * static files (no way out of the web folder) and a real server on a high
 * port answering GET/HEAD and refusing the rest.
 */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "apisens/http.h"
#include "minitest.h"

#define REQ(s) ap_http_parse((s), strlen(s), &r)

TEST(parse_valid_requests)
{
	struct ap_http_req r;

	CHECK_EQ_INT(REQ("GET / HTTP/1.1\r\nHost: x\r\n\r\n"), 0);
	CHECK_STR(r.method, "GET");
	CHECK_STR(r.path, "/");
	CHECK_STR(r.query, "");
	CHECK_EQ_INT(REQ("HEAD /api/status HTTP/1.0\n\n"), 0);
	CHECK_STR(r.method, "HEAD");
	CHECK_STR(r.path, "/api/status");
	CHECK_EQ_INT(REQ("GET /api/readings?kind=temp&limit=50 HTTP/1.1\r\n\r\n"), 0);
	CHECK_STR(r.path, "/api/readings");
	CHECK_STR(r.query, "kind=temp&limit=50");
	CHECK_EQ_INT(REQ("GET /hola%20mundo HTTP/1.1\r\n\r\n"), 0);
	CHECK_STR(r.path, "/hola mundo");
	CHECK_EQ_INT(REQ("POST /api/setup HTTP/1.1\r\nContent-Length: 3\r\n\r\na=1"), 0);
	CHECK_STR(r.method, "POST");
	CHECK_EQ_INT(r.body_len, 0); /* the parser reads only the request line; serve() fills the body */
}

TEST(parse_rejects_bad_requests)
{
	struct ap_http_req r;
	char longp[400];

	CHECK_EQ_INT(REQ("PUT /api/reset HTTP/1.1\r\n\r\n"), -2);
	CHECK_EQ_INT(REQ("DELETE / HTTP/1.1\r\n\r\n"), -2);
	CHECK_EQ_INT(REQ("GET / FTP/1.0\r\n\r\n"), -1);
	CHECK_EQ_INT(REQ("GET /\r\n\r\n"), -1);
	CHECK_EQ_INT(REQ("GET / HTTP/1.1"), -1);                      /* no end of line */
	CHECK_EQ_INT(REQ("GET /../etc/passwd HTTP/1.1\r\n\r\n"), -3);
	CHECK_EQ_INT(REQ("GET /%2e%2e/etc/passwd HTTP/1.1\r\n\r\n"), -3);
	CHECK_EQ_INT(REQ("GET /a%00b HTTP/1.1\r\n\r\n"), -3);
	CHECK_EQ_INT(REQ("GET /a%zz HTTP/1.1\r\n\r\n"), -3);
	CHECK_EQ_INT(REQ("GET /a%4 HTTP/1.1\r\n\r\n"), -3);
	CHECK_EQ_INT(REQ("GET relative HTTP/1.1\r\n\r\n"), -3);
	CHECK_EQ_INT(REQ("GET /a\\b HTTP/1.1\r\n\r\n"), -3);
	memset(longp, 'a', sizeof(longp));
	memcpy(longp, "GET /", 5);
	memcpy(longp + sizeof(longp) - 13, " HTTP/1.1\r\n", 12);
	longp[sizeof(longp) - 1] = '\0';
	CHECK_EQ_INT(REQ(longp), -3);
	CHECK_EQ_INT(ap_http_parse(NULL, 0, &r), -1);
}

TEST(query_values)
{
	char v[32];

	CHECK(ap_http_query("kind=temp&limit=50", "limit", v, sizeof(v)) != NULL);
	CHECK_STR(v, "50");
	CHECK(ap_http_query("kind=temp&limit=50", "kind", v, sizeof(v)) != NULL);
	CHECK_STR(v, "temp");
	CHECK(ap_http_query("name=Colmena+7%21", "name", v, sizeof(v)) != NULL);
	CHECK_STR(v, "Colmena 7!");
	CHECK(ap_http_query("kind=temp", "kin", v, sizeof(v)) == NULL);  /* prefix is not a key */
	CHECK(ap_http_query("kind=temp", "limit", v, sizeof(v)) == NULL);
	CHECK(ap_http_query("flag&x=1", "flag", v, sizeof(v)) != NULL);
	CHECK_STR(v, "");
	CHECK(ap_http_query("x=%zz", "x", v, sizeof(v)) == NULL);
	CHECK(ap_http_query("x=aaaaaaaaaa", "x", v, 4) == NULL);           /* doesn't fit */
}

TEST(json_escaping)
{
	struct ap_buf b = { 0 };

	ap_buf_json_str(&b, "Apiario \"La Vega\"\n\\ok\x01");
	CHECK(!b.oom);
	CHECK_STR(b.data, "\"Apiario \\\"La Vega\\\"\\n\\\\ok\\u0001\"");
	ap_buf_free(&b);
	ap_buf_json_str(&b, "colmeña");  /* UTF-8 passes through */
	CHECK_STR(b.data, "\"colmeña\"");
	ap_buf_free(&b);
	ap_buf_json_str(&b, NULL);
	CHECK_STR(b.data, "\"\"");
	ap_buf_free(&b);
	for (int i = 0; i < 2000; i++) {
		ap_buf_printf(&b, "%d,", i); /* grows past the first allocation */
	}
	CHECK(!b.oom && b.len > 8000);
	ap_buf_free(&b);
}

static char docroot[] = "/tmp/apisens_u07_XXXXXX";

TEST(static_files)
{
	char p[256];
	struct ap_http_resp r = { 0 };
	FILE *f;

	snprintf(p, sizeof(p), "%s/index.html", docroot);
	f = fopen(p, "w");
	if (f) {
		fputs("<h1>ApiSens</h1>", f);
		fclose(f);
	}
	ap_http_static(docroot, "index.html", &r);
	CHECK_EQ_INT(r.status, 200);
	CHECK_STR(r.content_type, "text/html; charset=utf-8");
	CHECK_EQ_INT(r.body.len, 16);
	ap_buf_free(&r.body);
	memset(&r, 0, sizeof(r));
	ap_http_static(docroot, "../etc/passwd", &r);
	CHECK_EQ_INT(r.status, 404);
	ap_http_static(docroot, ".hidden", &r);
	CHECK_EQ_INT(r.status, 404);
	ap_http_static(docroot, "no-existe.js", &r);
	CHECK_EQ_INT(r.status, 404);
	ap_http_static(docroot, "", &r);
	CHECK_EQ_INT(r.status, 404);
	ap_buf_free(&r.body);
	unlink(p);
}

static void handler(const struct ap_http_req *req, struct ap_http_resp *resp, void *ctx)
{
	(void)ctx;
	if (strcmp(req->path, "/api/echo") == 0 && strcmp(req->method, "POST") == 0) {
		char v[64];

		resp->status = 200;
		resp->content_type = "text/plain";
		ap_buf_printf(&resp->body, "len=%zu name=%s", req->body_len,
			      ap_http_query(req->body, "name", v, sizeof(v)) ? v : "(none)");
	} else if (strcmp(req->method, "POST") == 0) {
		resp->status = 405;
	} else if (strcmp(req->path, "/api/ping") == 0) {
		resp->status = 200;
		resp->content_type = "application/json";
		resp->no_cache = true;
		ap_buf_printf(&resp->body, "{\"pong\":true}");
	} else {
		resp->status = 404;
	}
	if (strcmp(req->path, "/api/whoami") == 0) {
		resp->status = 200;
		resp->content_type = "text/plain";
		ap_buf_printf(&resp->body, "host=[%s] local=[%s]:%u cookie=[%s]", req->host, req->local_ip, req->local_port,
			      req->cookie);
	} else if (strcmp(req->path, "/go") == 0) {
		resp->status = 302;
		snprintf(resp->location, sizeof(resp->location), "http://10.42.0.1:8080/");
		snprintf(resp->set_cookie, sizeof(resp->set_cookie), "t=abc; Path=/; HttpOnly");
	} else if (strcmp(req->path, "/evil") == 0) {
		resp->status = 302;
		snprintf(resp->location, sizeof(resp->location), "http://x/\r\nX-Injected: 1");
	} else if (strcmp(req->path, "/nothing") == 0) {
		resp->status = 204;
	}
}

/* F8: Host and Cookie headers, cookies by name (portal and technician PIN) */
TEST(headers_and_cookies)
{
	struct ap_http_req r;
	char v[64];

	CHECK_EQ_INT(REQ("GET /generate_204 HTTP/1.1\r\nUser-Agent: a\r\nhost:  connectivitycheck.gstatic.com \r\n"
			 "Cookie: a=1; apisens_tech=0123abcd; b=\r\n\r\n"), 0);
	CHECK_STR(r.host, "connectivitycheck.gstatic.com");
	CHECK_STR(r.cookie, "a=1; apisens_tech=0123abcd; b=");
	CHECK(ap_http_cookie(r.cookie, "apisens_tech", v, sizeof(v)) != NULL);
	CHECK_STR(v, "0123abcd");
	CHECK(ap_http_cookie(r.cookie, "a", v, sizeof(v)) != NULL);
	CHECK_STR(v, "1");
	CHECK(ap_http_cookie(r.cookie, "b", v, sizeof(v)) != NULL); /* empty value */
	CHECK_STR(v, "");
	CHECK(ap_http_cookie(r.cookie, "apisens", v, sizeof(v)) == NULL); /* no prefix match */
	CHECK(ap_http_cookie(r.cookie, "apisens_tech", v, 4) == NULL);   /* does not fit */
	CHECK(ap_http_cookie(NULL, "a", v, sizeof(v)) == NULL);
	CHECK_EQ_INT(REQ("GET / HTTP/1.1\nHost: 10.42.0.1:8080\n\nHost: otro\n"), 0);
	CHECK_STR(r.host, "10.42.0.1:8080"); /* headers end at the blank line */
	CHECK_STR(r.cookie, "");
	CHECK_EQ_INT(REQ("GET / HTTP/1.1\r\n\r\n"), 0);
	CHECK_STR(r.host, "");
}

static int fetch(uint16_t port, const char *raw, char *out, size_t cap)
{
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port) };
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	size_t got = 0;
	ssize_t n;

	inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
	if (fd < 0 || connect(fd, (struct sockaddr *)&a, sizeof(a)) != 0) {
		if (fd >= 0) {
			close(fd);
		}
		return -1;
	}
	send(fd, raw, strlen(raw), 0);
	while (got + 1 < cap && (n = recv(fd, out + got, cap - got - 1, 0)) > 0) {
		got += (size_t)n;
	}
	out[got] = '\0';
	close(fd);
	return (int)got;
}

TEST(real_server)
{
	struct ap_http_server *s = NULL;
	char out[2048];
	uint16_t port = 18080;

	CHECK_EQ_INT(ap_http_start(port, handler, NULL, &s), 0);
	if (s == NULL) {
		return;
	}
	CHECK(fetch(port, "GET /api/ping HTTP/1.1\r\nHost: t\r\n\r\n", out, sizeof(out)) > 0);
	CHECK(strncmp(out, "HTTP/1.1 200 OK", 15) == 0);
	CHECK(strstr(out, "Content-Length: 13") != NULL);
	CHECK(strstr(out, "Cache-Control: no-store") != NULL);
	CHECK(strstr(out, "{\"pong\":true}") != NULL);
	CHECK(fetch(port, "HEAD /api/ping HTTP/1.1\r\n\r\n", out, sizeof(out)) > 0);
	CHECK(strncmp(out, "HTTP/1.1 200 OK", 15) == 0);
	CHECK(strstr(out, "{\"pong\":true}") == NULL);               /* HEAD: no body */
	CHECK(fetch(port, "GET /nada HTTP/1.1\r\n\r\n", out, sizeof(out)) > 0);
	CHECK(strncmp(out, "HTTP/1.1 404", 12) == 0);
	CHECK(fetch(port, "POST /api/ping HTTP/1.1\r\nContent-Length: 0\r\n\r\n", out, sizeof(out)) > 0);
	CHECK(strncmp(out, "HTTP/1.1 405", 12) == 0);              /* route that takes no POST */
	CHECK(fetch(port, "PUT /api/ping HTTP/1.1\r\n\r\n", out, sizeof(out)) > 0);
	CHECK(strncmp(out, "HTTP/1.1 405", 12) == 0);              /* method not supported at all */
	CHECK(fetch(port, "basura\r\n\r\n", out, sizeof(out)) > 0);
	CHECK(strncmp(out, "HTTP/1.1 400", 12) == 0);
	CHECK(fetch(port, "POST /api/echo HTTP/1.1\r\nContent-Type: application/x-www-form-urlencoded\r\n"
			  "content-length: 20\r\n\r\nname=Colmena+7&x=%21", out, sizeof(out)) > 0);
	CHECK(strncmp(out, "HTTP/1.1 200 OK", 15) == 0);
	CHECK(strstr(out, "len=20 name=Colmena 7") != NULL); /* header name in lower case works */
	CHECK(fetch(port, "POST /api/echo HTTP/1.1\r\n\r\nname=x", out, sizeof(out)) > 0);
	CHECK(strncmp(out, "HTTP/1.1 400", 12) == 0);              /* POST without Content-Length */
	CHECK(fetch(port, "POST /api/echo HTTP/1.1\r\nContent-Length: 99999\r\n\r\n", out, sizeof(out)) > 0);
	CHECK(strncmp(out, "HTTP/1.1 413", 12) == 0);              /* too big */
	CHECK(fetch(port, "GET /api/ping HTTP/1.1\r\n\r\n", out, sizeof(out)) > 0); /* still alive */
	CHECK(strncmp(out, "HTTP/1.1 200 OK", 15) == 0);
	/* F8: headers reach the handler, local address of the connection, 302 + cookie */
	CHECK(fetch(port, "GET /api/whoami HTTP/1.1\r\nHost: captive.apple.com\r\nCookie: k=v\r\n\r\n", out,
		    sizeof(out)) > 0);
	CHECK(strstr(out, "host=[captive.apple.com] local=[127.0.0.1]:18080 cookie=[k=v]") != NULL);
	CHECK(fetch(port, "GET /go HTTP/1.1\r\n\r\n", out, sizeof(out)) > 0);
	CHECK(strncmp(out, "HTTP/1.1 302 Found", 18) == 0);
	CHECK(strstr(out, "\r\nLocation: http://10.42.0.1:8080/\r\n") != NULL);
	CHECK(strstr(out, "\r\nSet-Cookie: t=abc; Path=/; HttpOnly\r\n") != NULL);
	CHECK(fetch(port, "GET /evil HTTP/1.1\r\n\r\n", out, sizeof(out)) > 0);
	CHECK(strstr(out, "X-Injected") == NULL); /* no header injection */
	CHECK(strstr(out, "Location:") == NULL);
	CHECK(fetch(port, "GET /nothing HTTP/1.1\r\n\r\n", out, sizeof(out)) > 0);
	CHECK(strncmp(out, "HTTP/1.1 204 No Content", 23) == 0);
	CHECK(strstr(out, "Content-Length: 0\r\n") != NULL);
	ap_http_stop(s);
}

int main(void)
{
	int rc;

	if (mkdtemp(docroot) == NULL) {
		perror("mkdtemp");
		return 2;
	}
	printf("U-07 http\n");
	RUN(parse_valid_requests);
	RUN(parse_rejects_bad_requests);
	RUN(query_values);
	RUN(json_escaping);
	RUN(static_files);
	RUN(headers_and_cookies);
	RUN(real_server);
	rc = MT_REPORT("U-07");
	rmdir(docroot);
	return rc;
}
