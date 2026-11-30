#include "calib.h"

#include <math.h>

const float calib_screen_points[CALIB_POINTS][2] = {
    {0, 0}, {1, 0}, {1, 1}, {0, 1}, {0.5f, 0.5f},
};

const char *const calib_point_names[CALIB_POINTS] = {
    "top-left", "top-right", "bottom-right", "bottom-left", "center",
};

void calib_init(calib_t *c) {
    *c = (calib_t){0};
}

void calib_start(calib_t *c) {
    c->active = true;
    c->step = 0;
    c->n = 0;
}

bool calib_solve_points(const float raw[CALIB_POINTS][2], const float scr[CALIB_POINTS][2], aim_map_t *out,
                        float *check_err) {
    aim_map_t m;
    if (!aim_map_from_points(&m, raw, scr))
        return false;
    // 4 点が正しく写るか (射影変換の地平線をまたぐ並びだと破綻する) と、5 点目のずれ
    for (int i = 0; i < CALIB_POINTS; i++) {
        float u, v;
        if (!aim_map_apply(&m, raw[i][0], raw[i][1], &u, &v))
            return false;
        float e = fmaxf(fabsf(u - scr[i][0]), fabsf(v - scr[i][1]));
        if (i == CALIB_POINTS - 1)
            *check_err = e;
        if (e > (i == CALIB_POINTS - 1 ? CALIB_CENTER_TOL : 1e-3f))
            return false;
    }
    *out = m;
    return true;
}

bool calib_solve(const float raw[CALIB_POINTS][2], aim_map_t *out, float *center_err) {
    return calib_solve_points(raw, calib_screen_points, out, center_err);
}

calib_event_t calib_update(calib_t *c, bool trigger, bool combo, bool aim_valid, float x, float y,
                           uint32_t now_ms, aim_map_t *out) {
    // C1 + C2 の長押しで開始/中止
    if (combo && !c->combo_prev)
        c->combo_since_ms = now_ms;
    if (!combo)
        c->combo_fired = false;
    c->combo_prev = combo;
    if (combo && !c->combo_fired && now_ms - c->combo_since_ms >= CALIB_HOLD_MS) {
        c->combo_fired = true;
        c->trig_prev = trigger;
        if (c->active) {
            c->active = false;
            return CALIB_EV_CANCELLED;
        }
        calib_start(c);
        return CALIB_EV_STARTED;
    }

    bool pressed = trigger && !c->trig_prev;
    c->trig_prev = trigger;
    if (!c->active)
        return CALIB_EV_NONE;

    if (c->n == 0) {
        if (!pressed)
            return CALIB_EV_NONE;
        if (!aim_valid)
            return CALIB_EV_REJECTED;
        c->acc_x = c->acc_y = 0;
    } else if (!aim_valid) {
        c->n = 0;  // 集めている途中で照準を失ったらこの点は取り直し
        return CALIB_EV_REJECTED;
    }

    c->acc_x += x;
    c->acc_y += y;
    if (++c->n < CALIB_SAMPLES)
        return CALIB_EV_NONE;

    c->raw[c->step][0] = c->acc_x / CALIB_SAMPLES;
    c->raw[c->step][1] = c->acc_y / CALIB_SAMPLES;
    c->n = 0;
    if (++c->step < CALIB_POINTS)
        return CALIB_EV_POINT;

    c->active = false;
    if (calib_solve(c->raw, out, &c->center_err))
        return CALIB_EV_DONE;
    calib_start(c);
    return CALIB_EV_FAILED;
}
