// 状態表示 LED の色を決める。ハードウェア非依存。
//
//   GunCon3 未接続             赤 ゆっくり点滅
//   接続中・照準が画面内       緑 点灯
//   接続中・画面外/トラッキング喪失  黄 点灯
//   キャリブレーション中       青 速い点滅 (点を取るたびに一瞬白)
//   キャリブレーション完了     緑 3 回点滅
//   キャリブレーション失敗     赤 3 回点滅 (そのまま最初からやり直し)
//   トリガーを引いた           一瞬白
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t r, g, b;
} rgb_t;

typedef enum {
    LED_EV_NONE,
    LED_EV_TRIGGER,
    LED_EV_CAL_POINT,
    LED_EV_CAL_DONE,
    LED_EV_CAL_FAILED,
} led_event_t;

#define LED_TRIGGER_MS 60
#define LED_POINT_MS   120
#define LED_BLINK3_MS  900  // 150ms 点灯 / 150ms 消灯 x 3

typedef struct {
    led_event_t ev;
    uint32_t ev_ms;
} led_status_t;

void led_status_init(led_status_t *s);

// 一時的な表示を始める。表示中のものより優先度が低いイベントは無視する
// (優先度: 完了/失敗 > 点を取った > トリガー)
void led_status_event(led_status_t *s, led_event_t ev, uint32_t now_ms);

rgb_t led_status_color(led_status_t *s, bool connected, bool aim_valid, bool calibrating, uint32_t now_ms);
