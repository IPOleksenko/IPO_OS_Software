#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "pal.h"
#include "../util/types.h"

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <sched.h>

struct pal_thread_handle {
    pthread_t th;
};

struct pal_mutex_handle {
    pthread_mutex_t mtx;
};

uint64_t pal_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

uint32_t pal_now_ms(void) {
    return (uint32_t)(pal_now_ns() / 1000000ULL);
}

uint32_t pal_unix_sec(void) {
    return (uint32_t)time(NULL);
}

void pal_sleep_ms(uint32_t ms) {
    if (ms == 0u) {
        sched_yield();
        return;
    }
    struct timespec req;
    req.tv_sec = (time_t)(ms / 1000u);
    req.tv_nsec = (long)((ms % 1000u) * 1000000u);
    nanosleep(&req, NULL);
}

void pal_yield(void) {
    sched_yield();
}

bool pal_get_sys_metrics(pal_sys_metrics_t *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    long cpus = sysconf(_SC_NPROCESSORS_ONLN);
    out->cpu_count = (cpus > 0) ? (uint32_t)cpus : 1u;
    long pages = sysconf(_SC_PHYS_PAGES);
    long psize = sysconf(_SC_PAGESIZE);
    if (pages > 0 && psize > 0) {
        out->total_ram_mb = (uint32_t)(((uint64_t)pages * (uint64_t)psize) / (1024ULL * 1024ULL));
    }
    out->uptime_ns = pal_now_ns();
    out->uptime_ms = (uint32_t)(out->uptime_ns / 1000000ULL);
    out->ipv4_up = true;
    out->ipv6_up = true;
    ashen_strlcpy(out->ipv4_str, "0.0.0.0", sizeof(out->ipv4_str));
    ashen_strlcpy(out->ipv6_str, "::", sizeof(out->ipv6_str));
    return true;
}

void pal_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stdout, fmt, ap);
    va_end(ap);
    fflush(stdout);
}

/* Headless / no-GUI video & input stubs for Linux server and CLI bots */
static int s_headless_w = 1280;
static int s_headless_h = 720;
static bool s_video_on = false;

bool pal_video_init(int pref_w, int pref_h, const char *title) {
    (void)title;
    s_headless_w = (pref_w > 0) ? pref_w : 1280;
    s_headless_h = (pref_h > 0) ? pref_h : 720;
    s_video_on = true;
    return true;
}

void pal_video_shutdown(void) {
    s_video_on = false;
}

bool pal_video_present(const uint32_t *xrgb8888, int w, int h, int stride_bytes) {
    (void)xrgb8888; (void)w; (void)h; (void)stride_bytes;
    return s_video_on;
}

bool pal_video_present_dirty(const uint32_t *xrgb8888, int w, int h, int stride_bytes,
                             int dx, int dy, int dw, int dh) {
    (void)xrgb8888; (void)w; (void)h; (void)stride_bytes;
    (void)dx; (void)dy; (void)dw; (void)dh;
    return s_video_on;
}

void pal_video_get_size(int *out_w, int *out_h) {
    if (out_w) *out_w = s_headless_w;
    if (out_h) *out_h = s_headless_h;
}

bool pal_video_is_active(void) {
    return s_video_on;
}

int pal_poll_events(pal_event_t *out, int max_events) {
    (void)out; (void)max_events;
    return 0;
}

bool pal_key_held(pal_key_t key, uint32_t ascii_opt) {
    (void)key; (void)ascii_opt;
    return false;
}

void pal_mouse_get_pos(int *out_x, int *out_y, uint32_t *out_buttons) {
    if (out_x) *out_x = 0;
    if (out_y) *out_y = 0;
    if (out_buttons) *out_buttons = 0u;
}

bool pal_audio_init(uint32_t sample_rate, int channels) {
    (void)sample_rate; (void)channels;
    return true;
}

int pal_audio_write(const int16_t *pcm, size_t frame_count) {
    (void)pcm;
    return (int)frame_count;
}

uint32_t pal_audio_queued_frames(void) {
    return 0u;
}

void pal_audio_shutdown(void) {}

/* Networking */
bool pal_net_init(void) {
    return true;
}

void pal_net_poll(void) {}

void pal_addr_from_v4(pal_addr_t *out, uint32_t ip_be, uint16_t port_host) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->family = PAL_AF_INET;
    out->port_host = port_host;
    memcpy(out->addr, &ip_be, 4u);
}

void pal_addr_from_v6(pal_addr_t *out, const uint8_t ip6[16], uint16_t port_host, uint32_t scope_id) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->family = PAL_AF_INET6;
    out->port_host = port_host;
    out->scope_id = scope_id;
    if (ip6) memcpy(out->addr, ip6, 16u);
}

static bool sockaddr_to_pal(const struct sockaddr_storage *ss, socklen_t len, pal_addr_t *out) {
    if (!ss || !out) return false;
    memset(out, 0, sizeof(*out));
    if (ss->ss_family == AF_INET && len >= (socklen_t)sizeof(struct sockaddr_in)) {
        const struct sockaddr_in *s4 = (const struct sockaddr_in *)ss;
        out->family = PAL_AF_INET;
        out->port_host = ntohs(s4->sin_port);
        memcpy(out->addr, &s4->sin_addr.s_addr, 4u);
        return true;
    }
    if (ss->ss_family == AF_INET6 && len >= (socklen_t)sizeof(struct sockaddr_in6)) {
        const struct sockaddr_in6 *s6 = (const struct sockaddr_in6 *)ss;
        out->family = PAL_AF_INET6;
        out->port_host = ntohs(s6->sin6_port);
        memcpy(out->addr, s6->sin6_addr.s6_addr, 16u);
        out->scope_id = s6->sin6_scope_id;
        return true;
    }
    return false;
}

static socklen_t pal_to_sockaddr(const pal_addr_t *a, struct sockaddr_storage *ss) {
    if (!a || !ss) return 0;
    memset(ss, 0, sizeof(*ss));
    if (a->family == PAL_AF_INET) {
        struct sockaddr_in *s4 = (struct sockaddr_in *)ss;
        s4->sin_family = AF_INET;
        s4->sin_port = htons(a->port_host);
        memcpy(&s4->sin_addr.s_addr, a->addr, 4u);
        return (socklen_t)sizeof(*s4);
    }
    if (a->family == PAL_AF_INET6) {
        struct sockaddr_in6 *s6 = (struct sockaddr_in6 *)ss;
        s6->sin6_family = AF_INET6;
        s6->sin6_port = htons(a->port_host);
        memcpy(s6->sin6_addr.s6_addr, a->addr, 16u);
        s6->sin6_scope_id = a->scope_id;
        return (socklen_t)sizeof(*s6);
    }
    return 0;
}

bool pal_addr_parse(const char *host, uint16_t port, pal_af_t pref_family, pal_addr_t *out) {
    if (!host || !*host || !out) return false;
    while (*host == ' ' || *host == '\t') host++;
    char clean[128];
    size_t n = 0u;
    if (host[0] == '[') {
        const char *q = host + 1;
        while (*q && *q != ']' && n + 1u < sizeof(clean)) clean[n++] = *q++;
    } else {
        while (host[n] && n + 1u < sizeof(clean)) { clean[n] = host[n]; n++; }
        while (n > 0u && (clean[n - 1u] == ' ' || clean[n - 1u] == '\t')) n--;
    }
    clean[n] = '\0';
    if (!clean[0]) return false;
    const char *src = clean;
    struct in_addr v4;
    if (pref_family != PAL_AF_INET6 && inet_pton(AF_INET, src, &v4) == 1) {
        pal_addr_from_v4(out, v4.s_addr, port);
        return true;
    }
    struct in6_addr v6;
    if (pref_family != PAL_AF_INET && inet_pton(AF_INET6, src, &v6) == 1) {
        pal_addr_from_v6(out, v6.s6_addr, port, 0u);
        return true;
    }
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = (pref_family == PAL_AF_INET) ? AF_INET :
                      (pref_family == PAL_AF_INET6) ? AF_INET6 : AF_UNSPEC;
    char port_str[16];
    snprintf(port_str, sizeof(port_str), "%u", (unsigned)port);
    if (getaddrinfo(src, port_str, &hints, &res) != 0 || !res) return false;
    bool ok = false;
    for (struct addrinfo *it = res; it; it = it->ai_next) {
        struct sockaddr_storage ss;
        if (it->ai_addrlen <= sizeof(ss)) {
            memset(&ss, 0, sizeof(ss));
            memcpy(&ss, it->ai_addr, it->ai_addrlen);
            if (sockaddr_to_pal(&ss, it->ai_addrlen, out)) {
                ok = true;
                break;
            }
        }
    }
    freeaddrinfo(res);
    return ok;
}

void pal_addr_format(const pal_addr_t *a, char *buf, size_t cap) {
    if (!buf || cap == 0u) return;
    if (!a || a->family == PAL_AF_NONE) {
        ashen_strlcpy(buf, "<none>", cap);
        return;
    }
    char ip[INET6_ADDRSTRLEN] = "?";
    if (a->family == PAL_AF_INET) {
        inet_ntop(AF_INET, a->addr, ip, sizeof(ip));
        snprintf(buf, cap, "%s:%u", ip, (unsigned)a->port_host);
    } else {
        inet_ntop(AF_INET6, a->addr, ip, sizeof(ip));
        snprintf(buf, cap, "[%s]:%u", ip, (unsigned)a->port_host);
    }
}

bool pal_addr_eq_ip(const pal_addr_t *a, const pal_addr_t *b) {
    if (!a || !b || a->family != b->family) return false;
    if (a->family == PAL_AF_INET) return memcmp(a->addr, b->addr, 4u) == 0;
    if (a->family == PAL_AF_INET6) return memcmp(a->addr, b->addr, 16u) == 0;
    return false;
}

bool pal_addr_eq(const pal_addr_t *a, const pal_addr_t *b) {
    return pal_addr_eq_ip(a, b) && a->port_host == b->port_host;
}

static bool set_nonblock(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) flags = 0;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

pal_sock_t pal_udp_open(pal_af_t family, uint16_t bind_port, bool broadcast) {
    int af = (family == PAL_AF_INET6) ? AF_INET6 : AF_INET;
    int s = socket(af, SOCK_DGRAM, IPPROTO_UDP);
    if (s < 0) return PAL_INVALID_SOCK;
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    if (broadcast && af == AF_INET) {
        setsockopt(s, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
    }
    if (af == AF_INET6 && family == PAL_AF_INET6) {
        setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, &one, sizeof(one));
    } else if (af == AF_INET6 && family == PAL_AF_NONE) {
        int zero = 0;
        setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, &zero, sizeof(zero));
    }
    set_nonblock(s);

    struct sockaddr_storage ss;
    memset(&ss, 0, sizeof(ss));
    socklen_t slen;
    if (af == AF_INET) {
        struct sockaddr_in *s4 = (struct sockaddr_in *)&ss;
        s4->sin_family = AF_INET;
        s4->sin_addr.s_addr = htonl(INADDR_ANY);
        s4->sin_port = htons(bind_port);
        slen = (socklen_t)sizeof(*s4);
    } else {
        struct sockaddr_in6 *s6 = (struct sockaddr_in6 *)&ss;
        s6->sin6_family = AF_INET6;
        s6->sin6_port = htons(bind_port);
        slen = (socklen_t)sizeof(*s6);
    }
    if (bind(s, (struct sockaddr *)&ss, slen) != 0) {
        close(s);
        return PAL_INVALID_SOCK;
    }
    return s;
}

int pal_udp_sendto(pal_sock_t s, const void *buf, size_t len, const pal_addr_t *dst) {
    if (s < 0 || !buf || !dst) return -1;
    struct sockaddr_storage ss;
    socklen_t slen = pal_to_sockaddr(dst, &ss);
    if (slen == 0) return -1;
    ssize_t rc = sendto(s, buf, len, MSG_NOSIGNAL, (const struct sockaddr *)&ss, slen);
    return (int)rc;
}

int pal_udp_recvfrom(pal_sock_t s, void *buf, size_t cap, pal_addr_t *src, bool *out_would_block) {
    if (out_would_block) *out_would_block = false;
    if (s < 0 || !buf || cap == 0u) return -1;
    struct sockaddr_storage ss;
    socklen_t slen = sizeof(ss);
    ssize_t rc = recvfrom(s, buf, cap, 0, (struct sockaddr *)&ss, &slen);
    if (rc < 0) {
        if ((errno == EAGAIN || errno == EWOULDBLOCK) && out_would_block) *out_would_block = true;
        return -1;
    }
    if (src) sockaddr_to_pal(&ss, slen, src);
    return (int)rc;
}

pal_sock_t pal_tcp_listen(pal_af_t family, const char *bind_host, uint16_t port, int backlog) {
    int af = (family == PAL_AF_INET6) ? AF_INET6 : AF_INET;
    int s = socket(af, SOCK_STREAM, IPPROTO_TCP);
    if (s < 0) return PAL_INVALID_SOCK;
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    if (af == AF_INET6) {
        setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, &one, sizeof(one));
    }
    set_nonblock(s);

    pal_addr_t addr;
    if (bind_host && *bind_host) {
        if (!pal_addr_parse(bind_host, port, family, &addr)) {
            close(s);
            return PAL_INVALID_SOCK;
        }
    } else if (af == AF_INET) {
        pal_addr_from_v4(&addr, htonl(INADDR_ANY), port);
    } else {
        uint8_t zero6[16] = {0};
        pal_addr_from_v6(&addr, zero6, port, 0u);
    }

    struct sockaddr_storage ss;
    socklen_t slen = pal_to_sockaddr(&addr, &ss);
    if (bind(s, (struct sockaddr *)&ss, slen) != 0 || listen(s, backlog > 0 ? backlog : 16) != 0) {
        close(s);
        return PAL_INVALID_SOCK;
    }
    return s;
}

pal_sock_t pal_tcp_accept(pal_sock_t listen_s, pal_addr_t *peer, bool *out_would_block) {
    if (out_would_block) *out_would_block = false;
    if (listen_s < 0) return PAL_INVALID_SOCK;
    struct sockaddr_storage ss;
    socklen_t slen = sizeof(ss);
    int cs = accept(listen_s, (struct sockaddr *)&ss, &slen);
    if (cs < 0) {
        if ((errno == EAGAIN || errno == EWOULDBLOCK) && out_would_block) *out_would_block = true;
        return PAL_INVALID_SOCK;
    }
    set_nonblock(cs);
    int one = 1;
    setsockopt(cs, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    if (peer) sockaddr_to_pal(&ss, slen, peer);
    return cs;
}

pal_sock_t pal_tcp_connect(const pal_addr_t *dst, bool *out_in_progress) {
    if (out_in_progress) *out_in_progress = false;
    if (!dst) return PAL_INVALID_SOCK;
    int af = (dst->family == PAL_AF_INET6) ? AF_INET6 : AF_INET;
    int s = socket(af, SOCK_STREAM, IPPROTO_TCP);
    if (s < 0) return PAL_INVALID_SOCK;
    set_nonblock(s);
    int one = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    struct sockaddr_storage ss;
    socklen_t slen = pal_to_sockaddr(dst, &ss);
    int rc = connect(s, (const struct sockaddr *)&ss, slen);
    if (rc < 0) {
        if (errno == EINPROGRESS) {
            if (out_in_progress) *out_in_progress = true;
            return s;
        }
        close(s);
        return PAL_INVALID_SOCK;
    }
    return s;
}

int pal_tcp_send(pal_sock_t s, const void *buf, size_t len, bool *out_would_block) {
    if (out_would_block) *out_would_block = false;
    if (s < 0 || !buf) return -1;
    ssize_t rc = send(s, buf, len, MSG_NOSIGNAL);
    if (rc < 0) {
        if ((errno == EAGAIN || errno == EWOULDBLOCK) && out_would_block) *out_would_block = true;
        return -1;
    }
    return (int)rc;
}

int pal_tcp_recv(pal_sock_t s, void *buf, size_t cap, bool *out_would_block) {
    if (out_would_block) *out_would_block = false;
    if (s < 0 || !buf || cap == 0u) return -1;
    ssize_t rc = recv(s, buf, cap, 0);
    if (rc == 0) return 0; /* EOF */
    if (rc < 0) {
        if ((errno == EAGAIN || errno == EWOULDBLOCK) && out_would_block) *out_would_block = true;
        return -1;
    }
    return (int)rc;
}

int pal_sock_poll(pal_sock_t *socks, short *events, short *revents, int count, int timeout_ms) {
    if (!socks || !events || !revents || count <= 0) return 0;
    struct pollfd pfds[64];
    int n = (count > 64) ? 64 : count;
    for (int i = 0; i < n; i++) {
        pfds[i].fd = socks[i];
        pfds[i].events = events[i];
        pfds[i].revents = 0;
    }
    int rc = poll(pfds, (nfds_t)n, timeout_ms);
    for (int i = 0; i < n; i++) revents[i] = pfds[i].revents;
    return rc;
}

void pal_sock_close(pal_sock_t s) {
    if (s >= 0) close(s);
}

/* Filesystem */
bool pal_fs_mkdir_p(const char *path) {
    if (!path || !*path) return false;
    char tmp[512];
    ashen_strlcpy(tmp, path, sizeof(tmp));
    size_t len = strlen(tmp);
    while (len > 1u && tmp[len - 1u] == '/') tmp[--len] = '\0';
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return false;
            *p = '/';
        }
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return false;
    return true;
}

bool pal_fs_exists(const char *path) {
    struct stat st;
    return path && stat(path, &st) == 0;
}

bool pal_fs_read_all(const char *path, uint8_t **out_buf, size_t *out_len) {
    if (!path || !out_buf || !out_len) return false;
    *out_buf = NULL;
    *out_len = 0u;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return false;
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size < 0) {
        close(fd);
        return false;
    }
    size_t sz = (size_t)st.st_size;
    uint8_t *buf = (uint8_t *)malloc(sz ? sz : 1u);
    if (!buf) {
        close(fd);
        return false;
    }
    size_t off = 0u;
    while (off < sz) {
        ssize_t r = read(fd, buf + off, sz - off);
        if (r <= 0) {
            if (r < 0 && errno == EINTR) continue;
            free(buf);
            close(fd);
            return false;
        }
        off += (size_t)r;
    }
    close(fd);
    *out_buf = buf;
    *out_len = sz;
    return true;
}

bool pal_fs_write_all(const char *path, const uint8_t *buf, size_t len) {
    if (!path || (!buf && len > 0u)) return false;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return false;
    size_t off = 0u;
    while (off < len) {
        ssize_t w = write(fd, buf + off, len - off);
        if (w <= 0) {
            if (w < 0 && errno == EINTR) continue;
            close(fd);
            return false;
        }
        off += (size_t)w;
    }
    fsync(fd);
    close(fd);
    return true;
}

bool pal_fs_delete(const char *path) {
    return path && unlink(path) == 0;
}

/* Threads & Mutexes */
pal_thread_t pal_thread_create(void *(*fn)(void *), void *arg) {
    pal_thread_t h = (pal_thread_t)calloc(1, sizeof(*h));
    if (!h) return NULL;
    if (pthread_create(&h->th, NULL, fn, arg) != 0) {
        free(h);
        return NULL;
    }
    return h;
}

void pal_thread_join(pal_thread_t th) {
    if (!th) return;
    pthread_join(th->th, NULL);
    free(th);
}

pal_mutex_t pal_mutex_create(void) {
    pal_mutex_t m = (pal_mutex_t)calloc(1, sizeof(*m));
    if (!m) return NULL;
    pthread_mutex_init(&m->mtx, NULL);
    return m;
}

void pal_mutex_lock(pal_mutex_t m) {
    if (m) pthread_mutex_lock(&m->mtx);
}

void pal_mutex_unlock(pal_mutex_t m) {
    if (m) pthread_mutex_unlock(&m->mtx);
}

void pal_mutex_destroy(pal_mutex_t m) {
    if (!m) return;
    pthread_mutex_destroy(&m->mtx);
    free(m);
}
