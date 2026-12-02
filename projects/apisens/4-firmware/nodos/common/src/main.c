/* ApiSens node, common to the temperature and the weight node. Structure from
 * the course's lab8_golden: CoAPS (DTLS-PSK) service "apisens" on UDP 5684 with
 * the node's reading (APP_RESOURCE) and /sys/health, task watchdog, Thread
 * auto-start on the stored network, and the LED (network state, alerts, no
 * Raspberry). What differs between the nodes is in their own app.h and src/.
 */
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/drivers/led_strip.h>
#include <zephyr/net/coap_service.h>
#include <zephyr/net/tls_credentials.h>
#include <zephyr/app_version.h>
#include <zephyr/shell/shell.h>
#include <stdlib.h>
#include <string.h>
#include <openthread.h>
#include <openthread/thread.h>
#include <openthread/dataset.h>

#include "app.h"

LOG_MODULE_REGISTER(node, LOG_LEVEL_INF);

BUILD_ASSERT(sizeof(CONFIG_LAB_PSK) > 1,
	     "No DTLS key: copy secrets.conf.example to secrets.conf, set the key, and build with "
	     "-DEXTRA_CONF_FILE=secrets.conf");

#define PSK_TAG 1

static uint16_t coaps_port = 5684;
static const sec_tag_t sec_tags[] = { PSK_TAG };

/* Started from main() once the PSK is registered */
COAPS_SERVICE_DEFINE(apisens, NULL, &coaps_port, 0, sec_tags, sizeof(sec_tags));

static const struct device *const strip = DEVICE_DT_GET(DT_ALIAS(led_strip));

/* Thread role → LED colour, indexed by otDeviceRole. Lowest brightness the
 * WS2812 shows steadily (team decision, 2 Dec): it only has to be seen up close.
 * Connected is green whatever the node's role in the mesh (child, router or leader).
 */
static const struct led_rgb role_colors[] = {
	[OT_DEVICE_ROLE_DISABLED] = { .r = 0x00, .g = 0x00, .b = 0x00 },
	[OT_DEVICE_ROLE_DETACHED] = { .r = 0x02, .g = 0x00, .b = 0x00 },
	[OT_DEVICE_ROLE_CHILD]    = { .r = 0x00, .g = 0x02, .b = 0x00 },
	[OT_DEVICE_ROLE_ROUTER]   = { .r = 0x00, .g = 0x02, .b = 0x00 },
	[OT_DEVICE_ROLE_LEADER]   = { .r = 0x00, .g = 0x02, .b = 0x00 },
};

/* Alert from apisensd (alert.c): red, a little brighter than the role colour, blinking at 1 Hz */
static const struct led_rgb alert_color = { .r = 0x06, .g = 0x00, .b = 0x00 };
static const struct led_rgb led_off = { 0 };

static atomic_t role = ATOMIC_INIT(OT_DEVICE_ROLE_DISABLED);
/* "led <r> <g> <b>" (factory LED test) shows a fixed colour until "led auto" */
static bool led_manual;
static struct led_rgb led_manual_px;

/* The OpenThread callback runs with the stack locked; drive the LED from the system workqueue */
static void led_work_handler(struct k_work *work)
{
	struct led_rgb pixel = role_colors[atomic_get(&role)];

	if (alert_is_active()) {
		pixel = alert_blink_phase() ? alert_color : led_off;
	}
	if (gateway_lost()) { /* more urgent: without the Raspberry no alert can arrive */
		pixel = gateway_blink_phase() ? alert_color : led_off;
	}
	if (led_manual) {
		pixel = led_manual_px;
	}
	if (led_strip_update_rgb(strip, &pixel, 1) != 0) {
		LOG_ERR("Failed to drive LED");
	}
}

static K_WORK_DEFINE(led_work, led_work_handler);

void led_refresh(void)
{
	k_work_submit(&led_work);
}

static int cmd_led(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 2 && strcmp(argv[1], "auto") == 0) {
		led_manual = false;
		led_refresh();
		shell_print(sh, "LED: network state again");
		return 0;
	}
	if (argc != 4) {
		shell_error(sh, "Usage: led <r> <g> <b> (0-255) | led auto");
		return -EINVAL;
	}
	led_manual_px.r = (uint8_t)strtoul(argv[1], NULL, 0);
	led_manual_px.g = (uint8_t)strtoul(argv[2], NULL, 0);
	led_manual_px.b = (uint8_t)strtoul(argv[3], NULL, 0);
	led_manual = true;
	led_refresh();
	shell_print(sh, "LED: r=%u g=%u b=%u until \"led auto\"", led_manual_px.r, led_manual_px.g,
		    led_manual_px.b);
	return 0;
}
SHELL_CMD_ARG_REGISTER(led, NULL, "Factory LED test: led <r> <g> <b> | led auto", cmd_led, 2, 2);

static void ot_state_changed(otChangedFlags flags, void *user_data)
{
	if (!(flags & OT_CHANGED_THREAD_ROLE)) {
		return;
	}

	otDeviceRole r = otThreadGetDeviceRole(openthread_get_default_instance());

	LOG_INF("Thread role: %s", otThreadDeviceRoleToString(r));
	atomic_set(&role, r);
	k_work_submit(&led_work);
}

static struct openthread_state_changed_callback ot_state_cb = {
	.otCallback = ot_state_changed,
};

int response_init(struct coap_packet *rsp, uint8_t *buf, size_t size,
		  const struct coap_packet *req, uint8_t code)
{
	uint8_t token[COAP_TOKEN_MAX_LEN];
	uint8_t tkl = coap_header_get_token(req, token);
	bool con = coap_header_get_type(req) == COAP_TYPE_CON;

	return coap_packet_init(rsp, buf, size, COAP_VERSION_1,
				con ? COAP_TYPE_ACK : COAP_TYPE_NON_CON, tkl, token, code,
				con ? coap_header_get_id(req) : coap_next_id());
}

const char *peer_str(const struct net_sockaddr *addr, char *buf, size_t size)
{
	return net_addr_ntop(NET_AF_INET6, &net_sin6(addr)->sin6_addr, buf, size);
}

static int psk_register(void)
{
	int r = tls_credential_add(PSK_TAG, TLS_CREDENTIAL_PSK, CONFIG_LAB_PSK,
				   strlen(CONFIG_LAB_PSK));

	if (r == 0) {
		r = tls_credential_add(PSK_TAG, TLS_CREDENTIAL_PSK_ID, CONFIG_LAB_PSK_ID,
				       strlen(CONFIG_LAB_PSK_ID));
	}

	return r;
}

/* Join the stored network at boot, so a power cut needs nobody at the shell */
static void thread_autostart(void)
{
	bool stored;

	openthread_mutex_lock();
	stored = otDatasetIsCommissioned(openthread_get_default_instance());
	openthread_mutex_unlock();

	if (!stored) {
		LOG_INF("No Thread network stored: set one with \"ot dataset set active <hex>\", "
			"then \"ot ifconfig up\" and \"ot thread start\"");
		return;
	}
	if (openthread_run() == 0) {
		LOG_INF("Rejoining the stored Thread network");
	}
}

int main(void)
{
	int r;

	LOG_INF("ApiSens %s node v%s (structure from lab8_golden)", APP_NODE_KIND, APP_VERSION_STRING);

	r = psk_register();

	if (r == 0) {
		r = coap_service_start(&apisens);
	}
	if (r < 0) {
		LOG_ERR("CoAPS server not started (%d)", r);
	}

	if (!device_is_ready(strip)) {
		LOG_ERR("LED strip device not ready");
	} else {
		k_work_submit(&led_work);
		openthread_state_changed_callback_register(&ot_state_cb);
	}

	if (watchdog_start() < 0) {
		LOG_ERR("Watchdog not armed");
	}
	thread_autostart();

	LOG_INF("ApiSens %s node ready: CoAPS %s (%s) and /sys/health on UDP %u, "
		"PSK identity \"%s\". OpenThread commands start with \"ot\"; sensor tools with "
		"\"apisens\"; LED test with \"led\".", APP_NODE_KIND, APP_RESOURCE, reading_sensor_name(),
		coaps_port, CONFIG_LAB_PSK_ID);

	return 0;
}
