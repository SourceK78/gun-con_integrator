// GunCon3 を読む TinyUSB ホストクラスドライバ。
// コールバックは tuh_task() を回すコア (core1) で動き、結果は guncon3_host_get() で
// どちらのコアからでも取り出せる。
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "guncon3_proto.h"

typedef struct {
    bool connected;
    uint32_t seq;       // 正常なパケットを受け取るたびに増える
    uint32_t errors;    // チェックサム不一致・長さ異常・転送失敗
    uint32_t last_us;   // 最後に正常なパケットを受け取った時刻
    guncon3_state_t state;
} guncon3_snapshot_t;

// tuh_init() やもう一方のコアの起動より前に呼ぶ
void guncon3_host_init(void);
// tuh_task() と同じコアのループから呼ぶ (応答が途絶えたときの鍵の書き直し)
void guncon3_host_task(void);
void guncon3_host_get(guncon3_snapshot_t *out);
