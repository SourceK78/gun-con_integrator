// PS1 GunCon (NPC-103, ID 5A63h) とハイパーブラスター (Konami Justifier, ID 5A31h) の応答を組み立てる。
// ハードウェア非依存。
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define PSX_GUNCON_ID_LO 0x63
#define PSX_GUNCON_ID_HI 0x5A

// ボタン (押されると 0)
#define PSX_GUNCON_BTN_A       (1u << 3)
#define PSX_GUNCON_BTN_TRIGGER (1u << 13)
#define PSX_GUNCON_BTN_B       (1u << 14)

// ハイパーブラスター: 座標は応答に含まれず、ガンが 8 番ピン (IRQ10) にパルスを出したときの
// 本体のタイマー値で決まる。4 バイト目のコマンドの 10h が「パルスを出してよい」
#define PSX_JUSTIFIER_ID_LO 0x31
#define PSX_JUSTIFIER_ID_HI 0x5A
#define PSX_JUSTIFIER_BTN_START   (1u << 3)   // 側面
#define PSX_JUSTIFIER_BTN_BACK    (1u << 14)  // 後ろ
#define PSX_JUSTIFIER_BTN_TRIGGER (1u << 15)
#define PSX_JUSTIFIER_IRQ_ENABLE  0x10

// 照準が画面に当たっていないときの値 (psx-spx: "no light")
#define PSX_GUNCON_NOLIGHT_X 0x0001
#define PSX_GUNCON_NOLIGHT_Y 0x000A

typedef struct {
    uint16_t buttons;  // 生のビット列 (押されると 0、未使用ビットは 1)
    uint16_t x;        // HSYNC からの 8MHz クロック数
    uint16_t y;        // VSYNC からのライン数
    bool justifier;    // true ならハイパーブラスターとして応答する (x, y は使わない)
} psx_guncon_report_t;

// 画面の左端/右端・上端/下端に当たる座標 (psx-spx の実測範囲)
typedef struct {
    uint16_t x_min, x_max, y_min, y_max;
} psx_guncon_range_t;

#define PSX_GUNCON_RANGE_NTSC ((psx_guncon_range_t){0x4D, 0x1CD, 0x19, 0xF8})
#define PSX_GUNCON_RANGE_PAL  ((psx_guncon_range_t){0x4D, 0x1CD, 0x20, 0x127})

// 押されているボタン (a, b, trigger) と画面上の正規化座標から応答を作る。
// on_screen が false か、u/v が [0, 1] の外なら "no light" を返す。
psx_guncon_report_t psx_guncon_make_report(bool trigger, bool a, bool b, bool on_screen, float u, float v,
                                           const psx_guncon_range_t *range);

// ハイパーブラスターの応答 (ボタンだけ)
psx_guncon_report_t psx_justifier_make_report(bool trigger, bool start, bool back);

// 1 回のポーリング (ATT が Low の間) の進行状態
typedef struct {
    uint8_t index;    // 次に受け取るコマンドバイトの番号
    bool ignore;      // 自分宛てでない (メモリーカード等) ので最後まで黙る
    uint8_t len;      // 応答の長さ (GunCon 9、ハイパーブラスター 5)
    uint8_t cmd3;     // 4 バイト目に受け取ったコマンド (ハイパーブラスターのパルス許可)
    uint8_t reply[9]; // reply[n] = n 番目のバイトで返す値
} psx_guncon_session_t;

void psx_guncon_begin(psx_guncon_session_t *s);

// コマンドバイトを 1 つ受け取る。次のバイトで返す値があれば *next に入れて true
// (このとき呼び出し側は *next を送信キューに入れてから ACK を出す)。
// latest は 1 バイト目 (アドレス 01h) を受けた時点で応答に固定される。
bool psx_guncon_on_cmd(psx_guncon_session_t *s, uint8_t cmd, const psx_guncon_report_t *latest, uint8_t *next);
