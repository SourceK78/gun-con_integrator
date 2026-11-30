#include "guncon2_proto.h"

void guncon2_init(guncon2_t *g) {
    *g = (guncon2_t){0};
}

void guncon2_set_param(guncon2_t *g, const uint8_t d[GUNCON2_PARAM_LEN]) {
    g->param_x = (int16_t)(d[0] | (d[1] << 8));
    g->param_y = (int16_t)(d[2] | (d[3] << 8));
    g->mode = (uint16_t)(d[4] | (d[5] << 8));
}

static void put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static int32_t round_f(float f) {
    return (int32_t)(f < 0 ? f - 0.5f : f + 0.5f);
}

void guncon2_make_report(guncon2_t *g, uint16_t pressed, bool recal, bool on_screen, float u, float v,
                         const guncon2_range_t *range, uint8_t out[GUNCON2_REPORT_LEN]) {
    int16_t x = 0, y = 0;  // (0,0) は画面外の印
    if (on_screen && u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f) {
        int32_t xi = round_f(range->x_min + u * (float)(range->x_max - range->x_min));
        int32_t yi = round_f(range->y_min + v * (float)(range->y_max - range->y_min));
        // 本物と同様に本体から指定されたオフセットを引く (プログレッシブでは半分)
        if (g->mode & GUNCON2_MODE_PROGRESSIVE) {
            xi -= g->param_x / 2;
            yi -= g->param_y / 2;
        } else {
            xi -= g->param_x;
            yi -= g->param_y;
        }
        x = (int16_t)(xi < 1 ? 1 : xi > 32767 ? 32767 : xi);
        y = (int16_t)(yi < 1 ? 1 : yi > 32767 ? 32767 : yi);
    }

    // 照準合わせ: 押した位置でトリガーを引いたことにし、最後の数レポートは (0,0) を返す
    if (recal && !g->recal_prev && g->recal_timer == 0) {
        g->recal_timer = GUNCON2_RECAL_REPORTS;
        g->recal_x = x;
        g->recal_y = y;
    }
    g->recal_prev = recal;
    if (g->recal_timer > 0) {
        pressed |= GUNCON2_BTN_TRIGGER;
        x = g->recal_x;
        y = g->recal_y;
        if (--g->recal_timer < GUNCON2_RECAL_ZERO_REPORTS)
            x = y = 0;
    }

    put16(out, (uint16_t)~pressed);
    put16(out + 2, (uint16_t)x);
    put16(out + 4, (uint16_t)y);
}
