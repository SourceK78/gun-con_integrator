#include "console_led.h"

#include "led_status.h"
#include "pico/stdlib.h"
#include "ws2812.h"

static led_status_t led;

void console_led_init(void) {
    led_status_init(&led);
    ws2812_init(PICO_DEFAULT_WS2812_PIN);
}

void console_led_calibration_event(calib_event_t event) {
    uint32_t now = to_ms_since_boot(get_absolute_time());
    switch (event) {
    case CALIB_EV_POINT: led_status_event(&led, LED_EV_CAL_POINT, now); break;
    case CALIB_EV_DONE: led_status_event(&led, LED_EV_CAL_DONE, now); break;
    case CALIB_EV_FAILED: led_status_event(&led, LED_EV_CAL_FAILED, now); break;
    default: break;
    }
}

void console_led_update(bool connected, bool aim_valid, bool trigger, bool calibrating, bool waiting_for_browser) {
    static bool trigger_was_down;
    static bool rendered;
    static uint32_t last_render_ms;
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (trigger && !trigger_was_down)
        led_status_event(&led, LED_EV_TRIGGER, now);
    trigger_was_down = trigger;

    if (rendered && now - last_render_ms < 10)
        return;
    rendered = true;
    last_render_ms = now;
    rgb_t color = led_status_color(&led, connected, aim_valid, calibrating, now);
    if (waiting_for_browser && led.ev == LED_EV_NONE)
        color = (rgb_t){0, 200, 255};
    ws2812_set(color.r, color.g, color.b);
}
