// ネイティブ USB を PS2 GunCon2 (0B9A:016A) に見せる TinyUSB デバイスクラスドライバ。
// コールバックはすべて tud_task() の中で動くので、入力の更新も同じコア (core0) から行う。
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "guncon2_proto.h"

typedef struct {
    uint16_t pressed;  // GUNCON2_BTN_*
    bool recal;        // 照準合わせ撃ち
    bool on_screen;
    float u, v;
    guncon2_range_t range;
} guncon2_input_t;

void guncon2_device_set_input(const guncon2_input_t *in);

// 本体から届いた最新のパラメータ (表示用)
const guncon2_t *guncon2_device_state(void);
uint32_t guncon2_device_report_count(void);

// usb_descriptors.c から使う
extern const uint8_t guncon2_desc_device[18];
extern const uint8_t guncon2_desc_config[25];
