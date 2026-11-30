#include "led_status.h"

static const rgb_t OFF = {0, 0, 0};
static const rgb_t RED = {255, 0, 0};
static const rgb_t GREEN = {0, 255, 0};
static const rgb_t YELLOW = {255, 150, 0};
static const rgb_t BLUE = {0, 0, 255};
static const rgb_t WHITE = {255, 255, 255};

void led_status_init(led_status_t *s) {
    s->ev = LED_EV_NONE;
    s->ev_ms = 0;
}

static uint32_t duration(led_event_t ev) {
    switch (ev) {
    case LED_EV_TRIGGER: return LED_TRIGGER_MS;
    case LED_EV_CAL_POINT: return LED_POINT_MS;
    case LED_EV_CAL_DONE:
    case LED_EV_CAL_FAILED: return LED_BLINK3_MS;
    default: return 0;
    }
}

static int priority(led_event_t ev) {
    switch (ev) {
    case LED_EV_TRIGGER: return 1;
    case LED_EV_CAL_POINT: return 2;
    case LED_EV_CAL_DONE:
    case LED_EV_CAL_FAILED: return 3;
    default: return 0;
    }
}

static bool active(const led_status_t *s, uint32_t now_ms) {
    return s->ev != LED_EV_NONE && now_ms - s->ev_ms < duration(s->ev);
}

void led_status_event(led_status_t *s, led_event_t ev, uint32_t now_ms) {
    if (active(s, now_ms) && priority(ev) < priority(s->ev))
        return;
    s->ev = ev;
    s->ev_ms = now_ms;
}

rgb_t led_status_color(led_status_t *s, bool connected, bool aim_valid, bool calibrating, uint32_t now_ms) {
    if (active(s, now_ms)) {
        uint32_t t = now_ms - s->ev_ms;
        switch (s->ev) {
        case LED_EV_CAL_DONE: return (t / 150) % 2 == 0 ? GREEN : OFF;
        case LED_EV_CAL_FAILED: return (t / 150) % 2 == 0 ? RED : OFF;
        default: return WHITE;
        }
    }
    s->ev = LED_EV_NONE;
    if (calibrating)
        return (now_ms / 100) % 2 == 0 ? BLUE : OFF;   // 200ms 周期
    if (!connected)
        return (now_ms / 500) % 2 == 0 ? RED : OFF;    // 1 秒周期
    return aim_valid ? GREEN : YELLOW;
}
