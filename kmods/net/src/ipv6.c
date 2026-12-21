#include <net/ipv6.h>
#include <net/ipv4.h>
#include <net/ethernet.h>
#include <net/loopback.h>
#include <net/net_state.h>
#include <net/udp.h>
#include <net/tcp.h>
#include <driver/net/rtl8139.h>
#include <memory/kmalloc.h>
#include <string.h>
#include <stdio.h>

bool ip6_is_zero(const ip6_addr_t *a) {
    if (!a) return true;
    for (int i = 0; i < 16; i++) {
        if (a->addr[i] != 0u) return false;
    }
    return true;
}

bool ip6_is_loopback(const ip6_addr_t *a) {
    if (!a) return false;
    for (int i = 0; i < 15; i++) {
        if (a->addr[i] != 0u) return false;
    }
    return a->addr[15] == 1u;
}

bool ip6_is_multicast(const ip6_addr_t *a) {
    return a && a->addr[0] == 0xFFu;
}

bool ip6_is_link_local(const ip6_addr_t *a) {
    return a && a->addr[0] == 0xFEu && (a->addr[1] & 0xC0u) == 0x80u;
}

bool ip6_eq(const ip6_addr_t *a, const ip6_addr_t *b) {
    if (!a || !b) return false;
    return memcmp(a->addr, b->addr, 16u) == 0;
}

void ip6_copy(ip6_addr_t *dst, const ip6_addr_t *src) {
    if (!dst || !src) return;
    memcpy(dst->addr, src->addr, 16u);
}

void ip6_set_loopback(ip6_addr_t *a) {
    if (!a) return;
    memset(a->addr, 0, 16u);
    a->addr[15] = 1u;
}

void ip6_set_any(ip6_addr_t *a) {
    if (!a) return;
    memset(a->addr, 0, 16u);
}

void ip6_make_eui64(ip6_addr_t *out, const uint8_t mac[6]) {
    if (!out || !mac) return;
    memset(out->addr, 0, 16u);
    out->addr[0] = 0xFEu;
    out->addr[1] = 0x80u;
    out->addr[8]  = mac[0] ^ 0x02u;
    out->addr[9]  = mac[1];
    out->addr[10] = mac[2];
    out->addr[11] = 0xFFu;
    out->addr[12] = 0xFEu;
    out->addr[13] = mac[3];
    out->addr[14] = mac[4];
    out->addr[15] = mac[5];
}

void ip6_to_str(const ip6_addr_t *ip, char *buf, size_t size) {
    if (!buf || size == 0u) return;
    if (!ip) {
        snprintf(buf, size, "::");
        return;
    }

    uint16_t words[8];
    for (int i = 0; i < 8; i++) {
        words[i] = (uint16_t)(((uint16_t)ip->addr[i * 2] << 8) | ip->addr[i * 2 + 1]);
    }

    /* RFC 5952 longest zero-run selection */
    int best_start = -1, best_len = 0;
    int cur_start = -1, cur_len = 0;
    for (int i = 0; i < 8; i++) {
        if (words[i] == 0u) {
            if (cur_start < 0) {
                cur_start = i;
                cur_len = 1;
            } else {
                cur_len++;
            }
            if (cur_len > best_len) {
                best_start = cur_start;
                best_len = cur_len;
            }
        } else {
            cur_start = -1;
            cur_len = 0;
        }
    }
    if (best_len < 2) {
        best_start = -1;
        best_len = 0;
    }

    size_t pos = 0u;
    for (int i = 0; i < 8 && pos + 1u < size;) {
        if (i == best_start) {
            int rem = (int)(size - pos);
            int n = snprintf(buf + pos, (size_t)rem, "::");
            if (n > 0) pos += ((size_t)n < size - pos) ? (size_t)n : (size - pos - 1u);
            i += best_len;
            continue;
        }
        int rem = (int)(size - pos);
        int n = snprintf(buf + pos, (size_t)rem, "%x", (unsigned int)words[i]);
        if (n > 0) pos += ((size_t)n < size - pos) ? (size_t)n : (size - pos - 1u);
        i++;
        if (i < 8 && i != best_start && pos + 1u < size) {
            buf[pos++] = ':';
        }
    }
    buf[(pos < size) ? pos : (size - 1u)] = '\0';
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

bool str_to_ip6(const char *str, ip6_addr_t *out_ip) {
    if (!str || !out_ip || *str == '\0') return false;

    uint16_t head[8];
    uint16_t tail[8];
    int head_cnt = 0;
    int tail_cnt = 0;
    bool seen_double = false;

    const char *p = str;
    if (p[0] == ':' && p[1] == ':') {
        seen_double = true;
        p += 2;
        if (*p == '\0') {
            memset(out_ip->addr, 0, 16u);
            return true;
        }
    } else if (p[0] == ':') {
        return false;
    }

    while (*p != '\0') {
        if (*p == '%') break; /* strip zone id like %eth0 */
        int hv = hex_val(*p);
        if (hv < 0) return false;

        uint32_t val = 0u;
        int digits = 0;
        while (*p && hex_val(*p) >= 0) {
            val = (val << 4) | (uint32_t)hex_val(*p);
            digits++;
            if (digits > 4) return false;
            p++;
        }

        if (!seen_double) {
            if (head_cnt >= 8) return false;
            head[head_cnt++] = (uint16_t)val;
        } else {
            if (head_cnt + tail_cnt >= 7) return false;
            tail[tail_cnt++] = (uint16_t)val;
        }

        if (*p == '\0' || *p == '%') break;
        if (*p != ':') return false;
        p++;
        if (*p == ':') {
            if (seen_double) return false;
            seen_double = true;
            p++;
            if (*p == '\0' || *p == '%') break;
        } else if (*p == '\0' || *p == '%') {
            return false;
        }
    }

    int total = head_cnt + tail_cnt;
    if (seen_double) {
        if (total >= 8) return false;
    } else {
        if (total != 8) return false;
    }

    uint16_t full[8];
    memset(full, 0, sizeof(full));
    for (int i = 0; i < head_cnt; i++) full[i] = head[i];
    for (int i = 0; i < tail_cnt; i++) full[8 - tail_cnt + i] = tail[i];

    for (int i = 0; i < 8; i++) {
        out_ip->addr[i * 2]     = (uint8_t)(full[i] >> 8);
        out_ip->addr[i * 2 + 1] = (uint8_t)(full[i] & 0xFFu);
    }
    return true;
}

uint16_t ip6_pseudo_checksum(const ip6_addr_t *src, const ip6_addr_t *dst,
                             uint8_t next_hdr, const void *payload, uint16_t len) {
    uint32_t sum = 0u;

    for (int i = 0; i < 16; i += 2) {
        uint16_t w = (uint16_t)(((uint16_t)src->addr[i] << 8) | src->addr[i + 1]);
        sum += htons(w);
    }
    for (int i = 0; i < 16; i += 2) {
        uint16_t w = (uint16_t)(((uint16_t)dst->addr[i] << 8) | dst->addr[i + 1]);
        sum += htons(w);
    }

    uint32_t upper_len = htonl((uint32_t)len);
    const uint16_t *ulp = (const uint16_t *)&upper_len;
    sum += ulp[0];
    sum += ulp[1];

    uint32_t nh = htonl((uint32_t)next_hdr);
    const uint16_t *nhp = (const uint16_t *)&nh;
    sum += nhp[0];
    sum += nhp[1];

    const uint16_t *p = (const uint16_t *)payload;
    size_t rem = len;
    while (rem > 1u) {
        sum += *p++;
        rem -= 2u;
    }
    if (rem == 1u) {
        sum += *(const uint8_t *)p;
    }

    while (sum >> 16) {
        sum = (sum & 0xFFFFu) + (sum >> 16);
    }
    return (uint16_t)(~sum);
}

void ipv6_init(void) {
    net_shared_ctx_t *ctx = net_get_shared_context();
    memset(&ctx->if6, 0, sizeof(ctx->if6));
    icmpv6_init();
}

void ipv6_configure_from_mac(const uint8_t *mac, size_t mac_len) {
    net_shared_ctx_t *ctx = net_get_shared_context();
    if (!ctx || !mac || mac_len < 6u) return;
    ip6_make_eui64(&ctx->if6.link_local, mac);
    ctx->if6.has_link_local = true;
    ctx->if6.link_up = true;
    if (ctx->if6.prefix_len == 0u) {
        ctx->if6.prefix_len = 64u;
    }

    char ll_str[48];
    ip6_to_str(&ctx->if6.link_local, ll_str, sizeof(ll_str));
    printf("[ipv6] Configured link-local address: %s/64\n", ll_str);
}

net_if6_t *net_get_interface6(void) {
    net_shared_ctx_t *ctx = net_get_shared_context();
    if (!ctx || ctx->magic != NET_SHARED_MAGIC) return NULL;
    return &ctx->if6;
}

void net_set_ip6(const ip6_addr_t *global_ip, uint8_t prefix_len,
                 const ip6_addr_t *gateway, const ip6_addr_t *dns) {
    net_if6_t *if6 = net_get_interface6();
    if (!if6) return;
    if (global_ip && !ip6_is_zero(global_ip)) {
        ip6_copy(&if6->global_ip, global_ip);
        if6->has_global = true;
        if6->prefix_len = (prefix_len > 0u && prefix_len <= 128u) ? prefix_len : 64u;
    }
    if (gateway && !ip6_is_zero(gateway)) {
        ip6_copy(&if6->gateway, gateway);
    }
    if (dns && !ip6_is_zero(dns)) {
        ip6_copy(&if6->dns, dns);
    }
}

const ip6_addr_t *ip6_select_src(const ip6_addr_t *dst) {
    static ip6_addr_t s_lo;
    ip6_set_loopback(&s_lo);
    if (dst && ip6_is_loopback(dst)) {
        return &s_lo;
    }
    net_if6_t *if6 = net_get_interface6();
    if (!if6) return &s_lo;
    if (dst && (ip6_is_link_local(dst) || ip6_is_multicast(dst))) {
        if (if6->has_link_local) return &if6->link_local;
    }
    if (if6->has_global) return &if6->global_ip;
    if (if6->has_link_local) return &if6->link_local;
    return &s_lo;
}

bool ip6_is_local_addr(const ip6_addr_t *addr) {
    if (!addr) return false;
    if (ip6_is_loopback(addr)) return true;
    net_if6_t *if6 = net_get_interface6();
    if (!if6) return false;
    if (if6->has_link_local && ip6_eq(addr, &if6->link_local)) return true;
    if (if6->has_global && ip6_eq(addr, &if6->global_ip)) return true;

    /* Accept Solicited-Node Multicast for our addresses + All-Nodes ff02::1 */
    if (addr->addr[0] == 0xFFu && addr->addr[1] == 0x02u) {
        bool all_nodes = true;
        for (int i = 2; i < 15; i++) {
            if (addr->addr[i] != 0u) { all_nodes = false; break; }
        }
        if (all_nodes && addr->addr[15] == 0x01u) return true;

        /* ff02::1:ffXX:XXXX */
        if (addr->addr[2] == 0u && addr->addr[3] == 0u && addr->addr[4] == 0u &&
            addr->addr[5] == 0u && addr->addr[6] == 0u && addr->addr[7] == 0u &&
            addr->addr[8] == 0u && addr->addr[9] == 0u && addr->addr[10] == 0u &&
            addr->addr[11] == 0x01u && addr->addr[12] == 0xFFu) {
            if (if6->has_link_local &&
                memcmp(&addr->addr[13], &if6->link_local.addr[13], 3u) == 0) {
                return true;
            }
            if (if6->has_global &&
                memcmp(&addr->addr[13], &if6->global_ip.addr[13], 3u) == 0) {
                return true;
            }
        }
    }
    return false;
}

static bool ip6_same_prefix(const ip6_addr_t *a, const ip6_addr_t *b, uint8_t prefix_len) {
    if (prefix_len == 0u) return false;
    if (prefix_len > 128u) prefix_len = 128u;
    uint8_t full_bytes = (uint8_t)(prefix_len / 8u);
    uint8_t rem_bits   = (uint8_t)(prefix_len % 8u);
    if (full_bytes > 0u && memcmp(a->addr, b->addr, full_bytes) != 0) return false;
    if (rem_bits > 0u) {
        uint8_t mask = (uint8_t)(0xFFu << (8u - rem_bits));
        if ((a->addr[full_bytes] & mask) != (b->addr[full_bytes] & mask)) return false;
    }
    return true;
}

int ip6_send(const ip6_addr_t *src_opt, const ip6_addr_t *dst,
             uint8_t next_hdr, uint8_t hop_limit, const void *payload, uint16_t len) {
    if (!dst || (!payload && len > 0u)) return -1;
    if ((size_t)len > 65535u - sizeof(ip6_header_t)) return -1;

    const ip6_addr_t *src = (src_opt && !ip6_is_zero(src_opt)) ? src_opt : ip6_select_src(dst);
    size_t total_len = sizeof(ip6_header_t) + (size_t)len;
    uint8_t *pkt = (uint8_t *)kmalloc(total_len);
    if (!pkt) return -1;

    ip6_header_t *hdr = (ip6_header_t *)pkt;
    hdr->ver_tc_flow = htonl(0x60000000u);
    hdr->payload_len = htons(len);
    hdr->next_header = next_hdr;
    hdr->hop_limit   = hop_limit ? hop_limit : 64u;
    memcpy(hdr->src_ip, src->addr, 16u);
    memcpy(hdr->dst_ip, dst->addr, 16u);
    if (payload && len > 0u) {
        memcpy(pkt + sizeof(ip6_header_t), payload, len);
    }

    if (ip6_is_loopback(dst)) {
        int rc = loopback_send(pkt, (uint16_t)total_len);
        kfree(pkt);
        return rc;
    }

    net_if6_t *if6 = net_get_interface6();
    if (!if6 || !if6->link_up) {
        kfree(pkt);
        return -1;
    }

    mac_addr_t dst_mac;
    mac_init(&dst_mac);

    if (ip6_is_multicast(dst)) {
        uint8_t mcast_mac[6] = {
            0x33u, 0x33u, dst->addr[12], dst->addr[13], dst->addr[14], dst->addr[15]
        };
        mac_set(&dst_mac, mcast_mac, 6u);
    } else {
        ip6_addr_t next_hop;
        if (ip6_is_link_local(dst) ||
            (if6->has_global && ip6_same_prefix(&if6->global_ip, dst, if6->prefix_len))) {
            ip6_copy(&next_hop, dst);
        } else if (!ip6_is_zero(&if6->gateway)) {
            ip6_copy(&next_hop, &if6->gateway);
        } else {
            ip6_copy(&next_hop, dst);
        }

        if (!ndp_resolve(&next_hop, &dst_mac, 1000u)) {
            mac_free(&dst_mac);
            kfree(pkt);
            return -2;
        }
    }

    int rc = eth_send(&dst_mac, ETHERTYPE_IPV6, pkt, (uint16_t)total_len);
    mac_free(&dst_mac);
    kfree(pkt);
    return rc;
}

void ip6_receive(const void *packet, uint16_t len) {
    if (!packet || len < sizeof(ip6_header_t)) return;

    const ip6_header_t *hdr = (const ip6_header_t *)packet;
    uint32_t vtf = ntohl(hdr->ver_tc_flow);
    if ((vtf >> 28) != 6u) return;

    uint16_t plen = ntohs(hdr->payload_len);
    if ((uint32_t)plen + sizeof(ip6_header_t) > (uint32_t)len) return;

    ip6_addr_t src_ip, dst_ip;
    memcpy(src_ip.addr, hdr->src_ip, 16u);
    memcpy(dst_ip.addr, hdr->dst_ip, 16u);

    if (!ip6_is_local_addr(&dst_ip)) return;

    const uint8_t *payload = (const uint8_t *)packet + sizeof(ip6_header_t);
    uint8_t nh = hdr->next_header;

    if (nh == IPPROTO_ICMPV6) {
        icmpv6_receive(&src_ip, &dst_ip, hdr->hop_limit, payload, plen);
    } else if (nh == IPPROTO_UDP) {
        udp_receive_v6(&src_ip, &dst_ip, payload, plen);
    } else if (nh == IPPROTO_TCP) {
        tcp_receive_v6(src_ip.addr, dst_ip.addr, payload, plen,
                       rtl8139_get_hw_mss(), 1000u, 8000u, 5u, 2000u);
    }
}
