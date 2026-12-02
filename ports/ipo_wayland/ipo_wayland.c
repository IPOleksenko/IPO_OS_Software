#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <pthread.h>
#include <sys/syscall.h>
#include <wayland-server.h>
#include "xdg-shell-server-protocol.h"
#include "ipo_xkb_us.h"

/* IPO_OS 32-bit syscall bridge via posix.kmd syscall 500 */
#define __NR_ipo_syscall 500

#define IPO_SYSCALL_WM_CREATE_WINDOW   0x1070u
#define IPO_SYSCALL_WM_DESTROY_WINDOW  0x1071u
#define IPO_SYSCALL_WM_SESSION_START   0x1072u
#define IPO_SYSCALL_WM_INVALIDATE      0x107Au
#define IPO_SYSCALL_WM_IS_VALID        0x107Bu
#define IPO_SYSCALL_WM_SET_TITLE       0x1087u
#define IPO_SYSCALL_WM_POLL_EVENT      0x1089u
#define IPO_SYSCALL_WM_GET_SCREEN_BOUNDS 0x1192u
#define IPO_SYSCALL_WM_SET_CURSOR_VISIBLE 0x1190u
#define IPO_SYSCALL_GFX_SET_MODE          0x11E3u
#define IPO_SYSCALL_GFX_GET_MODE          0x11E4u
#define IPO_SYSCALL_GFX_PRESENT_WINDOW    0x11E6u
#define IPO_COLOR_FMT_XRGB8888            6u
#define IPO_COLOR_FMT_ARGB8888            7u

typedef struct __attribute__((packed)) {
    uint32_t struct_size;
    uint32_t width;
    uint32_t height;
    uint32_t bpp;
    uint32_t format_id;
    uint32_t bytes_per_row;
    uint8_t  hw_supported;
    uint8_t  lfb_wc;
    uint16_t reserved;
} ipo_gfx_mode_info32_t;

typedef struct __attribute__((packed)) {
    uint32_t struct_size;
    uint32_t width;
    uint32_t height;
    uint32_t stride_bytes;
    uint32_t format_id;
    uint32_t tonemap_op;
    uint32_t pixels;
    uint32_t custom_format;
    double   exposure;
    uint32_t dst_x;
    uint32_t dst_y;
    uint32_t dst_w;
    uint32_t dst_h;
} ipo_gfx_surface_desc32_t;

#define WM_EVENT_KEY_DOWN   0x00000001u
#define WM_EVENT_KEY_UP     0x00000002u
#define WM_EVENT_KEY_EXT    0x00000004u
#define WM_EVENT_FOCUS_IN   0x00000010u
#define WM_EVENT_FOCUS_OUT  0x00000020u
#define WM_EVENT_CLOSE      0x00000100u
#define WM_EVENT_RESIZE     0x00000200u
#define WM_EVENT_CLICK      0x00001000u
#define WM_EVENT_MOUSE_MOVE 0x00004000u
#define WM_EVENT_MOUSE_UP   0x00008000u
#define WM_EVENT_MOUSE_RIGHT_DOWN  0x00010000u
#define WM_EVENT_MOUSE_RIGHT_UP    0x00020000u
#define WM_EVENT_MOUSE_MIDDLE_DOWN 0x00040000u
#define WM_EVENT_MOUSE_MIDDLE_UP   0x00080000u
#define WM_EVENT_MOUSE_WHEEL 0x00100000u

typedef struct __attribute__((packed)) {
    int16_t  x, y;
    uint16_t w, h;
    uint8_t  fullscreen;
    uint8_t  _pad0[3];
    uint32_t title;        /* 32-bit ptr */
    int32_t  decor_style;
    uint8_t  bg_color;
    uint8_t  border_color;
    uint8_t  title_bg;
    uint8_t  title_fg;
    uint32_t shape_mask;   /* 32-bit ptr */
    uint16_t mask_w, mask_h;
    uint32_t framebuf;     /* 32-bit ptr */
    uint32_t user_data;    /* 32-bit ptr */
} ipo_wm_opts32_t;

typedef struct __attribute__((packed)) {
    int16_t  x, y;
    uint16_t w, h;
    uint8_t  fullscreen, minimized, maximized, _pad0;
    int16_t  saved_x, saved_y;
    uint16_t saved_w, saved_h;
    int16_t  fs_x, fs_y;
    uint16_t fs_w, fs_h;
    uint32_t title;
    int32_t  decor_style;
    uint8_t  bg_color, border_color, title_bg, title_fg;
    uint32_t framebuf;
    uint8_t  framebuf_owned, _pad1[3];
    uint32_t shape_mask;
    uint16_t mask_w, mask_h;
    uint8_t  shape_mask_owned, _pad2[3];
    uint32_t user_data;
    uint32_t owner_pid;
    int32_t  window_id;
    uint8_t  dirty, _pad3[3];
    uint32_t prev, next;
} ipo_wm_win32_t;

typedef struct {
    uint32_t type;
    uint32_t data;
} ipo_wm_event_t;

#ifndef MAP_32BIT
#define MAP_32BIT 0x40
#endif

typedef struct {
    uint32_t args[16];
    ipo_gfx_mode_info32_t minfo;
    ipo_gfx_surface_desc32_t desc;
    ipo_wm_opts32_t opt;
    ipo_wm_event_t ev;
    int32_t sw;
    int32_t sh;
    char title[128];
} ipo_ipc32_t;

static ipo_ipc32_t *s_ipc32 = NULL;

static ipo_ipc32_t *get_ipc32(void) {
    if (!s_ipc32) {
        void *p = mmap(NULL, 4096u, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
        if (p != MAP_FAILED && (uintptr_t)p < 0x100000000ULL) {
            memset(p, 0, sizeof(ipo_ipc32_t));
            s_ipc32 = (ipo_ipc32_t *)p;
        } else if (p != MAP_FAILED) {
            munmap(p, 4096u);
        }
    }
    return s_ipc32;
}

static inline uint32_t ipo_call(uint32_t num, uint32_t argc, uint32_t *args) {
    ipo_ipc32_t *b = get_ipc32();
    uint32_t *uargs = args;
    if (b && args && argc > 0u && argc <= 16u && args != b->args) {
        memcpy(b->args, args, (size_t)argc * sizeof(uint32_t));
        uargs = b->args;
    }
    return (uint32_t)syscall(__NR_ipo_syscall, (long)num, (long)argc, (long)(uintptr_t)uargs);
}

static int s_screen_w = 1024;
static int s_screen_h = 768;
static int s_wm_sw = 320;
static int s_wm_sh = 200;

typedef struct ipo_surface {
    struct wl_resource *wl_res;
    struct wl_resource *xdg_surf_res;
    struct wl_resource *xdg_top_res;
    struct wl_resource *sub_res;
    struct wl_resource *buffer_res;
    struct wl_resource *frame_cbs[16];
    int n_frame_cbs;
    uint32_t wm_win_ptr;
    uint32_t *fb32;
    size_t fb_bytes;
    int w, h;
    int wm_w, wm_h;
    uint32_t *buf32;
    int buf_w, buf_h;
    uint32_t buf_fmt;
    bool has_new_attach;
    int sub_x, sub_y;
    uint32_t present_count;
    struct ipo_surface *parent;
    struct ipo_surface *children;
    struct ipo_surface *sub_next;
    char title[128];
    struct ipo_surface *next;
} ipo_surface_t;

#define IPO_MAX_INPUT_RES 16
static ipo_surface_t *s_surfaces = NULL;
static struct wl_resource *s_pointer_res[IPO_MAX_INPUT_RES];
static struct wl_resource *s_keyboard_res[IPO_MAX_INPUT_RES];
static ipo_surface_t *s_ptr_entered_surf = NULL;
static ipo_surface_t *s_kbd_entered_surf = NULL;
static struct wl_display *s_display = NULL;
static uint32_t s_serial = 1;
static ipo_surface_t *s_focused = NULL;
static volatile int s_compositor_ready = 0;

static void input_res_add(struct wl_resource **arr, struct wl_resource *r) {
    for (int i = 0; i < IPO_MAX_INPUT_RES; i++) {
        if (!arr[i]) { arr[i] = r; return; }
    }
}
static void input_res_remove(struct wl_resource **arr, struct wl_resource *r) {
    for (int i = 0; i < IPO_MAX_INPUT_RES; i++) {
        if (arr[i] == r) arr[i] = NULL;
    }
}

static uint32_t next_serial(void) { return s_serial++; }

static void ensure_wm_window(ipo_surface_t *s, int w, int h) {
    if (w <= 0) w = s_screen_w - 40;
    if (h <= 0) h = s_screen_h - 60;
    if (w > s_screen_w) w = s_screen_w;
    if (h > s_screen_h - 24) h = s_screen_h - 24;
    if (s->wm_win_ptr) {
        if (s->w == w && s->h == h) return;
        uint32_t dargs[1] = { s->wm_win_ptr };
        ipo_call(IPO_SYSCALL_WM_DESTROY_WINDOW, 1u, dargs);
        s->wm_win_ptr = 0;
        if (s->fb32) {
            munmap(s->fb32, s->fb_bytes);
            s->fb32 = NULL;
            s->fb_bytes = 0u;
        }
    }
    int max_ww = (s_wm_sw > 4) ? (s_wm_sw - 4) : s_wm_sw;
    int max_wh = (s_wm_sh > 35) ? (s_wm_sh - 35) : s_wm_sh;
    s->wm_w = (w > max_ww) ? max_ww : w;
    s->wm_h = (h > max_wh) ? max_wh : h;
    s->w = w;
    s->h = h;
    size_t fb_sz = (size_t)w * (size_t)h * 4u;
    void *fb = mmap(NULL, fb_sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    if (fb != MAP_FAILED && (uintptr_t)fb < 0x100000000ULL) {
        memset(fb, 0, fb_sz);
        s->fb32 = (uint32_t *)fb;
        s->fb_bytes = fb_sz;
    } else {
        if (fb != MAP_FAILED) munmap(fb, fb_sz);
        s->fb32 = NULL;
        s->fb_bytes = 0u;
        return;
    }
    ipo_ipc32_t *ipc = get_ipc32();
    ipo_wm_opts32_t opt_fallback;
    ipo_wm_opts32_t *opt = ipc ? &ipc->opt : &opt_fallback;
    memset(opt, 0, sizeof(*opt));
    opt->x = (int16_t)((s_screen_w - w) / 2);
    opt->y = (int16_t)((s_screen_h - h) / 2);
    if (opt->x < 0) opt->x = 0;
    if (opt->y < 16) opt->y = 16;
    opt->w = (uint16_t)w;
    opt->h = (uint16_t)h;
    if (ipc) {
        snprintf(ipc->title, sizeof(ipc->title), "%s", s->title[0] ? s->title : "Firefox");
        opt->title = (uint32_t)(uintptr_t)ipc->title;
    } else {
        opt->title = (uint32_t)(uintptr_t)(s->title[0] ? s->title : "Firefox");
    }
    opt->decor_style = 0;
    opt->bg_color = 7;
    opt->border_color = 15;
    opt->title_bg = 1;
    opt->title_fg = 15;
    opt->framebuf = 0u;
    uint32_t args[1] = { (uint32_t)(uintptr_t)opt };
    s->wm_win_ptr = ipo_call(IPO_SYSCALL_WM_CREATE_WINDOW, 1u, args);
    if (s->wm_win_ptr) {
        uint32_t cargs[2] = { s->wm_win_ptr, 1u };
        ipo_call(IPO_SYSCALL_WM_SET_CURSOR_VISIBLE, 2u, cargs);
        s_focused = s;
    }
}

static void sub_unlink(ipo_surface_t *child) {
    if (!child || !child->parent) return;
    ipo_surface_t **pp = &child->parent->children;
    while (*pp) {
        if (*pp == child) {
            *pp = child->sub_next;
            break;
        }
        pp = &(*pp)->sub_next;
    }
    child->sub_next = NULL;
    child->parent = NULL;
}

static void sub_append(ipo_surface_t *parent, ipo_surface_t *child) {
    if (!parent || !child || parent == child) return;
    sub_unlink(child);
    child->parent = parent;
    child->sub_next = NULL;
    ipo_surface_t **pp = &parent->children;
    while (*pp) pp = &(*pp)->sub_next;
    *pp = child;
}

static void composite_blit_surface(uint32_t *dst, int dw, int dh, const ipo_surface_t *src, int ox, int oy) {
    if (!dst || !src || !src->buf32 || src->buf_w <= 0 || src->buf_h <= 0) return;
    int x0 = (ox < 0) ? -ox : 0;
    int y0 = (oy < 0) ? -oy : 0;
    int x1 = src->buf_w;
    int y1 = src->buf_h;
    if (ox + x1 > dw) x1 = dw - ox;
    if (oy + y1 > dh) y1 = dh - oy;
    if (x0 >= x1 || y0 >= y1) return;

    bool opaque = (src->buf_fmt == WL_SHM_FORMAT_XRGB8888);
    for (int y = y0; y < y1; y++) {
        const uint32_t *srow = &src->buf32[y * src->buf_w];
        uint32_t *drow = &dst[(oy + y) * dw + ox];
        if (opaque) {
            for (int x = x0; x < x1; x++) {
                drow[x] = srow[x] | 0xFF000000u;
            }
        } else {
            for (int x = x0; x < x1; x++) {
                uint32_t p = srow[x];
                uint32_t a = p >> 24;
                if (a == 255u) {
                    drow[x] = p;
                } else if (a > 0u) {
                    uint32_t dp = drow[x];
                    uint32_t inv = 255u - a;
                    uint32_t sr = (p >> 16) & 0xFFu;
                    uint32_t sg = (p >> 8) & 0xFFu;
                    uint32_t sb = p & 0xFFu;
                    uint32_t dr = (dp >> 16) & 0xFFu;
                    uint32_t dg = (dp >> 8) & 0xFFu;
                    uint32_t db = dp & 0xFFu;
                    uint32_t r = sr + ((dr * inv) >> 8); if (r > 255u) r = 255u;
                    uint32_t g = sg + ((dg * inv) >> 8); if (g > 255u) g = 255u;
                    uint32_t b = sb + ((db * inv) >> 8); if (b > 255u) b = 255u;
                    drow[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
                }
            }
        }
    }
}

static void composite_tree(uint32_t *dst, int dw, int dh, const ipo_surface_t *node, int ax, int ay) {
    composite_blit_surface(dst, dw, dh, node, ax, ay);
    for (const ipo_surface_t *ch = node->children; ch; ch = ch->sub_next) {
        composite_tree(dst, dw, dh, ch, ax + ch->sub_x, ay + ch->sub_y);
    }
}

/* wl_surface implementation */
static void surf_destroy(struct wl_client *c, struct wl_resource *r) {
    (void)c; wl_resource_destroy(r);
}
static void surf_attach(struct wl_client *c, struct wl_resource *r, struct wl_resource *buf, int32_t x, int32_t y) {
    (void)c; (void)x; (void)y;
    ipo_surface_t *s = wl_resource_get_user_data(r);
    s->buffer_res = buf;
    s->has_new_attach = true;
}
static void surf_damage(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h) {
    (void)c; (void)r; (void)x; (void)y; (void)w; (void)h;
}
static void flush_frame_cbs(ipo_surface_t *s, uint32_t ms) {
    if (!s || s->n_frame_cbs <= 0) return;
    int n = s->n_frame_cbs;
    s->n_frame_cbs = 0;
    for (int i = 0; i < n; i++) {
        struct wl_resource *cb = s->frame_cbs[i];
        s->frame_cbs[i] = NULL;
        if (cb) {
            wl_callback_send_done(cb, ms);
            wl_resource_destroy(cb);
        }
    }
}

static void surf_frame(struct wl_client *c, struct wl_resource *r, uint32_t cb_id) {
    ipo_surface_t *s = wl_resource_get_user_data(r);
    struct wl_resource *cb = wl_resource_create(c, &wl_callback_interface, 1, cb_id);
    if (!s || !cb) return;
    if (s->n_frame_cbs >= 16) flush_frame_cbs(s, 1);
    s->frame_cbs[s->n_frame_cbs++] = cb;
}
static void surf_set_opaque(struct wl_client *c, struct wl_resource *r, struct wl_resource *reg) { (void)c; (void)r; (void)reg; }
static void surf_set_input(struct wl_client *c, struct wl_resource *r, struct wl_resource *reg) { (void)c; (void)r; (void)reg; }
static void surf_commit(struct wl_client *c, struct wl_resource *r) {
    (void)c;
    ipo_surface_t *s = wl_resource_get_user_data(r);
    if (!s) return;

    if (s->has_new_attach) {
        s->has_new_attach = false;
        if (!s->buffer_res) {
            free(s->buf32);
            s->buf32 = NULL;
            s->buf_w = 0;
            s->buf_h = 0;
        } else {
            struct wl_shm_buffer *shm = wl_shm_buffer_get(s->buffer_res);
            if (shm) {
                int bw = wl_shm_buffer_get_width(shm);
                int bh = wl_shm_buffer_get_height(shm);
                int stride = wl_shm_buffer_get_stride(shm);
                uint32_t fmt = wl_shm_buffer_get_format(shm);
                if (bw > 0 && bh > 0) {
                    if (bw != s->buf_w || bh != s->buf_h || !s->buf32) {
                        uint32_t *nb = (uint32_t *)realloc(s->buf32, (size_t)bw * (size_t)bh * 4u);
                        if (nb) {
                            s->buf32 = nb;
                            s->buf_w = bw;
                            s->buf_h = bh;
                        }
                    }
                    if (s->buf32 && s->buf_w == bw && s->buf_h == bh) {
                        wl_shm_buffer_begin_access(shm);
                        const uint8_t *src = (const uint8_t *)wl_shm_buffer_get_data(shm);
                        for (int y = 0; y < bh; y++) {
                            memcpy(&s->buf32[y * bw], src + (size_t)y * (size_t)stride, (size_t)bw * 4u);
                        }
                        wl_shm_buffer_end_access(shm);
                        s->buf_fmt = fmt;
                    }
                }
            }
            wl_buffer_send_release(s->buffer_res);
            s->buffer_res = NULL;
        }
    }

    ipo_surface_t *root = s;
    while (root->parent) root = root->parent;

    if (root->xdg_surf_res && root->buf_w > 0 && root->buf_h > 0) {
        ensure_wm_window(root, root->buf_w, root->buf_h);
        if (root->wm_win_ptr && root->fb32) {
            size_t total = (size_t)root->w * (size_t)root->h;
            for (size_t i = 0; i < total; i++) root->fb32[i] = 0xFF1C1B22u;
            composite_tree(root->fb32, root->w, root->h, root, 0, 0);

            ipo_ipc32_t *ipc = get_ipc32();
            ipo_gfx_surface_desc32_t desc_fallback;
            ipo_gfx_surface_desc32_t *desc = ipc ? &ipc->desc : &desc_fallback;
            memset(desc, 0, sizeof(*desc));
            desc->struct_size = (uint32_t)sizeof(*desc);
            desc->width = (uint32_t)root->w;
            desc->height = (uint32_t)root->h;
            desc->stride_bytes = (uint32_t)root->w * 4u;
            desc->format_id = IPO_COLOR_FMT_XRGB8888;
            desc->pixels = (uint32_t)(uintptr_t)root->fb32;
            desc->exposure = 1.0;

            root->present_count++;
            if (root->present_count <= 8) {
                fprintf(stderr, "[ipo_wayland] present #%u win=0x%x src=%p(%s fmt=%u %dx%d@%d,%d) root=%dx%d\n",
                        root->present_count, root->wm_win_ptr, (void *)s,
                        (s == root) ? "root" : "sub", s->buf_fmt, s->buf_w, s->buf_h, s->sub_x, s->sub_y,
                        root->w, root->h);
                fflush(stderr);
            }
            uint32_t args[2] = { root->wm_win_ptr, (uint32_t)(uintptr_t)desc };
            ipo_call(IPO_SYSCALL_GFX_PRESENT_WINDOW, 2u, args);
        }
    }

    flush_frame_cbs(s, 1);
}
static void surf_set_transform(struct wl_client *c, struct wl_resource *r, int32_t t) { (void)c; (void)r; (void)t; }
static void surf_set_scale(struct wl_client *c, struct wl_resource *r, int32_t sc) { (void)c; (void)r; (void)sc; }
static void surf_damage_buf(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h) {
    (void)c; (void)r; (void)x; (void)y; (void)w; (void)h;
}

static const struct wl_surface_interface s_surf_iface = {
    .destroy = surf_destroy,
    .attach = surf_attach,
    .damage = surf_damage,
    .frame = surf_frame,
    .set_opaque_region = surf_set_opaque,
    .set_input_region = surf_set_input,
    .commit = surf_commit,
    .set_buffer_transform = surf_set_transform,
    .set_buffer_scale = surf_set_scale,
    .damage_buffer = surf_damage_buf,
};

static void surf_res_destroy(struct wl_resource *r) {
    ipo_surface_t *s = wl_resource_get_user_data(r);
    if (!s) return;
    sub_unlink(s);
    while (s->children) {
        ipo_surface_t *ch = s->children;
        s->children = ch->sub_next;
        ch->sub_next = NULL;
        ch->parent = NULL;
    }
    if (s->sub_res) {
        wl_resource_set_user_data(s->sub_res, NULL);
        s->sub_res = NULL;
    }
    flush_frame_cbs(s, 1);
    if (s->wm_win_ptr) {
        uint32_t args[1] = { s->wm_win_ptr };
        ipo_call(IPO_SYSCALL_WM_DESTROY_WINDOW, 1u, args);
    }
    ipo_surface_t **pp = &s_surfaces;
    while (*pp) {
        if (*pp == s) { *pp = s->next; break; }
        pp = &(*pp)->next;
    }
    if (s_focused == s) s_focused = s_surfaces;
    if (s_ptr_entered_surf == s) s_ptr_entered_surf = NULL;
    if (s_kbd_entered_surf == s) s_kbd_entered_surf = NULL;
    if (s->fb32) {
        munmap(s->fb32, s->fb_bytes);
        s->fb32 = NULL;
        s->fb_bytes = 0u;
    }
    free(s->buf32);
    free(s);
}

/* wl_compositor */
static void comp_create_surface(struct wl_client *c, struct wl_resource *r, uint32_t id) {
    ipo_surface_t *s = calloc(1, sizeof(ipo_surface_t));
    s->wl_res = wl_resource_create(c, &wl_surface_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(s->wl_res, &s_surf_iface, s, surf_res_destroy);
    s->next = s_surfaces;
    s_surfaces = s;
}
static void reg_destroy(struct wl_client *c, struct wl_resource *r) { (void)c; wl_resource_destroy(r); }
static void reg_add(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h) { (void)c; (void)r; (void)x; (void)y; (void)w; (void)h; }
static void reg_sub(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h) { (void)c; (void)r; (void)x; (void)y; (void)w; (void)h; }
static const struct wl_region_interface s_reg_iface = { .destroy = reg_destroy, .add = reg_add, .subtract = reg_sub };
static void comp_create_region(struct wl_client *c, struct wl_resource *r, uint32_t id) {
    struct wl_resource *rr = wl_resource_create(c, &wl_region_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(rr, &s_reg_iface, NULL, NULL);
}
static const struct wl_compositor_interface s_comp_iface = {
    .create_surface = comp_create_surface,
    .create_region = comp_create_region,
};
static void bind_compositor(struct wl_client *c, void *data, uint32_t ver, uint32_t id) {
    (void)data;
    struct wl_resource *r = wl_resource_create(c, &wl_compositor_interface, ver < 4 ? ver : 4, id);
    wl_resource_set_implementation(r, &s_comp_iface, NULL, NULL);
}

/* xdg_toplevel */
static void top_destroy(struct wl_client *c, struct wl_resource *r) { (void)c; wl_resource_destroy(r); }
static void top_set_parent(struct wl_client *c, struct wl_resource *r, struct wl_resource *p) { (void)c; (void)r; (void)p; }
static void top_set_title(struct wl_client *c, struct wl_resource *r, const char *title) {
    (void)c;
    ipo_surface_t *s = wl_resource_get_user_data(r);
    if (s && title) {
        snprintf(s->title, sizeof(s->title), "%s", title);
        if (s->wm_win_ptr) {
            ipo_ipc32_t *ipc = get_ipc32();
            const char *tptr = s->title;
            if (ipc) {
                snprintf(ipc->title, sizeof(ipc->title), "%s", s->title);
                tptr = ipc->title;
            }
            uint32_t args[2] = { s->wm_win_ptr, (uint32_t)(uintptr_t)tptr };
            ipo_call(IPO_SYSCALL_WM_SET_TITLE, 2u, args);
        }
    }
}
static void top_noop_str(struct wl_client *c, struct wl_resource *r, const char *s) { (void)c; (void)r; (void)s; }
static void top_noop_seat_u(struct wl_client *c, struct wl_resource *r, struct wl_resource *s, uint32_t u) { (void)c; (void)r; (void)s; (void)u; }
static void top_noop_resize(struct wl_client *c, struct wl_resource *r, struct wl_resource *s, uint32_t u, uint32_t e) { (void)c; (void)r; (void)s; (void)u; (void)e; }
static void top_noop_ii(struct wl_client *c, struct wl_resource *r, int32_t a, int32_t b) { (void)c; (void)r; (void)a; (void)b; }
static void top_noop_v(struct wl_client *c, struct wl_resource *r) { (void)c; (void)r; }
static void top_set_fs(struct wl_client *c, struct wl_resource *r, struct wl_resource *o) { (void)c; (void)r; (void)o; }

static const struct xdg_toplevel_interface s_top_iface = {
    .destroy = top_destroy,
    .set_parent = top_set_parent,
    .set_title = top_set_title,
    .set_app_id = top_noop_str,
    .show_window_menu = (void *)top_noop_seat_u,
    .move = top_noop_seat_u,
    .resize = top_noop_resize,
    .set_max_size = top_noop_ii,
    .set_min_size = top_noop_ii,
    .set_maximized = top_noop_v,
    .unset_maximized = top_noop_v,
    .set_fullscreen = top_set_fs,
    .unset_fullscreen = top_noop_v,
    .set_minimized = top_noop_v,
};

/* xdg_positioner & xdg_popup */
typedef struct {
    int32_t w, h;
} ipo_xdg_pos_t;

static void pos_destroy(struct wl_client *c, struct wl_resource *r) { (void)c; wl_resource_destroy(r); }
static void pos_res_destroy(struct wl_resource *r) { free(wl_resource_get_user_data(r)); }
static void pos_set_size(struct wl_client *c, struct wl_resource *r, int32_t w, int32_t h) {
    (void)c;
    ipo_xdg_pos_t *p = wl_resource_get_user_data(r);
    if (p) { p->w = w; p->h = h; }
}
static void pos_set_anchor_rect(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h) {
    (void)c; (void)r; (void)x; (void)y; (void)w; (void)h;
}
static void pos_set_u(struct wl_client *c, struct wl_resource *r, uint32_t v) { (void)c; (void)r; (void)v; }
static void pos_set_offset(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y) { (void)c; (void)r; (void)x; (void)y; }
static const struct xdg_positioner_interface s_pos_iface = {
    .destroy = pos_destroy,
    .set_size = pos_set_size,
    .set_anchor_rect = pos_set_anchor_rect,
    .set_anchor = pos_set_u,
    .set_gravity = pos_set_u,
    .set_constraint_adjustment = pos_set_u,
    .set_offset = pos_set_offset,
};

static void popup_destroy(struct wl_client *c, struct wl_resource *r) { (void)c; wl_resource_destroy(r); }
static void popup_grab(struct wl_client *c, struct wl_resource *r, struct wl_resource *seat, uint32_t ser) {
    (void)c; (void)r; (void)seat; (void)ser;
}
static const struct xdg_popup_interface s_popup_iface = {
    .destroy = popup_destroy,
    .grab = popup_grab,
};

/* wl_subcompositor & wl_subsurface */
static void sub_res_destroy(struct wl_resource *r) {
    ipo_surface_t *s = wl_resource_get_user_data(r);
    if (!s) return;
    sub_unlink(s);
    s->sub_res = NULL;
}
static void sub_destroy(struct wl_client *c, struct wl_resource *r) { (void)c; wl_resource_destroy(r); }
static void sub_set_pos(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y) {
    (void)c;
    ipo_surface_t *s = wl_resource_get_user_data(r);
    if (!s) return;
    s->sub_x = x;
    s->sub_y = y;
}
static void sub_reorder(struct wl_resource *r, struct wl_resource *sib_res, bool above) {
    ipo_surface_t *s = wl_resource_get_user_data(r);
    ipo_surface_t *sib = sib_res ? wl_resource_get_user_data(sib_res) : NULL;
    if (!s || !s->parent || !sib || sib == s) return;
    ipo_surface_t *parent = s->parent;
    sub_unlink(s);
    s->parent = parent;
    if (sib == parent) {
        if (above) {
            s->sub_next = parent->children;
            parent->children = s;
        } else {
            s->sub_next = parent->children;
            parent->children = s;
        }
        return;
    }
    if (sib->parent != parent) {
        sub_append(parent, s);
        return;
    }
    if (above) {
        s->sub_next = sib->sub_next;
        sib->sub_next = s;
    } else {
        ipo_surface_t **pp = &parent->children;
        while (*pp && *pp != sib) pp = &(*pp)->sub_next;
        s->sub_next = *pp;
        *pp = s;
    }
}
static void sub_place_above(struct wl_client *c, struct wl_resource *r, struct wl_resource *s) {
    (void)c; sub_reorder(r, s, true);
}
static void sub_place_below(struct wl_client *c, struct wl_resource *r, struct wl_resource *s) {
    (void)c; sub_reorder(r, s, false);
}
static void sub_noop(struct wl_client *c, struct wl_resource *r) { (void)c; (void)r; }
static const struct wl_subsurface_interface s_sub_iface = {
    .destroy = sub_destroy,
    .set_position = sub_set_pos,
    .place_above = sub_place_above,
    .place_below = sub_place_below,
    .set_sync = sub_noop,
    .set_desync = sub_noop,
};
static void subcomp_destroy(struct wl_client *c, struct wl_resource *r) { (void)c; wl_resource_destroy(r); }
static void subcomp_get_sub(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *surf_res, struct wl_resource *parent_res) {
    ipo_surface_t *child = surf_res ? wl_resource_get_user_data(surf_res) : NULL;
    ipo_surface_t *parent = parent_res ? wl_resource_get_user_data(parent_res) : NULL;
    struct wl_resource *sr = wl_resource_create(c, &wl_subsurface_interface, wl_resource_get_version(r), id);
    if (child && parent) {
        child->sub_res = sr;
        sub_append(parent, child);
        fprintf(stderr, "[ipo_wayland] get_subsurface child=%p parent=%p\n", (void *)child, (void *)parent);
        fflush(stderr);
    }
    wl_resource_set_implementation(sr, &s_sub_iface, child, sub_res_destroy);
}
static const struct wl_subcompositor_interface s_subcomp_iface = {
    .destroy = subcomp_destroy,
    .get_subsurface = subcomp_get_sub,
};
static void bind_subcomp(struct wl_client *c, void *data, uint32_t ver, uint32_t id) {
    (void)data;
    struct wl_resource *r = wl_resource_create(c, &wl_subcompositor_interface, ver < 1 ? ver : 1, id);
    wl_resource_set_implementation(r, &s_subcomp_iface, NULL, NULL);
}

/* xdg_surface */
static void xs_destroy(struct wl_client *c, struct wl_resource *r) { (void)c; wl_resource_destroy(r); }
static void xs_get_toplevel(struct wl_client *c, struct wl_resource *r, uint32_t id) {
    ipo_surface_t *s = wl_resource_get_user_data(r);
    s->xdg_top_res = wl_resource_create(c, &xdg_toplevel_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(s->xdg_top_res, &s_top_iface, s, NULL);
    struct wl_array states;
    wl_array_init(&states);
    uint32_t *st = wl_array_add(&states, sizeof(uint32_t));
    *st = XDG_TOPLEVEL_STATE_ACTIVATED;
    xdg_toplevel_send_configure(s->xdg_top_res, s_screen_w - 40, s_screen_h - 60, &states);
    wl_array_release(&states);
    xdg_surface_send_configure(s->xdg_surf_res, next_serial());
}
static void xs_get_popup(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *p, struct wl_resource *pos) {
    (void)p;
    ipo_surface_t *s = wl_resource_get_user_data(r);
    ipo_xdg_pos_t *pd = pos ? wl_resource_get_user_data(pos) : NULL;
    int32_t pw = (pd && pd->w > 0) ? pd->w : 240;
    int32_t ph = (pd && pd->h > 0) ? pd->h : 180;
    struct wl_resource *pr = wl_resource_create(c, &xdg_popup_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(pr, &s_popup_iface, s, NULL);
    xdg_popup_send_configure(pr, 24, 48, pw, ph);
    if (s && s->xdg_surf_res) xdg_surface_send_configure(s->xdg_surf_res, next_serial());
}
static void xs_set_geom(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h) {
    (void)c; (void)r; (void)x; (void)y; (void)w; (void)h;
}
static void xs_ack_conf(struct wl_client *c, struct wl_resource *r, uint32_t ser) { (void)c; (void)r; (void)ser; }

static const struct xdg_surface_interface s_xs_iface = {
    .destroy = xs_destroy,
    .get_toplevel = xs_get_toplevel,
    .get_popup = xs_get_popup,
    .set_window_geometry = xs_set_geom,
    .ack_configure = xs_ack_conf,
};

/* xdg_wm_base */
static void wm_destroy(struct wl_client *c, struct wl_resource *r) { (void)c; wl_resource_destroy(r); }
static void wm_create_pos(struct wl_client *c, struct wl_resource *r, uint32_t id) {
    ipo_xdg_pos_t *pd = calloc(1, sizeof(ipo_xdg_pos_t));
    pd->w = 240; pd->h = 180;
    struct wl_resource *pr = wl_resource_create(c, &xdg_positioner_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(pr, &s_pos_iface, pd, pos_res_destroy);
}
static void wm_get_xdg_surface(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *surf_res) {
    ipo_surface_t *s = wl_resource_get_user_data(surf_res);
    s->xdg_surf_res = wl_resource_create(c, &xdg_surface_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(s->xdg_surf_res, &s_xs_iface, s, NULL);
}
static void wm_pong(struct wl_client *c, struct wl_resource *r, uint32_t ser) { (void)c; (void)r; (void)ser; }
static const struct xdg_wm_base_interface s_wm_iface = {
    .destroy = wm_destroy,
    .create_positioner = wm_create_pos,
    .get_xdg_surface = wm_get_xdg_surface,
    .pong = wm_pong,
};
static void bind_xdg_wm(struct wl_client *c, void *data, uint32_t ver, uint32_t id) {
    (void)data;
    fprintf(stderr, "[ipo_wayland] bind_xdg_wm ver=%u id=%u\n", ver, id);
    fflush(stderr);
    struct wl_resource *r = wl_resource_create(c, &xdg_wm_base_interface, ver < 2 ? ver : 2, id);
    wl_resource_set_implementation(r, &s_wm_iface, NULL, NULL);
}

/* wl_data_device_manager (v3) — required by GTK3 before finalizing wl_seat */
static void dsrc_offer(struct wl_client *c, struct wl_resource *r, const char *mime) { (void)c; (void)r; (void)mime; }
static void dsrc_destroy(struct wl_client *c, struct wl_resource *r) { (void)c; wl_resource_destroy(r); }
static void dsrc_set_actions(struct wl_client *c, struct wl_resource *r, uint32_t a) { (void)c; (void)r; (void)a; }
static const struct wl_data_source_interface s_dsrc_iface = {
    .offer = dsrc_offer, .destroy = dsrc_destroy, .set_actions = dsrc_set_actions,
};
static void ddev_start_drag(struct wl_client *c, struct wl_resource *r, struct wl_resource *src,
                            struct wl_resource *orig, struct wl_resource *icon, uint32_t ser) {
    (void)c; (void)r; (void)src; (void)orig; (void)icon; (void)ser;
}
static void ddev_set_selection(struct wl_client *c, struct wl_resource *r, struct wl_resource *src, uint32_t ser) {
    (void)c; (void)r; (void)src; (void)ser;
}
static void ddev_release(struct wl_client *c, struct wl_resource *r) { (void)c; wl_resource_destroy(r); }
static const struct wl_data_device_interface s_ddev_iface = {
    .start_drag = ddev_start_drag, .set_selection = ddev_set_selection, .release = ddev_release,
};
static void ddm_create_data_source(struct wl_client *c, struct wl_resource *r, uint32_t id) {
    struct wl_resource *sr = wl_resource_create(c, &wl_data_source_interface, wl_resource_get_version(r), id);
    if (sr) wl_resource_set_implementation(sr, &s_dsrc_iface, NULL, NULL);
}
static void ddm_get_data_device(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *seat) {
    (void)seat;
    struct wl_resource *dr = wl_resource_create(c, &wl_data_device_interface, wl_resource_get_version(r), id);
    if (dr) wl_resource_set_implementation(dr, &s_ddev_iface, NULL, NULL);
}
static const struct wl_data_device_manager_interface s_ddm_iface = {
    .create_data_source = ddm_create_data_source, .get_data_device = ddm_get_data_device,
};
static void bind_data_device_mgr(struct wl_client *c, void *data, uint32_t ver, uint32_t id) {
    (void)data;
    struct wl_resource *r = wl_resource_create(c, &wl_data_device_manager_interface, ver < 3 ? ver : 3, id);
    if (r) wl_resource_set_implementation(r, &s_ddm_iface, NULL, NULL);
}

static uint32_t s_mods_depressed = 0;
static uint32_t s_mods_locked = 0;

/* wl_seat */
static void ptr_set_cursor(struct wl_client *c, struct wl_resource *r, uint32_t s, struct wl_resource *sr, int32_t hx, int32_t hy) {
    (void)c; (void)r; (void)s; (void)sr; (void)hx; (void)hy;
}
static void ptr_release(struct wl_client *c, struct wl_resource *r) { (void)c; wl_resource_destroy(r); }
static void ptr_res_destroy(struct wl_resource *r) { input_res_remove(s_pointer_res, r); }
static const struct wl_pointer_interface s_ptr_iface = { .set_cursor = ptr_set_cursor, .release = ptr_release };
static void kbd_release(struct wl_client *c, struct wl_resource *r) { (void)c; wl_resource_destroy(r); }
static void kbd_res_destroy(struct wl_resource *r) { input_res_remove(s_keyboard_res, r); }
static const struct wl_keyboard_interface s_kbd_iface = { .release = kbd_release };

static void seat_get_pointer(struct wl_client *c, struct wl_resource *r, uint32_t id) {
    struct wl_resource *pr = wl_resource_create(c, &wl_pointer_interface, wl_resource_get_version(r), id);
    if (!pr) return;
    wl_resource_set_implementation(pr, &s_ptr_iface, NULL, ptr_res_destroy);
    input_res_add(s_pointer_res, pr);
}
static void seat_get_keyboard(struct wl_client *c, struct wl_resource *r, uint32_t id) {
    struct wl_resource *kr = wl_resource_create(c, &wl_keyboard_interface, wl_resource_get_version(r), id);
    if (!kr) return;
    wl_resource_set_implementation(kr, &s_kbd_iface, NULL, kbd_res_destroy);
    input_res_add(s_keyboard_res, kr);
    int kfd = (int)syscall(__NR_memfd_create, "ipo-xkb", 0);
    if (kfd >= 0) {
        size_t len = sizeof(s_ipo_xkb_us) - 1;
        size_t off = 0;
        while (off < len) {
            ssize_t w = write(kfd, s_ipo_xkb_us + off, len - off);
            if (w <= 0) break;
            off += (size_t)w;
        }
        lseek(kfd, 0, SEEK_SET);
        wl_keyboard_send_keymap(kr, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, kfd, (uint32_t)len);
        close(kfd);
    }
    if (wl_resource_get_version(kr) >= 4) {
        wl_keyboard_send_repeat_info(kr, 25, 400);
    }
    if (s_focused && s_focused->wl_res && wl_resource_get_client(kr) == c) {
        struct wl_array empty;
        wl_array_init(&empty);
        wl_keyboard_send_enter(kr, next_serial(), s_focused->wl_res, &empty);
        wl_keyboard_send_modifiers(kr, next_serial(), s_mods_depressed, 0, s_mods_locked, 0);
        wl_array_release(&empty);
        s_kbd_entered_surf = s_focused;
    }
    fprintf(stderr, "[ipo_wayland] seat_get_keyboard id=%u xkb_len=%zu\n", id, sizeof(s_ipo_xkb_us) - 1);
    fflush(stderr);
}
static void seat_get_touch(struct wl_client *c, struct wl_resource *r, uint32_t id) { (void)c; (void)r; (void)id; }
static void seat_release(struct wl_client *c, struct wl_resource *r) { (void)c; wl_resource_destroy(r); }
static const struct wl_seat_interface s_seat_iface = {
    .get_pointer = seat_get_pointer, .get_keyboard = seat_get_keyboard,
    .get_touch = seat_get_touch, .release = seat_release,
};
static void bind_seat(struct wl_client *c, void *data, uint32_t ver, uint32_t id) {
    (void)data;
    fprintf(stderr, "[ipo_wayland] bind_seat ver=%u id=%u\n", ver, id);
    fflush(stderr);
    struct wl_resource *r = wl_resource_create(c, &wl_seat_interface, ver < 5 ? ver : 5, id);
    wl_resource_set_implementation(r, &s_seat_iface, NULL, NULL);
    wl_seat_send_capabilities(r, WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD);
    if (ver >= 2) wl_seat_send_name(r, "seat0");
}

/* wl_output */
static void bind_output(struct wl_client *c, void *data, uint32_t ver, uint32_t id) {
    (void)data;
    struct wl_resource *r = wl_resource_create(c, &wl_output_interface, ver < 2 ? ver : 2, id);
    wl_output_send_geometry(r, 0, 0, 300, 225, WL_OUTPUT_SUBPIXEL_UNKNOWN, "IPO_OS", "VGA/BGA", WL_OUTPUT_TRANSFORM_NORMAL);
    wl_output_send_mode(r, WL_OUTPUT_MODE_CURRENT | WL_OUTPUT_MODE_PREFERRED, s_screen_w, s_screen_h, 60000);
    if (ver >= 2) wl_output_send_done(r);
}

static uint32_t map_ps2_set1_to_evdev(uint8_t b, bool *e0_state) {
    if (b == 0xE0u) { *e0_state = true; return 0u; }
    uint32_t code = (uint32_t)(b & 0x7Fu);
    if (*e0_state) {
        *e0_state = false;
        switch (code) {
            case 0x1Cu: return 96u;  /* KP_Enter */
            case 0x1Du: return 97u;  /* Right Ctrl */
            case 0x38u: return 100u; /* Right Alt */
            case 0x47u: return 102u; /* Home */
            case 0x48u: return 103u; /* Up */
            case 0x49u: return 104u; /* PageUp */
            case 0x4Bu: return 105u; /* Left */
            case 0x4Du: return 106u; /* Right */
            case 0x4Fu: return 107u; /* End */
            case 0x50u: return 108u; /* Down */
            case 0x51u: return 109u; /* PageDown */
            case 0x52u: return 110u; /* Insert */
            case 0x53u: return 111u; /* Delete */
            default: return code;
        }
    }
    return code;
}

static void scale_wm_to_surf(const ipo_surface_t *s, int16_t mx, int16_t my, int32_t *ox, int32_t *oy) {
    int32_t x = mx, y = my;
    if (s->wm_w > 0 && s->wm_w != s->w) x = ((int32_t)mx * s->w + s->wm_w / 2) / s->wm_w;
    if (s->wm_h > 0 && s->wm_h != s->h) y = ((int32_t)my * s->h + s->wm_h / 2) / s->wm_h;
    if (x < 0) x = 0;
    if (x >= s->w) x = s->w - 1;
    if (y < 0) y = 0;
    if (y >= s->h) y = s->h - 1;
    *ox = x;
    *oy = y;
}

static void ptr_ensure_entered(ipo_surface_t *s, int32_t mx, int32_t my) {
    if (!s || !s->wl_res || s_ptr_entered_surf == s) return;
    struct wl_client *sc = wl_resource_get_client(s->wl_res);
    if (s_ptr_entered_surf && s_ptr_entered_surf->wl_res) {
        struct wl_client *oc = wl_resource_get_client(s_ptr_entered_surf->wl_res);
        for (int i = 0; i < IPO_MAX_INPUT_RES; i++) {
            struct wl_resource *pr = s_pointer_res[i];
            if (pr && wl_resource_get_client(pr) == oc) {
                wl_pointer_send_leave(pr, next_serial(), s_ptr_entered_surf->wl_res);
                if (wl_resource_get_version(pr) >= 5) wl_pointer_send_frame(pr);
            }
        }
    }
    s_ptr_entered_surf = s;
    for (int i = 0; i < IPO_MAX_INPUT_RES; i++) {
        struct wl_resource *pr = s_pointer_res[i];
        if (pr && wl_resource_get_client(pr) == sc) {
            wl_pointer_send_enter(pr, next_serial(), s->wl_res, wl_fixed_from_int(mx), wl_fixed_from_int(my));
        }
    }
}

static void kbd_ensure_entered(ipo_surface_t *s) {
    if (!s || !s->wl_res || s_kbd_entered_surf == s) return;
    struct wl_client *sc = wl_resource_get_client(s->wl_res);
    if (s_kbd_entered_surf && s_kbd_entered_surf->wl_res) {
        struct wl_client *oc = wl_resource_get_client(s_kbd_entered_surf->wl_res);
        for (int i = 0; i < IPO_MAX_INPUT_RES; i++) {
            struct wl_resource *kr = s_keyboard_res[i];
            if (kr && wl_resource_get_client(kr) == oc) {
                wl_keyboard_send_leave(kr, next_serial(), s_kbd_entered_surf->wl_res);
            }
        }
    }
    s_kbd_entered_surf = s;
    struct wl_array empty;
    wl_array_init(&empty);
    for (int i = 0; i < IPO_MAX_INPUT_RES; i++) {
        struct wl_resource *kr = s_keyboard_res[i];
        if (kr && wl_resource_get_client(kr) == sc) {
            wl_keyboard_send_enter(kr, next_serial(), s->wl_res, &empty);
            wl_keyboard_send_modifiers(kr, next_serial(), s_mods_depressed, 0, s_mods_locked, 0);
        }
    }
    wl_array_release(&empty);
}

static void kbd_send_key_event(ipo_surface_t *s, uint32_t ms, uint32_t evcode, uint32_t state) {
    if (!s || !s->wl_res || evcode == 0u) return;
    kbd_ensure_entered(s);
    struct wl_client *sc = wl_resource_get_client(s->wl_res);
    uint32_t prev_dep = s_mods_depressed;
    uint32_t prev_lock = s_mods_locked;
    if (evcode == 42u || evcode == 54u) {
        if (state == WL_KEYBOARD_KEY_STATE_PRESSED) s_mods_depressed |= 1u; else s_mods_depressed &= ~1u;
    } else if (evcode == 29u || evcode == 97u) {
        if (state == WL_KEYBOARD_KEY_STATE_PRESSED) s_mods_depressed |= 4u; else s_mods_depressed &= ~4u;
    } else if (evcode == 56u || evcode == 100u) {
        if (state == WL_KEYBOARD_KEY_STATE_PRESSED) s_mods_depressed |= 8u; else s_mods_depressed &= ~8u;
    } else if (evcode == 58u && state == WL_KEYBOARD_KEY_STATE_PRESSED) {
        s_mods_locked ^= 2u;
    }
    bool mods_changed = (s_mods_depressed != prev_dep || s_mods_locked != prev_lock);
    for (int i = 0; i < IPO_MAX_INPUT_RES; i++) {
        struct wl_resource *kr = s_keyboard_res[i];
        if (!kr || wl_resource_get_client(kr) != sc) continue;
        wl_keyboard_send_key(kr, next_serial(), ms, evcode, state);
        if (mods_changed) {
            wl_keyboard_send_modifiers(kr, next_serial(), s_mods_depressed, 0, s_mods_locked, 0);
        }
    }
}

static int wm_timer_cb(void *data) {
    (void)data;
    static uint32_t s_frame_ms = 16;
    static bool s_e0 = false;
    static bool s_seen_key_ext = false;
    s_frame_ms += 16;
    for (ipo_surface_t *s = s_surfaces; s; s = s->next) {
        flush_frame_cbs(s, s_frame_ms);
        if (!s->wm_win_ptr) continue;
        if (s_kbd_entered_surf == NULL && s_focused == s) {
            kbd_ensure_entered(s);
        }
        ipo_ipc32_t *ipc = get_ipc32();
        ipo_wm_event_t ev_fallback;
        ipo_wm_event_t *evp = ipc ? &ipc->ev : &ev_fallback;
        uint32_t args[2] = { s->wm_win_ptr, (uint32_t)(uintptr_t)evp };
        while (ipo_call(IPO_SYSCALL_WM_POLL_EVENT, 2u, args)) {
            ipo_wm_event_t ev = *evp;
            if (ev.type == WM_EVENT_CLOSE && s->xdg_top_res) {
                xdg_toplevel_send_close(s->xdg_top_res);
            } else if (ev.type == WM_EVENT_FOCUS_IN) {
                s_focused = s;
                kbd_ensure_entered(s);
            } else if (ev.type == WM_EVENT_FOCUS_OUT) {
                if (s_kbd_entered_surf == s && s->wl_res) {
                    struct wl_client *sc = wl_resource_get_client(s->wl_res);
                    for (int i = 0; i < IPO_MAX_INPUT_RES; i++) {
                        struct wl_resource *kr = s_keyboard_res[i];
                        if (kr && wl_resource_get_client(kr) == sc) {
                            wl_keyboard_send_leave(kr, next_serial(), s->wl_res);
                        }
                    }
                    s_kbd_entered_surf = NULL;
                }
            } else if (ev.type == WM_EVENT_MOUSE_MOVE && s->wl_res) {
                int16_t mx = (int16_t)(ev.data >> 16);
                int16_t my = (int16_t)(ev.data & 0xFFFFu);
                int32_t sx = 0, sy = 0;
                scale_wm_to_surf(s, mx, my, &sx, &sy);
                struct wl_client *sc = wl_resource_get_client(s->wl_res);
                ptr_ensure_entered(s, sx, sy);
                for (int i = 0; i < IPO_MAX_INPUT_RES; i++) {
                    struct wl_resource *pr = s_pointer_res[i];
                    if (!pr || wl_resource_get_client(pr) != sc) continue;
                    wl_pointer_send_motion(pr, s_frame_ms, wl_fixed_from_int(sx), wl_fixed_from_int(sy));
                    if (wl_resource_get_version(pr) >= 5) wl_pointer_send_frame(pr);
                }
            } else if ((ev.type == WM_EVENT_CLICK || ev.type == WM_EVENT_MOUSE_UP ||
                        ev.type == WM_EVENT_MOUSE_RIGHT_DOWN || ev.type == WM_EVENT_MOUSE_RIGHT_UP ||
                        ev.type == WM_EVENT_MOUSE_MIDDLE_DOWN || ev.type == WM_EVENT_MOUSE_MIDDLE_UP) && s->wl_res) {
                int16_t mx = (int16_t)(ev.data >> 16);
                int16_t my = (int16_t)(ev.data & 0xFFFFu);
                int32_t sx = 0, sy = 0;
                scale_wm_to_surf(s, mx, my, &sx, &sy);
                uint32_t btn = 0x110u; /* BTN_LEFT */
                uint32_t state = WL_POINTER_BUTTON_STATE_PRESSED;
                if (ev.type == WM_EVENT_MOUSE_UP) {
                    state = WL_POINTER_BUTTON_STATE_RELEASED;
                } else if (ev.type == WM_EVENT_MOUSE_RIGHT_DOWN) {
                    btn = 0x111u; /* BTN_RIGHT */
                } else if (ev.type == WM_EVENT_MOUSE_RIGHT_UP) {
                    btn = 0x111u;
                    state = WL_POINTER_BUTTON_STATE_RELEASED;
                } else if (ev.type == WM_EVENT_MOUSE_MIDDLE_DOWN) {
                    btn = 0x112u; /* BTN_MIDDLE */
                } else if (ev.type == WM_EVENT_MOUSE_MIDDLE_UP) {
                    btn = 0x112u;
                    state = WL_POINTER_BUTTON_STATE_RELEASED;
                }
                struct wl_client *sc = wl_resource_get_client(s->wl_res);
                ptr_ensure_entered(s, sx, sy);
                if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
                    s_focused = s;
                    kbd_ensure_entered(s);
                }
                for (int i = 0; i < IPO_MAX_INPUT_RES; i++) {
                    struct wl_resource *pr = s_pointer_res[i];
                    if (!pr || wl_resource_get_client(pr) != sc) continue;
                    wl_pointer_send_motion(pr, s_frame_ms, wl_fixed_from_int(sx), wl_fixed_from_int(sy));
                    wl_pointer_send_button(pr, next_serial(), s_frame_ms, btn, state);
                    if (wl_resource_get_version(pr) >= 5) wl_pointer_send_frame(pr);
                }
            } else if (ev.type == WM_EVENT_MOUSE_WHEEL && s->wl_res) {
                int32_t dz = (int32_t)ev.data;
                struct wl_client *sc = wl_resource_get_client(s->wl_res);
                for (int i = 0; i < IPO_MAX_INPUT_RES; i++) {
                    struct wl_resource *pr = s_pointer_res[i];
                    if (!pr || wl_resource_get_client(pr) != sc) continue;
                    wl_pointer_send_axis(pr, s_frame_ms, WL_POINTER_AXIS_VERTICAL_SCROLL, wl_fixed_from_int(dz * -15));
                    if (wl_resource_get_version(pr) >= 5) wl_pointer_send_frame(pr);
                }
            } else if (ev.type == WM_EVENT_KEY_EXT) {
                s_seen_key_ext = true;
                bool is_break = (ev.data & 0x80000000u) != 0u;
                uint32_t kc = ev.data & 0xFFFFu;
                bool ext_e0 = ((kc >> 8) == 0xE0u);
                uint8_t raw = (uint8_t)(kc & 0x7Fu);
                uint32_t evcode = map_ps2_set1_to_evdev(raw, &ext_e0);
                uint32_t state = is_break ? WL_KEYBOARD_KEY_STATE_RELEASED : WL_KEYBOARD_KEY_STATE_PRESSED;
                kbd_send_key_event(s, s_frame_ms, evcode, state);
            } else if ((ev.type == WM_EVENT_KEY_DOWN || ev.type == WM_EVENT_KEY_UP)) {
                uint8_t raw = (uint8_t)(ev.data & 0xFFu);
                if (s_seen_key_ext) {
                    (void)map_ps2_set1_to_evdev(raw, &s_e0);
                    continue;
                }
                uint32_t evcode = map_ps2_set1_to_evdev(raw, &s_e0);
                uint32_t state = (ev.type == WM_EVENT_KEY_DOWN) ? WL_KEYBOARD_KEY_STATE_PRESSED : WL_KEYBOARD_KEY_STATE_RELEASED;
                kbd_send_key_event(s, s_frame_ms, evcode, state);
            }
        }
    }
    wl_display_flush_clients(s_display);
    return 0;
}

static void *compositor_thread(void *arg) {
    (void)arg;
    ipo_ipc32_t *ipc = get_ipc32();
    uint32_t gmode[3] = { 1024u, 768u, 32u };
    ipo_call(IPO_SYSCALL_GFX_SET_MODE, 3u, gmode);
    ipo_call(IPO_SYSCALL_WM_SESSION_START, 0u, NULL);
    ipo_gfx_mode_info32_t minfo_fb;
    ipo_gfx_mode_info32_t *minfo = ipc ? &ipc->minfo : &minfo_fb;
    memset(minfo, 0, sizeof(*minfo));
    minfo->struct_size = (uint32_t)sizeof(*minfo);
    uint32_t margs[1] = { (uint32_t)(uintptr_t)minfo };
    if (ipo_call(IPO_SYSCALL_GFX_GET_MODE, 1u, margs) == 0u && minfo->width > 0u && minfo->height > 0u) {
        s_screen_w = (int)minfo->width;
        s_screen_h = (int)minfo->height;
    } else {
        int32_t sw_fb = 0, sh_fb = 0;
        int32_t *swp = ipc ? &ipc->sw : &sw_fb;
        int32_t *shp = ipc ? &ipc->sh : &sh_fb;
        *swp = 0; *shp = 0;
        uint32_t bargs[2] = { (uint32_t)(uintptr_t)swp, (uint32_t)(uintptr_t)shp };
        if (ipo_call(IPO_SYSCALL_WM_GET_SCREEN_BOUNDS, 2u, bargs) && *swp > 0 && *shp > 0) {
            s_screen_w = *swp;
            s_screen_h = *shp;
        }
    }
    {
        int32_t wsw_fb = 0, wsh_fb = 0;
        int32_t *wswp = ipc ? &ipc->sw : &wsw_fb;
        int32_t *wshp = ipc ? &ipc->sh : &wsh_fb;
        *wswp = 0; *wshp = 0;
        uint32_t wargs[2] = { (uint32_t)(uintptr_t)wswp, (uint32_t)(uintptr_t)wshp };
        if (ipo_call(IPO_SYSCALL_WM_GET_SCREEN_BOUNDS, 2u, wargs) && *wswp > 0 && *wshp > 0) {
            s_wm_sw = *wswp;
            s_wm_sh = *wshp;
        }
    }

    s_display = wl_display_create();
    wl_display_init_shm(s_display);
    wl_global_create(s_display, &wl_compositor_interface, 4, NULL, bind_compositor);
    wl_global_create(s_display, &wl_subcompositor_interface, 1, NULL, bind_subcomp);
    wl_global_create(s_display, &wl_data_device_manager_interface, 3, NULL, bind_data_device_mgr);
    wl_global_create(s_display, &xdg_wm_base_interface, 2, NULL, bind_xdg_wm);
    wl_global_create(s_display, &wl_seat_interface, 5, NULL, bind_seat);
    wl_global_create(s_display, &wl_output_interface, 2, NULL, bind_output);
    int rc = wl_display_add_socket(s_display, "wayland-0");
    fprintf(stderr, "[ipo_wayland] wl_display_add_socket('wayland-0') = %d (screen %dx%d)\n", rc, s_screen_w, s_screen_h);
    fflush(stderr);
    __atomic_store_n(&s_compositor_ready, 1, __ATOMIC_RELEASE);

    struct wl_event_loop *loop = wl_display_get_event_loop(s_display);
    while (1) {
        wl_display_flush_clients(s_display);
        wl_event_loop_dispatch(loop, 16);
        wl_display_flush_clients(s_display);
        wm_timer_cb(NULL);
    }
    return NULL;
}

__attribute__((constructor))
static void ipo_wayland_auto_init(void) {
    static volatile int s_wl_once = 0;
    if (__atomic_exchange_n(&s_wl_once, 1, __ATOMIC_ACQ_REL)) return;
    if (getenv("IPO_WAYLAND_INIT_DONE") || access("/tmp/wayland-0", F_OK) == 0) return;
    setenv("IPO_WAYLAND_INIT_DONE", "1", 1);
    setenv("XDG_RUNTIME_DIR", "/tmp", 0);
    setenv("WAYLAND_DISPLAY", "wayland-0", 0);
    setenv("GDK_BACKEND", "wayland", 0);
    setenv("MOZ_ENABLE_WAYLAND", "1", 0);
    setenv("MOZ_DISABLE_WAYLAND_PROXY", "1", 0);
    setenv("HOME", "/tmp", 0);
    setenv("TMPDIR", "/tmp", 0);
    setenv("SSL_CERT_FILE", "/etc/ssl/certs/ca-certificates.crt", 0);
    setenv("MOZ_DISABLE_CONTENT_SANDBOX", "1", 0);
    setenv("MOZ_DISABLE_GMP_SANDBOX", "1", 0);
    setenv("MOZ_DISABLE_RDD_SANDBOX", "1", 0);
    setenv("MOZ_DISABLE_SOCKET_PROCESS_SANDBOX", "1", 0);
    setenv("MOZ_DISABLE_SOCKET_PROCESS", "1", 0);
    setenv("MOZ_FORCE_DISABLE_E10S", "1", 0);
    setenv("MOZ_WAYLAND_USE_VAAPI", "0", 0);
    setenv("XKB_CONFIG_ROOT", "/usr/share/X11/xkb", 0);
    setenv("FONTCONFIG_FILE", "/etc/fonts/fonts.conf", 0);
    setenv("FONTCONFIG_PATH", "/etc/fonts", 0);
    setenv("XCURSOR_PATH", "/usr/share/icons", 0);
    setenv("XCURSOR_THEME", "Adwaita", 0);
    setenv("XDG_DATA_DIRS", "/usr/share", 0);
    mkdir("/tmp/ff_prof", 0755);
    if (access("/tmp/ff_prof/user.js", F_OK) != 0) {
        FILE *uf = fopen("/tmp/ff_prof/user.js", "w");
        if (uf) {
            fputs(
                "user_pref(\"browser.tabs.remote.autostart\", false);\n"
                "user_pref(\"browser.tabs.remote.autostart.2\", false);\n"
                "user_pref(\"browser.tabs.remote.separateFileUriProcess\", false);\n"
                "user_pref(\"browser.tabs.remote.separatePrivilegedMozillaWebContentProcess\", false);\n"
                "user_pref(\"extensions.webextensions.remote\", false);\n"
                "user_pref(\"fission.autostart\", false);\n"
                "user_pref(\"network.process.enabled\", false);\n"
                "user_pref(\"media.rdd-process.enabled\", false);\n"
                "user_pref(\"media.utility-process.enabled\", false);\n"
                "user_pref(\"dom.ipc.forkserver.enable\", false);\n"
                "user_pref(\"security.sandbox.content.level\", 0);\n"
                "user_pref(\"security.sandbox.gpu.level\", 0);\n"
                "user_pref(\"layers.acceleration.disabled\", true);\n"
                "user_pref(\"gfx.webrender.software\", true);\n"
                "user_pref(\"gfx.x11-egl.force-disabled\", true);\n"
                "user_pref(\"browser.shell.checkDefaultBrowser\", false);\n"
                "user_pref(\"browser.startup.homepage_override.mstone\", \"ignore\");\n"
                "user_pref(\"browser.sessionstore.resume_from_crash\", false);\n"
                "user_pref(\"browser.warnOnQuit\", false);\n"
                "user_pref(\"datareporting.policy.dataSubmissionEnabled\", false);\n"
                "user_pref(\"datareporting.policy.dataSubmissionPolicyBypassNotification\", true);\n"
                "user_pref(\"datareporting.policy.dataSubmissionPolicyAcceptedVersion\", 2);\n"
                "user_pref(\"datareporting.policy.currentPolicyVersion\", 2);\n"
                "user_pref(\"datareporting.policy.dataSubmissionPolicyNotifiedTime\", \"1700000000000\");\n"
                "user_pref(\"datareporting.policy.firstRunURL\", \"\");\n"
                "user_pref(\"datareporting.healthreport.uploadEnabled\", false);\n"
                "user_pref(\"toolkit.telemetry.enabled\", false);\n"
                "user_pref(\"toolkit.telemetry.reportingpolicy.firstRun\", false);\n"
                "user_pref(\"browser.aboutwelcome.enabled\", false);\n"
                "user_pref(\"browser.newtab.preload\", false);\n"
                "user_pref(\"browser.newtabpage.activity-stream.feeds.section.topstories\", false);\n"
                "user_pref(\"browser.newtabpage.activity-stream.feeds.topsites\", false);\n"
                "user_pref(\"browser.newtabpage.activity-stream.feeds.system.topsites\", false);\n"
                "user_pref(\"browser.newtabpage.activity-stream.showSponsored\", false);\n"
                "user_pref(\"browser.newtabpage.activity-stream.showSponsoredTopSites\", false);\n"
                "user_pref(\"network.dns.disableIPv6\", true);\n"
                "user_pref(\"network.captive-portal-service.enabled\", false);\n"
                "user_pref(\"captivedetect.canonicalURL\", \"\");\n"
                "user_pref(\"network.connectivity-service.enabled\", false);\n"
                "user_pref(\"security.OCSP.enabled\", 0);\n"
                "user_pref(\"services.settings.server\", \"\");\n"
                "user_pref(\"browser.region.update.enabled\", false);\n"
                "user_pref(\"browser.region.network.url\", \"\");\n"
                "user_pref(\"app.normandy.enabled\", false);\n"
                "user_pref(\"app.update.enabled\", false);\n"
                "user_pref(\"extensions.getAddons.cache.enabled\", false);\n"
                "user_pref(\"browser.search.geoSpecificDefaults\", false);\n"
                "user_pref(\"media.autoplay.default\", 0);\n"
                "user_pref(\"media.autoplay.blocking_policy\", 0);\n"
                "user_pref(\"browser.dom.window.dump.enabled\", true);\n"
                "user_pref(\"startup.homepage_welcome_url\", \"\");\n"
                "user_pref(\"startup.homepage_welcome_url.additional\", \"\");\n"
                "user_pref(\"startup.homepage_override_url\", \"\");\n"
                "user_pref(\"browser.newtabpage.enabled\", false);\n"
                "user_pref(\"browser.startup.page\", 0);\n"
                "user_pref(\"network.trr.mode\", 5);\n"
                "user_pref(\"browser.safebrowsing.malware.enabled\", false);\n"
                "user_pref(\"browser.safebrowsing.phishing.enabled\", false);\n"
                "user_pref(\"browser.safebrowsing.downloads.enabled\", false);\n"
                "user_pref(\"security.pki.crlite_mode\", 0);\n"
                "user_pref(\"browser.startup.couldRestoreSession.count\", -1);\n"
                "user_pref(\"javascript.options.baselinejit\", false);\n"
                "user_pref(\"javascript.options.ion\", false);\n"
                "user_pref(\"javascript.options.wasm\", false);\n"
                "user_pref(\"javascript.options.wasm_baselinejit\", false);\n"
                "user_pref(\"javascript.options.wasm_ionjit\", false);\n"
                "user_pref(\"javascript.options.native_regexp\", false);\n"
                "user_pref(\"javascript.options.asmjs\", false);\n"
                "user_pref(\"places.history.enabled\", false);\n"
                "user_pref(\"browser.sessionstore.interval\", 6000000);\n"
                "user_pref(\"dom.max_script_run_time\", 0);\n"
                "user_pref(\"dom.max_chrome_script_run_time\", 0);\n"
                "user_pref(\"hangmonitor.timeout\", 0);\n",
                uf);
            fclose(uf);
        }
    }
    pthread_t th;
    if (pthread_create(&th, NULL, compositor_thread, NULL) == 0) {
        pthread_detach(th);
        while (!__atomic_load_n(&s_compositor_ready, __ATOMIC_ACQUIRE)) {
            usleep(5000);
        }
    }
}
