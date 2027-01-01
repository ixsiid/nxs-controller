#include <zephyr/drivers/gpio.h>

static const struct gpio_dt_spec led_red   = GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);
static const struct gpio_dt_spec led_green = GPIO_DT_SPEC_GET(DT_ALIAS(led1), gpios);
static const struct gpio_dt_spec led_blue  = GPIO_DT_SPEC_GET(DT_ALIAS(led2), gpios);

void led_init(void) {
	gpio_pin_configure_dt(&led_red, GPIO_OUTPUT_INACTIVE);
	gpio_pin_configure_dt(&led_green, GPIO_OUTPUT_INACTIVE);
	gpio_pin_configure_dt(&led_blue, GPIO_OUTPUT_INACTIVE);
}

static void blink(const struct gpio_dt_spec* led, uint32_t times, int on_ms, int off_ms) {
	for (uint32_t i = 0; i < times; i++) {
		gpio_pin_set_dt(led, 1);
		k_msleep(on_ms);
		gpio_pin_set_dt(led, 0);
		if (i + 1 < times) {
			k_msleep(off_ms);
		}
	}
}

void led_shift_result(int action, uint32_t err) {
	if (err) {
		blink(&led_red, err, 150, 200);
		return;
	}

	/* 成功: 方向で色を分ける（アップ=緑、ダウン=青） */
	blink(action == 1 ? &led_green
	    : action == -1 ? &led_blue
	    : &led_red, 1, 300, 0);
}

void led_watchdog_reset() {
	/* 前回の起動がWDTで打ち切られた: 白1回 */
	// ToDo: blink関数を混色対応化する
	gpio_pin_set_dt(&led_red, 1);
	gpio_pin_set_dt(&led_green, 1);
	gpio_pin_set_dt(&led_blue, 1);
	k_msleep(300);
	gpio_pin_set_dt(&led_red, 0);
	gpio_pin_set_dt(&led_green, 0);
	gpio_pin_set_dt(&led_blue, 0);
}
