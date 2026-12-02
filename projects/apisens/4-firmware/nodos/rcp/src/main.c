/* OpenThread runs as a Radio Co-Processor: Spinel frames on uart1 drive the
 * 802.15.4 radio. The application code only drives the board LED:
 *   steady dim blue   the Raspberry uses the radio (frames sent on its behalf)
 *                     and frames from the nodes arrive
 *   blinking red      for LINK_LOST_S, nothing sent (the Raspberry or its
 *                     otbr-agent is down) or nothing received (no node reaches it)
 * The two radio callbacks of OpenThread are wrapped at link time (CMakeLists.txt,
 * --wrap) to note when the last frame went out and came in; Zephyr's radio
 * platform stays untouched.
 */
#include <zephyr/kernel.h>
#include <zephyr/drivers/led_strip.h>
#include <openthread/platform/radio.h>

#define LINK_LOST_S  30
#define BOOT_GRACE_S 60
#define BLINK_MS     500

static const struct device *const strip = DEVICE_DT_GET(DT_ALIAS(led_strip));
static atomic_t last_tx_s, last_rx_s;

void __real_otPlatRadioTxDone(otInstance *aInstance, otRadioFrame *aFrame, otRadioFrame *aAckFrame,
			      otError aError);
void __real_otPlatRadioReceiveDone(otInstance *aInstance, otRadioFrame *aFrame, otError aError);

void __wrap_otPlatRadioTxDone(otInstance *aInstance, otRadioFrame *aFrame, otRadioFrame *aAckFrame,
			      otError aError)
{
	atomic_set(&last_tx_s, (atomic_val_t)(k_uptime_get() / MSEC_PER_SEC));
	__real_otPlatRadioTxDone(aInstance, aFrame, aAckFrame, aError);
}

void __wrap_otPlatRadioReceiveDone(otInstance *aInstance, otRadioFrame *aFrame, otError aError)
{
	if (aFrame != NULL && aError == OT_ERROR_NONE) {
		atomic_set(&last_rx_s, (atomic_val_t)(k_uptime_get() / MSEC_PER_SEC));
	}
	__real_otPlatRadioReceiveDone(aInstance, aFrame, aError);
}

int main(void)
{
	const struct led_rgb blue = { .r = 0x00, .g = 0x00, .b = 0x02 };
	const struct led_rgb red = { .r = 0x06, .g = 0x00, .b = 0x00 };
	const struct led_rgb off = { 0 };
	bool phase = false;

	if (!device_is_ready(strip)) {
		return 0;
	}
	for (;;) {
		int64_t now = k_uptime_get() / MSEC_PER_SEC;
		bool ok = now < BOOT_GRACE_S || (now - atomic_get(&last_tx_s) < LINK_LOST_S &&
						 now - atomic_get(&last_rx_s) < LINK_LOST_S);
		struct led_rgb px = ok ? blue : (phase ? red : off);

		(void)led_strip_update_rgb(strip, &px, 1);
		phase = !phase;
		k_msleep(BLINK_MS);
	}
	return 0;
}
