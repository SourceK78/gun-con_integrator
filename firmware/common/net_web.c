#include "net_web.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dhserver.h"
#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/tcp.h"
#include "lwip/timeouts.h"
#include "netif/ethernet.h"
#include "pico/time.h"
#include "tusb.h"
#include "web_page.h"

#define INIT_IP4(a, b, c, d) {PP_HTONL(LWIP_MAKEU32(a, b, c, d))}

#define MAX_CONN       6
#define REQ_MAX        1024
#define SSE_PERIOD_MS  16    // 最大 60 回/秒
#define IDLE_TIMEOUT   20    // tcp_poll の回数 (約 0.5 秒 x 20) でリクエストが来なければ切る

// TinyUSB の NCM ドライバと usb_descriptors.c が使う。先頭 0x02 = ローカル管理アドレス
uint8_t tud_network_mac_address[6] = {0x02, 0x47, 0x43, 0x33, 0x00, 0x01};

static struct netif netif_data;
static struct pbuf *received_frame;

static const ip4_addr_t ipaddr = INIT_IP4(192, 168, 7, 1);
static const ip4_addr_t netmask = INIT_IP4(255, 255, 255, 0);
static const ip4_addr_t gateway = INIT_IP4(0, 0, 0, 0);

static dhcp_entry_t entries[] = {
    {{0}, INIT_IP4(192, 168, 7, 2), 24 * 60 * 60},
    {{0}, INIT_IP4(192, 168, 7, 3), 24 * 60 * 60},
    {{0}, INIT_IP4(192, 168, 7, 4), 24 * 60 * 60},
};

// ルーターと DNS は 0 = 配らない。ホストの既定経路や名前解決を乗っ取らないため
static const dhcp_config_t dhcp_config = {
    .router = INIT_IP4(0, 0, 0, 0),
    .port = 67,
    .dns = INIT_IP4(0, 0, 0, 0),
    .domain = NULL,
    .num_entry = TU_ARRAY_SIZE(entries),
    .entries = entries,
};

// ---- lwIP <-> TinyUSB --------------------------------------------------------

static err_t linkoutput_fn(struct netif *netif, struct pbuf *p) {
    (void)netif;
    for (;;) {
        if (!tud_ready())
            return ERR_USE;
        if (tud_network_can_xmit(p->tot_len)) {
            tud_network_xmit(p, 0);
            return ERR_OK;
        }
        tud_task();
    }
}

static err_t ip4_output_fn(struct netif *netif, struct pbuf *p, const ip4_addr_t *addr) {
    return etharp_output(netif, p, addr);
}

static err_t netif_init_cb(struct netif *netif) {
    netif->mtu = CFG_TUD_NET_MTU;
    netif->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_LINK_UP | NETIF_FLAG_UP;
    netif->name[0] = 'u';
    netif->name[1] = 's';
    netif->linkoutput = linkoutput_fn;
    netif->output = ip4_output_fn;
    return ERR_OK;
}

bool tud_network_recv_cb(const uint8_t *src, uint16_t size) {
    if (received_frame)
        return false;
    if (size) {
        struct pbuf *p = pbuf_alloc(PBUF_RAW, size, PBUF_POOL);
        if (p) {
            memcpy(p->payload, src, size);
            received_frame = p;
        }
    }
    return true;
}

uint16_t tud_network_xmit_cb(uint8_t *dst, void *ref, uint16_t arg) {
    (void)arg;
    struct pbuf *p = (struct pbuf *)ref;
    return pbuf_copy_partial(p, dst, p->tot_len, 0);
}

void tud_network_init_cb(void) {
    if (received_frame) {
        pbuf_free(received_frame);
        received_frame = NULL;
    }
}

uint32_t sys_now(void) {
    return to_ms_since_boot(get_absolute_time());
}

// ---- HTTP サーバー -----------------------------------------------------------

typedef enum { C_FREE, C_REQ, C_SEND, C_SSE } cstate_t;

typedef struct {
    cstate_t st;
    struct tcp_pcb *pcb;
    char req[REQ_MAX];
    uint16_t req_len;
    const uint8_t *tx;  // 送信待ちの本文 (フラッシュ上の静的データ)
    uint32_t tx_left;
    uint32_t sse_seq;
    uint32_t sse_next_ms;
    uint8_t idle;
} conn_t;

static conn_t conns[MAX_CONN];

int net_web_clients(void) {
    int n = 0;
    for (int i = 0; i < MAX_CONN; i++)
        if (conns[i].st == C_SSE)
            n++;
    return n;
}

static void conn_free(conn_t *c) {
    if (c->pcb) {
        tcp_arg(c->pcb, NULL);
        tcp_recv(c->pcb, NULL);
        tcp_sent(c->pcb, NULL);
        tcp_err(c->pcb, NULL);
        tcp_poll(c->pcb, NULL, 0);
    }
    c->pcb = NULL;
    c->st = C_FREE;
}

static void conn_close(conn_t *c) {
    struct tcp_pcb *pcb = c->pcb;
    conn_free(c);
    if (pcb && tcp_close(pcb) != ERR_OK)
        tcp_abort(pcb);
}

// 静的な本文を送れるだけ送る。送り終えたら閉じる (送信済みでないデータは lwIP が FIN の前に送る)
static void send_more(conn_t *c) {
    while (c->tx_left > 0) {
        uint32_t room = tcp_sndbuf(c->pcb);
        if (room == 0 || tcp_sndqueuelen(c->pcb) >= TCP_SND_QUEUELEN - 2)
            break;
        uint32_t n = c->tx_left < room ? c->tx_left : room;
        if (n > TCP_MSS)
            n = TCP_MSS;
        if (tcp_write(c->pcb, c->tx, (u16_t)n, 0) != ERR_OK)
            break;
        c->tx += n;
        c->tx_left -= n;
    }
    tcp_output(c->pcb);
    if (c->tx_left == 0)
        conn_close(c);
}

static void respond(conn_t *c, const char *status, const char *type, const void *body, uint32_t len, bool copy) {
    char hdr[200];
    int n = snprintf(hdr, sizeof(hdr),
                     "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %lu\r\nCache-Control: no-store\r\n"
                     "Connection: close\r\n\r\n",
                     status, type, (unsigned long)len);
    tcp_write(c->pcb, hdr, (u16_t)n, TCP_WRITE_FLAG_COPY);
    if (copy) {
        tcp_write(c->pcb, body, (u16_t)len, TCP_WRITE_FLAG_COPY);
        tcp_output(c->pcb);
        conn_close(c);
        return;
    }
    c->st = C_SEND;
    c->tx = body;
    c->tx_left = len;
    send_more(c);
}

static void handle_request(conn_t *c) {
    char method[8] = {0}, path[64] = {0};
    sscanf(c->req, "%7s %63s", method, path);
    char *body = strstr(c->req, "\r\n\r\n");
    body = body ? body + 4 : c->req + c->req_len;

    if (strcmp(method, "GET") == 0 && (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0)) {
        respond(c, "200 OK", "text/html; charset=utf-8", web_page, web_page_len, false);
    } else if (strcmp(method, "GET") == 0 && strcmp(path, "/api/stream") == 0) {
        static const char hdr[] = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\n"
                                  "Connection: keep-alive\r\n\r\n: hello\n\n";
        tcp_write(c->pcb, hdr, sizeof(hdr) - 1, 0);
        tcp_output(c->pcb);
        c->st = C_SSE;
        c->sse_seq = 0;
        c->sse_next_ms = 0;
    } else if (strcmp(method, "POST") == 0 && strcmp(path, "/api/cmd") == 0) {
        char line[REQ_MAX], resp[256];
        size_t n = strcspn(body, "\r\n");
        if (n >= sizeof(line))
            n = sizeof(line) - 1;
        memcpy(line, body, n);
        line[n] = 0;
        web_api_cmd(line, resp, sizeof(resp));
        respond(c, "200 OK", "text/plain", resp, (uint32_t)strlen(resp), true);
    } else {
        static const char nf[] = "not found";
        respond(c, "404 Not Found", "text/plain", nf, sizeof(nf) - 1, true);
    }
}

// ヘッダー (と Content-Length 分の本文) が揃ったか
static bool request_complete(conn_t *c) {
    char *end = strstr(c->req, "\r\n\r\n");
    if (!end)
        return false;
    unsigned long clen = 0;
    char *cl = strstr(c->req, "Content-Length:");
    if (!cl)
        cl = strstr(c->req, "content-length:");
    if (cl)
        clen = strtoul(cl + 15, NULL, 10);
    return (size_t)(c->req + c->req_len - (end + 4)) >= clen;
}

static err_t on_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err) {
    conn_t *c = arg;
    if (!c) {
        if (p)
            pbuf_free(p);
        return ERR_OK;
    }
    if (!p || err != ERR_OK) {  // 相手が閉じた
        if (p)
            pbuf_free(p);
        conn_close(c);
        return ERR_OK;
    }
    tcp_recved(pcb, p->tot_len);
    if (c->st == C_REQ) {
        uint16_t n = p->tot_len;
        if (c->req_len + n >= REQ_MAX)
            n = REQ_MAX - 1 - c->req_len;
        pbuf_copy_partial(p, c->req + c->req_len, n, 0);
        c->req_len += n;
        c->req[c->req_len] = 0;
        c->idle = 0;
        if (request_complete(c) || c->req_len >= REQ_MAX - 1)
            handle_request(c);
    }
    pbuf_free(p);
    return ERR_OK;
}

static err_t on_sent(void *arg, struct tcp_pcb *pcb, u16_t len) {
    (void)pcb;
    (void)len;
    conn_t *c = arg;
    if (c && c->st == C_SEND)
        send_more(c);
    return ERR_OK;
}

static void on_err(void *arg, err_t err) {
    (void)err;
    conn_t *c = arg;
    if (c) {
        c->pcb = NULL;  // lwIP が既に解放している
        c->st = C_FREE;
    }
}

static err_t on_poll(void *arg, struct tcp_pcb *pcb) {
    conn_t *c = arg;
    if (!c)
        return ERR_OK;
    if (c->st == C_REQ && ++c->idle > IDLE_TIMEOUT) {
        conn_free(c);
        tcp_abort(pcb);
        return ERR_ABRT;
    }
    if (c->st == C_SEND)
        send_more(c);
    return ERR_OK;
}

static err_t on_accept(void *arg, struct tcp_pcb *pcb, err_t err) {
    (void)arg;
    if (err != ERR_OK || !pcb)
        return ERR_VAL;
    conn_t *c = NULL;
    for (int i = 0; i < MAX_CONN; i++)
        if (conns[i].st == C_FREE) {
            c = &conns[i];
            break;
        }
    if (!c) {
        tcp_abort(pcb);
        return ERR_ABRT;
    }
    memset(c, 0, sizeof(*c));
    c->st = C_REQ;
    c->pcb = pcb;
    tcp_arg(pcb, c);
    tcp_recv(pcb, on_recv);
    tcp_sent(pcb, on_sent);
    tcp_err(pcb, on_err);
    tcp_poll(pcb, on_poll, 1);
    tcp_nagle_disable(pcb);
    return ERR_OK;
}

static void sse_task(void) {
    uint32_t now = sys_now();
    for (int i = 0; i < MAX_CONN; i++) {
        conn_t *c = &conns[i];
        if (c->st != C_SSE || (int32_t)(now - c->sse_next_ms) < 0)
            continue;
        char line[96];
        uint32_t seq = c->sse_seq;
        size_t n = web_api_raw(&seq, line + 6, sizeof(line) - 9);
        if (n == 0)
            continue;
        memcpy(line, "data: ", 6);
        memcpy(line + 6 + n, "\n\n", 2);
        n += 8;
        if (tcp_sndbuf(c->pcb) < n || tcp_sndqueuelen(c->pcb) >= TCP_SND_QUEUELEN - 2)
            continue;  // 詰まっているときは間引く
        if (tcp_write(c->pcb, line, (u16_t)n, TCP_WRITE_FLAG_COPY) == ERR_OK) {
            tcp_output(c->pcb);
            c->sse_seq = seq;
            c->sse_next_ms = now + SSE_PERIOD_MS;
        }
    }
}

// ---- 公開関数 ----------------------------------------------------------------

void net_web_init(void) {
    lwip_init();
    struct netif *netif = &netif_data;
    netif->hwaddr_len = sizeof(tud_network_mac_address);
    memcpy(netif->hwaddr, tud_network_mac_address, sizeof(tud_network_mac_address));
    netif->hwaddr[5] ^= 0x01;  // ホスト側 (tud_network_mac_address) と違う MAC にする
    netif_add(netif, &ipaddr, &netmask, &gateway, NULL, netif_init_cb, ethernet_input);
    netif_set_default(netif);

    dhserv_init(&dhcp_config);

    struct tcp_pcb *pcb = tcp_new();
    tcp_bind(pcb, IP_ADDR_ANY, 80);
    pcb = tcp_listen(pcb);
    tcp_accept(pcb, on_accept);
}

void net_web_task(void) {
    if (received_frame) {
        if (ethernet_input(received_frame, &netif_data) != ERR_OK)
            pbuf_free(received_frame);
        received_frame = NULL;
        tud_network_recv_renew();
    }
    sys_check_timeouts();
    sse_task();
}
