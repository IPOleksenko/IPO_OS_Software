#include <net/ipv6.h>
#include <net/net_state.h>
#include <net/net_lock.h>
#include <net/net.h>
#include <system/timer.h>
#include <system/state.h>
#include <memory/kmalloc.h>
#include <string.h>
#include <stdio.h>

#define ICMPV6_ECHO_REQUEST 128u
#define ICMPV6_ECHO_REPLY   129u
#define ICMPV6_RS           133u
#define ICMPV6_RA           134u
#define ICMPV6_NS           135u
#define ICMPV6_NA           136u

typedef struct {
    uint8_t  type;
    uint8_t  code;
    uint16_t checksum;
} __attribute__((packed)) icmp6_hdr_t;

typedef struct {
    uint8_t  type;
    uint8_t  code;
    uint16_t checksum;
    uint16_t id;
    uint16_t seq;
} __attribute__((packed)) icmp6_echo_hdr_t;

typedef struct {
    uint8_t  type;
    uint8_t  code;
    uint16_t checksum;
    uint32_t reserved;
    uint8_t  target[16];
} __attribute__((packed)) icmp6_ns_na_t;

typedef struct {
    uint8_t  type;
    uint8_t  code;
    uint16_t checksum;
    uint32_t flags_or_reserved;
} __attribute__((packed)) icmp6_ra_rs_t;

void icmpv6_init(void) {
    net_shared_ctx_t *ctx = net_get_shared_context();
    if (!ctx) return;
    if (ctx->ndp_table && ctx->ndp_table_capacity > 0u) {
        for (size_t i = 0; i < ctx->ndp_table_capacity; i++) {
            mac_free(&ctx->ndp_table[i].mac);
        }
        memset(ctx->ndp_table, 0, ctx->ndp_table_capacity * sizeof(*ctx->ndp_table));
    }
    if (ctx->icmp6_queue && ctx->icmp6_queue_capacity > 0u) {
        memset(ctx->icmp6_queue, 0, ctx->icmp6_queue_capacity * sizeof(*ctx->icmp6_queue));
    }
}

void ndp_update(const ip6_addr_t *ip, const uint8_t *mac, size_t mac_len) {
    if (!ip || !mac || mac_len < 6u) return;
    net_shared_ctx_t *ctx = net_get_shared_context();
    if (!ctx) return;

    if (!ctx->ndp_table || ctx->ndp_table_capacity == 0u) {
        size_t cap = 32u;
        ctx->ndp_table = (ndp_entry_t *)kmalloc(cap * sizeof(ndp_entry_t));
        if (!ctx->ndp_table) return;
        memset(ctx->ndp_table, 0, cap * sizeof(ndp_entry_t));
        ctx->ndp_table_capacity = cap;
    }

    uint32_t now = timer_millis();
    size_t empty_idx = ctx->ndp_table_capacity;
    size_t oldest_idx = 0u;
    uint32_t oldest_ms = UINT32_MAX;

    for (size_t i = 0; i < ctx->ndp_table_capacity; i++) {
        if (ctx->ndp_table[i].in_use) {
            if (ip6_eq(&ctx->ndp_table[i].ip, ip)) {
                mac_set(&ctx->ndp_table[i].mac, mac, mac_len);
                ctx->ndp_table[i].last_seen_ms = now;
                return;
            }
            if (ctx->ndp_table[i].last_seen_ms < oldest_ms) {
                oldest_ms = ctx->ndp_table[i].last_seen_ms;
                oldest_idx = i;
            }
        } else if (empty_idx == ctx->ndp_table_capacity) {
            empty_idx = i;
        }
    }

    size_t slot = (empty_idx < ctx->ndp_table_capacity) ? empty_idx : oldest_idx;
    ip6_copy(&ctx->ndp_table[slot].ip, ip);
    mac_init(&ctx->ndp_table[slot].mac);
    mac_set(&ctx->ndp_table[slot].mac, mac, mac_len);
    ctx->ndp_table[slot].last_seen_ms = now;
    ctx->ndp_table[slot].in_use = true;
}

static bool ndp_lookup(const ip6_addr_t *ip, mac_addr_t *out_mac) {
    net_shared_ctx_t *ctx = net_get_shared_context();
    if (!ctx || !ctx->ndp_table) return false;
    uint32_t now = timer_millis();
    for (size_t i = 0; i < ctx->ndp_table_capacity; i++) {
        if (ctx->ndp_table[i].in_use && ip6_eq(&ctx->ndp_table[i].ip, ip)) {
            if (now - ctx->ndp_table[i].last_seen_ms > 60000u) {
                ctx->ndp_table[i].in_use = false;
                return false;
            }
            mac_copy(out_mac, &ctx->ndp_table[i].mac);
            return true;
        }
    }
    return false;
}

void icmpv6_send_ns(const ip6_addr_t *target) {
    if (!target) return;
    net_if_t *nif4 = net_get_interface();
    if (!nif4 || !nif4->link_up) return;
    const uint8_t *my_mac = mac_get_bytes(&nif4->mac);
    if (!my_mac || mac_get_len(&nif4->mac) < 6u) return;

    /* Solicited-node multicast ff02::1:ffXX:XXXX */
    ip6_addr_t mcast;
    memset(mcast.addr, 0, 16u);
    mcast.addr[0]  = 0xFFu;
    mcast.addr[1]  = 0x02u;
    mcast.addr[11] = 0x01u;
    mcast.addr[12] = 0xFFu;
    mcast.addr[13] = target->addr[13];
    mcast.addr[14] = target->addr[14];
    mcast.addr[15] = target->addr[15];

    uint8_t pkt[sizeof(icmp6_ns_na_t) + 8u];
    memset(pkt, 0, sizeof(pkt));
    icmp6_ns_na_t *ns = (icmp6_ns_na_t *)pkt;
    ns->type = ICMPV6_NS;
    ns->code = 0u;
    memcpy(ns->target, target->addr, 16u);

    /* Option 1: Source Link-Layer Address */
    uint8_t *opt = pkt + sizeof(icmp6_ns_na_t);
    opt[0] = 1u;
    opt[1] = 1u; /* 8 bytes */
    memcpy(opt + 2, my_mac, 6u);

    const ip6_addr_t *src = ip6_select_src(&mcast);
    ns->checksum = ip6_pseudo_checksum(src, &mcast, IPPROTO_ICMPV6, pkt, (uint16_t)sizeof(pkt));
    ip6_send(src, &mcast, IPPROTO_ICMPV6, 255u, pkt, (uint16_t)sizeof(pkt));
}

void icmpv6_send_rs(void) {
    net_if_t *nif4 = net_get_interface();
    if (!nif4 || !nif4->link_up) return;
    const uint8_t *my_mac = mac_get_bytes(&nif4->mac);
    if (!my_mac || mac_get_len(&nif4->mac) < 6u) return;

    ip6_addr_t all_routers;
    memset(all_routers.addr, 0, 16u);
    all_routers.addr[0]  = 0xFFu;
    all_routers.addr[1]  = 0x02u;
    all_routers.addr[15] = 0x02u;

    uint8_t pkt[sizeof(icmp6_ra_rs_t) + 8u];
    memset(pkt, 0, sizeof(pkt));
    icmp6_ra_rs_t *rs = (icmp6_ra_rs_t *)pkt;
    rs->type = ICMPV6_RS;
    uint8_t *opt = pkt + sizeof(icmp6_ra_rs_t);
    opt[0] = 1u;
    opt[1] = 1u;
    memcpy(opt + 2, my_mac, 6u);

    const ip6_addr_t *src = ip6_select_src(&all_routers);
    rs->checksum = ip6_pseudo_checksum(src, &all_routers, IPPROTO_ICMPV6, pkt, (uint16_t)sizeof(pkt));
    ip6_send(src, &all_routers, IPPROTO_ICMPV6, 255u, pkt, (uint16_t)sizeof(pkt));
}

static void icmpv6_send_na(const ip6_addr_t *dst, const ip6_addr_t *target, bool solicited) {
    net_if_t *nif4 = net_get_interface();
    if (!nif4 || !nif4->link_up) return;
    const uint8_t *my_mac = mac_get_bytes(&nif4->mac);
    if (!my_mac || mac_get_len(&nif4->mac) < 6u) return;

    uint8_t pkt[sizeof(icmp6_ns_na_t) + 8u];
    memset(pkt, 0, sizeof(pkt));
    icmp6_ns_na_t *na = (icmp6_ns_na_t *)pkt;
    na->type = ICMPV6_NA;
    na->code = 0u;
    uint32_t flags = (1u << 29); /* Override */
    if (solicited) flags |= (1u << 30);
    na->reserved = htonl(flags);
    memcpy(na->target, target->addr, 16u);

    /* Option 2: Target Link-Layer Address */
    uint8_t *opt = pkt + sizeof(icmp6_ns_na_t);
    opt[0] = 2u;
    opt[1] = 1u;
    memcpy(opt + 2, my_mac, 6u);

    na->checksum = ip6_pseudo_checksum(target, dst, IPPROTO_ICMPV6, pkt, (uint16_t)sizeof(pkt));
    ip6_send(target, dst, IPPROTO_ICMPV6, 255u, pkt, (uint16_t)sizeof(pkt));
}

bool ndp_resolve(const ip6_addr_t *target, mac_addr_t *out_mac, uint32_t timeout_ms) {
    if (!target || !out_mac) return false;
    if (ndp_lookup(target, out_mac)) return true;

    icmpv6_send_ns(target);
    uint32_t start = timer_millis();
    uint32_t last_tx = start;
    while (timer_millis() - start < timeout_ms) {
        if (system_is_interrupted()) return false;
        net_poll();
        if (ndp_lookup(target, out_mac)) return true;
        if (timer_millis() - last_tx >= 250u) {
            icmpv6_send_ns(target);
            last_tx = timer_millis();
        }
        net_lock_yield_sleep();
    }
    return false;
}

int icmpv6_send_echo(const ip6_addr_t *dst, uint16_t id, uint16_t seq,
                     const void *payload, uint16_t len) {
    if (!dst || (!payload && len > 0u)) return -1;
    if ((size_t)len > 65535u - sizeof(ip6_header_t) - sizeof(icmp6_echo_hdr_t)) return -1;

    uint16_t total = (uint16_t)(sizeof(icmp6_echo_hdr_t) + len);
    uint8_t *pkt = (uint8_t *)kmalloc(total);
    if (!pkt) return -1;

    icmp6_echo_hdr_t *eh = (icmp6_echo_hdr_t *)pkt;
    eh->type = ICMPV6_ECHO_REQUEST;
    eh->code = 0u;
    eh->checksum = 0u;
    eh->id = htons(id);
    eh->seq = htons(seq);
    if (payload && len > 0u) {
        memcpy(pkt + sizeof(icmp6_echo_hdr_t), payload, len);
    }

    const ip6_addr_t *src = ip6_select_src(dst);
    eh->checksum = ip6_pseudo_checksum(src, dst, IPPROTO_ICMPV6, pkt, total);
    int rc = ip6_send(src, dst, IPPROTO_ICMPV6, 64u, pkt, total);
    kfree(pkt);
    return rc;
}

bool icmpv6_poll_reply(uint16_t id, uint16_t seq, icmp6_echo_reply_t *out_reply, uint32_t timeout_ms) {
    if (!out_reply) return false;
    uint32_t start = timer_millis();
    for (;;) {
        net_poll();
        net_shared_ctx_t *ctx = net_get_shared_context();
        if (ctx && ctx->icmp6_queue) {
            for (size_t i = 0; i < ctx->icmp6_queue_capacity; i++) {
                if (ctx->icmp6_queue[i].valid &&
                    ctx->icmp6_queue[i].id == id &&
                    ctx->icmp6_queue[i].seq == seq) {
                    *out_reply = ctx->icmp6_queue[i];
                    ctx->icmp6_queue[i].valid = false;
                    return true;
                }
            }
        }
        if (timeout_ms == 0u || (timer_millis() - start >= timeout_ms)) break;
        if (system_is_interrupted()) break;
        net_lock_yield_sleep();
    }
    return false;
}

static void queue_icmp6_reply(const ip6_addr_t *src, uint8_t hop_limit,
                              uint16_t id, uint16_t seq, uint16_t dlen) {
    net_shared_ctx_t *ctx = net_get_shared_context();
    if (!ctx) return;
    if (!ctx->icmp6_queue || ctx->icmp6_queue_capacity == 0u) {
        size_t cap = 16u;
        ctx->icmp6_queue = (icmp6_echo_reply_t *)kmalloc(cap * sizeof(icmp6_echo_reply_t));
        if (!ctx->icmp6_queue) return;
        memset(ctx->icmp6_queue, 0, cap * sizeof(icmp6_echo_reply_t));
        ctx->icmp6_queue_capacity = cap;
        ctx->icmp6_q_idx = 0u;
    }
    size_t idx = ctx->icmp6_q_idx % ctx->icmp6_queue_capacity;
    ctx->icmp6_q_idx++;
    ctx->icmp6_queue[idx].id = id;
    ctx->icmp6_queue[idx].seq = seq;
    ctx->icmp6_queue[idx].type = ICMPV6_ECHO_REPLY;
    ctx->icmp6_queue[idx].code = 0u;
    ctx->icmp6_queue[idx].hop_limit = hop_limit;
    ip6_copy(&ctx->icmp6_queue[idx].src_ip, src);
    ctx->icmp6_queue[idx].data_len = dlen;
    ctx->icmp6_queue[idx].valid = true;
}

void icmpv6_receive(const ip6_addr_t *src, const ip6_addr_t *dst, uint8_t hop_limit,
                    const void *data, uint16_t len) {
    if (!src || !dst || !data || len < sizeof(icmp6_hdr_t)) return;

    if (ip6_pseudo_checksum(src, dst, IPPROTO_ICMPV6, data, len) != 0u) {
        return;
    }

    const icmp6_hdr_t *hdr = (const icmp6_hdr_t *)data;
    const uint8_t *bytes = (const uint8_t *)data;

    if (hdr->type == ICMPV6_ECHO_REQUEST && len >= sizeof(icmp6_echo_hdr_t)) {
        uint8_t *rep = (uint8_t *)kmalloc(len);
        if (!rep) return;
        memcpy(rep, data, len);
        icmp6_echo_hdr_t *eh = (icmp6_echo_hdr_t *)rep;
        eh->type = ICMPV6_ECHO_REPLY;
        eh->checksum = 0u;
        const ip6_addr_t *rsrc = ip6_is_multicast(dst) ? ip6_select_src(src) : dst;
        eh->checksum = ip6_pseudo_checksum(rsrc, src, IPPROTO_ICMPV6, rep, len);
        ip6_send(rsrc, src, IPPROTO_ICMPV6, 64u, rep, len);
        kfree(rep);
        return;
    }

    if (hdr->type == ICMPV6_ECHO_REPLY && len >= sizeof(icmp6_echo_hdr_t)) {
        const icmp6_echo_hdr_t *eh = (const icmp6_echo_hdr_t *)data;
        queue_icmp6_reply(src, hop_limit, ntohs(eh->id), ntohs(eh->seq),
                          (uint16_t)(len - sizeof(icmp6_echo_hdr_t)));
        return;
    }

    if (hdr->type == ICMPV6_NS && len >= sizeof(icmp6_ns_na_t)) {
        const icmp6_ns_na_t *ns = (const icmp6_ns_na_t *)data;
        ip6_addr_t target;
        memcpy(target.addr, ns->target, 16u);

        /* Record Source Link-Layer Address option (type 1) if present */
        size_t off = sizeof(icmp6_ns_na_t);
        while (off + 2u <= len) {
            uint8_t otype = bytes[off];
            uint8_t olen8 = bytes[off + 1u];
            if (olen8 == 0u || off + (size_t)olen8 * 8u > len) break;
            if (otype == 1u && olen8 == 1u && !ip6_is_zero(src)) {
                ndp_update(src, bytes + off + 2u, 6u);
            }
            off += (size_t)olen8 * 8u;
        }

        net_if6_t *if6 = net_get_interface6();
        if (if6 && ((if6->has_link_local && ip6_eq(&target, &if6->link_local)) ||
                    (if6->has_global && ip6_eq(&target, &if6->global_ip)))) {
            ip6_addr_t rep_dst;
            bool solicited = !ip6_is_zero(src);
            if (solicited) {
                ip6_copy(&rep_dst, src);
            } else {
                memset(rep_dst.addr, 0, 16u);
                rep_dst.addr[0] = 0xFFu; rep_dst.addr[1] = 0x02u; rep_dst.addr[15] = 0x01u;
            }
            icmpv6_send_na(&rep_dst, &target, solicited);
        }
        return;
    }

    if (hdr->type == ICMPV6_NA && len >= sizeof(icmp6_ns_na_t)) {
        const icmp6_ns_na_t *na = (const icmp6_ns_na_t *)data;
        ip6_addr_t target;
        memcpy(target.addr, na->target, 16u);
        size_t off = sizeof(icmp6_ns_na_t);
        while (off + 2u <= len) {
            uint8_t otype = bytes[off];
            uint8_t olen8 = bytes[off + 1u];
            if (olen8 == 0u || off + (size_t)olen8 * 8u > len) break;
            if (otype == 2u && olen8 == 1u) {
                ndp_update(&target, bytes + off + 2u, 6u);
            }
            off += (size_t)olen8 * 8u;
        }
        return;
    }

    if (hdr->type == ICMPV6_RA && len >= 16u) {
        /* Router Advertisement: SLAAC Prefix Information (opt 3) & RDNSS (opt 25) */
        net_if6_t *if6 = net_get_interface6();
        if (!if6) return;
        if (!ip6_is_zero(src)) {
            ip6_copy(&if6->gateway, src);
        }
        size_t off = 16u;
        while (off + 2u <= len) {
            uint8_t otype = bytes[off];
            uint8_t olen8 = bytes[off + 1u];
            if (olen8 == 0u || off + (size_t)olen8 * 8u > len) break;
            if (otype == 1u && olen8 == 1u && !ip6_is_zero(src)) {
                ndp_update(src, bytes + off + 2u, 6u);
            } else if (otype == 3u && olen8 == 4u) {
                /* Prefix Information Option (32 bytes) */
                uint8_t plen = bytes[off + 2u];
                uint8_t pflags = bytes[off + 3u];
                if ((pflags & 0x40u) && plen == 64u && if6->has_link_local && !if6->has_global) {
                    memcpy(if6->global_ip.addr, bytes + off + 16u, 8u);
                    memcpy(if6->global_ip.addr + 8u, if6->link_local.addr + 8u, 8u);
                    if6->prefix_len = 64u;
                    if6->has_global = true;
                    char gstr[48];
                    ip6_to_str(&if6->global_ip, gstr, sizeof(gstr));
                    printf("[ipv6] SLAAC configured global address: %s/64\n", gstr);
                }
            } else if (otype == 25u && olen8 >= 3u) {
                /* RDNSS */
                memcpy(if6->dns.addr, bytes + off + 8u, 16u);
            }
            off += (size_t)olen8 * 8u;
        }
    }
}
