#pragma once

#include <stdint.h>

static inline uint32_t ws2812_color_word(uint8_t r, uint8_t g, uint8_t b) {
    const unsigned brightness = 40;
    r = (uint8_t)(r * brightness / 255);
    g = (uint8_t)(g * brightness / 255);
    b = (uint8_t)(b * brightness / 255);
#ifdef GC_WS2812_RGB_ORDER
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
#else
    return ((uint32_t)g << 16) | ((uint32_t)r << 8) | b;
#endif
}
