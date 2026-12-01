#include <string.h>

#include "tusb.h"

#define USB_VID 0x1209
#ifdef DC_USB_DIAGNOSTICS
#define USB_PID 0x0008
#define USB_DEBUG_NAME "Dreamcast Light Gun Debug"
#define USB_DEBUG_SERIAL "DREAMCAST01"
#else
#define USB_PID 0x0003
#define USB_DEBUG_NAME "Saturn Virtua Gun Debug"
#define USB_DEBUG_SERIAL "SATURN01"
#endif
#ifndef WEB_USB_PID
#define WEB_USB_PID 0x0005
#endif

extern bool console_web_mode;
extern uint8_t tud_network_mac_address[6];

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

static tusb_desc_device_t const desc_device_web = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0201,
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USB_VID,
    .idProduct = WEB_USB_PID,
    .bcdDevice = 0x0101, // Refresh Windows's cached Web configuration descriptor.
    .iManufacturer = 1,
    .iProduct = 2,
    .iSerialNumber = 3,
    .bNumConfigurations = 1,
};

uint8_t const *tud_descriptor_device_cb(void) {
    return (uint8_t const *)(console_web_mode ? &desc_device_web : &desc_device);
}

enum { ITF_NUM_CDC, ITF_NUM_CDC_DATA, ITF_NUM_TOTAL };

#define CONFIG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN)
static uint8_t const desc_config[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN, 0x00, 100),
    TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, 4, 0x81, 8, 0x02, 0x82, 64),
};

#define STRID_NET_ITF 5
#define STRID_MAC 6
#define WEB_CONFIG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_NCM_DESC_LEN)
static uint8_t const desc_config_web[] = {
    TUD_CONFIG_DESCRIPTOR(1, 2, 0, WEB_CONFIG_TOTAL_LEN, 0x00, 100),
    TUD_CDC_NCM_DESCRIPTOR(0, STRID_NET_ITF, STRID_MAC, 0x81, 64, 0x02, 0x82,
                           CFG_TUD_NET_ENDPOINT_SIZE, CFG_TUD_NET_MTU),
};

uint8_t const *tud_descriptor_configuration_cb(uint8_t index) {
    (void)index;
    return console_web_mode ? desc_config_web : desc_config;
}

static char const *const string_desc[] = {
    NULL,
    "Gun-Con Integrator",
    USB_DEBUG_NAME,
    USB_DEBUG_SERIAL,
    "Debug Serial",
    "Gun-Con Integrator Network",
};

uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
    (void)langid;
    static uint16_t buf[32];
    uint8_t count;
    if (index == 0) {
        buf[1] = 0x0409;
        count = 1;
    } else if (console_web_mode && index == STRID_MAC) {
        static char const hex[] = "0123456789ABCDEF";
        for (count = 0; count < 12; count++)
            buf[1 + count] = hex[(tud_network_mac_address[count / 2] >> ((count % 2) ? 0 : 4)) & 0xF];
    } else {
        if (index >= TU_ARRAY_SIZE(string_desc))
            return NULL;
        char const *s = string_desc[index];
        if (console_web_mode && index == 2)
            s = "GunCon3 Console Web Configuration";
        size_t n = strlen(s);
        if (n > 31)
            n = 31;
        count = (uint8_t)n;
        for (uint8_t i = 0; i < count; ++i)
            buf[1 + i] = s[i];
    }
    buf[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2 * count + 2));
    return buf;
}

#define BOS_TOTAL_LEN (TUD_BOS_DESC_LEN + TUD_BOS_MICROSOFT_OS_DESC_LEN)
#define MS_OS_20_DESC_LEN 0xB2
#define MS_OS_VENDOR_CODE 1
static uint8_t const desc_bos[] = {
    TUD_BOS_DESCRIPTOR(BOS_TOTAL_LEN, 1),
    TUD_BOS_MS_OS_20_DESCRIPTOR(MS_OS_20_DESC_LEN, MS_OS_VENDOR_CODE),
};
uint8_t const *tud_descriptor_bos_cb(void) { return console_web_mode ? desc_bos : NULL; }

static uint8_t const desc_ms_os_20[] = {
    U16_TO_U8S_LE(0x000A), U16_TO_U8S_LE(MS_OS_20_SET_HEADER_DESCRIPTOR), U32_TO_U8S_LE(0x06030000), U16_TO_U8S_LE(MS_OS_20_DESC_LEN),
    U16_TO_U8S_LE(0x0008), U16_TO_U8S_LE(MS_OS_20_SUBSET_HEADER_CONFIGURATION), 0, 0, U16_TO_U8S_LE(MS_OS_20_DESC_LEN - 0x0A),
    U16_TO_U8S_LE(0x0008), U16_TO_U8S_LE(MS_OS_20_SUBSET_HEADER_FUNCTION), 0, 0, U16_TO_U8S_LE(MS_OS_20_DESC_LEN - 0x12),
    U16_TO_U8S_LE(0x0014), U16_TO_U8S_LE(MS_OS_20_FEATURE_COMPATBLE_ID), 'W','I','N','N','C','M',0,0, 0,0,0,0,0,0,0,0,
    U16_TO_U8S_LE(MS_OS_20_DESC_LEN - 0x0A - 0x08 - 0x08 - 0x14), U16_TO_U8S_LE(MS_OS_20_FEATURE_REG_PROPERTY),
    U16_TO_U8S_LE(0x0007), U16_TO_U8S_LE(0x002A),
    'D',0,'e',0,'v',0,'i',0,'c',0,'e',0,'I',0,'n',0,'t',0,'e',0,'r',0,'f',0,'a',0,'c',0,'e',0,'G',0,'U',0,'I',0,'D',0,'s',0,0,0,
    U16_TO_U8S_LE(0x0050),
    '{',0,'E',0,'A',0,'A',0,'0',0,'A',0,'A',0,'0',0,'5',0,'-',0,'7',0,'D',0,'4',0,'0',0,'-',0,'4',0,'1',0,'F',0,'8',0,'-',0,
    '9',0,'1',0,'7',0,'B',0,'-',0,'F',0,'6',0,'F',0,'4',0,'9',0,'C',0,'9',0,'1',0,'3',0,'4',0,'4',0,'9',0,'}',0,0,0,0,0,
};
TU_VERIFY_STATIC(sizeof(desc_ms_os_20) == MS_OS_20_DESC_LEN, "Incorrect MS OS descriptor size");

bool tud_vendor_control_xfer_cb(uint8_t rhport, uint8_t stage, tusb_control_request_t const *request) {
    if (stage != CONTROL_STAGE_SETUP) return true;
    if (console_web_mode && request->bmRequestType_bit.type == TUSB_REQ_TYPE_VENDOR &&
        request->bRequest == MS_OS_VENDOR_CODE && request->wIndex == 7)
        return tud_control_xfer(rhport, request, (void *)(uintptr_t)desc_ms_os_20, sizeof(desc_ms_os_20));
    return false;
}
