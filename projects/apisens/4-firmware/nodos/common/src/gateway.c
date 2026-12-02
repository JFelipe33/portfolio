/* Raspberry watch (2 Dec, team request): apisensd asks this node for its reading
 * every few seconds. If no request arrives for GATEWAY_LOST_S, the Raspberry,
 * its Thread radio (RCP) or the service is down, and the LED blinks red quickly
 * so the beekeeper notices it at the hive. The first request clears it.
 * GATEWAY_GRACE_S after boot leaves time to join the network. Same file on both nodes.
 */
#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <zephyr/logging/log.h>

#include "app.h"

LOG_MODULE_REGISTER(gateway, LOG_LEVEL_INF);

#define GATEWAY_LOST_S  30
#define GATEWAY_GRACE_S 60
#define CHECK_MS        1000
#define FAST_BLINK_MS   250

static atomic_t lost;
static atomic_t blink_on;
static atomic_t last_seen_s; /* uptime in s of the last request from the Raspberry */

bool gateway_lost(void)
{
	return atomic_get(&lost);
}

bool gateway_blink_phase(void)
{
	return atomic_get(&blink_on);
}

void gateway_seen(void)
{
	atomic_set(&last_seen_s, (atomic_val_t)(k_uptime_get() / MSEC_PER_SEC));
	if (atomic_set(&lost, false)) {
		LOG_INF("Requests from the Raspberry again: LED back to normal");
		led_refresh();
	}
}

static void watch(struct k_work *work)
{
	int64_t now_s = k_uptime_get() / MSEC_PER_SEC;
	bool was = atomic_get(&lost);
	bool is = now_s >= GATEWAY_GRACE_S && now_s - atomic_get(&last_seen_s) >= GATEWAY_LOST_S;

	if (is && !was) {
		LOG_WRN("No request from the Raspberry for %d s: LED blinks red", GATEWAY_LOST_S);
		atomic_set(&lost, true);
	}
	if (is) {
		atomic_set(&blink_on, !atomic_get(&blink_on));
		led_refresh();
	}
	k_work_schedule(k_work_delayable_from_work(work), K_MSEC(is ? FAST_BLINK_MS : CHECK_MS));
}

static K_WORK_DELAYABLE_DEFINE(watch_work, watch);

static int gateway_init(void)
{
	k_work_schedule(&watch_work, K_MSEC(CHECK_MS));
	return 0;
}

SYS_INIT(gateway_init, APPLICATION, 99);
