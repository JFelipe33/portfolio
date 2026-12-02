/* Node status on the LED, checked every second (2 Dec, team requests):
 *  - Raspberry watch: apisensd asks this node for its reading every few seconds.
 *    If no request arrives for GATEWAY_LOST_S, the Raspberry, its Thread radio
 *    (RCP) or the service is down, and the LED blinks red quickly. Any request
 *    clears it, with or without a reading. GATEWAY_GRACE_S after boot leaves
 *    time to join the network.
 *  - Sensor watch: if the node's own sensor gives no accepted reading for
 *    SENSOR_STALE_MS (unplugged, broken wire, no calibration), the LED blinks red
 *    until a reading comes back, so the problem shows at the hive as well.
 * Same file on both nodes (firmware/common).
 */
#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <zephyr/logging/log.h>

#include "app.h"

LOG_MODULE_REGISTER(gateway, LOG_LEVEL_INF);

#define GATEWAY_LOST_S  30
#define GATEWAY_GRACE_S 60
#define SENSOR_STALE_MS 10000
#define SENSOR_GRACE_S  20
#define CHECK_MS        1000
#define FAST_BLINK_MS   250
#define SLOW_BLINK_MS   500

static atomic_t lost;
static atomic_t sensor_bad;
static atomic_t blink_on;
static atomic_t last_seen_s; /* uptime in s of the last request from the Raspberry */

bool gateway_lost(void)
{
	return atomic_get(&lost);
}

bool sensor_fault(void)
{
	return atomic_get(&sensor_bad);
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
	int64_t now_ms = k_uptime_get();
	int64_t now_s = now_ms / MSEC_PER_SEC;
	struct reading r = reading_get();
	bool is_lost = now_s >= GATEWAY_GRACE_S && now_s - atomic_get(&last_seen_s) >= GATEWAY_LOST_S;
	bool is_bad = now_s >= SENSOR_GRACE_S && (!r.valid || now_ms - r.at_ms > SENSOR_STALE_MS);

	if (is_lost != (bool)atomic_get(&lost)) {
		if (is_lost) {
			LOG_WRN("No request from the Raspberry for %d s: LED blinks red fast", GATEWAY_LOST_S);
		}
		atomic_set(&lost, is_lost);
	}
	if (is_bad != (bool)atomic_get(&sensor_bad)) {
		if (is_bad) {
			LOG_WRN("No reading from the sensor for %d s: LED blinks red", SENSOR_STALE_MS / 1000);
		} else {
			LOG_INF("Sensor readings again: LED back to normal");
		}
		atomic_set(&sensor_bad, is_bad);
		led_refresh();
	}
	if (is_lost || is_bad) {
		atomic_set(&blink_on, !atomic_get(&blink_on));
		led_refresh();
	}
	k_work_schedule(k_work_delayable_from_work(work),
			K_MSEC(is_lost ? FAST_BLINK_MS : is_bad ? SLOW_BLINK_MS : CHECK_MS));
}

static K_WORK_DELAYABLE_DEFINE(watch_work, watch);

static int gateway_init(void)
{
	k_work_schedule(&watch_work, K_MSEC(CHECK_MS));
	return 0;
}

SYS_INIT(gateway_init, APPLICATION, 99);
