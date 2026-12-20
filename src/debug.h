#pragma once
#include <stdbool.h>

void debug_led_init(void);
void debug_led_shift_result(bool up, bool ok);

void debug_console_wait_ready(void);
