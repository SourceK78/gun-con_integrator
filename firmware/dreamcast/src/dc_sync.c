#include "dc_sync.h"

#include <math.h>
#include <string.h>

#include "dc_maple.h"
#include "hardware/gpio.h"
#include "hardware/sync.h"
#include "hardware/timer.h"

#define H_MIN_US 55u
#define H_MAX_US 72u
#define DEFAULT_EXTRA_EDGES 18u

// 初期値はNTSC 15kHzの有効画面。実機ログとゲーム内キャリブレーションで調整する。
#ifdef DC_X_EDGE_DIAG
// Probe immediately before the next NTSC horizontal-sync pulse. Keep enough
// margin for the 100 ns anti-stationary dither at the 63.3 us endpoint.
#define DC_X_MIN_NS 62700.0f
#define DC_X_MAX_NS 63300.0f
#elif defined(DC_X_LATE_DIAG)
// Probe the final safe part of an NTSC scan line. This determines whether the
// missing right edge is reachable before the next composite-sync pulse.
#define DC_X_MIN_NS 58000.0f
#define DC_X_MAX_NS 62500.0f
#elif defined(DC_X_WRAP_DIAG)
// Probe the low end of the 10-bit Dreamcast H counter. If the game's visible
// coordinate range crosses the counter/scan-line boundary, these timings
// should appear immediately to the right of the late (57 us) sample.
#define DC_X_MIN_NS 2000.0f
#define DC_X_MAX_NS 10000.0f
#elif defined(DC_PVR_COUNTER_MAP)
// Dreamcast's 10-bit H counter maps a 640-pixel aim range to raw counts
// 286..925. At NTSC 15.734 kHz this is approximately 17.75..57.40 us.
#define DC_X_MIN_NS 17750.0f
#define DC_X_MAX_NS 57400.0f
#elif defined(DC_HOTD2_MEASURED_MAP)
// Original-hardware measurements with Japanese HOTD2:
//   17.75 us -> 0%, 37.58 us -> 38%, 57.40 us -> 78%.
// Extrapolation puts 100% at about 68.6 us, beyond the 63.56 us NTSC line.
// Preserve the measured scale so that the center lands correctly, then stop
// just before the next sync edge. The final ~8% therefore saturates safely.
#define DC_X_MIN_NS   17750.0f
#define DC_X_MAX_NS   68600.0f
#define DC_X_LIMIT_NS 63200u
#else
#define DC_X_MIN_NS 9625.0f
#define DC_X_MAX_NS 57625.0f
#endif
#define DC_X_DITHER_NS 100u
#define DC_Y_MIN    25.0f
#define DC_Y_MAX    248.0f

static dc_sync_pins_t pins;
static volatile dc_sync_stats_t st;
static volatile bool aim_valid;
static volatile float aim_u, aim_v;
static volatile bool window_aim_valid;
static volatile float window_aim_u, window_aim_v;
static uint32_t target_edge;
static uint32_t window_flip;
static uint32_t window_dither;

#ifdef DC_HOTD2_CALIBRATION_DIAG
#ifndef DC_X_LIMIT_NS
#error "The HOTD2 calibration diagnostic requires the HOTD2 measured timing map"
#endif
static volatile bool aim_narrow_calibration;
static volatile uint32_t window_calibration_delay_ns;
#endif

#ifndef DC_NO_SYNC_IRQ_DIAG
static uint32_t vs_last;
static uint32_t f_edges, f_hcnt;

static void __not_in_flash_func(sync_irq)(void) {
    uint32_t now = timer_hw->timerawl;
    uint32_t ev = gpio_get_irq_event_mask(pins.pin_csync);
    if (ev) {
        gpio_acknowledge_irq(pins.pin_csync, ev);
        static uint32_t cs_last;
        uint32_t dt = now - cs_last;
        cs_last = now;
        f_edges++;
        st.csync_edges++;
        if (dt >= H_MIN_US && dt <= H_MAX_US)
            f_hcnt++;
#ifndef DC_NO_GUN_PULSE_DIAG
        if (st.exclusive && window_aim_valid && !st.pulse_queued &&
            f_edges + 1 == target_edge) {
            float u = window_aim_u < 0 ? 0 : window_aim_u > 1 ? 1 : window_aim_u;
            uint32_t delay = (uint32_t)(DC_X_MIN_NS + u * (DC_X_MAX_NS - DC_X_MIN_NS) + 0.5f);
#ifdef DC_X_LIMIT_NS
            if (delay > DC_X_LIMIT_NS)
                delay = DC_X_LIMIT_NS;
#endif
#ifdef DC_HOTD2_CALIBRATION_DIAG
            if (window_calibration_delay_ns)
                delay = window_calibration_delay_ns;
#endif
            // A real optical gun never latches exactly the same H/V count on
            // consecutive acquisitions. Some games treat an identical count
            // as invalid, so reproduce the one-count variation used by DC
            // emulators and observed with real light guns.
            if (window_dither & 1u)
                delay += DC_X_DITHER_NS;
            if (dc_maple_queue_gun_pulse(delay))
                st.pulse_queued = true;
        }
#endif
    }
    ev = gpio_get_irq_event_mask(pins.pin_vsync);
    if (ev) {
        gpio_acknowledge_irq(pins.pin_vsync, ev);
        if (ev & GPIO_IRQ_EDGE_FALL) {
            if (st.fields) {
                st.field_us = now - vs_last;
                st.edges_per_field = f_edges;
                st.line_edges_per_field = f_hcnt;
                uint32_t extra = f_edges > f_hcnt ? f_edges - f_hcnt : DEFAULT_EXTRA_EDGES;
                if (extra >= 8 && extra <= 32)
                    st.extra_edges = extra;
            }
            st.oddeven = gpio_get(pins.pin_oddeven);
            st.fields++;
            vs_last = now;
            f_edges = 0;
            f_hcnt = 0;
        }
    }
}
#endif

void dc_sync_init(const dc_sync_pins_t *p) {
    pins = *p;
    memset((void *)&st, 0, sizeof(st));
    st.extra_edges = DEFAULT_EXTRA_EDGES;
    const unsigned list[] = {pins.pin_csync, pins.pin_vsync, pins.pin_oddeven};
    for (unsigned i = 0; i < 3; i++) {
        gpio_init(list[i]);
        gpio_set_dir(list[i], GPIO_IN);
        gpio_disable_pulls(list[i]);
    }
#ifndef DC_NO_SYNC_IRQ_DIAG
    uint32_t mask = (1u << pins.pin_csync) | (1u << pins.pin_vsync);
    gpio_add_raw_irq_handler_masked(mask, sync_irq);
    gpio_set_irq_enabled(pins.pin_csync, GPIO_IRQ_EDGE_FALL, true);
    gpio_set_irq_enabled(pins.pin_vsync, GPIO_IRQ_EDGE_FALL, true);
    irq_set_enabled(IO_IRQ_BANK0, true);
#endif
}

void dc_sync_set_aim(bool valid, float u, float v, bool narrow_calibration) {
    uint32_t save = save_and_disable_interrupts();
    aim_valid = valid && u >= -0.05f && u <= 1.05f && v >= -0.05f && v <= 1.05f;
#ifdef DC_FORCE_CENTER_AIM
    if (aim_valid) {
        u = 0.5f;
        v = 0.5f;
    }
#endif
    aim_u = u;
    aim_v = v;
#ifdef DC_HOTD2_CALIBRATION_DIAG
    aim_narrow_calibration = narrow_calibration;
#else
    (void)narrow_calibration;
#endif
    restore_interrupts(save);
}

void dc_sync_exclusive_begin(void) {
    uint32_t save = save_and_disable_interrupts();
    st.exclusive = true;
    st.pulse_queued = false;
    // Keep one coherent coordinate for the complete SDCKB-exclusive window.
    // USB aim updates continue in the background for the next window.
    window_aim_valid = aim_valid;
    window_aim_u = aim_u;
    window_aim_v = aim_v;
#ifdef DC_HOTD2_CALIBRATION_DIAG
    window_calibration_delay_ns = 0;
    if (window_aim_valid && aim_narrow_calibration) {
        float u = window_aim_u < 0 ? 0 : window_aim_u > 1 ? 1 : window_aim_u;
        float delay = DC_X_MIN_NS + u * (DC_X_MAX_NS - DC_X_MIN_NS);
        if (delay > DC_X_LIMIT_NS)
            delay = DC_X_LIMIT_NS;
        // Current shots at 43.175 and 63.200 us are 234 mm apart. The
        // required distance from screen center to the right edge is 247 mm.
        // With the old calibration, the center is inferred to be 44.544 us.
        // Feed narrower timings only while teaching HOTD2 its adjustment.
        window_calibration_delay_ns =
            (uint32_t)(43175.0f + (delay - 44544.0f) * (234.0f / 247.0f) + 0.5f);
    }
#endif
    window_dither = window_flip++;
    float v = window_aim_v < 0 ? 0 : window_aim_v > 1 ? 1 : window_aim_v;
    uint32_t line = (uint32_t)(DC_Y_MIN + v * (DC_Y_MAX - DC_Y_MIN) + 0.5f);
    if ((window_dither >> 1) & 1u)
        line++;
    target_edge = line + st.extra_edges;
    // If this field has already passed the target line, keep the target armed.
    // f_edges resets at the next VSYNC, allowing a host window that crosses the
    // field boundary to receive the pulse instead of becoming off-screen.
    restore_interrupts(save);
}

void dc_sync_exclusive_end(void) {
    uint32_t save = save_and_disable_interrupts();
    st.exclusive = false;
    st.pulse_queued = false;
    window_aim_valid = false;
    restore_interrupts(save);
}

void dc_sync_get_stats(dc_sync_stats_t *out) {
    uint32_t save = save_and_disable_interrupts();
    *out = st;
    restore_interrupts(save);
}
