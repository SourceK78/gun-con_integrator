#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "dreamcast_proto.h"

typedef struct {
    uint32_t rx_starts;
    uint32_t rx_ends;
    uint32_t packets;
    uint32_t crc_errors;
    uint32_t responses;
    uint32_t rx_timeouts;
    uint32_t response_timeouts;
    uint32_t gun_start_timeouts;
    uint32_t resets;
    uint32_t gun_windows;
    uint32_t gun_pulses;
    uint8_t last_command;
    uint8_t bus_levels;
    uint8_t phase;
    bool connected;
    bool gun_window;
} dc_maple_stats_t;

void dc_maple_init(unsigned pin_a);
void dc_maple_task(void);
void dc_maple_set_controller(const dc_controller_state_t *state);
void dc_maple_get_stats(dc_maple_stats_t *out);

#ifdef DC_USB_DIAGNOSTICS
typedef enum {
    DC_RX_BAD_SIZE,
    DC_RX_BAD_LENGTH,
    DC_RX_BAD_CHECKSUM,
    DC_RX_TIMEOUT,
} dc_rx_error_t;

typedef struct {
    uint32_t ms, duration_us;
    int32_t start_after_gun_us, end_after_gun_us;
    uint32_t header;
    uint16_t words;
    uint8_t received_crc, calculated_crc, bus_levels;
    dc_rx_error_t reason;
} dc_rx_event_t;

void dc_usb_diag_rx_event(const dc_rx_event_t *event);
#endif

// dc_sync の同期割り込みから呼ぶ。SDCKB-exclusive mode 中だけ受理する。
bool dc_maple_queue_gun_pulse(uint32_t delay_ns);

