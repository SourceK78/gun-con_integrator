// GunCon3 (USB 0B9A:0800) パケット暗号と解析。
// 暗号処理の出典とライセンスは ../../THIRD_PARTY_NOTICES.md を参照。
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define GUNCON3_VID 0x0B9A
#define GUNCON3_PID 0x0800
#define GUNCON3_PACKET_LEN 15
#define GUNCON3_PLAIN_LEN 13

extern const uint8_t guncon3_default_key[8];

typedef struct {
    int16_t x, y, z;
    uint8_t stick_a_x, stick_a_y;  // 0..255、中心 127 付近
    uint8_t stick_b_x, stick_b_y;
    uint16_t buttons;              // GC3_BTN_*
} guncon3_state_t;

enum {
    GC3_BTN_TRIGGER = 1u << 0,
    GC3_BTN_A1      = 1u << 1,
    GC3_BTN_A2      = 1u << 2,
    GC3_BTN_B1      = 1u << 3,
    GC3_BTN_B2      = 1u << 4,
    GC3_BTN_C1      = 1u << 5,
    GC3_BTN_C2      = 1u << 6,
    GC3_BTN_A_CLICK = 1u << 7,
    GC3_BTN_B_CLICK = 1u << 8,
    GC3_IND1        = 1u << 14,  // 近距離 (ガン本体の LED が点灯)。照準の有無とは関係ない
    GC3_IND2        = 1u << 15,  // トラッキングを失い、座標は直前の値のまま (実機で確認)
};

uint8_t guncon3_checksum(const uint8_t data[GUNCON3_PACKET_LEN]);

// 受信パケットを平文 13 バイトにする。チェックサム不一致なら false。
bool guncon3_decode(const uint8_t data[GUNCON3_PACKET_LEN], const uint8_t key[8],
                    uint8_t plain[GUNCON3_PLAIN_LEN]);

// decode の逆変換 (テスト・模擬用)。
void guncon3_encode(const uint8_t plain[GUNCON3_PLAIN_LEN], const uint8_t key[8], uint8_t seed,
                    uint8_t data[GUNCON3_PACKET_LEN]);

void guncon3_parse(const uint8_t plain[GUNCON3_PLAIN_LEN], guncon3_state_t *s);
