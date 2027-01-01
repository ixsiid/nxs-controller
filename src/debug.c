#include "debug.h"

#if defined(CONFIG_APP_DEBUG_CONSOLE)

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>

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

#else /* !CONFIG_APP_DEBUG_CONSOLE */

void debug_console_wait_ready(void) {}

#endif