/*
 * Userspace network configuration and IPv4/IPv6 address formatting helpers.
 */

#include <net/net.h>
#include <net/ipv6.h>
#include <syscall.h>
#include <stdio.h>
#include <string.h>

static net_if_t interface_cache;

static int net_api_call(uint32_t syscall_number, uint32_t argc, uint32_t *argv) {
    return ipo_syscall(syscall_number, argc, argv);
}

void ip_to_str(ip4_addr_t ip, char *buf, size_t size) {
    if (!buf || size == 0) {
        return;
    }
    snprintf(buf, size, "%u.%u.%u.%u",
             (unsigned int)((ip >> 24) & 0xFF),
             (unsigned int)((ip >> 16) & 0xFF),
             (unsigned int)((ip >> 8) & 0xFF),
             (unsigned int)(ip & 0xFF));
}

bool str_to_ip(const char *str, ip4_addr_t *out_ip) {
    if (!str || !out_ip) {
        return false;
    }
    unsigned int octets[4] = { 0, 0, 0, 0 };
    for (size_t part = 0; part < 4; part++) {
        if (*str < '0' || *str > '9') {
            return false;
        }
        while (*str >= '0' && *str <= '9') {
            octets[part] = octets[part] * 10u + (unsigned int)(*str++ - '0');
            if (octets[part] > 255u) {
                return false;
            }
        }
        if (part < 3) {
            if (*str++ != '.') {
                return false;
            }
        } else if (*str != '\0') {
            return false;
        }
    }
    *out_ip = IP4_ADDR(octets[0], octets[1], octets[2], octets[3]);
    return true;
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

static int u_hex_val(char c) {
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
        if (*p == '%') break;
        int hv = u_hex_val(*p);
        if (hv < 0) return false;

        uint32_t val = 0u;
        int digits = 0;
        while (*p && u_hex_val(*p) >= 0) {
            val = (val << 4) | (uint32_t)u_hex_val(*p);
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

bool net_init(const net_config_t *config) {
    if (!config) {
        return false;
    }
    int rc = net_api_call(IPO_SYSCALL_NET_INIT, 1u,
                          (uint32_t[]){ (uint32_t)(uintptr_t)config });
    return rc == 1;
}

void net_poll(void) {
    net_api_call(IPO_SYSCALL_NET_POLL, 0u, NULL);
}

net_if_t *net_get_interface(void) {
    int rc = net_api_call(IPO_SYSCALL_NET_GET_INTERFACE, 1u,
                          (uint32_t[]){ (uint32_t)(uintptr_t)&interface_cache });
    if (rc != 1) {
        return NULL;
    }
    return &interface_cache;
}

void net_set_ip(ip4_addr_t ip, ip4_addr_t netmask, ip4_addr_t gateway, ip4_addr_t dns) {
    uint32_t args[4] = { ip, netmask, gateway, dns };
    net_api_call(IPO_SYSCALL_NET_SET_IP, 4u, args);
}

bool net_get_interface6(net_if6_t *out_if6) {
    if (!out_if6) return false;
    uint32_t args[1] = { (uint32_t)(uintptr_t)out_if6 };
    return net_api_call(IPO_SYSCALL_NET_GET_IF6, 1u, args) == 1;
}

bool net_set_ip6(const ip6_addr_t *global_ip, uint8_t prefix_len,
                 const ip6_addr_t *gateway, const ip6_addr_t *dns) {
    uint32_t args[4] = {
        (uint32_t)(uintptr_t)global_ip,
        (uint32_t)prefix_len,
        (uint32_t)(uintptr_t)gateway,
        (uint32_t)(uintptr_t)dns
    };
    return net_api_call(IPO_SYSCALL_NET_SET_IP6, 4u, args) == 0;
}

int net_icmp6_ping(const ip6_addr_t *dst, uint16_t id, uint16_t seq, uint32_t timeout_ms) {
    if (!dst) return -1;
    uint32_t args[4] = {
        (uint32_t)(uintptr_t)dst,
        (uint32_t)id,
        (uint32_t)seq,
        timeout_ms
    };
    return net_api_call(IPO_SYSCALL_NET_ICMP6_PING, 4u, args);
}
