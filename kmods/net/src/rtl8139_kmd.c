#include <driver/net/rtl8139.h>
#include <driver/net/nic_ops.h>
#include <driver/net/pci.h>
#include <net/ethernet.h>
#include <net/net.h>
#include <net/ipv6.h>
#include <net/dhcp.h>
#include <net/net_lock.h>
#include <net/net_state.h>
#include <net/dns.h>
#include <net/icmp.h>
#include <net/socket.h>
#include <kernel/driver.h>
#include <kernel/device.h>

#define KMOD_HOOK_CONTINUOUS_TICK (1u << 0)

typedef struct kmod_hooks {
    char       *name;
    uint32_t    mod_id;
    uint32_t    flags;
    void      (*on_tick)(void);
    bool      (*on_key)(uint8_t scancode, bool is_break);
    int       (*on_command)(const char *cmd, int argc, char **argv);
    char      (*on_char_output)(char c);
    struct kmod_hooks *next;
} kmod_hooks_t;

extern int kmod_register_hooks(const kmod_hooks_t *hooks);
extern int kmod_unregister_hooks(const char *name);
#include <kernel/async.h>
#include <kernel/ext.h>
#include <memory/kmalloc.h>
#include <syscall.h>
#include <string.h>
#include <stdio.h>
#include <slate_settings.h>

typedef uint32_t (*ipo_syscall_handler_t)(uint32_t, uint32_t, uint32_t *);
extern void ipo_register_syscall(uint32_t num, ipo_syscall_handler_t handler);
extern void ipo_unregister_syscall(uint32_t num);
extern bool ipo_syscall_user_buf_ok(const void *ptr, uint32_t length);
extern bool ipo_syscall_user_str_ok(const char *s);

#define IPO_SYSCALL_NET_SENDTO        0x2200u
#define IPO_SYSCALL_NET_RECVFROM      0x2201u
#define IPO_SYSCALL_NET_SETSOCKOPT    0x2202u
#define IPO_SYSCALL_NET_GETSOCKOPT    0x2203u
#define IPO_SYSCALL_NET_GETSOCKNAME   0x2204u
#define IPO_SYSCALL_NET_GETPEERNAME   0x2205u
#define IPO_SYSCALL_NET_SHUTDOWN      0x2206u
#define IPO_SYSCALL_NET_POLL_FD       0x2207u
#define IPO_SYSCALL_NET_FCNTL         0x2208u
#define IPO_SYSCALL_NET_GET_IF6       0x2209u
#define IPO_SYSCALL_NET_SET_IP6       0x220Au
#define IPO_SYSCALL_NET_ICMP6_PING    0x220Bu

uint32_t g_rtl8139_chan_id = 0u;
static uint32_t s_rtl8139_ext_id = 0u;
static uint32_t s_ipv6_ext_id = 0u;
static uint32_t s_net_de_tab_id = 0u;
static kmod_hooks_t s_rtl8139_hooks;

static size_t sockaddr_min_len(const struct sockaddr *sa, socklen_t len) {
    if (!sa || len < sizeof(uint16_t)) return 0u;
    if (sa->sa_family == AF_INET6) return sizeof(struct sockaddr_in6_k);
    return sizeof(struct sockaddr_in);
}

/* ============================================================================
 * Dynamic Network Syscall Handlers (0x1090..0x109F and 0x2200..0x220B)
 * ============================================================================ */

static uint32_t kmd_sys_net_dns_resolve(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 3u || !argv || !argv[0] || !argv[1]) return 0u;
    const char *user_hostname = (const char *)(uintptr_t)argv[0];
    if (!ipo_syscall_user_str_ok(user_hostname)) return 0u;
    size_t host_len = strlen(user_hostname);
    char *hostname = (char *)kmalloc(host_len + 1u);
    if (!hostname) return 0u;
    memcpy(hostname, user_hostname, host_len + 1u);

    uint32_t timeout_ms = argv[2];
    uint32_t max_retries = (argc >= 4u) ? argv[3] : 0u;
    uint32_t retry_interval_ms = (argc >= 5u) ? argv[4] : 0u;

    ip4_addr_t resolved_ip = 0u;
    net_lock_acquire();
    bool ok = dns_resolve_ex(hostname, &resolved_ip, timeout_ms, max_retries, retry_interval_ms);
    net_lock_release();
    kfree(hostname);
    if (!ok) return 0u;
    ip4_addr_t *user_out = (ip4_addr_t *)(uintptr_t)argv[1];
    if (!ipo_syscall_user_buf_ok(user_out, sizeof(ip4_addr_t))) return 0u;
    *user_out = resolved_ip;
    return 1u;
}

static uint32_t kmd_sys_net_icmp_send(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 6u || !argv || (argv[5] > 0u && !argv[4]) || argv[5] > UINT16_MAX) {
        return (uint32_t)-1;
    }
    const void *data = (const void *)(uintptr_t)argv[4];
    if (!ipo_syscall_user_buf_ok(data, argv[5])) return (uint32_t)-1;
    void *copy = (argv[5] > 0u) ? kmalloc(argv[5]) : NULL;
    if (argv[5] > 0u && !copy) return (uint32_t)-1;
    if (copy) memcpy(copy, data, argv[5]);
    net_lock_acquire();
    int rc = icmp_send_echo(argv[0], (uint16_t)argv[1], (uint16_t)argv[2],
                            (uint8_t)argv[3], copy, (uint16_t)argv[5]);
    net_lock_release();
    if (copy) kfree(copy);
    return (uint32_t)rc;
}

static uint32_t kmd_sys_net_icmp_poll(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 4u || !argv || !argv[2]) return 0u;
    icmp_echo_reply_t *user_reply = (icmp_echo_reply_t *)(uintptr_t)argv[2];
    if (!ipo_syscall_user_buf_ok(user_reply, sizeof(*user_reply))) return 0u;
    icmp_echo_reply_t reply_tmp;
    net_lock_acquire();
    bool ok = icmp_poll_reply((uint16_t)argv[0], (uint16_t)argv[1], &reply_tmp, argv[3]);
    net_lock_release();
    if (!ok) return 0u;
    memcpy(user_reply, &reply_tmp, sizeof(reply_tmp));
    return 1u;
}

static uint32_t kmd_sys_net_socket(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 3u || !argv) return (uint32_t)-1;
    net_lock_acquire();
    int fd = socket((int)argv[0], (int)argv[1], (int)argv[2]);
    net_lock_release();
    return (uint32_t)fd;
}

static uint32_t kmd_sys_net_bind(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 3u || !argv || !argv[1] || argv[2] < sizeof(struct sockaddr_in)) return (uint32_t)-22;
    const void *user_addr = (const void *)(uintptr_t)argv[1];
    socklen_t alen = (socklen_t)argv[2];
    if (alen > 128u) alen = 128u;
    if (!ipo_syscall_user_buf_ok(user_addr, alen)) return (uint32_t)-14;
    uint8_t addrbuf[128];
    memset(addrbuf, 0, sizeof(addrbuf));
    memcpy(addrbuf, user_addr, alen);
    size_t need = sockaddr_min_len((const struct sockaddr *)addrbuf, alen);
    if (need == 0u || alen < need) return (uint32_t)-22;
    net_lock_acquire();
    int rc = bind((int)argv[0], (const struct sockaddr *)addrbuf, alen);
    net_lock_release();
    return (uint32_t)rc;
}

static uint32_t kmd_sys_net_listen(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 2u || !argv) return (uint32_t)-1;
    net_lock_acquire();
    int rc = listen((int)argv[0], (int)argv[1]);
    net_lock_release();
    return (uint32_t)rc;
}

static uint32_t kmd_sys_net_accept(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 4u || !argv) return (uint32_t)-1;
    socklen_t cap = 0u;
    if (argv[1] && argv[2]) {
        if (!ipo_syscall_user_buf_ok((void *)(uintptr_t)argv[2], sizeof(socklen_t))) return (uint32_t)-14;
        cap = *(socklen_t *)(uintptr_t)argv[2];
        if (cap > 128u) cap = 128u;
        if (cap > 0u && !ipo_syscall_user_buf_ok((void *)(uintptr_t)argv[1], cap)) return (uint32_t)-14;
    } else if (argv[1]) {
        cap = sizeof(struct sockaddr_in);
        if (!ipo_syscall_user_buf_ok((void *)(uintptr_t)argv[1], cap)) return (uint32_t)-14;
    }
    uint8_t addrbuf[128];
    socklen_t out_len = cap;
    net_lock_acquire();
    int client_fd = accept_timeout((int)argv[0],
                                   argv[1] ? (struct sockaddr *)addrbuf : NULL,
                                   argv[1] ? &out_len : NULL,
                                   argv[3]);
    net_lock_release();
    if (client_fd >= 0 && argv[1]) {
        socklen_t cpy = (out_len < cap) ? out_len : cap;
        if (cpy > 0u) memcpy((void *)(uintptr_t)argv[1], addrbuf, cpy);
        if (argv[2]) *(socklen_t *)(uintptr_t)argv[2] = out_len;
    }
    return (uint32_t)client_fd;
}

static uint32_t kmd_sys_net_connect(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 3u || !argv || !argv[1] || argv[2] < sizeof(struct sockaddr_in)) return (uint32_t)-22;
    const void *user_addr = (const void *)(uintptr_t)argv[1];
    socklen_t alen = (socklen_t)argv[2];
    if (alen > 128u) alen = 128u;
    if (!ipo_syscall_user_buf_ok(user_addr, alen)) return (uint32_t)-14;
    uint8_t addrbuf[128];
    memset(addrbuf, 0, sizeof(addrbuf));
    memcpy(addrbuf, user_addr, alen);
    size_t need = sockaddr_min_len((const struct sockaddr *)addrbuf, alen);
    if (need == 0u || alen < need) return (uint32_t)-22;
    net_lock_acquire();
    int rc = connect((int)argv[0], (const struct sockaddr *)addrbuf, alen);
    net_lock_release();
    return (uint32_t)rc;
}

static uint32_t kmd_sys_net_connect_endpoint(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 3u || !argv || !argv[1] || argv[2] > UINT16_MAX) return (uint32_t)-1;
    const char *user_host = (const char *)(uintptr_t)argv[1];
    if (!ipo_syscall_user_str_ok(user_host)) return (uint32_t)-1;
    size_t host_len = strlen(user_host);
    char *host = (char *)kmalloc(host_len + 1u);
    if (!host) return (uint32_t)-1;
    memcpy(host, user_host, host_len + 1u);
    net_lock_acquire();
    uint32_t ret = (uint32_t)connect_endpoint((int)argv[0], host, (uint16_t)argv[2]);
    net_lock_release();
    kfree(host);
    return ret;
}

static uint32_t kmd_sys_net_send(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 4u || !argv || !argv[1] || argv[2] == 0u) return (uint32_t)-1;
    const void *user_buf = (const void *)(uintptr_t)argv[1];
    if (!ipo_syscall_user_buf_ok(user_buf, argv[2])) return (uint32_t)-1;
    void *buffer = kmalloc(argv[2]);
    if (!buffer) return (uint32_t)-1;
    memcpy(buffer, user_buf, argv[2]);
    net_lock_acquire();
    ssize_t result = send((int)argv[0], buffer, argv[2], (int)argv[3]);
    net_lock_release();
    kfree(buffer);
    return (uint32_t)result;
}

static uint32_t kmd_sys_net_recv(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 4u || !argv || !argv[1] || argv[2] == 0u) return (uint32_t)-1;
    void *user_buf = (void *)(uintptr_t)argv[1];
    if (!ipo_syscall_user_buf_ok(user_buf, argv[2])) return (uint32_t)-1;
    void *buffer = kmalloc(argv[2]);
    if (!buffer) return (uint32_t)-1;
    net_lock_acquire();
    ssize_t result = recv((int)argv[0], buffer, argv[2], (int)argv[3]);
    net_lock_release();
    if (result > 0) memcpy(user_buf, buffer, (size_t)result);
    kfree(buffer);
    return (uint32_t)result;
}

static uint32_t kmd_sys_net_close(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 1u || !argv) return (uint32_t)-1;
    net_lock_acquire();
    int rc = socket_close((int)argv[0]);
    net_lock_release();
    return (uint32_t)rc;
}

static uint32_t kmd_sys_net_poll(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num; (void)argc; (void)argv;
    net_lock_acquire();
    net_poll();
    net_lock_release();
    return 0u;
}

static uint32_t kmd_sys_net_get_interface(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 1u || !argv || !argv[0]) return 0u;
    net_if_t *out = (net_if_t *)(uintptr_t)argv[0];
    if (!ipo_syscall_user_buf_ok(out, sizeof(*out))) return 0u;
    net_lock_acquire();
    net_if_t *netif = net_get_interface();
    if (!netif) {
        net_lock_release();
        return 0u;
    }
    net_if_t tmp = *netif;
    net_lock_release();
    memcpy(out, &tmp, sizeof(tmp));
    return 1u;
}

static uint32_t kmd_sys_net_init(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num; (void)argc; (void)argv;
    net_lock_acquire();
    bool ok = net_init();
    net_lock_release();
    return ok ? 1u : 0u;
}

static uint32_t kmd_sys_net_set_ip(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 4u || !argv) return (uint32_t)-1;
    net_lock_acquire();
    net_set_ip(argv[0], argv[1], argv[2], argv[3]);
    net_lock_release();
    return 0u;
}

/* Extended Dual-Stack & Socket Syscalls (0x2200..0x220B) */

static uint32_t kmd_sys_net_sendto(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 6u || !argv || !argv[1] || argv[2] == 0u || argv[2] > 65507u) return (uint32_t)-22;
    const void *user_buf = (const void *)(uintptr_t)argv[1];
    if (!ipo_syscall_user_buf_ok(user_buf, argv[2])) return (uint32_t)-14;

    uint8_t addrbuf[128];
    bool has_addr = (argv[4] != 0u && argv[5] > 0u);
    socklen_t alen = (socklen_t)argv[5];
    if (has_addr) {
        if (alen > 128u) alen = 128u;
        if (!ipo_syscall_user_buf_ok((const void *)(uintptr_t)argv[4], alen)) return (uint32_t)-14;
        memset(addrbuf, 0, sizeof(addrbuf));
        memcpy(addrbuf, (const void *)(uintptr_t)argv[4], alen);
    }

    void *kbuf = kmalloc(argv[2]);
    if (!kbuf) return (uint32_t)-12;
    memcpy(kbuf, user_buf, argv[2]);

    net_lock_acquire();
    ssize_t rc = socket_sendto((int)argv[0], kbuf, argv[2], (int)argv[3],
                               has_addr ? (const struct sockaddr *)addrbuf : NULL, alen);
    net_lock_release();
    kfree(kbuf);
    return (uint32_t)rc;
}

static uint32_t kmd_sys_net_recvfrom(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 6u || !argv || !argv[1] || argv[2] == 0u) return (uint32_t)-22;
    void *user_buf = (void *)(uintptr_t)argv[1];
    if (!ipo_syscall_user_buf_ok(user_buf, argv[2])) return (uint32_t)-14;

    socklen_t cap = 0u;
    if (argv[4] && argv[5]) {
        if (!ipo_syscall_user_buf_ok((void *)(uintptr_t)argv[5], sizeof(socklen_t))) return (uint32_t)-14;
        cap = *(socklen_t *)(uintptr_t)argv[5];
        if (cap > 128u) cap = 128u;
        if (cap > 0u && !ipo_syscall_user_buf_ok((void *)(uintptr_t)argv[4], cap)) return (uint32_t)-14;
    }

    void *kbuf = kmalloc(argv[2]);
    if (!kbuf) return (uint32_t)-12;

    uint8_t addrbuf[128];
    socklen_t out_len = cap;
    net_lock_acquire();
    ssize_t rc = socket_recvfrom((int)argv[0], kbuf, argv[2], (int)argv[3],
                                 argv[4] ? (struct sockaddr *)addrbuf : NULL,
                                 argv[4] ? &out_len : NULL);
    net_lock_release();

    if (rc > 0) {
        memcpy(user_buf, kbuf, (size_t)rc);
        if (argv[4] && argv[5]) {
            socklen_t cpy = (out_len < cap) ? out_len : cap;
            if (cpy > 0u) memcpy((void *)(uintptr_t)argv[4], addrbuf, cpy);
            *(socklen_t *)(uintptr_t)argv[5] = out_len;
        }
    }
    kfree(kbuf);
    return (uint32_t)rc;
}

static uint32_t kmd_sys_net_setsockopt(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 5u || !argv || !argv[3] || argv[4] == 0u || argv[4] > 64u) return (uint32_t)-22;
    if (!ipo_syscall_user_buf_ok((const void *)(uintptr_t)argv[3], argv[4])) return (uint32_t)-14;
    uint8_t optbuf[64];
    memcpy(optbuf, (const void *)(uintptr_t)argv[3], argv[4]);
    net_lock_acquire();
    int rc = socket_setsockopt((int)argv[0], (int)argv[1], (int)argv[2], optbuf, (socklen_t)argv[4]);
    net_lock_release();
    return (uint32_t)rc;
}

static uint32_t kmd_sys_net_getsockopt(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 5u || !argv || !argv[3] || !argv[4]) return (uint32_t)-22;
    if (!ipo_syscall_user_buf_ok((void *)(uintptr_t)argv[4], sizeof(socklen_t))) return (uint32_t)-14;
    socklen_t len = *(socklen_t *)(uintptr_t)argv[4];
    if (len == 0u || len > 64u) return (uint32_t)-22;
    if (!ipo_syscall_user_buf_ok((void *)(uintptr_t)argv[3], len)) return (uint32_t)-14;
    uint8_t optbuf[64];
    net_lock_acquire();
    int rc = socket_getsockopt((int)argv[0], (int)argv[1], (int)argv[2], optbuf, &len);
    net_lock_release();
    if (rc == 0) {
        memcpy((void *)(uintptr_t)argv[3], optbuf, len);
        *(socklen_t *)(uintptr_t)argv[4] = len;
    }
    return (uint32_t)rc;
}

static uint32_t kmd_sys_net_getname(uint32_t num, uint32_t argc, uint32_t *argv) {
    if (argc < 3u || !argv || !argv[1] || !argv[2]) return (uint32_t)-22;
    if (!ipo_syscall_user_buf_ok((void *)(uintptr_t)argv[2], sizeof(socklen_t))) return (uint32_t)-14;
    socklen_t cap = *(socklen_t *)(uintptr_t)argv[2];
    if (cap > 128u) cap = 128u;
    if (cap == 0u || !ipo_syscall_user_buf_ok((void *)(uintptr_t)argv[1], cap)) return (uint32_t)-14;
    uint8_t addrbuf[128];
    socklen_t out_len = cap;
    net_lock_acquire();
    int rc = (num == IPO_SYSCALL_NET_GETPEERNAME)
           ? socket_getpeername((int)argv[0], (struct sockaddr *)addrbuf, &out_len)
           : socket_getsockname((int)argv[0], (struct sockaddr *)addrbuf, &out_len);
    net_lock_release();
    if (rc == 0) {
        socklen_t cpy = (out_len < cap) ? out_len : cap;
        memcpy((void *)(uintptr_t)argv[1], addrbuf, cpy);
        *(socklen_t *)(uintptr_t)argv[2] = out_len;
    }
    return (uint32_t)rc;
}

static uint32_t kmd_sys_net_shutdown(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 2u || !argv) return (uint32_t)-22;
    net_lock_acquire();
    int rc = socket_shutdown((int)argv[0], (int)argv[1]);
    net_lock_release();
    return (uint32_t)rc;
}

static uint32_t kmd_sys_net_poll_fd(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 1u || !argv) return 0x0020u; /* POLLNVAL */
    net_lock_acquire();
    short mask = socket_poll_mask((int)argv[0]);
    net_lock_release();
    return (uint32_t)(uint16_t)mask;
}

static uint32_t kmd_sys_net_fcntl(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 2u || !argv) return (uint32_t)-22;
    uint32_t op = argv[1];
    net_lock_acquire();
    int rc = -22;
    if (op == 0u) { /* is valid */
        rc = socket_is_valid((int)argv[0]) ? 1 : 0;
    } else if (op == 1u) { /* get nonblock */
        bool nb = false;
        rc = socket_get_nonblock((int)argv[0], &nb) ? (nb ? 1 : 0) : -9;
    } else if (op == 2u && argc >= 3u) { /* set nonblock */
        rc = socket_set_nonblock((int)argv[0], argv[2] != 0u);
    }
    net_lock_release();
    return (uint32_t)rc;
}

static uint32_t kmd_sys_net_get_if6(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 1u || !argv || !argv[0]) return 0u;
    net_if6_t *out = (net_if6_t *)(uintptr_t)argv[0];
    if (!ipo_syscall_user_buf_ok(out, sizeof(*out))) return 0u;
    net_lock_acquire();
    net_if6_t *if6 = net_get_interface6();
    if (!if6) {
        net_lock_release();
        return 0u;
    }
    net_if6_t tmp = *if6;
    net_lock_release();
    memcpy(out, &tmp, sizeof(tmp));
    return 1u;
}

static uint32_t kmd_sys_net_set_ip6(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 4u || !argv) return (uint32_t)-22;
    ip6_addr_t gip, gw, dns;
    ip6_set_any(&gip);
    ip6_set_any(&gw);
    ip6_set_any(&dns);
    if (argv[0]) {
        if (!ipo_syscall_user_buf_ok((const void *)(uintptr_t)argv[0], sizeof(ip6_addr_t))) return (uint32_t)-14;
        memcpy(&gip, (const void *)(uintptr_t)argv[0], sizeof(ip6_addr_t));
    }
    if (argv[2]) {
        if (!ipo_syscall_user_buf_ok((const void *)(uintptr_t)argv[2], sizeof(ip6_addr_t))) return (uint32_t)-14;
        memcpy(&gw, (const void *)(uintptr_t)argv[2], sizeof(ip6_addr_t));
    }
    if (argv[3]) {
        if (!ipo_syscall_user_buf_ok((const void *)(uintptr_t)argv[3], sizeof(ip6_addr_t))) return (uint32_t)-14;
        memcpy(&dns, (const void *)(uintptr_t)argv[3], sizeof(ip6_addr_t));
    }
    net_lock_acquire();
    net_set_ip6(&gip, (uint8_t)argv[1], &gw, &dns);
    net_lock_release();
    return 0u;
}

static uint32_t kmd_sys_net_icmp6_ping(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 4u || !argv || !argv[0]) return (uint32_t)-22;
    if (!ipo_syscall_user_buf_ok((const void *)(uintptr_t)argv[0], sizeof(ip6_addr_t))) return (uint32_t)-14;
    ip6_addr_t dst;
    memcpy(&dst, (const void *)(uintptr_t)argv[0], sizeof(dst));
    uint16_t id = (uint16_t)argv[1];
    uint16_t seq = (uint16_t)argv[2];
    uint32_t timeout_ms = argv[3];

    static const char payload[] = "ASHEN-ICMP6";
    net_lock_acquire();
    int rc = icmpv6_send_echo(&dst, id, seq, payload, (uint16_t)(sizeof(payload) - 1u));
    if (rc < 0) {
        net_lock_release();
        return (uint32_t)-101;
    }
    icmp6_echo_reply_t rep;
    bool ok = icmpv6_poll_reply(id, seq, &rep, timeout_ms);
    net_lock_release();
    return ok ? 1u : 0u;
}

static void register_net_syscalls(void) {
    ipo_register_syscall(IPO_SYSCALL_NET_DNS_RESOLVE, kmd_sys_net_dns_resolve);
    ipo_register_syscall(IPO_SYSCALL_NET_ICMP_SEND, kmd_sys_net_icmp_send);
    ipo_register_syscall(IPO_SYSCALL_NET_ICMP_POLL, kmd_sys_net_icmp_poll);
    ipo_register_syscall(IPO_SYSCALL_NET_SOCKET, kmd_sys_net_socket);
    ipo_register_syscall(IPO_SYSCALL_NET_BIND, kmd_sys_net_bind);
    ipo_register_syscall(IPO_SYSCALL_NET_LISTEN, kmd_sys_net_listen);
    ipo_register_syscall(IPO_SYSCALL_NET_ACCEPT, kmd_sys_net_accept);
    ipo_register_syscall(IPO_SYSCALL_NET_CONNECT, kmd_sys_net_connect);
    ipo_register_syscall(IPO_SYSCALL_NET_SEND, kmd_sys_net_send);
    ipo_register_syscall(IPO_SYSCALL_NET_RECV, kmd_sys_net_recv);
    ipo_register_syscall(IPO_SYSCALL_NET_CLOSE, kmd_sys_net_close);
    ipo_register_syscall(IPO_SYSCALL_NET_CONNECT_ENDPOINT, kmd_sys_net_connect_endpoint);
    ipo_register_syscall(IPO_SYSCALL_NET_POLL, kmd_sys_net_poll);
    ipo_register_syscall(IPO_SYSCALL_NET_GET_INTERFACE, kmd_sys_net_get_interface);
    ipo_register_syscall(IPO_SYSCALL_NET_INIT, kmd_sys_net_init);
    ipo_register_syscall(IPO_SYSCALL_NET_SET_IP, kmd_sys_net_set_ip);

    ipo_register_syscall(IPO_SYSCALL_NET_SENDTO, kmd_sys_net_sendto);
    ipo_register_syscall(IPO_SYSCALL_NET_RECVFROM, kmd_sys_net_recvfrom);
    ipo_register_syscall(IPO_SYSCALL_NET_SETSOCKOPT, kmd_sys_net_setsockopt);
    ipo_register_syscall(IPO_SYSCALL_NET_GETSOCKOPT, kmd_sys_net_getsockopt);
    ipo_register_syscall(IPO_SYSCALL_NET_GETSOCKNAME, kmd_sys_net_getname);
    ipo_register_syscall(IPO_SYSCALL_NET_GETPEERNAME, kmd_sys_net_getname);
    ipo_register_syscall(IPO_SYSCALL_NET_SHUTDOWN, kmd_sys_net_shutdown);
    ipo_register_syscall(IPO_SYSCALL_NET_POLL_FD, kmd_sys_net_poll_fd);
    ipo_register_syscall(IPO_SYSCALL_NET_FCNTL, kmd_sys_net_fcntl);
    ipo_register_syscall(IPO_SYSCALL_NET_GET_IF6, kmd_sys_net_get_if6);
    ipo_register_syscall(IPO_SYSCALL_NET_SET_IP6, kmd_sys_net_set_ip6);
    ipo_register_syscall(IPO_SYSCALL_NET_ICMP6_PING, kmd_sys_net_icmp6_ping);
}

static void unregister_net_syscalls(void) {
    ipo_unregister_syscall(IPO_SYSCALL_NET_DNS_RESOLVE);
    ipo_unregister_syscall(IPO_SYSCALL_NET_ICMP_SEND);
    ipo_unregister_syscall(IPO_SYSCALL_NET_ICMP_POLL);
    ipo_unregister_syscall(IPO_SYSCALL_NET_SOCKET);
    ipo_unregister_syscall(IPO_SYSCALL_NET_BIND);
    ipo_unregister_syscall(IPO_SYSCALL_NET_LISTEN);
    ipo_unregister_syscall(IPO_SYSCALL_NET_ACCEPT);
    ipo_unregister_syscall(IPO_SYSCALL_NET_CONNECT);
    ipo_unregister_syscall(IPO_SYSCALL_NET_SEND);
    ipo_unregister_syscall(IPO_SYSCALL_NET_RECV);
    ipo_unregister_syscall(IPO_SYSCALL_NET_CLOSE);
    ipo_unregister_syscall(IPO_SYSCALL_NET_CONNECT_ENDPOINT);
    ipo_unregister_syscall(IPO_SYSCALL_NET_POLL);
    ipo_unregister_syscall(IPO_SYSCALL_NET_GET_INTERFACE);
    ipo_unregister_syscall(IPO_SYSCALL_NET_INIT);
    ipo_unregister_syscall(IPO_SYSCALL_NET_SET_IP);

    ipo_unregister_syscall(IPO_SYSCALL_NET_SENDTO);
    ipo_unregister_syscall(IPO_SYSCALL_NET_RECVFROM);
    ipo_unregister_syscall(IPO_SYSCALL_NET_SETSOCKOPT);
    ipo_unregister_syscall(IPO_SYSCALL_NET_GETSOCKOPT);
    ipo_unregister_syscall(IPO_SYSCALL_NET_GETSOCKNAME);
    ipo_unregister_syscall(IPO_SYSCALL_NET_GETPEERNAME);
    ipo_unregister_syscall(IPO_SYSCALL_NET_SHUTDOWN);
    ipo_unregister_syscall(IPO_SYSCALL_NET_POLL_FD);
    ipo_unregister_syscall(IPO_SYSCALL_NET_FCNTL);
    ipo_unregister_syscall(IPO_SYSCALL_NET_GET_IF6);
    ipo_unregister_syscall(IPO_SYSCALL_NET_SET_IP6);
    ipo_unregister_syscall(IPO_SYSCALL_NET_ICMP6_PING);
}

/* ============================================================================
 * Universal Hardware Channel Callbacks for eth0
 * ============================================================================ */

static int rtl_chan_tx(const void *frame, uint32_t len, void *priv) {
    (void)priv;
    if (len > 0xFFFFu) return -1;
    net_lock_acquire();
    int rc = rtl8139_send_packet(frame, (uint16_t)len);
    net_lock_release();
    return rc;
}

static uint16_t s_bound_vid = 0u;
static uint16_t s_bound_did = 0u;
static uint8_t  s_bound_bus = 0u;
static uint8_t  s_bound_slot = 0u;
static uint8_t  s_bound_func = 0u;
static bool     s_bound_valid = false;

static int rtl_chan_rx(void *buf, uint32_t max_len, void *priv) {
    (void)priv;
    net_lock_acquire();
    int got = rtl8139_receive_packet(buf, max_len);
    if (got > 0 && got <= 65535 && net_get_interface() != NULL) {
        eth_receive(buf, (uint16_t)got);
    }
    net_lock_release();
    return got;
}

static int rtl_chan_peek(void *priv) {
    (void)priv;
    net_lock_acquire();
    int rc = rtl8139_peek_packet_size();
    net_lock_release();
    return rc;
}

static bool rtl_chan_link_up(void *priv) {
    (void)priv;
    net_lock_acquire();
    bool up = rtl8139_is_link_up();
    net_lock_release();
    return up;
}

static int rtl_ext_invoke(uint32_t op, uintptr_t a0, uintptr_t a1,
                          uintptr_t a2, uintptr_t a3, void *priv) {
    (void)priv;
    int rc = -1;
    net_lock_acquire();
    switch (op) {
        case 0u:
            rc = rtl8139_is_link_up() ? 1 : 0;
            break;
        case 1u: {
            net_if_t *nif = net_get_interface();
            rc = nif ? (int)nif->ip : 0;
            break;
        }
        case 2u:
            rc = rtl8139_send_packet((const void *)a0, (uint16_t)a1);
            break;
        case 3u:
            net_set_ip((ip4_addr_t)a0, (ip4_addr_t)a1, (ip4_addr_t)a2, (ip4_addr_t)a3);
            rc = 0;
            break;
        case 4u:
            net_poll();
            rc = 0;
            break;
        default:
            rc = -1;
            break;
    }
    net_lock_release();
    return rc;
}

static int ipv6_ext_invoke(uint32_t op, uintptr_t a0, uintptr_t a1,
                           uintptr_t a2, uintptr_t a3, void *priv) {
    (void)a2; (void)a3; (void)priv;
    int rc = -1;
    net_lock_acquire();
    net_if6_t *if6 = net_get_interface6();
    switch (op) {
        case 0u:
            rc = (if6 && (if6->has_link_local || if6->has_global)) ? 1 : 0;
            break;
        case 1u:
            if (if6 && a0 && a1 >= sizeof(net_if6_t)) {
                memcpy((void *)a0, if6, sizeof(net_if6_t));
                rc = 0;
            }
            break;
        case 2u:
            icmpv6_send_rs();
            rc = 0;
            break;
        default:
            rc = -1;
            break;
    }
    net_lock_release();
    return rc;
}

/* ============================================================================
 * Driver Hook: Tick Polling & Dynamic Shell Command (`ifconfig`)
 * ============================================================================ */

static int net_de_on_change(const char *key, int32_t int_val, const char *str_val, void *ctx) {
    (void)int_val; (void)str_val; (void)ctx;
    if (strcmp(key, "dhcp_req") == 0) {
        net_lock_acquire();
        net_if_t *nif = net_get_interface();
        if (nif) {
            (void)dhcp_request_lease(1500u);
            net_poll();
        }
        net_lock_release();
        return 0;
    }
    return -1;
}

static int net_de_on_refresh(const char *key, int32_t *out_int, char *out_str, uint32_t str_cap, void *ctx) {
    (void)ctx; (void)out_int;
    if (strcmp(key, "nic_status") == 0 && out_str && str_cap > 0u) {
        snprintf(out_str, str_cap, "NIC:%s Link:%s",
                 rtl8139_is_present() ? nic_get_driver_name() : "loopback",
                 rtl_chan_link_up(NULL) ? "UP" : "DOWN");
        return 0;
    }
    if (strcmp(key, "ip4_addr") == 0 && out_str && str_cap > 0u) {
        net_if_t *nif = net_get_interface();
        if (nif) {
            uint32_t ip = nif->ip;
            snprintf(out_str, str_cap, "%u.%u.%u.%u",
                     (unsigned)((ip >> 24) & 0xFFu), (unsigned)((ip >> 16) & 0xFFu),
                     (unsigned)((ip >> 8) & 0xFFu), (unsigned)(ip & 0xFFu));
        } else {
            strncpy(out_str, "None", str_cap - 1u);
            out_str[str_cap - 1u] = '\0';
        }
        return 0;
    }
    if (strcmp(key, "ip6_status") == 0 && out_str && str_cap > 0u) {
        net_if6_t *if6 = net_get_interface6();
        snprintf(out_str, str_cap, "%s", if6 ? "IPv6 Active" : "Disabled");
        return 0;
    }
    return -1;
}

static void net_try_register_de_settings(void) {
    if (s_net_de_tab_id != 0u) return;
    if (ipo_ext_call(SLATE_SETTINGS_EXT_NAME, SLATE_SET_OP_PING, 0u, 0u, 0u, 0u) <= 0) return;

    slate_settings_tab_t tab;
    memset(&tab, 0, sizeof(tab));
    tab.magic = SLATE_SETTINGS_ABI_MAGIC;
    tab.version = SLATE_SETTINGS_ABI_VERSION;
    tab.struct_size = sizeof(tab);
    strncpy(tab.tab_id, "drv.network", sizeof(tab.tab_id) - 1u);
    strncpy(tab.title, "Network (NIC)", sizeof(tab.title) - 1u);
    strncpy(tab.subtitle, "IPv4/IPv6 Dual-Stack Driver (rtl8139.kmd)", sizeof(tab.subtitle) - 1u);
    tab.on_change = net_de_on_change;
    tab.on_refresh = net_de_on_refresh;

    int tid = ipo_ext_call(SLATE_SETTINGS_EXT_NAME, SLATE_SET_OP_REGISTER_TAB,
                           (uintptr_t)&tab, 0u, 0u, 0u);
    if (tid <= 0) return;
    s_net_de_tab_id = (uint32_t)tid;

    slate_settings_item_t it;
    memset(&it, 0, sizeof(it));
    it.type = SLATE_SET_INFO;
    strncpy(it.key, "nic_status", sizeof(it.key) - 1u);
    strncpy(it.label, "Adapter & Link", sizeof(it.label) - 1u);
    (void)ipo_ext_call(SLATE_SETTINGS_EXT_NAME, SLATE_SET_OP_ADD_ITEM, s_net_de_tab_id, (uintptr_t)&it, 0u, 0u);

    memset(&it, 0, sizeof(it));
    it.type = SLATE_SET_INFO;
    strncpy(it.key, "ip4_addr", sizeof(it.key) - 1u);
    strncpy(it.label, "IPv4 Address", sizeof(it.label) - 1u);
    (void)ipo_ext_call(SLATE_SETTINGS_EXT_NAME, SLATE_SET_OP_ADD_ITEM, s_net_de_tab_id, (uintptr_t)&it, 0u, 0u);

    memset(&it, 0, sizeof(it));
    it.type = SLATE_SET_INFO;
    strncpy(it.key, "ip6_status", sizeof(it.key) - 1u);
    strncpy(it.label, "IPv6 Status", sizeof(it.label) - 1u);
    (void)ipo_ext_call(SLATE_SETTINGS_EXT_NAME, SLATE_SET_OP_ADD_ITEM, s_net_de_tab_id, (uintptr_t)&it, 0u, 0u);

    memset(&it, 0, sizeof(it));
    it.type = SLATE_SET_BUTTON;
    strncpy(it.key, "dhcp_req", sizeof(it.key) - 1u);
    strncpy(it.label, "Renew IP (DHCP)", sizeof(it.label) - 1u);
    strncpy(it.str_val, "DHCP Discover", sizeof(it.str_val) - 1u);
    (void)ipo_ext_call(SLATE_SETTINGS_EXT_NAME, SLATE_SET_OP_ADD_ITEM, s_net_de_tab_id, (uintptr_t)&it, 0u, 0u);
}

static void rtl8139_kmd_tick(void) {
    net_try_register_de_settings();
    if (!net_lock_trylock()) return;
    net_poll();
    net_lock_release();
}

static int rtl8139_kmd_command(const char *cmd, int argc, char **argv) {
    if (!cmd || strcmp(cmd, "ifconfig") != 0) return -1;

    if (argc >= 2 && (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0)) {
        printf("Usage: ifconfig [<ip> [netmask] [gateway] [dns]]\n");
        printf("       ifconfig inet6 <addr>[/<prefix>] [gateway]\n");
        return 0;
    }

    net_lock_acquire();
    net_if_t *netif = net_get_interface();
    net_if6_t *if6 = net_get_interface6();
    if (!netif) {
        net_lock_release();
        printf("ifconfig: no network interface available\n");
        return 0;
    }

    if (argc >= 3 && strcmp(argv[1], "inet6") == 0) {
        char addr_buf[64];
        strncpy(addr_buf, argv[2], sizeof(addr_buf) - 1u);
        addr_buf[sizeof(addr_buf) - 1u] = '\0';
        uint8_t plen = 64u;
        char *slash = strchr(addr_buf, '/');
        if (slash) {
            *slash = '\0';
            int pv = 0;
            const char *sp = slash + 1;
            while (*sp >= '0' && *sp <= '9') {
                pv = pv * 10 + (*sp - '0');
                sp++;
            }
            if (pv > 0 && pv <= 128) plen = (uint8_t)pv;
        }
        ip6_addr_t gip, gw, dns;
        ip6_set_any(&gw);
        ip6_set_any(&dns);
        if (!str_to_ip6(addr_buf, &gip)) {
            net_lock_release();
            printf("ifconfig: invalid IPv6 address '%s'\n", argv[2]);
            return 0;
        }
        if (argc >= 4 && !str_to_ip6(argv[3], &gw)) {
            net_lock_release();
            printf("ifconfig: invalid IPv6 gateway '%s'\n", argv[3]);
            return 0;
        }
        net_set_ip6(&gip, plen, &gw, &dns);
        printf("[ifconfig] IPv6 address updated.\n");
    } else if (argc >= 2) {
        ip4_addr_t new_ip = 0;
        ip4_addr_t new_mask = netif->netmask;
        ip4_addr_t new_gw = netif->gateway;
        ip4_addr_t new_dns = netif->dns;

        if (!str_to_ip(argv[1], &new_ip)) {
            net_lock_release();
            printf("ifconfig: invalid IP address '%s'\n", argv[1]);
            return 0;
        }
        if (argc >= 3 && !str_to_ip(argv[2], &new_mask)) {
            net_lock_release();
            printf("ifconfig: invalid netmask '%s'\n", argv[2]);
            return 0;
        }
        if (argc >= 4 && !str_to_ip(argv[3], &new_gw)) {
            net_lock_release();
            printf("ifconfig: invalid gateway '%s'\n", argv[3]);
            return 0;
        }
        if (argc >= 5 && !str_to_ip(argv[4], &new_dns)) {
            net_lock_release();
            printf("ifconfig: invalid DNS '%s'\n", argv[4]);
            return 0;
        }

        net_set_ip(new_ip, new_mask, new_gw, new_dns);
        netif = net_get_interface();
        if (!netif) {
            net_lock_release();
            return 0;
        }
        printf("[ifconfig] Network settings updated.\n");
    }

    char *ip_str   = ip_to_str_dyn(netif->ip);
    char *mask_str = ip_to_str_dyn(netif->netmask);
    char *gw_str   = ip_to_str_dyn(netif->gateway);
    char *dns_str  = ip_to_str_dyn(netif->dns);
    char *mac_str  = mac_format_dyn(&netif->mac);
    bool link_up   = netif->link_up;
    const char *drv_name = nic_get_driver_name();

    char ll6_str[48] = {0};
    char g6_str[48] = {0};
    bool has_ll6 = (if6 && if6->has_link_local);
    bool has_g6  = (if6 && if6->has_global);
    uint8_t plen6 = if6 ? if6->prefix_len : 64u;
    if (has_ll6) ip6_to_str(&if6->link_local, ll6_str, sizeof(ll6_str));
    if (has_g6)  ip6_to_str(&if6->global_ip, g6_str, sizeof(g6_str));
    net_lock_release();

    ipo_chan_info_t cinfo;
    memset(&cinfo, 0, sizeof(cinfo));
    bool has_chan = (g_rtl8139_chan_id != 0u && ipo_chan_get_info(g_rtl8139_chan_id, &cinfo) == 0);
    uint32_t mtu = (has_chan && cinfo.mtu > 0u) ? cinfo.mtu : 1500u;

    printf("%s: flags=%s  mtu %u  (%s / rtl8139.kmd)\n",
           link_up ? "eth0" : "lo0",
           link_up ? "UP,RUNNING" : "LOOPBACK", mtu, drv_name);
    printf("        inet %s  netmask %s\n",
           ip_str ? ip_str : "0.0.0.0",
           mask_str ? mask_str : "0.0.0.0");
    printf("        gateway %s  dns %s\n",
           gw_str ? gw_str : "0.0.0.0",
           dns_str ? dns_str : "0.0.0.0");
    printf("        inet6 ::1/128 (loopback)\n");
    if (has_ll6) printf("        inet6 %s/64 (link)\n", ll6_str);
    if (has_g6)  printf("        inet6 %s/%u (global)\n", g6_str, (unsigned int)plen6);
    printf("        ether %s\n", mac_str ? mac_str : "00:00:00:00:00:00");
    if (has_chan) {
        printf("        RX packets %u  bytes %u  drops %u\n",
               cinfo.rx_packets, cinfo.rx_bytes, cinfo.rx_drops);
        printf("        TX packets %u  bytes %u  errors %u\n",
               cinfo.tx_packets, cinfo.tx_bytes, cinfo.tx_errors);
    }

    if (ip_str)   kfree(ip_str);
    if (mask_str) kfree(mask_str);
    if (gw_str)   kfree(gw_str);
    if (dns_str)  kfree(dns_str);
    if (mac_str)  kfree(mac_str);
    return 0;
}

static void update_pci_network_device_binding(bool attached) {
    uint16_t target_vid = attached ? rtl8139_get_vendor_id() : s_bound_vid;
    uint16_t target_did = attached ? rtl8139_get_device_id() : s_bound_did;
    uint8_t  target_bus = attached ? rtl8139_get_bus()       : s_bound_bus;
    uint8_t  target_slt = attached ? rtl8139_get_slot()      : s_bound_slot;
    uint8_t  target_fn  = attached ? rtl8139_get_func()      : s_bound_func;

    if (attached) {
        s_bound_vid = target_vid;
        s_bound_did = target_did;
        s_bound_bus = target_bus;
        s_bound_slot = target_slt;
        s_bound_func = target_fn;
        s_bound_valid = (target_vid != 0u && target_did != 0u);
    } else if (!s_bound_valid) {
        return;
    }

    const device_node_t *curr = device_get_list();
    while (curr) {
        if (curr->type == DEVICE_TYPE_NETWORK &&
            curr->res.vendor_id == target_vid && curr->res.device_id == target_did &&
            curr->res.pci_bus == target_bus && curr->res.pci_slot == target_slt &&
            curr->res.pci_func == target_fn) {
            if (attached) {
                device_set_driver(curr->id, nic_get_driver_name(), &s_rtl8139_hooks);
                device_set_state(curr->id, DEVICE_STATE_ACTIVE);
            } else {
                device_set_driver(curr->id, "", NULL);
                device_set_state(curr->id, DEVICE_STATE_DISCOVERED);
            }
        }
        curr = curr->next;
    }
    if (!attached) {
        s_bound_valid = false;
    }
}

int kmd_main_init(void) {
    if (!net_init()) {
        printf("[rtl8139.kmd] Error: Failed to initialize network stack\n");
        return -1;
    }

    if (rtl8139_is_present()) {
        ipo_chan_desc_t cdesc;
        memset(&cdesc, 0, sizeof(cdesc));
        cdesc.name = "eth0";
        cdesc.mtu  = 1500u;
        size_t mac_len = 0u;
        const uint8_t *mac = rtl8139_get_mac(&mac_len);
        if (mac && mac_len > 0u) {
            cdesc.hw_addr     = mac;
            cdesc.hw_addr_len = (uint32_t)mac_len;
        }
        cdesc.transmit     = rtl_chan_tx;
        cdesc.poll_rx      = rtl_chan_rx;
        cdesc.peek_rx_size = rtl_chan_peek;
        cdesc.is_link_up   = rtl_chan_link_up;
        g_rtl8139_chan_id  = ipo_chan_register(&cdesc, 0u);
    }

    ipo_ext_desc_t edesc;
    memset(&edesc, 0, sizeof(edesc));
    edesc.name        = "net.ipv4_stack";
    edesc.category    = "network";
    edesc.description = "IPO_OS_Software Dual-Stack Ethernet/ARP/IPv4/ICMP/UDP/TCP/DNS/DHCP Stack";
    edesc.flags       = IPO_EXT_FLAG_KERNEL | IPO_EXT_FLAG_ACTIVE | IPO_EXT_FLAG_UPDATABLE;
    edesc.invoke      = rtl_ext_invoke;
    s_rtl8139_ext_id  = ipo_ext_register(&edesc, 0u);

    ipo_ext_desc_t e6desc;
    memset(&e6desc, 0, sizeof(e6desc));
    e6desc.name        = "net.ipv6_stack";
    e6desc.category    = "network";
    e6desc.description = "IPO_OS_Software IPv6 / ICMPv6 / NDP / SLAAC / UDPv6 / TCPv6 Extension";
    e6desc.flags       = IPO_EXT_FLAG_KERNEL | IPO_EXT_FLAG_ACTIVE | IPO_EXT_FLAG_UPDATABLE;
    e6desc.invoke      = ipv6_ext_invoke;
    s_ipv6_ext_id      = ipo_ext_register(&e6desc, 0u);

    register_net_syscalls();

    memset(&s_rtl8139_hooks, 0, sizeof(s_rtl8139_hooks));
    s_rtl8139_hooks.name       = "rtl8139";
    s_rtl8139_hooks.flags      = KMOD_HOOK_CONTINUOUS_TICK;
    s_rtl8139_hooks.on_tick    = rtl8139_kmd_tick;
    s_rtl8139_hooks.on_command = rtl8139_kmd_command;
    kmod_register_hooks(&s_rtl8139_hooks);

    if (rtl8139_is_present()) {
        update_pci_network_device_binding(true);
    }
    async_start_task("rtl8139_poll", 2u, rtl8139_kmd_tick);

    printf("[rtl8139.kmd] Dual-stack network driver (%s) registered (chan_id=%u, ext4=%u, ext6=%u)\n",
           rtl8139_is_present() ? nic_get_driver_name() : "loopback",
           g_rtl8139_chan_id, s_rtl8139_ext_id, s_ipv6_ext_id);
    return 0;
}

int kmd_main_cleanup(void) {
    async_stop_task("rtl8139_poll");
    if (s_net_de_tab_id != 0u) {
        (void)ipo_ext_call(SLATE_SETTINGS_EXT_NAME, SLATE_SET_OP_UNREGISTER,
                           s_net_de_tab_id, 0u, 0u, 0u);
        s_net_de_tab_id = 0u;
    }
    unregister_net_syscalls();

    if (s_ipv6_ext_id != 0u) {
        ipo_ext_unregister(s_ipv6_ext_id, 0u);
        s_ipv6_ext_id = 0u;
    }
    if (s_rtl8139_ext_id != 0u) {
        ipo_ext_unregister(s_rtl8139_ext_id, 0u);
        s_rtl8139_ext_id = 0u;
    }
    if (g_rtl8139_chan_id != 0u) {
        ipo_chan_unregister(g_rtl8139_chan_id, 0u);
        g_rtl8139_chan_id = 0u;
    }

    update_pci_network_device_binding(false);
    kmod_unregister_hooks("rtl8139");
    net_shutdown();

    printf("[rtl8139.kmd] Unloaded dual-stack network driver & stack.\n");
    return 0;
}
