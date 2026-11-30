// lwIP の設定 (Web 設定モード用)。NO_SYS + raw API のみ。
#pragma once

#define NO_SYS                 1
#define SYS_LIGHTWEIGHT_PROT   0
#define MEM_ALIGNMENT          4
#define MEM_SIZE               16000
#define MEMP_NUM_TCP_PCB       8
#define MEMP_NUM_TCP_SEG       32
#define PBUF_POOL_SIZE         8

#define LWIP_RAW               0
#define LWIP_NETCONN           0
#define LWIP_SOCKET            0
#define LWIP_DHCP              0   // DHCP は自前のサーバー (dhserver) で配る側
#define LWIP_DNS               0
#define LWIP_ICMP              1
#define LWIP_UDP               1
#define LWIP_TCP               1
#define LWIP_IPV4              1
#define LWIP_IPV6              0
#define LWIP_SINGLE_NETIF      1
#define LWIP_NETIF_HOSTNAME    0
#define ETH_PAD_SIZE           0
#define ETHARP_SUPPORT_STATIC_ENTRIES 1
#define LWIP_IP_ACCEPT_UDP_PORT(p) ((p) == PP_NTOHS(67))

#define TCP_MSS                (1500 - 20 - 20)
#define TCP_SND_BUF            (4 * TCP_MSS)
#define TCP_WND                (4 * TCP_MSS)
#define TCP_SND_QUEUELEN       16

#define LWIP_STATS             0
#define LWIP_STATS_DISPLAY     0
#define LWIP_CHKSUM_ALGORITHM  3
