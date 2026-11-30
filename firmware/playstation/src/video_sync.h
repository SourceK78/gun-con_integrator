// LM1881 (映像同期分離) の出力を数えて、映像のタイミングを測る。
// ハイパーブラスター対応の準備 (配線と信号の確認用)。割り込みは video_sync_init() を呼んだコアで動く。
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    unsigned pin_csync;    // LM1881 1 番 (複合同期、負論理)
    unsigned pin_vsync;    // LM1881 3 番 (垂直同期、負論理)
    unsigned pin_oddeven;  // LM1881 7 番 (奇数/偶数フィールド)
    int pin_pulse;         // ハイパーブラスターのパルス出力 (コントローラ端子 8 番、220～330Ω直列)。-1 = なし
} video_sync_pins_t;

typedef struct {
    uint32_t fields;           // 起動してからの垂直同期の回数
    uint32_t csync_edges;      // 起動してからの複合同期の立ち下がりの回数
    // 直前のフィールドの測定値
    uint32_t field_us;         // 垂直同期の周期
    uint32_t vsync_low_us;     // 垂直同期パルスの幅
    uint32_t edges_per_field;  // 1 フィールドの複合同期の立ち下がりの数 (等化パルスを含む)
    uint32_t h_count;          // そのうち間隔が 1 ライン分 (55〜72us) だったものの数
    uint32_t h_avg_x100;       // その平均間隔 (1/100 us 単位)
    uint32_t h_min_us, h_max_us;
    bool oddeven;              // 垂直同期の立ち下がり時の奇数/偶数ピンの値
    // 前回 video_sync_get() を呼んでからの集計
    uint32_t field_min_us, field_max_us;
    uint32_t oddeven_toggles;  // 奇数/偶数が前のフィールドから変わった回数 (インターレースなら毎回)
    uint32_t window_fields;
    uint32_t pulse_bursts;     // 起動してからパルスを出したフィールドの数
    uint32_t first_full_edge;  // 1 ライン間隔の区間が始まるライン先頭のエッジ番号 (これより前は半ライン間隔)
    // 前回からの集計: パルスの始まりが直前のライン先頭の複合同期から何 us 後だったか (割り込みの遅れを含む)
    uint32_t pulse_seen, pulse_dt_min_us, pulse_dt_max_us;
} video_sync_stats_t;

// ハイパーブラスターのパルス (割り込みのタイミング)
typedef struct {
    bool armed;           // false ならパルスを出さない
    uint16_t first_edge;  // 最初のパルスのライン。1 ライン間隔の区間では垂直同期から数えた複合同期の立ち下がりの番号。
                          // それより上 (半ライン間隔の区間) は 1 ライン = 2 エッジとして数え、ライン先頭だけに出す
    uint16_t delay_ns;    // 複合同期の立ち下がりからパルスまでの時間 (横の位置)
    uint8_t lines;        // 何ライン続けて出すか
} video_sync_pulse_t;

// PIO1 の SM2 を使う (pin_pulse があるとき)
void video_sync_init(const video_sync_pins_t *pins);

// 次のフィールドから使うパルスの設定 (メインループから随時呼ぶ)
void video_sync_set_pulse(const video_sync_pulse_t *p);

// 互換 API。出力は常にオープンドレイン (待機 Hi-Z、割り込み Low) なので引数は無視する
void video_sync_set_pulse_active_low(bool active_low);

// パルスの幅 (us、既定 1.6us 相当)。試験用
void video_sync_set_pulse_width_us(uint32_t us);

// パルス出力の診断モード: 0 = Hi-Z固定、1 = PIO制御、2 = Low固定。
// Low固定は220～330Ω直列抵抗を入れた状態で短時間の測定にだけ使う。
void video_sync_set_pulse_output(int mode);

// 起動してからパルスを出したフィールドの数
uint32_t video_sync_pulse_bursts(void);

// 測定値を取り出す。「前回からの集計」はここでリセットされる
void video_sync_get(video_sync_stats_t *s);
