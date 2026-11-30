#include <string.h>

#include "pc_hid.h"
#include "pc_mode.h"
#include "tusb.h"

#define USB_VID 0x1209
#define USB_PID 0x0007
#define USB_PID_WEB 0x0004

static tusb_desc_device_t const desc_device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = 0,
    .bDeviceSubClass = 0,
    .bDeviceProtocol = 0,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USB_VID,
    .idProduct = USB_PID,
    .bcdDevice = 0x0100,
    .iManufacturer = 1,
    .iProduct = 2,
    .iSerialNumber = 3,
    .bNumConfigurations = 1,
};

static tusb_desc_device_t const desc_device_web = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0201,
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
    return (uint8_t const *)(pc_web_mode ? &desc_device_web : &desc_device);
}

// Absolute mouse: one button and unsigned 16-bit absolute X/Y axes.
static uint8_t const desc_hid_mouse[] = {
    0x05, 0x01,       // Usage Page (Generic Desktop)
    0x09, 0x02,       // Usage (Mouse)
    0xA1, 0x01,       // Collection (Application)
    0x09, 0x01,       //   Usage (Pointer)
    0xA1, 0x00,       //   Collection (Physical)
    0x05, 0x09,       //     Usage Page (Button)
    0x19, 0x01,       //     Usage Minimum (Button 1)
    0x29, 0x01,       //     Usage Maximum (Button 1)
    0x15, 0x00,       //     Logical Minimum (0)
    0x25, 0x01,       //     Logical Maximum (1)
    0x95, 0x01,       //     Report Count (1)
    0x75, 0x01,       //     Report Size (1)
    0x81, 0x02,       //     Input (Data, Variable, Absolute)
    0x95, 0x01,       //     Report Count (1)
    0x75, 0x07,       //     Report Size (7)
    0x81, 0x03,       //     Input (Constant, Variable, Absolute)
    0x05, 0x01,       //     Usage Page (Generic Desktop)
    0x09, 0x30,       //     Usage (X)
    0x09, 0x31,       //     Usage (Y)
    0x16, 0x00, 0x00, //     Logical Minimum (0)
    0x26, 0xFF, 0x7F, //     Logical Maximum (32767)
    0x75, 0x10,       //     Report Size (16)
    0x95, 0x02,       //     Report Count (2)
    0x81, 0x02,       //     Input (Data, Variable, Absolute)
    0xC0,             //   End Collection
    0xC0,             // End Collection
};

// Generic gamepad: eight buttons and signed 8-bit left/right sticks.
static uint8_t const desc_hid_gamepad[] = {
    0x05, 0x01,       // Usage Page (Generic Desktop)
    0x09, 0x05,       // Usage (Game Pad)
    0xA1, 0x01,       // Collection (Application)
    0x05, 0x09,       //   Usage Page (Button)
    0x19, 0x01,       //   Usage Minimum (Button 1)
    0x29, 0x08,       //   Usage Maximum (Button 8)
    0x15, 0x00,       //   Logical Minimum (0)
    0x25, 0x01,       //   Logical Maximum (1)
    0x75, 0x01,       //   Report Size (1)
    0x95, 0x08,       //   Report Count (8)
    0x81, 0x02,       //   Input (Data, Variable, Absolute)
    0x05, 0x01,       //   Usage Page (Generic Desktop)
    0x09, 0x30,       //   Usage (X: left X)
    0x09, 0x31,       //   Usage (Y: left Y)
    0x09, 0x33,       //   Usage (Rx: right X)
    0x09, 0x34,       //   Usage (Ry: right Y)
    0x15, 0x81,       //   Logical Minimum (-127)
    0x25, 0x7F,       //   Logical Maximum (127)
    0x75, 0x08,       //   Report Size (8)
    0x95, 0x04,       //   Report Count (4)
    0x81, 0x02,       //   Input (Data, Variable, Absolute)
    0xC0,             // End Collection
};

// NKRO keyboard: eight modifiers plus one bit for each usage 0x04..0x73.
static uint8_t const desc_hid_keyboard[] = {
    0x05, 0x01, // Usage Page (Generic Desktop)
    0x09, 0x06, // Usage (Keyboard)
    0xA1, 0x01, // Collection (Application)
    0x05, 0x07, //   Usage Page (Keyboard)
    0x19, 0xE0, //   Usage Minimum (Left Control)
    0x29, 0xE7, //   Usage Maximum (Right GUI)
    0x15, 0x00, //   Logical Minimum (0)
    0x25, 0x01, //   Logical Maximum (1)
    0x75, 0x01, //   Report Size (1)
    0x95, 0x08, //   Report Count (8)
    0x81, 0x02, //   Input (Data, Variable, Absolute)
    0x19, PC_NKRO_USAGE_MIN,
    0x29, PC_NKRO_USAGE_MAX,
    0x75, 0x01,
    0x95, (PC_NKRO_USAGE_MAX - PC_NKRO_USAGE_MIN + 1),
    0x81, 0x02,
    0xC0,
};

enum { ITF_NUM_MOUSE = 0, ITF_NUM_GAMEPAD, ITF_NUM_KEYBOARD, ITF_NUM_TOTAL };

#define CONFIG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + 3 * TUD_HID_DESC_LEN)

static uint8_t const desc_config[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN, 0x00, 100),
    TUD_HID_DESCRIPTOR(ITF_NUM_MOUSE, 4, HID_ITF_PROTOCOL_NONE, sizeof(desc_hid_mouse), 0x81, 16, 1),
    TUD_HID_DESCRIPTOR(ITF_NUM_GAMEPAD, 5, HID_ITF_PROTOCOL_NONE, sizeof(desc_hid_gamepad), 0x82, 16, 1),
    TUD_HID_DESCRIPTOR(ITF_NUM_KEYBOARD, 6, HID_ITF_PROTOCOL_NONE, sizeof(desc_hid_keyboard), 0x83, 16, 1),
};

#define STRID_NET_ITF 7
#define STRID_MAC     8
#define WEB_CONFIG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_NCM_DESC_LEN)

static uint8_t const desc_config_web[] = {
    TUD_CONFIG_DESCRIPTOR(1, 2, 0, WEB_CONFIG_TOTAL_LEN, 0x00, 100),
    TUD_CDC_NCM_DESCRIPTOR(0, STRID_NET_ITF, STRID_MAC, 0x81, 64, 0x02, 0x82,
                           CFG_TUD_NET_ENDPOINT_SIZE, CFG_TUD_NET_MTU),
};

uint8_t const *tud_descriptor_configuration_cb(uint8_t index) {
    (void)index;
    return pc_web_mode ? desc_config_web : desc_config;
}

uint8_t const *tud_hid_descriptor_report_cb(uint8_t instance) {
    if (instance == PC_HID_ITF_MOUSE) return desc_hid_mouse;
    if (instance == PC_HID_ITF_GAMEPAD) return desc_hid_gamepad;
    return desc_hid_keyboard;
}

static char const *string_desc[] = {
    NULL,
    "Gun-Con Integrator",
    "GunCon3 PC Light Gun",
    "0001",
    "Absolute Mouse",
    "Generic Gamepad",
    "NKRO Keyboard",
    "GunCon3 PC Configuration Network",
};

extern uint8_t tud_network_mac_address[6];

uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
    (void)langid;
    static uint16_t buf[32];
    uint8_t n;
    if (index == 0) {
        buf[1] = 0x0409;
        n = 1;
    } else if (pc_web_mode && index == STRID_MAC) {
        static char const hex[] = "0123456789ABCDEF";
        for (n = 0; n < 12; n++)
            buf[1 + n] = hex[(tud_network_mac_address[n / 2] >> ((n % 2) ? 0 : 4)) & 0xF];
    } else {
        if (index >= TU_ARRAY_SIZE(string_desc))
            return NULL;
        char const *s = string_desc[index];
        if (pc_web_mode && index == 2)
            s = "GunCon3 PC Web Configuration";
        n = (uint8_t)strlen(s);
        if (n > 31)
            n = 31;
        for (uint8_t i = 0; i < n; i++)
            buf[1 + i] = s[i];
    }
    buf[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2 * n + 2));
    return buf;
}

// Windows needs a Microsoft OS 2.0 descriptor to bind its standard NCM driver.
#define BOS_TOTAL_LEN       (TUD_BOS_DESC_LEN + TUD_BOS_MICROSOFT_OS_DESC_LEN)
#define MS_OS_20_DESC_LEN   0xB2
#define MS_OS_VENDOR_CODE   1

static uint8_t const desc_bos[] = {
    TUD_BOS_DESCRIPTOR(BOS_TOTAL_LEN, 1),
    TUD_BOS_MS_OS_20_DESCRIPTOR(MS_OS_20_DESC_LEN, MS_OS_VENDOR_CODE),
};

uint8_t const *tud_descriptor_bos_cb(void) {
    return pc_web_mode ? desc_bos : NULL;
}

static uint8_t const desc_ms_os_20[] = {
    U16_TO_U8S_LE(0x000A), U16_TO_U8S_LE(MS_OS_20_SET_HEADER_DESCRIPTOR), U32_TO_U8S_LE(0x06030000),
    U16_TO_U8S_LE(MS_OS_20_DESC_LEN),
    U16_TO_U8S_LE(0x0008), U16_TO_U8S_LE(MS_OS_20_SUBSET_HEADER_CONFIGURATION), 0, 0,
    U16_TO_U8S_LE(MS_OS_20_DESC_LEN - 0x0A),
    U16_TO_U8S_LE(0x0008), U16_TO_U8S_LE(MS_OS_20_SUBSET_HEADER_FUNCTION), 0, 0,
    U16_TO_U8S_LE(MS_OS_20_DESC_LEN - 0x0A - 0x08),
    U16_TO_U8S_LE(0x0014), U16_TO_U8S_LE(MS_OS_20_FEATURE_COMPATBLE_ID),
    'W', 'I', 'N', 'N', 'C', 'M', 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    U16_TO_U8S_LE(MS_OS_20_DESC_LEN - 0x0A - 0x08 - 0x08 - 0x14),
    U16_TO_U8S_LE(MS_OS_20_FEATURE_REG_PROPERTY),
    U16_TO_U8S_LE(0x0007), U16_TO_U8S_LE(0x002A),
    'D', 0x00, 'e', 0x00, 'v', 0x00, 'i', 0x00, 'c', 0x00, 'e', 0x00,
    'I', 0x00, 'n', 0x00, 't', 0x00, 'e', 0x00, 'r', 0x00, 'f', 0x00,
    'a', 0x00, 'c', 0x00, 'e', 0x00, 'G', 0x00, 'U', 0x00, 'I', 0x00,
    'D', 0x00, 's', 0x00, 0x00, 0x00,
    U16_TO_U8S_LE(0x0050),
    '{', 0x00, 'E', 0x00, 'A', 0x00, 'A', 0x00, '0', 0x00, 'A', 0x00,
    'A', 0x00, '0', 0x00, '5', 0x00, '-', 0x00, '7', 0x00, 'D', 0x00,
    '4', 0x00, '0', 0x00, '-', 0x00, '4', 0x00, '1', 0x00, 'F', 0x00,
    '8', 0x00, '-', 0x00, '9', 0x00, '1', 0x00, '7', 0x00, 'B', 0x00,
    '-', 0x00, 'F', 0x00, '6', 0x00, 'F', 0x00, '4', 0x00, '9', 0x00,
    'C', 0x00, '9', 0x00, '1', 0x00, '3', 0x00, '4', 0x00, '4', 0x00,
    '9', 0x00, '}', 0x00, 0x00, 0x00, 0x00, 0x00,
};

TU_VERIFY_STATIC(sizeof(desc_ms_os_20) == MS_OS_20_DESC_LEN, "Incorrect MS OS descriptor size");

bool tud_vendor_control_xfer_cb(uint8_t rhport, uint8_t stage, tusb_control_request_t const *request) {
    if (stage != CONTROL_STAGE_SETUP)
        return true;
    if (pc_web_mode && request->bmRequestType_bit.type == TUSB_REQ_TYPE_VENDOR &&
        request->bRequest == MS_OS_VENDOR_CODE && request->wIndex == 7)
        return tud_control_xfer(rhport, request, (void *)(uintptr_t)desc_ms_os_20, sizeof(desc_ms_os_20));
    return false;
}

uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t report_type,
                               uint8_t *buffer, uint16_t reqlen) {
    (void)instance;
    (void)report_id;
    (void)report_type;
    (void)buffer;
    (void)reqlen;
    return 0;
}

void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t report_type,
                           uint8_t const *buffer, uint16_t bufsize) {
    (void)instance;
    (void)report_id;
    (void)report_type;
    (void)buffer;
    (void)bufsize;
}
