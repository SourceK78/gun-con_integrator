#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    unsigned pin_csync;
    unsigned pin_vsync;
    unsigned pin_oddeven;
} dc_sync_pins_t;

typedef struct {
    uint32_t fields;
    uint32_t csync_edges;
    uint32_t field_us;
    uint32_t edges_per_field;
    uint32_t line_edges_per_field;
    uint32_t extra_edges;
    bool oddeven;
    bool exclusive;
    bool pulse_queued;
} dc_sync_stats_t;

void dc_sync_init(const dc_sync_pins_t *pins);
void dc_sync_set_aim(bool valid, float u, float v, bool narrow_calibration);
void dc_sync_exclusive_begin(void);
void dc_sync_exclusive_end(void);
void dc_sync_get_stats(dc_sync_stats_t *out);

