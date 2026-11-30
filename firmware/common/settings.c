#include "settings.h"

#include <string.h>

#include "hardware/flash.h"
#include "pico/flash.h"

#define SETTINGS_MAGIC   0x31494347u  // "GCI1"
#define SETTINGS_VERSION 2
#define SETTINGS_OFFSET  (PICO_FLASH_SIZE_BYTES - FLASH_SECTOR_SIZE)

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    float aim[9];
    uint8_t calibrated;
    uint8_t video;
    uint8_t psx_gun;           // 以前は予約 (0)。0 = GunCon のままなので互換
    uint8_t pulse_active_low;  // 以前は予約 (0)
    int16_t psx_adj[4];
    uint32_t crc;
} stored_t;

// バージョン 1 (PS1 座標範囲の微調整がない) も読めるようにしておく
typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    float aim[9];
    uint8_t calibrated;
    uint8_t video;
    uint8_t reserved[2];
    uint32_t crc;
} stored_v1_t;

_Static_assert(sizeof(stored_t) <= FLASH_PAGE_SIZE, "settings must fit in one page");

static uint32_t crc32(const void *data, size_t len) {
    const uint8_t *p = data;
    uint32_t crc = 0xFFFFFFFFu;
    while (len--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++)
            crc = (crc >> 1) ^ (0xEDB88320u & -(crc & 1));
    }
    return ~crc;
}

void settings_default(settings_t *s) {
    // キャリブレーション前の既定値: 24 インチ画面から 1m、エミッタを画面の上に置いたときの実測。
    // GunCon3 の Y は上が大きいので、上端 (-2520) を v = 0、下端 (-9680) を v = 1 にする
    aim_map_linear(&s->aim, -7560, -2520, 7490, -9680);
    s->calibrated = false;
    s->video = VIDEO_NTSC;
    for (int i = 0; i < 4; i++)
        s->psx_adj[i] = 0;
    s->psx_gun = PSX_GUN_GUNCON;
    s->pulse_active_low = true;
}

bool settings_load(settings_t *s) {
    settings_default(s);
    const stored_t *st = (const stored_t *)(XIP_BASE + SETTINGS_OFFSET);
    if (st->magic != SETTINGS_MAGIC)
        return false;
    if (st->version == 1) {
        const stored_v1_t *v1 = (const stored_v1_t *)st;
        if (v1->size != sizeof(stored_v1_t) || v1->crc != crc32(v1, offsetof(stored_v1_t, crc)))
            return false;
        memcpy(s->aim.h, v1->aim, sizeof(v1->aim));
        s->calibrated = v1->calibrated;
        s->video = v1->video == VIDEO_PAL ? VIDEO_PAL : VIDEO_NTSC;
        return true;
    }
    if (st->version != SETTINGS_VERSION || st->size != sizeof(stored_t) ||
        st->crc != crc32(st, offsetof(stored_t, crc)))
        return false;
    memcpy(s->aim.h, st->aim, sizeof(st->aim));
    s->calibrated = st->calibrated;
    s->video = st->video == VIDEO_PAL ? VIDEO_PAL : VIDEO_NTSC;
    memcpy(s->psx_adj, st->psx_adj, sizeof(s->psx_adj));
    s->psx_gun = st->psx_gun == PSX_GUN_HYPERBLASTER ? PSX_GUN_HYPERBLASTER : PSX_GUN_GUNCON;
    // IRQ10 は本体側プルアップを使うオープンドレイン (active-low) 固定。
    // 旧ファームウェアの極性設定は読み捨てる。
    s->pulse_active_low = true;
    return true;
}

static void write_page(void *param) {
    flash_range_erase(SETTINGS_OFFSET, FLASH_SECTOR_SIZE);
    flash_range_program(SETTINGS_OFFSET, param, FLASH_PAGE_SIZE);
}

bool settings_save(const settings_t *s) {
    static uint8_t page[FLASH_PAGE_SIZE];
    stored_t st = {
        .magic = SETTINGS_MAGIC,
        .version = SETTINGS_VERSION,
        .size = sizeof(stored_t),
        .calibrated = s->calibrated,
        .video = (uint8_t)s->video,
        .psx_gun = (uint8_t)s->psx_gun,
        .pulse_active_low = s->pulse_active_low,
    };
    memcpy(st.aim, s->aim.h, sizeof(st.aim));
    memcpy(st.psx_adj, s->psx_adj, sizeof(st.psx_adj));
    st.crc = crc32(&st, offsetof(stored_t, crc));
    memset(page, 0xFF, sizeof(page));
    memcpy(page, &st, sizeof(st));
    return flash_safe_execute(write_page, page, 100) == PICO_OK;
}
