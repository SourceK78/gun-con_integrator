#include <stdarg.h>
#include <stdio.h>

#include "aim_map.h"
#include "calib.h"
#include "console_led.h"
#include "console_webconfig.h"
#include "guncon3_host.h"
#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "hardware/watchdog.h"
#include "net_web.h"
#include "pico/flash.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "pio_usb.h"
#include "saturn_sync.h"
#include "settings.h"
#include "tusb.h"
#include "xlog.h"

#define STALE_US 100000u
#define AIM_DROPOUT_HOLD_US 50000u
#define OUTPUT_UPDATE_US 1000u
#define CONFIG_WAIT_MS 3000u
#define CONFIG_SAMPLE_MS 500u

static settings_t settings;
static calib_t calibration;
static guncon3_snapshot_t snap;
static bool held_aim_valid;
static float held_aim_u, held_aim_v;
static uint32_t held_aim_us;
bool console_web_mode;
static bool native_usb_started;


static uint32_t now_ms(void) {
    return to_ms_since_boot(get_absolute_time());
}

#ifdef SATURN_STDIO_USB
static bool cdc_log_ready(void) {
    return native_usb_started && !console_web_mode && tud_cdc_connected();
}
#endif

static void saturn_out(const char *s) {
    fputs(s, stdout);
#ifdef SATURN_STDIO_USB
    if (cdc_log_ready()) {
        tud_cdc_write_str(s);
        tud_cdc_write_flush();
    }
#endif
}

static void saturn_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void saturn_printf(const char *fmt, ...) {
    char buf[384];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    saturn_out(buf);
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

void tuh_mount_cb(uint8_t daddr) {
    uint16_t vid = 0, pid = 0;
    tuh_vid_pid_get(daddr, &vid, &pid);
    xlog_printf("[usb] mount %04x:%04x\n", vid, pid);
}

void tuh_umount_cb(uint8_t daddr) {
    (void)daddr;
    xlog_printf("[usb] unmount\n");
}

static bool raw_aim_valid(void) {
    return snap.connected && (time_us_32() - snap.last_us) < STALE_US &&
           !(snap.state.buttons & GC3_IND2);
}

static void update_led(void) {
    bool trigger = snap.connected && (snap.state.buttons & GC3_BTN_TRIGGER);
    console_led_update(snap.connected, raw_aim_valid(), trigger, calibration.active,
                       console_web_mode && net_web_clients() == 0);
}

static void saturn_output_init(unsigned pin) {
    gpio_init(pin);
    gpio_disable_pulls(pin);
#ifdef SATURN_LVC3G07
    // 3G07のA入力は待機中High。端子側のオープンドレインは3G07が担う。
    gpio_put(pin, true);
    gpio_set_dir(pin, GPIO_OUT);
#else
    gpio_put(pin, false);
    gpio_set_dir(pin, GPIO_IN);
#endif
}

static void saturn_button_write(unsigned pin, bool low) {
#ifdef SATURN_LVC3G07
    gpio_put(pin, !low);
#else
    gpio_set_dir(pin, low ? GPIO_OUT : GPIO_IN);
#endif
}

static void update_outputs(void) {
    static uint32_t last_seq;
    guncon3_host_get(&snap);
    bool fresh = snap.seq != last_seq;
    bool raw_valid = raw_aim_valid();
    float u = -1, v = -1;
    if (raw_valid && !aim_map_apply(&settings.aim, snap.state.x, snap.state.y, &u, &v))
        raw_valid = false;

    uint32_t now_us = time_us_32();
    bool output_valid = raw_valid;
    if (raw_valid) {
        held_aim_valid = true;
        held_aim_u = u;
        held_aim_v = v;
        held_aim_us = now_us;
    } else if (held_aim_valid && snap.connected &&
               (now_us - snap.last_us) < STALE_US &&
               (now_us - held_aim_us) <= AIM_DROPOUT_HOLD_US) {
        output_valid = true;
        u = held_aim_u;
        v = held_aim_v;
    } else if (!snap.connected || (now_us - snap.last_us) >= STALE_US) {
        held_aim_valid = false;
    }

    if (fresh) {
        last_seq = snap.seq;
        uint16_t b = snap.state.buttons;
        bool combo = (b & (GC3_BTN_C1 | GC3_BTN_C2)) == (GC3_BTN_C1 | GC3_BTN_C2);
        aim_map_t new_aim;
        calib_event_t ev = calib_update(&calibration, b & GC3_BTN_TRIGGER, combo, raw_valid,
                                        snap.state.x, snap.state.y, now_ms(), &new_aim);
        console_led_calibration_event(ev);
        if (ev == CALIB_EV_STARTED)
            saturn_printf("[cal] start: top-left, top-right, bottom-right, bottom-left, center\n");
        else if (ev == CALIB_EV_POINT)
            saturn_printf("[cal] point %d/5\n", calibration.step);
        else if (ev == CALIB_EV_DONE) {
            settings.aim = new_aim;
            settings.calibrated = true;
            saturn_printf("[cal] done, center error %.3f, save %s\n", calibration.center_err,
                          settings_save(&settings) ? "ok" : "FAILED");
        } else if (ev == CALIB_EV_FAILED)
            saturn_printf("[cal] center check failed; retry\n");
        else if (ev == CALIB_EV_CANCELLED)
            saturn_printf("[cal] cancelled\n");
    }

    uint16_t b = snap.state.buttons;
    bool combo = (b & (GC3_BTN_C1 | GC3_BTN_C2)) == (GC3_BTN_C1 | GC3_BTN_C2);
    bool enabled = snap.connected && !calibration.active;
    saturn_button_write(SATURN_PIN_TRIGGER, enabled && (b & GC3_BTN_TRIGGER));
    saturn_button_write(SATURN_PIN_START, enabled && !combo && (b & (GC3_BTN_C1 | GC3_BTN_C2)));
    saturn_sync_set_aim(enabled && output_valid, u, v);
}

#ifdef SATURN_STDIO_USB
static void print_status(void) {
    static uint32_t last_ms;
    uint32_t now = now_ms();
    if (now - last_ms < 1000u)
        return;
    last_ms = now;
    saturn_sync_stats_t s;
    saturn_sync_get_stats(&s);
    float status_u = -1.0f, status_v = -1.0f;
    bool status_mapped = raw_aim_valid() &&
                         aim_map_apply(&settings.aim, snap.state.x, snap.state.y,
                                       &status_u, &status_v);
    saturn_printf("[status] GC3=%s seq=%lu err=%lu aim=%s raw=%ld,%ld uv=%.3f,%.3f; "
                  "sync fields=%lu field=%luus %s "
                  "edges=%lu lines=%lu first=%lu oe=%u; pulse=%s line=%u delay=%luns count=%lu miss=%lu\n",
                  snap.connected ? "ok" : "none", (unsigned long)snap.seq, (unsigned long)snap.errors,
                  status_mapped ? "valid" : "off", (long)snap.state.x, (long)snap.state.y,
                  (double)status_u, (double)status_v, (unsigned long)s.fields, (unsigned long)s.field_us,
                  s.pal ? "PAL" : "NTSC", (unsigned long)s.edges_per_field,
                  (unsigned long)s.line_edges_per_field, (unsigned long)s.first_full_edge,
                  s.oddeven ? 1u : 0u, s.armed ? "armed" : "off", s.target_line,
                  (unsigned long)s.target_delay_ns, (unsigned long)s.pulses,
                  (unsigned long)s.fifo_misses);
}
#endif

int main(void) {
    set_sys_clock_khz(120000, true);
    stdio_init_all();
    xlog_init();

    saturn_output_init(SATURN_PIN_TH);
    saturn_output_init(SATURN_PIN_START);
    saturn_output_init(SATURN_PIN_TRIGGER);

    console_led_init();
    console_led_update(false, false, false, false, false);

    saturn_printf("\nGun-Con Integrator Sega Saturn Virtua Gun prototype\n");
#ifdef SATURN_LVC3G07
    saturn_printf("Saturn outputs: SN74LVC3G07\n");
#endif
    saturn_printf("GC3 D+/D-=GP%u/%u, Saturn TH/Start/Trigger=GP%u/%u/%u, LM1881 CS/VS/OE=GP%u/%u/%u\n",
                  GC_PIO_USB_DP_PIN, GC_PIO_USB_DP_PIN + 1, SATURN_PIN_TH, SATURN_PIN_START,
                  SATURN_PIN_TRIGGER, SATURN_SYNC_PIN_CSYNC, SATURN_SYNC_PIN_VSYNC,
                  SATURN_SYNC_PIN_ODDEVEN);

    bool loaded = settings_load(&settings);
    calib_init(&calibration);
    saturn_printf("settings %s%s\n", loaded ? "loaded" : "defaults",
                  settings.calibrated ? ", calibrated" : "");

    guncon3_host_init();
    saturn_sync_init(&(saturn_sync_pins_t){
        .pin_csync = SATURN_SYNC_PIN_CSYNC,
        .pin_vsync = SATURN_SYNC_PIN_VSYNC,
        .pin_oddeven = SATURN_SYNC_PIN_ODDEVEN,
        .pin_latch = SATURN_PIN_TH,
    });
    multicore_reset_core1();
    multicore_launch_core1(core1_main);

    uint32_t mode_start = now_ms(), first_packet = 0;
    while (now_ms() - mode_start < CONFIG_WAIT_MS) {
        guncon3_host_get(&snap);
        update_led();
        if (snap.connected && snap.seq) {
            if (!first_packet) first_packet = now_ms() - mode_start;
            if (snap.state.buttons & GC3_BTN_C1) {
                console_web_mode = true;
                break;
            }
            if (now_ms() - mode_start >= first_packet + CONFIG_SAMPLE_MS) break;
        }
        sleep_ms(2);
    }

    if (console_web_mode) {
        tud_init(BOARD_TUD_RHPORT);
        native_usb_started = true;
        console_webconfig_bind(&settings, &snap, "SATURN");
        net_web_init();
    } else {
#ifdef SATURN_STDIO_USB
        tud_init(BOARD_TUD_RHPORT);
        native_usb_started = true;
#endif
    }

    uint32_t last_output_us = 0;
    while (true) {
        if (console_web_mode) {
            tud_task();
            guncon3_host_get(&snap);
            net_web_task();
            update_led();
            if (console_webconfig_reboot_due()) watchdog_reboot(0, 0, 0);
            continue;
        }
        uint32_t now_us = time_us_32();
        if (now_us - last_output_us >= OUTPUT_UPDATE_US) {
            last_output_us = now_us;
            update_outputs();
            update_led();
        }
        if (native_usb_started) tud_task();
        char log_buf[256];
        while (xlog_drain(log_buf, sizeof(log_buf)))
            saturn_out(log_buf);
#ifdef SATURN_STDIO_USB
        // Keep periodic status formatting out of the standalone play loop.
        if (cdc_log_ready())
            print_status();
#endif
        tight_loop_contents();
    }
}
