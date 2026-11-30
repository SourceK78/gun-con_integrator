#include "aim_map.h"

#include <math.h>

void aim_map_linear(aim_map_t *m, float x0, float y0, float x1, float y1) {
    float sx = 1.0f / (x1 - x0), sy = 1.0f / (y1 - y0);
    float h[9] = {sx, 0, -x0 * sx, 0, sy, -y0 * sy, 0, 0, 1};
    for (int i = 0; i < 9; i++)
        m->h[i] = h[i];
}

bool aim_map_from_points(aim_map_t *m, const float raw[4][2], const float scr[4][2]) {
    // h8 = 1 として 8 元連立方程式 A h = b を部分ピボット付きガウス消去で解く
    float a[8][9];
    // 生座標は ±32768 程度なので、数値を安定させるため正規化してから解く
    float cx = 0, cy = 0, s = 0;
    for (int i = 0; i < 4; i++) {
        cx += raw[i][0] / 4;
        cy += raw[i][1] / 4;
    }
    for (int i = 0; i < 4; i++)
        s += sqrtf((raw[i][0] - cx) * (raw[i][0] - cx) + (raw[i][1] - cy) * (raw[i][1] - cy)) / 4;
    if (s < 1e-6f)
        return false;
    float k = 1.0f / s;
    for (int i = 0; i < 4; i++) {
        float x = (raw[i][0] - cx) * k, y = (raw[i][1] - cy) * k, u = scr[i][0], v = scr[i][1];
        float r0[9] = {x, y, 1, 0, 0, 0, -u * x, -u * y, u};
        float r1[9] = {0, 0, 0, x, y, 1, -v * x, -v * y, v};
        for (int j = 0; j < 9; j++) {
            a[2 * i][j] = r0[j];
            a[2 * i + 1][j] = r1[j];
        }
    }
    for (int col = 0; col < 8; col++) {
        int piv = col;
        for (int r = col + 1; r < 8; r++)
            if (fabsf(a[r][col]) > fabsf(a[piv][col]))
                piv = r;
        if (fabsf(a[piv][col]) < 1e-6f)
            return false;
        if (piv != col)
            for (int j = 0; j < 9; j++) {
                float t = a[col][j];
                a[col][j] = a[piv][j];
                a[piv][j] = t;
            }
        for (int r = 0; r < 8; r++) {
            if (r == col)
                continue;
            float f = a[r][col] / a[col][col];
            for (int j = col; j < 9; j++)
                a[r][j] -= f * a[col][j];
        }
    }
    float g[9];
    for (int i = 0; i < 8; i++)
        g[i] = a[i][8] / a[i][i];
    g[8] = 1;
    // 正規化 T (x' = k (x - cx)) を戻す: H = G * T
    float t[9] = {k, 0, -k * cx, 0, k, -k * cy, 0, 0, 1};
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++)
            m->h[r * 3 + c] = g[r * 3] * t[c] + g[r * 3 + 1] * t[3 + c] + g[r * 3 + 2] * t[6 + c];
    return true;
}

bool aim_map_apply(const aim_map_t *m, float x, float y, float *u, float *v) {
    const float *h = m->h;
    float w = h[6] * x + h[7] * y + h[8];
    if (fabsf(w) < 1e-9f)
        return false;
    *u = (h[0] * x + h[1] * y + h[2]) / w;
    *v = (h[3] * x + h[4] * y + h[5]) / w;
    return true;
}
