#ifndef IPO_NET_IPV6_USER_H
#define IPO_NET_IPV6_USER_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    uint8_t addr[16];
} ip6_addr_t;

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

void ip6_to_str(const ip6_addr_t *ip, char *buf, size_t size);
bool str_to_ip6(const char *str, ip6_addr_t *out_ip);
bool net_get_interface6(net_if6_t *out_if6);
bool net_set_ip6(const ip6_addr_t *global_ip, uint8_t prefix_len,
                 const ip6_addr_t *gateway, const ip6_addr_t *dns);
int  net_icmp6_ping(const ip6_addr_t *dst, uint16_t id, uint16_t seq, uint32_t timeout_ms);

#endif /* IPO_NET_IPV6_USER_H */
