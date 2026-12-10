#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <net/net.h>
#include <net/ipv6.h>
#include <syscall.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

const struct in6_addr __attribute__((weak)) in6addr_any = IN6ADDR_ANY_INIT;
const struct in6_addr __attribute__((weak)) in6addr_loopback = IN6ADDR_LOOPBACK_INIT;
int __attribute__((weak)) h_errno = NETDB_SUCCESS;

static int sock_ret_errno(int rc) {
    if (rc >= 0) return rc;
    if (rc == -1) {
        errno = EIO;
        return -1;
    }
    errno = -rc;
    return -1;
}

static ssize_t sock_ssize_errno(int rc) {
    if (rc >= 0) return (ssize_t)rc;
    if (rc == -1) {
        errno = EIO;
        return -1;
    }
    errno = -rc;
    return -1;
}

static int net_socket_call(uint32_t syscall_number, uint32_t argc, uint32_t *argv) {
    return ipo_syscall(syscall_number, argc, argv);
}

int socket(int domain, int type, int protocol) {
    uint32_t args[3] = { (uint32_t)domain, (uint32_t)type, (uint32_t)protocol };
    return sock_ret_errno(net_socket_call(IPO_SYSCALL_NET_SOCKET, 3u, args));
}

int bind(int sockfd, const struct sockaddr *addr, socklen_t addrlen) {
    uint32_t args[3] = {
        (uint32_t)sockfd,
        (uint32_t)(uintptr_t)addr,
        addrlen
    };
    return sock_ret_errno(net_socket_call(IPO_SYSCALL_NET_BIND, 3u, args));
}

int listen(int sockfd, int backlog) {
    uint32_t args[2] = { (uint32_t)sockfd, (uint32_t)backlog };
    return sock_ret_errno(net_socket_call(IPO_SYSCALL_NET_LISTEN, 2u, args));
}

int accept_timeout(int sockfd, struct sockaddr *addr, socklen_t *addrlen, uint32_t timeout_ms) {
    uint32_t args[4] = {
        (uint32_t)sockfd,
        (uint32_t)(uintptr_t)addr,
        (uint32_t)(uintptr_t)addrlen,
        timeout_ms
    };
    return sock_ret_errno(net_socket_call(IPO_SYSCALL_NET_ACCEPT, 4u, args));
}

int accept(int sockfd, struct sockaddr *addr, socklen_t *addrlen) {
    return accept_timeout(sockfd, addr, addrlen, 0xFFFFFFFFu);
}

int connect(int sockfd, const struct sockaddr *addr, socklen_t addrlen) {
    uint32_t args[3] = {
        (uint32_t)sockfd,
        (uint32_t)(uintptr_t)addr,
        addrlen
    };
    return sock_ret_errno(net_socket_call(IPO_SYSCALL_NET_CONNECT, 3u, args));
}

int connect_endpoint(int sockfd, const char *host_or_ip, uint16_t port) {
    uint32_t args[3] = {
        (uint32_t)sockfd,
        (uint32_t)(uintptr_t)host_or_ip,
        (uint32_t)port
    };
    return sock_ret_errno(net_socket_call(IPO_SYSCALL_NET_CONNECT_ENDPOINT, 3u, args));
}

ssize_t send(int sockfd, const void *buf, size_t len, int flags) {
    uint32_t args[4] = {
        (uint32_t)sockfd,
        (uint32_t)(uintptr_t)buf,
        (uint32_t)len,
        (uint32_t)flags
    };
    return sock_ssize_errno(net_socket_call(IPO_SYSCALL_NET_SEND, 4u, args));
}

ssize_t recv(int sockfd, void *buf, size_t len, int flags) {
    uint32_t args[4] = {
        (uint32_t)sockfd,
        (uint32_t)(uintptr_t)buf,
        (uint32_t)len,
        (uint32_t)flags
    };
    return sock_ssize_errno(net_socket_call(IPO_SYSCALL_NET_RECV, 4u, args));
}

ssize_t __attribute__((weak)) sendto(int sockfd, const void *buf, size_t len, int flags,
               const struct sockaddr *dest_addr, socklen_t addrlen) {
    uint32_t args[6] = {
        (uint32_t)sockfd,
        (uint32_t)(uintptr_t)buf,
        (uint32_t)len,
        (uint32_t)flags,
        (uint32_t)(uintptr_t)dest_addr,
        addrlen
    };
    return sock_ssize_errno(net_socket_call(IPO_SYSCALL_NET_SENDTO, 6u, args));
}

ssize_t __attribute__((weak)) recvfrom(int sockfd, void *buf, size_t len, int flags,
                 struct sockaddr *src_addr, socklen_t *addrlen) {
    uint32_t args[6] = {
        (uint32_t)sockfd,
        (uint32_t)(uintptr_t)buf,
        (uint32_t)len,
        (uint32_t)flags,
        (uint32_t)(uintptr_t)src_addr,
        (uint32_t)(uintptr_t)addrlen
    };
    return sock_ssize_errno(net_socket_call(IPO_SYSCALL_NET_RECVFROM, 6u, args));
}

int __attribute__((weak)) setsockopt(int sockfd, int level, int optname, const void *optval, socklen_t optlen) {
    uint32_t args[5] = {
        (uint32_t)sockfd,
        (uint32_t)level,
        (uint32_t)optname,
        (uint32_t)(uintptr_t)optval,
        optlen
    };
    return sock_ret_errno(net_socket_call(IPO_SYSCALL_NET_SETSOCKOPT, 5u, args));
}

int __attribute__((weak)) getsockopt(int sockfd, int level, int optname, void *optval, socklen_t *optlen) {
    uint32_t args[5] = {
        (uint32_t)sockfd,
        (uint32_t)level,
        (uint32_t)optname,
        (uint32_t)(uintptr_t)optval,
        (uint32_t)(uintptr_t)optlen
    };
    return sock_ret_errno(net_socket_call(IPO_SYSCALL_NET_GETSOCKOPT, 5u, args));
}

int __attribute__((weak)) getsockname(int sockfd, struct sockaddr *addr, socklen_t *addrlen) {
    uint32_t args[3] = {
        (uint32_t)sockfd,
        (uint32_t)(uintptr_t)addr,
        (uint32_t)(uintptr_t)addrlen
    };
    return sock_ret_errno(net_socket_call(IPO_SYSCALL_NET_GETSOCKNAME, 3u, args));
}

int __attribute__((weak)) getpeername(int sockfd, struct sockaddr *addr, socklen_t *addrlen) {
    uint32_t args[3] = {
        (uint32_t)sockfd,
        (uint32_t)(uintptr_t)addr,
        (uint32_t)(uintptr_t)addrlen
    };
    return sock_ret_errno(net_socket_call(IPO_SYSCALL_NET_GETPEERNAME, 3u, args));
}

int __attribute__((weak)) shutdown(int sockfd, int how) {
    uint32_t args[2] = { (uint32_t)sockfd, (uint32_t)how };
    return sock_ret_errno(net_socket_call(IPO_SYSCALL_NET_SHUTDOWN, 2u, args));
}

int socket_close(int sockfd) {
    uint32_t args[1] = { (uint32_t)sockfd };
    return sock_ret_errno(net_socket_call(IPO_SYSCALL_NET_CLOSE, 1u, args));
}

int __attribute__((weak)) close(int sockfd) {
    return socket_close(sockfd);
}

/* ============================================================================
 * Hooks into lib/libc/unistd.c for transparent close/read/write/poll/select/fcntl
 * ============================================================================ */

int ipo_libc_socket_is_fd(int fd) {
    if (fd < IPO_SOCK_FD_BASE) return 0;
    uint32_t args[2] = { (uint32_t)fd, 0u };
    return net_socket_call(IPO_SYSCALL_NET_FCNTL, 2u, args) == 1;
}

ssize_t ipo_libc_socket_read(int fd, void *buf, size_t count) {
    return recv(fd, buf, count, 0);
}

ssize_t ipo_libc_socket_write(int fd, const void *buf, size_t count) {
    return send(fd, buf, count, 0);
}

int ipo_libc_socket_close(int fd) {
    return socket_close(fd);
}

short ipo_libc_socket_poll_mask(int fd) {
    uint32_t args[1] = { (uint32_t)fd };
    return (short)(uint16_t)net_socket_call(IPO_SYSCALL_NET_POLL_FD, 1u, args);
}

int ipo_libc_socket_fcntl(int fd, int cmd, long arg) {
    if (cmd == F_GETFD || cmd == F_SETFD) return 0;
    if (cmd == F_GETFL) {
        uint32_t args[2] = { (uint32_t)fd, 1u };
        int nb = net_socket_call(IPO_SYSCALL_NET_FCNTL, 2u, args);
        if (nb < 0) { errno = EBADF; return -1; }
        return nb ? O_NONBLOCK : 0;
    }
    if (cmd == F_SETFL) {
        uint32_t args[3] = { (uint32_t)fd, 2u, (arg & O_NONBLOCK) ? 1u : 0u };
        return sock_ret_errno(net_socket_call(IPO_SYSCALL_NET_FCNTL, 3u, args));
    }
    errno = EINVAL;
    return -1;
}

/* ============================================================================
 * POSIX address conversion & name resolution helpers
 * ============================================================================ */

int __attribute__((weak)) inet_pton(int af, const char *src, void *dst) {
    if (!src || !dst) {
        errno = EFAULT;
        return -1;
    }
    if (af == AF_INET) {
        ip4_addr_t ip = 0u;
        if (!str_to_ip(src, &ip)) return 0;
        ((struct in_addr *)dst)->s_addr = htonl(ip);
        return 1;
    }
    if (af == AF_INET6) {
        ip6_addr_t ip6;
        if (!str_to_ip6(src, &ip6)) return 0;
        memcpy(((struct in6_addr *)dst)->s6_addr, ip6.addr, 16u);
        return 1;
    }
    errno = EAFNOSUPPORT;
    return -1;
}

const char __attribute__((weak)) *inet_ntop(int af, const void *src, char *dst, socklen_t size) {
    if (!src || !dst || size == 0u) {
        errno = EINVAL;
        return NULL;
    }
    if (af == AF_INET) {
        if (size < 16u) { errno = ENOSPC; return NULL; }
        ip4_addr_t ip = ntohl(((const struct in_addr *)src)->s_addr);
        ip_to_str(ip, dst, size);
        return dst;
    }
    if (af == AF_INET6) {
        if (size < 46u) { errno = ENOSPC; return NULL; }
        ip6_addr_t ip6;
        memcpy(ip6.addr, ((const struct in6_addr *)src)->s6_addr, 16u);
        ip6_to_str(&ip6, dst, size);
        return dst;
    }
    errno = EAFNOSUPPORT;
    return NULL;
}

in_addr_t __attribute__((weak)) inet_addr(const char *cp) {
    struct in_addr a;
    if (inet_pton(AF_INET, cp, &a) != 1) return INADDR_NONE;
    return a.s_addr;
}

int __attribute__((weak)) inet_aton(const char *cp, struct in_addr *inp) {
    struct in_addr tmp;
    if (inet_pton(AF_INET, cp, &tmp) != 1) return 0;
    if (inp) *inp = tmp;
    return 1;
}

char __attribute__((weak)) *inet_ntoa(struct in_addr in) {
    static char buf[20];
    ip_to_str(ntohl(in.s_addr), buf, sizeof(buf));
    return buf;
}

struct hostent __attribute__((weak)) *gethostbyname(const char *name) {
    static struct hostent he;
    static char *aliases[1] = { NULL };
    static uint32_t addr_val = 0u;
    static char *addr_list[2] = { (char *)&addr_val, NULL };
    static char host_buf[256];

    if (!name) {
        h_errno = HOST_NOT_FOUND;
        return NULL;
    }
    ip4_addr_t ip = 0u;
    if (!str_to_ip(name, &ip)) {
        uint32_t args[3] = { (uint32_t)(uintptr_t)name, (uint32_t)(uintptr_t)&ip, 3000u };
        if (ipo_syscall(IPO_SYSCALL_NET_DNS_RESOLVE, 3u, args) != 1) {
            h_errno = HOST_NOT_FOUND;
            return NULL;
        }
    }
    addr_val = htonl(ip);
    strncpy(host_buf, name, sizeof(host_buf) - 1u);
    host_buf[sizeof(host_buf) - 1u] = '\0';
    he.h_name = host_buf;
    he.h_aliases = aliases;
    he.h_addrtype = AF_INET;
    he.h_length = 4;
    he.h_addr_list = addr_list;
    h_errno = NETDB_SUCCESS;
    return &he;
}

int __attribute__((weak)) getaddrinfo(const char *node, const char *service,
                const struct addrinfo *hints, struct addrinfo **res) {
    if (!res) return EAI_FAIL;
    *res = NULL;

    uint16_t port = 0u;
    if (service && service[0] != '\0') {
        long p = strtol(service, NULL, 10);
        if (p < 0 || p > 65535) return EAI_SERVICE;
        port = (uint16_t)p;
    }

    int want_fam = hints ? hints->ai_family : AF_UNSPEC;
    int want_type = hints ? hints->ai_socktype : 0;
    int want_proto = hints ? hints->ai_protocol : 0;
    int flags = hints ? hints->ai_flags : 0;

    if (want_fam != AF_UNSPEC && want_fam != AF_INET && want_fam != AF_INET6) {
        return EAI_FAMILY;
    }

    ip4_addr_t ip4 = 0u;
    ip6_addr_t ip6;
    bool have4 = false, have6 = false;

    if (!node || node[0] == '\0') {
        if (want_fam == AF_INET || want_fam == AF_UNSPEC) {
            ip4 = (flags & AI_PASSIVE) ? INADDR_ANY : INADDR_LOOPBACK;
            have4 = true;
        }
        if (want_fam == AF_INET6 || want_fam == AF_UNSPEC) {
            if (flags & AI_PASSIVE) memset(ip6.addr, 0, 16u);
            else { memset(ip6.addr, 0, 15u); ip6.addr[15] = 1u; }
            have6 = true;
        }
    } else if (strcmp(node, "localhost") == 0) {
        if (want_fam == AF_INET || want_fam == AF_UNSPEC) { ip4 = INADDR_LOOPBACK; have4 = true; }
        if (want_fam == AF_INET6 || want_fam == AF_UNSPEC) {
            memset(ip6.addr, 0, 15u); ip6.addr[15] = 1u; have6 = true;
        }
    } else if (str_to_ip(node, &ip4)) {
        if (want_fam == AF_INET6) return EAI_NONAME;
        have4 = true;
    } else if (str_to_ip6(node, &ip6)) {
        if (want_fam == AF_INET) return EAI_NONAME;
        have6 = true;
    } else if ((flags & AI_NUMERICHOST) == 0 && (want_fam == AF_INET || want_fam == AF_UNSPEC)) {
        uint32_t args[3] = { (uint32_t)(uintptr_t)node, (uint32_t)(uintptr_t)&ip4, 3000u };
        if (ipo_syscall(IPO_SYSCALL_NET_DNS_RESOLVE, 3u, args) == 1) {
            have4 = true;
        }
    }

    if (!have4 && !have6) return EAI_NONAME;

    struct addrinfo *head = NULL;
    struct addrinfo **tail = &head;

    if (have4) {
        struct addrinfo *ai = (struct addrinfo *)calloc(1u, sizeof(struct addrinfo));
        struct sockaddr_in *sa = (struct sockaddr_in *)calloc(1u, sizeof(struct sockaddr_in));
        if (!ai || !sa) { free(ai); free(sa); freeaddrinfo(head); return EAI_MEMORY; }
        sa->sin_family = AF_INET;
        sa->sin_port = htons(port);
        sa->sin_addr.s_addr = htonl(ip4);
        ai->ai_family = AF_INET;
        ai->ai_socktype = want_type ? want_type : SOCK_STREAM;
        ai->ai_protocol = want_proto;
        ai->ai_addrlen = sizeof(struct sockaddr_in);
        ai->ai_addr = (struct sockaddr *)sa;
        *tail = ai;
        tail = &ai->ai_next;
    }

    if (have6) {
        struct addrinfo *ai = (struct addrinfo *)calloc(1u, sizeof(struct addrinfo));
        struct sockaddr_in6 *sa6 = (struct sockaddr_in6 *)calloc(1u, sizeof(struct sockaddr_in6));
        if (!ai || !sa6) { free(ai); free(sa6); freeaddrinfo(head); return EAI_MEMORY; }
        sa6->sin6_family = AF_INET6;
        sa6->sin6_port = htons(port);
        memcpy(sa6->sin6_addr.s6_addr, ip6.addr, 16u);
        ai->ai_family = AF_INET6;
        ai->ai_socktype = want_type ? want_type : SOCK_STREAM;
        ai->ai_protocol = want_proto;
        ai->ai_addrlen = sizeof(struct sockaddr_in6);
        ai->ai_addr = (struct sockaddr *)sa6;
        *tail = ai;
        tail = &ai->ai_next;
    }

    *res = head;
    return 0;
}

void __attribute__((weak)) freeaddrinfo(struct addrinfo *res) {
    while (res) {
        struct addrinfo *next = res->ai_next;
        free(res->ai_addr);
        free(res->ai_canonname);
        free(res);
        res = next;
    }
}

const char __attribute__((weak)) *gai_strerror(int errcode) {
    switch (errcode) {
        case 0:            return "Success";
        case EAI_BADFLAGS: return "Bad flags";
        case EAI_NONAME:   return "Name or service not known";
        case EAI_AGAIN:    return "Temporary failure in name resolution";
        case EAI_FAIL:     return "Non-recoverable failure";
        case EAI_FAMILY:   return "Address family not supported";
        case EAI_SOCKTYPE: return "Socket type not supported";
        case EAI_SERVICE:  return "Service not supported";
        case EAI_MEMORY:   return "Memory allocation failure";
        default:           return "Unknown resolver error";
    }
}
