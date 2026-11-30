#pragma once

#include "calib.h"

void console_led_init(void);
void console_led_calibration_event(calib_event_t event);
void console_led_update(bool connected, bool aim_valid, bool trigger, bool calibrating, bool waiting_for_browser);
