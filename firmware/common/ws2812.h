// 基板上の WS2812 (RP2040-Zero は GPIO16) を 1 個だけ駆動する。PIO1 の SM3 を使う。
#pragma once

#include <stdint.h>

void ws2812_init(unsigned pin);

// 0..255。明るすぎるので内部で WS2812_BRIGHTNESS/255 に抑える
void ws2812_set(uint8_t r, uint8_t g, uint8_t b);
