#include "dc_maple.h"

#include <string.h>

#include "dc_maple.pio.h"
#include "dc_sync.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/pio.h"
#include "hardware/sync.h"
#include "hardware/timer.h"
#include "pico/stdlib.h"

#define MAPLE_PIO pio1
#define MAPLE_SM 0
#define MAPLE_GUN_SM 1
#define MAPLE_GUN_END_SM 2
#define MAPLE_DMA_RX 1
#define MAPLE_DMA_TX 2
#define MAPLE_DMA_GUN_STOP 3
#define MAPLE_DMA_GUN_RESTORE 4
#define MAPLE_DMA_GUN_DONE 5
#define RX_WORDS 66
#define RESPONSE_DELAY_US 55
#define RESPONSE_GIVE_UP_US 1000
#define GUN_WINDOW_START_TIMEOUT_US 1000u
#define RX_FRAME_TIMEOUT_US 3000u
#define MAPLE_NS_PER_BIT 480u
#define GUN_PULSE_HZ 20000000u
#define GUN_PULSE_OVERHEAD 4u

typedef enum {
    PHASE_RX_WAIT,
    PHASE_RX_DATA,
    PHASE_RESPONSE_DELAY,
    PHASE_TX,
    PHASE_GUN,
    PHASE_GUN_WAIT_LOW,
} phase_t;

static unsigned pin_a, pin_b;
static uint32_t pin_mask;
static int dma_rx, dma_tx;
static volatile uint32_t rx_buf[RX_WORDS];
static uint32_t tx_words[DC_MAPLE_MAX_WORDS + 2];
static size_t tx_count;
static phase_t phase;
static uint32_t response_due_us, response_deadline_us;
static uint32_t gun_start_deadline_us;
static uint32_t rx_deadline_us;
static dc_proto_t proto;
static dc_maple_stats_t stats;
#ifdef DC_USB_DIAGNOSTICS
static uint64_t last_gun_end_us;

static void record_rx_error(dc_rx_error_t reason, size_t words, uint8_t received, uint8_t calculated) {
    uint64_t now = time_us_64();
    uint32_t duration = (uint32_t)now - (rx_deadline_us - RX_FRAME_TIMEOUT_US);
    uint64_t since_gun = now - last_gun_end_us;
    bool have_gun_time = last_gun_end_us && since_gun <= INT32_MAX;
    const dc_rx_event_t event = {
        .ms = (uint32_t)(now / 1000u),
        .duration_us = duration,
        .start_after_gun_us = have_gun_time ? (int32_t)since_gun - (int32_t)duration : -1,
        .end_after_gun_us = have_gun_time ? (int32_t)since_gun : -1,
        .header = words && words <= RX_WORDS ? rx_buf[0] : 0,
        .words = (uint16_t)words,
        .received_crc = received,
        .calculated_crc = calculated,
        .bus_levels = (uint8_t)((gpio_get_all() >> pin_a) & 3u),
        .reason = reason,
    };
    dc_usb_diag_rx_event(&event);
}
#define RECORD_RX_ERROR(...) record_rx_error(__VA_ARGS__)
#else
#define RECORD_RX_ERROR(...) ((void)0)
#endif
static uint rx_program_offset;
#ifdef DC_MAPLE_RX_ONLY_DIAG
static bool gun_window_saw_low;
#endif

_Static_assert(count_of(dc_maple_rx_program_instructions) == 32,
               "RX fills PIO1 instruction memory and must start at address zero");

#ifndef DC_MAPLE_RX_ONLY_DIAG
#define GUN_OVERLAY_OFFSET dc_maple_rx_offset_data_decoder
#define GUN_END_OFFSET (GUN_OVERLAY_OFFSET + count_of(dc_gun_pulse_program_instructions))
#define GUN_OVERLAY_WORDS (32u - GUN_OVERLAY_OFFSET)
#define GUN_SM_MASK ((1u << MAPLE_GUN_SM) | (1u << MAPLE_GUN_END_SM))
_Static_assert(GUN_END_OFFSET + count_of(dc_gun_end_program_instructions) == 32,
               "Gun programs must overlay only the RX data decoder");
static uint32_t rx_decoder_restore[GUN_OVERLAY_WORDS];
static uint32_t gun_done_irq_mask = 1u << 1;
#endif

static void release_bus_input(void) {
    pio_sm_set_enabled(MAPLE_PIO, MAPLE_SM, false);
    pio_sm_set_consecutive_pindirs(MAPLE_PIO, MAPLE_SM, pin_a, 2, false);
    gpio_set_function(pin_b, GPIO_FUNC_SIO);
    gpio_set_function(pin_a, GPIO_FUNC_SIO);
    gpio_set_dir_in_masked(pin_mask);
    gpio_pull_up(pin_a);
    gpio_pull_up(pin_b);
}

static void stop_machine(void) {
    pio_sm_set_enabled(MAPLE_PIO, MAPLE_SM, false);
    dma_channel_abort((uint)dma_rx);
    dma_channel_abort((uint)dma_tx);
    pio_sm_clear_fifos(MAPLE_PIO, MAPLE_SM);
    pio_interrupt_clear(MAPLE_PIO, 0);
    pio_interrupt_clear(MAPLE_PIO, 1);
    pio_interrupt_clear(MAPLE_PIO, 2);
    pio_interrupt_clear(MAPLE_PIO, 3);
    // RX→gun切替時はAがLowなので、ここでHighを駆動してはいけない。
    release_bus_input();
}

static void release_bus_after_tx(void) {
    pio_sm_set_enabled(MAPLE_PIO, MAPLE_SM, false);
    pio_sm_set_pins_with_mask(MAPLE_PIO, MAPLE_SM, pin_mask, pin_mask);
    pio_sm_set_pindirs_with_mask(MAPLE_PIO, MAPLE_SM, pin_mask, pin_mask);
    gpio_set_function(pin_b, GPIO_FUNC_SIO);
    gpio_set_function(pin_a, GPIO_FUNC_SIO);
    gpio_set_mask(pin_mask);
    gpio_set_dir_out_masked(pin_mask);
    gpio_set_dir_in_masked(pin_mask);
    gpio_pull_up(pin_a);
    gpio_pull_up(pin_b);
}

static void clear_programs(void) {
    pio_clear_instruction_memory(MAPLE_PIO);
}

static void load_rx(void) {
    stop_machine();
    clear_programs();
    uint offset = pio_add_program(MAPLE_PIO, &dc_maple_rx_program);
    rx_program_offset = offset;
    pio_sm_config c = dc_maple_rx_program_get_default_config(offset);
    sm_config_set_in_pins(&c, pin_a);
    sm_config_set_jmp_pin(&c, pin_a);
    sm_config_set_out_shift(&c, true, false, 32);
    sm_config_set_in_shift(&c, false, true, 32);
    sm_config_set_clkdiv(&c, 1.0f);
    pio_sm_init(MAPLE_PIO, MAPLE_SM, offset, &c);
    pio_sm_set_consecutive_pindirs(MAPLE_PIO, MAPLE_SM, pin_a, 2, false);
    pio_gpio_init(MAPLE_PIO, pin_a);
    pio_gpio_init(MAPLE_PIO, pin_b);

    dma_channel_config d = dma_channel_get_default_config((uint)dma_rx);
    channel_config_set_read_increment(&d, false);
    channel_config_set_write_increment(&d, true);
    channel_config_set_transfer_data_size(&d, DMA_SIZE_32);
    channel_config_set_bswap(&d, true);
    channel_config_set_dreq(&d, pio_get_dreq(MAPLE_PIO, MAPLE_SM, false));
    dma_channel_configure((uint)dma_rx, &d, (void *)rx_buf, &MAPLE_PIO->rxf[MAPLE_SM], RX_WORDS, true);
    pio_sm_set_enabled(MAPLE_PIO, MAPLE_SM, true);
    phase = PHASE_RX_WAIT;
}

static void resume_rx(void) {
    pio_sm_set_enabled(MAPLE_PIO, MAPLE_SM, false);
    pio_sm_restart(MAPLE_PIO, MAPLE_SM);
    pio_sm_exec(MAPLE_PIO, MAPLE_SM, pio_encode_jmp(rx_program_offset));
    pio_interrupt_clear(MAPLE_PIO, 1);
    pio_sm_set_enabled(MAPLE_PIO, MAPLE_SM, true);
    phase = PHASE_RX_WAIT;
}

#ifndef DC_MAPLE_RX_ONLY_DIAG
static void arm_gun_handoff(void) {
    dma_channel_config stop = dma_channel_get_default_config(MAPLE_DMA_GUN_STOP);
    channel_config_set_read_increment(&stop, false);
    channel_config_set_dreq(&stop, pio_get_dreq(MAPLE_PIO, MAPLE_GUN_END_SM, false));
    channel_config_set_chain_to(&stop, MAPLE_DMA_GUN_RESTORE);
    channel_config_set_high_priority(&stop, true);

    dma_channel_config restore = dma_channel_get_default_config(MAPLE_DMA_GUN_RESTORE);
    channel_config_set_write_increment(&restore, true);
    channel_config_set_chain_to(&restore, MAPLE_DMA_GUN_DONE);
    channel_config_set_high_priority(&restore, true);

    dma_channel_config done = dma_channel_get_default_config(MAPLE_DMA_GUN_DONE);
    channel_config_set_read_increment(&done, false);
    channel_config_set_high_priority(&done, true);

    dma_channel_configure(MAPLE_DMA_GUN_DONE, &done, &MAPLE_PIO->irq,
                          &gun_done_irq_mask, 1, false);
    dma_channel_configure(MAPLE_DMA_GUN_RESTORE, &restore,
                          &MAPLE_PIO->instr_mem[GUN_OVERLAY_OFFSET],
                          rx_decoder_restore, GUN_OVERLAY_WORDS, false);
    dma_channel_configure(MAPLE_DMA_GUN_STOP, &stop, hw_clear_alias(&MAPLE_PIO->ctrl),
                          &MAPLE_PIO->rxf[MAPLE_GUN_END_SM], 1, true);
}

static void load_gun(void) {
    // Keep the receiver's start detector and DMA in place. Only the data
    // decoder is overlaid, so it can be restored while RX sees the preamble.
    pio_sm_set_enabled(MAPLE_PIO, MAPLE_SM, false);
    for (uint i = 0; i < count_of(dc_gun_pulse_program_instructions); ++i) {
        uint16_t instr = dc_gun_pulse_program_instructions[i];
        // PIO JMP targets are relative to the source program's origin.
        if ((instr & 0xe000u) == 0)
            instr += GUN_OVERLAY_OFFSET;
        MAPLE_PIO->instr_mem[GUN_OVERLAY_OFFSET + i] = instr;
    }
    for (uint i = 0; i < count_of(dc_gun_end_program_instructions); ++i)
        MAPLE_PIO->instr_mem[GUN_END_OFFSET + i] = dc_gun_end_program_instructions[i];

    pio_sm_config c = dc_gun_pulse_program_get_default_config(GUN_OVERLAY_OFFSET);
    sm_config_set_in_pins(&c, DC_SYNC_PIN_CSYNC);
    sm_config_set_jmp_pin(&c, pin_a);
    sm_config_set_set_pins(&c, pin_a, 2);
    sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / (float)GUN_PULSE_HZ);
    pio_sm_init(MAPLE_PIO, MAPLE_GUN_SM, GUN_OVERLAY_OFFSET, &c);
    pio_sm_set_pins_with_mask(MAPLE_PIO, MAPLE_GUN_SM, 0, pin_mask);

    pio_sm_config end = dc_gun_end_program_get_default_config(GUN_END_OFFSET);
    sm_config_set_in_pins(&end, pin_a);
    sm_config_set_set_pins(&end, pin_a, 2);
    sm_config_set_in_shift(&end, false, true, 32);
    pio_sm_init(MAPLE_PIO, MAPLE_GUN_END_SM, GUN_END_OFFSET, &end);
    pio_sm_exec(MAPLE_PIO, MAPLE_GUN_END_SM, pio_encode_set(pio_y, GUN_SM_MASK));
    pio_interrupt_clear(MAPLE_PIO, 3);
    arm_gun_handoff();

    pio_sm_restart(MAPLE_PIO, MAPLE_SM);
    pio_sm_exec(MAPLE_PIO, MAPLE_SM, pio_encode_jmp(rx_program_offset));
    pio_sm_exec(MAPLE_PIO, MAPLE_SM, pio_encode_wait_irq(true, false, 3));
    pio_set_sm_mask_enabled(MAPLE_PIO, GUN_SM_MASK | (1u << MAPLE_SM), true);
    phase = PHASE_GUN;
    stats.gun_window = true;
    stats.gun_windows++;
    dc_sync_exclusive_begin();
}
#endif

static uint32_t flip_word_bytes(uint32_t w) {
    return (w << 24) | ((w << 8) & 0xff0000u) | ((w >> 8) & 0xff00u) | (w >> 24);
}

static void load_tx(void) {
    stop_machine();
    clear_programs();
    uint offset = pio_add_program(MAPLE_PIO, &dc_maple_tx_program);
    pio_sm_config c = dc_maple_tx_program_get_default_config(offset);
    sm_config_set_sideset_pins(&c, pin_a);
    sm_config_set_set_pins(&c, pin_a, 2);
    sm_config_set_out_shift(&c, false, true, 32);
    float phase_ns = (float)(MAPLE_NS_PER_BIT / 3u * 2u);
    float div = ((float)clock_get_hz(clk_sys) / 1e9f) * phase_ns / dc_maple_tx_DOUBLE_PHASE_TICKS;
    sm_config_set_clkdiv(&c, div);
    pio_sm_init(MAPLE_PIO, MAPLE_SM, offset, &c);
    pio_sm_set_pins_with_mask(MAPLE_PIO, MAPLE_SM, pin_mask, pin_mask);
    pio_sm_set_pindirs_with_mask(MAPLE_PIO, MAPLE_SM, 0, pin_mask);
    pio_gpio_init(MAPLE_PIO, pin_a);
    pio_gpio_init(MAPLE_PIO, pin_b);

    dma_channel_config d = dma_channel_get_default_config((uint)dma_tx);
    channel_config_set_read_increment(&d, true);
    channel_config_set_write_increment(&d, false);
    channel_config_set_transfer_data_size(&d, DMA_SIZE_32);
    channel_config_set_bswap(&d, true);
    channel_config_set_dreq(&d, pio_get_dreq(MAPLE_PIO, MAPLE_SM, true));
    dma_channel_configure((uint)dma_tx, &d, &MAPLE_PIO->txf[MAPLE_SM], tx_words,
                          (uint32_t)tx_count, false);
    pio_sm_set_enabled(MAPLE_PIO, MAPLE_SM, true);
    dma_start_channel_mask(1u << dma_tx);
    phase = PHASE_TX;
}

static bool finish_rx(void) {
    pio_sm_set_enabled(MAPLE_PIO, MAPLE_SM, false);
    uint32_t timeout = time_us_32() + 1000;
    while (!pio_sm_is_rx_fifo_empty(MAPLE_PIO, MAPLE_SM) &&
           (int32_t)(time_us_32() - timeout) < 0) {
    }
    uint32_t remain = dma_channel_hw_addr((uint)dma_rx)->transfer_count;
    dma_channel_abort((uint)dma_rx);
    size_t got = RX_WORDS - remain;
    if (got < 2 || got > RX_WORDS) {
        RECORD_RX_ERROR(DC_RX_BAD_SIZE, got, 0, 0);
        return false;
    }
    size_t packet_words = got - 1;
    uint8_t declared = (uint8_t)rx_buf[0];
    if ((size_t)declared + 1 > packet_words) {
        RECORD_RX_ERROR(DC_RX_BAD_LENGTH, got, 0, 0);
        return false;
    }
    uint8_t expected = (uint8_t)rx_buf[got - 1];
    uint8_t calculated = dc_maple_crc((const uint32_t *)rx_buf, packet_words);
    if (calculated != expected) {
        RECORD_RX_ERROR(DC_RX_BAD_CHECKSUM, got, expected, calculated);
        return false;
    }

    stats.packets++;
    stats.last_command = (uint8_t)(rx_buf[0] >> 24);
    if (stats.last_command == DC_MAPLE_CMD_RESET)
        stats.resets++;
    size_t response_words = dc_proto_handle(&proto, (const uint32_t *)rx_buf, packet_words,
                                            &tx_words[1], DC_MAPLE_MAX_WORDS);
    stats.connected = proto.connected;
    if (!response_words) {
        load_rx();
        return true;
    }
    uint32_t total_bits = (uint32_t)(response_words * 32 + 8);
    tx_words[0] = flip_word_bytes(total_bits);
    tx_words[response_words + 1] = dc_maple_crc(&tx_words[1], response_words);
    tx_count = response_words + 2;
    response_due_us = time_us_32() + RESPONSE_DELAY_US;
    response_deadline_us = response_due_us + RESPONSE_GIVE_UP_US;
    phase = PHASE_RESPONSE_DELAY;
    return true;
}

void dc_maple_init(unsigned a) {
    pin_a = a;
    pin_b = a + 1;
    pin_mask = (1u << pin_a) | (1u << pin_b);
    gpio_init(pin_a);
    gpio_init(pin_b);
    gpio_set_dir_in_masked(pin_mask);
    gpio_pull_up(pin_a);
    gpio_pull_up(pin_b);
    uint sm_mask = 1u << MAPLE_SM;
    uint dma_mask = (1u << MAPLE_DMA_RX) | (1u << MAPLE_DMA_TX);
#ifndef DC_MAPLE_RX_ONLY_DIAG
    sm_mask |= GUN_SM_MASK;
    dma_mask |= (1u << MAPLE_DMA_GUN_STOP) | (1u << MAPLE_DMA_GUN_RESTORE) |
                (1u << MAPLE_DMA_GUN_DONE);
    for (uint i = 0; i < GUN_OVERLAY_WORDS; ++i)
        rx_decoder_restore[i] = dc_maple_rx_program_instructions[GUN_OVERLAY_OFFSET + i];
#endif
    pio_claim_sm_mask(MAPLE_PIO, sm_mask);
    // Pico-PIO-USB uses DMA0.  Fixed channels avoid a cross-core startup race
    // in which Maple could claim DMA0 before the USB host initializes.
    dma_rx = MAPLE_DMA_RX;
    dma_tx = MAPLE_DMA_TX;
    dma_claim_mask(dma_mask);
    dc_proto_init(&proto);
    memset(&stats, 0, sizeof(stats));
    load_rx();
}

void dc_maple_set_controller(const dc_controller_state_t *state) {
    uint32_t save = save_and_disable_interrupts();
    dc_proto_set_controller(&proto, state);
    restore_interrupts(save);
}

bool dc_maple_queue_gun_pulse(uint32_t delay_ns) {
    if (phase != PHASE_GUN || !(MAPLE_PIO->ctrl & (1u << MAPLE_GUN_SM)) ||
        pio_sm_is_tx_fifo_full(MAPLE_PIO, MAPLE_GUN_SM))
        return false;
    uint32_t cycles = delay_ns / (1000000000u / GUN_PULSE_HZ);
    pio_sm_put(MAPLE_PIO, MAPLE_GUN_SM,
               cycles > GUN_PULSE_OVERHEAD ? cycles - GUN_PULSE_OVERHEAD : 0u);
    stats.gun_pulses++;
    return true;
}

void dc_maple_task(void) {
    uint32_t irqs = MAPLE_PIO->irq;
#ifndef DC_MAPLE_RX_ONLY_DIAG
    if (phase == PHASE_GUN && !(irqs & 2u)) {
#ifdef DC_USB_DIAGNOSTICS
        last_gun_end_us = time_us_64();
#endif
        dc_sync_exclusive_end();
        stats.gun_window = false;
        phase = PHASE_RX_WAIT;
    }
#endif
    if (phase == PHASE_RX_WAIT && (irqs & 2u)) {
#ifdef DC_MAPLE_RX_ONLY_DIAG
        // Leave RX parked at its IRQ wait through the next SDCKA low interval.
        gun_window_saw_low = !gpio_get(pin_a);
        phase = PHASE_GUN;
#else
        // The permission pattern ends with SDCKA high. The following low
        // interval is the occupancy window. Leave RX stopped at IRQ1 until
        // that interval starts so the first high cannot end it prematurely.
        gun_start_deadline_us = time_us_32() + GUN_WINDOW_START_TIMEOUT_US;
        phase = PHASE_GUN_WAIT_LOW;
#endif
        return;
    }
#ifndef DC_MAPLE_RX_ONLY_DIAG
    if (phase == PHASE_GUN_WAIT_LOW) {
        if (!gpio_get(pin_a)) {
            load_gun();
        } else if ((int32_t)(time_us_32() - gun_start_deadline_us) >= 0) {
            stats.gun_start_timeouts++;
            resume_rx();
        }
        return;
    }
#endif
    if (phase == PHASE_RX_WAIT && (irqs & 1u)) {
        pio_interrupt_clear(MAPLE_PIO, 0);
        stats.rx_starts++;
        rx_deadline_us = time_us_32() + RX_FRAME_TIMEOUT_US;
        phase = PHASE_RX_DATA;
    }
    if (phase == PHASE_RX_DATA && (MAPLE_PIO->irq & (1u << 2))) {
        // Keep start and end latched separately when a complete packet arrives
        // before the CPU can service the start. finish_rx parks the SM first.
        stats.rx_ends++;
        if (!finish_rx()) {
            stats.crc_errors++;
            load_rx();
        }
        return;
    }
    if (phase == PHASE_RX_DATA &&
        (int32_t)(time_us_32() - rx_deadline_us) >= 0) {
        // A partial or misaligned packet must not leave the receiver stuck
        // waiting for a terminator indefinitely.
        stats.rx_timeouts++;
        RECORD_RX_ERROR(DC_RX_TIMEOUT,
                        RX_WORDS - dma_channel_hw_addr((uint)dma_rx)->transfer_count, 0, 0);
        load_rx();
        return;
    }
    if (phase == PHASE_RESPONSE_DELAY) {
        uint32_t now = time_us_32();
        if ((int32_t)(now - response_deadline_us) >= 0) {
            stats.response_timeouts++;
            load_rx();
        } else if ((int32_t)(now - response_due_us) >= 0 &&
                   (gpio_get_all() & pin_mask) == pin_mask) {
            load_tx();
        }
        return;
    }
    if (phase == PHASE_TX && (irqs & 1u)) {
        pio_interrupt_clear(MAPLE_PIO, 0);
        stats.responses++;
        release_bus_after_tx();
        load_rx();
        return;
    }
#ifdef DC_MAPLE_RX_ONLY_DIAG
    if (phase == PHASE_GUN) {
        if (!gpio_get(pin_a)) {
            gun_window_saw_low = true;
        } else if (gun_window_saw_low) {
            resume_rx();
        }
    }
#endif
}

void dc_maple_get_stats(dc_maple_stats_t *out) {
    uint32_t save = save_and_disable_interrupts();
    *out = stats;
    out->bus_levels = (uint8_t)((gpio_get_all() >> pin_a) & 3u);
    out->phase = (uint8_t)phase;
    restore_interrupts(save);
}

