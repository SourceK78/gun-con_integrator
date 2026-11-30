#include <stdio.h>

#include "aim_map.h"
#include "button_map.h"
#include "calib.h"
#include "console_led.h"
#include "console_webconfig.h"
#include "dc_maple.h"
#include "dc_sync.h"
#include "guncon3_host.h"
#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "hardware/watchdog.h"
#include "net_web.h"
#include "pico/flash.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "pio_usb.h"
#include "settings.h"
#include "tusb.h"
#include "xlog.h"

#ifdef DC_USB_DIAGNOSTICS
#include <inttypes.h>
#include "pico/util/queue.h"
#endif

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

static uint32_t now_ms(void) {
    return to_ms_since_boot(get_absolute_time());
}

#ifdef DC_USB_DIAGNOSTICS
typedef struct {
    uint32_t ms, gc_seq, gc_errors, gc_age_us;
    uint16_t gc_buttons;
    bool gc_connected;
    dc_maple_stats_t maple;
    dc_sync_stats_t sync;
} usb_diag_sample_t;

static queue_t usb_diag_samples;
static queue_t usb_diag_rx_events;
static bool usb_diag_ready;

void dc_usb_diag_rx_event(const dc_rx_event_t *event) {
    queue_try_add(&usb_diag_rx_events, event);
}

static void usb_diag_capture(uint32_t now_us) {
    static uint32_t last_us;
    if (now_us - last_us < 250000u)
        return;
    last_us = now_us;

    usb_diag_sample_t sample = {
        .ms = now_ms(),
        .gc_seq = snap.seq,
        .gc_errors = snap.errors,
        .gc_age_us = snap.connected ? now_us - snap.last_us : 0,
        .gc_buttons = snap.state.buttons,
        .gc_connected = snap.connected,
    };
    dc_maple_get_stats(&sample.maple);
    dc_sync_get_stats(&sample.sync);
    queue_try_add(&usb_diag_samples, &sample);
}

static void usb_diag_send(void) {
    static char line[320];
    static size_t sent, size;
    static unsigned headers_sent;
    usb_diag_sample_t sample;
    dc_rx_event_t event;

    if (!tud_cdc_connected()) {
        headers_sent = 0;
        sent = size = 0;
        queue_try_remove(&usb_diag_samples, &sample);
        queue_try_remove(&usb_diag_rx_events, &event);
        return;
    }
    if (sent == size) {
        int len;
        if (headers_sent == 0) {
            len = snprintf(line, sizeof(line),
                           "ms,gc_connected,gc_seq,gc_errors,gc_age_us,gc_buttons_hex,"
                           "maple_connected,rx_started,rx_ended,packets,responses,bad_frames,"
                           "rx_timeouts,response_timeouts,gun_start_timeouts,resets,cmd_hex,phase,ab,"
                           "gun_windows,gun_pulses,fields,csync_edges,field_us,line_edges\r\n");
            headers_sent++;
        } else if (headers_sent == 1) {
            len = snprintf(line, sizeof(line),
                           "#rx,ms,reason,start_after_gun_us,end_after_gun_us,duration_us,"
                           "words,header_hex,received_crc_hex,calculated_crc_hex,ab\r\n");
            headers_sent++;
        } else if (queue_try_remove(&usb_diag_samples, &sample)) {
            const dc_maple_stats_t *m = &sample.maple;
            const dc_sync_stats_t *s = &sample.sync;
            len = snprintf(line, sizeof(line),
                           "%" PRIu32 ",%u,%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%04x,"
                           "%u,%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32 ","
                           "%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%02x,%u,%u,"
                           "%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32 "\r\n",
                           sample.ms, (unsigned)sample.gc_connected, sample.gc_seq,
                           sample.gc_errors, sample.gc_age_us, (unsigned)sample.gc_buttons,
                           (unsigned)m->connected, m->rx_starts, m->rx_ends, m->packets,
                           m->responses, m->crc_errors, m->rx_timeouts, m->response_timeouts,
                           m->gun_start_timeouts, m->resets, (unsigned)m->last_command,
                           (unsigned)m->phase, (unsigned)m->bus_levels, m->gun_windows,
                           m->gun_pulses, s->fields, s->csync_edges, s->field_us,
                           s->line_edges_per_field);
        } else if (queue_try_remove(&usb_diag_rx_events, &event)) {
            static const char *const reasons[] = {
                [DC_RX_BAD_SIZE] = "size",
                [DC_RX_BAD_LENGTH] = "length",
                [DC_RX_BAD_CHECKSUM] = "checksum",
                [DC_RX_TIMEOUT] = "timeout",
            };
            len = snprintf(line, sizeof(line),
                           "#rx,%" PRIu32 ",%s,%" PRId32 ",%" PRId32 ",%" PRIu32
                           ",%u,%08" PRIx32 ",%02x,%02x,%u\r\n",
                           event.ms, reasons[event.reason], event.start_after_gun_us,
                           event.end_after_gun_us, event.duration_us, (unsigned)event.words,
                           event.header, (unsigned)event.received_crc,
                           (unsigned)event.calculated_crc, (unsigned)event.bus_levels);
        } else {
            return;
        }
        if (len <= 0 || (size_t)len >= sizeof(line))
            return;
        sent = 0;
        size = (size_t)len;
    }
    uint32_t available = tud_cdc_write_available();
    if (available) {
        size_t remaining = size - sent;
        sent += tud_cdc_write(line + sent, remaining < available ? remaining : available);
        tud_cdc_write_flush();
    }
}
#endif

static void core1_main(void) {
    flash_safe_execute_core_init();
    pio_usb_configuration_t cfg = PIO_USB_DEFAULT_CONFIG;
    cfg.pin_dp = GC_PIO_USB_DP_PIN;
    tuh_configure(BOARD_TUH_RHPORT, TUH_CFGID_RPI_PIO_USB_CONFIGURATION, &cfg);
    tuh_init(BOARD_TUH_RHPORT);
#ifdef DC_USB_DIAGNOSTICS
    bool usb_diag_initialized = false;
#endif
    while (true) {
        tuh_task();
        guncon3_host_task();
#ifdef DC_USB_DIAGNOSTICS
        if (!usb_diag_initialized && __atomic_load_n(&usb_diag_ready, __ATOMIC_ACQUIRE))
            usb_diag_initialized = tud_init(BOARD_TUD_RHPORT);
        if (usb_diag_initialized) {
            tud_task_ext(0, false);
            usb_diag_send();
        }
#endif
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

static bool aim_is_valid(void) {
    return snap.connected && (time_us_32() - snap.last_us) < STALE_US &&
           !(snap.state.buttons & GC3_IND2);
}

static void update_led(void) {
    bool trigger = snap.connected && (snap.state.buttons & GC3_BTN_TRIGGER);
    console_led_update(snap.connected, aim_is_valid(), trigger, calibration.active,
                       console_web_mode && net_web_clients() == 0);
}

static void update_outputs(void) {
    static uint32_t last_seq;
    guncon3_host_get(&snap);
    bool fresh = snap.seq != last_seq;
    bool raw_valid = aim_is_valid();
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
        // GunCon3 occasionally raises IND2 for only a few reports while the gun is
        // stationary. Its X/Y values are held in that state, so retain that point
        // briefly instead of reporting an immediate off-screen event.
        output_valid = true;
        u = held_aim_u;
        v = held_aim_v;
    } else {
        output_valid = false;
        if (!snap.connected || (now_us - snap.last_us) >= STALE_US)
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
            printf("[cal] start: top-left, top-right, bottom-right, bottom-left, center\n");
        else if (ev == CALIB_EV_POINT)
            printf("[cal] point %d/5\n", calibration.step);
        else if (ev == CALIB_EV_DONE) {
            settings.aim = new_aim;
            settings.calibrated = true;
            printf("[cal] done, center error %.3f\n", calibration.center_err);
            printf("[cal] save %s\n", settings_save(&settings) ? "ok" : "FAILED");
        } else if (ev == CALIB_EV_FAILED)
            printf("[cal] center check failed; retry\n");
        else if (ev == CALIB_EV_CANCELLED)
            printf("[cal] cancelled\n");
    }

    dc_controller_state_t c = {0};
    if (snap.connected && !calibration.active) {
        uint16_t b = snap.state.buttons;
        c.trigger = b & GC3_BTN_TRIGGER;
        c.a = b & (GC3_BTN_A1 | GC3_BTN_B1);
        c.b = b & (GC3_BTN_A2 | GC3_BTN_B2);
        c.start = b & (GC3_BTN_C1 | GC3_BTN_C2);
        int x = button_map_dpad_axis(snap.state.stick_a_x, snap.state.stick_b_x);
        int y = button_map_dpad_axis(snap.state.stick_a_y, snap.state.stick_b_y);
        c.left = x < 0;
        c.right = x > 0;
        c.up = y < 0;
        c.down = y > 0;
    }
    dc_maple_set_controller(&c);
    bool narrow_calibration = false;
#ifdef DC_X_THREE_POINT_DIAG
#if defined(DC_X_THREE_POINT_TOGGLE) || defined(DC_HOTD2_CALIBRATION_DIAG)
    enum { AIM_CALIBRATION, AIM_PLAY, AIM_FIXED };
#ifdef DC_HOTD2_CALIBRATION_DIAG
    static unsigned aim_mode = AIM_CALIBRATION;
#else
    static unsigned aim_mode = AIM_PLAY;
#endif
    static bool click_was_down = true; // Require a release before the first toggle.
    if (fresh && snap.connected) {
        bool click = (snap.state.buttons & GC3_BTN_A_CLICK) != 0;
        if (click && !click_was_down) {
#ifdef DC_HOTD2_CALIBRATION_DIAG
            aim_mode = aim_mode == AIM_FIXED ? AIM_CALIBRATION : aim_mode + 1;
#else
            aim_mode = aim_mode == AIM_FIXED ? AIM_PLAY : AIM_FIXED;
#endif
        }
        click_was_down = click;
    }
    narrow_calibration = aim_mode == AIM_CALIBRATION;
    const bool fixed_aim = aim_mode == AIM_FIXED;
#else
    const bool fixed_aim = true;
#endif
    if (output_valid && fixed_aim) {
        // Stick A is otherwise unused by the Dreamcast output. Select the
        // complete configured H range without changing menus or fire buttons.
        if (snap.state.stick_a_x < 96)
            u = 0.0f;
        else if (snap.state.stick_a_x > 160)
            u = 1.0f;
        else
            u = 0.5f;
        v = 0.5f;
    }
#endif
    dc_sync_set_aim(output_valid && !calibration.active, u, v, narrow_calibration);
}

static void print_status(void) {
    static uint32_t last;
    uint32_t now = now_ms();
    if (now - last < 1000)
        return;
    last = now;
    dc_maple_stats_t m;
    dc_sync_stats_t s;
    dc_maple_get_stats(&m);
    dc_sync_get_stats(&s);
    printf("[status] GC3 %s seq=%lu err=%lu; Maple %s raw=%lu/%lu pkt=%lu resp=%lu bad=%lu "
           "cmd=%02x AB=%u phase=%u gun=%lu/%lu; "
           "sync fields=%lu field=%luus edges=%lu line=%lu extra=%lu\n",
           snap.connected ? "ok" : "none", (unsigned long)snap.seq, (unsigned long)snap.errors,
           m.connected ? "connected" : "waiting", (unsigned long)m.rx_starts,
           (unsigned long)m.rx_ends, (unsigned long)m.packets,
           (unsigned long)m.responses, (unsigned long)m.crc_errors, m.last_command,
           m.bus_levels, m.phase,
           (unsigned long)m.gun_pulses, (unsigned long)m.gun_windows,
           (unsigned long)s.fields, (unsigned long)s.field_us, (unsigned long)s.edges_per_field,
           (unsigned long)s.line_edges_per_field, (unsigned long)s.extra_edges);
}

int main(void) {
    set_sys_clock_khz(120000, true); // Pico-PIO-USB requires a 12MHz multiple
    stdio_init_all();
    xlog_init();
    console_led_init();
    console_led_update(false, false, false, false, false);
    sleep_ms(100);
    printf("\nGun-Con Integrator Dreamcast prototype\n");
    printf("GunCon3 D+/D-=GP%u/%u, Maple A/B=GP%u/%u, LM1881 CS/VS/OE=GP%u/%u/%u\n",
           GC_PIO_USB_DP_PIN, GC_PIO_USB_DP_PIN + 1, DC_MAPLE_PIN_A, DC_MAPLE_PIN_A + 1,
           DC_SYNC_PIN_CSYNC, DC_SYNC_PIN_VSYNC, DC_SYNC_PIN_ODDEVEN);

    bool loaded = settings_load(&settings);
    calib_init(&calibration);
    printf("settings %s%s\n", loaded ? "loaded" : "defaults", settings.calibrated ? ", calibrated" : "");

    guncon3_host_init();
    dc_sync_init(&(dc_sync_pins_t){
        .pin_csync = DC_SYNC_PIN_CSYNC,
        .pin_vsync = DC_SYNC_PIN_VSYNC,
        .pin_oddeven = DC_SYNC_PIN_ODDEVEN,
    });
    dc_maple_init(DC_MAPLE_PIN_A);
#ifdef DC_USB_DIAGNOSTICS
    queue_init(&usb_diag_samples, sizeof(usb_diag_sample_t), 8);
    queue_init(&usb_diag_rx_events, sizeof(dc_rx_event_t), 64);
#endif
    // Maple側のPIO/DMA確保を完了してからPIO-USBのcore1を起動する。
    multicore_reset_core1();
    multicore_launch_core1(core1_main);

    uint32_t mode_start = now_ms(), first_packet = 0;
    while (now_ms() - mode_start < CONFIG_WAIT_MS) {
        dc_maple_task();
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
        sleep_ms(1);
    }
    if (console_web_mode) {
        tud_init(BOARD_TUD_RHPORT);
        console_webconfig_bind(&settings, &snap, "DREAMCAST");
        net_web_init();
    }
#ifdef DC_USB_DIAGNOSTICS
    if (!console_web_mode)
        __atomic_store_n(&usb_diag_ready, true, __ATOMIC_RELEASE);
#endif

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
        dc_maple_task();
        uint32_t now_us = time_us_32();
        if (now_us - last_output_us >= OUTPUT_UPDATE_US) {
            last_output_us = now_us;
            update_outputs();
            // 照準計算中に受信が完了している場合、すぐ応答処理へ戻る。
            dc_maple_task();
            update_led();
        }
#ifdef DC_USB_DIAGNOSTICS
        usb_diag_capture(time_us_32());
#endif
#ifdef DC_UART_DIAGNOSTICS
        char log_buf[256];
        while (xlog_drain(log_buf, sizeof(log_buf)))
            printf("%s", log_buf);
        print_status();
#endif
        tight_loop_contents();
    }
}

