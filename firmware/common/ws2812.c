// WS2812 PIO initialization adapted from Raspberry Pi's pico-examples.
// Copyright (c) 2020 Raspberry Pi (Trading) Ltd. for the adapted code.
// See ../../licenses/pico-sdk.txt.
#include "ws2812.h"

#include "hardware/clocks.h"
#include "hardware/pio.h"
#include "ws2812_color.h"
#include "ws2812.pio.h"
#ifdef GC_WS2812_REFRESH_MS
#include "pico/time.h"
#endif

#define WS2812_SM 3

static PIO const pio = pio1;
static int sm = -1;
static uint32_t last = 0xFFFFFFFFu;

void ws2812_init(unsigned pin) {
    // PIO1 の SM0〜2 は PS1 ポート (psx_slave) が使うので、SM3 に固定する。
    // 起動直後 (psx_slave_init より前) に呼ばれても重ならないように
    if (pio_sm_is_claimed(pio, WS2812_SM))
        return;
    pio_sm_claim(pio, WS2812_SM);
    sm = WS2812_SM;
    uint offset = pio_add_program(pio, &ws2812_program);
    pio_gpio_init(pio, pin);
    pio_sm_set_consecutive_pindirs(pio, sm, pin, 1, true);
    pio_sm_config c = ws2812_program_get_default_config(offset);
    sm_config_set_sideset_pins(&c, pin);
    sm_config_set_out_shift(&c, false, true, 24);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_TX);
    int cycles_per_bit = ws2812_T1 + ws2812_T2 + ws2812_T3;
    sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / (800000.0f * cycles_per_bit));
    pio_sm_init(pio, sm, offset, &c);
    pio_sm_set_enabled(pio, sm, true);
}

void ws2812_set(uint8_t r, uint8_t g, uint8_t b) {
    if (sm < 0)
        return;
    uint32_t v = ws2812_color_word(r, g, b);
#ifdef GC_WS2812_REFRESH_MS
    static uint32_t last_sent_ms;
    uint32_t now_ms = to_ms_since_boot(get_absolute_time());
    bool unchanged = v == last && now_ms - last_sent_ms < GC_WS2812_REFRESH_MS;
#else
    bool unchanged = v == last;
#endif
    if (unchanged || pio_sm_is_tx_fifo_full(pio, sm))
        return;
    last = v;
    pio_sm_put(pio, sm, v << 8);
#ifdef GC_WS2812_REFRESH_MS
    last_sent_ms = now_ms;
#endif
}
