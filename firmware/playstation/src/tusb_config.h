#pragma once

// rhport 0: RP2040 ネイティブ USB (デバイス: デバッグ用 CDC、GunCon2、Web 設定用 NCM のどれか)
// rhport 1: Pico-PIO-USB (ホスト: GunCon3 を読む)
#define BOARD_TUD_RHPORT 0
#define BOARD_TUH_RHPORT 1

#define CFG_TUSB_OS    OPT_OS_PICO
// TinyUSB のログはアサート失敗など (レベル 1) だけを xlog に流す。
// 列挙の詳細を見たいときは CFG_TUH_LOG_LEVEL を 1 にする (転送ごとにも出て多い)
#undef CFG_TUSB_DEBUG  // SDK がコマンドラインで 0 を定義している
#define CFG_TUSB_DEBUG        1
#define CFG_TUH_LOG_LEVEL     2
#define CFG_TUD_LOG_LEVEL     3
#define CFG_TUSB_DEBUG_PRINTF xlog_printf

#define CFG_TUD_ENABLED       1
#define CFG_TUD_MAX_SPEED     OPT_MODE_FULL_SPEED
// GunCon2 のデバイスディスクリプタに合わせて 8 (CDC モードも同じ値で動く)
#define CFG_TUD_ENDPOINT0_SIZE 8

#define CFG_TUD_CDC            1
#define CFG_TUD_CDC_RX_BUFSIZE 64
#define CFG_TUD_CDC_TX_BUFSIZE 1024
#define CFG_TUD_CDC_EP_BUFSIZE 64

// Web 設定モードでは NCM (USB 接続の LAN) として見せる。通常モードのディスクリプタには出てこない
#define CFG_TUD_NCM                 1
#define CFG_TUD_NCM_IN_NTB_MAX_SIZE  (2 * 1460 + 100)
#define CFG_TUD_NCM_OUT_NTB_MAX_SIZE (2 * 1460 + 100)
#define CFG_TUD_NCM_IN_NTB_N         1
#define CFG_TUD_NCM_OUT_NTB_N        1

#define CFG_TUH_ENABLED     1
#define CFG_TUH_RPI_PIO_USB 1
#define CFG_TUH_MAX_SPEED   OPT_MODE_FULL_SPEED

#define CFG_TUH_ENUMERATION_BUFSIZE 256
// GunCon3 は最初の 8 バイトのデバイスディスクリプタで bDeviceClass = 09h (ハブ) を返す (実機で確認)。
// ハブ用のアドレス枠がないと TinyUSB がアドレスを割り当てられないので 1 にしておく
#define CFG_TUH_HUB        1
#define CFG_TUH_DEVICE_MAX 1
#define CFG_TUH_ENDPOINT_MAX 4
