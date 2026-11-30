// GunCon3 を PIO-USB ホストで読み、PS1 GunCon (コントローラポート) と
// PS2 GunCon2 (ネイティブ USB) として本体に応答する。
//   core1: Pico-PIO-USB + TinyUSB ホスト (GunCon3)
//   core0: TinyUSB デバイス、PS1 ポートの割り込み、座標変換、キャリブレーション
//
// ネイティブ USB のモードは起動時の GC_MODE_PIN で決まる:
//   開放 (プルアップ) = デバッグ用 CDC (PC で状態表示・設定)
//   GND             = GunCon2 (PS2 の USB 端子につなぐ)
// RP2040-Zero 新基板では GC_HYPER_MODE_PIN を GND にすると Hyper Blaster、
// 両方開放で GunCon1 になる。スイッチは起動時に読み取る。
// PS1 ポートへの応答はどちらのモードでも動く。状態は常に UART0 (GPIO0/1) にも出る。
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "button_map.h"
#include "calib.h"
#include "guncon2_device.h"
#include "led_status.h"
#include "net_web.h"
#include "guncon3_host.h"
#include "hardware/clocks.h"
#include "hardware/gpio.h"
#if PICO_RP2040
#include "hardware/structs/vreg_and_chip_reset.h"
#define RESET_POR_BITS VREG_AND_CHIP_RESET_CHIP_RESET_HAD_POR_BITS
#define RESET_RUN_BITS VREG_AND_CHIP_RESET_CHIP_RESET_HAD_RUN_BITS
#define RESET_OTHER_BITS VREG_AND_CHIP_RESET_CHIP_RESET_HAD_PSM_RESTART_BITS
#define RESET_OTHER_NAME "PSM "
#define RESET_REASON_REG vreg_and_chip_reset_hw->chip_reset
#else
// RP2350 ではリセット原因は POWMAN にある
#include "hardware/structs/powman.h"
#define RESET_POR_BITS POWMAN_CHIP_RESET_HAD_POR_BITS
#define RESET_RUN_BITS POWMAN_CHIP_RESET_HAD_RUN_LOW_BITS
#define RESET_OTHER_BITS POWMAN_CHIP_RESET_HAD_BOR_BITS
#define RESET_OTHER_NAME "BOR "
#define RESET_REASON_REG powman_hw->chip_reset
#endif
#include "pico/flash.h"
#include "pico/bootrom.h"
#include "hardware/watchdog.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "pio_usb.h"
#include "psx_slave.h"
#include "settings.h"
#include "tusb.h"
#include "usb_mode.h"
#include "video_sync.h"
#include "ws2812.h"

// 状態表示の WS2812: CMake の GC_WS2812_PIN (外付け) か、基板の既定 (RP2040-Zero は GPIO16)
#if !defined(GC_WS2812_PIN) && defined(PICO_DEFAULT_WS2812_PIN)
#define GC_WS2812_PIN PICO_DEFAULT_WS2812_PIN
#endif
#include "xlog.h"

// 最後のパケットからこれ以上経ったら照準なしとして扱う
#define STALE_US 100000
// 起動時に GunCon3 のボタン (C1 = Web 設定モードに入る操作) を見るために待つ最大時間と、
// 最初のパケットの後も見続ける時間 (最初のパケットには前回の状態が残っていることがある)
#define CONFIG_WAIT_MS   3000
#define CONFIG_SAMPLE_MS 500

static settings_t settings;
static calib_t cal;
static guncon3_snapshot_t snap;  // core0 側で取り出した最新の状態
static bool stream = true;       // 座標を CDC に流し続けるか (人が読む形式)
static bool raw_stream;          // ブラウザのキャリブレーション画面向けに "@R ..." を流すか
static bool mute_buttons;        // キャリブレーション直後、トリガーを離すまでゲームにボタンを渡さない
static led_status_t led;
static uint32_t reset_reason;  // 起動時のリセット原因 (状態表示用)
static char boot_info[120];    // 起動時のモード判定の記録 (状態表示用)
#ifdef GC_SYNC_PIN_CSYNC
static bool sync_stream;       // 映像同期の測定値を 1 秒ごとに表示するか
static bool video_sync_active; // Hyper Blaster 選択時だけ LM1881 の割り込みを有効にする
static void print_sync(void);
#endif
#ifdef GC_SYNC_PIN_PULSE
static video_sync_pulse_t hb_pulse;  // 直近に設定したハイパーブラスターのパルス (表示用)
static int hb_test;                  // パルスの試験 (#hbtest): 0 = 通常、1 = 照準に関係なく画面中央、2 = ほぼ全ライン
static video_sync_pulse_t hb_test_pulse = {.first_edge = 125, .delay_ns = 30000, .lines = 1};
static uint8_t hb_lines = 4;  // 通常照準のパルス数 (#hblines、保存しない。HB_LINESと同じ既定値)
#endif

static uint32_t now_ms(void) {
    return to_ms_since_boot(get_absolute_time());
}

static void reset_settings(void) {
#ifdef GC_HYPER_MODE_PIN
    psx_gun_t boot_gun = settings.psx_gun;
#endif
    settings_default(&settings);
#ifdef GC_HYPER_MODE_PIN
    // 同期入力の初期化に使った起動時の銃種を維持する。
    settings.psx_gun = boot_gun;
#endif
}

static void core1_main(void) {
    // core0 がフラッシュに書く間、このコアを止められるようにする
    flash_safe_execute_core_init();

    pio_usb_configuration_t cfg = PIO_USB_DEFAULT_CONFIG;
    cfg.pin_dp = GC_PIO_USB_DP_PIN;
#ifdef GC_PIO_USB_SWAP
    // D+ が 1 つ上の GPIO に来ている配線
    cfg.pin_dp = GC_PIO_USB_DP_PIN + 1;
    cfg.pinout = PIO_USB_PINOUT_DMDP;
#endif
    tuh_configure(BOARD_TUH_RHPORT, TUH_CFGID_RPI_PIO_USB_CONFIGURATION, &cfg);
    tuh_init(BOARD_TUH_RHPORT);
    while (true) {
        tuh_task();
        guncon3_host_task();
    }
}

void tuh_mount_cb(uint8_t daddr) {
    uint16_t vid, pid;
    tuh_vid_pid_get(daddr, &vid, &pid);
    xlog_printf("[host] mount addr=%u %04X:%04X\r\n", daddr, vid, pid);
}

void tuh_umount_cb(uint8_t daddr) {
    xlog_printf("[host] unmount addr=%u\r\n", daddr);
}

static void out(const char *s) {
    fputs(s, stdout);
    if (tud_cdc_connected()) {
        tud_cdc_write_str(s);
        tud_cdc_write_flush();
    }
}

static void outf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void outf(const char *fmt, ...) {
    char buf[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    out(buf);
}

#define PSX_ADJ_LIMIT 120  // 微調整の上限 (PS1 GunCon の座標単位)

// ハイパーブラスターのパルス。照準の位置は PS1 GunCon と同じ座標 (X = 複合同期からの 8MHz クロック数、
// Y = ライン) で求めてから時間と同期の数に直すので、微調整 (psx_adj) もそのまま効く。
// 以下は実機で合わせる前の見込みの値:
//   HB_EDGE_OFFSET   LM1881 の垂直同期区間には半ライン間隔のエッジが入り、実機測定では1フィールド当たり
//                    全272エッジ - 通常ライン間隔254エッジ = 18エッジ多い。この差をライン座標へ加える。
//   HB_LINE_OFFSET / HB_DELAY_OFFSET_NS  DuckStation の既定値 (照準の12ライン上、横は約1.5us遅延) に合わせた。
//   HB_LINES         ホーンドアウルは1パルスでは照準を表示しなかった。実機比較では4ラインが最も安定したため既定にする。
//                    #hblines で再書き込みせず減らして安定性を比較できる。
#define HB_EDGE_OFFSET 18
#define HB_LINE_OFFSET (-12)
#define HB_LINES 4
#define HB_DELAY_OFFSET_NS 1500
// キャリブレーション端では手ぶれとGunCon3の測定ノイズでu/vがわずかに0..1を外れる。
// 実測では上端静止時 v=-0.015..0.032 だったため、5%までは画面内として端へ丸める。
#define HB_AIM_MARGIN 0.05f
// 静止時の揺れを抑える EMA の係数 (%、GunCon3 のパケットごと)。100 = 平滑化なし。#hbfilter で変える (保存しない)
static int hb_filter_pct = 100;

// PS1 に送る座標範囲 = NTSC/PAL の資料の値 + 微調整
static psx_guncon_range_t psx_range(void) {
    psx_guncon_range_t r = settings.video == VIDEO_PAL ? PSX_GUNCON_RANGE_PAL : PSX_GUNCON_RANGE_NTSC;
    r.x_min = (uint16_t)(r.x_min + settings.psx_adj[0]);
    r.x_max = (uint16_t)(r.x_max + settings.psx_adj[1]);
    r.y_min = (uint16_t)(r.y_min + settings.psx_adj[2]);
    r.y_max = (uint16_t)(r.y_max + settings.psx_adj[3]);
    return r;
}

static psx_guncon_report_t last_psx;  // 直近に PS1 へ渡した応答 (表示用)

static void save_settings(void) {
    out(settings_save(&settings) ? "[cfg] saved\r\n" : "[cfg] save FAILED\r\n");
}

static void print_status(void) {
    const float *h = settings.aim.h;
    outf("\r\n[status] GunCon3 %s, packets %lu, errors %lu, PS1 polls %lu\r\n",
         snap.connected ? "connected" : "not connected", (unsigned long)snap.seq, (unsigned long)snap.errors,
         (unsigned long)psx_slave_poll_count());
    psx_slave_diag_t d;
    psx_slave_get_diag(&d);
    char hist[160];
    int n = 0;
    for (int i = 1; i < PSX_SLAVE_HIST_LEN; i++)
        if (d.len_hist[i])
            n += snprintf(hist + n, sizeof(hist) - n, " %d:%lu", i, (unsigned long)d.len_hist[i]);
    outf("[status] PS1 bytes per select%s\r\n", n ? hist : " (none)");
    n = 0;
    for (int i = 0; i < d.last_len; i++)
        n += snprintf(hist + n, sizeof(hist) - n, " %02X", d.last_cmd[i]);
    outf("[status] PS1 last cmd%s / reply", d.last_len ? hist : " -");
    for (int i = 1; i < 9; i++)
        outf(" %02X", d.last_reply.reply[i]);
    out("\r\n");
    outf("[status] boot: %s\r\n", boot_info);
    outf("[status] reset reason %s%s%s\r\n",
         reset_reason & RESET_POR_BITS ? "POR " : "",
         reset_reason & RESET_RUN_BITS ? "RUN(RESET button) " : "",
         reset_reason & RESET_OTHER_BITS ? RESET_OTHER_NAME : "");
    outf("[status] video %s, %s, USB mode %s\r\n", settings.video == VIDEO_PAL ? "PAL" : "NTSC",
         settings.calibrated ? "calibrated" : "NOT calibrated", usb_mode == USB_MODE_GUNCON2 ? "GunCon2" : "CDC");
    if (usb_mode == USB_MODE_GUNCON2) {
        const guncon2_t *g = guncon2_device_state();
        outf("[status] GunCon2 reports %lu, param x %d y %d mode %04X\r\n",
             (unsigned long)guncon2_device_report_count(), g->param_x, g->param_y, g->mode);
    }
    // D+/D- の線の状態: Full Speed 機器がつながっていれば待機中は D+ = 1, D- = 0
#ifdef GC_PIO_USB_SWAP
    const uint pin_dp = GC_PIO_USB_DP_PIN + 1, pin_dm = GC_PIO_USB_DP_PIN;
#else
    const uint pin_dp = GC_PIO_USB_DP_PIN, pin_dm = GC_PIO_USB_DP_PIN + 1;
#endif
    // 通信中は値が変わるので 1000 回読んで集計する (J = D+ だけ 1, K = D- だけ 1, SE0 = 両方 0, SE1 = 両方 1)。
    // Pico-PIO-USB は D+/D- の入力を反転 (inover = INVERT) しているので、gpio_get() の値を戻して数える
    unsigned cnt[4] = {0};
    for (int i = 0; i < 1000; i++) {
        cnt[(!gpio_get(pin_dp) << 1) | !gpio_get(pin_dm)]++;
        busy_wait_us(3);
    }
    outf("[status] GunCon3 port D+ = GPIO%u, D- = GPIO%u: J %u  K %u  SE0 %u  SE1 %u%s\r\n", pin_dp, pin_dm, cnt[2],
         cnt[1], cnt[0], cnt[3], cnt[1] > cnt[2] ? "  <- D+/D- swapped? (GC_PIO_USB_SWAP)" : "");
    outf("[status] H = [%g %g %g; %g %g %g; %g %g %g]\r\n", h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7], h[8]);
    // PS1 端子の線の状態 (配線の確認用): 20ms の間の High の割合と変化の回数
    {
        static const char *const names[] = {"CMD", "CLK", "ATT", "DAT", "ACK", "pin8"};
        const uint psx_pins[] = {GC_PSX_PIN_CMD, GC_PSX_PIN_CMD + 1, GC_PSX_PIN_CMD + 2, GC_PSX_PIN_DAT,
                                 GC_PSX_PIN_ACK,
#ifdef GC_SYNC_PIN_PULSE
                                 GC_SYNC_PIN_PULSE
#else
                                 GC_PSX_PIN_ACK
#endif
        };
        unsigned high[6] = {0}, edges[6] = {0};
        bool prev[6];
        for (int k = 0; k < 6; k++)
            prev[k] = gpio_get(psx_pins[k]);
        for (int i = 0; i < 20000; i++) {
            for (int k = 0; k < 6; k++) {
                bool v = gpio_get(psx_pins[k]);
                high[k] += v;
                edges[k] += v != prev[k];
                prev[k] = v;
            }
            busy_wait_us(1);
        }
        out("[status] PS1 port lines (high %, edges in 20ms):");
        for (int k = 0; k < 6; k++)
            outf(" %s=GP%u %u%% %u", names[k], psx_pins[k], high[k] / 200, edges[k]);
        out("\r\n");
    }
    outf("[status] PS1 gun %s", settings.psx_gun == PSX_GUN_HYPERBLASTER ? "Hyper Blaster (5A31h)" : "GunCon (5A63h)");
#ifdef GC_SYNC_PIN_PULSE
    if (settings.psx_gun == PSX_GUN_HYPERBLASTER)
        outf(", pulse open-drain active low, IRQ10 %s by console, now %s (edge %u, %u ns, %u line%s)",
             psx_slave_irq10_enabled() ? "enabled" : "disabled", hb_pulse.armed ? "armed" : "off",
             hb_pulse.first_edge, hb_pulse.delay_ns, hb_pulse.lines, hb_pulse.lines == 1 ? "" : "s");
#endif
    out("\r\n");
#ifdef GC_SYNC_PIN_CSYNC
    print_sync();
#endif
}

#ifdef GC_SYNC_PIN_CSYNC
// LM1881 で測った映像のタイミング。NTSC なら 1 フィールド約 16.7ms、1 ライン約 63.6us、約 262〜263 ライン
static void print_sync(void) {
    if (!video_sync_active) {
        out("[sync] inactive (LM1881 is used only in Hyper Blaster mode)\r\n");
        return;
    }
    video_sync_stats_t v;
    video_sync_get(&v);
    if (v.fields < 2) {
        outf("[sync] no vsync (fields %lu, csync edges %lu) - check LM1881 wiring / video\r\n",
             (unsigned long)v.fields, (unsigned long)v.csync_edges);
        return;
    }
    uint32_t lines_x10 = v.h_avg_x100 ? (uint32_t)((uint64_t)v.field_us * 1000 / v.h_avg_x100) : 0;
    outf("[sync] field %lu us (%lu.%02lu Hz, min %lu max %lu over %lu fields), vsync low %lu us\r\n",
         (unsigned long)v.field_us, (unsigned long)(100000000u / v.field_us / 100),
         (unsigned long)(100000000u / v.field_us % 100), (unsigned long)(v.window_fields ? v.field_min_us : 0),
         (unsigned long)v.field_max_us, (unsigned long)v.window_fields, (unsigned long)v.vsync_low_us);
    outf("[sync] line %lu.%02lu us (min %lu max %lu), %lu.%lu lines/field, csync edges/field %lu (line-spaced %lu)\r\n",
         (unsigned long)(v.h_avg_x100 / 100), (unsigned long)(v.h_avg_x100 % 100), (unsigned long)v.h_min_us,
         (unsigned long)v.h_max_us, (unsigned long)(lines_x10 / 10), (unsigned long)(lines_x10 % 10),
         (unsigned long)v.edges_per_field, (unsigned long)v.h_count);
    outf("[sync] full-line spacing starts at csync edge %lu (half-line edges before it)\r\n",
         (unsigned long)v.first_full_edge);
    if (v.pulse_seen)
        outf("[sync] pulses seen %lu, %lu..%lu us after line-start csync\r\n", (unsigned long)v.pulse_seen,
             (unsigned long)v.pulse_dt_min_us, (unsigned long)v.pulse_dt_max_us);
    outf("[sync] odd/even pin %d, toggled %lu of %lu fields (%s), pulse bursts %lu\r\n", v.oddeven,
         (unsigned long)v.oddeven_toggles, (unsigned long)v.window_fields,
         v.window_fields && v.oddeven_toggles * 2 > v.window_fields ? "interlaced" : "progressive",
         (unsigned long)v.pulse_bursts);
}

static void sync_task(void) {
    static uint32_t last_ms;
    if (sync_stream && now_ms() - last_ms >= 1000) {
        last_ms = now_ms();
        print_sync();
    }
}
#endif

static void print_help(void) {
    out("\r\ncommands: c=calibrate  x=cancel  n=NTSC  p=PAL  r=reset calibration  s=stream on/off  ?=status  B=BOOTSEL\r\n");
#ifdef GC_HYPER_MODE_PIN
    out("          PS1 gun mode is selected by the GPIO14/GPIO15 slide switch\r\n");
#else
    out("          h=PS1 gun GunCon / Hyper Blaster\r\n");
#endif
    out("calibration from the gun: hold C1+C2 for 2s, then shoot top-left, top-right, bottom-right,\r\n"
        "bottom-left and center of the screen.\r\n");
#ifdef GC_SYNC_PIN_CSYNC
    out("video sync (LM1881): v=show every second on/off\r\n");
#endif
}

static void announce_point(void) {
    outf("[cal] aim at %s and pull the trigger (%d/%d)\r\n", calib_point_names[cal.step], cal.step + 1,
         CALIB_POINTS);
}

static void handle_calib_event(calib_event_t ev, const aim_map_t *new_aim) {
    switch (ev) {
    case CALIB_EV_NONE:
        break;
    case CALIB_EV_STARTED:
        out("\r\n[cal] started\r\n");
        announce_point();
        break;
    case CALIB_EV_POINT:
        led_status_event(&led, LED_EV_CAL_POINT, now_ms());
        outf("[cal] got (%.0f, %.0f)\r\n", cal.raw[cal.step - 1][0], cal.raw[cal.step - 1][1]);
        announce_point();
        break;
    case CALIB_EV_REJECTED:
        out("[cal] no aim (IR not visible?) - try again\r\n");
        break;
    case CALIB_EV_DONE:
        led_status_event(&led, LED_EV_CAL_DONE, now_ms());
        settings.aim = *new_aim;
        settings.calibrated = true;
        outf("[cal] done, center error %.3f\r\n", cal.center_err);
        save_settings();
        break;
    case CALIB_EV_FAILED:
        led_status_event(&led, LED_EV_CAL_FAILED, now_ms());
        outf("[cal] center check failed (error %.3f) - start over\r\n", cal.center_err);
        announce_point();
        break;
    case CALIB_EV_CANCELLED:
        out("[cal] cancelled\r\n");
        break;
    }
}

static bool aim_valid(void) {
    // IND2 = トラッキングを失って座標が止まっている。IND1 (近距離 = ガンの LED 点灯) は照準の有無と関係ない
    return snap.connected && (time_us_32() - snap.last_us) < STALE_US && !(snap.state.buttons & GC3_IND2);
}

#ifdef GC_SYNC_PIN_PULSE

// ハイパーブラスターのとき、照準の位置に光が当たったときと同じタイミングで 8 番ピンにパルスを出す。
// 照準が画面の外 (トリガーを引けばリロード) か、本体が許可していないときは出さない
static void hb_update_pulse(bool on_screen, bool fresh, float u, float v, const psx_guncon_range_t *range) {
    static bool filter_valid;
    static float filter_u, filter_v;
    video_sync_pulse_t p = {.lines = hb_lines};
    bool in_margin = u >= -HB_AIM_MARGIN && u <= 1.0f + HB_AIM_MARGIN &&
                     v >= -HB_AIM_MARGIN && v <= 1.0f + HB_AIM_MARGIN;
    p.armed = settings.psx_gun == PSX_GUN_HYPERBLASTER && on_screen && psx_slave_irq10_enabled() && in_margin;
    if (p.armed) {
        // 端では照準信号を切らず、画面端の座標として扱う。
        u = u < 0.0f ? 0.0f : u > 1.0f ? 1.0f : u;
        v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
        if (!filter_valid) {
            filter_u = u;
            filter_v = v;
            filter_valid = true;
        } else if (fresh) {
            // メインループごとではなく新しいパケットごとに進める (ループごとだとすぐ追いついて効かない)
            float a = (float)hb_filter_pct / 100.0f;
            filter_u += a * (u - filter_u);
            filter_v += a * (v - filter_v);
        }
        u = filter_u;
        v = filter_v;
        float x = range->x_min + u * (float)(range->x_max - range->x_min);  // 8MHz クロック = 125ns
        float y = range->y_min + v * (float)(range->y_max - range->y_min);
        int edge = (int)(y + 0.5f) + HB_EDGE_OFFSET + HB_LINE_OFFSET;
        p.first_edge = (uint16_t)(edge < 2 ? 2 : edge > 270 ? 270 : edge);
        p.delay_ns = (uint16_t)(x * 125.0f + HB_DELAY_OFFSET_NS);
    } else
        filter_valid = false;
    // 試験: 照準と IRQ10 の許可に関係なく出す (8 番が本体に届いているかの切り分け用)
    if (hb_test && settings.psx_gun == PSX_GUN_HYPERBLASTER) {
        p.armed = true;
        p = hb_test_pulse;
        p.armed = true;
        if (hb_test == 2) {
            p.first_edge = 20;
            p.lines = 230;
        }
    }
    video_sync_set_pulse(&p);
    hb_pulse = p;
}
#endif

// 新しいパケットごとにキャリブレーションを進め、PS1 GunCon の応答を更新する
static void gun_task(void) {
    static uint32_t last_seq;
    guncon3_host_get(&snap);
    bool fresh = snap.seq != last_seq;
    const guncon3_state_t *s = &snap.state;
    uint16_t b = snap.connected ? s->buttons : 0;
    bool valid = aim_valid();

    if (fresh) {
        static bool trig_prev;
        last_seq = snap.seq;
        bool trig = b & GC3_BTN_TRIGGER;
        if (trig && !trig_prev)
            led_status_event(&led, LED_EV_TRIGGER, now_ms());
        trig_prev = trig;
        aim_map_t new_aim;
        // Web 設定モードではブラウザ画面でキャリブレーションするので、ガンだけの操作は使わない
        bool combo = usb_mode != USB_MODE_WEBCONFIG && (b & GC3_BTN_C1) && (b & GC3_BTN_C2);
        calib_event_t ev = calib_update(&cal, b & GC3_BTN_TRIGGER, combo, valid, s->x, s->y,
                                        now_ms(), &new_aim);
        handle_calib_event(ev, &new_aim);
    }
    if (cal.active)
        mute_buttons = true;
    else if (!(b & GC3_BTN_TRIGGER))
        mute_buttons = false;

    float u = -1, v = -1;
    bool on_screen = valid && aim_map_apply(&settings.aim, s->x, s->y, &u, &v);
    guncon3_state_t in = *s;
    in.buttons = b;
    if (cal.active) {
        // キャリブレーション中はゲームに撃ったと思わせない
        on_screen = false;
    }
    if (mute_buttons)
        in.buttons = 0;

    psx_guncon_range_t range = psx_range();
    psx_buttons_t pb = button_map_psx(&in);
    psx_guncon_report_t r;
    if (settings.psx_gun == PSX_GUN_HYPERBLASTER)
        r = psx_justifier_make_report(pb.trigger, pb.a, pb.b);  // A = Start (側面)、B = Back (後ろ)
    else
        r = psx_guncon_make_report(pb.trigger, pb.a, pb.b, on_screen, u, v, &range);
    psx_slave_set_report(&r);
    last_psx = r;
#ifdef GC_SYNC_PIN_PULSE
    hb_update_pulse(on_screen, fresh, u, v, &range);
#endif

    if (usb_mode == USB_MODE_GUNCON2) {
        bool controls_enabled = snap.connected && !mute_buttons;
        guncon2_input_t g = {
            .pressed = controls_enabled ? button_map_guncon2(&in) : 0,
            .recal = controls_enabled && button_map_guncon2_recal(&in),
            .on_screen = on_screen,
            .u = u,
            .v = v,
            .range = GUNCON2_RANGE_DEFAULT,
        };
        guncon2_device_set_input(&g);
    }
}

// ブラウザのキャリブレーション画面 (common/web/calibrate.html) からの行コマンド。応答は "@" で始まる 1 行
//   #stream 1|0              座標の連続表示を開始/停止 (トグルでないためスクリプト向け)
//   #raw 1|0                 "@R x y btn u v" を GunCon3 のパケットごとに流す/止める
//   #cal u v x y (x5)        画面位置 (u,v) と生座標 (x,y) の 5 点で変換を作って保存 → "@CAL OK|FAIL err"
//   #get                     "@CFG calibrated video h0 .. h8"
//   #psxadj [左 右 上 下 [1]]  PS1 に送る座標範囲の微調整 (1 = 保存) → "@PSXADJ ..."
//   #gun                     PS1 端子の銃種と IRQ10 状態 (物理スイッチ付きの基板では読み取り専用)
//                            → "@GUN 種類 極性 IRQ10許可 パルス数"
//   #pin8 0|1|2              端子8番を Hi-Z固定 / PIO制御 / Low固定にする (配線の確認用)
//   #hbtest 0|1|2 [edge delay_ns lines]
//                            パルスの試験 (1 = 指定位置、2 = ほぼ全ライン、0 = 通常)
//   #hbfilter 1..100          照準の平滑化の係数 (%、100 = なし。保存しない、既定100)
//   #hblines 1..20           通常照準で連続して出すパルスのライン数 (保存しない、既定4)
//   #hbwidth us              パルスの幅 (試験用)
//   #reset                   キャリブレーションと微調整を消す → "@OK"
//   #finish                  通常モードで再起動する (Web 設定モードの終了) → "@OK"
//   #webconfig               Web 設定モードで再起動する → "@OK"
static void handle_char(char c);
static uint32_t reboot_at_ms;  // 0 以外ならこの時刻に再起動する (#finish, #webconfig)
static bool reboot_keep_scratch;
#define WEBCONFIG_MAGIC 0x57454243u  // "WEBC"

// "#..." コマンドを実行し、"@..." の応答 (改行なし) を resp に書く。
// シリアル (command_task) と Web 設定モードの POST /api/cmd で共通
static void cmd_exec(const char *line, char *resp, size_t n) {
    if (strncmp(line, "#stream", 7) == 0) {
        stream = atoi(line + 7) != 0;
        snprintf(resp, n, "@OK stream %d", stream);
    } else if (strncmp(line, "#raw", 4) == 0) {
        raw_stream = atoi(line + 4) != 0;
        if (raw_stream)
            stream = false;
        snprintf(resp, n, "@OK raw %d", raw_stream);
    } else if (strncmp(line, "#cal", 4) == 0) {
        float raw[CALIB_POINTS][2], scr[CALIB_POINTS][2];
        const char *p = line + 4;
        char *end;
        for (int i = 0; i < CALIB_POINTS; i++) {
            float f[4];
            for (int k = 0; k < 4; k++, p = end) {
                f[k] = strtof(p, &end);
                if (end == p) {
                    snprintf(resp, n, "@CAL FAIL parse");
                    return;
                }
            }
            scr[i][0] = f[0];
            scr[i][1] = f[1];
            raw[i][0] = f[2];
            raw[i][1] = f[3];
        }
        aim_map_t m;
        float err = -1;
        if (calib_solve_points(raw, scr, &m, &err)) {
            settings.aim = m;
            settings.calibrated = true;
            snprintf(resp, n, "@CAL OK %.4f", err);
            led_status_event(&led, LED_EV_CAL_DONE, now_ms());
            save_settings();
        } else {
            snprintf(resp, n, "@CAL FAIL %.4f", err);
            led_status_event(&led, LED_EV_CAL_FAILED, now_ms());
        }
    } else if (strncmp(line, "#psxadj", 7) == 0) {
        // "#psxadj 左 右 上 下 [1]": PS1 に送る座標範囲の微調整。最後に 1 を付けるとフラッシュに保存する。
        // 引数なしなら現在の値を返すだけ。応答 "@PSXADJ 左 右 上 下 x_min x_max y_min y_max"
        int v[5] = {0};
        int k = sscanf(line + 7, "%d %d %d %d %d", &v[0], &v[1], &v[2], &v[3], &v[4]);
        if (k >= 4) {
            for (int i = 0; i < 4; i++)
                settings.psx_adj[i] = (int16_t)(v[i] < -PSX_ADJ_LIMIT ? -PSX_ADJ_LIMIT
                                                : v[i] > PSX_ADJ_LIMIT ? PSX_ADJ_LIMIT : v[i]);
            if (k == 5 && v[4])
                save_settings();
        }
        psx_guncon_range_t r = psx_range();
        snprintf(resp, n, "@PSXADJ %d %d %d %d %u %u %u %u", settings.psx_adj[0], settings.psx_adj[1],
                 settings.psx_adj[2], settings.psx_adj[3], r.x_min, r.x_max, r.y_min, r.y_max);
#ifdef GC_SYNC_PIN_PULSE
    } else if (strncmp(line, "#pin8", 5) == 0) {
        // "#pin8 0|1|2": Hi-Z固定 / PIO制御 / Low固定 (保存しない)
        int mode = atoi(line + 5);
        mode = mode < 0 ? 0 : mode > 2 ? 2 : mode;
        video_sync_set_pulse_output(mode);
        snprintf(resp, n, "@OK pin8 %s", mode == 0 ? "hi-z" : mode == 1 ? "pio" : "forced-low");
    } else if (strncmp(line, "#hbtest", 7) == 0) {
        // "#hbtest 1 edge delay_ns lines": 任意位置の試験。引数省略時は直前値 (初期値は中央・1ライン)。
        int mode = 0, edge = hb_test_pulse.first_edge, delay = hb_test_pulse.delay_ns, lines = hb_test_pulse.lines;
        int k = sscanf(line + 7, "%d %d %d %d", &mode, &edge, &delay, &lines);
        hb_test = k >= 1 ? (mode < 0 ? 0 : mode > 2 ? 2 : mode) : 0;
        if (k >= 2)
            hb_test_pulse.first_edge = (uint16_t)(edge < 2 ? 2 : edge > 270 ? 270 : edge);
        if (k >= 3)
            hb_test_pulse.delay_ns = (uint16_t)(delay < 0 ? 0 : delay > 60000 ? 60000 : delay);
        if (k >= 4)
            hb_test_pulse.lines = (uint8_t)(lines < 1 ? 1 : lines > 230 ? 230 : lines);
        snprintf(resp, n, "@OK hbtest %d edge %u delay %u lines %u", hb_test, hb_test_pulse.first_edge,
                 hb_test_pulse.delay_ns, hb_test_pulse.lines);
    } else if (strncmp(line, "#hbfilter", 9) == 0) {
        // "#hbfilter pct": 照準の平滑化の係数 (1-100、100 = なし。保存しない)
        int pct = atoi(line + 9);
        hb_filter_pct = pct < 1 ? 1 : pct > 100 ? 100 : pct;
        snprintf(resp, n, "@OK hbfilter %d", hb_filter_pct);
    } else if (strncmp(line, "#hblines", 8) == 0) {
        int lines = atoi(line + 8);
        hb_lines = (uint8_t)(lines < 1 ? 1 : lines > 20 ? 20 : lines);
        snprintf(resp, n, "@OK hblines %u", hb_lines);
    } else if (strncmp(line, "#hbwidth", 8) == 0) {
        // "#hbwidth us": パルスの幅 (試験用、保存しない。1 以上)
        int us = atoi(line + 8);
        video_sync_set_pulse_width_us(us > 0 ? (uint32_t)us : 2u);
        snprintf(resp, n, "@OK hbwidth %d", us);
#endif
    } else if (strncmp(line, "#gun", 4) == 0) {
#ifndef GC_HYPER_MODE_PIN
        int t;
        if (sscanf(line + 4, "%d", &t) == 1) {
            settings.psx_gun = t == 1 ? PSX_GUN_HYPERBLASTER : PSX_GUN_GUNCON;
            settings.pulse_active_low = true;
#ifdef GC_SYNC_PIN_PULSE
            video_sync_set_pulse_active_low(settings.pulse_active_low);
#endif
            save_settings();
        }
#endif
        unsigned long bursts = 0;
#ifdef GC_SYNC_PIN_CSYNC
        if (video_sync_active)
            bursts = video_sync_pulse_bursts();
#endif
        snprintf(resp, n, "@GUN %d %d %d %lu", settings.psx_gun, settings.pulse_active_low,
                 psx_slave_irq10_enabled(), bursts);
    } else if (strncmp(line, "#get", 4) == 0) {
        const float *h = settings.aim.h;
        snprintf(resp, n, "@CFG %d %d %g %g %g %g %g %g %g %g %g", settings.calibrated, settings.video, h[0], h[1],
                 h[2], h[3], h[4], h[5], h[6], h[7], h[8]);
    } else if (strncmp(line, "#reset", 6) == 0) {
        reset_settings();
        save_settings();
        snprintf(resp, n, "@OK");
    } else if (strncmp(line, "#webconfig", 10) == 0) {
        // Web 設定モードで起動し直す (ボタン操作の代わり。再起動をまたいで watchdog の scratch で伝える)
        watchdog_hw->scratch[0] = WEBCONFIG_MAGIC;
        snprintf(resp, n, "@OK");
        reboot_at_ms = now_ms() + 300;
        reboot_keep_scratch = true;
    } else if (strncmp(line, "#finish", 7) == 0) {
        // Web 設定モードを終えて通常モードで起動し直す (応答を返す時間を置いてから)
        snprintf(resp, n, "@OK");
        reboot_at_ms = now_ms() + 500;
    } else {
        snprintf(resp, n, "@ERR unknown");
    }
}

void web_api_cmd(const char *line, char *resp, size_t n) {
    cmd_exec(line, resp, n);
}

static void handle_line(const char *line) {
    char resp[256];
    cmd_exec(line, resp, sizeof(resp));
    out(resp);
    out("\r\n");
}

static void command_task(void) {
    static char line[400];
    static size_t len;
    static bool in_line;
    if (usb_mode != USB_MODE_DEBUG_CDC)
        return;
    while (tud_cdc_available()) {
        char c = (char)tud_cdc_read_char();
        if (in_line) {
            if (c == '\n' || c == '\r') {
                line[len] = 0;
                in_line = false;
                handle_line(line);
            } else if (len + 1 < sizeof(line)) {
                line[len++] = c;
            }
            continue;
        }
        if (c == '#') {
            in_line = true;
            len = 0;
            line[len++] = c;
            continue;
        }
        handle_char(c);
    }
}

static void handle_char(char c) {
    switch (c) {
    case 'c':
        calib_start(&cal);
        handle_calib_event(CALIB_EV_STARTED, NULL);
        break;
    case 'x':
        if (cal.active) {
            cal.active = false;
            handle_calib_event(CALIB_EV_CANCELLED, NULL);
        }
        break;
    case 'n':
    case 'p':
        settings.video = c == 'p' ? VIDEO_PAL : VIDEO_NTSC;
        save_settings();
        print_status();
        break;
    case 'r':
        reset_settings();
        save_settings();
        print_status();
        break;
    case 's':
        stream = !stream;
        break;
    case 'h':
        // PS1 端子のガンを GunCon / ハイパーブラスターで切り替えて保存する
#ifndef GC_HYPER_MODE_PIN
        settings.psx_gun = settings.psx_gun == PSX_GUN_HYPERBLASTER ? PSX_GUN_GUNCON : PSX_GUN_HYPERBLASTER;
        save_settings();
#endif
        print_status();
        break;
#ifdef GC_SYNC_PIN_CSYNC
    case 'v':
        sync_stream = !sync_stream;
        if (sync_stream)
            stream = false;  // 座標の表示と混ざらないように止める
        break;
#endif
    case '?':
        print_status();
        print_help();
        break;
    case 'B':
        // 書き込み用に BOOTSEL (USB マスストレージ) で再起動する
        out("[sys] rebooting to BOOTSEL\r\n");
        tud_task();
        sleep_ms(100);
        reset_usb_boot(0, 0);
        break;
    default:
        break;
    }
}

static void log_task(void) {
    char buf[128];
    // CDC を開く前のログ (起動直後の列挙など) を捨てないよう、開くまで溜めておく
    if (usb_mode == USB_MODE_DEBUG_CDC && !tud_cdc_connected())
        return;
    while (xlog_drain(buf, sizeof(buf)))
        out(buf);
}

// "@R x y btn u v" を buf に書く。シリアルの raw_task と Web 設定モードの /api/stream で共通
static size_t make_raw_line(char *buf, size_t n) {
    const guncon3_state_t *s = &snap.state;
    float u = -1, v = -1;
    aim_map_apply(&settings.aim, s->x, s->y, &u, &v);
    // 末尾の 2 つは PS1 に送っている X/Y (照準なしは 1 / 10)
    int len = snprintf(buf, n, "@R %d %d %04X %.4f %.4f %u %u", s->x, s->y, s->buttons, u, v, last_psx.x,
                       last_psx.y);
    return len < 0 ? 0 : (size_t)len;
}

size_t web_api_raw(uint32_t *seq, char *buf, size_t n) {
    if (!snap.connected || snap.seq == *seq)
        return 0;
    *seq = snap.seq;
    return make_raw_line(buf, n);
}

// ブラウザ向け (Web Serial): GunCon3 のパケットごとに "@R ..." を 1 行
static void raw_task(void) {
    static uint32_t last_seq;
    if (!raw_stream || !tud_cdc_connected() || snap.seq == last_seq)
        return;
    if (tud_cdc_write_available() < 96)
        return;  // 送りきれないときは間引く
    last_seq = snap.seq;
    char line[96];
    size_t len = make_raw_line(line, sizeof(line) - 2);
    memcpy(line + len, "\r\n", 2);
    tud_cdc_write(line, (uint32_t)(len + 2));
    tud_cdc_write_flush();
}

static void report_task(void) {
    static uint32_t next_us, rate_us, last_seq, rate_seq;
    static bool was_connected;
    static float rate;
    uint32_t now = time_us_32();
    if ((int32_t)(now - next_us) < 0)
        return;
    next_us = now + 20000;  // 50Hz で表示

    if (snap.connected != was_connected) {
        was_connected = snap.connected;
        out(snap.connected ? "\r\n[gc3] connected\r\n" : "\r\n[gc3] disconnected\r\n");
    }
    if ((int32_t)(now - rate_us) >= 1000000) {
        rate = (float)(snap.seq - rate_seq) * 1e6f / (float)(now - rate_us);
        rate_seq = snap.seq;
        rate_us = now;
    }
    if (!stream || cal.active || !snap.connected || snap.seq == last_seq)
        return;
    last_seq = snap.seq;

    const guncon3_state_t *s = &snap.state;
    float u = -1, v = -1;
    aim_map_apply(&settings.aim, s->x, s->y, &u, &v);
    outf("X %6d Y %6d btn %04X A(%3u,%3u) B(%3u,%3u) -> u %5.3f v %5.3f  %5.1fHz err %lu psx %lu\r\n", s->x, s->y,
         s->buttons, s->stick_a_x, s->stick_a_y, s->stick_b_x, s->stick_b_y, u, v, rate, (unsigned long)snap.errors,
         (unsigned long)psx_slave_poll_count());
}

static void led_task(void) {
    static uint32_t next_us;
    uint32_t now = time_us_32();
    if ((int32_t)(now - next_us) < 0)
        return;
    next_us = now + 10000;
    rgb_t c = led_status_color(&led, snap.connected, aim_valid(), cal.active, now_ms());
    // Web 設定モードでブラウザがまだつながっていない間は水色
    if (usb_mode == USB_MODE_WEBCONFIG && net_web_clients() == 0 && led.ev == LED_EV_NONE)
        c = (rgb_t){0, 200, 255};
#ifdef GC_WS2812_PIN
    ws2812_set(c.r, c.g, c.b);
#endif
#ifdef PICO_DEFAULT_LED_PIN
    // 単色 LED の基板では、色が付いていれば点灯
    gpio_put(PICO_DEFAULT_LED_PIN, c.r || c.g || c.b);
#endif
}

void tud_cdc_line_state_cb(uint8_t itf, bool dtr, bool rts) {
    (void)itf;
    (void)rts;
    if (dtr)
        print_help();
    else
        raw_stream = false;  // ブラウザが閉じたら止める
}

int main(void) {
    reset_reason = RESET_REASON_REG;

    // PIO-USB は 12MHz の倍数のシステムクロックが必要
    set_sys_clock_khz(120000, true);
    stdio_init_all();

#ifdef PICO_DEFAULT_LED_PIN
    gpio_init(PICO_DEFAULT_LED_PIN);
    gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT);
#endif
#ifdef GC_PIO_USB_VBUS_EN_PIN
    gpio_init(GC_PIO_USB_VBUS_EN_PIN);
    gpio_set_dir(GC_PIO_USB_VBUS_EN_PIN, GPIO_OUT);
    gpio_put(GC_PIO_USB_VBUS_EN_PIN, 1);
#endif

    gpio_init(GC_MODE_PIN);
    gpio_set_dir(GC_MODE_PIN, GPIO_IN);
    gpio_pull_up(GC_MODE_PIN);
#ifdef GC_HYPER_MODE_PIN
    gpio_init(GC_HYPER_MODE_PIN);
    gpio_set_dir(GC_HYPER_MODE_PIN, GPIO_IN);
    gpio_pull_up(GC_HYPER_MODE_PIN);
#endif
    sleep_ms(2);

    bool loaded = settings_load(&settings);
#ifdef GC_HYPER_MODE_PIN
    // 銃種と同期入力の構成を起動時に確定する。スイッチ切り替え後は再起動する。
    settings.psx_gun = gpio_get(GC_HYPER_MODE_PIN) ? PSX_GUN_GUNCON : PSX_GUN_HYPERBLASTER;
#endif
    calib_init(&cal);
    led_status_init(&led);

    xlog_init();
    guncon3_host_init();
    multicore_reset_core1();
    multicore_launch_core1(core1_main);

    // ネイティブ USB のモードを決める (tud_init より前に決める必要がある)
    //   GC_MODE_PIN が GND                 → GunCon2 (PS2)
    //   GC_HYPER_MODE_PIN が GND           → CDC + Hyper Blaster (PS1)
    //   両方開放                         → CDC + GunCon1 (PS1)
    //   GunCon3 の C1 を押しながら起動      → Web 設定 (http://192.168.7.1/)
    //   それ以外                            → デバッグ用 CDC
#ifdef GC_WS2812_PIN
    ws2812_init(GC_WS2812_PIN);
#endif
    led_task();
    bool web_requested = watchdog_hw->scratch[0] == WEBCONFIG_MAGIC;  // #webconfig から
    watchdog_hw->scratch[0] = 0;
    uint32_t t0 = now_ms(), first_ms = 0;
    uint16_t seen_buttons = 0;
    if (!gpio_get(GC_MODE_PIN)) {
        usb_mode = USB_MODE_GUNCON2;
    } else if (web_requested) {
        usb_mode = USB_MODE_WEBCONFIG;
    } else {
        // GunCon3 の列挙を待ち、しばらくの間に C1 が押されていたら Web 設定モード。
        // 判定中も通常時と同じく GunCon3 の状態に応じて LED を更新する。
        usb_mode = USB_MODE_DEBUG_CDC;
        while (now_ms() - t0 < CONFIG_WAIT_MS) {
            guncon3_host_get(&snap);
            led_task();
            if (snap.connected && snap.seq > 0) {
                if (!first_ms)
                    first_ms = now_ms() - t0;
                seen_buttons |= snap.state.buttons;
                if (snap.state.buttons & GC3_BTN_C1) {
                    usb_mode = USB_MODE_WEBCONFIG;
                    break;
                }
                if (now_ms() - t0 >= first_ms + CONFIG_SAMPLE_MS)
                    break;
            }
            sleep_ms(2);
        }
    }
    snprintf(boot_info, sizeof(boot_info), "GunCon3 first packet %s%lu ms, buttons seen %04X, mode decided at %lu ms",
             first_ms ? "" : "none / ", (unsigned long)first_ms, seen_buttons, (unsigned long)(now_ms() - t0));

    static const char *const mode_names[] = {"CDC", "GunCon2", "Web config"};
    printf("\nGun-Con Integrator (GunCon3 D+ = GPIO%d, PS1 CMD = GPIO%d, USB mode %s)\n", GC_PIO_USB_DP_PIN,
           GC_PSX_PIN_CMD, mode_names[usb_mode]);
    printf("settings %s\n", loaded ? "loaded" : "not found, using defaults");

    tud_init(BOARD_TUD_RHPORT);
    if (usb_mode == USB_MODE_WEBCONFIG)
        net_web_init();

    psx_slave_init(&(psx_slave_pins_t){
        .pin_cmd = GC_PSX_PIN_CMD,
        .pin_clk = GC_PSX_PIN_CLK,
        .pin_att = GC_PSX_PIN_ATT,
        .pin_dat = GC_PSX_PIN_DAT,
        .pin_ack = GC_PSX_PIN_ACK,
    });
#ifdef GC_SYNC_PIN_CSYNC
    // LM1881 は無信号時に出力が不定になり得る。GunCon1/GunCon2 では同期信号を使わないため、
    // GPIO 割り込みを登録しない。無信号時の割り込み過多で USB/LED タスクが止まるのを防ぐ。
    if (usb_mode != USB_MODE_GUNCON2 && settings.psx_gun == PSX_GUN_HYPERBLASTER) {
        video_sync_init(&(video_sync_pins_t){
            .pin_csync = GC_SYNC_PIN_CSYNC,
            .pin_vsync = GC_SYNC_PIN_VSYNC,
            .pin_oddeven = GC_SYNC_PIN_ODDEVEN,
#ifdef GC_SYNC_PIN_PULSE
            .pin_pulse = GC_SYNC_PIN_PULSE,
#else
            .pin_pulse = -1,
#endif
        });
        video_sync_active = true;
#ifdef GC_SYNC_PIN_PULSE
        video_sync_set_pulse_active_low(settings.pulse_active_low);
#endif
    }
#endif

    while (true) {
        tud_task();
        if (usb_mode == USB_MODE_WEBCONFIG)
            net_web_task();
        if (reboot_at_ms && (int32_t)(now_ms() - reboot_at_ms) >= 0) {
            if (!reboot_keep_scratch)
                watchdog_hw->scratch[0] = 0;
            watchdog_reboot(0, 0, 0);
        }
        gun_task();
        led_task();
        command_task();
        raw_task();
        log_task();
        report_task();
#ifdef GC_SYNC_PIN_CSYNC
        if (video_sync_active)
            sync_task();
#endif
    }
}
