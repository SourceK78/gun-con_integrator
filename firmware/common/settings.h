// フラッシュ最終セクタに保存する設定 (キャリブレーション結果など)
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aim_map.h"

typedef enum { VIDEO_NTSC = 0, VIDEO_PAL = 1 } video_mode_t;
typedef enum { PSX_GUN_GUNCON = 0, PSX_GUN_HYPERBLASTER = 1 } psx_gun_t;

typedef struct {
    aim_map_t aim;
    bool calibrated;
    video_mode_t video;
    // PS1 に送る座標範囲の微調整 (PS1 GunCon の座標単位)。左端・右端・上端・下端の順。
    // HDMI コンバーターなどで表示範囲が資料の値とずれるときに合わせる
    int16_t psx_adj[4];
    // PS1 端子で応答するガンの種類。pulse_active_low は保存形式との互換用で常に true
    // (IRQ10 は待機 Hi-Z、割り込み Low のオープンドレイン固定)
    psx_gun_t psx_gun;
    bool pulse_active_low;
} settings_t;

void settings_default(settings_t *s);

// 保存されていなければ (または壊れていれば) 既定値を入れて false
bool settings_load(settings_t *s);

// もう一方のコアは flash_safe_execute_core_init() を呼んでおくこと。
// 書き込み中 (数十 ms) は両コアとも止まる。
bool settings_save(const settings_t *s);
