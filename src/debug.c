#include "debug.h"

#if defined(CONFIG_APP_DEBUG_LED)

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/uart.h>

static const struct gpio_dt_spec led_red   = GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);
static const struct gpio_dt_spec led_green = GPIO_DT_SPEC_GET(DT_ALIAS(led1), gpios);
static const struct gpio_dt_spec led_blue  = GPIO_DT_SPEC_GET(DT_ALIAS(led2), gpios);

void debug_led_init(void)
{
    gpio_pin_configure_dt(&led_red, GPIO_OUTPUT_INACTIVE);
    gpio_pin_configure_dt(&led_green, GPIO_OUTPUT_INACTIVE);
    gpio_pin_configure_dt(&led_blue, GPIO_OUTPUT_INACTIVE);
}

static void blink(const struct gpio_dt_spec *led, int times, int on_ms, int off_ms)
{
    for (int i = 0; i < times; i++) {
        gpio_pin_set_dt(led, 1);
        k_msleep(on_ms);
        gpio_pin_set_dt(led, 0);
        if (i + 1 < times) {
            k_msleep(off_ms);
        }
    }
}

void debug_led_shift_result(int action, bool ok)
{
    if (!ok) {
        blink(&led_red, 3, 100, 100);   /* 失敗: 赤3回点滅（上下共通） */
        return;
    }
    /* 成功: 方向で色を分ける（アップ=緑、ダウン=青） */
    blink(action == 1 ? &led_green : action == -1 ? &led_blue : &led_red, 1, 300, 0);
}


#define DTR_WAIT_TIMEOUT_MS 3000
#define DTR_POLL_INTERVAL_MS 100

void debug_console_wait_ready(void)
{
    const struct device *console = DEVICE_DT_GET(DT_CHOSEN(zephyr_console));

    /* ホスト側ターミナルがポートを開く(DTRが立つ)まで待つ。
       接続されていなければここで待ち続けるので、デバッグ時は
       先にターミナルを開いてからリセットすること */
    int64_t start = k_uptime_get();
    uint32_t dtr = 0;
    while (!dtr) {
        uart_line_ctrl_get(console, UART_LINE_CTRL_DTR, &dtr);
        if (dtr) break;
        if (k_uptime_get() - start > DTR_WAIT_TIMEOUT_MS) {
            /* DTRが来なくても諦めて先に進む。
               ターミナル側がDTRをアサートしない場合の保険 */
            break;
        }
        k_msleep(DTR_POLL_INTERVAL_MS);
    }
    k_msleep(200); /* ホスト側の受信バッファが安定するまで少し待つ */
}

#else /* !CONFIG_APP_DEBUG_LED */

void debug_led_init(void) {}
void debug_led_shift_result(int action, bool ok) {}
void debug_console_wait_ready(void) {}
void button_init_edge(void) {}

#endif