/* OpenThread runs as a Radio Co-Processor: Spinel frames on uart1 drive the
 * 802.15.4 radio. The only application code lights the board LED in steady dim
 * blue, so anyone can see that the RCP is powered and its firmware started.
 */
#include <zephyr/kernel.h>
#include <zephyr/drivers/led_strip.h>

static const struct device *const strip = DEVICE_DT_GET(DT_ALIAS(led_strip));

int main(void)
{
	struct led_rgb blue = { .r = 0x00, .g = 0x00, .b = 0x02 };

	if (device_is_ready(strip)) {
		(void)led_strip_update_rgb(strip, &blue, 1);
	}
	return 0;
}
