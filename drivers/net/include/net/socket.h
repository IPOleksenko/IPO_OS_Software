#ifndef IPO_NET_SOCKET_H
#define IPO_NET_SOCKET_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <net/tcp.h>
#include <net/dyn_buf.h>

#define IPO_SOCK_FD_BASE 512

#define AF_UNSPEC 0
#define AF_INET   2
#define AF_INET6  10
#define PF_INET   AF_INET
#define PF_INET6  AF_INET6

#define SOCK_STREAM   1
#define SOCK_DGRAM    2
#define SOCK_RAW      3
#define SOCK_NONBLOCK 0x800
#define SOCK_CLOEXEC  0x80000

#define IPPROTO_IP     0
#define IPPROTO_TCP    6
#define IPPROTO_UDP    17
#define IPPROTO_IPV6   41
#define IPPROTO_ICMPV6 58

#ifndef SOL_SOCKET
#define SOL_SOCKET    1
#define SO_REUSEADDR  2
#define SO_TYPE       3
#define SO_ERROR      4
#define SO_BROADCAST  6
#define SO_SNDBUF     7
#define SO_RCVBUF     8
#define SO_RCVTIMEO   20
#define SO_SNDTIMEO   21
#define SO_ACCEPTCONN 30
#endif

#ifndef TCP_NODELAY
#define TCP_NODELAY   1
#endif
#ifndef IPV6_V6ONLY
#define IPV6_V6ONLY   26
#endif

#ifndef SHUT_RD
#define SHUT_RD   0
#define SHUT_WR   1
#define SHUT_RDWR 2
#endif

#define INADDR_ANY       0x00000000u
#define INADDR_LOOPBACK  0x7F000001u
#define INADDR_BROADCAST 0xFFFFFFFFu

typedef uint32_t socklen_t;
#ifndef _SSIZE_T_DEFINED
typedef int32_t  ssize_t;
#define _SSIZE_T_DEFINED
#endif

struct in_addr {
    uint32_t s_addr;
};

struct sockaddr {
    uint16_t sa_family;
    char     sa_data[14];
};

struct sockaddr_in {
    uint16_t       sin_family;
    uint16_t       sin_port;
    struct in_addr sin_addr;
    char           sin_zero[8];
};

struct in6_addr_k {
    uint8_t s6_addr[16];
};

struct sockaddr_in6_k {
    uint16_t          sin6_family;
    uint16_t          sin6_port;
    uint32_t          sin6_flowinfo;
    struct in6_addr_k sin6_addr;
    uint32_t          sin6_scope_id;
};

typedef struct udp_rx_node {
    bool     is_ipv6;
    ip4_addr_t src_ip4;
    uint8_t  src_ip6[16];
    uint16_t src_port;
    uint16_t len;
    uint8_t *data;
    struct udp_rx_node *next;
} udp_rx_node_t;

/* High-level socket descriptor state */
typedef struct socket {
    int          fd;
    int          domain;
    int          type;
    int          protocol;
    bool         in_use;
    bool         is_listening;
    bool         nonblock;
    bool         reuse_addr;
    bool         allow_broadcast;
    bool         nodelay;
    bool         v6_only;
    bool         bound;
    bool         connected;
    bool         shut_rd;
    bool         shut_wr;
    int          backlog_limit;
    int          last_error;
    uint32_t     rcv_timeout_ms;
    uint32_t     snd_timeout_ms;

    tcp_tcb_t   *tcb;

    /* UDP queued datagrams */
    udp_rx_node_t *udp_rx_head;
    udp_rx_node_t *udp_rx_tail;
    size_t         udp_rx_count;
    size_t         udp_rx_bytes;

    /* Associated endpoints */
    ip4_addr_t   bound_ip;
    uint8_t      bound_ip6[16];
    uint16_t     bound_port;

    ip4_addr_t   peer_ip;
    uint8_t      peer_ip6[16];
    uint16_t     peer_port;

    /* Dynamic string endpoint allowing arbitrary length hostnames or IPs */
    dyn_str_t    remote_endpoint_str;
} socket_t;

/* POSIX-like Socket API */
int     socket(int domain, int type, int protocol);
int     bind(int sockfd, const struct sockaddr *addr, socklen_t addrlen);
int     listen(int sockfd, int backlog);
int     accept(int sockfd, struct sockaddr *addr, socklen_t *addrlen);
int     accept_timeout(int sockfd, struct sockaddr *addr, socklen_t *addrlen, uint32_t timeout_ms);
int     connect(int sockfd, const struct sockaddr *addr, socklen_t addrlen);
ssize_t send(int sockfd, const void *buf, size_t len, int flags);
ssize_t recv(int sockfd, void *buf, size_t len, int flags);
ssize_t socket_sendto(int sockfd, const void *buf, size_t len, int flags,
                      const struct sockaddr *dest_addr, socklen_t addrlen);
ssize_t socket_recvfrom(int sockfd, void *buf, size_t len, int flags,
                        struct sockaddr *src_addr, socklen_t *addrlen);
int     socket_setsockopt(int sockfd, int level, int optname, const void *optval, socklen_t optlen);
int     socket_getsockopt(int sockfd, int level, int optname, void *optval, socklen_t *optlen);
int     socket_getsockname(int sockfd, struct sockaddr *addr, socklen_t *addrlen);
int     socket_getpeername(int sockfd, struct sockaddr *addr, socklen_t *addrlen);
int     socket_shutdown(int sockfd, int how);
short   socket_poll_mask(int sockfd);
int     socket_set_nonblock(int sockfd, bool nonblock);
bool    socket_get_nonblock(int sockfd, bool *out_nonblock);
bool    socket_is_valid(int sockfd);

int     socket_close(int sockfd);
int     close(int sockfd);

/* Helper for arbitrary-length addresses (supports 100+ chars, hostnames, DNS) */
int     connect_endpoint(int sockfd, const char *host_or_ip, uint16_t port);

void    socket_subsystem_init(void);
void    socket_udp_deliver(bool is_ipv6,
                           ip4_addr_t src_ip4, const uint8_t src_ip6[16],
                           ip4_addr_t dst_ip4, const uint8_t dst_ip6[16],
                           uint16_t src_port, uint16_t dst_port,
                           const void *payload, uint16_t len);

#endif /* IPO_NET_SOCKET_H */
