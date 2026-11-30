#include "video_sync.h"

#include <string.h>

#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "hardware/pio.h"
#include "hardware/timer.h"
#include "hardware/sync.h"
#include "psx_slave.pio.h"

// 1 ラインとみなす複合同期の間隔 (NTSC 63.6us / PAL 64.0us)
#define H_MIN_US 55
#define H_MAX_US 72

// パルスの PIO (PIO1 の SM0, SM1 は PS1 ポート、SM3 は WS2812)
#define PULSE_SM 2
#define PULSE_HZ 20000000u  // 既定は 1 サイクル 50ns (パルス幅 32 サイクル = 1.6us)
#define PULSE_OVERHEAD 3    // 立ち下がりの検出からパルスまでの遅れループ以外のサイクル数
#define PULSE_MAX_NS 60000  // 次のラインの同期より前に終わるように

static PIO const pio = pio1;
static video_sync_pins_t pins;
static video_sync_stats_t st;
static volatile video_sync_pulse_t pulse;
static bool pulse_ready;
static uint32_t pulse_ns_per_cycle = 1000000000u / PULSE_HZ;

// 半ライン間隔の区間の長さがわからないときの見込み (垂直同期の後に 12 エッジ = 6 ライン)
#define DEFAULT_FIRST_FULL_EDGE 13
#define FIRST_FULL_EDGE_MAX 40

// パルスの予定 (割り込みの中だけで使う)
static uint32_t first_full_edge = DEFAULT_FIRST_FULL_EDGE;  // 前のフィールドで測った値
static uint32_t f_first_full;                               // このフィールドで測っている値
static uint32_t sched_edge, sched_left;                     // 次にパルスを出すエッジ番号と残りライン数
static uint32_t ls_last;                                    // 直前のライン先頭のエッジの時刻 (パルスの確認用)

// フィールドの途中の集計
static uint32_t cs_last, vs_last, vs_fall;
static uint32_t f_edges, f_hcnt, f_hsum, f_hmin, f_hmax;
static bool last_oe;

static void reset_window(void) {
    st.field_min_us = UINT32_MAX;
    st.field_max_us = 0;
    st.oddeven_toggles = 0;
    st.window_fields = 0;
    st.pulse_seen = 0;
    st.pulse_dt_min_us = UINT32_MAX;
    st.pulse_dt_max_us = 0;
}

// パルスのライン (1 ライン間隔の区間のエッジ番号で数える) を、そのライン先頭のエッジ番号に直す
static uint32_t __not_in_flash_func(line_edge)(uint32_t line) {
    uint32_t b = first_full_edge;
    if (line >= b)
        return line;
    // 半ライン間隔の区間は 1 ライン = 2 エッジ。先頭のエッジ (前のフィールドとの境目) は使わない
    uint32_t up = b - line;
    uint32_t e = 2 * up <= b - 2 ? b - 2 * up : 0;
    while (e < 2)
        e += 2;
    return e;
}

// 次のエッジ (半ライン間隔の区間では約 32us 後) までに PIO に渡す必要があるので、フラッシュの読み込み待ちを避けて RAM に置く
static void __not_in_flash_func(sync_irq)(void) {
    uint32_t t = timer_hw->timerawl;
    uint32_t ev = gpio_get_irq_event_mask(pins.pin_csync);
    if (ev) {
        gpio_acknowledge_irq(pins.pin_csync, ev);
        uint32_t dt = t - cs_last;
        cs_last = t;
        st.csync_edges++;
        f_edges++;
        if (f_edges >= first_full_edge || (first_full_edge - f_edges) % 2 == 0)
            ls_last = t;
        // 1 ライン間隔の区間の始まり: 前のエッジから 1 ライン分空いた最初のエッジの 1 本前がライン先頭
        if (!f_first_full && f_edges >= 2 && dt >= H_MIN_US && dt <= H_MAX_US)
            f_first_full = f_edges - 1;
        if (pulse_ready && pulse.armed && !sched_left && f_edges + 1 == line_edge(pulse.first_edge)) {
            sched_edge = f_edges + 1;
            sched_left = pulse.lines ? pulse.lines : 1u;
            st.pulse_bursts++;
        }
        // パルスを出すライン先頭の 1 本前で PIO に渡す (PIO は次の立ち下がりを待つ)
        if (sched_left && f_edges + 1 == sched_edge && !pio_sm_is_tx_fifo_full(pio, PULSE_SM)) {
            uint32_t ns = pulse.delay_ns > PULSE_MAX_NS ? PULSE_MAX_NS : pulse.delay_ns;
            uint32_t cycles = ns / pulse_ns_per_cycle;
            pio_sm_put(pio, PULSE_SM, cycles > PULSE_OVERHEAD ? cycles - PULSE_OVERHEAD : 0u);
            sched_left--;
            // 半ライン間隔の区間ではライン先頭は 2 エッジおき
            sched_edge += sched_edge < first_full_edge ? 2u : 1u;
        }
        if (dt >= H_MIN_US && dt <= H_MAX_US) {
            f_hcnt++;
            f_hsum += dt;
            if (dt < f_hmin)
                f_hmin = dt;
            if (dt > f_hmax)
                f_hmax = dt;
        }
    }
    if (pins.pin_pulse >= 0 && (ev = gpio_get_irq_event_mask((uint)pins.pin_pulse))) {
        // 自分のパルス (Low になる瞬間) を見て、ライン先頭からの時間を確かめる
        gpio_acknowledge_irq((uint)pins.pin_pulse, ev);
        uint32_t dt = t - ls_last;
        st.pulse_seen++;
        if (dt < st.pulse_dt_min_us)
            st.pulse_dt_min_us = dt;
        if (dt > st.pulse_dt_max_us)
            st.pulse_dt_max_us = dt;
    }
    ev = gpio_get_irq_event_mask(pins.pin_vsync);
    if (ev) {
        gpio_acknowledge_irq(pins.pin_vsync, ev);
        if (ev & GPIO_IRQ_EDGE_FALL) {
            bool oe = gpio_get(pins.pin_oddeven);
            if (st.fields) {
                st.field_us = t - vs_last;
                st.edges_per_field = f_edges;
                st.h_count = f_hcnt;
                st.h_avg_x100 = f_hcnt ? (uint32_t)((uint64_t)f_hsum * 100 / f_hcnt) : 0;
                st.h_min_us = f_hcnt ? f_hmin : 0;
                st.h_max_us = f_hmax;
                if (st.field_us < st.field_min_us)
                    st.field_min_us = st.field_us;
                if (st.field_us > st.field_max_us)
                    st.field_max_us = st.field_us;
                if (oe != last_oe)
                    st.oddeven_toggles++;
                st.window_fields++;
            }
            st.oddeven = oe;
            last_oe = oe;
            st.fields++;
            if (f_first_full && f_first_full <= FIRST_FULL_EDGE_MAX)
                first_full_edge = f_first_full;
            st.first_full_edge = first_full_edge;
            f_first_full = 0;
            sched_left = 0;  // フィールドをまたいで出さない
            vs_last = t;
            vs_fall = t;
            f_edges = f_hcnt = f_hsum = f_hmax = 0;
            f_hmin = UINT32_MAX;
        }
        if ((ev & GPIO_IRQ_EDGE_RISE) && st.fields)
            st.vsync_low_us = t - vs_fall;
    }
}

static void pulse_init(void) {
    const uint pin = (uint)pins.pin_pulse;
    pio_sm_claim(pio, PULSE_SM);
    uint offset = pio_add_program(pio, &hb_pulse_program);
    // 本体側のプルアップを使うオープンドレイン。出力値は Low に固定し、PIO が方向だけを
    // Low / Hi-Z に切り替える。保護用に220～330Ωを直列に入れる。
    // 1kΩではSCPH-15000側の強いプルアップとの分圧でLow電圧が約1.2Vになり高すぎる。
    pio_sm_set_pins_with_mask(pio, PULSE_SM, 0, 1u << pin);
    pio_sm_set_pindirs_with_mask(pio, PULSE_SM, 0, 1u << pin);
    pio_gpio_init(pio, pin);
    gpio_disable_pulls(pin);
    pio_sm_config c = hb_pulse_program_get_default_config(offset);
    sm_config_set_in_pins(&c, pins.pin_csync);
    sm_config_set_set_pins(&c, pin, 1);
    sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / (float)PULSE_HZ);
    pio_sm_init(pio, PULSE_SM, offset, &c);
    pio_sm_set_enabled(pio, PULSE_SM, true);
    pulse_ready = true;
}

void video_sync_set_pulse(const video_sync_pulse_t *p) {
    uint32_t save = save_and_disable_interrupts();
    pulse.armed = p->armed;
    pulse.first_edge = p->first_edge;
    pulse.delay_ns = p->delay_ns;
    pulse.lines = p->lines;
    restore_interrupts(save);
}

void video_sync_set_pulse_active_low(bool active_low) {
    // 互換 API。オープンドレインでは active-low 固定で、High は本体側プルアップに任せる。
    (void)active_low;
}

void video_sync_init(const video_sync_pins_t *p) {
    pins = *p;
    memset(&st, 0, sizeof(st));
    reset_window();
    f_hmin = UINT32_MAX;
    // LM1881 の出力 (5V) は抵抗で 3.3V に分圧して入れる。内蔵のプルアップ/ダウンは使わない
    const unsigned list[] = {pins.pin_csync, pins.pin_vsync, pins.pin_oddeven};
    for (int i = 0; i < 3; i++) {
        gpio_init(list[i]);
        gpio_set_dir(list[i], GPIO_IN);
        gpio_disable_pulls(list[i]);
    }
    if (pins.pin_pulse >= 0)
        pulse_init();
    // PS1 ポートの ATT の割り込み (gpio のコールバック) とは別に、このピンだけを受ける
    uint32_t mask = (1u << pins.pin_csync) | (1u << pins.pin_vsync);
    if (pins.pin_pulse >= 0)
        mask |= 1u << pins.pin_pulse;
    gpio_add_raw_irq_handler_masked(mask, sync_irq);
    if (pins.pin_pulse >= 0)
        gpio_set_irq_enabled((uint)pins.pin_pulse, GPIO_IRQ_EDGE_FALL, true);
    gpio_set_irq_enabled(pins.pin_csync, GPIO_IRQ_EDGE_FALL, true);
    gpio_set_irq_enabled(pins.pin_vsync, GPIO_IRQ_EDGE_FALL | GPIO_IRQ_EDGE_RISE, true);
    irq_set_enabled(IO_IRQ_BANK0, true);
}

void video_sync_set_pulse_width_us(uint32_t us) {
    if (!pulse_ready || us == 0)
        return;
    // パルスは PIO の 32 サイクルなので、PIO のクロックを変えて幅を変える (遅れの分解能も変わる)
    uint32_t hz = 32000000u / us;
    uint32_t save = save_and_disable_interrupts();
    pio_sm_set_clkdiv(pio, PULSE_SM, (float)clock_get_hz(clk_sys) / (float)hz);
    pulse_ns_per_cycle = 1000000000u / hz;
    restore_interrupts(save);
}

void video_sync_set_pulse_output(int mode) {
    if (pins.pin_pulse < 0)
        return;
    // 出力値は常に0。OEを無効/PIO任せ/強制有効にして Hi-Z/通常/Low を選ぶ。
    gpio_set_oeover((uint)pins.pin_pulse,
                    mode <= 0 ? GPIO_OVERRIDE_LOW : mode == 1 ? GPIO_OVERRIDE_NORMAL : GPIO_OVERRIDE_HIGH);
}

uint32_t video_sync_pulse_bursts(void) {
    return st.pulse_bursts;
}

void video_sync_get(video_sync_stats_t *s) {
    uint32_t save = save_and_disable_interrupts();
    *s = st;
    reset_window();
    restore_interrupts(save);
}
