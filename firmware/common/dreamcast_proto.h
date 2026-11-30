// Dreamcast Maple Bus の最小ライトガン周辺機器プロトコル。
// 転送層 (PIO/DMA) に依存せず、受信ワードから応答ワードを組み立てる。
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DC_MAPLE_MAX_WORDS 49

enum {
    DC_MAPLE_CMD_DEVICE_REQUEST = 0x01,
    DC_MAPLE_CMD_ALL_STATUS_REQUEST = 0x02,
    DC_MAPLE_CMD_RESET = 0x03,
    DC_MAPLE_CMD_SHUTDOWN = 0x04,
    DC_MAPLE_RESP_DEVICE_STATUS = 0x05,
    DC_MAPLE_RESP_ALL_STATUS = 0x06,
    DC_MAPLE_RESP_ACK = 0x07,
    DC_MAPLE_RESP_DATA_TRANSFER = 0x08,
    DC_MAPLE_CMD_GET_CONDITION = 0x09,
    DC_MAPLE_RESP_UNKNOWN_COMMAND = 0xFD,
    DC_MAPLE_RESP_FUNCTION_UNSUPPORTED = 0xFE,
};

#define DC_MAPLE_FN_CONTROLLER 0x00000001u
#define DC_MAPLE_FN_LIGHT_GUN  0x00000080u

typedef struct {
    bool trigger;
    bool a;
    bool b;
    bool start;
    bool up;
    bool down;
    bool left;
    bool right;
} dc_controller_state_t;

typedef struct {
    bool connected;
    dc_controller_state_t controller;
} dc_proto_t;

void dc_proto_init(dc_proto_t *p);
void dc_proto_set_controller(dc_proto_t *p, const dc_controller_state_t *state);

// req/out は CRC を含まない Maple ワード列。戻り値は応答ワード数、0 は無応答。
size_t dc_proto_handle(dc_proto_t *p, const uint32_t *req, size_t req_words,
                       uint32_t *out, size_t out_capacity);

// Maple CRC はフレームとペイロード全バイトの XOR。
uint8_t dc_maple_crc(const uint32_t *words, size_t word_count);

