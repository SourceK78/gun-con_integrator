#include "saturn_timing.h"

#include <math.h>

// 初期値は一般的な Saturn NTSC/PAL 15kHz 有効画面を安全側に収めた範囲。
// ゲーム内の Virtua Gun キャリブレーションで固定オフセットは補正される。
#define SATURN_X_MIN_NS 10000.0f
#define SATURN_X_MAX_NS 58000.0f
#define SATURN_NTSC_Y_MIN 22.0f
#define SATURN_NTSC_Y_MAX 250.0f
#define SATURN_PAL_Y_MIN  26.0f
#define SATURN_PAL_Y_MAX  294.0f
#define SATURN_AIM_MARGIN 0.05f
#define SATURN_PAL_FIELD_US 18500u

bool saturn_timing_map(bool aim_valid, float u, float v, uint32_t field_us, saturn_timing_t *out) {
    if (!aim_valid || !out || !isfinite(u) || !isfinite(v) ||
        u < -SATURN_AIM_MARGIN || u > 1.0f + SATURN_AIM_MARGIN ||
        v < -SATURN_AIM_MARGIN || v > 1.0f + SATURN_AIM_MARGIN)
        return false;

    if (u < 0)
        u = 0;
    else if (u > 1)
        u = 1;
    if (v < 0)
        v = 0;
    else if (v > 1)
        v = 1;

    bool pal = field_us >= SATURN_PAL_FIELD_US;
    float y0 = pal ? SATURN_PAL_Y_MIN : SATURN_NTSC_Y_MIN;
    float y1 = pal ? SATURN_PAL_Y_MAX : SATURN_NTSC_Y_MAX;
    out->line = (uint16_t)(y0 + v * (y1 - y0) + 0.5f);
    out->delay_ns = (uint32_t)(SATURN_X_MIN_NS + u * (SATURN_X_MAX_NS - SATURN_X_MIN_NS) + 0.5f);
    out->pal = pal;
    return true;
}
