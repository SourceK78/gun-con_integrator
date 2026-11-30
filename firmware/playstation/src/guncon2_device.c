#include "guncon2_device.h"

#include "device/usbd_pvt.h"
#include "tusb.h"

// ディスクリプタは PCSX2 のエミュレーションと同じ (実機のダンプ由来)
const uint8_t guncon2_desc_device[18] = {
    0x12, TUSB_DESC_DEVICE,
    0x00, 0x01,  // bcdUSB 1.00
    0x00, 0x00, 0x00,
    0x08,        // bMaxPacketSize0
    U16_TO_U8S_LE(GUNCON2_VID), U16_TO_U8S_LE(GUNCON2_PID),
    0x00, 0x01,  // bcdDevice 1.00
    0x00, 0x00, 0x00,  // 文字列なし
    0x01,
};

#define GUNCON2_EP_IN 0x81

const uint8_t guncon2_desc_config[25] = {
    0x09, TUSB_DESC_CONFIGURATION, 25, 0x00, 0x01, 0x01, 0x00, 0x80, 0x19,
    0x09, TUSB_DESC_INTERFACE, 0x00, 0x00, 0x01, 0xFF, 0x6A, 0x00, 0x00,
    0x07, TUSB_DESC_ENDPOINT, GUNCON2_EP_IN, TUSB_XFER_INTERRUPT, 0x08, 0x00, 0x08,
};

static guncon2_t gc2;
static guncon2_input_t input = {.range = GUNCON2_RANGE_DEFAULT};
static uint8_t ep_in;
static uint32_t reports;
CFG_TUD_MEM_SECTION CFG_TUD_MEM_ALIGN static uint8_t report_buf[8];
CFG_TUD_MEM_SECTION CFG_TUD_MEM_ALIGN static uint8_t param_buf[GUNCON2_PARAM_LEN];

void guncon2_device_set_input(const guncon2_input_t *in) {
    input = *in;
}

const guncon2_t *guncon2_device_state(void) {
    return &gc2;
}

uint32_t guncon2_device_report_count(void) {
    return reports;
}

static bool queue_report(uint8_t rhport) {
    guncon2_make_report(&gc2, input.pressed, input.recal, input.on_screen, input.u, input.v, &input.range,
                        report_buf);
    reports++;
    return usbd_edpt_xfer(rhport, ep_in, report_buf, GUNCON2_REPORT_LEN);
}

static void gc2_init(void) {
    guncon2_init(&gc2);
    ep_in = 0;
}

static bool gc2_deinit(void) {
    return true;
}

static void gc2_reset(uint8_t rhport) {
    (void)rhport;
    gc2_init();
}

static uint16_t gc2_open(uint8_t rhport, tusb_desc_interface_t const *itf, uint16_t max_len) {
    if (itf->bInterfaceClass != TUSB_CLASS_VENDOR_SPECIFIC || itf->bInterfaceSubClass != 0x6A)
        return 0;
    uint16_t len = sizeof(tusb_desc_interface_t) + sizeof(tusb_desc_endpoint_t);
    TU_VERIFY(max_len >= len, 0);
    tusb_desc_endpoint_t const *ep = (tusb_desc_endpoint_t const *)tu_desc_next(itf);
    TU_VERIFY(tu_desc_type(ep) == TUSB_DESC_ENDPOINT, 0);
    TU_VERIFY(usbd_edpt_open(rhport, ep), 0);
    ep_in = ep->bEndpointAddress;
    queue_report(rhport);
    return len;
}

static bool gc2_control_xfer_cb(uint8_t rhport, uint8_t stage, tusb_control_request_t const *req) {
    // 本体はクラス要求 SET_REPORT (21h 09h) でオフセットとモードを送ってくる
    if (req->bmRequestType_bit.type != TUSB_REQ_TYPE_CLASS || req->bRequest != 0x09 ||
        req->bmRequestType_bit.direction != TUSB_DIR_OUT)
        return false;
    if (stage == CONTROL_STAGE_SETUP) {
        TU_VERIFY(req->wLength == GUNCON2_PARAM_LEN);
        return tud_control_xfer(rhport, req, param_buf, GUNCON2_PARAM_LEN);
    }
    if (stage == CONTROL_STAGE_DATA)
        guncon2_set_param(&gc2, param_buf);
    return true;
}

static bool gc2_xfer_cb(uint8_t rhport, uint8_t ep_addr, xfer_result_t result, uint32_t len) {
    (void)result;
    (void)len;
    if (ep_addr != ep_in)
        return false;
    return queue_report(rhport);
}

static usbd_class_driver_t const gc2_driver = {
    .name = "GUNCON2",
    .init = gc2_init,
    .deinit = gc2_deinit,
    .reset = gc2_reset,
    .open = gc2_open,
    .control_xfer_cb = gc2_control_xfer_cb,
    .xfer_cb = gc2_xfer_cb,
    .sof = NULL,
};

usbd_class_driver_t const *usbd_app_driver_get_cb(uint8_t *driver_count) {
    *driver_count = 1;
    return &gc2_driver;
}
