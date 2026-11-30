// GunCon3 の生座標 → 画面上の正規化座標 (u, v) への変換。
// 画面左上 = (0, 0)、右下 = (1, 1)。射影変換 (ホモグラフィ) で表す。
#pragma once

#include <stdbool.h>

typedef struct {
    float h[9];  // 行優先 3x3。u = (h0 x + h1 y + h2) / (h6 x + h7 y + h8) など
} aim_map_t;

// 生座標の矩形 [x0, x1] x [y0, y1] を画面全体に対応させる単純な変換
void aim_map_linear(aim_map_t *m, float x0, float y0, float x1, float y1);

// 4 点の対応 (生座標 raw[i] → 画面座標 scr[i]) から射影変換を求める。
// 点の並びが退化していると false。
bool aim_map_from_points(aim_map_t *m, const float raw[4][2], const float scr[4][2]);

// 変換。分母が 0 に近い (変換の地平線付近) ときは false。
bool aim_map_apply(const aim_map_t *m, float x, float y, float *u, float *v);
