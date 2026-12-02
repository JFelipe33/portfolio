/* /act/alert (RF-08, ADR-013): the alert apisensd raised for this node, shown
 * on the node's RGB LED. PUT {"a": 1} raises it, {"a": 0} clears it, GET
 * reads it ({"a": 0|1}). While raised the LED blinks bright red at 1 Hz on top
 * of the Thread-role colour. The alert expires ALERT_TTL_S after the last PUT
 * {"a": 1}, so a LED never stays in alert forever if the Pi goes away;
 * apisensd repeats the PUT while the alert lasts. Same file on both nodes.
 * Pattern of lab8_golden's valve.c (the course's PUT example).
 */
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/coap_service.h>
#include <zcbor_decode.h>
#include <zcbor_encode.h>

#include "app.h"

LOG_MODULE_REGISTER(alert, LOG_LEVEL_INF);

#define ALERT_TTL_S 300
#define BLINK_MS    500

static atomic_t active;
static atomic_t blink_on;
static int64_t expires_ms;
static K_MUTEX_DEFINE(lock);

bool alert_is_active(void)
{
	return atomic_get(&active);
}

bool alert_blink_phase(void)
{
	return atomic_get(&blink_on);
}

static void blink(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(blink_work, blink);

static void set_active(bool on)
{
	bool was = atomic_set(&active, on);

	if (on && !was) {
		atomic_set(&blink_on, true);
		k_work_reschedule(&blink_work, K_MSEC(BLINK_MS));
	}
	led_refresh();
}

static void blink(struct k_work *work)
{
	int64_t exp;

	k_mutex_lock(&lock, K_FOREVER);
	exp = expires_ms;
	k_mutex_unlock(&lock);

	if (atomic_get(&active) && k_uptime_get() >= exp) {
		LOG_WRN("Alert not refreshed for %d s: cleared on the LED", ALERT_TTL_S);
		atomic_set(&active, false);
	}
	if (!atomic_get(&active)) {
		atomic_set(&blink_on, false);
		led_refresh();
		return;
	}
	atomic_set(&blink_on, !atomic_get(&blink_on));
	led_refresh();
	k_work_schedule(k_work_delayable_from_work(work), K_MSEC(BLINK_MS));
}

/* A1 61 61 0X = {"a": X} */
static size_t encode_state(uint8_t *buf, size_t size)
{
	ZCBOR_STATE_E(zs, 1, buf, size, 1);

	if (!(zcbor_map_start_encode(zs, 1) && zcbor_tstr_put_lit(zs, "a") &&
	      zcbor_uint32_put(zs, alert_is_active()) && zcbor_map_end_encode(zs, 1))) {
		return 0;
	}
	return zs->payload - buf;
}

static int decode_command(const struct coap_packet *req, bool *on)
{
	uint16_t len;
	const uint8_t *p = coap_packet_get_payload(req, &len);
	int format = coap_get_option_int(req, COAP_OPTION_CONTENT_FORMAT);

	if (p == NULL || len == 0) {
		return -EINVAL;
	}
	if (format == COAP_CONTENT_FORMAT_APP_CBOR) {
		ZCBOR_STATE_D(zs, 1, p, len, 1, 0);
		uint32_t v;

		if (!(zcbor_map_start_decode(zs) && zcbor_tstr_expect_lit(zs, "a") &&
		      zcbor_uint32_decode(zs, &v) && zcbor_map_end_decode(zs)) || v > 1) {
			return -EINVAL;
		}
		*on = v;
		return 0;
	}
	/* the shell's "ot coap" can't send binary: accept the text "0" or "1" too */
	if ((format < 0 || format == COAP_CONTENT_FORMAT_TEXT_PLAIN) && len == 1 &&
	    (p[0] == '0' || p[0] == '1')) {
		*on = p[0] == '1';
		return 0;
	}
	return -EINVAL;
}

static int reply_state(struct coap_resource *res, const struct coap_packet *req,
		       struct net_sockaddr *addr, net_socklen_t addr_len, uint8_t code)
{
	uint8_t buf[CONFIG_COAP_SERVER_MESSAGE_SIZE];
	uint8_t cbor[4];
	size_t n = encode_state(cbor, sizeof(cbor));
	struct coap_packet rsp;
	int r = response_init(&rsp, buf, sizeof(buf), req, code);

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

static int alert_put(struct coap_resource *res, struct coap_packet *req,
		     struct net_sockaddr *addr, net_socklen_t addr_len)
{
	char peer[NET_IPV6_ADDR_LEN];
	bool on, was = alert_is_active();
	int r = rate_limit_check(res, req, addr, addr_len);

	if (r != 0) {
		return r < 0 ? r : 0;
	}
	peer_str(addr, peer, sizeof(peer));
	if (decode_command(req, &on) < 0) {
		LOG_WRN("PUT /act/alert from %s: payload not {\"a\": 0|1} -> 4.00", peer);
		return COAP_RESPONSE_CODE_BAD_REQUEST;
	}
	if (on) {
		k_mutex_lock(&lock, K_FOREVER);
		expires_ms = k_uptime_get() + ALERT_TTL_S * MSEC_PER_SEC;
		k_mutex_unlock(&lock);
	}
	set_active(on);
	if (on != was) {
		LOG_INF("PUT /act/alert from %s: alert %s -> 2.04", peer, on ? "ON (LED blinks red)"
									      : "OFF");
	}
	return reply_state(res, req, addr, addr_len, COAP_RESPONSE_CODE_CHANGED);
}

static int alert_get(struct coap_resource *res, struct coap_packet *req,
		     struct net_sockaddr *addr, net_socklen_t addr_len)
{
	int r = rate_limit_check(res, req, addr, addr_len);

	if (r != 0) {
		return r < 0 ? r : 0;
	}
	return reply_state(res, req, addr, addr_len, COAP_RESPONSE_CODE_CONTENT);
}

static const char *const alert_path[] = { "act", "alert", NULL };
COAP_RESOURCE_DEFINE(act_alert, APP_COAP_SERVICE, {
	.get = alert_get,
	.put = alert_put,
	.path = alert_path,
});
