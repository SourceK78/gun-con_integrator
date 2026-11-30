#pragma once

typedef enum {
    USB_MODE_DEBUG_CDC,
    USB_MODE_GUNCON2,
    USB_MODE_WEBCONFIG,  // NCM (USB LAN) + Web サーバー (http://192.168.7.1/)
} usb_mode_t;

// tud_init() より前に決める
extern usb_mode_t usb_mode;
