#include <net/socket.h>
#include <net/tcp.h>
#include <net/udp.h>
#include <net/ipv4.h>
#include <net/ipv6.h>
#include <net/dns.h>
#include <net/net.h>
#include <net/net_lock.h>
#include <driver/net/rtl8139.h>
#include <system/timer.h>
#include <system/state.h>
#include <driver/input/keyboard.h>
#include <driver/input/keymap/keymap.h>
#include <vga.h>
#include <wm.h>
#include <memory/kmalloc.h>
#include <ioport.h>
#include <syscall.h>
#include <string.h>
#include <stdio.h>

#define UDP_MAX_QUEUE_PACKETS 256u
#define UDP_MAX_QUEUE_BYTES   (512u * 1024u)

#define K_POLLIN   0x0001
#define K_POLLOUT  0x0004
#define K_POLLERR  0x0008
#define K_POLLHUP  0x0010
#define K_POLLNVAL 0x0020

static socket_t **sock_table = NULL;
static size_t     sock_table_cap = 0;
static uint16_t   s_next_udp_ephem = 49152u;

void socket_subsystem_init(void) {
    if (!sock_table) {
        sock_table_cap = rtl8139_get_hw_socket_capacity();
        if (sock_table_cap < 64u) sock_table_cap = 64u;
        sock_table = (socket_t **)kmalloc(sizeof(socket_t *) * sock_table_cap);
        if (sock_table) {
            memset(sock_table, 0, sizeof(socket_t *) * sock_table_cap);
        }
    }
}

static bool socket_poll_interrupted(void) {
    if (system_is_interrupted()) {
        return true;
    }
    if (!keyboard_is_app_input_mode() && !wm_session_active() && !vga_is_graphics_mode()) {
        keyboard_poll();
        uint8_t sc = keyboard_get_scancode();
        if (sc == 0x01 || sc == 0x10 || (sc == 0x2E && keyboard_is_ctrl_pressed())) {
            system_request_interrupt();
            return true;
        }
    }
    return false;
}

static socket_t *alloc_socket(void) {
    socket_subsystem_init();
    if (!sock_table) return NULL;

    size_t idx = sock_table_cap;
    for (size_t i = 0; i < sock_table_cap; i++) {
        if (!sock_table[i]) {
            idx = i;
            break;
        }
    }

    if (idx == sock_table_cap) {
        if (sock_table_cap > SIZE_MAX / (2u * sizeof(socket_t *))) return NULL;
        size_t new_cap = sock_table_cap * 2u;
        socket_t **new_table = (socket_t **)krealloc(sock_table, sizeof(socket_t *) * new_cap);
        if (!new_table) return NULL;

        memset(new_table + sock_table_cap, 0, sizeof(socket_t *) * (new_cap - sock_table_cap));
        sock_table = new_table;
        sock_table_cap = new_cap;
    }

    socket_t *s = (socket_t *)kmalloc(sizeof(socket_t));
    if (!s) return NULL;
    memset(s, 0, sizeof(socket_t));
    s->fd = IPO_SOCK_FD_BASE + (int)idx;
    s->in_use = true;
    dyn_str_init(&s->remote_endpoint_str, NULL);
    sock_table[idx] = s;
    return s;
}

static socket_t *get_socket(int sockfd) {
    if (sockfd < IPO_SOCK_FD_BASE || !sock_table) return NULL;
    size_t idx = (size_t)(sockfd - IPO_SOCK_FD_BASE);
    if (idx >= sock_table_cap) return NULL;
    socket_t *s = sock_table[idx];
    if (s && s->in_use) return s;
    return NULL;
}

bool socket_is_valid(int sockfd) {
    return get_socket(sockfd) != NULL;
}

static bool port_bound_conflict(int domain, int type, uint16_t port, const socket_t *self) {
    if (port == 0u || !sock_table) return false;
    for (size_t i = 0; i < sock_table_cap; i++) {
        socket_t *o = sock_table[i];
        if (!o || !o->in_use || o == self || !o->bound) continue;
        if (o->domain == domain && o->type == type && o->bound_port == port) {
            if (!self->reuse_addr || !o->reuse_addr) {
                return true;
            }
        }
    }
    return false;
}

static uint16_t alloc_udp_ephemeral_port(void) {
    for (uint32_t tries = 0; tries < 16384u; tries++) {
        uint16_t p = s_next_udp_ephem++;
        if (s_next_udp_ephem < 49152u || s_next_udp_ephem > 65500u) {
            s_next_udp_ephem = 49152u;
        }
        bool used = false;
        if (sock_table) {
            for (size_t i = 0; i < sock_table_cap; i++) {
                socket_t *o = sock_table[i];
                if (o && o->in_use && o->type == SOCK_DGRAM && o->bound_port == p) {
                    used = true;
                    break;
                }
            }
        }
        if (!used) return p;
    }
    return s_next_udp_ephem++;
}

static void free_udp_rx_queue(socket_t *s) {
    if (!s) return;
    while (s->udp_rx_head) {
        udp_rx_node_t *n = s->udp_rx_head;
        s->udp_rx_head = n->next;
        if (n->data) kfree(n->data);
        kfree(n);
    }
    s->udp_rx_tail = NULL;
    s->udp_rx_count = 0u;
    s->udp_rx_bytes = 0u;
}

void socket_udp_deliver(bool is_ipv6,
                        ip4_addr_t src_ip4, const uint8_t src_ip6[16],
                        ip4_addr_t dst_ip4, const uint8_t dst_ip6[16],
                        uint16_t src_port, uint16_t dst_port,
                        const void *payload, uint16_t len) {
    if (!sock_table || dst_port == 0u) return;

    for (size_t i = 0; i < sock_table_cap; i++) {
        socket_t *s = sock_table[i];
        if (!s || !s->in_use || s->type != SOCK_DGRAM || s->shut_rd) continue;
        if (s->bound_port != dst_port) continue;

        if (s->domain == AF_INET6) {
            if (!is_ipv6) {
                continue;
            }
            bool any6 = true;
            for (int b = 0; b < 16; b++) {
                if (s->bound_ip6[b] != 0u) { any6 = false; break; }
            }
            if (!any6 && dst_ip6 && memcmp(s->bound_ip6, dst_ip6, 16u) != 0) {
                ip6_addr_t dst6;
                memcpy(dst6.addr, dst_ip6, 16u);
                if (!ip6_is_multicast(&dst6)) continue;
            }
        } else {
            if (is_ipv6) continue;
            if (s->bound_ip != IP4_ADDR_ANY && s->bound_ip != dst_ip4) {
                ip4_addr_t bcast = net_get_broadcast_ip(NULL);
                if (dst_ip4 != IP4_ADDR_BROADCAST && dst_ip4 != 0xFFFFFFFFu && dst_ip4 != bcast) {
                    continue;
                }
            }
        }

        if (s->connected) {
            if (s->peer_port != src_port) continue;
            if (is_ipv6) {
                if (!src_ip6 || memcmp(s->peer_ip6, src_ip6, 16u) != 0) continue;
            } else {
                if (s->peer_ip != src_ip4) continue;
            }
        }

        if (s->udp_rx_count >= UDP_MAX_QUEUE_PACKETS ||
            s->udp_rx_bytes + (size_t)len > UDP_MAX_QUEUE_BYTES) {
            /* Drop oldest datagram on overflow */
            udp_rx_node_t *old = s->udp_rx_head;
            if (old) {
                s->udp_rx_head = old->next;
                if (!s->udp_rx_head) s->udp_rx_tail = NULL;
                if (s->udp_rx_count > 0u) s->udp_rx_count--;
                if (s->udp_rx_bytes >= old->len) s->udp_rx_bytes -= old->len;
                if (old->data) kfree(old->data);
                kfree(old);
            }
        }

        udp_rx_node_t *node = (udp_rx_node_t *)kmalloc(sizeof(udp_rx_node_t));
        if (!node) continue;
        memset(node, 0, sizeof(*node));
        node->is_ipv6 = is_ipv6;
        node->src_ip4 = src_ip4;
        if (is_ipv6 && src_ip6) memcpy(node->src_ip6, src_ip6, 16u);
        node->src_port = src_port;
        node->len = len;
        if (len > 0u && payload) {
            node->data = (uint8_t *)kmalloc(len);
            if (!node->data) {
                kfree(node);
                continue;
            }
            memcpy(node->data, payload, len);
        }
        if (s->udp_rx_tail) {
            s->udp_rx_tail->next = node;
            s->udp_rx_tail = node;
        } else {
            s->udp_rx_head = node;
            s->udp_rx_tail = node;
        }
        s->udp_rx_count++;
        s->udp_rx_bytes += (size_t)len;
    }
}

int socket(int domain, int type, int protocol) {
    if (domain == AF_UNSPEC) domain = AF_INET;
    if (domain != AF_INET && domain != AF_INET6) {
        return -97; /* -EAFNOSUPPORT */
    }
    bool nonblock = (type & SOCK_NONBLOCK) != 0;
    int base_type = type & ~(SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (base_type != SOCK_STREAM && base_type != SOCK_DGRAM) {
        return -94; /* -ESOCKTNOSUPPORT */
    }

    socket_t *s = alloc_socket();
    if (!s) return -12; /* -ENOMEM */

    s->domain = domain;
    s->type = base_type;
    if (protocol == 0) {
        s->protocol = (base_type == SOCK_DGRAM) ? IPPROTO_UDP : IPPROTO_TCP;
    } else {
        s->protocol = protocol;
    }
    s->bound_ip = IP4_ADDR_ANY;
    memset(s->bound_ip6, 0, sizeof(s->bound_ip6));
    s->bound_port = 0;
    s->is_listening = false;
    s->nonblock = nonblock;
    s->tcb = NULL;

    return s->fd;
}

int bind(int sockfd, const struct sockaddr *addr, socklen_t addrlen) {
    socket_t *s = get_socket(sockfd);
    if (!s || !addr) return -22;

    if (s->domain == AF_INET6) {
        if (addrlen < sizeof(struct sockaddr_in6_k)) return -22;
        const struct sockaddr_in6_k *in6 = (const struct sockaddr_in6_k *)addr;
        if (in6->sin6_family != AF_INET6 && in6->sin6_family != AF_UNSPEC) return -97;
        uint16_t port = ntohs(in6->sin6_port);
        if (port == 0u) {
            port = (s->type == SOCK_DGRAM) ? alloc_udp_ephemeral_port() : tcp_alloc_ephemeral_port();
        } else if (port_bound_conflict(AF_INET6, s->type, port, s)) {
            s->last_error = 98;
            return -98; /* -EADDRINUSE */
        }
        memcpy(s->bound_ip6, in6->sin6_addr.s6_addr, 16u);
        s->bound_port = port;
        s->bound = true;
        return 0;
    }

    if (addrlen < sizeof(struct sockaddr_in)) return -22;
    const struct sockaddr_in *in = (const struct sockaddr_in *)addr;
    if (in->sin_family != AF_INET && in->sin_family != AF_UNSPEC) return -97;

    uint16_t port = ntohs(in->sin_port);
    if (port == 0u) {
        port = (s->type == SOCK_DGRAM) ? alloc_udp_ephemeral_port() : tcp_alloc_ephemeral_port();
    } else if (port_bound_conflict(AF_INET, s->type, port, s)) {
        s->last_error = 98;
        return -98; /* -EADDRINUSE */
    }

    s->bound_ip = ntohl(in->sin_addr.s_addr);
    s->bound_port = port;
    s->bound = true;
    return 0;
}

int listen(int sockfd, int backlog) {
    socket_t *s = get_socket(sockfd);
    if (!s) return -9;
    if (s->type != SOCK_STREAM) return -95; /* -EOPNOTSUPP */
    if (s->tcb && s->tcb->state != TCP_STATE_CLOSED && s->tcb->state != TCP_STATE_LISTEN) {
        return -22;
    }

    if (s->bound_port == 0u) {
        s->bound_port = tcp_alloc_ephemeral_port();
        s->bound = true;
    }

    uint16_t hw_mss = rtl8139_get_hw_mss();
    if (s->domain == AF_INET6 && hw_mss > 1440u) hw_mss = 1440u;

    if (!s->tcb) {
        s->tcb = tcp_alloc_tcb(hw_mss, 1000u, 8000u, 5u, 2000u);
        if (!s->tcb) return -12;
    }

    s->tcb->is_ipv6 = (s->domain == AF_INET6);
    if (s->domain == AF_INET6) {
        memcpy(s->tcb->local_ip6, s->bound_ip6, 16u);
        memset(s->tcb->remote_ip6, 0, 16u);
    } else {
        s->tcb->local_ip = s->bound_ip;
        s->tcb->remote_ip = IP4_ADDR_ANY;
    }
    s->tcb->local_port = s->bound_port;
    s->tcb->remote_port = 0;
    s->tcb->state = TCP_STATE_LISTEN;
    s->tcb->sock = s;
    s->tcb->is_passive = true;
    s->tcb->next_pending = NULL;
    s->tcb->nodelay = s->nodelay;

    s->is_listening = true;
    s->backlog_limit = backlog > 0 ? backlog : 8;
    return 0;
}

int accept_timeout(int sockfd, struct sockaddr *addr, socklen_t *addrlen, uint32_t timeout_ms) {
    socket_t *s = get_socket(sockfd);
    if (!s || !s->is_listening || !s->tcb) {
        return -22;
    }

    if (s->nonblock && timeout_ms == 0xFFFFFFFFu) {
        timeout_ms = 0u;
    }

    uint32_t start_ms = timer_millis();

    while (s->tcb->next_pending == NULL) {
        if (socket_poll_interrupted()) {
            return -4; /* -EINTR */
        }

        net_poll();
        if (s->tcb->next_pending != NULL) break;

        if (timeout_ms != 0xFFFFFFFFu) {
            if (timeout_ms == 0u || (timer_millis() - start_ms >= timeout_ms)) {
                return -11; /* -EAGAIN */
            }
        }

        net_lock_yield_sleep();
        s = get_socket(sockfd);
        if (!s || !s->is_listening || !s->tcb) {
            return -9;
        }
    }

    tcp_tcb_t *child = s->tcb->next_pending;
    s->tcb->next_pending = child->next_pending;
    child->next_pending = NULL;

    socket_t *client_sock = alloc_socket();
    if (!client_sock) {
        tcp_abort(child);
        tcp_free_tcb(child);
        return -12;
    }

    client_sock->domain = s->domain;
    client_sock->type = s->type;
    client_sock->protocol = s->protocol;
    client_sock->bound = true;
    client_sock->connected = true;
    client_sock->nodelay = s->nodelay;
    client_sock->bound_port = child->local_port;
    client_sock->peer_port = child->remote_port;
    client_sock->tcb = child;
    child->sock = client_sock;
    child->nodelay = s->nodelay;

    if (child->is_ipv6) {
        memcpy(client_sock->bound_ip6, child->local_ip6, 16u);
        memcpy(client_sock->peer_ip6, child->remote_ip6, 16u);
        ip6_addr_t p6;
        memcpy(p6.addr, child->remote_ip6, 16u);
        char ip6_s[48];
        ip6_to_str(&p6, ip6_s, sizeof(ip6_s));
        dyn_str_set(&client_sock->remote_endpoint_str, ip6_s);

        if (addr && addrlen && *addrlen >= sizeof(struct sockaddr_in6_k)) {
            struct sockaddr_in6_k *in6 = (struct sockaddr_in6_k *)addr;
            memset(in6, 0, sizeof(*in6));
            in6->sin6_family = AF_INET6;
            in6->sin6_port = htons(child->remote_port);
            memcpy(in6->sin6_addr.s6_addr, child->remote_ip6, 16u);
            *addrlen = sizeof(struct sockaddr_in6_k);
        }
    } else {
        client_sock->bound_ip = child->local_ip;
        client_sock->peer_ip = child->remote_ip;
        char ip_str[32];
        ip_to_str(child->remote_ip, ip_str, sizeof(ip_str));
        dyn_str_set(&client_sock->remote_endpoint_str, ip_str);

        if (addr && addrlen && *addrlen >= sizeof(struct sockaddr_in)) {
            struct sockaddr_in *in = (struct sockaddr_in *)addr;
            memset(in, 0, sizeof(*in));
            in->sin_family = AF_INET;
            in->sin_port = htons(child->remote_port);
            in->sin_addr.s_addr = htonl(child->remote_ip);
            *addrlen = sizeof(struct sockaddr_in);
        }
    }

    return client_sock->fd;
}

int accept(int sockfd, struct sockaddr *addr, socklen_t *addrlen) {
    return accept_timeout(sockfd, addr, addrlen, 0xFFFFFFFFu);
}

int connect(int sockfd, const struct sockaddr *addr, socklen_t addrlen) {
    socket_t *s = get_socket(sockfd);
    if (!s || !addr) return -22;

    if (s->type == SOCK_DGRAM) {
        if (s->domain == AF_INET6) {
            if (addrlen < sizeof(struct sockaddr_in6_k)) return -22;
            const struct sockaddr_in6_k *in6 = (const struct sockaddr_in6_k *)addr;
            memcpy(s->peer_ip6, in6->sin6_addr.s6_addr, 16u);
            s->peer_port = ntohs(in6->sin6_port);
        } else {
            if (addrlen < sizeof(struct sockaddr_in)) return -22;
            const struct sockaddr_in *in = (const struct sockaddr_in *)addr;
            s->peer_ip = ntohl(in->sin_addr.s_addr);
            s->peer_port = ntohs(in->sin_port);
        }
        if (s->bound_port == 0u) {
            s->bound_port = alloc_udp_ephemeral_port();
            s->bound = true;
        }
        s->connected = true;
        return 0;
    }

    if (s->nonblock && s->tcb) {
        net_poll();
        if (s->tcb->state == TCP_STATE_ESTABLISHED) {
            s->connected = true;
            return 0;
        }
        if (s->tcb->state == TCP_STATE_CLOSED) {
            s->last_error = 111;
            return -111; /* -ECONNREFUSED */
        }
        return -114; /* -EALREADY */
    }
    if (s->tcb && s->tcb->state != TCP_STATE_CLOSED) {
        return -106; /* -EISCONN */
    }

    uint16_t hw_mss = rtl8139_get_hw_mss();
    if (!s->tcb) {
        s->tcb = tcp_alloc_tcb(hw_mss, 1000u, 8000u, 5u, 2000u);
        if (!s->tcb) return -12;
    }
    s->tcb->sock = s;
    s->tcb->local_port = s->bound_port;
    s->tcb->nodelay = s->nodelay;

    int res = -1;
    if (s->domain == AF_INET6) {
        if (addrlen < sizeof(struct sockaddr_in6_k)) return -22;
        const struct sockaddr_in6_k *in6 = (const struct sockaddr_in6_k *)addr;
        uint16_t remote_port = ntohs(in6->sin6_port);
        memcpy(s->tcb->local_ip6, s->bound_ip6, 16u);
        memcpy(s->peer_ip6, in6->sin6_addr.s6_addr, 16u);
        s->peer_port = remote_port;
        res = tcp_active_open6(s->tcb, in6->sin6_addr.s6_addr, remote_port,
                               hw_mss, 1000u, 8000u, 5u, 2000u);
        s->bound_port = s->tcb->local_port;
        memcpy(s->bound_ip6, s->tcb->local_ip6, 16u);
    } else {
        if (addrlen < sizeof(struct sockaddr_in)) return -22;
        const struct sockaddr_in *in = (const struct sockaddr_in *)addr;
        ip4_addr_t remote_ip = ntohl(in->sin_addr.s_addr);
        uint16_t remote_port = ntohs(in->sin_port);
        s->tcb->local_ip = s->bound_ip;
        s->peer_ip = remote_ip;
        s->peer_port = remote_port;
        res = tcp_active_open(s->tcb, remote_ip, remote_port,
                              hw_mss, 1000u, 8000u, 5u, 2000u);
        s->bound_port = s->tcb->local_port;
        s->bound_ip = s->tcb->local_ip;
    }

    if (res < 0) {
        s->last_error = 101;
        return -101; /* -ENETUNREACH */
    }
    s->bound = true;

    if (s->nonblock) {
        net_poll();
        if (s->tcb->state == TCP_STATE_ESTABLISHED) {
            s->connected = true;
            return 0;
        }
        return -115; /* -EINPROGRESS */
    }

    uint32_t start = timer_millis();
    uint32_t timeout = s->snd_timeout_ms ? s->snd_timeout_ms : 5000u;
    while (s->tcb->state != TCP_STATE_ESTABLISHED) {
        if (socket_poll_interrupted()) {
            tcp_abort(s->tcb);
            return -4;
        }
        net_poll();
        if (s->tcb->state == TCP_STATE_ESTABLISHED) break;
        if (s->tcb->state == TCP_STATE_CLOSED) {
            s->last_error = 111;
            return -111;
        }
        if (timer_millis() - start > timeout) {
            tcp_abort(s->tcb);
            s->last_error = 110;
            return -110; /* -ETIMEDOUT */
        }
        net_lock_yield_sleep();
        s = get_socket(sockfd);
        if (!s || !s->tcb) return -9;
    }

    s->connected = true;
    return 0;
}

int connect_endpoint(int sockfd, const char *host_or_ip, uint16_t port) {
    socket_t *s = get_socket(sockfd);
    if (!s || !host_or_ip) return -22;

    dyn_str_set(&s->remote_endpoint_str, host_or_ip);

    if (s->domain == AF_INET6) {
        ip6_addr_t target6;
        if (strcmp(host_or_ip, "localhost") == 0) {
            ip6_set_loopback(&target6);
        } else if (!str_to_ip6(host_or_ip, &target6)) {
            return -22;
        }
        struct sockaddr_in6_k addr6;
        memset(&addr6, 0, sizeof(addr6));
        addr6.sin6_family = AF_INET6;
        addr6.sin6_port = htons(port);
        memcpy(addr6.sin6_addr.s6_addr, target6.addr, 16u);
        return connect(sockfd, (const struct sockaddr *)&addr6, sizeof(addr6));
    }

    ip4_addr_t target_ip = 0;
    if (!str_to_ip(host_or_ip, &target_ip)) {
        if (!dns_resolve(host_or_ip, &target_ip, 3000)) {
            return -101;
        }
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(target_ip);

    return connect(sockfd, (const struct sockaddr *)&addr, sizeof(addr));
}

ssize_t socket_sendto(int sockfd, const void *buf, size_t len, int flags,
                      const struct sockaddr *dest_addr, socklen_t addrlen) {
    socket_t *s = get_socket(sockfd);
    if (!s || !buf) return -22;
    if (s->shut_wr) return -32; /* -EPIPE */

    if (s->type == SOCK_STREAM) {
        (void)dest_addr;
        (void)addrlen;
        return send(sockfd, buf, len, flags);
    }

    if (len > 65507u) return -90; /* -EMSGSIZE */

    if (s->bound_port == 0u) {
        s->bound_port = alloc_udp_ephemeral_port();
        s->bound = true;
    }

    if (s->domain == AF_INET6) {
        ip6_addr_t dst6;
        uint16_t dst_port = 0u;
        if (dest_addr) {
            if (addrlen < sizeof(struct sockaddr_in6_k)) return -22;
            const struct sockaddr_in6_k *in6 = (const struct sockaddr_in6_k *)dest_addr;
            if (in6->sin6_family != AF_INET6 && in6->sin6_family != AF_UNSPEC) return -97;
            memcpy(dst6.addr, in6->sin6_addr.s6_addr, 16u);
            dst_port = ntohs(in6->sin6_port);
        } else if (s->connected) {
            memcpy(dst6.addr, s->peer_ip6, 16u);
            dst_port = s->peer_port;
        } else {
            return -89; /* -EDESTADDRREQ */
        }

        ip6_addr_t src6;
        memcpy(src6.addr, s->bound_ip6, 16u);
        int rc = udp_send_v6(&src6, &dst6, s->bound_port, dst_port, buf, (uint16_t)len);
        net_poll();
        return (rc >= 0) ? (ssize_t)len : -101;
    }

    ip4_addr_t dst_ip = 0u;
    uint16_t dst_port = 0u;
    if (dest_addr) {
        if (addrlen < sizeof(struct sockaddr_in)) return -22;
        const struct sockaddr_in *in = (const struct sockaddr_in *)dest_addr;
        if (in->sin_family != AF_INET && in->sin_family != AF_UNSPEC) return -97;
        dst_ip = ntohl(in->sin_addr.s_addr);
        dst_port = ntohs(in->sin_port);
    } else if (s->connected) {
        dst_ip = s->peer_ip;
        dst_port = s->peer_port;
    } else {
        return -89; /* -EDESTADDRREQ */
    }

    ip4_addr_t bcast = net_get_broadcast_ip(NULL);
    bool is_bcast = (dst_ip == IP4_ADDR_BROADCAST || dst_ip == 0xFFFFFFFFu || dst_ip == bcast);
    if (is_bcast && !s->allow_broadcast) {
        return -13; /* -EACCES without SO_BROADCAST */
    }

    int rc = udp_send_ex(s->bound_ip, dst_ip, s->bound_port, dst_port, buf, (uint16_t)len);
    net_poll();
    return (rc >= 0) ? (ssize_t)len : -101;
}

ssize_t send(int sockfd, const void *buf, size_t len, int flags) {
    socket_t *s = get_socket(sockfd);
    if (!s || !buf) return -22;
    if (s->shut_wr) return -32;

    if (s->type == SOCK_DGRAM) {
        return socket_sendto(sockfd, buf, len, flags, NULL, 0u);
    }

    if (!s->tcb || len == 0u) return -22;

    if (s->tcb->state != TCP_STATE_ESTABLISHED && s->tcb->state != TCP_STATE_CLOSE_WAIT) {
        return -107; /* -ENOTCONN */
    }

    const uint8_t *src = (const uint8_t *)buf;
    size_t total_sent = 0;

    while (total_sent < len) {
        if (system_is_interrupted()) {
            return (total_sent > 0) ? (ssize_t)total_sent : -4;
        }

        uint32_t wait_start = timer_millis();
        uint16_t cur_mss = s->tcb->mss ? s->tcb->mss : rtl8139_get_hw_mss();
        size_t max_tx_cap = s->tcb->max_tx_buf ? s->tcb->max_tx_buf : (rtl8139_get_hw_rx_ring_size() * 2u);
        uint32_t wnd = s->tcb->snd_wnd;
        bool nb = ((flags & 0x40 /* MSG_DONTWAIT */) != 0) || s->nonblock;
        if (nb && ((s->tcb->tx_buf.size >= max_tx_cap) || wnd == 0u || ((s->tcb->snd_nxt - s->tcb->snd_una) >= wnd))) {
            return (total_sent > 0) ? (ssize_t)total_sent : -11; /* -EAGAIN */
        }

        uint32_t snd_to = s->snd_timeout_ms ? s->snd_timeout_ms : 15000u;
        while ((s->tcb->tx_buf.size >= max_tx_cap) || wnd == 0u || ((s->tcb->snd_nxt - s->tcb->snd_una) >= wnd)) {
            if (s->tcb->state != TCP_STATE_ESTABLISHED && s->tcb->state != TCP_STATE_CLOSE_WAIT) {
                return (total_sent > 0) ? (ssize_t)total_sent : -104;
            }
            if (system_is_interrupted() || (timer_millis() - wait_start > snd_to)) {
                return (total_sent > 0) ? (ssize_t)total_sent : -11;
            }
            net_poll();
            wnd = s->tcb->snd_wnd;
            net_lock_yield_sleep();
            s = get_socket(sockfd);
            if (!s || !s->tcb) {
                return (total_sent > 0) ? (ssize_t)total_sent : -9;
            }
        }

        size_t chunk = len - total_sent;
        if (chunk > cur_mss) chunk = cur_mss;
        uint32_t in_flight = s->tcb->snd_nxt - s->tcb->snd_una;
        if (s->tcb->snd_wnd > 0 && wnd > in_flight && chunk > (size_t)(wnd - in_flight)) {
            chunk = (size_t)(wnd - in_flight);
        }

        if (!dyn_buf_append(&s->tcb->tx_buf, src + total_sent, chunk)) {
            break;
        }

        int sent = tcp_send_segment(s->tcb, TCP_FLAG_ACK | TCP_FLAG_PSH, src + total_sent, (uint16_t)chunk,
                                    cur_mss,
                                    s->tcb->default_rto_ms ? s->tcb->default_rto_ms : 1000u,
                                    s->tcb->max_rto_ms ? s->tcb->max_rto_ms : 8000u,
                                    s->tcb->max_retries ? s->tcb->max_retries : 5u,
                                    s->tcb->time_wait_duration_ms ? s->tcb->time_wait_duration_ms : 2000u);
        if (sent < 0) {
            if (s->tcb->tx_buf.size >= chunk) {
                s->tcb->tx_buf.size -= chunk;
            }
            break;
        }

        total_sent += chunk;
        net_poll();
    }

    return (total_sent > 0) ? (ssize_t)total_sent : -11;
}

static ssize_t socket_pop_rx(socket_t *s, void *buf, size_t len, int flags) {
    if (flags & 0x02 /* MSG_PEEK */) {
        size_t peek_len = (len < s->tcb->rx_buf.size) ? len : s->tcb->rx_buf.size;
        if (peek_len > 0 && s->tcb->rx_buf.data) {
            memcpy(buf, s->tcb->rx_buf.data, peek_len);
        }
        return (ssize_t)peek_len;
    }
    size_t consumed = dyn_buf_consume(&s->tcb->rx_buf, buf, len);
    uint32_t max_wnd = s->tcb->max_rcv_wnd ? s->tcb->max_rcv_wnd : rtl8139_get_hw_max_window();
    uint32_t half_wnd = max_wnd >> 1;
    if (s->tcb->rcv_wnd < half_wnd) {
        uint32_t new_wnd = (s->tcb->rx_buf.size < max_wnd) ? (max_wnd - (uint32_t)s->tcb->rx_buf.size) : 0;
        if (new_wnd > s->tcb->rcv_wnd) {
            s->tcb->rcv_wnd = new_wnd;
            tcp_send_ack(s->tcb);
        }
    }
    return (ssize_t)consumed;
}

static ssize_t socket_pop_udp(socket_t *s, void *buf, size_t len, int flags,
                              struct sockaddr *src_addr, socklen_t *addrlen) {
    udp_rx_node_t *node = s->udp_rx_head;
    if (!node) return -11;

    size_t copy_len = (len < node->len) ? len : node->len;
    if (copy_len > 0u && node->data) {
        memcpy(buf, node->data, copy_len);
    }

    if (src_addr && addrlen) {
        if (node->is_ipv6) {
            if (*addrlen >= sizeof(struct sockaddr_in6_k)) {
                struct sockaddr_in6_k *in6 = (struct sockaddr_in6_k *)src_addr;
                memset(in6, 0, sizeof(*in6));
                in6->sin6_family = AF_INET6;
                in6->sin6_port = htons(node->src_port);
                memcpy(in6->sin6_addr.s6_addr, node->src_ip6, 16u);
                *addrlen = sizeof(struct sockaddr_in6_k);
            }
        } else {
            if (*addrlen >= sizeof(struct sockaddr_in)) {
                struct sockaddr_in *in = (struct sockaddr_in *)src_addr;
                memset(in, 0, sizeof(*in));
                in->sin_family = AF_INET;
                in->sin_port = htons(node->src_port);
                in->sin_addr.s_addr = htonl(node->src_ip4);
                *addrlen = sizeof(struct sockaddr_in);
            }
        }
    }

    if ((flags & 0x02 /* MSG_PEEK */) == 0) {
        s->udp_rx_head = node->next;
        if (!s->udp_rx_head) s->udp_rx_tail = NULL;
        if (s->udp_rx_count > 0u) s->udp_rx_count--;
        if (s->udp_rx_bytes >= node->len) s->udp_rx_bytes -= node->len;
        if (node->data) kfree(node->data);
        kfree(node);
    }

    return (ssize_t)copy_len;
}

ssize_t socket_recvfrom(int sockfd, void *buf, size_t len, int flags,
                        struct sockaddr *src_addr, socklen_t *addrlen) {
    socket_t *s = get_socket(sockfd);
    if (!s || !buf) return -22;
    if (s->shut_rd) return 0;

    if (s->type == SOCK_STREAM) {
        ssize_t r = recv(sockfd, buf, len, flags);
        if (r > 0 && src_addr && addrlen) {
            socket_getpeername(sockfd, src_addr, addrlen);
        }
        return r;
    }

    net_poll();
    if (s->udp_rx_head) {
        return socket_pop_udp(s, buf, len, flags, src_addr, addrlen);
    }

    bool nb = ((flags & 0x40 /* MSG_DONTWAIT */) != 0) || s->nonblock;
    if (nb) {
        return -11; /* -EAGAIN */
    }

    uint32_t start = timer_millis();
    while (!s->udp_rx_head) {
        if (socket_poll_interrupted()) return -4;
        net_poll();
        if (s->udp_rx_head) {
            return socket_pop_udp(s, buf, len, flags, src_addr, addrlen);
        }
        if (s->rcv_timeout_ms > 0u && (timer_millis() - start >= s->rcv_timeout_ms)) {
            return -11; /* -EAGAIN */
        }
        net_lock_yield_sleep();
        s = get_socket(sockfd);
        if (!s || s->shut_rd) return -9;
    }
    return -11;
}

ssize_t recv(int sockfd, void *buf, size_t len, int flags) {
    socket_t *s = get_socket(sockfd);
    if (!s || !buf) return -22;
    if (s->shut_rd) return 0;

    if (s->type == SOCK_DGRAM) {
        return socket_recvfrom(sockfd, buf, len, flags, NULL, NULL);
    }

    if (!s->tcb || len == 0u) return -22;

    if (s->tcb->rx_buf.size == 0) {
        net_poll();
    }

    if (s->tcb->rx_buf.size > 0) {
        return socket_pop_rx(s, buf, len, flags);
    }

    if (s->tcb->state == TCP_STATE_CLOSE_WAIT ||
        s->tcb->state == TCP_STATE_CLOSED ||
        s->tcb->state == TCP_STATE_TIME_WAIT) {
        return 0;
    }

    if ((flags & 0x40 /* MSG_DONTWAIT */) || s->nonblock) {
        return -11; /* -EAGAIN */
    }

    uint32_t start = timer_millis();
    while (s->tcb->rx_buf.size == 0) {
        if (socket_poll_interrupted()) {
            return -4;
        }

        net_poll();

        if (s->tcb->rx_buf.size > 0) {
            return socket_pop_rx(s, buf, len, flags);
        }

        if (s->tcb->state == TCP_STATE_CLOSE_WAIT ||
            s->tcb->state == TCP_STATE_CLOSED ||
            s->tcb->state == TCP_STATE_TIME_WAIT) {
            return 0;
        }

        if (s->rcv_timeout_ms > 0u && (timer_millis() - start >= s->rcv_timeout_ms)) {
            return -11;
        }

        net_lock_yield_sleep();
        s = get_socket(sockfd);
        if (!s || !s->tcb) {
            return -9;
        }
    }

    return -11;
}

int socket_setsockopt(int sockfd, int level, int optname, const void *optval, socklen_t optlen) {
    socket_t *s = get_socket(sockfd);
    if (!s || !optval) return -22;

    if (level == SOL_SOCKET) {
        if (optname == SO_REUSEADDR && optlen >= sizeof(int)) {
            s->reuse_addr = (*(const int *)optval != 0);
            return 0;
        }
        if (optname == SO_BROADCAST && optlen >= sizeof(int)) {
            s->allow_broadcast = (*(const int *)optval != 0);
            return 0;
        }
        if ((optname == SO_RCVTIMEO || optname == SO_SNDTIMEO) && optlen >= 8u) {
            const uint32_t *tv = (const uint32_t *)optval;
            uint32_t ms = tv[0] * 1000u + tv[1] / 1000u;
            if (optname == SO_RCVTIMEO) s->rcv_timeout_ms = ms;
            else s->snd_timeout_ms = ms;
            return 0;
        }
        if (optname == SO_SNDBUF || optname == SO_RCVBUF) {
            return 0;
        }
        return 0;
    }
    if (level == IPPROTO_TCP && optname == TCP_NODELAY && optlen >= sizeof(int)) {
        s->nodelay = (*(const int *)optval != 0);
        if (s->tcb) s->tcb->nodelay = s->nodelay;
        return 0;
    }
    if (level == IPPROTO_IPV6 && optname == IPV6_V6ONLY && optlen >= sizeof(int)) {
        s->v6_only = (*(const int *)optval != 0);
        return 0;
    }
    return 0;
}

int socket_getsockopt(int sockfd, int level, int optname, void *optval, socklen_t *optlen) {
    socket_t *s = get_socket(sockfd);
    if (!s || !optval || !optlen || *optlen < sizeof(int)) return -22;

    int val = 0;
    if (level == SOL_SOCKET) {
        switch (optname) {
            case SO_TYPE:       val = s->type; break;
            case SO_REUSEADDR:  val = s->reuse_addr ? 1 : 0; break;
            case SO_BROADCAST:  val = s->allow_broadcast ? 1 : 0; break;
            case SO_ACCEPTCONN: val = s->is_listening ? 1 : 0; break;
            case SO_SNDBUF:     val = 65535; break;
            case SO_RCVBUF:     val = 65535; break;
            case SO_ERROR:
                val = s->last_error;
                s->last_error = 0;
                if (val == 0 && s->tcb && s->tcb->state == TCP_STATE_CLOSED && !s->connected) {
                    val = 111;
                }
                break;
            default:            val = 0; break;
        }
    } else if (level == IPPROTO_TCP && optname == TCP_NODELAY) {
        val = s->nodelay ? 1 : 0;
    } else if (level == IPPROTO_IPV6 && optname == IPV6_V6ONLY) {
        val = s->v6_only ? 1 : 0;
    }
    *(int *)optval = val;
    *optlen = sizeof(int);
    return 0;
}

int socket_getsockname(int sockfd, struct sockaddr *addr, socklen_t *addrlen) {
    socket_t *s = get_socket(sockfd);
    if (!s || !addr || !addrlen) return -22;

    if (s->domain == AF_INET6) {
        if (*addrlen < sizeof(struct sockaddr_in6_k)) return -22;
        struct sockaddr_in6_k *in6 = (struct sockaddr_in6_k *)addr;
        memset(in6, 0, sizeof(*in6));
        in6->sin6_family = AF_INET6;
        in6->sin6_port = htons(s->bound_port);
        memcpy(in6->sin6_addr.s6_addr, s->bound_ip6, 16u);
        *addrlen = sizeof(struct sockaddr_in6_k);
        return 0;
    }

    if (*addrlen < sizeof(struct sockaddr_in)) return -22;
    struct sockaddr_in *in = (struct sockaddr_in *)addr;
    memset(in, 0, sizeof(*in));
    in->sin_family = AF_INET;
    in->sin_port = htons(s->bound_port);
    in->sin_addr.s_addr = htonl(s->bound_ip);
    *addrlen = sizeof(struct sockaddr_in);
    return 0;
}

int socket_getpeername(int sockfd, struct sockaddr *addr, socklen_t *addrlen) {
    socket_t *s = get_socket(sockfd);
    if (!s || !addr || !addrlen) return -22;
    if (!s->connected && (!s->tcb || s->tcb->state != TCP_STATE_ESTABLISHED)) return -107;

    if (s->domain == AF_INET6) {
        if (*addrlen < sizeof(struct sockaddr_in6_k)) return -22;
        struct sockaddr_in6_k *in6 = (struct sockaddr_in6_k *)addr;
        memset(in6, 0, sizeof(*in6));
        in6->sin6_family = AF_INET6;
        in6->sin6_port = htons(s->peer_port);
        memcpy(in6->sin6_addr.s6_addr, s->peer_ip6, 16u);
        *addrlen = sizeof(struct sockaddr_in6_k);
        return 0;
    }

    if (*addrlen < sizeof(struct sockaddr_in)) return -22;
    struct sockaddr_in *in = (struct sockaddr_in *)addr;
    memset(in, 0, sizeof(*in));
    in->sin_family = AF_INET;
    in->sin_port = htons(s->peer_port);
    in->sin_addr.s_addr = htonl(s->peer_ip);
    *addrlen = sizeof(struct sockaddr_in);
    return 0;
}

int socket_shutdown(int sockfd, int how) {
    socket_t *s = get_socket(sockfd);
    if (!s) return -9;
    if (how == SHUT_RD || how == SHUT_RDWR) s->shut_rd = true;
    if (how == SHUT_WR || how == SHUT_RDWR) {
        s->shut_wr = true;
        if (s->tcb && s->tcb->state == TCP_STATE_ESTABLISHED) {
            tcp_close(s->tcb);
        }
    }
    return 0;
}

short socket_poll_mask(int sockfd) {
    socket_t *s = get_socket(sockfd);
    if (!s) return K_POLLNVAL;

    net_poll();

    short mask = 0;
    if (s->type == SOCK_DGRAM) {
        if (s->udp_rx_head != NULL || s->shut_rd) mask |= K_POLLIN;
        if (!s->shut_wr) mask |= K_POLLOUT;
        return mask;
    }

    if (s->is_listening) {
        if (s->tcb && s->tcb->next_pending != NULL) mask |= K_POLLIN;
        return mask;
    }

    if (!s->tcb) {
        return K_POLLERR;
    }

    if (s->tcb->rx_buf.size > 0u) mask |= K_POLLIN;
    if (s->tcb->state == TCP_STATE_CLOSE_WAIT ||
        s->tcb->state == TCP_STATE_TIME_WAIT) {
        mask |= K_POLLIN | K_POLLHUP;
    } else if (s->tcb->state == TCP_STATE_CLOSED) {
        mask |= K_POLLIN | K_POLLHUP | K_POLLERR;
    } else if (s->tcb->state == TCP_STATE_ESTABLISHED) {
        size_t max_tx = s->tcb->max_tx_buf ? s->tcb->max_tx_buf : 8192u;
        if (s->tcb->tx_buf.size < max_tx && !s->shut_wr) {
            mask |= K_POLLOUT;
        }
    }
    return mask;
}

int socket_set_nonblock(int sockfd, bool nonblock) {
    socket_t *s = get_socket(sockfd);
    if (!s) return -9;
    s->nonblock = nonblock;
    return 0;
}

bool socket_get_nonblock(int sockfd, bool *out_nonblock) {
    socket_t *s = get_socket(sockfd);
    if (!s) return false;
    if (out_nonblock) *out_nonblock = s->nonblock;
    return true;
}

int socket_close(int sockfd) {
    socket_t *s = get_socket(sockfd);
    if (!s) return -9;

    if (s->tcb) {
        tcp_tcb_t *tcb = s->tcb;
        s->tcb = NULL;
        tcb->sock = NULL;
        tcp_close(tcb);
        if (tcb->state == TCP_STATE_CLOSED) {
            tcp_free_tcb(tcb);
        }
    }

    free_udp_rx_queue(s);
    dyn_str_free(&s->remote_endpoint_str);
    s->in_use = false;
    s->is_listening = false;

    size_t idx = (size_t)(sockfd - IPO_SOCK_FD_BASE);
    sock_table[idx] = NULL;
    kfree(s);

    return 0;
}

__attribute__((weak)) int close(int sockfd) {
    return socket_close(sockfd);
}
