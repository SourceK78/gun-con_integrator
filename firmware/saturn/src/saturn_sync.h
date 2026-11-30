#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    unsigned pin_csync;
    unsigned pin_vsync;
    unsigned pin_oddeven;
    unsigned pin_latch;
} saturn_sync_pins_t;

typedef struct {
    uint32_t fields;
    uint32_t csync_edges;
    uint32_t field_us;
    uint32_t edges_per_field;
    uint32_t line_edges_per_field;
    uint32_t first_full_edge;
    uint32_t pulses;
    uint32_t fifo_misses;
    uint16_t target_line;
    uint32_t target_delay_ns;
    bool oddeven;
    bool pal;
    bool armed;
} saturn_sync_stats_t;

void saturn_sync_init(const saturn_sync_pins_t *pins);
void saturn_sync_set_aim(bool valid, float u, float v);
void saturn_sync_get_stats(saturn_sync_stats_t *out);
