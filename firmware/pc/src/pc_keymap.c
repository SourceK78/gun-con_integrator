#include "pc_keymap.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hardware/flash.h"
#include "pico/flash.h"

#define KEYMAP_MAGIC 0x314D4B50u /* "PKM1" */
#define KEYMAP_VERSION 3
// The final sector is calibration. Bank 0 is also the original keymap sector.
#define KEYMAP_OFFSET(bank) (PICO_FLASH_SIZE_BYTES - (2u + (bank)) * FLASH_SECTOR_SIZE)

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    pc_keymap_t map;
    uint32_t crc;
} stored_keymap_v2_t;

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    uint32_t generation;
    pc_profiles_t profiles;
    uint32_t crc;
} stored_profiles_t;

static unsigned saved_bank;
static uint32_t saved_generation;

_Static_assert(sizeof(stored_profiles_t) <= FLASH_PAGE_SIZE, "profiles must fit in one flash page");
_Static_assert(PC_KEY_LEFT_STICK_RELEASE_PERCENT < PC_KEY_LEFT_STICK_PRESS_PERCENT,
               "left stick release threshold must be below press threshold");
_Static_assert(PC_KEY_RIGHT_STICK_RELEASE_PERCENT < PC_KEY_RIGHT_STICK_PRESS_PERCENT,
               "right stick release threshold must be below press threshold");
_Static_assert(PC_KEY_LEFT_STICK_PRESS_PERCENT <= 100 && PC_KEY_RIGHT_STICK_PRESS_PERCENT <= 100,
               "stick press thresholds must be percentages");

static uint32_t crc32(const void *data, size_t len) {
    const uint8_t *p = data;
    uint32_t crc = 0xFFFFFFFFu;
    while (len--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++) crc = (crc >> 1) ^ (0xEDB88320u & -(crc & 1));
    }
    return ~crc;
}

static bool usage_allowed(uint8_t usage) {
    if (usage == 0) return true;
    if (usage >= 0x04 && usage <= 0x27) return true; // A-Z, 1-0
    if (usage >= 0x28 && usage <= 0x2C) return true; // Enter, Esc, Backspace, Tab, Space
    if (usage >= 0x3A && usage <= 0x52) return true; // F1-F12, nav and arrows
    if (usage >= 0x68 && usage <= 0x73) return true; // F13-F24
    if (usage >= 0xE0 && usage <= 0xE7) return true; // modifiers
    return false;
}

static bool keymap_valid(const pc_keymap_t *map) {
    for (int i = 0; i < PC_KEY_SOURCE_COUNT; i++)
        if (!usage_allowed(map->usage[i])) return false;
    return true;
}

static const stored_profiles_t *read_bank(unsigned bank) {
    const stored_profiles_t *stored = (const stored_profiles_t *)(XIP_BASE + KEYMAP_OFFSET(bank));
    if (stored->magic != KEYMAP_MAGIC || stored->version != KEYMAP_VERSION ||
        stored->size != sizeof(*stored) || stored->crc != crc32(stored, offsetof(stored_profiles_t, crc)) ||
        stored->profiles.active >= PC_PROFILE_COUNT)
        return NULL;
    for (int i = 0; i < PC_PROFILE_COUNT; i++) {
        const pc_profile_t *profile = &stored->profiles.slots[i];
        if (profile->gamepad_enabled > 1 || profile->keyboard_enabled > 1 || !keymap_valid(&profile->keymap))
            return NULL;
    }
    return stored;
}

void pc_profiles_load(pc_profiles_t *profiles) {
    const stored_profiles_t *a = read_bank(0);
    const stored_profiles_t *b = read_bank(1);
    saved_bank = b && (!a || (int32_t)(b->generation - a->generation) > 0) ? 1 : 0;
    const stored_profiles_t *stored = saved_bank ? b : a;
    if (stored) {
        saved_generation = stored->generation;
        *profiles = stored->profiles;
        return;
    }

    saved_generation = 0;
    *profiles = (pc_profiles_t){0};
    for (int i = 0; i < PC_PROFILE_COUNT; i++) {
        profiles->slots[i].gamepad_enabled = true;
        profiles->slots[i].keyboard_enabled = true;
    }
    const stored_keymap_v2_t *legacy = (const stored_keymap_v2_t *)(XIP_BASE + KEYMAP_OFFSET(0));
    if (legacy->magic == KEYMAP_MAGIC && legacy->version == 2 && legacy->size == sizeof(*legacy) &&
        legacy->crc == crc32(legacy, offsetof(stored_keymap_v2_t, crc)) && keymap_valid(&legacy->map))
        profiles->slots[0].keymap = legacy->map;
}

typedef struct {
    uint32_t offset;
    uint8_t page[FLASH_PAGE_SIZE];
} profile_write_t;

static void write_page(void *param) {
    const profile_write_t *write = param;
    flash_range_erase(write->offset, FLASH_SECTOR_SIZE);
    flash_range_program(write->offset, write->page, FLASH_PAGE_SIZE);
}

static bool save_profiles(pc_profiles_t *profiles, const pc_profiles_t *updated) {
    if (memcmp(profiles, updated, sizeof(*profiles)) == 0)
        return true;

    // Keep the most recent valid record (or the legacy mapping) during erase/program.
    unsigned bank = saved_bank ^ 1u;
    static profile_write_t write;
    write.offset = KEYMAP_OFFSET(bank);
    stored_profiles_t stored = {
        .magic = KEYMAP_MAGIC,
        .version = KEYMAP_VERSION,
        .size = sizeof(stored),
        .generation = saved_generation + 1,
        .profiles = *updated,
    };
    memset(write.page, 0xFF, sizeof(write.page));
    memcpy(write.page, &stored, offsetof(stored_profiles_t, crc));
    stored.crc = crc32(write.page, offsetof(stored_profiles_t, crc));
    memcpy(write.page + offsetof(stored_profiles_t, crc), &stored.crc, sizeof(stored.crc));
    flash_safe_execute(write_page, &write, 100);
    // A safe-zone exit error can occur after the write. Confirm what will load at boot.
    if (memcmp((const void *)(XIP_BASE + write.offset), write.page, sizeof(stored)) != 0)
        return false;
    saved_bank = bank;
    saved_generation = stored.generation;
    *profiles = *updated;
    return true;
}

bool pc_profiles_activate(pc_profiles_t *profiles, uint8_t slot) {
    if (slot >= PC_PROFILE_COUNT)
        return false;
    pc_profiles_t updated = *profiles;
    updated.active = slot;
    return save_profiles(profiles, &updated);
}

static void format_usages(const pc_keymap_t *map, char *resp, size_t n, int len) {
    for (int i = 0; i < PC_KEY_SOURCE_COUNT && len > 0 && (size_t)len < n; i++)
        len += snprintf(resp + len, n - (size_t)len, " %u", map->usage[i]);
}

static bool read_number(const char **p, long min, long max, uint8_t *value) {
    char *end;
    if (!isspace((unsigned char)**p)) return false;
    long parsed = strtol(*p, &end, 10);
    if (end == *p || parsed < min || parsed > max) return false;
    *value = (uint8_t)parsed;
    *p = end;
    return true;
}

static bool at_end(const char *p) {
    while (isspace((unsigned char)*p)) p++;
    return *p == '\0';
}

static bool read_map(const char **p, pc_keymap_t *map) {
    for (int i = 0; i < PC_KEY_SOURCE_COUNT; i++) {
        if (!read_number(p, 0, UINT8_MAX, &map->usage[i]) || !usage_allowed(map->usage[i]))
            return false;
    }
    return at_end(*p);
}

bool pc_profiles_command(pc_profiles_t *profiles, const char *line, char *resp, size_t n) {
    size_t cmd_length = strcspn(line, " \t");
    const char *args = line + cmd_length;
    uint8_t slot = profiles->active;
    pc_profiles_t updated = *profiles;
    bool legacy = cmd_length >= 4 && strncmp(line, "#key", 4) == 0;

    if (legacy) {
        pc_keymap_t *map = &updated.slots[slot].keymap;
        if (cmd_length == 9 && strncmp(line, "#keyreset", cmd_length) == 0 && at_end(args)) {
            *map = (pc_keymap_t){0};
        } else if (cmd_length == 7 && strncmp(line, "#keyset", cmd_length) == 0) {
            if (!read_map(&args, map)) goto invalid;
        } else if (cmd_length != 7 || strncmp(line, "#keyget", cmd_length) != 0 || !at_end(args)) {
            goto invalid;
        }
    } else if (cmd_length == 11 && strncmp(line, "#profileget", cmd_length) == 0) {
        if (!at_end(args)) {
            if (!read_number(&args, 1, PC_PROFILE_COUNT, &slot) || !at_end(args))
                goto invalid;
            slot--;
        }
    } else if (cmd_length == 11 && strncmp(line, "#profileuse", cmd_length) == 0) {
        if (!read_number(&args, 1, PC_PROFILE_COUNT, &slot) || !at_end(args))
            goto invalid;
        updated.active = --slot;
    } else if (cmd_length == 12 && strncmp(line, "#profilesave", cmd_length) == 0) {
        if (!read_number(&args, 1, PC_PROFILE_COUNT, &slot)) goto invalid;
        pc_profile_t *profile = &updated.slots[--slot];
        if (!read_number(&args, 0, 1, &profile->gamepad_enabled) ||
            !read_number(&args, 0, 1, &profile->keyboard_enabled) ||
            !read_map(&args, &profile->keymap))
            goto invalid;
    } else {
        return false;
    }

    if (!save_profiles(profiles, &updated)) {
        snprintf(resp, n, "@ERR profile save");
        return true;
    }
    const pc_profile_t *profile = &profiles->slots[slot];
    int len = legacy ? snprintf(resp, n, "@KEYMAP") :
        snprintf(resp, n, "@PROFILE %u %u %u %u %u", PC_PROFILE_COUNT, profiles->active + 1u, slot + 1u,
                 profile->gamepad_enabled, profile->keyboard_enabled);
    format_usages(&profile->keymap, resp, n, len);
    return true;

invalid:
    snprintf(resp, n, "@ERR profile arguments");
    return true;
}

static bool direction_update(bool active, int delta, bool positive, int press, int release) {
    if (positive) return active ? delta >= release : delta >= press;
    return active ? delta <= -release : delta <= -press;
}

void pc_keymap_make_report(const pc_keymap_t *map, pc_key_state_t *state, uint8_t buttons,
                           uint8_t lx, uint8_t ly, uint8_t rx, uint8_t ry, bool enabled,
                           pc_keyboard_report_t *report) {
    memset(report, 0, sizeof(*report));
    if (!enabled) {
        memset(state, 0, sizeof(*state));
        return;
    }
    bool source[PC_KEY_SOURCE_COUNT] = {0};
    for (int i = 0; i < 8; i++) source[i] = (buttons & (1u << i)) != 0;
    const uint8_t raw[4] = {lx, ly, rx, ry};
    const uint8_t press_pct[2] = {PC_KEY_LEFT_STICK_PRESS_PERCENT, PC_KEY_RIGHT_STICK_PRESS_PERCENT};
    const uint8_t release_pct[2] = {PC_KEY_LEFT_STICK_RELEASE_PERCENT, PC_KEY_RIGHT_STICK_RELEASE_PERCENT};
    for (int stick = 0; stick < 2; stick++) {
        int press = (press_pct[stick] * 127 + 50) / 100;
        int release = (release_pct[stick] * 127 + 50) / 100;
        int dx = (int)raw[stick * 2] - 127;
        int dy = (int)raw[stick * 2 + 1] - 127;
        int base = stick * 4;
        state->direction[base + 0] = direction_update(state->direction[base + 0], dy, false, press, release);
        state->direction[base + 1] = direction_update(state->direction[base + 1], dy, true, press, release);
        state->direction[base + 2] = direction_update(state->direction[base + 2], dx, false, press, release);
        state->direction[base + 3] = direction_update(state->direction[base + 3], dx, true, press, release);
        for (int d = 0; d < 4; d++) source[8 + base + d] = state->direction[base + d];
    }
    for (int i = 0; i < PC_KEY_SOURCE_COUNT; i++) {
        uint8_t usage = map->usage[i];
        if (!source[i] || !usage) continue;
        if (usage >= 0xE0 && usage <= 0xE7) report->modifiers |= 1u << (usage - 0xE0);
        else if (usage >= PC_NKRO_USAGE_MIN && usage <= PC_NKRO_USAGE_MAX) {
            unsigned bit = usage - PC_NKRO_USAGE_MIN;
            report->keys[bit / 8] |= 1u << (bit % 8);
        }
    }
}
