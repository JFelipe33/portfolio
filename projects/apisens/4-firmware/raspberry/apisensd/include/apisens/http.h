/* http (RF-07, ADR-003): a minimal HTTP/1.1 server inside apisensd for the
 * local web page and its JSON API. GET, HEAD and small POSTs (F8), one connection at a
 * time, "Connection: close", small bounded buffers and a receive timeout, so a
 * slow or broken client can't stall it for long. It runs in its own thread so
 * the web keeps answering while a node times out (RF-12).
 */
#ifndef APISENS_HTTP_H_
#define APISENS_HTTP_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AP_HTTP_MAX_REQ  4096
#define AP_HTTP_MAX_PATH 256
#define AP_HTTP_MAX_BODY 2048 /* forms of the setup wizard (F8) are a few hundred bytes */

struct ap_http_req {
	char method[8];                 /* "GET" | "HEAD" | "POST" */
	char path[AP_HTTP_MAX_PATH];    /* decoded, without the query */
	char query[AP_HTTP_MAX_PATH];   /* raw, after '?', may be "" */
	char body[AP_HTTP_MAX_BODY + 1];/* POST body (NUL-terminated), "" otherwise */
	size_t body_len;
	char host[128];                 /* Host header ("" if absent; cut to fit) */
	char cookie[256];               /* Cookie header, raw ("" if absent) */
	char local_ip[48];              /* address the client reached (server fills it) */
	unsigned local_port;            /* port the connection arrived on (8080 also after the
					   captive portal's 80 -> 8080 redirect) */
};

/* Parse the request line of buf[0..len), and the Host and Cookie headers if
 * they follow. 0 on success; -1 malformed; -2 the
 * method is not GET/HEAD/POST; -3 the path is too long or unsafe ("..", NUL,
 * no '/'). The server fills body/body_len for POST; handlers answer 405 to a
 * method they don't take.
 */
int ap_http_parse(const char *buf, size_t len, struct ap_http_req *req);

/* Value of key in a query string "a=1&b=x" (percent-decoded), or NULL.
 * Writes into out[0..cap).
 */
const char *ap_http_query(const char *query, const char *key, char *out, size_t cap);

/* Value of cookie name in a Cookie header "a=1; b=2", or NULL. */
const char *ap_http_cookie(const char *cookies, const char *name, char *out, size_t cap);

/* Growable output buffer for building responses */
struct ap_buf {
	char *data;
	size_t len, cap;
	bool oom;
};

void ap_buf_free(struct ap_buf *b);
void ap_buf_printf(struct ap_buf *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
/* Append s as a JSON string literal, with quotes and escapes */
void ap_buf_json_str(struct ap_buf *b, const char *s);

struct ap_http_resp {
	int status;                 /* 200, 404, ... */
	const char *content_type;   /* static string */
	struct ap_buf body;
	bool no_cache;
	char location[192];         /* Location header (302), "" for none */
	char set_cookie[192];       /* Set-Cookie header value, "" for none */
};

/* Called for every parsed request; fill resp. Runs on the server thread. */
typedef void (*ap_http_handler)(const struct ap_http_req *req, struct ap_http_resp *resp,
				void *ctx);

struct ap_http_server;

/* Listen on [::]:port (IPv4 too) and start the server thread. */
int ap_http_start(uint16_t port, ap_http_handler handler, void *ctx,
		  struct ap_http_server **out);
void ap_http_stop(struct ap_http_server *s);

/* Serve a static file from docroot (name must be a plain file name). */
void ap_http_static(const char *docroot, const char *name, struct ap_http_resp *resp);

const char *ap_http_reason(int status);

#endif
