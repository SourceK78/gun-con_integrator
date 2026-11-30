// ネイティブ USB 側のディスクリプタ。起動時のモードで切り替える。
//   USB_MODE_DEBUG_CDC: PC につないで状態表示・設定をする CDC
//   USB_MODE_GUNCON2:   PS2 の USB 端子につなぐ GunCon2
#include "guncon2_device.h"
#include "tusb.h"
#include "usb_mode.h"

usb_mode_t usb_mode = USB_MODE_DEBUG_CDC;

// pid.codes のテスト用 VID/PID
#define USB_VID 0x1209
#define USB_PID 0x0001
#define USB_PID_WEB 0x0002

static tusb_desc_device_t const desc_device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USB_VID,
    .idProduct = USB_PID,
    .bcdDevice = 0x0100,
    .iManufacturer = 1,
    .iProduct = 2,
    .iSerialNumber = 3,
    .bNumConfigurations = 1,
};

// Web 設定モード: NCM (USB LAN)。Windows のドライバのキャッシュと混ざらないよう PID を変える
static tusb_desc_device_t const desc_device_web = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0201,  // 2.01: BOS ディスクリプタ (Windows 用の Microsoft OS 2.0 ディスクリプタ) を持つ
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USB_VID,
    .idProduct = USB_PID_WEB,
    .bcdDevice = 0x0100,
    .iManufacturer = 1,
    .iProduct = 2,
    .iSerialNumber = 3,
    .bNumConfigurations = 1,
};

uint8_t const *tud_descriptor_device_cb(void) {
    if (usb_mode == USB_MODE_GUNCON2)
        return guncon2_desc_device;
    if (usb_mode == USB_MODE_WEBCONFIG)
        return (uint8_t const *)&desc_device_web;
    return (uint8_t const *)&desc_device;
}

enum { ITF_NUM_CDC = 0, ITF_NUM_CDC_DATA, ITF_NUM_TOTAL };

#define EPNUM_CDC_NOTIF 0x81
#define EPNUM_CDC_OUT   0x02
#define EPNUM_CDC_IN    0x82
#define CONFIG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN)

static uint8_t const desc_config[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN, 0x00, 100),
    TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, 4, EPNUM_CDC_NOTIF, 8, EPNUM_CDC_OUT, EPNUM_CDC_IN, 64),
};

#define STRID_NET_ITF 5
#define STRID_MAC     6
#define WEB_CONFIG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_NCM_DESC_LEN)

static uint8_t const desc_config_web[] = {
    TUD_CONFIG_DESCRIPTOR(1, 2, 0, WEB_CONFIG_TOTAL_LEN, 0x00, 100),
    TUD_CDC_NCM_DESCRIPTOR(0, STRID_NET_ITF, STRID_MAC, 0x81, 64, 0x02, 0x82, CFG_TUD_NET_ENDPOINT_SIZE,
                           CFG_TUD_NET_MTU),
};

uint8_t const *tud_descriptor_configuration_cb(uint8_t index) {
    (void)index;
    if (usb_mode == USB_MODE_GUNCON2)
        return guncon2_desc_config;
    if (usb_mode == USB_MODE_WEBCONFIG)
        return desc_config_web;
    return desc_config;
}

// ---- Windows 用: NCM に標準ドライバ (WINNCM) を割り当ててもらう -------------------------
// Microsoft OS 2.0 ディスクリプタがないと、Windows は NCM を自動では認識しない (Linux / macOS は不要)。
// TinyUSB の net_lwip_webserver サンプルと同じ内容。Web 設定モードのときだけ返す
#define BOS_TOTAL_LEN     (TUD_BOS_DESC_LEN + TUD_BOS_MICROSOFT_OS_DESC_LEN)
#define MS_OS_20_DESC_LEN 0xB2
#define MS_OS_20_VENDOR_CODE 1

static uint8_t const desc_bos[] = {
    TUD_BOS_DESCRIPTOR(BOS_TOTAL_LEN, 1),
    TUD_BOS_MS_OS_20_DESCRIPTOR(MS_OS_20_DESC_LEN, MS_OS_20_VENDOR_CODE),
};

uint8_t const *tud_descriptor_bos_cb(void) {
    return usb_mode == USB_MODE_WEBCONFIG ? desc_bos : NULL;
}

static uint8_t const desc_ms_os_20[] = {
    // セットヘッダー: 長さ, 種類, Windows バージョン, 全体の長さ
    U16_TO_U8S_LE(0x000A), U16_TO_U8S_LE(MS_OS_20_SET_HEADER_DESCRIPTOR), U32_TO_U8S_LE(0x06030000),
    U16_TO_U8S_LE(MS_OS_20_DESC_LEN),
    // コンフィギュレーションのサブセット
    U16_TO_U8S_LE(0x0008), U16_TO_U8S_LE(MS_OS_20_SUBSET_HEADER_CONFIGURATION), 0, 0,
    U16_TO_U8S_LE(MS_OS_20_DESC_LEN - 0x0A),
    // ファンクションのサブセット (NCM はインターフェース 0 から)
    U16_TO_U8S_LE(0x0008), U16_TO_U8S_LE(MS_OS_20_SUBSET_HEADER_FUNCTION), 0, 0,
    U16_TO_U8S_LE(MS_OS_20_DESC_LEN - 0x0A - 0x08),
    // 互換 ID "WINNCM"
    U16_TO_U8S_LE(0x0014), U16_TO_U8S_LE(MS_OS_20_FEATURE_COMPATBLE_ID), 'W', 'I', 'N', 'N', 'C', 'M', 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    // レジストリ項目 "DeviceInterfaceGUIDs"
    U16_TO_U8S_LE(MS_OS_20_DESC_LEN - 0x0A - 0x08 - 0x08 - 0x14), U16_TO_U8S_LE(MS_OS_20_FEATURE_REG_PROPERTY),
    U16_TO_U8S_LE(0x0007), U16_TO_U8S_LE(0x002A),
    'D', 0x00, 'e', 0x00, 'v', 0x00, 'i', 0x00, 'c', 0x00, 'e', 0x00, 'I', 0x00, 'n', 0x00, 't', 0x00, 'e', 0x00,
    'r', 0x00, 'f', 0x00, 'a', 0x00, 'c', 0x00, 'e', 0x00, 'G', 0x00, 'U', 0x00, 'I', 0x00, 'D', 0x00, 's', 0x00,
    0x00, 0x00,
    U16_TO_U8S_LE(0x0050),
    '{', 0x00, 'E', 0x00, 'A', 0x00, 'A', 0x00, '0', 0x00, 'A', 0x00, 'A', 0x00, '0', 0x00, '5', 0x00, '-', 0x00, '7', 0x00, 'D', 0x00, '4', 0x00, '0', 0x00, '-', 0x00, '4', 0x00, '1', 0x00, 'F', 0x00, '8', 0x00, '-', 0x00, '9', 0x00, '1', 0x00, '7', 0x00, 'B', 0x00, '-', 0x00, 'F', 0x00, '6', 0x00, 'F', 0x00, '4', 0x00, '9', 0x00, 'C', 0x00, '9', 0x00, '1', 0x00, '3', 0x00, '4', 0x00, '4', 0x00, '9', 0x00, '}', 0x00, 0x00, 0x00, 0x00, 0x00,
};

TU_VERIFY_STATIC(sizeof(desc_ms_os_20) == MS_OS_20_DESC_LEN, "Incorrect size");

// Windows が Microsoft OS 2.0 ディスクリプタを取りに来る (ベンダー要求 bRequest = 1, wIndex = 7)
bool tud_vendor_control_xfer_cb(uint8_t rhport, uint8_t stage, tusb_control_request_t const *request) {
    if (stage != CONTROL_STAGE_SETUP)
        return true;
    if (usb_mode == USB_MODE_WEBCONFIG && request->bmRequestType_bit.type == TUSB_REQ_TYPE_VENDOR &&
        request->bRequest == MS_OS_20_VENDOR_CODE && request->wIndex == 7)
        return tud_control_xfer(rhport, request, (void *)(uintptr_t)desc_ms_os_20, sizeof(desc_ms_os_20));
    return false;
}

static char const *string_desc[] = {
    NULL,  // 0: 言語 ID
    "Gun-Con Integrator",
    "GunCon3 Bridge (debug CDC)",
    "0001",
    "GunCon3 Debug",
    "Gun-Con Integrator Network",
};

uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
    (void)langid;
    static uint16_t buf[32];
    uint8_t n;
    if (usb_mode == USB_MODE_GUNCON2)
        return NULL;  // 本物の GunCon2 は文字列ディスクリプタを持たない
    if (index == 0) {
        buf[1] = 0x0409;
        n = 1;
    } else if (usb_mode == USB_MODE_WEBCONFIG && index == STRID_MAC) {
        // NCM はホスト側 MAC アドレスを 12 桁の 16 進文字列で渡す
        static const char hex[] = "0123456789ABCDEF";
        for (n = 0; n < 12; n++)
            buf[1 + n] = hex[(tud_network_mac_address[n / 2] >> ((n % 2) ? 0 : 4)) & 0xF];
    } else {
        if (index >= TU_ARRAY_SIZE(string_desc))
            return NULL;
        char const *s = string_desc[index];
        if (usb_mode == USB_MODE_WEBCONFIG && index == 2)
            s = "GunCon3 Bridge (web config)";
        n = (uint8_t)strlen(s);
        if (n > 31)
            n = 31;
        for (uint8_t i = 0; i < n; i++)
            buf[1 + i] = s[i];
    }
    buf[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2 * n + 2));
    return buf;
}
