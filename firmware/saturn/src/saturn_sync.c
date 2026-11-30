#include "saturn_sync.h"

#include <string.h>

#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "hardware/pio.h"
#include "hardware/sync.h"
#include "hardware/timer.h"
#include "saturn_pulse.pio.h"
#include "saturn_timing.h"

#define H_MIN_US 55u
#define H_MAX_US 72u
// NTSC/PALの1ラインは約64us。これより短いCSYNCエッジは同じ同期パルスの
// リンギングまたは等化パルスとして除外し、1ラインにつき1回だけ数える。
#define H_REFRACTORY_US 50u
#define PULSE_SM 0u
#ifdef SATURN_PULSE_WIDTH_US
// PIOのLow区間は32サイクル。クロックを変えて試験用パルス幅を選ぶ。
#define PULSE_HZ (32000000u / SATURN_PULSE_WIDTH_US)
#else
#define PULSE_HZ 20000000u // 既定: 1.6us
#endif
#define PULSE_NS_PER_CYCLE (1000000000u / PULSE_HZ)
// PIOでCSYNC Lowを約1us確認する分を含む、立ち下がりからdelayループまでのサイクル数。
#define PULSE_OVERHEAD 25u

static PIO const pio = pio1;
static saturn_sync_pins_t pins;
static volatile saturn_sync_stats_t st;
static volatile bool aim_valid;
static volatile float aim_u, aim_v;
static uint32_t cs_line_last, vs_last;
static uint32_t f_raw_edges, f_lines;
static uint32_t target_edge;

static void schedule_for_field(void) {
    saturn_timing_t t;
    if (!saturn_timing_map(aim_valid, aim_u, aim_v, st.field_us, &t)) {
        st.armed = false;
        target_edge = 0;
        return;
    }
#if SATURN_FIELD_FILTER == 1
    if (st.oddeven) {
        st.armed = false;
        target_edge = 0;
        return;
    }
#elif SATURN_FIELD_FILTER == 2
    if (!st.oddeven) {
        st.armed = false;
        target_edge = 0;
        return;
    }
#endif
    st.armed = true;
    st.pal = t.pal;
    st.target_line = t.line;
    st.target_delay_ns = t.delay_ns;
    // f_linesはVSYNCから数えた、グリッチ除去済みの水平ライン番号。
    target_edge = t.line;
}

static void __not_in_flash_func(sync_irq)(void) {
    uint32_t now = timer_hw->timerawl;
    uint32_t ev = gpio_get_irq_event_mask(pins.pin_csync);
    if (ev) {
        gpio_acknowledge_irq(pins.pin_csync, ev);
        f_raw_edges++;
        st.csync_edges++;

        uint32_t dt = now - cs_line_last;
        if (dt >= H_REFRACTORY_US) {
            cs_line_last = now;
            f_lines++;

            // 対象ラインの1本前でFIFOへ渡す。PIOは次の安定したCSYNC Lowを待つ。
            if (st.armed && f_lines + 1u == target_edge) {
                if (!pio_sm_is_tx_fifo_full(pio, PULSE_SM)) {
                    uint32_t cycles = st.target_delay_ns / PULSE_NS_PER_CYCLE;
                    pio_sm_put(pio, PULSE_SM,
                               cycles > PULSE_OVERHEAD ? cycles - PULSE_OVERHEAD : 0u);
                    st.pulses++;
                } else {
                    st.fifo_misses++;
                }
            }
        }
    }

    ev = gpio_get_irq_event_mask(pins.pin_vsync);
    if (ev) {
        gpio_acknowledge_irq(pins.pin_vsync, ev);
        if (st.fields) {
            st.field_us = now - vs_last;
            st.edges_per_field = f_raw_edges;
            st.line_edges_per_field = f_lines;
        }
        st.oddeven = gpio_get(pins.pin_oddeven);
        st.fields++;
        st.first_full_edge = 0;
        vs_last = now;
        f_raw_edges = 0;
        f_lines = 0;
        schedule_for_field();
    }
}

void saturn_sync_init(const saturn_sync_pins_t *p) {
    pins = *p;
    memset((void *)&st, 0, sizeof(st));

    const unsigned inputs[] = {pins.pin_csync, pins.pin_vsync, pins.pin_oddeven};
    for (unsigned i = 0; i < 3; i++) {
        gpio_init(inputs[i]);
        gpio_set_dir(inputs[i], GPIO_IN);
        gpio_disable_pulls(inputs[i]);
    }

    pio_sm_claim(pio, PULSE_SM);
#ifdef SATURN_CONTINUOUS_CSYNC
    uint offset = pio_add_program(pio, &saturn_lvc3g07_continuous_pulse_program);
    pio_sm_config c = saturn_lvc3g07_continuous_pulse_program_get_default_config(offset);
#elif defined(SATURN_LVC3G07)
    uint offset = pio_add_program(pio, &saturn_lvc3g07_pulse_program);
    pio_sm_config c = saturn_lvc3g07_pulse_program_get_default_config(offset);
#else
    uint offset = pio_add_program(pio, &saturn_gun_pulse_program);
    pio_sm_config c = saturn_gun_pulse_program_get_default_config(offset);
#endif
#ifdef SATURN_LVC3G07
    pio_sm_set_pins_with_mask(pio, PULSE_SM, 1u << pins.pin_latch, 1u << pins.pin_latch);
    pio_sm_set_pindirs_with_mask(pio, PULSE_SM, 1u << pins.pin_latch, 1u << pins.pin_latch);
#else
    // TXS0104のA側はLow/Hi-Zで駆動する。
    pio_sm_set_pins_with_mask(pio, PULSE_SM, 0, 1u << pins.pin_latch);
    pio_sm_set_pindirs_with_mask(pio, PULSE_SM, 0, 1u << pins.pin_latch);
#endif
    gpio_disable_pulls(pins.pin_latch);
    sm_config_set_in_pins(&c, pins.pin_csync);
    sm_config_set_jmp_pin(&c, pins.pin_csync);
    sm_config_set_set_pins(&c, pins.pin_latch, 1);
    sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / (float)PULSE_HZ);
    pio_sm_init(pio, PULSE_SM, offset, &c);
    pio_gpio_init(pio, pins.pin_latch);
    pio_sm_set_enabled(pio, PULSE_SM, true);

    uint32_t mask = (1u << pins.pin_csync) | (1u << pins.pin_vsync);
    gpio_add_raw_irq_handler_masked(mask, sync_irq);
    gpio_set_irq_enabled(pins.pin_csync, GPIO_IRQ_EDGE_FALL, true);
    gpio_set_irq_enabled(pins.pin_vsync, GPIO_IRQ_EDGE_FALL, true);
    irq_set_enabled(IO_IRQ_BANK0, true);
}

void saturn_sync_set_aim(bool valid, float u, float v) {
    uint32_t save = save_and_disable_interrupts();
#ifdef SATURN_FORCE_CENTER_AIM
    if (valid) {
        u = 0.5f;
        v = 0.5f;
    }
#endif
    aim_valid = valid;
    aim_u = u;
    aim_v = v;
    restore_interrupts(save);
}

void saturn_sync_get_stats(saturn_sync_stats_t *out) {
    uint32_t save = save_and_disable_interrupts();
    *out = st;
    restore_interrupts(save);
}
