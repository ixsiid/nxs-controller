#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/drivers/watchdog.h>
#include <zephyr/pm/device.h>
#include <zephyr/sys/poweroff.h>
#include <zephyr/bluetooth/bluetooth.h>

#include "nxs_wireless_client.h"
#include "nxs_macaddr.h"
#include "led.h"
#include "debug.h"

#define NON_WAKEUP_RESET_REASON (\
    RESET_PIN | RESET_SOFTWARE | \
    RESET_POR | RESET_DEBUG |\
    RESET_WATCHDOG | RESET_CPU_LOCKUP)

static const struct gpio_dt_spec btn_up	  = GPIO_DT_SPEC_GET(DT_ALIAS(sw0), gpios);
static const struct gpio_dt_spec btn_down = GPIO_DT_SPEC_GET(DT_ALIAS(sw1), gpios);

static K_SEM_DEFINE(sem_button, 0, 1);
static int action; /* 1=up, -1=down */

#define SHIFT_TIMEOUT_MS 4000
#define WDT_TIMEOUT_MS 8000
static int watchdog_start() {
    const struct device* wdt = DEVICE_DT_GET(DT_NODELABEL(wdt0));
    const struct wdt_timeout_cfg cfg = {
        .window = {.min = 0, .max = WDT_TIMEOUT_MS},
        .flags = WDT_FLAG_RESET_SOC,
    };

    if (!device_is_ready(wdt)) return -ENODEV;

    int channel = wdt_install_timeout(wdt, &cfg);
    if (channel < 0) return channel;

    return wdt_setup(wdt, WDT_OPT_PAUSE_HALTED_BY_DBG);
}

#if defined(CONFIG_APP_DEBUG_CONSOLE)
static struct gpio_callback btn_up_cb, btn_down_cb;

static void btn_up_handler(const struct device* dev, struct gpio_callback* cb, uint32_t pins) {
	printk("btn_up_handler fired\n");
	action = 1;
	k_sem_give(&sem_button);
}

static void btn_down_handler(const struct device* dev, struct gpio_callback* cb, uint32_t pins) {
	printk("btn_down_handler fired\n");
	action = -1;
	k_sem_give(&sem_button);
}

static void buttons_init_edge(void) {
	printk("run button init edge\n");
	int ret;

	if (!gpio_is_ready_dt(&btn_up) || !gpio_is_ready_dt(&btn_down)) {
		printk("button gpio device not ready\n");
		return;
	}

	ret = gpio_pin_configure_dt(&btn_up, GPIO_INPUT);
	printk("configure btn_up: %d\n", ret);

	ret = gpio_pin_configure_dt(&btn_down, GPIO_INPUT);
	printk("configure btn_down: %d\n", ret);

	ret = gpio_pin_interrupt_configure_dt(&btn_up, GPIO_INT_EDGE_TO_ACTIVE);
	printk("interrupt configure btn_up: %d\n", ret);

	ret = gpio_pin_interrupt_configure_dt(&btn_down, GPIO_INT_EDGE_TO_ACTIVE);
	printk("interrupt configure btn_down: %d\n", ret);

	gpio_init_callback(&btn_up_cb, btn_up_handler, BIT(btn_up.pin));
	ret = gpio_add_callback(btn_up.port, &btn_up_cb);
	printk("add_callback btn_up: %d\n", ret);

	gpio_init_callback(&btn_down_cb, btn_down_handler, BIT(btn_down.pin));
	ret = gpio_add_callback(btn_down.port, &btn_down_cb);
	printk("add_callback btn_down: %d\n", ret);
}
#endif

#if DT_NODE_EXISTS(DT_NODELABEL(p25q16h))
static const struct device* ext_flash = DEVICE_DT_GET(DT_NODELABEL(p25q16h));
#endif

static void arm_wakeup_and_poweroff(void) {
	gpio_pin_configure_dt(&btn_up, GPIO_INPUT);
	gpio_pin_configure_dt(&btn_down, GPIO_INPUT);
	gpio_pin_interrupt_configure_dt(&btn_up, GPIO_INT_LEVEL_ACTIVE);
	gpio_pin_interrupt_configure_dt(&btn_down, GPIO_INT_LEVEL_ACTIVE);

#if DT_NODE_EXISTS(DT_NODELABEL(p25q16h))
	/* XIAOのオンボードQSPIフラッシュを明示的にディープパワーダウン。
	   やらないとSystem OFF中も~1mA食われ続ける */
	if (device_is_ready(ext_flash)) {
		pm_device_action_run(ext_flash, PM_DEVICE_ACTION_SUSPEND);
	}
#endif

	hwinfo_clear_reset_cause();
	sys_poweroff();
}

static void run_once(int action) {	 // aciton: 1 - up, -1 - down
	printk("run once\n");
    if (!(
        action == 1 ||
        action == -1
    )) {
	    printk("No supported action: %d\n", action);
        return;
    }

	bt_enable(NULL);
	printk("bt enabled\n");
	nxs_client_init(NXS_MAC, NXS_PIN);
	printk("nxs client initiated\n");

	printk("shift %s (%d): ", action == 1 ? "up" : action == -1 ? "down" : "unknown", action);
    enum nxs_result result = action ==  1 ? nxs_connect_up_disconnect(SHIFT_TIMEOUT_MS)
                           : action == -1 ? nxs_connect_down_disconnect(SHIFT_TIMEOUT_MS)
                           : NXS_ERR_UNDEFINED_ACTION;
           
	printk("%s(%d)\n", result == NXS_OK ? "ok" : "failed");
	led_shift_result(action, result);
}

int main(void) {
    
#if defined(CONFIG_APP_DEBUG_CONSOLE)
    led_init();
	printk("led initiated\n");

	debug_console_wait_ready();
	/* デバッグ時: System OFFに落とさず、エッジ割り込みで
	   ボタン入力を繰り返し受け付け続ける */
	printk("NXS remote (debug console build)\n");
	buttons_init_edge(); /* GPIO_INT_EDGE_TO_ACTIVEでの通常割り込み版 */

	while (1) {
		k_sem_take(&sem_button, K_FOREVER);

		run_once(action);
		k_msleep(300);
		k_sem_reset(&sem_button);
	}
#else
	uint32_t reset_cause = 0;
	hwinfo_get_reset_cause(&reset_cause);
    // ボタン入力は、起動後なるべく早いタイミングで確認する
    if (!(reset_cause & NON_WAKEUP_RESET_REASON)) {
		gpio_pin_configure_dt(&btn_up, GPIO_INPUT);
		gpio_pin_configure_dt(&btn_down, GPIO_INPUT);

        if (gpio_pin_get_dt(&btn_up) > 0) action = 1;
		else if (gpio_pin_get_dt(&btn_down) > 0) action = -1;
        else action = 0;
	}

    led_init();
	printk("led initiated\n");

    led_shift_result(action, NXS_OK);

    watchdog_start();

    if (reset_cause & RESET_WATCHDOG) led_watchdog_reset();
    if (!(reset_cause & NON_WAKEUP_RESET_REASON)) run_once(action);

	arm_wakeup_and_poweroff();
#endif
	return 0;
}