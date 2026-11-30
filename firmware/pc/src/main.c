#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aim_map.h"
#include "calib.h"
#include "guncon3_host.h"
#include "hardware/clocks.h"
#include "hardware/watchdog.h"
#include "led_status.h"
#include "net_web.h"
#include "pc_hid.h"
#include "pc_keymap.h"
#include "pc_mode.h"
#include "pico/flash.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "pio_usb.h"
#include "settings.h"
#include "tusb.h"
#ifdef GC_WS2812_PIN
#include "ws2812.h"
#endif
#include "xlog.h"

#define STALE_US 100000u
#define CONFIG_WAIT_MS   3000u
#define CONFIG_SAMPLE_MS 500u
#define PROFILE_MODIFIERS (GC3_BTN_C2 | GC3_BTN_TRIGGER)
#define PROFILE_DIRECTIONS (GC3_BTN_B1 | GC3_BTN_B2)
#define PROFILE_PREVIEW_MS 1000u

static settings_t settings;
static calib_t cal;
static led_status_t led;
static guncon3_snapshot_t snap;
static bool mute_buttons;
static pc_profiles_t profiles;
static bool profile_controls_held;
static uint32_t profile_preview_until_ms;
bool pc_web_mode;
static uint32_t reboot_at_ms;

static uint32_t now_ms(void) {
    return to_ms_since_boot(get_absolute_time());
}

static void core1_main(void) {
    flash_safe_execute_core_init();
    pio_usb_configuration_t cfg = PIO_USB_DEFAULT_CONFIG;
    cfg.pin_dp = GC_PIO_USB_DP_PIN;
    tuh_configure(BOARD_TUH_RHPORT, TUH_CFGID_RPI_PIO_USB_CONFIGURATION, &cfg);
    tuh_init(BOARD_TUH_RHPORT);
    while (true) {
        tuh_task();
        guncon3_host_task();
    }
}

static bool input_fresh(void) {
    return snap.connected && (time_us_32() - snap.last_us) < STALE_US;
}

static bool aim_valid(void) {
    return input_fresh() && !(snap.state.buttons & GC3_IND2);
}

static int8_t stick_axis(uint8_t raw) {
    int value = (int)raw - 127;
    if (value < -127)
        value = -127;
    if (value > 127)
        value = 127;
    return (int8_t)value;
}

static uint8_t gamepad_buttons(uint16_t b) {
    uint8_t out = 0;
    if (b & GC3_BTN_A1)      out |= PC_PAD_A;
    if (b & GC3_BTN_A2)      out |= PC_PAD_B;
    if (b & GC3_BTN_B1)      out |= PC_PAD_X;
    if (b & GC3_BTN_B2)      out |= PC_PAD_Y;
    if (b & GC3_BTN_A_CLICK) out |= PC_PAD_L3;
    if (b & GC3_BTN_B_CLICK) out |= PC_PAD_R3;
    // C1+C2 is reserved for calibration; do not leak the combo to a game.
    if ((b & (GC3_BTN_C1 | GC3_BTN_C2)) != (GC3_BTN_C1 | GC3_BTN_C2)) {
        if (b & GC3_BTN_C1) out |= PC_PAD_BACK;
        if (b & GC3_BTN_C2) out |= PC_PAD_START;
    }
    return out;
}

static bool profile_switch(uint16_t buttons) {
    static uint16_t previous;
    uint16_t pressed = buttons & ~previous;
    previous = buttons;

    bool modifiers = (buttons & PROFILE_MODIFIERS) == PROFILE_MODIFIERS;
    bool can_switch = !cal.active && !(buttons & GC3_BTN_C1) && modifiers;
    if (can_switch)
        profile_controls_held = true;
    // Consume the chord until its buttons are up, including either release order.
    if (!(buttons & (PROFILE_MODIFIERS | PROFILE_DIRECTIONS)))
        profile_controls_held = false;

    uint16_t direction = buttons & PROFILE_DIRECTIONS;
    if (!can_switch || !(pressed & direction) || direction == PROFILE_DIRECTIONS)
        return false;

    unsigned step = direction == GC3_BTN_B1 ? PC_PROFILE_COUNT - 1 : 1;
    uint8_t slot = (profiles.active + step) % PC_PROFILE_COUNT;
    if (!pc_profiles_activate(&profiles, slot))
        return false;
    profile_preview_until_ms = now_ms() + PROFILE_PREVIEW_MS;
    return true;
}

static void calibration_task(bool fresh, uint16_t b) {
    if (!fresh)
        return;

    bool trigger = b & GC3_BTN_TRIGGER;

    bool combo = (b & (GC3_BTN_C1 | GC3_BTN_C2)) == (GC3_BTN_C1 | GC3_BTN_C2);
    aim_map_t new_aim;
    calib_event_t ev = calib_update(&cal, trigger, combo, aim_valid(), snap.state.x, snap.state.y,
                                    now_ms(), &new_aim);
    switch (ev) {
    case CALIB_EV_POINT:
        led_status_event(&led, LED_EV_CAL_POINT, now_ms());
        break;
    case CALIB_EV_DONE:
        settings.aim = new_aim;
        settings.calibrated = true;
        settings_save(&settings);
        led_status_event(&led, LED_EV_CAL_DONE, now_ms());
        break;
    case CALIB_EV_FAILED:
        led_status_event(&led, LED_EV_CAL_FAILED, now_ms());
        break;
    default:
        break;
    }

    if (cal.active)
        mute_buttons = true;
    else if (!trigger)
        mute_buttons = false;
}

static void hid_task(void) {
    static uint32_t last_seq;
    static pc_mouse_report_t mouse = {.x = 16384, .y = 16384};
    static pc_mouse_report_t sent_mouse = {.x = UINT16_MAX, .y = UINT16_MAX};
    static pc_gamepad_report_t sent_pad;
    static pc_keyboard_report_t sent_keyboard;
    static bool pad_sent, keyboard_sent;
    static bool release_pad, release_keyboard;
    static pc_key_state_t key_state;

    guncon3_host_get(&snap);
    bool fresh_packet = snap.seq != last_seq;
    if (fresh_packet)
        last_seq = snap.seq;
    bool fresh_input = input_fresh();
    bool valid = aim_valid();
    uint16_t b = fresh_input ? snap.state.buttons : 0;
    if (profile_switch(b)) {
        // An endpoint can be busy on the switching frame. Retry the release before sending new input.
        release_pad = memcmp(&sent_pad, &(pc_gamepad_report_t){0}, sizeof(sent_pad)) != 0;
        release_keyboard = memcmp(&sent_keyboard, &(pc_keyboard_report_t){0}, sizeof(sent_keyboard)) != 0;
        key_state = (pc_key_state_t){0};
    }
    if (profile_controls_held)
        b &= ~(PROFILE_MODIFIERS | PROFILE_DIRECTIONS);
    calibration_task(fresh_packet, b);

    bool send_input = fresh_input && !mute_buttons && !profile_controls_held;
    const pc_profile_t *profile = &profiles.slots[profiles.active];

    if (valid) {
        float u, v;
        if (aim_map_apply(&settings.aim, snap.state.x, snap.state.y, &u, &v)) {
            if (u < 0.0f) u = 0.0f;
            if (u > 1.0f) u = 1.0f;
            if (v < 0.0f) v = 0.0f;
            if (v > 1.0f) v = 1.0f;
            mouse.x = (uint16_t)(u * 32767.0f + 0.5f);
            mouse.y = (uint16_t)(v * 32767.0f + 0.5f);
        } else {
            valid = false;
        }
    }

    // Tracking loss holds the last absolute position and releases the click.
    mouse.buttons = valid && send_input && (b & GC3_BTN_TRIGGER) ? 1 : 0;

    pc_gamepad_report_t pad = {0};
    uint8_t buttons = send_input ? gamepad_buttons(b) : 0;
    if (send_input && !release_pad) {
        pad.buttons = buttons;
        pad.lx = stick_axis(snap.state.stick_a_x);
        pad.ly = stick_axis(snap.state.stick_a_y);
        pad.rx = stick_axis(snap.state.stick_b_x);
        pad.ry = stick_axis(snap.state.stick_b_y);
    }

    if (tud_hid_n_ready(PC_HID_ITF_MOUSE) && memcmp(&mouse, &sent_mouse, sizeof(mouse)) != 0 &&
        tud_hid_n_report(PC_HID_ITF_MOUSE, 0, &mouse, sizeof(mouse)))
        sent_mouse = mouse;

    if ((profile->gamepad_enabled || release_pad) && tud_hid_n_ready(PC_HID_ITF_GAMEPAD) &&
        (!pad_sent || memcmp(&pad, &sent_pad, sizeof(pad)) != 0) &&
        tud_hid_n_report(PC_HID_ITF_GAMEPAD, 0, &pad, sizeof(pad))) {
        sent_pad = pad;
        pad_sent = true;
        release_pad = false;
    }

    if (profile->keyboard_enabled || release_keyboard) {
        pc_keyboard_report_t keyboard;
        pc_keymap_make_report(&profile->keymap, &key_state, buttons, snap.state.stick_a_x,
                              snap.state.stick_a_y, snap.state.stick_b_x, snap.state.stick_b_y,
                              send_input && !release_keyboard, &keyboard);
        if (tud_hid_n_ready(PC_HID_ITF_KEYBOARD) &&
            (!keyboard_sent || memcmp(&keyboard, &sent_keyboard, sizeof(keyboard)) != 0) &&
            tud_hid_n_report(PC_HID_ITF_KEYBOARD, 0, &keyboard, sizeof(keyboard))) {
            sent_keyboard = keyboard;
            keyboard_sent = true;
            release_keyboard = false;
        }
    }
}

// HTTP calibration API used by firmware/src/net_web.c and calibrate.html.
void web_api_cmd(const char *line, char *resp, size_t n) {
    if (pc_profiles_command(&profiles, line, resp, n)) {
        return;
    } else if (strncmp(line, "#cal", 4) == 0) {
        float raw[CALIB_POINTS][2], screen[CALIB_POINTS][2];
        const char *p = line + 4;
        char *end;
        for (int i = 0; i < CALIB_POINTS; i++) {
            float value[4];
            for (int k = 0; k < 4; k++) {
                value[k] = strtof(p, &end);
                if (end == p) {
                    snprintf(resp, n, "@CAL FAIL parse");
                    return;
                }
                p = end;
            }
            screen[i][0] = value[0];
            screen[i][1] = value[1];
            raw[i][0] = value[2];
            raw[i][1] = value[3];
        }
        aim_map_t map;
        float error = -1.0f;
        if (calib_solve_points(raw, screen, &map, &error)) {
            settings.aim = map;
            settings.calibrated = true;
            settings_save(&settings);
            led_status_event(&led, LED_EV_CAL_DONE, now_ms());
            snprintf(resp, n, "@CAL OK %.4f", error);
        } else {
            led_status_event(&led, LED_EV_CAL_FAILED, now_ms());
            snprintf(resp, n, "@CAL FAIL %.4f", error);
        }
    } else if (strncmp(line, "#get", 4) == 0) {
        const float *h = settings.aim.h;
        snprintf(resp, n, "@CFG %d %d %g %g %g %g %g %g %g %g %g PC", settings.calibrated,
                 settings.video, h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7], h[8]);
    } else if (strncmp(line, "#reset", 6) == 0) {
        settings_default(&settings);
        settings_save(&settings);
        snprintf(resp, n, "@OK");
    } else if (strncmp(line, "#finish", 7) == 0) {
        snprintf(resp, n, "@OK");
        reboot_at_ms = now_ms() + 500;
    } else if (strncmp(line, "#psxadj", 7) == 0) {
        // Compatibility response for the shared page; PC HID has no PSX range adjustment.
        snprintf(resp, n, "@PSXADJ 0 0 0 0 0 32767 0 32767");
    } else if (strncmp(line, "#gun", 4) == 0) {
        // Compatibility response for controls that are irrelevant to the PC HID target.
        snprintf(resp, n, "@GUN 0 1 0 0");
    } else {
        snprintf(resp, n, "@ERR unknown");
    }
}

size_t web_api_raw(uint32_t *seq, char *buf, size_t n) {
    if (!snap.connected || snap.seq == *seq)
        return 0;
    *seq = snap.seq;
    float u = -1.0f, v = -1.0f;
    aim_map_apply(&settings.aim, snap.state.x, snap.state.y, &u, &v);
    int len = snprintf(buf, n, "@R %d %d %04X %.4f %.4f", snap.state.x, snap.state.y,
                       snap.state.buttons, u, v);
    return len < 0 ? 0 : (size_t)len;
}

static void led_task(void) {
    static const rgb_t profile_colors[PC_PROFILE_COUNT] = {
        {0, 255, 0}, {0, 0, 255}, {255, 0, 255}, {0, 255, 255},
    };
    static bool trigger_was_down;
    bool trigger = input_fresh() && (snap.state.buttons & GC3_BTN_TRIGGER);
    uint32_t ms = now_ms();
    if (trigger && !trigger_was_down && !profile_controls_held)
        led_status_event(&led, LED_EV_TRIGGER, ms);
    trigger_was_down = trigger;
    static uint32_t next_us;
    uint32_t now = time_us_32();
    if ((int32_t)(now - next_us) < 0)
        return;
    next_us = now + 10000;
    bool valid = aim_valid();
    rgb_t color = led_status_color(&led, snap.connected, valid, cal.active, ms);
    // Match the console firmware: cyan identifies Web configuration while
    // waiting for a browser to connect.
    if (pc_web_mode && net_web_clients() == 0 && led.ev == LED_EV_NONE)
        color = (rgb_t){0, 200, 255};
    if (profile_preview_until_ms && (int32_t)(ms - profile_preview_until_ms) >= 0)
        profile_preview_until_ms = 0;
    if (!pc_web_mode && !cal.active && snap.connected &&
        (profile_controls_held || (led.ev == LED_EV_NONE && (valid || profile_preview_until_ms))))
        color = profile_colors[profiles.active];
#ifdef GC_WS2812_PIN
    ws2812_set(color.r, color.g, color.b);
#endif
#ifdef PICO_DEFAULT_LED_PIN
    gpio_put(PICO_DEFAULT_LED_PIN, color.r || color.g || color.b);
#endif
}

int main(void) {
    set_sys_clock_khz(120000, true);
    stdio_init_all();

#ifdef PICO_DEFAULT_LED_PIN
    gpio_init(PICO_DEFAULT_LED_PIN);
    gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT);
#endif
    settings_load(&settings);
    pc_profiles_load(&profiles);
    calib_init(&cal);
    led_status_init(&led);
#ifdef GC_WS2812_PIN
    ws2812_init(GC_WS2812_PIN);
#endif
    xlog_init();
    guncon3_host_init();

    multicore_reset_core1();
    multicore_launch_core1(core1_main);

    // C1 held during startup selects NCM web configuration instead of HID.
    uint32_t start_ms = now_ms(), first_packet_ms = 0;
    while (now_ms() - start_ms < CONFIG_WAIT_MS) {
        guncon3_host_get(&snap);
        led_task();
        if (snap.connected && snap.seq > 0) {
            if (!first_packet_ms)
                first_packet_ms = now_ms() - start_ms;
            if (snap.state.buttons & GC3_BTN_C1) {
                pc_web_mode = true;
                break;
            }
            if (now_ms() - start_ms >= first_packet_ms + CONFIG_SAMPLE_MS)
                break;
        }
        sleep_ms(2);
    }

    tud_init(BOARD_TUD_RHPORT);
    if (pc_web_mode)
        net_web_init();

    while (true) {
        tud_task();
        if (pc_web_mode) {
            guncon3_host_get(&snap);
            net_web_task();
            if (reboot_at_ms && (int32_t)(now_ms() - reboot_at_ms) >= 0)
                watchdog_reboot(0, 0, 0);
        } else {
            hid_task();
        }
        led_task();
    }
}
