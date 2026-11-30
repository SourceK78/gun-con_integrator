#include "guncon3_host.h"

#include <string.h>

#include "host/usbh.h"
#include "host/usbh_pvt.h"
#include "pico/critical_section.h"
#include "pico/time.h"

// GunCon3 は鍵を 1 回書くとパケットを 1 つ返すポーリング式 (実機で確認)。
// IN を受け取るたびに鍵を書き、応答がこの時間途絶えたら鍵を書き直す。
#define KEY_RETRY_US 300000

typedef struct {
    uint8_t daddr;
    uint8_t ep_in;
    uint8_t ep_out;
    uint16_t in_size;  // IN の wMaxPacketSize (= 15)
    uint32_t key_sent_us;
} gc3_dev_t;

static gc3_dev_t gc3;
static guncon3_snapshot_t shared;
static critical_section_t lock;

CFG_TUH_MEM_SECTION CFG_TUH_MEM_ALIGN static uint8_t in_buf[64];
CFG_TUH_MEM_SECTION CFG_TUH_MEM_ALIGN static uint8_t out_buf[8];

void guncon3_host_get(guncon3_snapshot_t *out) {
    critical_section_enter_blocking(&lock);
    *out = shared;
    critical_section_exit(&lock);
}

static bool send_key(void) {
    if (usbh_edpt_busy(gc3.daddr, gc3.ep_out))
        return true;
    gc3.key_sent_us = time_us_32();
    memcpy(out_buf, guncon3_default_key, sizeof(out_buf));
    return usbh_edpt_xfer(gc3.daddr, gc3.ep_out, out_buf, sizeof(out_buf));
}

static bool queue_in(void) {
    // パケット長 15 = wMaxPacketSize なので、それより長く要求すると短パケットで終わらず次を待ってしまう
    return usbh_edpt_xfer(gc3.daddr, gc3.ep_in, in_buf, gc3.in_size);
}

static void count_error(void) {
    critical_section_enter_blocking(&lock);
    shared.errors++;
    critical_section_exit(&lock);
}

void guncon3_host_init(void) {
    critical_section_init(&lock);
}

static bool gc3_init(void) {
    memset(&gc3, 0, sizeof(gc3));
    return true;
}

static bool gc3_deinit(void) {
    return true;
}

static bool gc3_open(uint8_t rhport, uint8_t daddr, tusb_desc_interface_t const *itf, uint16_t max_len) {
    (void)rhport;
    uint16_t vid, pid;
    if (itf->bInterfaceClass != TUSB_CLASS_VENDOR_SPECIFIC || gc3.daddr != 0)
        return false;
    if (!tuh_vid_pid_get(daddr, &vid, &pid) || vid != GUNCON3_VID || pid != GUNCON3_PID)
        return false;

    uint8_t const *p = tu_desc_next(itf);
    uint8_t const *end = (uint8_t const *)itf + max_len;
    uint8_t ep_in = 0, ep_out = 0;
    uint16_t in_size = 0;
    for (int n = 0; n < itf->bNumEndpoints && p < end; p = tu_desc_next(p)) {
        if (tu_desc_type(p) != TUSB_DESC_ENDPOINT)
            continue;
        tusb_desc_endpoint_t const *ep = (tusb_desc_endpoint_t const *)p;
        TU_ASSERT(tuh_edpt_open(daddr, ep));
        if (tu_edpt_dir(ep->bEndpointAddress) == TUSB_DIR_IN) {
            ep_in = ep->bEndpointAddress;
            in_size = tu_edpt_packet_size(ep);
        } else
            ep_out = ep->bEndpointAddress;
        n++;
    }
    TU_VERIFY(ep_in && ep_out && in_size > 0 && in_size <= sizeof(in_buf));

    gc3.daddr = daddr;
    gc3.ep_in = ep_in;
    gc3.ep_out = ep_out;
    gc3.in_size = in_size;
    return true;
}

static bool gc3_set_config(uint8_t daddr, uint8_t itf_num) {
    // 鍵を送ってから IN を回し始める (続きは gc3_xfer_cb)
    send_key();
    usbh_driver_set_config_complete(daddr, itf_num);
    return true;
}

static bool gc3_xfer_cb(uint8_t daddr, uint8_t ep_addr, xfer_result_t result, uint32_t len) {
    if (daddr != gc3.daddr)
        return false;

    if (ep_addr == gc3.ep_out) {
        if (result != XFER_RESULT_SUCCESS)
            count_error();  // guncon3_host_task が書き直す
        else if (!usbh_edpt_busy(daddr, gc3.ep_in))
            queue_in();
        return true;
    }

    if (ep_addr != gc3.ep_in)
        return false;

    uint8_t plain[GUNCON3_PLAIN_LEN];
    if (result == XFER_RESULT_SUCCESS && len == GUNCON3_PACKET_LEN &&
        guncon3_decode(in_buf, guncon3_default_key, plain)) {
        guncon3_state_t s;
        guncon3_parse(plain, &s);
        critical_section_enter_blocking(&lock);
        shared.connected = true;
        shared.state = s;
        shared.seq++;
        shared.last_us = time_us_32();
        critical_section_exit(&lock);
    } else {
        count_error();
    }
    // 次のパケットを要求する
    return queue_in() && send_key();
}

void guncon3_host_task(void) {
    if (gc3.daddr == 0 || !tuh_mounted(gc3.daddr))
        return;
    if (time_us_32() - gc3.key_sent_us >= KEY_RETRY_US && !usbh_edpt_busy(gc3.daddr, gc3.ep_out)) {
        count_error();
        send_key();
    }
}

static void gc3_close(uint8_t daddr) {
    if (daddr != gc3.daddr)
        return;
    memset(&gc3, 0, sizeof(gc3));
    critical_section_enter_blocking(&lock);
    shared.connected = false;
    critical_section_exit(&lock);
}

static usbh_class_driver_t const gc3_driver = {
    .name = "GUNCON3",
    .init = gc3_init,
    .deinit = gc3_deinit,
    .open = gc3_open,
    .set_config = gc3_set_config,
    .xfer_cb = gc3_xfer_cb,
    .close = gc3_close,
};

usbh_class_driver_t const *usbh_app_driver_get_cb(uint8_t *driver_count) {
    *driver_count = 1;
    return &gc3_driver;
}
