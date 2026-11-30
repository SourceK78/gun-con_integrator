#include "console_webconfig.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "calib.h"
#include "console_led.h"
#include "pico/time.h"

static settings_t *cfg;
static guncon3_snapshot_t *snap;
static const char *target;
static uint32_t reboot_at_ms;

static uint32_t now_ms(void) {
    return to_ms_since_boot(get_absolute_time());
}

void console_webconfig_bind(settings_t *settings, guncon3_snapshot_t *snapshot, const char *target_name) {
    cfg = settings;
    snap = snapshot;
    target = target_name;
}

bool console_webconfig_reboot_due(void) {
    return reboot_at_ms && (int32_t)(now_ms() - reboot_at_ms) >= 0;
}

void web_api_cmd(const char *line, char *resp, size_t n) {
    if (strncmp(line, "#cal", 4) == 0) {
        float raw[CALIB_POINTS][2], screen[CALIB_POINTS][2];
        const char *p = line + 4;
        char *end;
        for (int i = 0; i < CALIB_POINTS; i++) {
            float value[4];
            for (int k = 0; k < 4; k++) {
                value[k] = strtof(p, &end);
                if (end == p) {
                    snprintf(resp, n, "@CAL FAIL parse");
                    return;
                }
                p = end;
            }
            screen[i][0] = value[0];
            screen[i][1] = value[1];
            raw[i][0] = value[2];
            raw[i][1] = value[3];
        }
        aim_map_t map;
        float error = -1.0f;
        if (calib_solve_points(raw, screen, &map, &error)) {
            cfg->aim = map;
            cfg->calibrated = true;
            settings_save(cfg);
            console_led_calibration_event(CALIB_EV_DONE);
            snprintf(resp, n, "@CAL OK %.4f", error);
        } else {
            console_led_calibration_event(CALIB_EV_FAILED);
            snprintf(resp, n, "@CAL FAIL %.4f", error);
        }
    } else if (strncmp(line, "#get", 4) == 0) {
        const float *h = cfg->aim.h;
        snprintf(resp, n, "@CFG %d %d %g %g %g %g %g %g %g %g %g %s", cfg->calibrated,
                 cfg->video, h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7], h[8], target);
    } else if (strncmp(line, "#reset", 6) == 0) {
        settings_default(cfg);
        settings_save(cfg);
        snprintf(resp, n, "@OK");
    } else if (strncmp(line, "#finish", 7) == 0) {
        snprintf(resp, n, "@OK");
        reboot_at_ms = now_ms() + 500;
    } else if (strncmp(line, "#psxadj", 7) == 0) {
        snprintf(resp, n, "@PSXADJ 0 0 0 0 0 0 0 0");
    } else if (strncmp(line, "#gun", 4) == 0) {
        snprintf(resp, n, "@GUN 0 1 0 0");
    } else {
        snprintf(resp, n, "@ERR unknown");
    }
}

size_t web_api_raw(uint32_t *seq, char *buf, size_t n) {
    if (!snap->connected || snap->seq == *seq)
        return 0;
    *seq = snap->seq;
    float u = -1.0f, v = -1.0f;
    aim_map_apply(&cfg->aim, snap->state.x, snap->state.y, &u, &v);
    int len = snprintf(buf, n, "@R %d %d %04X %.4f %.4f", snap->state.x, snap->state.y,
                       snap->state.buttons, u, v);
    return len < 0 ? 0 : (size_t)len;
}
