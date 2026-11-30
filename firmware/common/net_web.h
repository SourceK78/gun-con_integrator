// Web 設定モード: USB NCM (USB LAN) + lwIP + 小さな HTTP サーバー。
// RP2040 が 192.168.7.1 になり、DHCP でホストに 192.168.7.2 を配る (ゲートウェイと DNS は配らない)。
//
//   GET  /             キャリブレーション画面 (tools/web/calibrate.html を埋め込んだもの)
//   GET  /api/stream   Server-Sent Events。GunCon3 のパケットごとに "@R x y btn u v" (最大 60 回/秒)
//   POST /api/cmd      本文の 1 行をシリアルの "#..." コマンドと同じように実行し、"@..." を返す
//
// すべて core0 のメインループ (net_web_task) で動く。
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void net_web_init(void);
void net_web_task(void);

// /api/stream を開いているブラウザの数
int net_web_clients(void);

// ---- main.c が実装する ----
// "#..." コマンドを実行して "@..." の応答を resp に書く (改行なし)
void web_api_cmd(const char *line, char *resp, size_t n);
// *seq 以降に新しいパケットがあれば "@R ..." を buf に書いて長さを返す (なければ 0)
size_t web_api_raw(uint32_t *seq, char *buf, size_t n);
