#ifndef IPO_NET_IPV6_H
#define IPO_NET_IPV6_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <net/net.h>

#define IPPROTO_IPV6   41
#define IPPROTO_ICMPV6 58

typedef struct {
    uint8_t addr[16];
} ip6_addr_t;

typedef struct {
    uint32_t ver_tc_flow;  /* version(4) | traffic_class(8) | flow_label(20) */
    uint16_t payload_len;
    uint8_t  next_header;
    uint8_t  hop_limit;
    uint8_t  src_ip[16];
    uint8_t  dst_ip[16];
} __attribute__((packed)) ip6_header_t;

typedef struct {
    ip6_addr_t link_local;
    ip6_addr_t global_ip;
    uint8_t    prefix_len;
    ip6_addr_t gateway;
    ip6_addr_t dns;
    bool       has_link_local;
    bool       has_global;
    bool       link_up;
} net_if6_t;

typedef struct {
    ip6_addr_t ip;
    mac_addr_t mac;
    uint32_t   last_seen_ms;
    bool       in_use;
} ndp_entry_t;

typedef struct {
    uint16_t   id;
    uint16_t   seq;
    uint8_t    type;
    uint8_t    code;
    uint8_t    hop_limit;
    ip6_addr_t src_ip;
    uint16_t   data_len;
    bool       valid;
} icmp6_echo_reply_t;

/* Address helpers */
bool ip6_is_zero(const ip6_addr_t *a);
bool ip6_is_loopback(const ip6_addr_t *a);
bool ip6_is_multicast(const ip6_addr_t *a);
bool ip6_is_link_local(const ip6_addr_t *a);
bool ip6_eq(const ip6_addr_t *a, const ip6_addr_t *b);
void ip6_copy(ip6_addr_t *dst, const ip6_addr_t *src);
void ip6_set_loopback(ip6_addr_t *a);
void ip6_set_any(ip6_addr_t *a);
void ip6_make_eui64(ip6_addr_t *out, const uint8_t mac[6]);
void ip6_to_str(const ip6_addr_t *ip, char *buf, size_t size);
bool str_to_ip6(const char *str, ip6_addr_t *out_ip);

/* Checksum helper (RFC 8200 / RFC 4443) */
uint16_t ip6_pseudo_checksum(const ip6_addr_t *src, const ip6_addr_t *dst,
                             uint8_t next_hdr, const void *payload, uint16_t len);

/* IPv6 Core */
void ipv6_init(void);
void ipv6_configure_from_mac(const uint8_t *mac, size_t mac_len);
net_if6_t *net_get_interface6(void);
void net_set_ip6(const ip6_addr_t *global_ip, uint8_t prefix_len,
                 const ip6_addr_t *gateway, const ip6_addr_t *dns);
const ip6_addr_t *ip6_select_src(const ip6_addr_t *dst);
bool ip6_is_local_addr(const ip6_addr_t *addr);

int  ip6_send(const ip6_addr_t *src_opt, const ip6_addr_t *dst,
              uint8_t next_hdr, uint8_t hop_limit, const void *payload, uint16_t len);
void ip6_receive(const void *packet, uint16_t len);

/* ICMPv6 & Neighbor Discovery */
void icmpv6_init(void);
void icmpv6_receive(const ip6_addr_t *src, const ip6_addr_t *dst, uint8_t hop_limit,
                    const void *data, uint16_t len);
int  icmpv6_send_echo(const ip6_addr_t *dst, uint16_t id, uint16_t seq,
                      const void *payload, uint16_t len);
bool icmpv6_poll_reply(uint16_t id, uint16_t seq, icmp6_echo_reply_t *out_reply, uint32_t timeout_ms);
void icmpv6_send_rs(void);
void icmpv6_send_ns(const ip6_addr_t *target);
bool ndp_resolve(const ip6_addr_t *target, mac_addr_t *out_mac, uint32_t timeout_ms);
void ndp_update(const ip6_addr_t *ip, const uint8_t *mac, size_t mac_len);

#endif /* IPO_NET_IPV6_H */
