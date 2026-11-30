// PS1 コントローラポートに GunCon (NPC-103) かハイパーブラスターとして応答する。PIO1 の SM0, SM1 を使う。
// 割り込みは psx_slave_init() を呼んだコアで動く。
#pragma once

#include "psx_guncon_proto.h"

// 配線。CMD/CLK/ATT は、従来配置または RP2040-Zero 新基板の並びに対応。
typedef struct {
    unsigned pin_cmd;  // 本体 → ガン
    unsigned pin_clk;  // 本体 → ガン
    unsigned pin_att;  // /ATT (/SEL), 本体 → ガン
    unsigned pin_dat;  // ガン → 本体 (オープンドレイン)
    unsigned pin_ack;  // /ACK (オープンドレイン)
} psx_slave_pins_t;

void psx_slave_init(const psx_slave_pins_t *pins);

// 次のポーリングで返す内容を更新する (メインループから随時呼ぶ)
void psx_slave_set_report(const psx_guncon_report_t *r);

// 直近のポーリングで本体がハイパーブラスターのパルス (IRQ10) を許可しているか
bool psx_slave_irq10_enabled(void);

// 応答したポーリングの回数 (動作確認用)
uint32_t psx_slave_poll_count(void);

#define PSX_SLAVE_HIST_LEN 12

typedef struct {
    uint32_t len_hist[PSX_SLAVE_HIST_LEN];  // 1 回の選択 (ATT Low の間) で受け取ったバイト数の分布
    uint8_t last_cmd[PSX_SLAVE_HIST_LEN];   // 直近の選択で受け取ったコマンドバイト
    uint8_t last_len;
    psx_guncon_session_t last_reply;        // reply[] が直近に返した (返す予定だった) 内容
} psx_slave_diag_t;

void psx_slave_get_diag(psx_slave_diag_t *d);
