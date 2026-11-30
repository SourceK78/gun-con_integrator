// PS2 GunCon2 (NPC-106, USB 0B9A:016A) のレポートを組み立てる。ハードウェア非依存。
// 仕様は PCSX2 (pcsx2/USB/usb-lightgun/guncon2.cpp) と beardypig/guncon2 による。
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define GUNCON2_VID 0x0B9A
#define GUNCON2_PID 0x016A
#define GUNCON2_REPORT_LEN 6
#define GUNCON2_PARAM_LEN 6

// レポートのボタンビット (16bit LE、押されると 0)
enum {
    GUNCON2_BTN_C       = 1u << 1,
    GUNCON2_BTN_B       = 1u << 2,
    GUNCON2_BTN_A       = 1u << 3,
    GUNCON2_BTN_UP      = 1u << 4,
    GUNCON2_BTN_RIGHT   = 1u << 5,
    GUNCON2_BTN_DOWN    = 1u << 6,
    GUNCON2_BTN_LEFT    = 1u << 7,
    GUNCON2_BTN_TRIGGER = 1u << 13,
    GUNCON2_BTN_SELECT  = 1u << 14,
    GUNCON2_BTN_START   = 1u << 15,
};

#define GUNCON2_MODE_PROGRESSIVE 0x0100

// Time Crisis 系の照準合わせ (黒画面で (0,0) を待つ) を真似るときの長さ (レポート数)
#define GUNCON2_RECAL_REPORTS      12
#define GUNCON2_RECAL_ZERO_REPORTS 5

// 画面の左端/右端・上端/下端に当たるガン座標 (本体のオフセットを引く前)
typedef struct {
    int16_t x_min, x_max, y_min, y_max;
} guncon2_range_t;

// PCSX2 の Time Crisis 2 (U) 設定 (中心 390/154、倍率 0.9025/0.975、640x240) から求めた値
#define GUNCON2_RANGE_DEFAULT ((guncon2_range_t){101, 679, 37, 271})

typedef struct {
    int16_t param_x, param_y;  // 本体から SET_REPORT で届くオフセット
    uint16_t mode;
    bool recal_prev;
    uint8_t recal_timer;
    int16_t recal_x, recal_y;
} guncon2_t;

void guncon2_init(guncon2_t *g);

// SET_REPORT (bmRequestType 21h, bRequest 09h) のデータ 6 バイト
void guncon2_set_param(guncon2_t *g, const uint8_t data[GUNCON2_PARAM_LEN]);

// 1 レポート分を作る。IN 転送 1 回ごとに 1 回呼ぶ (recal のタイマーがレポート単位で進むため)。
//   pressed: GUNCON2_BTN_* の押されているもの
//   recal:   照準合わせ用の撃ち方をするボタン (押した瞬間に開始)
//   u, v:    画面上の正規化座標。on_screen が false か [0,1] の外なら画面外 (0,0)
void guncon2_make_report(guncon2_t *g, uint16_t pressed, bool recal, bool on_screen, float u, float v,
                         const guncon2_range_t *range, uint8_t out[GUNCON2_REPORT_LEN]);
