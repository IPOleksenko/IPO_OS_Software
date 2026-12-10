#ifndef ASHEN_NET_TRANSPORT_H
#define ASHEN_NET_TRANSPORT_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "net_proto.h"
#include "../pal/pal.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool       in_use;
    pal_addr_t addr;
    pal_sock_t tcp_sock;       /* PAL_INVALID_SOCK when peer uses UDP */
    bool       is_tcp;
    uint32_t   session_token;
    uint16_t   local_seq;
    uint16_t   remote_seq;
    uint32_t   remote_ack_bits;
    bool       has_remote_seq;
    uint32_t   last_rx_ms;
    uint32_t   last_tx_ms;
    float      rtt_ms;

    /* Per-peer rate limiter */
    float      rate_tokens;
    uint32_t   rate_last_ms;

    /* TCP framing RX/TX stream buffers */
    uint8_t    tcp_rx_buf[4096];
    size_t     tcp_rx_len;

    /* Reliable outgoing queue */
    ashen_vec_t rel_queue;

    /* Anti-replay reliable seq window */
    uint16_t   last_rel_recv;
    uint32_t   rel_recv_bits;
    bool       has_rel_recv;
} net_peer_t;

typedef struct {
    uint32_t   peer_idx;
    pal_addr_t from;
    bool       is_tcp;
    wire_header_t hdr;
    uint8_t    payload[ASHEN_MAX_PACKET_SZ];
} net_rx_msg_t;

typedef struct {
    char       name[48];
    char       region[40];
    pal_addr_t addr;
    uint16_t   port;
    uint8_t    players;
    uint8_t    max_players;
    uint8_t    loot_mode;
    uint8_t    flags;
    uint32_t   ping_ms;
    uint32_t   last_seen_ms;
} net_discovered_server_t;

typedef struct {
    bool       is_server;
    uint16_t   listen_port;
    pal_sock_t udp_v4;
    pal_sock_t udp_v6;
    pal_sock_t tcp_v4;
    pal_sock_t tcp_v6;
    net_peer_t *peers;
    size_t      peers_cap;
} net_endpoint_t;

bool net_ep_init_server(net_endpoint_t *ep, const char *bind_ip, uint16_t port);
bool net_ep_init_client(net_endpoint_t *ep);
void net_ep_shutdown(net_endpoint_t *ep);

int  net_ep_connect_peer(net_endpoint_t *ep, const pal_addr_t *addr, bool use_tcp, uint32_t session_token);
void net_ep_drop_peer(net_endpoint_t *ep, int peer_idx);
int  net_ep_find_peer_by_addr(const net_endpoint_t *ep, const pal_addr_t *addr, bool is_tcp);

bool net_ep_send(net_endpoint_t *ep, int peer_idx, uint8_t opcode, const void *payload, size_t len, bool reliable, uint32_t now_ms);
bool net_ep_send_unconnected(net_endpoint_t *ep, const pal_addr_t *dst, uint8_t opcode, const void *payload, size_t len, uint32_t token);
void net_ep_broadcast_discover(net_endpoint_t *ep, uint16_t port);

/* Pumps sockets, retransmits reliable packets, enforces rate limits, emits received messages */
int  net_ep_poll(net_endpoint_t *ep, uint32_t now_ms, net_rx_msg_t *out_msgs, int max_msgs);

#ifdef __cplusplus
}
#endif

#endif /* ASHEN_NET_TRANSPORT_H */
