#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pc_hid.h"

#define PC_KEY_SOURCE_COUNT 16
#define PC_PROFILE_COUNT 4

/* Keyboard-direction hysteresis only; gamepad analog axes are unaffected. */
#define PC_KEY_LEFT_STICK_PRESS_PERCENT 60
#define PC_KEY_LEFT_STICK_RELEASE_PERCENT 50
#define PC_KEY_RIGHT_STICK_PRESS_PERCENT 60
#define PC_KEY_RIGHT_STICK_RELEASE_PERCENT 50

typedef struct {
    uint8_t usage[PC_KEY_SOURCE_COUNT];
} pc_keymap_t;

typedef struct {
    pc_keymap_t keymap;
    uint8_t gamepad_enabled;
    uint8_t keyboard_enabled;
} pc_profile_t;

typedef struct {
    pc_profile_t slots[PC_PROFILE_COUNT];
    uint8_t active;
} pc_profiles_t;

typedef struct {
    bool direction[8];
} pc_key_state_t;

void pc_profiles_load(pc_profiles_t *profiles);
bool pc_profiles_activate(pc_profiles_t *profiles, uint8_t slot);
bool pc_profiles_command(pc_profiles_t *profiles, const char *line, char *resp, size_t n);
void pc_keymap_make_report(const pc_keymap_t *map, pc_key_state_t *state, uint8_t gamepad_buttons,
                           uint8_t lx, uint8_t ly, uint8_t rx, uint8_t ry, bool enabled,
                           pc_keyboard_report_t *report);
