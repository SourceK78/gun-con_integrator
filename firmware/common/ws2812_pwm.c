#include "ws2812.h"

#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/pwm.h"
#include "hardware/structs/dma_debug.h"
#include "pico/time.h"
#include "ws2812_color.h"

#define WS2812_BIT_HZ 800000u
// Allow for the frame itself (about 32 us) and at least 280 us idle low.
#define WS2812_FRAME_GAP_US 400u
#define LED_DMA_CHANNEL GC_WS2812_PWM_DMA_CHANNEL

static uint32_t levels[25];
static uint32_t last_color = UINT32_MAX;
static uint32_t frame_started_us;
static uint32_t zero_level, one_level;
static uint led_slice;

void ws2812_init(unsigned pin) {
    led_slice = pwm_gpio_to_slice_num(pin);
    uint shift = 16u * pwm_gpio_to_channel(pin);
    uint ticks = clock_get_hz(clk_sys) / WS2812_BIT_HZ;
    // Match the PIO driver: high for 3/10 (zero) or 6/10 (one) of each bit.
    zero_level = (ticks * 3u / 10u) << shift;
    one_level = (ticks * 6u / 10u) << shift;

    pwm_config pwm = pwm_get_default_config();
    pwm_config_set_wrap(&pwm, (uint16_t)(ticks - 1u));
    pwm_init(led_slice, &pwm, false);
    gpio_set_function(pin, GPIO_FUNC_PWM);

    dma_channel_claim(LED_DMA_CHANNEL);
    dma_channel_config dma = dma_channel_get_default_config(LED_DMA_CHANNEL);
    channel_config_set_transfer_data_size(&dma, DMA_SIZE_32);
    channel_config_set_read_increment(&dma, true);
    channel_config_set_write_increment(&dma, false);
    channel_config_set_dreq(&dma, pwm_get_dreq(led_slice));
    channel_config_set_irq_quiet(&dma, true);
    dma_channel_configure(LED_DMA_CHANNEL, &dma, &pwm_hw->slice[led_slice].cc, levels, 0, false);
}

void ws2812_set(uint8_t r, uint8_t g, uint8_t b) {
    uint32_t color = ws2812_color_word(r, g, b);
    uint32_t now = time_us_32();
    if (color == last_color || dma_channel_is_busy(LED_DMA_CHANNEL) ||
        (last_color != UINT32_MAX && now - frame_started_us < WS2812_FRAME_GAP_US))
        return;

    for (unsigned i = 0; i < 24; ++i)
        levels[i] = (color & (1u << (23u - i))) ? one_level : zero_level;
    // The double-buffered compare applies each write at the following wrap.
    // A trailing zero holds the pin low after the last data bit.
    levels[24] = 0;
    pwm_set_enabled(led_slice, false);
    pwm_set_counter(led_slice, 0);
    pwm_set_both_levels(led_slice, 0, 0);
    // Discard wrap requests left over while the previous frame was idle.
    dma_debug_hw->ch[LED_DMA_CHANNEL].dbg_ctdreq = 0;
    dma_channel_set_read_addr(LED_DMA_CHANNEL, levels, false);
    dma_channel_set_trans_count(LED_DMA_CHANNEL, 25, true);
    pwm_set_enabled(led_slice, true);
    frame_started_us = now;
    last_color = color;
}
