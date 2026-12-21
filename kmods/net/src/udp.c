#include <net/udp.h>
#include <net/net_state.h>
#include <net/ipv4.h>
#include <net/ipv6.h>
#include <net/dns.h>
#include <net/dhcp.h>
#include <net/socket.h>
#include <driver/net/rtl8139.h>
#include <string.h>
#include <memory/kmalloc.h>

typedef struct {
    uint32_t src_ip;
    uint32_t dst_ip;
    uint8_t  zero;
    uint8_t  protocol;
    uint16_t udp_length;
} __attribute__((packed)) udp4_pseudo_hdr_t;

static uint16_t udp4_checksum(ip4_addr_t src_ip, ip4_addr_t dst_ip, const void *seg, uint16_t seg_len) {
    udp4_pseudo_hdr_t ph;
    ph.src_ip = htonl(src_ip);
    ph.dst_ip = htonl(dst_ip);
    ph.zero = 0u;
    ph.protocol = IPPROTO_UDP;
    ph.udp_length = htons(seg_len);

    uint32_t sum = 0u;
    const uint16_t *p = (const uint16_t *)&ph;
    for (size_t i = 0; i < sizeof(ph) / 2u; i++) {
        sum += *p++;
    }
    const uint16_t *s = (const uint16_t *)seg;
    size_t rem = seg_len;
    while (rem > 1u) {
        sum += *s++;
        rem -= 2u;
    }
    if (rem == 1u) {
        sum += *(const uint8_t *)s;
    }
    while (sum >> 16) {
        sum = (sum & 0xFFFFu) + (sum >> 16);
    }
    uint16_t csum = (uint16_t)(~sum);
    return (csum == 0u) ? 0xFFFFu : csum;
}

void udp_init(void) {
    net_shared_ctx_t *ctx = net_get_shared_context();
    if (ctx->udp_table_capacity > 0 && ctx->udp_table) {
        memset(ctx->udp_table, 0, ctx->udp_table_capacity * sizeof(*ctx->udp_table));
    }
}

bool udp_bind(uint16_t port, udp_callback_t callback) {
    net_shared_ctx_t *ctx = net_get_shared_context();
    if (ctx->udp_table_capacity == 0 || !ctx->udp_table) {
        size_t init_cap = rtl8139_get_hw_socket_capacity();
        if (init_cap == 0) init_cap = 1;
        udp_socket_t *init_tbl = (udp_socket_t *)kmalloc(init_cap * sizeof(udp_socket_t));
        if (!init_tbl) return false;
        memset(init_tbl, 0, init_cap * sizeof(udp_socket_t));
        ctx->udp_table = init_tbl;
        ctx->udp_table_capacity = init_cap;
    }

    for (size_t i = 0; i < ctx->udp_table_capacity; i++) {
        if (ctx->udp_table[i].in_use && ctx->udp_table[i].port == port) {
            ctx->udp_table[i].callback = callback;
            return true;
        }
    }

    for (size_t i = 0; i < ctx->udp_table_capacity; i++) {
        if (!ctx->udp_table[i].in_use) {
            ctx->udp_table[i].port = port;
            ctx->udp_table[i].callback = callback;
            ctx->udp_table[i].in_use = true;
            return true;
        }
    }

    size_t new_cap = (ctx->udp_table_capacity == 0) ? rtl8139_get_hw_socket_capacity() : (ctx->udp_table_capacity * 2);
    if (new_cap > ctx->udp_table_capacity && new_cap <= (SIZE_MAX / sizeof(udp_socket_t))) {
        udp_socket_t *new_table = (udp_socket_t *)krealloc(ctx->udp_table, new_cap * sizeof(udp_socket_t));
        if (new_table) {
            memset(new_table + ctx->udp_table_capacity, 0, (new_cap - ctx->udp_table_capacity) * sizeof(udp_socket_t));
            size_t slot = ctx->udp_table_capacity;
            ctx->udp_table = new_table;
            ctx->udp_table_capacity = new_cap;

            ctx->udp_table[slot].port = port;
            ctx->udp_table[slot].callback = callback;
            ctx->udp_table[slot].in_use = true;
            return true;
        }
    }

    return false;
}

void udp_unbind(uint16_t port) {
    net_shared_ctx_t *ctx = net_get_shared_context();
    for (size_t i = 0; i < ctx->udp_table_capacity; i++) {
        if (ctx->udp_table[i].in_use && ctx->udp_table[i].port == port) {
            ctx->udp_table[i].in_use = false;
            ctx->udp_table[i].callback = NULL;
            ctx->udp_table[i].port = 0;
        }
    }
}

int udp_send_ex(ip4_addr_t src_ip, ip4_addr_t dst_ip, uint16_t src_port, uint16_t dst_port,
                const void *payload, uint16_t len) {
    if (!payload && len > 0) return -1;
    if ((size_t)len > 65535u - sizeof(udp_header_t)) return -1;

    uint16_t total_len = (uint16_t)(sizeof(udp_header_t) + len);
    uint8_t *tx_buf = (uint8_t *)kmalloc(total_len);
    if (!tx_buf) return -1;

    net_if_t *netif = net_get_interface();
    if (src_ip == IP4_ADDR_ANY) {
        src_ip = ((dst_ip >> 24) == 127) ? IP4_ADDR_LOOPBACK : (netif ? netif->ip : 0u);
    }

    udp_header_t *hdr = (udp_header_t *)tx_buf;
    hdr->src_port = htons(src_port);
    hdr->dst_port = htons(dst_port);
    hdr->length = htons(total_len);
    hdr->checksum = 0u;

    if (payload && len > 0) {
        memcpy(tx_buf + sizeof(udp_header_t), payload, len);
    }
    hdr->checksum = udp4_checksum(src_ip, dst_ip, tx_buf, total_len);

    int ret = ip4_send(dst_ip, IPPROTO_UDP, 64, tx_buf, total_len);
    kfree(tx_buf);
    return ret;
}

int udp_send(ip4_addr_t dst_ip, uint16_t src_port, uint16_t dst_port, const void *payload, uint16_t len) {
    return udp_send_ex(IP4_ADDR_ANY, dst_ip, src_port, dst_port, payload, len);
}

int udp_send_v6(const ip6_addr_t *src_opt, const ip6_addr_t *dst_ip,
                uint16_t src_port, uint16_t dst_port, const void *payload, uint16_t len) {
    if (!dst_ip || (!payload && len > 0u)) return -1;
    if ((size_t)len > 65535u - sizeof(udp_header_t) - sizeof(ip6_header_t)) return -1;

    uint16_t total_len = (uint16_t)(sizeof(udp_header_t) + len);
    uint8_t *tx_buf = (uint8_t *)kmalloc(total_len);
    if (!tx_buf) return -1;

    const ip6_addr_t *src = (src_opt && !ip6_is_zero(src_opt)) ? src_opt : ip6_select_src(dst_ip);

    udp_header_t *hdr = (udp_header_t *)tx_buf;
    hdr->src_port = htons(src_port);
    hdr->dst_port = htons(dst_port);
    hdr->length   = htons(total_len);
    hdr->checksum = 0u;

    if (payload && len > 0u) {
        memcpy(tx_buf + sizeof(udp_header_t), payload, len);
    }

    uint16_t csum = ip6_pseudo_checksum(src, dst_ip, IPPROTO_UDP, tx_buf, total_len);
    hdr->checksum = (csum == 0u) ? 0xFFFFu : csum;

    int ret = ip6_send(src, dst_ip, IPPROTO_UDP, 64u, tx_buf, total_len);
    kfree(tx_buf);
    return ret;
}

void udp_receive(ip4_addr_t src_ip, ip4_addr_t dst_ip, const void *data, uint16_t len) {
    if (!data || len < sizeof(udp_header_t)) return;

    const udp_header_t *hdr = (const udp_header_t *)data;
    uint16_t src_port = ntohs(hdr->src_port);
    uint16_t dst_port = ntohs(hdr->dst_port);
    uint16_t ulen = ntohs(hdr->length);

    if (ulen < sizeof(udp_header_t) || ulen > len) return;

    const uint8_t *payload = (const uint8_t *)data + sizeof(udp_header_t);
    uint16_t payload_len = ulen - (uint16_t)sizeof(udp_header_t);

    if (src_port == 53) {
        dns_process_response_packet(payload, payload_len);
    }
    if (dst_port == 68) {
        dhcp_process_packet(payload, payload_len);
    }

    net_shared_ctx_t *ctx = net_get_shared_context();
    for (size_t i = 0; i < ctx->udp_table_capacity; i++) {
        if (ctx->udp_table[i].in_use && ctx->udp_table[i].port == dst_port) {
            if (ctx->udp_table[i].callback) {
                ctx->udp_table[i].callback(src_ip, src_port, payload, payload_len);
            }
        }
    }

    socket_udp_deliver(false, src_ip, NULL, dst_ip, NULL, src_port, dst_port, payload, payload_len);
}

void udp_receive_v6(const ip6_addr_t *src_ip, const ip6_addr_t *dst_ip, const void *data, uint16_t len) {
    if (!src_ip || !dst_ip || !data || len < sizeof(udp_header_t)) return;

    const udp_header_t *hdr = (const udp_header_t *)data;
    uint16_t src_port = ntohs(hdr->src_port);
    uint16_t dst_port = ntohs(hdr->dst_port);
    uint16_t ulen = ntohs(hdr->length);

    if (ulen < sizeof(udp_header_t) || ulen > len) return;
    if (hdr->checksum == 0u) return; /* RFC 8200 mandates non-zero UDP checksum in IPv6 */
    if (ip6_pseudo_checksum(src_ip, dst_ip, IPPROTO_UDP, data, ulen) != 0u) return;

    const uint8_t *payload = (const uint8_t *)data + sizeof(udp_header_t);
    uint16_t payload_len = ulen - (uint16_t)sizeof(udp_header_t);

    socket_udp_deliver(true, 0u, src_ip->addr, 0u, dst_ip->addr, src_port, dst_port, payload, payload_len);
}
