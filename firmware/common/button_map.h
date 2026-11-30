// GunCon3 のボタン → PS1 GunCon / PS2 GunCon2 のボタン。割り当てを変えるときはここだけ直す。
//
//   GunCon3            PS1 GunCon   PS2 GunCon2
//   Trigger            Trigger      Trigger
//   A1, B1             A            A
//   A2, B2             B            B
//   A/B スティック 左  A            -
//   A/B スティック 右  B            -
//   A/B スティック単独押込 -        C
//   A+B スティック同時押込 -        照準合わせ撃ち
//   C1                 -            Start
//   C2                 -            Select
//   A/B スティック     -            十字キー
//   C1 + C2 長押し     キャリブレーション (C1 + C2 同時押しの間は Start/Select を送らない)
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "guncon3_proto.h"

#define STICK_DEADZONE 40         // 十字キーにするときの中心 128 からのずれ
#define STICK_BUTTON_THRESHOLD 64 // ボタンにするときの中心 128 からのずれ (軽く触れただけで押さないよう大きめ)

// Combine both sticks on one axis. Opposing directions cancel.
static inline int button_map_dpad_axis(uint8_t a, uint8_t b) {
    bool negative = a < 128 - STICK_DEADZONE || b < 128 - STICK_DEADZONE;
    bool positive = a > 128 + STICK_DEADZONE || b > 128 + STICK_DEADZONE;
    return (int)positive - (int)negative;
}

typedef struct {
    bool trigger, a, b;
} psx_buttons_t;

psx_buttons_t button_map_psx(const guncon3_state_t *s);

// GUNCON2_BTN_* の押されているもの
uint16_t button_map_guncon2(const guncon3_state_t *s);
bool button_map_guncon2_recal(const guncon3_state_t *s);
