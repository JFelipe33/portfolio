#include <arpa/inet.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <coap3/coap.h>

#include "apisens/acq.h"

#define MAX_SESSIONS 4

struct pending {
	bool done;
	uint8_t token[8];
	size_t tkl;
	struct ap_acq_result *res;
};

struct slot {
	char addr[INET6_ADDRSTRLEN];
	uint16_t port;
	coap_session_t *session;
	struct pending pend;
};

struct ap_acq {
	coap_context_t *ctx;
	char identity[64];
	uint8_t key[64];
	size_t key_len;
	struct slot slots[MAX_SESSIONS];
	unsigned next_victim;
};

static double now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

const char *ap_acq_status_str(enum ap_acq_status s)
{
	switch (s) {
	case AP_ACQ_RESPONSE: return "response";
	case AP_ACQ_TIMEOUT: return "timeout";
	case AP_ACQ_DTLS_FAILED: return "dtls_failed";
	case AP_ACQ_ERROR: return "error";
	default: return "?";
	}
}

static coap_response_t on_response(coap_session_t *session, const coap_pdu_t *sent,
				   const coap_pdu_t *rcvd, const coap_mid_t mid)
{
	struct slot *sl = coap_session_get_app_data(session);
	coap_bin_const_t tok = coap_pdu_get_token(rcvd);
	struct ap_acq_result *r;
	coap_opt_iterator_t it;
	coap_opt_t *opt;
	const uint8_t *data;
	size_t len;
	coap_pdu_code_t code;

	(void)sent;
	(void)mid;
	if (sl == NULL || sl->pend.done || sl->pend.res == NULL || tok.length != sl->pend.tkl ||
	    memcmp(tok.s, sl->pend.token, tok.length) != 0) {
		return COAP_RESPONSE_OK; /* late answer to a request we already gave up on */
	}
	r = sl->pend.res;
	code = coap_pdu_get_code(rcvd);
	r->status = AP_ACQ_RESPONSE;
	r->code_class = COAP_RESPONSE_CLASS(code);
	r->code_detail = code & 0x1F;
	opt = coap_check_option(rcvd, COAP_OPTION_MAXAGE, &it);
	r->has_max_age = opt != NULL;
	r->max_age_s = opt ? coap_decode_var_bytes(coap_opt_value(opt), coap_opt_length(opt)) : 60;
	opt = coap_check_option(rcvd, COAP_OPTION_CONTENT_FORMAT, &it);
	r->content_format =
		opt ? (int)coap_decode_var_bytes(coap_opt_value(opt), coap_opt_length(opt)) : -1;
	r->len = 0;
	if (coap_get_data(rcvd, &len, &data) && len > 0) {
		r->len = len < sizeof(r->payload) ? len : sizeof(r->payload);
		memcpy(r->payload, data, r->len);
	}
	sl->pend.done = true;
	return COAP_RESPONSE_OK;
}

static void on_nack(coap_session_t *session, const coap_pdu_t *sent,
		    const coap_nack_reason_t reason, const coap_mid_t mid)
{
	struct slot *sl = coap_session_get_app_data(session);

	(void)sent;
	(void)mid;
	if (sl == NULL || sl->pend.done || sl->pend.res == NULL) {
		return;
	}
	sl->pend.res->status = (reason == COAP_NACK_TLS_FAILED || reason == COAP_NACK_TLS_LAYER_FAILED)
				       ? AP_ACQ_DTLS_FAILED
				       : AP_ACQ_TIMEOUT;
	sl->pend.done = true;
}

int ap_acq_open(struct ap_acq **out, const char *identity, const uint8_t *key, size_t key_len)
{
	struct ap_acq *a;

	if (out == NULL || identity == NULL || key == NULL || key_len == 0 ||
	    key_len > sizeof(a->key) || strlen(identity) >= sizeof(a->identity)) {
		return -1;
	}
	*out = NULL;
	coap_startup();
	coap_set_log_level(COAP_LOG_WARN);
	coap_dtls_set_log_level(COAP_LOG_ERR);
	if (!coap_dtls_is_supported()) {
		fprintf(stderr, "acq: this libcoap has no DTLS\n");
		return -1;
	}
	a = calloc(1, sizeof(*a));
	if (a == NULL) {
		return -1;
	}
	a->ctx = coap_new_context(NULL);
	if (a->ctx == NULL) {
		free(a);
		return -1;
	}
	coap_register_response_handler(a->ctx, on_response);
	coap_register_nack_handler(a->ctx, on_nack);
	snprintf(a->identity, sizeof(a->identity), "%s", identity);
	memcpy(a->key, key, key_len);
	a->key_len = key_len;
	*out = a;
	return 0;
}

static void drop(struct slot *sl)
{
	if (sl->session) {
		coap_session_set_app_data(sl->session, NULL);
		coap_session_release(sl->session);
	}
	memset(sl, 0, sizeof(*sl));
}

void ap_acq_close(struct ap_acq *a)
{
	if (a == NULL) {
		return;
	}
	for (int i = 0; i < MAX_SESSIONS; i++) {
		drop(&a->slots[i]);
	}
	coap_free_context(a->ctx);
	memset(a->key, 0, sizeof(a->key)); /* don't leave the PSK in freed memory */
	free(a);
	coap_cleanup();
}

static struct slot *session_for(struct ap_acq *a, const char *addr6, uint16_t port)
{
	struct sockaddr_in6 sa = { .sin6_family = AF_INET6, .sin6_port = htons(port) };
	coap_dtls_cpsk_t setup;
	coap_address_t dst;
	struct slot *sl = NULL;

	for (int i = 0; i < MAX_SESSIONS; i++) {
		if (a->slots[i].session && a->slots[i].port == port &&
		    strcmp(a->slots[i].addr, addr6) == 0) {
			return &a->slots[i];
		}
	}
	for (int i = 0; i < MAX_SESSIONS && sl == NULL; i++) {
		if (a->slots[i].session == NULL) {
			sl = &a->slots[i];
		}
	}
	if (sl == NULL) { /* all busy: reuse one in turn */
		sl = &a->slots[a->next_victim++ % MAX_SESSIONS];
		drop(sl);
	}
	if (inet_pton(AF_INET6, addr6, &sa.sin6_addr) != 1) {
		return NULL;
	}
	coap_address_init(&dst);
	memcpy(&dst.addr.sin6, &sa, sizeof(sa));
	dst.size = sizeof(sa);

	memset(&setup, 0, sizeof(setup));
	setup.version = COAP_DTLS_CPSK_SETUP_VERSION;
	setup.psk_info.identity.s = (const uint8_t *)a->identity;
	setup.psk_info.identity.length = strlen(a->identity);
	setup.psk_info.key.s = a->key;
	setup.psk_info.key.length = a->key_len;

	sl->session = coap_new_client_session_psk2(a->ctx, NULL, &dst, COAP_PROTO_DTLS, &setup);
	if (sl->session == NULL) {
		return NULL;
	}
	snprintf(sl->addr, sizeof(sl->addr), "%s", addr6);
	sl->port = port;
	coap_session_set_app_data(sl->session, sl);
	return sl;
}

static int request(struct ap_acq *a, coap_pdu_code_t method, const char *addr6, uint16_t port,
		   const char *path, const uint8_t *body, size_t body_len, unsigned timeout_ms,
		   struct ap_acq_result *res);

int ap_acq_get(struct ap_acq *a, const char *addr6, uint16_t port, const char *path,
	       unsigned timeout_ms, struct ap_acq_result *res)
{
	return request(a, COAP_REQUEST_CODE_GET, addr6, port, path, NULL, 0, timeout_ms, res);
}

int ap_acq_put_cbor(struct ap_acq *a, const char *addr6, uint16_t port, const char *path,
		    const uint8_t *body, size_t len, unsigned timeout_ms, struct ap_acq_result *res)
{
	if (body == NULL || len == 0) {
		return -1;
	}
	return request(a, COAP_REQUEST_CODE_PUT, addr6, port, path, body, len, timeout_ms, res);
}

static int request(struct ap_acq *a, coap_pdu_code_t method, const char *addr6, uint16_t port,
		   const char *path, const uint8_t *body, size_t body_len, unsigned timeout_ms,
		   struct ap_acq_result *res)
{
	coap_optlist_t *opts = NULL;
	coap_pdu_t *pdu;
	struct slot *sl;
	char segs[64];
	double t0 = now_ms(), deadline;

	if (a == NULL || addr6 == NULL || path == NULL || res == NULL || timeout_ms == 0 ||
	    strlen(path) >= sizeof(segs)) {
		return -1;
	}
	memset(res, 0, sizeof(*res));
	res->content_format = -1;
	res->status = AP_ACQ_ERROR;

	sl = session_for(a, addr6, port);
	if (sl == NULL) {
		res->elapsed_ms = now_ms() - t0;
		return 0;
	}
	pdu = coap_new_pdu(COAP_MESSAGE_CON, method, sl->session);
	if (pdu == NULL) {
		drop(sl);
		return 0;
	}
	coap_session_new_token(sl->session, &sl->pend.tkl, sl->pend.token);
	coap_add_token(pdu, sl->pend.tkl, sl->pend.token);
	snprintf(segs, sizeof(segs), "%s", path);
	for (char *save, *s = strtok_r(segs, "/", &save); s; s = strtok_r(NULL, "/", &save)) {
		coap_insert_optlist(&opts, coap_new_optlist(COAP_OPTION_URI_PATH, strlen(s),
							    (const uint8_t *)s));
	}
	if (body != NULL) {
		uint8_t cf[4];

		coap_insert_optlist(&opts, coap_new_optlist(COAP_OPTION_CONTENT_FORMAT,
							    coap_encode_var_safe(cf, sizeof(cf),
										 COAP_MEDIATYPE_APPLICATION_CBOR),
							    cf));
	}
	coap_add_optlist_pdu(pdu, &opts);
	coap_delete_optlist(opts);
	if (body != NULL && !coap_add_data(pdu, body_len, body)) {
		coap_delete_pdu(pdu);
		drop(sl);
		res->elapsed_ms = now_ms() - t0;
		return 0;
	}

	sl->pend.done = false;
	sl->pend.res = res;
	if (coap_send(sl->session, pdu) == COAP_INVALID_MID) { /* coap_send frees the pdu */
		sl->pend.res = NULL;
		drop(sl);
		res->elapsed_ms = now_ms() - t0;
		return 0;
	}

	deadline = t0 + timeout_ms;
	while (!sl->pend.done && now_ms() < deadline) {
		double left = deadline - now_ms();

		coap_io_process(a->ctx, left > 100 ? 100 : (left < 1 ? 1 : (uint32_t)left));
	}
	if (!sl->pend.done) {
		res->status = AP_ACQ_TIMEOUT;
	}
	sl->pend.res = NULL;
	res->elapsed_ms = now_ms() - t0;
	if (res->status != AP_ACQ_RESPONSE) {
		drop(sl); /* stale or broken session: next request starts a fresh handshake */
	}
	return 0;
}

int ap_acq_read_key(const char *path, uint8_t *key, size_t cap, size_t *len)
{
	FILE *f;
	size_t n;

	if (path == NULL || key == NULL || len == NULL || cap == 0) {
		return -1;
	}
	f = fopen(path, "rb");
	if (f == NULL) {
		return -1;
	}
	n = fread(key, 1, cap, f);
	if (ferror(f) || (n == cap && fgetc(f) != EOF)) { /* error or key longer than cap */
		fclose(f);
		memset(key, 0, cap);
		return -1;
	}
	fclose(f);
	while (n > 0 && (key[n - 1] == '\n' || key[n - 1] == '\r')) {
		n--;
	}
	*len = n;
	return n > 0 ? 0 : -1;
}
