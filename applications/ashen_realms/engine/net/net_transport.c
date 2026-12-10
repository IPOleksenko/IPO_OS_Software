#include "net_transport.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint16_t seq;
    uint8_t  opcode;
    uint32_t token;
    uint32_t first_tx_ms;
    uint32_t last_tx_ms;
    uint8_t  retries;
    uint16_t len;
    uint8_t  data[ASHEN_MAX_PACKET_SZ];
} rel_entry_t;

static bool seq_more_recent(uint16_t s1, uint16_t s2) {
    return ((s1 > s2) && ((uint16_t)(s1 - s2) <= 32768u)) ||
           ((s2 > s1) && ((uint16_t)(s2 - s1) > 32768u));
}

static uint16_t seq_diff(uint16_t newer, uint16_t older) {
    return (uint16_t)(newer - older);
}

static int alloc_peer(net_endpoint_t *ep) {
    for (size_t i = 0u; i < ep->peers_cap; i++) {
        if (!ep->peers[i].in_use) {
            memset(&ep->peers[i], 0, sizeof(ep->peers[i]));
            ep->peers[i].in_use = true;
            ep->peers[i].tcp_sock = PAL_INVALID_SOCK;
            ep->peers[i].rtt_ms = 20.0f;
            ep->peers[i].rate_tokens = 120.0f;
            ashen_vec_init(&ep->peers[i].rel_queue, sizeof(rel_entry_t));
            return (int)i;
        }
    }
    size_t old_cap = ep->peers_cap;
    size_t new_cap = old_cap ? old_cap * 2u : 16u;
    net_peer_t *np = (net_peer_t *)realloc(ep->peers, new_cap * sizeof(net_peer_t));
    if (!np) return -1;
    memset(np + old_cap, 0, (new_cap - old_cap) * sizeof(net_peer_t));
    ep->peers = np;
    ep->peers_cap = new_cap;
    ep->peers[old_cap].in_use = true;
    ep->peers[old_cap].tcp_sock = PAL_INVALID_SOCK;
    ep->peers[old_cap].rtt_ms = 20.0f;
    ep->peers[old_cap].rate_tokens = 120.0f;
    ashen_vec_init(&ep->peers[old_cap].rel_queue, sizeof(rel_entry_t));
    return (int)old_cap;
}

bool net_ep_init_server(net_endpoint_t *ep, const char *bind_ip, uint16_t port) {
    if (!ep) return false;
    memset(ep, 0, sizeof(*ep));
    pal_net_init();
    ep->is_server = true;
    ep->listen_port = port ? port : ASHEN_DEFAULT_PORT;
    ep->udp_v4 = PAL_INVALID_SOCK;
    ep->udp_v6 = PAL_INVALID_SOCK;
    ep->tcp_v4 = PAL_INVALID_SOCK;
    ep->tcp_v6 = PAL_INVALID_SOCK;

    pal_addr_t baddr;
    bool only_v6 = (bind_ip && strchr(bind_ip, ':') != NULL);
    bool only_v4 = (bind_ip && *bind_ip && !only_v6 && strcmp(bind_ip, "0.0.0.0") != 0 &&
                    pal_addr_parse(bind_ip, port, PAL_AF_INET, &baddr));
    (void)only_v4;

    if (!only_v6) {
        ep->udp_v4 = pal_udp_open(PAL_AF_INET, ep->listen_port, true);
        ep->tcp_v4 = pal_tcp_listen(PAL_AF_INET, bind_ip, ep->listen_port, 16);
    }
    ep->udp_v6 = pal_udp_open(PAL_AF_INET6, ep->listen_port, false);
    ep->tcp_v6 = pal_tcp_listen(PAL_AF_INET6, only_v6 ? bind_ip : "::", ep->listen_port, 16);

    return (ep->udp_v4 != PAL_INVALID_SOCK || ep->udp_v6 != PAL_INVALID_SOCK ||
            ep->tcp_v4 != PAL_INVALID_SOCK || ep->tcp_v6 != PAL_INVALID_SOCK);
}

bool net_ep_init_client(net_endpoint_t *ep) {
    if (!ep) return false;
    memset(ep, 0, sizeof(*ep));
    pal_net_init();
    ep->is_server = false;
    ep->udp_v4 = pal_udp_open(PAL_AF_INET, 0u, true);
    ep->udp_v6 = pal_udp_open(PAL_AF_INET6, 0u, false);
    ep->tcp_v4 = PAL_INVALID_SOCK;
    ep->tcp_v6 = PAL_INVALID_SOCK;
    return (ep->udp_v4 != PAL_INVALID_SOCK || ep->udp_v6 != PAL_INVALID_SOCK);
}

void net_ep_shutdown(net_endpoint_t *ep) {
    if (!ep) return;
    if (ep->udp_v4 != PAL_INVALID_SOCK) pal_sock_close(ep->udp_v4);
    if (ep->udp_v6 != PAL_INVALID_SOCK) pal_sock_close(ep->udp_v6);
    if (ep->tcp_v4 != PAL_INVALID_SOCK) pal_sock_close(ep->tcp_v4);
    if (ep->tcp_v6 != PAL_INVALID_SOCK) pal_sock_close(ep->tcp_v6);
    for (size_t i = 0u; i < ep->peers_cap; i++) {
        if (ep->peers[i].in_use) {
            if (ep->peers[i].tcp_sock != PAL_INVALID_SOCK) pal_sock_close(ep->peers[i].tcp_sock);
            ashen_vec_free(&ep->peers[i].rel_queue);
        }
    }
    free(ep->peers);
    memset(ep, 0, sizeof(*ep));
}

int net_ep_connect_peer(net_endpoint_t *ep, const pal_addr_t *addr, bool use_tcp, uint32_t session_token) {
    if (!ep || !addr) return -1;
    int idx = alloc_peer(ep);
    if (idx < 0) return -1;
    net_peer_t *p = &ep->peers[idx];
    p->addr = *addr;
    p->is_tcp = use_tcp;
    p->session_token = session_token;
    p->last_rx_ms = pal_now_ms();
    p->rate_last_ms = p->last_rx_ms;

    if (use_tcp) {
        bool in_prog = false;
        p->tcp_sock = pal_tcp_connect(addr, &in_prog);
        if (p->tcp_sock == PAL_INVALID_SOCK) {
            net_ep_drop_peer(ep, idx);
            return -1;
        }
    }
    return idx;
}

void net_ep_drop_peer(net_endpoint_t *ep, int peer_idx) {
    if (!ep || peer_idx < 0 || (size_t)peer_idx >= ep->peers_cap) return;
    net_peer_t *p = &ep->peers[peer_idx];
    if (!p->in_use) return;
    if (p->tcp_sock != PAL_INVALID_SOCK) pal_sock_close(p->tcp_sock);
    ashen_vec_free(&p->rel_queue);
    memset(p, 0, sizeof(*p));
    p->tcp_sock = PAL_INVALID_SOCK;
}

int net_ep_find_peer_by_addr(const net_endpoint_t *ep, const pal_addr_t *addr, bool is_tcp) {
    if (!ep || !addr) return -1;
    for (size_t i = 0u; i < ep->peers_cap; i++) {
        const net_peer_t *p = &ep->peers[i];
        if (!p->in_use || p->is_tcp != is_tcp) continue;
        if (pal_addr_eq(&p->addr, addr)) return (int)i;
    }
    return -1;
}

static bool send_raw_to_peer(net_endpoint_t *ep, net_peer_t *p, const uint8_t *raw, size_t len) {
    if (p->is_tcp) {
        if (p->tcp_sock == PAL_INVALID_SOCK) return false;
        uint8_t frame[2u + ASHEN_MAX_PACKET_SZ];
        if (len > ASHEN_MAX_PACKET_SZ) return false;
        ashen_wr_u16(frame, (uint16_t)len);
        memcpy(frame + 2u, raw, len);
        size_t total = len + 2u;
        size_t off = 0u;
        int tries = 0;
        while (off < total && tries < 8) {
            bool wb = false;
            int w = pal_tcp_send(p->tcp_sock, frame + off, total - off, &wb);
            if (w > 0) {
                off += (size_t)w;
            } else if (wb) {
                /* Avoid sleeping inside game/server loop on congested or closing peer */
                if (off == 0u) return false;
                pal_net_poll();
                tries++;
            } else {
                return false;
            }
        }
        return off == total;
    }
    pal_sock_t us = (p->addr.family == PAL_AF_INET6) ? ep->udp_v6 : ep->udp_v4;
    if (us == PAL_INVALID_SOCK) return false;
    return pal_udp_sendto(us, raw, len, &p->addr) == (int)len;
}

bool net_ep_send(net_endpoint_t *ep, int peer_idx, uint8_t opcode, const void *payload, size_t len, bool reliable, uint32_t now_ms) {
    if (!ep || peer_idx < 0 || (size_t)peer_idx >= ep->peers_cap) return false;
    net_peer_t *p = &ep->peers[peer_idx];
    if (!p->in_use) return false;
    if (len > ASHEN_MAX_PACKET_SZ - WIRE_HDR_SIZE) return false;

    uint16_t seq = ++p->local_seq;
    wire_header_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = ASHEN_WIRE_MAGIC;
    hdr.flags = reliable ? WIRE_FLAG_RELIABLE : 0u;
    hdr.opcode = opcode;
    hdr.seq = seq;
    hdr.ack = p->remote_seq;
    hdr.ack_bits = p->remote_ack_bits;
    hdr.session_token = p->session_token;
    hdr.payload_len = (uint16_t)len;

    uint8_t wire[ASHEN_MAX_PACKET_SZ];
    size_t wlen = wire_encode_packet(wire, sizeof(wire), &hdr, payload, len);
    if (wlen == 0u) return false;

    p->last_tx_ms = now_ms;
    bool sent = send_raw_to_peer(ep, p, wire, wlen);

    if (reliable && !p->is_tcp && p->rel_queue.count < 128u) {
        rel_entry_t re;
        memset(&re, 0, sizeof(re));
        re.seq = seq;
        re.opcode = opcode;
        re.token = p->session_token;
        re.first_tx_ms = now_ms;
        re.last_tx_ms = now_ms;
        re.len = (uint16_t)len;
        if (payload && len > 0u) memcpy(re.data, payload, len);
        ashen_vec_push(&p->rel_queue, &re);
    }
    return sent;
}

bool net_ep_send_unconnected(net_endpoint_t *ep, const pal_addr_t *dst, uint8_t opcode, const void *payload, size_t len, uint32_t token) {
    if (!ep || !dst) return false;
    wire_header_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = ASHEN_WIRE_MAGIC;
    hdr.opcode = opcode;
    hdr.session_token = token;
    hdr.payload_len = (uint16_t)len;
    uint8_t wire[ASHEN_MAX_PACKET_SZ];
    size_t wlen = wire_encode_packet(wire, sizeof(wire), &hdr, payload, len);
    if (wlen == 0u) return false;
    pal_sock_t us = (dst->family == PAL_AF_INET6) ? ep->udp_v6 : ep->udp_v4;
    if (us == PAL_INVALID_SOCK) return false;
    return pal_udp_sendto(us, wire, wlen, dst) == (int)wlen;
}

void net_ep_broadcast_discover(net_endpoint_t *ep, uint16_t port) {
    if (!ep) return;
    uint8_t req[4];
    ashen_wr_u32(req, ASHEN_NET_PROTO_VER);
    if (ep->udp_v4 != PAL_INVALID_SOCK) {
        pal_addr_t bcast;
        uint32_t b_be = 0xFFFFFFFFu;
        pal_addr_from_v4(&bcast, b_be, port);
        net_ep_send_unconnected(ep, &bcast, OP_DISCOVER_REQ, req, sizeof(req), 0u);
        pal_addr_t lo;
        uint32_t lo_be;
        uint8_t lo_bytes[4] = {127, 0, 0, 1};
        memcpy(&lo_be, lo_bytes, 4u);
        pal_addr_from_v4(&lo, lo_be, port);
        net_ep_send_unconnected(ep, &lo, OP_DISCOVER_REQ, req, sizeof(req), 0u);
    }
    if (ep->udp_v6 != PAL_INVALID_SOCK) {
        /* IPv6 link-local all-nodes ff02::1 + loopback ::1 */
        const uint8_t ff02_1[16] = {0xFF,0x02,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,1};
        const uint8_t lo6[16]    = {0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,1};
        pal_addr_t d;
        pal_addr_from_v6(&d, ff02_1, port, 0u);
        net_ep_send_unconnected(ep, &d, OP_DISCOVER_REQ, req, sizeof(req), 0u);
        pal_addr_from_v6(&d, lo6, port, 0u);
        net_ep_send_unconnected(ep, &d, OP_DISCOVER_REQ, req, sizeof(req), 0u);
    }
}

static void process_acks(net_peer_t *p, uint16_t ack, uint32_t ack_bits, uint32_t now_ms) {
    rel_entry_t *arr = (rel_entry_t *)p->rel_queue.data;
    size_t i = 0u;
    while (i < p->rel_queue.count) {
        uint16_t seq = arr[i].seq;
        bool acked = false;
        if (seq == ack) {
            acked = true;
        } else if (!seq_more_recent(seq, ack)) {
            uint16_t diff = seq_diff(ack, seq);
            if (diff >= 1u && diff <= 32u && (ack_bits & (1u << (diff - 1u))) != 0u) {
                acked = true;
            }
        }
        if (acked) {
            float sample = (float)(now_ms - arr[i].first_tx_ms);
            if (sample >= 0.0f && sample < 5000.0f) {
                p->rtt_ms = p->rtt_ms * 0.8f + sample * 0.2f;
            }
            ashen_vec_swap_remove(&p->rel_queue, i);
            arr = (rel_entry_t *)p->rel_queue.data;
        } else {
            i++;
        }
    }
}

static void update_remote_seq(net_peer_t *p, uint16_t seq) {
    if (!p->has_remote_seq) {
        p->remote_seq = seq;
        p->remote_ack_bits = 0u;
        p->has_remote_seq = true;
        return;
    }
    if (seq_more_recent(seq, p->remote_seq)) {
        uint16_t diff = seq_diff(seq, p->remote_seq);
        if (diff <= 32u) {
            p->remote_ack_bits = (p->remote_ack_bits << diff) | (1u << (diff - 1u));
        } else {
            p->remote_ack_bits = 0u;
        }
        p->remote_seq = seq;
    } else if (seq != p->remote_seq) {
        uint16_t diff = seq_diff(p->remote_seq, seq);
        if (diff >= 1u && diff <= 32u) {
            p->remote_ack_bits |= (1u << (diff - 1u));
        }
    }
}

static bool accept_reliable_anti_replay(net_peer_t *p, uint16_t seq) {
    if (!p->has_rel_recv) {
        p->last_rel_recv = seq;
        p->rel_recv_bits = 1u;
        p->has_rel_recv = true;
        return true;
    }
    if (seq == p->last_rel_recv) return false;
    if (seq_more_recent(seq, p->last_rel_recv)) {
        uint16_t diff = seq_diff(seq, p->last_rel_recv);
        p->rel_recv_bits = (diff < 32u) ? ((p->rel_recv_bits << diff) | 1u) : 1u;
        p->last_rel_recv = seq;
        return true;
    }
    uint16_t diff = seq_diff(p->last_rel_recv, seq);
    if (diff >= 32u) return false;
    uint32_t bit = (1u << diff);
    if (p->rel_recv_bits & bit) return false;
    p->rel_recv_bits |= bit;
    return true;
}

static bool rate_limit_ok(net_peer_t *p, uint32_t now_ms) {
    float dt_s = (float)(now_ms - p->rate_last_ms) * 0.001f;
    if (dt_s > 0.0f) {
        p->rate_tokens = ASHEN_MIN(180.0f, p->rate_tokens + dt_s * 120.0f);
        p->rate_last_ms = now_ms;
    }
    if (p->rate_tokens < 1.0f) return false;
    p->rate_tokens -= 1.0f;
    return true;
}

static void handle_decoded_pkt(net_endpoint_t *ep, int pidx, const pal_addr_t *from,
                               bool is_tcp, const wire_header_t *hdr,
                               const uint8_t *payload, uint32_t now_ms,
                               net_rx_msg_t *out_msgs, int *io_count, int max_msgs) {
    if (pidx >= 0) {
        net_peer_t *p = &ep->peers[pidx];
        if (!rate_limit_ok(p, now_ms)) return;
        p->last_rx_ms = now_ms;
        update_remote_seq(p, hdr->seq);
        process_acks(p, hdr->ack, hdr->ack_bits, now_ms);
        if (hdr->flags & WIRE_FLAG_ACK_ONLY) return;
        if ((hdr->flags & WIRE_FLAG_RELIABLE) && !is_tcp) {
            if (!accept_reliable_anti_replay(p, hdr->seq)) {
                /* Send fast ACK so sender clears retransmit queue */
                wire_header_t ah = { ASHEN_WIRE_MAGIC, WIRE_FLAG_ACK_ONLY, OP_HEARTBEAT,
                                     ++p->local_seq, p->remote_seq, p->remote_ack_bits, p->session_token, 0u, 0u };
                uint8_t wire[WIRE_HDR_SIZE];
                size_t wl = wire_encode_packet(wire, sizeof(wire), &ah, NULL, 0u);
                if (wl > 0u) send_raw_to_peer(ep, p, wire, wl);
                return;
            }
        }
    }
    if (*io_count < max_msgs) {
        net_rx_msg_t *m = &out_msgs[(*io_count)++];
        m->peer_idx = (pidx >= 0) ? (uint32_t)pidx : UINT32_MAX;
        m->from = *from;
        m->is_tcp = is_tcp;
        m->hdr = *hdr;
        if (hdr->payload_len > 0u) memcpy(m->payload, payload, hdr->payload_len);
    }
}

int net_ep_poll(net_endpoint_t *ep, uint32_t now_ms, net_rx_msg_t *out_msgs, int max_msgs) {
    if (!ep) return 0;
    pal_net_poll();
    int count = 0;

    /* 1. Accept pending TCP connections if server */
    if (ep->is_server) {
        pal_sock_t listens[2] = { ep->tcp_v4, ep->tcp_v6 };
        for (int l = 0; l < 2; l++) {
            if (listens[l] == PAL_INVALID_SOCK) continue;
            for (int a = 0; a < 8; a++) {
                bool wb = false;
                pal_addr_t paddr;
                pal_sock_t cs = pal_tcp_accept(listens[l], &paddr, &wb);
                if (cs == PAL_INVALID_SOCK) break;
                int pidx = alloc_peer(ep);
                if (pidx >= 0) {
                    ep->peers[pidx].addr = paddr;
                    ep->peers[pidx].is_tcp = true;
                    ep->peers[pidx].tcp_sock = cs;
                    ep->peers[pidx].last_rx_ms = now_ms;
                    ep->peers[pidx].rate_last_ms = now_ms;
                } else {
                    pal_sock_close(cs);
                }
            }
        }
    }

    /* 2. Pump UDP sockets (IPv4 & IPv6) */
    pal_sock_t usocks[2] = { ep->udp_v4, ep->udp_v6 };
    uint8_t rxbuf[ASHEN_MAX_PACKET_SZ];
    for (int u = 0; u < 2; u++) {
        if (usocks[u] == PAL_INVALID_SOCK) continue;
        for (int iter = 0; iter < 64 && count < max_msgs; iter++) {
            bool wb = false;
            pal_addr_t src;
            int n = pal_udp_recvfrom(usocks[u], rxbuf, sizeof(rxbuf), &src, &wb);
            if (n <= 0) break;
            wire_header_t hdr;
            const uint8_t *pay = NULL;
            if (!wire_decode_packet(rxbuf, (size_t)n, &hdr, &pay)) continue;
            int pidx = net_ep_find_peer_by_addr(ep, &src, false);
            if (pidx < 0 && ep->is_server && hdr.opcode == OP_HELLO) {
                pidx = alloc_peer(ep);
                if (pidx >= 0) {
                    ep->peers[pidx].addr = src;
                    ep->peers[pidx].is_tcp = false;
                    ep->peers[pidx].last_rx_ms = now_ms;
                    ep->peers[pidx].rate_last_ms = now_ms;
                }
            }
            handle_decoded_pkt(ep, pidx, &src, false, &hdr, pay, now_ms, out_msgs, &count, max_msgs);
        }
    }

    /* 3. Pump connected TCP peer stream framing & reliable UDP retransmits */
    for (size_t i = 0u; i < ep->peers_cap && count < max_msgs; i++) {
        net_peer_t *p = &ep->peers[i];
        if (!p->in_use) continue;

        if (p->is_tcp && p->tcp_sock != PAL_INVALID_SOCK) {
            for (int iter = 0; iter < 16 && count < max_msgs; iter++) {
                size_t space = sizeof(p->tcp_rx_buf) - p->tcp_rx_len;
                if (space == 0u) { net_ep_drop_peer(ep, (int)i); break; }
                bool wb = false;
                int n = pal_tcp_recv(p->tcp_sock, p->tcp_rx_buf + p->tcp_rx_len, space, &wb);
                if (n == 0 || (n < 0 && !wb)) {
                    /* Clean remote EOF or socket error/reset */
                    wire_header_t dh = { ASHEN_WIRE_MAGIC, 0u, OP_DISCONNECT, 0u, 0u, 0u, p->session_token, 0u, 0u };
                    if (count < max_msgs) {
                        net_rx_msg_t *m = &out_msgs[count++];
                        m->peer_idx = (uint32_t)i;
                        m->from = p->addr;
                        m->is_tcp = true;
                        m->hdr = dh;
                    }
                    net_ep_drop_peer(ep, (int)i);
                    break;
                }
                if (n < 0) break;
                p->tcp_rx_len += (size_t)n;
                while (p->tcp_rx_len >= 2u && count < max_msgs) {
                    uint16_t flen = ashen_rd_u16(p->tcp_rx_buf);
                    if (flen > ASHEN_MAX_PACKET_SZ || flen < WIRE_HDR_SIZE) {
                        net_ep_drop_peer(ep, (int)i);
                        break;
                    }
                    if (p->tcp_rx_len < 2u + (size_t)flen) break;
                    wire_header_t hdr;
                    const uint8_t *pay = NULL;
                    if (wire_decode_packet(p->tcp_rx_buf + 2u, flen, &hdr, &pay)) {
                        handle_decoded_pkt(ep, (int)i, &p->addr, true, &hdr, pay, now_ms, out_msgs, &count, max_msgs);
                    }
                    size_t remain = p->tcp_rx_len - (2u + (size_t)flen);
                    if (remain > 0u) memmove(p->tcp_rx_buf, p->tcp_rx_buf + 2u + flen, remain);
                    p->tcp_rx_len = remain;
                }
            }
            if (!p->in_use) continue;
        }

        /* Retransmit unacked reliable UDP packets */
        if (!p->is_tcp && p->rel_queue.count > 0u) {
            uint32_t rto = (uint32_t)ASHEN_CLAMP(p->rtt_ms * 1.8f, 80.0f, 900.0f);
            rel_entry_t *arr = (rel_entry_t *)p->rel_queue.data;
            size_t ri = 0u;
            while (ri < p->rel_queue.count) {
                if (now_ms - arr[ri].last_tx_ms >= rto) {
                    if (arr[ri].retries >= 12u) {
                        ashen_vec_swap_remove(&p->rel_queue, ri);
                        arr = (rel_entry_t *)p->rel_queue.data;
                        continue;
                    }
                    wire_header_t rh = {
                        ASHEN_WIRE_MAGIC, WIRE_FLAG_RELIABLE, arr[ri].opcode,
                        arr[ri].seq, p->remote_seq, p->remote_ack_bits,
                        arr[ri].token, arr[ri].len, 0u
                    };
                    uint8_t wire[ASHEN_MAX_PACKET_SZ];
                    size_t wl = wire_encode_packet(wire, sizeof(wire), &rh, arr[ri].data, arr[ri].len);
                    if (wl > 0u) send_raw_to_peer(ep, p, wire, wl);
                    arr[ri].last_tx_ms = now_ms;
                    arr[ri].retries++;
                }
                ri++;
            }
        }
    }

    return count;
}
