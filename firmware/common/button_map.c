#include "button_map.h"

#include "guncon2_proto.h"

#define GUNCON2_STICK_CLICKS (GC3_BTN_A_CLICK | GC3_BTN_B_CLICK)

static bool stick_left(uint8_t x) {
    return x < 128 - STICK_BUTTON_THRESHOLD;
}

static bool stick_right(uint8_t x) {
    return x > 128 + STICK_BUTTON_THRESHOLD;
}

psx_buttons_t button_map_psx(const guncon3_state_t *s) {
    uint16_t b = s->buttons;
    return (psx_buttons_t){
        .trigger = b & GC3_BTN_TRIGGER,
        .a = (b & (GC3_BTN_A1 | GC3_BTN_B1)) || stick_left(s->stick_a_x) || stick_left(s->stick_b_x),
        .b = (b & (GC3_BTN_A2 | GC3_BTN_B2)) || stick_right(s->stick_a_x) || stick_right(s->stick_b_x),
    };
}

bool button_map_guncon2_recal(const guncon3_state_t *s) {
    return (s->buttons & GUNCON2_STICK_CLICKS) == GUNCON2_STICK_CLICKS;
}

uint16_t button_map_guncon2(const guncon3_state_t *s) {
    uint16_t b = s->buttons, r = 0;
    if (b & GC3_BTN_TRIGGER)
        r |= GUNCON2_BTN_TRIGGER;
    if (b & (GC3_BTN_A1 | GC3_BTN_B1))
        r |= GUNCON2_BTN_A;
    if (b & (GC3_BTN_A2 | GC3_BTN_B2))
        r |= GUNCON2_BTN_B;
    if ((b & GUNCON2_STICK_CLICKS) && !button_map_guncon2_recal(s))
        r |= GUNCON2_BTN_C;
    // C1 + C2 はキャリブレーションの操作なのでゲームには渡さない
    if ((b & (GC3_BTN_C1 | GC3_BTN_C2)) != (GC3_BTN_C1 | GC3_BTN_C2)) {
        if (b & GC3_BTN_C1)
            r |= GUNCON2_BTN_START;
        if (b & GC3_BTN_C2)
            r |= GUNCON2_BTN_SELECT;
    }
    int x = button_map_dpad_axis(s->stick_a_x, s->stick_b_x);
    int y = button_map_dpad_axis(s->stick_a_y, s->stick_b_y);
    if (x < 0)
        r |= GUNCON2_BTN_LEFT;
    else if (x > 0)
        r |= GUNCON2_BTN_RIGHT;
    if (y < 0)
        r |= GUNCON2_BTN_UP;
    else if (y > 0)
        r |= GUNCON2_BTN_DOWN;
    return r;
}
