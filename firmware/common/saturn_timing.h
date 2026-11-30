// Sega Saturn Virtua Gun の外部ラッチ用タイミング変換。
// ハードウェア非依存にして、ホスト側テストからも確認できるようにする。
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t line;       // VSYNC から数えた対象走査線
    uint32_t delay_ns;   // 走査線先頭の CSYNC 立ち下がりからの遅延
    bool pal;
} saturn_timing_t;

// GunCon3 の射影変換後の u/v (0..1) を15kHz映像上の時刻へ変換する。
// field_us は実測フィールド周期。0または測定前ならNTSCとして扱う。
// 画面外、NaN、無効な照準は false。
bool saturn_timing_map(bool aim_valid, float u, float v, uint32_t field_us, saturn_timing_t *out);
