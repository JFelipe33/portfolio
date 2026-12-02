#include <errno.h>
#include <fcntl.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include "apisens/http.h"

/* ---------- buffer ---------- */

void ap_buf_free(struct ap_buf *b)
{
	free(b->data);
	memset(b, 0, sizeof(*b));
}

static void buf_reserve(struct ap_buf *b, size_t extra)
{
	size_t need;
	char *p;

	if (b->oom) {
		return;
	}
	need = b->len + extra + 1;
	if (need <= b->cap) {
		return;
	}
	if (need > 4 * 1024 * 1024) { /* a page or JSON reply is never this big */
		b->oom = true;
		return;
	}
	size_t cap = b->cap ? b->cap : 1024;

	while (cap < need) {
		cap *= 2;
	}
	p = realloc(b->data, cap);
	if (p == NULL) {
		b->oom = true;
		return;
	}
	b->data = p;
	b->cap = cap;
}

void ap_buf_printf(struct ap_buf *b, const char *fmt, ...)
{
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vsnprintf(NULL, 0, fmt, ap);
	va_end(ap);
	if (n < 0) {
		return;
	}
	buf_reserve(b, (size_t)n);
	if (b->oom) {
		return;
	}
	va_start(ap, fmt);
	vsnprintf(b->data + b->len, b->cap - b->len, fmt, ap);
	va_end(ap);
	b->len += (size_t)n;
}

void ap_buf_json_str(struct ap_buf *b, const char *s)
{
	ap_buf_printf(b, "\"");
	for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
		switch (*p) {
		case '"': ap_buf_printf(b, "\\\""); break;
		case '\\': ap_buf_printf(b, "\\\\"); break;
		case '\n': ap_buf_printf(b, "\\n"); break;
		case '\r': ap_buf_printf(b, "\\r"); break;
		case '\t': ap_buf_printf(b, "\\t"); break;
		default:
			if (*p < 0x20) {
				ap_buf_printf(b, "\\u%04x", *p);
			} else {
				ap_buf_printf(b, "%c", *p); /* UTF-8 bytes pass through */
			}
		}
	}
	ap_buf_printf(b, "\"");
}

/* ---------- parsing ---------- */

static int hexval(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

/* Percent-decode src[0..n) into dst (cap); '+' as space when plus. -1 on error. */
static int pct_decode(const char *src, size_t n, char *dst, size_t cap, bool plus)
{
	size_t o = 0;

	for (size_t i = 0; i < n; i++) {
		char c = src[i];

		if (c == '%') {
			int h, l;

			if (i + 2 >= n) { /* need two hex digits after '%' */
				return -1;
			}
			h = hexval(src[i + 1]);
			l = hexval(src[i + 2]);
			if (h < 0 || l < 0) {
				return -1;
			}
			c = (char)(h * 16 + l);
			i += 2;
		} else if (c == '+' && plus) {
			c = ' ';
		}
		if (c == '\0' || o + 1 >= cap) {
			return -1;
		}
		dst[o++] = c;
	}
	dst[o] = '\0';
	return 0;
}

/* Copy the value of a header line (after "Name:") without spaces around it */
static void header_value(const char *v, const char *eol, char *out, size_t cap)
{
	size_t n;

	while (v < eol && (*v == ' ' || *v == '\t')) {
		v++;
	}
	while (eol > v && (eol[-1] == ' ' || eol[-1] == '\t' || eol[-1] == '\r')) {
		eol--;
	}
	n = (size_t)(eol - v);
	if (n >= cap) {
		n = cap - 1;
	}
	memcpy(out, v, n);
	out[n] = '\0';
}

/* Host and Cookie from the header lines that follow the request line. p
 * points at the end of the request line; stops at the blank line or at the
 * end of the buffer (an incomplete last line is ignored).
 */
static void parse_headers(const char *p, const char *end, struct ap_http_req *req)
{
	if (p < end && *p == '\r') {
		p++;
	}
	if (p < end && *p == '\n') {
		p++;
	}
	while (p < end) {
		const char *nl = memchr(p, '\n', (size_t)(end - p));
		const char *eol;

		if (nl == NULL) {
			break;
		}
		eol = nl > p && nl[-1] == '\r' ? nl - 1 : nl;
		if (eol == p) {
			break; /* blank line: end of headers */
		}
		if ((size_t)(eol - p) > 5 && strncasecmp(p, "Host:", 5) == 0) {
			header_value(p + 5, eol, req->host, sizeof(req->host));
		} else if ((size_t)(eol - p) > 7 && strncasecmp(p, "Cookie:", 7) == 0) {
			header_value(p + 7, eol, req->cookie, sizeof(req->cookie));
		}
		p = nl + 1;
	}
}

int ap_http_parse(const char *buf, size_t len, struct ap_http_req *req)
{
	const char *end, *sp1, *sp2, *target, *q;
	size_t mlen, tlen, plen;

	if (buf == NULL || req == NULL) {
		return -1;
	}
	memset(req, 0, sizeof(*req));
	end = memchr(buf, '\n', len);
	if (end == NULL) {
		return -1;
	}
	if (end > buf && end[-1] == '\r') {
		end--;
	}
	sp1 = memchr(buf, ' ', (size_t)(end - buf));
	if (sp1 == NULL) {
		return -1;
	}
	sp2 = memchr(sp1 + 1, ' ', (size_t)(end - sp1 - 1));
	if (sp2 == NULL || (size_t)(end - sp2 - 1) < 8 || strncmp(sp2 + 1, "HTTP/1.", 7) != 0) {
		return -1;
	}
	mlen = (size_t)(sp1 - buf);
	if (mlen >= sizeof(req->method)) {
		return -2;
	}
	memcpy(req->method, buf, mlen);
	if (strcmp(req->method, "GET") != 0 && strcmp(req->method, "HEAD") != 0 &&
	    strcmp(req->method, "POST") != 0) {
		return -2;
	}
	target = sp1 + 1;
	tlen = (size_t)(sp2 - target);
	if (tlen == 0 || target[0] != '/') {
		return -3;
	}
	q = memchr(target, '?', tlen);
	plen = q ? (size_t)(q - target) : tlen;
	if (pct_decode(target, plen, req->path, sizeof(req->path), false) != 0) {
		return -3;
	}
	if (strstr(req->path, "..") != NULL || strchr(req->path, '\\') != NULL) {
		return -3;
	}
	if (q) {
		size_t qlen = tlen - plen - 1;

		if (qlen >= sizeof(req->query)) {
			return -3;
		}
		memcpy(req->query, q + 1, qlen);
		req->query[qlen] = '\0';
	}
	parse_headers(end, buf + len, req);
	return 0;
}

const char *ap_http_query(const char *query, const char *key, char *out, size_t cap)
{
	size_t klen;
	const char *p;

	if (query == NULL || key == NULL || out == NULL || cap == 0) {
		return NULL;
	}
	klen = strlen(key);
	for (p = query; *p;) {
		const char *amp = strchr(p, '&');
		size_t seg = amp ? (size_t)(amp - p) : strlen(p);

		if (seg > klen && strncmp(p, key, klen) == 0 && p[klen] == '=') {
			if (pct_decode(p + klen + 1, seg - klen - 1, out, cap, true) == 0) {
				return out;
			}
			return NULL;
		}
		if (seg == klen && strncmp(p, key, klen) == 0) { /* "key" without '=' */
			out[0] = '\0';
			return out;
		}
		p += seg + (amp ? 1 : 0);
	}
	return NULL;
}

const char *ap_http_cookie(const char *cookies, const char *name, char *out, size_t cap)
{
	size_t nlen;

	if (cookies == NULL || name == NULL || out == NULL || cap == 0) {
		return NULL;
	}
	nlen = strlen(name);
	for (const char *p = cookies; *p;) {
		const char *semi = strchr(p, ';');
		size_t seg;

		while (*p == ' ') {
			p++;
		}
		seg = semi ? (size_t)(semi - p) : strlen(p);
		if (seg > nlen && strncmp(p, name, nlen) == 0 && p[nlen] == '=') {
			size_t vlen = seg - nlen - 1;

			if (vlen >= cap) {
				return NULL;
			}
			memcpy(out, p + nlen + 1, vlen);
			out[vlen] = '\0';
			return out;
		}
		if (semi == NULL) {
			break;
		}
		p = semi + 1;
	}
	return NULL;
}

const char *ap_http_reason(int status)
{
	switch (status) {
	case 200: return "OK";
	case 204: return "No Content";
	case 302: return "Found";
	case 400: return "Bad Request";
	case 401: return "Unauthorized";
	case 403: return "Forbidden";
	case 404: return "Not Found";
	case 405: return "Method Not Allowed";
	case 409: return "Conflict";
	case 413: return "Payload Too Large";
	case 429: return "Too Many Requests";
	case 500: return "Internal Server Error";
	case 503: return "Service Unavailable";
	default: return "Error";
	}
}

/* ---------- static files ---------- */

static const char *mime(const char *name)
{
	const char *dot = strrchr(name, '.');

	if (dot == NULL) return "application/octet-stream";
	if (strcmp(dot, ".html") == 0) return "text/html; charset=utf-8";
	if (strcmp(dot, ".js") == 0) return "text/javascript; charset=utf-8";
	if (strcmp(dot, ".css") == 0) return "text/css; charset=utf-8";
	if (strcmp(dot, ".svg") == 0) return "image/svg+xml";
	if (strcmp(dot, ".png") == 0) return "image/png";
	if (strcmp(dot, ".ico") == 0) return "image/x-icon";
	if (strcmp(dot, ".json") == 0) return "application/json";
	if (strcmp(dot, ".webmanifest") == 0) return "application/manifest+json";
	return "application/octet-stream";
}

void ap_http_static(const char *docroot, const char *name, struct ap_http_resp *resp)
{
	char path[512];
	struct stat st;
	FILE *f;

	for (const char *c = name; *c; c++) { /* plain names only: no '/' and no ".." */
		if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') ||
		      (*c >= '0' && *c <= '9') || *c == '.' || *c == '-' || *c == '_')) {
			resp->status = 404;
			return;
		}
	}
	if (name[0] == '\0' || name[0] == '.' ||
	    snprintf(path, sizeof(path), "%s/%s", docroot, name) >= (int)sizeof(path) ||
	    stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > 1024 * 1024) {
		resp->status = 404;
		return;
	}
	f = fopen(path, "rb");
	if (f == NULL) {
		resp->status = 404;
		return;
	}
	buf_reserve(&resp->body, (size_t)st.st_size);
	if (!resp->body.oom) {
		resp->body.len = fread(resp->body.data, 1, (size_t)st.st_size, f);
		resp->body.data[resp->body.len] = '\0';
	}
	fclose(f);
	resp->status = resp->body.oom ? 500 : 200;
	resp->content_type = mime(name);
}

/* ---------- server ---------- */

struct ap_http_server {
	int fd;
	pthread_t thread;
	volatile int stop;
	ap_http_handler handler;
	void *ctx;
};

static void send_all(int fd, const char *p, size_t n)
{
	while (n > 0) {
		ssize_t w = send(fd, p, n, MSG_NOSIGNAL);

		if (w <= 0) {
			if (w < 0 && errno == EINTR) {
				continue;
			}
			return;
		}
		p += w;
		n -= (size_t)w;
	}
}

/* Content-Length of the headers in hdr (case-insensitive name), or -1 */
static long content_length(const char *hdr)
{
	for (const char *p = hdr; (p = strchr(p, '\n')) != NULL;) {
		p++;
		if (strncasecmp(p, "Content-Length:", 15) == 0) {
			char *end;
			long n = strtol(p + 15, &end, 10);

			return (end == p + 15 || n < 0) ? -1 : n;
		}
	}
	return -1;
}

static void serve(struct ap_http_server *s, int c)
{
	static char in[AP_HTTP_MAX_REQ + AP_HTTP_MAX_BODY + 1];
	static struct ap_http_req req; /* one connection at a time: static is fine */
	size_t got = 0, hdr_len = 0;
	struct ap_http_resp resp = { .status = 500, .content_type = "text/plain; charset=utf-8" };
	struct ap_buf head = { 0 };
	struct timeval tv = { .tv_sec = 2 };
	char *end;
	int rc;

	struct sockaddr_in6 la;
	socklen_t lal = sizeof(la);

	setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	in[0] = '\0';
	while (got < AP_HTTP_MAX_REQ) {
		ssize_t r = recv(c, in + got, AP_HTTP_MAX_REQ - got, 0);

		if (r <= 0) {
			break;
		}
		got += (size_t)r;
		in[got] = '\0';
		if ((end = strstr(in, "\r\n\r\n")) != NULL) {
			hdr_len = (size_t)(end - in) + 4;
			break;
		}
		if ((end = strstr(in, "\n\n")) != NULL) {
			hdr_len = (size_t)(end - in) + 2;
			break;
		}
	}
	if (got == 0) {
		return;
	}
	rc = ap_http_parse(in, hdr_len ? hdr_len : got, &req);
	if (rc == 0 && getsockname(c, (struct sockaddr *)&la, &lal) == 0 && la.sin6_family == AF_INET6) {
		char ip[INET6_ADDRSTRLEN];

		req.local_port = ntohs(la.sin6_port);
		if (inet_ntop(AF_INET6, &la.sin6_addr, ip, sizeof(ip)) != NULL) {
			/* "::ffff:10.42.0.1" -> "10.42.0.1" (IPv4 through the dual-stack socket) */
			snprintf(req.local_ip, sizeof(req.local_ip), "%s",
				 strncmp(ip, "::ffff:", 7) == 0 && strchr(ip + 7, '.') ? ip + 7 : ip);
		}
	}
	if (rc == 0 && strcmp(req.method, "POST") == 0) {
		long cl;

		in[hdr_len ? hdr_len - 1 : got] = '\0'; /* headers only, for the search */
		cl = hdr_len ? content_length(in) : -1;
		if (cl < 0) {
			rc = -4; /* POST without a length: 400 */
		} else if (cl > AP_HTTP_MAX_BODY) {
			rc = -5; /* 413 */
		} else {
			size_t have = got - hdr_len;

			if (have > (size_t)cl) {
				have = (size_t)cl;
			}
			memcpy(req.body, in + hdr_len, have);
			while (have < (size_t)cl) {
				ssize_t r = recv(c, req.body + have, (size_t)cl - have, 0);

				if (r <= 0) {
					break;
				}
				have += (size_t)r;
			}
			if (have < (size_t)cl) {
				rc = -4; /* body cut short */
			}
			req.body[have] = '\0';
			req.body_len = have;
		}
	}
	if (rc == 0) {
		s->handler(&req, &resp, s->ctx);
	} else {
		resp.status = rc == -2 ? 405 : rc == -5 ? 413 : 400;
	}
	if (resp.body.oom) {
		ap_buf_free(&resp.body);
		resp.status = 500;
	}
	if (resp.status != 200 && resp.status != 204 && resp.body.len == 0) {
		ap_buf_printf(&resp.body, "%d %s\n", resp.status, ap_http_reason(resp.status));
		resp.content_type = "text/plain; charset=utf-8";
	}
	ap_buf_printf(&head,
		      "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
		      "Connection: close\r\nX-Content-Type-Options: nosniff\r\n%s",
		      resp.status, ap_http_reason(resp.status), resp.content_type, resp.body.len,
		      resp.no_cache ? "Cache-Control: no-store\r\n" : "");
	if (resp.location[0] && strpbrk(resp.location, "\r\n") == NULL) {
		ap_buf_printf(&head, "Location: %s\r\n", resp.location);
	}
	if (resp.set_cookie[0] && strpbrk(resp.set_cookie, "\r\n") == NULL) {
		ap_buf_printf(&head, "Set-Cookie: %s\r\n", resp.set_cookie);
	}
	ap_buf_printf(&head, "\r\n");
	if (!head.oom) {
		send_all(c, head.data, head.len);
		if (rc != 0 || strcmp(req.method, "HEAD") != 0) {
			send_all(c, resp.body.data, resp.body.len);
		}
	}
	ap_buf_free(&head);
	ap_buf_free(&resp.body);
}

static void *server_main(void *arg)
{
	struct ap_http_server *s = arg;

	while (!s->stop) {
		struct pollfd p = { .fd = s->fd, .events = POLLIN };
		int c;

		if (poll(&p, 1, 500) <= 0) {
			continue;
		}
		c = accept(s->fd, NULL, NULL);
		if (c < 0) {
			continue;
		}
		serve(s, c);
		close(c);
	}
	return NULL;
}

int ap_http_start(uint16_t port, ap_http_handler handler, void *ctx, struct ap_http_server **out)
{
	struct sockaddr_in6 a = { .sin6_family = AF_INET6, .sin6_port = htons(port),
				  .sin6_addr = IN6ADDR_ANY_INIT };
	struct ap_http_server *s;
	int one = 1, zero = 0;

	if (handler == NULL || out == NULL) {
		return -1;
	}
	*out = NULL;
	s = calloc(1, sizeof(*s));
	if (s == NULL) {
		return -1;
	}
	s->handler = handler;
	s->ctx = ctx;
	s->fd = socket(AF_INET6, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (s->fd < 0) {
		free(s);
		return -1;
	}
	setsockopt(s->fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	setsockopt(s->fd, IPPROTO_IPV6, IPV6_V6ONLY, &zero, sizeof(zero)); /* IPv4 too */
	if (bind(s->fd, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(s->fd, 8) != 0 ||
	    pthread_create(&s->thread, NULL, server_main, s) != 0) {
		int e = errno;

		close(s->fd);
		free(s);
		errno = e;
		return -1;
	}
	*out = s;
	return 0;
}

void ap_http_stop(struct ap_http_server *s)
{
	if (s == NULL) {
		return;
	}
	s->stop = 1;
	pthread_join(s->thread, NULL);
	close(s->fd);
	free(s);
}
