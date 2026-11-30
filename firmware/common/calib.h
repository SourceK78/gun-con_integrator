// GunCon3 だけで完結する 5 点キャリブレーション (4 隅 + 中央で検証)。ハードウェア非依存。
//   C1 + C2 を CALIB_HOLD_MS 押し続けると開始 (実行中に同じ操作で中止)
//   画面の 左上 → 右上 → 右下 → 左下 → 中央 の順に狙ってトリガー
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aim_map.h"

#define CALIB_HOLD_MS     2000
#define CALIB_SAMPLES     8      // 1 点につき平均するパケット数 (250Hz で約 32ms)
#define CALIB_CENTER_TOL  0.08f  // 中央の点の許容ずれ (画面幅に対する比)
#define CALIB_POINTS      5

typedef enum {
    CALIB_EV_NONE,
    CALIB_EV_STARTED,
    CALIB_EV_POINT,      // 1 点取れた (calib_t.step が次の点の番号)
    CALIB_EV_REJECTED,   // 照準が取れていないときにトリガーが引かれた
    CALIB_EV_DONE,       // *out に新しい変換が入った
    CALIB_EV_FAILED,     // 検証に失敗。最初の点からやり直し
    CALIB_EV_CANCELLED,
} calib_event_t;

typedef struct {
    bool active;
    int step;                 // 次に取る点 0..4
    float raw[CALIB_POINTS][2];
    int n;                    // 現在の点で集めたサンプル数 (0 = トリガー待ち)
    float acc_x, acc_y;
    bool trig_prev;
    bool combo_prev;
    bool combo_fired;         // 長押しで 1 回発火したら離すまで再発火しない
    uint32_t combo_since_ms;
    float center_err;         // 最後の検証での中央のずれ
} calib_t;

// 画面座標での各点の位置
extern const float calib_screen_points[CALIB_POINTS][2];
extern const char *const calib_point_names[CALIB_POINTS];

void calib_init(calib_t *c);
void calib_start(calib_t *c);

// GunCon3 のパケットを受け取るたびに呼ぶ。
//   trigger/combo: ボタン状態、aim_valid: 照準が取れているか (IR が見えている)
calib_event_t calib_update(calib_t *c, bool trigger, bool combo, bool aim_valid, float x, float y,
                           uint32_t now_ms, aim_map_t *out);

// 4 隅の生座標から変換を作り、中央の点で検証する (calib_update の内部でも使う)
bool calib_solve(const float raw[CALIB_POINTS][2], aim_map_t *out, float *center_err);

// 任意の画面位置 scr[i] で取った 5 点から変換を作る (ブラウザのキャリブレーション画面用)。
// 最初の 4 点で変換を求め、5 点目がどれだけずれるか (*check_err) で検証する
bool calib_solve_points(const float raw[CALIB_POINTS][2], const float scr[CALIB_POINTS][2], aim_map_t *out,
                        float *check_err);
