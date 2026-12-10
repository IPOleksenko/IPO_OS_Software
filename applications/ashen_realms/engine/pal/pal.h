#ifndef ASHEN_PAL_H
#define ASHEN_PAL_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Portable key codes */
typedef enum {
    PAL_KEY_NONE = 0,
    PAL_KEY_CHAR,
    PAL_KEY_ESC,
    PAL_KEY_ENTER,
    PAL_KEY_TAB,
    PAL_KEY_BACKSPACE,
    PAL_KEY_SPACE,
    PAL_KEY_UP,
    PAL_KEY_DOWN,
    PAL_KEY_LEFT,
    PAL_KEY_RIGHT,
    PAL_KEY_HOME,
    PAL_KEY_END,
    PAL_KEY_PGUP,
    PAL_KEY_PGDN,
    PAL_KEY_DEL,
    PAL_KEY_INS,
    PAL_KEY_LSHIFT,
    PAL_KEY_LCTRL,
    PAL_KEY_LALT,
    PAL_KEY_F1,
    PAL_KEY_F2,
    PAL_KEY_F3,
    PAL_KEY_F4,
    PAL_KEY_F5,
    PAL_KEY_F6,
    PAL_KEY_F7,
    PAL_KEY_F8,
    PAL_KEY_F9,
    PAL_KEY_F10,
    PAL_KEY_F11,
    PAL_KEY_F12,
    PAL_KEY_COUNT
} pal_key_t;

#define PAL_MOD_SHIFT (1u << 0)
#define PAL_MOD_CTRL  (1u << 1)
#define PAL_MOD_ALT   (1u << 2)

#define PAL_BTN_LEFT   (1u << 0)
#define PAL_BTN_RIGHT  (1u << 1)
#define PAL_BTN_MIDDLE (1u << 2)

typedef enum {
    PAL_EV_NONE = 0,
    PAL_EV_QUIT,
    PAL_EV_KEY_DOWN,
    PAL_EV_KEY_UP,
    PAL_EV_TEXT,
    PAL_EV_MOUSE_MOVE,
    PAL_EV_MOUSE_DOWN,
    PAL_EV_MOUSE_UP,
    PAL_EV_MOUSE_WHEEL,
    PAL_EV_RESIZE
} pal_ev_type_t;

typedef struct {
    pal_ev_type_t type;
    uint32_t      key;        /* pal_key_t or ASCII/char */
    uint32_t      codepoint;  /* Unicode codepoint on PAL_EV_TEXT / key down */
    uint32_t      modifiers;  /* PAL_MOD_* */
    int32_t       mouse_x;    /* Physical pixel X */
    int32_t       mouse_y;    /* Physical pixel Y */
    int32_t       wheel_dz;
    uint32_t      button;     /* PAL_BTN_* */
} pal_event_t;

/* Network address abstraction (IPv4 & IPv6) */
typedef enum {
    PAL_AF_NONE = 0,
    PAL_AF_INET = 4,
    PAL_AF_INET6 = 6
} pal_af_t;

typedef struct {
    pal_af_t family;
    uint16_t port_host;
    uint8_t  addr[16]; /* v4 uses addr[0..3] in network byte order */
    uint32_t scope_id;
} pal_addr_t;

#define PAL_INVALID_SOCK (-1)
#define PAL_POLLIN   0x01
#define PAL_POLLOUT  0x04
#define PAL_POLLERR  0x08
#define PAL_POLLHUP  0x10

typedef int pal_sock_t;

typedef struct {
    uint32_t cpu_count;
    uint32_t total_ram_mb;
    uint32_t kheap_used_kb;
    uint32_t kheap_total_kb;
    uint32_t uptime_ms;
    uint64_t uptime_ns;
    bool     ipv4_up;
    bool     ipv6_up;
    char     ipv4_str[32];
    char     ipv6_str[64];
} pal_sys_metrics_t;

typedef struct pal_thread_handle *pal_thread_t;
typedef struct pal_mutex_handle  *pal_mutex_t;

/* Clocks & Sleeping */
uint64_t pal_now_ns(void);
uint32_t pal_now_ms(void);
uint32_t pal_unix_sec(void);
void     pal_sleep_ms(uint32_t ms);
void     pal_yield(void);

/* System & Runtime Telemetry */
bool     pal_get_sys_metrics(pal_sys_metrics_t *out);
void     pal_log(const char *fmt, ...);

/* Video (pure software XRGB8888 backbuffer presentation) */
bool     pal_video_init(int pref_w, int pref_h, const char *title);
void     pal_video_shutdown(void);
bool     pal_video_present(const uint32_t *xrgb8888, int w, int h, int stride_bytes);
bool     pal_video_present_dirty(const uint32_t *xrgb8888, int w, int h, int stride_bytes,
                                 int dx, int dy, int dw, int dh);
void     pal_video_get_size(int *out_w, int *out_h);
bool     pal_video_is_active(void);

/* Input */
int      pal_poll_events(pal_event_t *out, int max_events);
bool     pal_key_held(pal_key_t key, uint32_t ascii_opt);
void     pal_mouse_get_pos(int *out_x, int *out_y, uint32_t *out_buttons);

/* Audio (stereo/mono 16-bit signed PCM) */
bool     pal_audio_init(uint32_t sample_rate, int channels);
int      pal_audio_write(const int16_t *pcm, size_t frame_count);
uint32_t pal_audio_queued_frames(void);
void     pal_audio_shutdown(void);

/* Networking */
bool     pal_net_init(void);
void     pal_net_poll(void);
void     pal_addr_from_v4(pal_addr_t *out, uint32_t ip_be, uint16_t port_host);
void     pal_addr_from_v6(pal_addr_t *out, const uint8_t ip6[16], uint16_t port_host, uint32_t scope_id);
bool     pal_addr_parse(const char *host, uint16_t port, pal_af_t pref_family, pal_addr_t *out);
void     pal_addr_format(const pal_addr_t *a, char *buf, size_t cap);
bool     pal_addr_eq(const pal_addr_t *a, const pal_addr_t *b);
bool     pal_addr_eq_ip(const pal_addr_t *a, const pal_addr_t *b);

pal_sock_t pal_udp_open(pal_af_t family, uint16_t bind_port, bool broadcast);
int        pal_udp_sendto(pal_sock_t s, const void *buf, size_t len, const pal_addr_t *dst);
int        pal_udp_recvfrom(pal_sock_t s, void *buf, size_t cap, pal_addr_t *src, bool *out_would_block);

pal_sock_t pal_tcp_listen(pal_af_t family, const char *bind_host, uint16_t port, int backlog);
pal_sock_t pal_tcp_accept(pal_sock_t listen_s, pal_addr_t *peer, bool *out_would_block);
pal_sock_t pal_tcp_connect(const pal_addr_t *dst, bool *out_in_progress);
int        pal_tcp_send(pal_sock_t s, const void *buf, size_t len, bool *out_would_block);
int        pal_tcp_recv(pal_sock_t s, void *buf, size_t cap, bool *out_would_block);

int        pal_sock_poll(pal_sock_t *socks, short *events, short *revents, int count, int timeout_ms);
void       pal_sock_close(pal_sock_t s);

/* Crash-Safe Filesystem */
bool     pal_fs_mkdir_p(const char *path);
bool     pal_fs_exists(const char *path);
bool     pal_fs_read_all(const char *path, uint8_t **out_buf, size_t *out_len);
bool     pal_fs_write_all(const char *path, const uint8_t *buf, size_t len);
bool     pal_fs_delete(const char *path);

/* Threads & Synchronization */
pal_thread_t pal_thread_create(void *(*fn)(void *), void *arg);
void         pal_thread_join(pal_thread_t th);
pal_mutex_t  pal_mutex_create(void);
void         pal_mutex_lock(pal_mutex_t m);
void         pal_mutex_unlock(pal_mutex_t m);
void         pal_mutex_destroy(pal_mutex_t m);

#ifdef __cplusplus
}
#endif

#endif /* ASHEN_PAL_H */
