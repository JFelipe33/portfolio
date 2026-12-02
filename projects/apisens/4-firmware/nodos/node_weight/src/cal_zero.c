/* /cal/zero: «Ajustar cero» (E5) from the Raspberry, over CoAPS like every
 * resource of this node, so only a client holding the kit PSK can use it.
 *
 *   PUT {"op": 1}  start a zero adjustment (2.04 + status; if one is already
 *                  running it keeps going and the same job is reported)
 *   PUT {"op": 0}  cancel the running one before it saves (2.04 + status)
 *   GET            status, also after a lost reply: what tare is in use now
 *
 * Status (CBOR map, Content-Format 60): st (0 idle, 1 measuring, 2 saved,
 * 3 unstable, 4 cancelled, 5 failed), id (job number since boot), n (windows
 * measured), need, max, sd and tr (uV, worst window noise and spread of the
 * means), sdx and trx (their limits), r0 (tare in use), prev (tare when the
 * job started), new (tare the job measured), k (factor in use, never changed
 * here). The job itself runs in the sampler (reading.c). Contract: docs/api.md.
 */
#include <math.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/coap_service.h>
#include <zcbor_encode.h>

#include "app.h"

LOG_MODULE_REGISTER(cal_zero, LOG_LEVEL_INF);

static size_t encode_full(const struct zero_status *s, uint8_t *buf, size_t size)
{
	ZCBOR_STATE_E(zs, 1, buf, size, 1);

	if (!(zcbor_map_start_encode(zs, 14) &&
	      zcbor_tstr_put_lit(zs, "st") && zcbor_uint32_put(zs, s->st) &&
	      zcbor_tstr_put_lit(zs, "id") && zcbor_uint32_put(zs, s->id) &&
	      zcbor_tstr_put_lit(zs, "n") && zcbor_uint32_put(zs, s->windows) &&
	      zcbor_tstr_put_lit(zs, "need") && zcbor_uint32_put(zs, s->need) &&
	      zcbor_tstr_put_lit(zs, "max") && zcbor_uint32_put(zs, s->max) &&
	      zcbor_tstr_put_lit(zs, "sd") && zcbor_float32_put(zs, s->sd) &&
	      zcbor_tstr_put_lit(zs, "tr") && zcbor_float32_put(zs, s->trend) &&
	      zcbor_tstr_put_lit(zs, "sdx") && zcbor_float32_put(zs, s->sd_max) &&
	      zcbor_tstr_put_lit(zs, "trx") && zcbor_float32_put(zs, s->trend_max) &&
	      zcbor_tstr_put_lit(zs, "r0") &&
	      zcbor_float32_put(zs, s->have_r0 ? (float)s->r0 : NAN) &&
	      zcbor_tstr_put_lit(zs, "prev") && zcbor_float32_put(zs, (float)s->r0_prev) &&
	      zcbor_tstr_put_lit(zs, "new") && zcbor_float32_put(zs, (float)s->r0_new) &&
	      zcbor_tstr_put_lit(zs, "k") &&
	      zcbor_float32_put(zs, s->have_k ? (float)s->k : NAN) &&
	      zcbor_tstr_put_lit(zs, "cs") && zcbor_uint32_put(zs, cal_changes()) &&
	      zcbor_map_end_encode(zs, 14))) {
		return 0;
	}
	return zs->payload - buf;
}

static int reply(struct coap_resource *res, struct coap_packet *req, struct net_sockaddr *addr,
		 net_socklen_t addr_len, uint8_t code)
{
	uint8_t buf[CONFIG_COAP_SERVER_MESSAGE_SIZE];
	uint8_t cbor[120];
	struct coap_packet rsp;
	struct zero_status s = zero_status_get();
	size_t n = encode_full(&s, cbor, sizeof(cbor));
	int r = n ? 0 : -ENOMEM;

	if (r == 0) {
		r = response_init(&rsp, buf, sizeof(buf), req, code);
	}
	if (r == 0) {
		r = coap_append_option_int(&rsp, COAP_OPTION_CONTENT_FORMAT,
					   COAP_CONTENT_FORMAT_APP_CBOR);
	}
	if (r == 0) {
		r = coap_packet_append_payload_marker(&rsp);
	}
	if (r == 0) {
		r = coap_packet_append_payload(&rsp, cbor, n);
	}
	if (r < 0) {
		return r;
	}

	return coap_resource_send(res, &rsp, addr, addr_len, NULL);
}

static int cal_zero_get(struct coap_resource *res, struct coap_packet *req,
			struct net_sockaddr *addr, net_socklen_t addr_len)
{
	int r = rate_limit_check(res, req, addr, addr_len);

	if (r != 0) {
		return r < 0 ? r : 0;
	}

	return reply(res, req, addr, addr_len, COAP_RESPONSE_CODE_CONTENT);
}

static int cal_zero_put(struct coap_resource *res, struct coap_packet *req,
			struct net_sockaddr *addr, net_socklen_t addr_len)
{
	/* {"op": 0} or {"op": 1}: A1 62 6F 70 00|01 */
	static const uint8_t head[] = { 0xA1, 0x62, 'o', 'p' };
	char peer[NET_IPV6_ADDR_LEN];
	uint16_t len;
	const uint8_t *p = coap_packet_get_payload(req, &len);
	uint32_t id = 0;
	int r = rate_limit_check(res, req, addr, addr_len);

	if (r != 0) {
		return r < 0 ? r : 0;
	}
	peer_str(addr, peer, sizeof(peer));
	if (p == NULL || len != sizeof(head) + 1 || memcmp(p, head, sizeof(head)) != 0 ||
	    p[sizeof(head)] > 1) {
		uint8_t buf[CONFIG_COAP_SERVER_MESSAGE_SIZE];
		struct coap_packet rsp;

		LOG_WRN("PUT /cal/zero from %s: 4.00, payload is not {\"op\": 0|1}", peer);
		r = response_init(&rsp, buf, sizeof(buf), req, COAP_RESPONSE_CODE_BAD_REQUEST);
		return r < 0 ? r : coap_resource_send(res, &rsp, addr, addr_len, NULL);
	}

	if (p[sizeof(head)] == 1) {
		r = zero_start(&id);
		LOG_INF("PUT /cal/zero from %s: start -> job #%u %s", peer, (unsigned int)id,
			r == 0 ? "started" : "already running");
	} else {
		bool was = zero_cancel();

		LOG_INF("PUT /cal/zero from %s: cancel -> %s", peer,
			was ? "cancel requested" : "nothing running");
	}

	return reply(res, req, addr, addr_len, COAP_RESPONSE_CODE_CHANGED);
}

static const char *const cal_zero_path[] = { "cal", "zero", NULL };
COAP_RESOURCE_DEFINE(cal_zero, apisens, {
	.get = cal_zero_get,
	.put = cal_zero_put,
	.path = cal_zero_path,
});

/* /cal/set (E6, Modo Usuario): save tare and factor together.
 *   PUT {"r0": float64, "k": float64}  (exactly A2 62 72 30 FB <8 B> 61 6B FB <8 B>)
 * 2.04 + the /cal/zero status (r0, k, cs) once both are in flash and in use;
 * 4.00 for another payload or an unusable pair; 4.09 while a zero job runs;
 * 5.00 if the flash write fails (the previous pair stays). After a lost reply,
 * GET /cal/zero tells which pair is in use.
 */
static double be_double(const uint8_t *b)
{
	uint64_t u = 0;
	double d;

	for (int i = 0; i < 8; i++) {
		u = (u << 8) | b[i];
	}
	memcpy(&d, &u, sizeof(d));
	return d;
}

static int short_reply(struct coap_resource *res, struct coap_packet *req,
		       struct net_sockaddr *addr, net_socklen_t addr_len, uint8_t code)
{
	uint8_t buf[CONFIG_COAP_SERVER_MESSAGE_SIZE];
	struct coap_packet rsp;
	int r = response_init(&rsp, buf, sizeof(buf), req, code);

	return r < 0 ? r : coap_resource_send(res, &rsp, addr, addr_len, NULL);
}

static int cal_set_put(struct coap_resource *res, struct coap_packet *req,
		       struct net_sockaddr *addr, net_socklen_t addr_len)
{
	static const uint8_t h1[] = { 0xA2, 0x62, 'r', '0', 0xFB }, h2[] = { 0x61, 'k', 0xFB };
	char peer[NET_IPV6_ADDR_LEN];
	uint16_t len;
	const uint8_t *p = coap_packet_get_payload(req, &len);
	double r0, k;
	int r = rate_limit_check(res, req, addr, addr_len);

	if (r != 0) {
		return r < 0 ? r : 0;
	}
	peer_str(addr, peer, sizeof(peer));
	if (p == NULL || len != sizeof(h1) + 8 + sizeof(h2) + 8 || memcmp(p, h1, sizeof(h1)) != 0 ||
	    memcmp(p + sizeof(h1) + 8, h2, sizeof(h2)) != 0) {
		LOG_WRN("PUT /cal/set from %s: 4.00, payload is not {\"r0\": f64, \"k\": f64}", peer);
		return short_reply(res, req, addr, addr_len, COAP_RESPONSE_CODE_BAD_REQUEST);
	}
	r0 = be_double(p + sizeof(h1));
	k = be_double(p + sizeof(h1) + 8 + sizeof(h2));
	r = cal_apply(r0, k);
	LOG_INF("PUT /cal/set from %s: r0 %.3f uV, k %.4f uV/kg -> %d", peer, r0, k, r);
	if (r == -EINVAL) {
		return short_reply(res, req, addr, addr_len, COAP_RESPONSE_CODE_BAD_REQUEST);
	}
	if (r == -EBUSY) {
		return short_reply(res, req, addr, addr_len, COAP_RESPONSE_CODE_CONFLICT);
	}
	if (r < 0) {
		return short_reply(res, req, addr, addr_len, COAP_RESPONSE_CODE_INTERNAL_ERROR);
	}

	return reply(res, req, addr, addr_len, COAP_RESPONSE_CODE_CHANGED);
}

static const char *const cal_set_path[] = { "cal", "set", NULL };
COAP_RESOURCE_DEFINE(cal_set, apisens, {
	.put = cal_set_put,
	.path = cal_set_path,
});