#pragma once

#include <stdint.h>

enum {
    PC_HID_ITF_MOUSE = 0,
    PC_HID_ITF_GAMEPAD,
    PC_HID_ITF_KEYBOARD,
};

enum {
    PC_PAD_A     = 1u << 0,
    PC_PAD_B     = 1u << 1,
    PC_PAD_X     = 1u << 2,
    PC_PAD_Y     = 1u << 3,
    PC_PAD_L3    = 1u << 4,
    PC_PAD_R3    = 1u << 5,
    PC_PAD_BACK  = 1u << 6,
    PC_PAD_START = 1u << 7,
};

typedef struct __attribute__((packed)) {
    uint8_t buttons; // bit 0 is the left mouse button
    uint16_t x;      // absolute position, 0..32767
    uint16_t y;
} pc_mouse_report_t;

typedef struct __attribute__((packed)) {
    uint8_t buttons;
    int8_t lx;
    int8_t ly;
    int8_t rx;
    int8_t ry;
} pc_gamepad_report_t;

#define PC_NKRO_USAGE_MIN 0x04
#define PC_NKRO_USAGE_MAX 0x73
#define PC_NKRO_BYTES ((PC_NKRO_USAGE_MAX - PC_NKRO_USAGE_MIN + 1) / 8)

typedef struct __attribute__((packed)) {
    uint8_t modifiers;
    uint8_t keys[PC_NKRO_BYTES];
} pc_keyboard_report_t;
