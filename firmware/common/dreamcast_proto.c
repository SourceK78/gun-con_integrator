#include "dreamcast_proto.h"

#include <string.h>

static uint32_t frame_word(uint8_t command, uint8_t recipient, uint8_t sender, uint8_t payload_words) {
    return ((uint32_t)command << 24) | ((uint32_t)recipient << 16) |
           ((uint32_t)sender << 8) | payload_words;
}

static void set_info_string(uint32_t *info, unsigned word, unsigned offset, unsigned len, const char *s) {
    // Maple sends the most-significant byte of each host word first.  Store
    // characters in reverse byte order inside each little-endian uint32_t,
    // matching the DMA byte-swap used by dc_maple.c.
    while (len) {
        unsigned room = 4 - offset;
        unsigned n = len < room ? len : room;
        uint8_t *bytes = (uint8_t *)&info[word];
        for (unsigned i = 0; i < n; i++) {
            unsigned logical = offset + i;
            bytes[3 - logical] = *s ? (uint8_t)*s++ : (uint8_t)' ';
        }
        len -= n;
        word++;
        offset = 0;
    }
}

static void make_device_info(uint32_t *info, bool extended) {
    memset(info, 0, (extended ? 48u : 28u) * sizeof(*info));
    info[0] = DC_MAPLE_FN_CONTROLLER | DC_MAPLE_FN_LIGHT_GUN;
    // Function definition blocks are ordered from the highest advertised function bit.
    info[1] = 0;           // FT7 Light-Gun: definition block is all zero
    // Official Dreamcast Gun FT0 definition is 0xFE000000 on Maple. Words in
    // this layer use the byte-swapped representation expected by dc_maple.c.
    info[2] = 0x000000feu;
    info[3] = 0;
    info[4] = 0xff000000u; // all regions, upstream connection
    // Match the official HKT-7800/HKT-7801 identity. Some Dreamcast titles
    // distinguish the official gun from third-party devices by product name.
    set_info_string(info, 4, 2, 30, "Dreamcast Gun");
    set_info_string(info, 12, 0, 60, "Produced By or Under License From SEGA ENTERPRISES,LTD.");
    info[27] = 0x69002001u; // 10.5mA standby / 28.8mA maximum (Maple byte order)
    if (extended)
        set_info_string(info, 28, 0, 80, "Dreamcast Gun");
}

static uint32_t controller_word0(const dc_controller_state_t *s) {
    uint8_t d0 = 0xff;
    if (s->right) d0 &= (uint8_t)~0x80;
    if (s->left)  d0 &= (uint8_t)~0x40;
    if (s->down)  d0 &= (uint8_t)~0x20;
    if (s->up)    d0 &= (uint8_t)~0x10;
    if (s->start) d0 &= (uint8_t)~0x08;
    if (s->trigger) d0 &= (uint8_t)~0x04; // Dreamcast gun trigger = controller A
    if (s->a)       d0 &= (uint8_t)~0x02; // side A = controller B

    uint8_t d1 = 0xff;
    if (s->b) d1 &= (uint8_t)~0x08;       // side B = controller C
    // byte order in the controller condition: L, R, digital-2, digital-1
    return ((uint32_t)d0 << 24) | ((uint32_t)d1 << 16);
}

void dc_proto_init(dc_proto_t *p) {
    *p = (dc_proto_t){0};
}

void dc_proto_set_controller(dc_proto_t *p, const dc_controller_state_t *state) {
    p->controller = *state;
}

size_t dc_proto_handle(dc_proto_t *p, const uint32_t *req, size_t req_words,
                       uint32_t *out, size_t out_capacity) {
    if (!req || req_words == 0 || !out || out_capacity == 0)
        return 0;
    uint32_t f = req[0];
    uint8_t command = (uint8_t)(f >> 24);
    uint8_t recipient = (uint8_t)(f >> 16);
    uint8_t sender = (uint8_t)(f >> 8);
    uint8_t declared = (uint8_t)f;
    if ((size_t)declared + 1 > req_words)
        return 0;

    if (!p->connected && command != DC_MAPLE_CMD_DEVICE_REQUEST &&
        command != DC_MAPLE_CMD_ALL_STATUS_REQUEST)
        return 0;

    uint8_t response = 0;
    size_t payload = 0;
    switch (command) {
    case DC_MAPLE_CMD_DEVICE_REQUEST:
        if (out_capacity < 29) return 0;
        p->connected = true;
        response = DC_MAPLE_RESP_DEVICE_STATUS;
        payload = 28;
        make_device_info(out + 1, false);
        break;
    case DC_MAPLE_CMD_ALL_STATUS_REQUEST:
        if (out_capacity < 49) return 0;
        p->connected = true;
        response = DC_MAPLE_RESP_ALL_STATUS;
        payload = 48;
        make_device_info(out + 1, true);
        break;
    case DC_MAPLE_CMD_RESET:
        response = DC_MAPLE_RESP_ACK;
        p->connected = false;
        break;
    case DC_MAPLE_CMD_SHUTDOWN:
        response = DC_MAPLE_RESP_ACK;
        break;
    case DC_MAPLE_CMD_GET_CONDITION:
        if (declared < 1 || req_words < 2) return 0;
        if (req[1] != DC_MAPLE_FN_CONTROLLER) {
            response = DC_MAPLE_RESP_FUNCTION_UNSUPPORTED;
            break;
        }
        if (out_capacity < 4) return 0;
        response = DC_MAPLE_RESP_DATA_TRANSFER;
        payload = 3;
        out[1] = DC_MAPLE_FN_CONTROLLER;
        out[2] = controller_word0(&p->controller);
        out[3] = 0x80808080u;
        break;
    default:
        response = DC_MAPLE_RESP_UNKNOWN_COMMAND;
        break;
    }
    out[0] = frame_word(response, sender, recipient, (uint8_t)payload);
    return payload + 1;
}

uint8_t dc_maple_crc(const uint32_t *words, size_t word_count) {
    uint8_t crc = 0;
    for (size_t i = 0; i < word_count; i++) {
        uint32_t w = words[i];
        crc ^= (uint8_t)w;
        crc ^= (uint8_t)(w >> 8);
        crc ^= (uint8_t)(w >> 16);
        crc ^= (uint8_t)(w >> 24);
    }
    return crc;
}
