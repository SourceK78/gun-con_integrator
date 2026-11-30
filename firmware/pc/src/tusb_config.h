#pragma once

// rhport 0: RP2350 native USB device (PC)
// rhport 1: Pico-PIO-USB host (GunCon3 on the onboard USB-A connector)
#define BOARD_TUD_RHPORT 0
#define BOARD_TUH_RHPORT 1

#define CFG_TUSB_OS OPT_OS_PICO
#undef CFG_TUSB_DEBUG
#define CFG_TUSB_DEBUG        1
#define CFG_TUH_LOG_LEVEL     1
#define CFG_TUD_LOG_LEVEL     1
#define CFG_TUSB_DEBUG_PRINTF xlog_printf

#define CFG_TUD_ENABLED        1
#define CFG_TUD_MAX_SPEED      OPT_MODE_FULL_SPEED
#define CFG_TUD_ENDPOINT0_SIZE 64
#define CFG_TUD_HID            3
#define CFG_TUD_HID_EP_BUFSIZE 16

// Web-config mode exposes NCM instead of the HID interfaces.
#define CFG_TUD_NCM                  1
#define CFG_TUD_NCM_IN_NTB_MAX_SIZE  (2 * 1460 + 100)
#define CFG_TUD_NCM_OUT_NTB_MAX_SIZE (2 * 1460 + 100)
#define CFG_TUD_NCM_IN_NTB_N         1
#define CFG_TUD_NCM_OUT_NTB_N        1

#define CFG_TUH_ENABLED      1
#define CFG_TUH_RPI_PIO_USB  1
#define CFG_TUH_MAX_SPEED    OPT_MODE_FULL_SPEED
#define CFG_TUH_ENUMERATION_BUFSIZE 256
#define CFG_TUH_HUB          1
#define CFG_TUH_DEVICE_MAX   1
#define CFG_TUH_ENDPOINT_MAX 4
