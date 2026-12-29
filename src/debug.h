#pragma once
#include <stdbool.h>

void debug_led_init(void);
void debug_led_shift_result(int action, bool ok);

void debug_console_wait_ready(void);
