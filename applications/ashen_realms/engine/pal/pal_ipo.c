#include "pal.h"
#include "../util/types.h"

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <time.h>

#include <syscall.h>
#include <ashen_sys.h>
#include <system/timer.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <net/net.h>
#include <net/ipv6.h>
#include <ipo/gfx.h>
#include <ipo/audio.h>
#include <wm.h>
#include <kernel/input_ext.h>
#include <driver/input/mouse.h>

extern int serial_printf(const char *fmt, ...);

struct pal_thread_handle {
    pthread_t th;
};

struct pal_mutex_handle {
    pthread_mutex_t mtx;
};

/* =========================================================================
 * Time & Sleep
 * ========================================================================= */
uint64_t pal_now_ns(void) {
    uint64_t ns = ipo_nanos();
    if (ns != 0ULL) return ns;
    return timer_nanos();
}

uint32_t pal_now_ms(void) {
    return timer_millis();
}

uint32_t pal_unix_sec(void) {
    ashen_sysinfo_t info;
    if (ipo_ashen_sysinfo(&info) == 0 && info.unix_epoch_sec > 0u) {
        return info.unix_epoch_sec;
    }
    return ipo_time(NULL);
}

void pal_sleep_ms(uint32_t ms) {
    if (ms == 0u) {
        ipo_syscall(IPO_SYSCALL_PROCESS_YIELD, 0u, NULL);
        return;
    }
    ipo_timespec_t req;
    req.tv_sec = (uint64_t)(ms / 1000u);
    req.tv_nsec = (uint64_t)(ms % 1000u) * 1000000ULL;
    ipo_nanosleep(&req, NULL);
}

void pal_yield(void) {
    ipo_syscall(IPO_SYSCALL_PROCESS_YIELD, 0u, NULL);
}

bool pal_get_sys_metrics(pal_sys_metrics_t *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    ashen_sysinfo_t info;
    if (ipo_ashen_sysinfo(&info) == 0 && info.magic == ASHEN_SYS_ABI_MAGIC) {
        out->cpu_count     = info.cpu_count;
        out->total_ram_mb  = (uint32_t)(info.total_ram_bytes / (1024ULL * 1024ULL));
        out->kheap_used_kb = info.kheap_alloc_bytes / 1024u;
        out->kheap_total_kb= info.kheap_total_bytes / 1024u;
        out->uptime_ms     = info.uptime_ms;
        out->uptime_ns     = info.uptime_ns;
        out->ipv4_up       = info.net_ipv4_up != 0u;
        out->ipv6_up       = info.net_ipv6_up != 0u;
    } else {
        out->cpu_count = 1u;
        out->uptime_ms = pal_now_ms();
        out->uptime_ns = pal_now_ns();
    }
    net_if_t *if4 = net_get_interface();
    if (if4 && if4->ip != 0u) {
        out->ipv4_up = if4->link_up;
        ip_to_str(if4->ip, out->ipv4_str, sizeof(out->ipv4_str));
    } else {
        ashen_strlcpy(out->ipv4_str, "127.0.0.1", sizeof(out->ipv4_str));
    }
    net_if6_t if6;
    if (net_get_interface6(&if6)) {
        if (if6.has_global) {
            out->ipv6_up = true;
            ip6_to_str(&if6.global_ip, out->ipv6_str, sizeof(out->ipv6_str));
        } else if (if6.has_link_local) {
            out->ipv6_up = true;
            ip6_to_str(&if6.link_local, out->ipv6_str, sizeof(out->ipv6_str));
        } else {
            ashen_strlcpy(out->ipv6_str, "::1", sizeof(out->ipv6_str));
        }
    } else {
        ashen_strlcpy(out->ipv6_str, "::1", sizeof(out->ipv6_str));
    }
    return true;
}

void pal_log(const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    printf("%s", buf);
    fflush(stdout);
}

/* =========================================================================
 * Video & Input (100% Pure Software XRGB8888 over WM / BGA HD)
 * ========================================================================= */
static wm_window_t *s_win = NULL;
static bool s_video_active = false;
static bool s_use_wm = false;
static int s_vid_w = 1280;
static int s_vid_h = 720;
static uint32_t s_saved_hotkey_mode = IPO_HOTKEY_MODE_DEFAULT;
static bool s_hotkey_saved = false;
static bool s_atexit_registered = false;
static bool s_ashen_sys_loaded_by_us = false;

static bool s_key_down[PAL_KEY_COUNT];
static bool s_ascii_down[128];
static uint32_t s_mods = 0u;
static int s_mouse_x = 0;
static int s_mouse_y = 0;
static uint32_t s_mouse_btns = 0u;
static bool s_wm_saw_ext = false;
static bool s_first_present_ok = false;

static void unload_ashen_sys(void) {
    if (s_ashen_sys_loaded_by_us) {
        uint32_t args[1] = { (uint32_t)(uintptr_t)"ashen_sys" };
        (void)ipo_syscall(IPO_SYSCALL_KMOD_UNLOAD, 1u, args);
        s_ashen_sys_loaded_by_us = false;
    }
}

static void ensure_ashen_sys_loaded(void) {
    ashen_sysinfo_t info;
    if (ipo_ashen_sysinfo(&info) == 0 && info.magic == ASHEN_SYS_ABI_MAGIC) {
        return;
    }
    char *margv[2] = { "/kmods/ashen_sys", NULL };
    (void)ipo_exec("/kmods/ashen_sys", 1, margv);
    if (ipo_ashen_sysinfo(&info) == 0 && info.magic == ASHEN_SYS_ABI_MAGIC) {
        s_ashen_sys_loaded_by_us = true;
    }
}

static void restore_hotkeys(void) {
    if (s_hotkey_saved) {
        ipo_sys_input_set_hotkey_mode(s_saved_hotkey_mode);
        s_hotkey_saved = false;
    }
    unload_ashen_sys();
}

bool pal_video_init(int pref_w, int pref_h, const char *title) {
    if (s_video_active) return true;
    int req_w = (pref_w > 0) ? pref_w : 1280;
    int req_h = (pref_h > 0) ? pref_h : 720;

    s_saved_hotkey_mode = ipo_sys_input_get_hotkey_mode();
    s_hotkey_saved = true;
    ipo_sys_input_set_hotkey_mode(IPO_HOTKEY_MODE_DISABLE_OS |
                                  IPO_HOTKEY_MODE_OVERRIDE_APP |
                                  IPO_HOTKEY_MODE_INCLUDE_CTRL_C);
    if (!s_atexit_registered) {
        atexit(restore_hotkeys);
        s_atexit_registered = true;
    }
    ensure_ashen_sys_loaded();

    /* Switch BGA hardware framebuffer to HD 32bpp BEFORE creating WM window so WM stays in HD */
    ipo_gfx_ensure_hd_mode((uint32_t)req_w, (uint32_t)req_h);

    ipo_gfx_caps_t caps;
    memset(&caps, 0, sizeof(caps));
    caps.struct_size = (uint32_t)sizeof(caps);
    if (ipo_gfx_get_caps(&caps) == 0 && caps.active_width >= 320u && caps.active_height >= 200u) {
        s_vid_w = (int)caps.active_width;
        s_vid_h = (int)caps.active_height;
    } else {
        s_vid_w = req_w;
        s_vid_h = req_h;
    }

    int sw = 320, sh = 200;
    wm_get_screen_bounds(&sw, &sh);
    if (sw <= 0) sw = 320;
    if (sh <= 0) sh = 200;

    wm_window_options_t opt = WM_WINDOW_OPTIONS_DEFAULT;
    opt.title = title ? title : "ASHEN REALMS";
    opt.x = 0;
    opt.y = 0;
    opt.w = (uint16_t)sw;
    opt.h = (uint16_t)sh;
    opt.fullscreen = true;
    opt.decor_style = WM_DECOR_NONE;
    opt.bg_color = 0;

    s_win = wm_create_window(&opt);
    if (s_win) {
        wm_set_fullscreen(s_win, true);
        wm_set_cursor_visible(s_win, false);
        int px = 0, py = 0, pw = s_vid_w, ph = s_vid_h;
        ipo_gfx_wm_window_phys_rect(s_win, &px, &py, &pw, &ph);
        if (pw >= 320 && ph >= 200) {
            s_vid_w = pw;
            s_vid_h = ph;
        }
        s_use_wm = true;
    } else {
        s_use_wm = false;
    }

    memset(s_key_down, 0, sizeof(s_key_down));
    memset(s_ascii_down, 0, sizeof(s_ascii_down));
    s_mods = 0u;
    s_wm_saw_ext = false;
    s_first_present_ok = false;
    s_video_active = true;
    return true;
}

void pal_video_shutdown(void) {
    if (!s_video_active) return;
    if (s_win && wm_is_window_valid(s_win)) {
        wm_destroy_window(s_win);
    }
    s_win = NULL;
    s_use_wm = false;
    s_video_active = false;
    restore_hotkeys();
}

bool pal_video_present_dirty(const uint32_t *xrgb8888, int w, int h, int stride_bytes,
                             int dx, int dy, int dw, int dh) {
    if (!s_video_active || !xrgb8888 || w <= 0 || h <= 0) return false;
    if (s_use_wm && s_win && wm_is_window_valid(s_win) && s_first_present_ok && (dw <= 0 || dh <= 0)) {
        return true; /* Zero dirty cells since previous frame: skip full copy! */
    }
    ipo_gfx_surface_desc_t surf;
    memset(&surf, 0, sizeof(surf));
    surf.struct_size  = (uint32_t)sizeof(surf);
    surf.width        = (uint32_t)w;
    surf.height       = (uint32_t)h;
    surf.stride_bytes = (uint32_t)(stride_bytes > 0 ? stride_bytes : w * 4);
    surf.format_id    = IPO_COLOR_FMT_XRGB8888;
    surf.tonemap_op   = IPO_TONEMAP_NONE;
    surf.exposure     = 1.0;
    surf.pixels       = xrgb8888;
    if (s_first_present_ok && dw > 0 && dh > 0 && dw < w && dh < h) {
        surf.dst_x = (uint32_t)ASHEN_CLAMP(dx, 0, w - 1);
        surf.dst_y = (uint32_t)ASHEN_CLAMP(dy, 0, h - 1);
        surf.dst_w = (uint32_t)ASHEN_CLAMP(dw, 1, w - (int)surf.dst_x);
        surf.dst_h = (uint32_t)ASHEN_CLAMP(dh, 1, h - (int)surf.dst_y);
    }

    if (s_use_wm && s_win && wm_is_window_valid(s_win)) {
        bool ok = ipo_gfx_present_window(s_win, &surf) == 0;
        if (ok) s_first_present_ok = true;
        return ok;
    }
    return ipo_gfx_present_screen(&surf) == 0;
}

bool pal_video_present(const uint32_t *xrgb8888, int w, int h, int stride_bytes) {
    return pal_video_present_dirty(xrgb8888, w, h, stride_bytes, 0, 0, w, h);
}

void pal_video_get_size(int *out_w, int *out_h) {
    if (out_w) *out_w = s_vid_w;
    if (out_h) *out_h = s_vid_h;
}

bool pal_video_is_active(void) {
    return s_video_active;
}

/* Set-1 Scancode -> US QWERTY ASCII & Virtual Key Mapping */
static const char s_sc_norm[128] = {
    0,   0,   '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', 0,   '\t',
    'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', 0,   0,   'a', 's',
    'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'','`', 0,   '\\','z', 'x', 'c', 'v',
    'b', 'n', 'm', ',', '.', '/', 0,   '*', 0,   ' ', 0,   0,   0,   0,   0,   0
};
static const char s_sc_shift[128] = {
    0,   0,   '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', 0,   '\t',
    'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', 0,   0,   'A', 'S',
    'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~', 0,   '|', 'Z', 'X', 'C', 'V',
    'B', 'N', 'M', '<', '>', '?', 0,   '*', 0,   ' ', 0,   0,   0,   0,   0,   0
};

static pal_key_t map_scancode_to_vkey(uint32_t raw_kc, uint8_t *out_ascii) {
    bool is_e0 = ((raw_kc & 0xFF00u) == 0xE000u);
    uint8_t sc = (uint8_t)(raw_kc & 0x7Fu);
    if (out_ascii) *out_ascii = 0u;

    if (is_e0) {
        switch (sc) {
            case 0x1Cu: return PAL_KEY_ENTER;
            case 0x48u: return PAL_KEY_UP;
            case 0x50u: return PAL_KEY_DOWN;
            case 0x4Bu: return PAL_KEY_LEFT;
            case 0x4Du: return PAL_KEY_RIGHT;
            case 0x47u: return PAL_KEY_HOME;
            case 0x4Fu: return PAL_KEY_END;
            case 0x49u: return PAL_KEY_PGUP;
            case 0x51u: return PAL_KEY_PGDN;
            case 0x52u: return PAL_KEY_INS;
            case 0x53u: return PAL_KEY_DEL;
            case 0x1Du: return PAL_KEY_LCTRL;
            case 0x38u: return PAL_KEY_LALT;
            case 0x35u: if (out_ascii) *out_ascii = '/'; return PAL_KEY_CHAR;
            default:    return PAL_KEY_NONE;
        }
    }

    switch (sc) {
        case 0x01u: return PAL_KEY_ESC;
        case 0x0Eu: return PAL_KEY_BACKSPACE;
        case 0x0Fu: return PAL_KEY_TAB;
        case 0x1Cu: return PAL_KEY_ENTER;
        case 0x39u: if (out_ascii) *out_ascii = ' '; return PAL_KEY_SPACE;
        case 0x2Au:
        case 0x36u: return PAL_KEY_LSHIFT;
        case 0x1Du: return PAL_KEY_LCTRL;
        case 0x38u: return PAL_KEY_LALT;
        case 0x3Bu: return PAL_KEY_F1;
        case 0x3Cu: return PAL_KEY_F2;
        case 0x3Du: return PAL_KEY_F3;
        case 0x3Eu: return PAL_KEY_F4;
        case 0x3Fu: return PAL_KEY_F5;
        case 0x40u: return PAL_KEY_F6;
        case 0x41u: return PAL_KEY_F7;
        case 0x42u: return PAL_KEY_F8;
        case 0x43u: return PAL_KEY_F9;
        case 0x44u: return PAL_KEY_F10;
        case 0x57u: return PAL_KEY_F11;
        case 0x58u: return PAL_KEY_F12;
        default: break;
    }

    if (sc < 64u) {
        char ch = (s_mods & PAL_MOD_SHIFT) ? s_sc_shift[sc] : s_sc_norm[sc];
        if (ch != 0) {
            if (out_ascii) *out_ascii = (uint8_t)ch;
            return PAL_KEY_CHAR;
        }
    }
    return PAL_KEY_NONE;
}

static void sync_mods_from_kernel(void) {
    uint32_t km = ipo_input_get_modifiers();
    s_mods = 0u;
    if (km & IPO_MOD_SHIFT) s_mods |= PAL_MOD_SHIFT;
    if (km & IPO_MOD_CTRL)  s_mods |= PAL_MOD_CTRL;
    if (km & IPO_MOD_ALT)   s_mods |= PAL_MOD_ALT;
}

static void scale_wm_mouse(int lx, int ly, int *px, int *py) {
    int sw = 320, sh = 200;
    wm_get_screen_bounds(&sw, &sh);
    if (sw <= 0) sw = 320;
    if (sh <= 0) sh = 200;
    *px = (lx * s_vid_w) / sw;
    *py = (ly * s_vid_h) / sh;
}

static int push_key_ev(pal_event_t *out, int count, int max_ev, uint32_t raw_kc, bool is_release) {
    sync_mods_from_kernel();
    uint8_t ascii = 0u;
    pal_key_t vk = map_scancode_to_vkey(raw_kc, &ascii);
    if (vk == PAL_KEY_LSHIFT) {
        if (!is_release) s_mods |= PAL_MOD_SHIFT; else s_mods &= ~PAL_MOD_SHIFT;
    } else if (vk == PAL_KEY_LCTRL) {
        if (!is_release) s_mods |= PAL_MOD_CTRL; else s_mods &= ~PAL_MOD_CTRL;
    } else if (vk == PAL_KEY_LALT) {
        if (!is_release) s_mods |= PAL_MOD_ALT; else s_mods &= ~PAL_MOD_ALT;
    }
    if (vk != PAL_KEY_NONE && vk < PAL_KEY_COUNT) {
        s_key_down[vk] = !is_release;
    }
    if (ascii > 0u && ascii < 128u) {
        uint8_t lower = (ascii >= 'A' && ascii <= 'Z') ? (uint8_t)(ascii + 32) : ascii;
        s_ascii_down[ascii] = !is_release;
        s_ascii_down[lower] = !is_release;
    }
    if (vk == PAL_KEY_NONE && ascii == 0u) return count;
    if (count < max_ev) {
        pal_event_t *e = &out[count++];
        memset(e, 0, sizeof(*e));
        e->type = is_release ? PAL_EV_KEY_UP : PAL_EV_KEY_DOWN;
        e->key = (uint32_t)vk;
        e->codepoint = (uint32_t)ascii;
        e->modifiers = s_mods;
    }
    if (!is_release && ascii >= 32u && ascii <= 126u && count < max_ev && !(s_mods & PAL_MOD_CTRL)) {
        pal_event_t *te = &out[count++];
        memset(te, 0, sizeof(*te));
        te->type = PAL_EV_TEXT;
        te->key = (uint32_t)vk;
        te->codepoint = (uint32_t)ascii;
        te->modifiers = s_mods;
    }
    return count;
}

int pal_poll_events(pal_event_t *out, int max_events) {
    if (!out || max_events <= 0) return 0;
    int count = 0;

    if (s_use_wm && s_win) {
        if (!wm_is_window_valid(s_win) || !wm_session_active()) {
            out[0].type = PAL_EV_QUIT;
            return 1;
        }
        static bool s_e0_latch = false;
        wm_event_t wev;
        while (count < max_events && wm_poll_event(s_win, &wev)) {
            if (wev.type == WM_EVENT_CLOSE) {
                out[count++].type = PAL_EV_QUIT;
                break;
            } else if (wev.type == WM_EVENT_KEY_EXT) {
                s_wm_saw_ext = true;
                bool is_rel = (wev.data & 0x80000000u) != 0u;
                uint32_t kc = wev.data & 0x7FFFFFFFu;
                count = push_key_ev(out, count, max_events, kc, is_rel);
            } else if (wev.type == WM_EVENT_KEY_DOWN || wev.type == WM_EVENT_KEY_UP) {
                if (!s_wm_saw_ext) {
                    uint8_t sc = (uint8_t)(wev.data & 0xFFu);
                    if (sc == 0xE0u) {
                        s_e0_latch = true;
                    } else {
                        uint32_t kc = s_e0_latch ? (0xE000u | (uint32_t)(sc & 0x7Fu)) : (uint32_t)(sc & 0x7Fu);
                        bool rel = (wev.type == WM_EVENT_KEY_UP) || ((sc & 0x80u) != 0u);
                        s_e0_latch = false;
                        count = push_key_ev(out, count, max_events, kc, rel);
                    }
                }
            } else if (wev.type == WM_EVENT_MOUSE_MOVE || wev.type == WM_EVENT_CLICK ||
                       wev.type == WM_EVENT_MOUSE_UP || wev.type == WM_EVENT_MOUSE_RIGHT_DOWN ||
                       wev.type == WM_EVENT_MOUSE_RIGHT_UP || wev.type == WM_EVENT_MOUSE_MIDDLE_DOWN ||
                       wev.type == WM_EVENT_MOUSE_MIDDLE_UP) {
                int lx = (int)(int16_t)((wev.data >> 16) & 0xFFFFu);
                int ly = (int)(int16_t)(wev.data & 0xFFFFu);
                scale_wm_mouse(lx, ly, &s_mouse_x, &s_mouse_y);
                pal_event_t *e = &out[count++];
                memset(e, 0, sizeof(*e));
                e->mouse_x = s_mouse_x;
                e->mouse_y = s_mouse_y;
                if (wev.type == WM_EVENT_MOUSE_MOVE) {
                    e->type = PAL_EV_MOUSE_MOVE;
                } else if (wev.type == WM_EVENT_CLICK) {
                    e->type = PAL_EV_MOUSE_DOWN; e->button = PAL_BTN_LEFT; s_mouse_btns |= PAL_BTN_LEFT;
                } else if (wev.type == WM_EVENT_MOUSE_UP) {
                    e->type = PAL_EV_MOUSE_UP; e->button = PAL_BTN_LEFT; s_mouse_btns &= ~PAL_BTN_LEFT;
                } else if (wev.type == WM_EVENT_MOUSE_RIGHT_DOWN) {
                    e->type = PAL_EV_MOUSE_DOWN; e->button = PAL_BTN_RIGHT; s_mouse_btns |= PAL_BTN_RIGHT;
                } else if (wev.type == WM_EVENT_MOUSE_RIGHT_UP) {
                    e->type = PAL_EV_MOUSE_UP; e->button = PAL_BTN_RIGHT; s_mouse_btns &= ~PAL_BTN_RIGHT;
                } else if (wev.type == WM_EVENT_MOUSE_MIDDLE_DOWN) {
                    e->type = PAL_EV_MOUSE_DOWN; e->button = PAL_BTN_MIDDLE; s_mouse_btns |= PAL_BTN_MIDDLE;
                } else {
                    e->type = PAL_EV_MOUSE_UP; e->button = PAL_BTN_MIDDLE; s_mouse_btns &= ~PAL_BTN_MIDDLE;
                }
            } else if (wev.type == WM_EVENT_MOUSE_WHEEL) {
                pal_event_t *e = &out[count++];
                memset(e, 0, sizeof(*e));
                e->type = PAL_EV_MOUSE_WHEEL;
                e->wheel_dz = (int32_t)wev.data;
                e->mouse_x = s_mouse_x;
                e->mouse_y = s_mouse_y;
            } else if (wev.type == WM_EVENT_RESIZE) {
                int px = 0, py = 0, pw = s_vid_w, ph = s_vid_h;
                ipo_gfx_wm_window_phys_rect(s_win, &px, &py, &pw, &ph);
                if (pw >= 320 && ph >= 200 && (pw != s_vid_w || ph != s_vid_h)) {
                    s_vid_w = pw;
                    s_vid_h = ph;
                    pal_event_t *e = &out[count++];
                    memset(e, 0, sizeof(*e));
                    e->type = PAL_EV_RESIZE;
                    e->mouse_x = pw;
                    e->mouse_y = ph;
                }
            }
        }
        /* Keep pointer synced with smooth WM hardware state */
        mouse_state_t ms;
        memset(&ms, 0, sizeof(ms));
        mouse_get_state(&ms);
        scale_wm_mouse((int)ms.x, (int)ms.y, &s_mouse_x, &s_mouse_y);
        return count;
    }

    /* Non-WM fallback: ipo_input_poll_key_ext + mouse_get_state */
    ipo_key_event_t kev;
    while (count < max_events && ipo_input_poll_key_ext(&kev) > 0) {
        bool is_rel = (kev.flags & IPO_KEY_FLAG_BREAK) != 0u;
        count = push_key_ev(out, count, max_events, kev.keycode, is_rel);
    }
    mouse_state_t ms;
    memset(&ms, 0, sizeof(ms));
    mouse_get_state(&ms);
    if (ms.max_x > 0 && ms.max_y > 0) {
        s_mouse_x = (int)(((int64_t)ms.x * (int64_t)s_vid_w) / (int64_t)ms.max_x);
        s_mouse_y = (int)(((int64_t)ms.y * (int64_t)s_vid_h) / (int64_t)ms.max_y);
    }
    s_mouse_btns = (ms.left_button ? PAL_BTN_LEFT : 0u) |
                   (ms.right_button ? PAL_BTN_RIGHT : 0u) |
                   (ms.middle_button ? PAL_BTN_MIDDLE : 0u);
    return count;
}

bool pal_key_held(pal_key_t key, uint32_t ascii_opt) {
    if (key > PAL_KEY_NONE && key < PAL_KEY_COUNT && key != PAL_KEY_CHAR && s_key_down[key]) return true;
    if (ascii_opt > 0u && ascii_opt < 128u && s_ascii_down[ascii_opt]) return true;
    return false;
}

void pal_mouse_get_pos(int *out_x, int *out_y, uint32_t *out_buttons) {
    if (out_x) *out_x = s_mouse_x;
    if (out_y) *out_y = s_mouse_y;
    if (out_buttons) *out_buttons = s_mouse_btns;
}

/* =========================================================================
 * Audio
 * ========================================================================= */
static ipo_audio_handle_t s_audio_h = 0u;
static bool s_audio_open = false;
static int s_audio_ch = 2;

bool pal_audio_init(uint32_t sample_rate, int channels) {
    if (s_audio_open) return true;
    int cnt = ipo_audio_get_device_count();
    if (cnt <= 0) return false;
    ipo_audio_open_params_t p;
    memset(&p, 0, sizeof(p));
    p.struct_size  = (uint32_t)sizeof(p);
    p.device_id    = 0u;
    p.direction    = IPO_AUDIO_DIR_PLAYBACK;
    p.format       = AUDIO_FORMAT_S16;
    p.channels     = (channels == 1) ? 1 : 2;
    p.sample_rate  = sample_rate ? sample_rate : 22050u;
    p.buffer_frames= 2048u;
    if (ipo_audio_open(&p, &s_audio_h) != IPO_AUDIO_OK) {
        return false;
    }
    s_audio_ch = p.channels;
    s_audio_open = true;
    return true;
}

int pal_audio_write(const int16_t *pcm, size_t frame_count) {
    if (!s_audio_open || !pcm || frame_count == 0u) return 0;
    size_t bytes = frame_count * (size_t)s_audio_ch * sizeof(int16_t);
    int w = ipo_audio_write(s_audio_h, pcm, bytes);
    return (w > 0) ? (w / (s_audio_ch * (int)sizeof(int16_t))) : 0;
}

uint32_t pal_audio_queued_frames(void) {
    if (!s_audio_open) return 0u;
    ipo_audio_clock_t clk;
    memset(&clk, 0, sizeof(clk));
    clk.struct_size = (uint32_t)sizeof(clk);
    if (ipo_audio_get_clock(s_audio_h, &clk) == IPO_AUDIO_OK) {
        return clk.queued_frames;
    }
    return 0u;
}

void pal_audio_shutdown(void) {
    if (s_audio_open) {
        ipo_audio_close(s_audio_h);
        s_audio_open = false;
        s_audio_h = 0u;
    }
}

/* =========================================================================
 * Networking (Dual-Stack IPv4 + IPv6 + Nudge)
 * ========================================================================= */
bool pal_net_init(void) {
    net_poll();
    return true;
}

void pal_net_poll(void) {
    ipo_ashen_net_nudge();
}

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
    if (!a || !ss) return 0u;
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
    return 0u;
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

pal_sock_t pal_udp_open(pal_af_t family, uint16_t bind_port, bool broadcast) {
    int af = (family == PAL_AF_INET6) ? AF_INET6 : AF_INET;
    int s = socket(af, SOCK_DGRAM, IPPROTO_UDP);
    if (s < 0) return PAL_INVALID_SOCK;
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    if (broadcast && af == AF_INET) {
        setsockopt(s, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
    }
    fcntl(s, F_SETFL, O_NONBLOCK);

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
    if (slen == 0u) return -1;
    ssize_t rc = sendto(s, buf, len, MSG_NOSIGNAL, (const struct sockaddr *)&ss, slen);
    return (int)rc;
}

int pal_udp_recvfrom(pal_sock_t s, void *buf, size_t cap, pal_addr_t *src, bool *out_would_block) {
    if (out_would_block) *out_would_block = false;
    if (s < 0 || !buf || cap == 0u) return -1;
    struct sockaddr_storage ss;
    socklen_t slen = sizeof(ss);
    ssize_t rc = recvfrom(s, buf, cap, MSG_DONTWAIT, (struct sockaddr *)&ss, &slen);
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
    fcntl(s, F_SETFL, O_NONBLOCK);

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
    int cs = accept_timeout(listen_s, (struct sockaddr *)&ss, &slen, 0u);
    if (cs < 0) {
        if (out_would_block) *out_would_block = true;
        return PAL_INVALID_SOCK;
    }
    fcntl(cs, F_SETFL, O_NONBLOCK);
    if (peer) sockaddr_to_pal(&ss, slen, peer);
    return cs;
}

pal_sock_t pal_tcp_connect(const pal_addr_t *dst, bool *out_in_progress) {
    if (out_in_progress) *out_in_progress = false;
    if (!dst) return PAL_INVALID_SOCK;
    int af = (dst->family == PAL_AF_INET6) ? AF_INET6 : AF_INET;
    int s = socket(af, SOCK_STREAM, IPPROTO_TCP);
    if (s < 0) return PAL_INVALID_SOCK;
    struct sockaddr_storage ss;
    socklen_t slen = pal_to_sockaddr(dst, &ss);
    if (connect(s, (const struct sockaddr *)&ss, slen) != 0) {
        close(s);
        return PAL_INVALID_SOCK;
    }
    fcntl(s, F_SETFL, O_NONBLOCK);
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
    ssize_t rc = recv(s, buf, cap, MSG_DONTWAIT);
    if (rc == 0) return 0;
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

/* =========================================================================
 * Crash-Safe IPO_FS I/O (Direct kernel file syscalls; zero rename)
 * ========================================================================= */
bool pal_fs_mkdir_p(const char *path) {
    if (!path || !*path) return false;
    char tmp[512];
    ashen_strlcpy(tmp, path, sizeof(tmp));
    size_t len = strlen(tmp);
    while (len > 1u && tmp[len - 1u] == '/') tmp[--len] = '\0';
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            struct ipo_inode st;
            if (ipo_stat(tmp, &st) != 0) ipo_mkdir(tmp);
            *p = '/';
        }
    }
    struct ipo_inode st;
    if (ipo_stat(tmp, &st) != 0) {
        if (ipo_mkdir(tmp) < 0) return false;
    }
    return true;
}

bool pal_fs_exists(const char *path) {
    if (!path) return false;
    struct ipo_inode st;
    return ipo_stat(path, &st) == 0;
}

bool pal_fs_read_all(const char *path, uint8_t **out_buf, size_t *out_len) {
    if (!path || !out_buf || !out_len) return false;
    *out_buf = NULL;
    *out_len = 0u;
    struct ipo_inode st;
    if (ipo_stat(path, &st) != 0) return false;
    size_t sz = (size_t)st.size;
    int fd = ipo_open(path);
    if (fd < 0) return false;
    uint8_t *buf = (uint8_t *)malloc(sz ? sz : 1u);
    if (!buf) {
        ipo_close(fd);
        return false;
    }
    size_t off = 0u;
    while (off < sz) {
        uint32_t chunk = (uint32_t)((sz - off) > 65536u ? 65536u : (sz - off));
        int r = ipo_read(fd, buf + off, chunk, (uint64_t)off);
        if (r <= 0) {
            free(buf);
            ipo_close(fd);
            return false;
        }
        off += (size_t)r;
    }
    ipo_close(fd);
    *out_buf = buf;
    *out_len = sz;
    return true;
}

bool pal_fs_write_all(const char *path, const uint8_t *buf, size_t len) {
    if (!path || (!buf && len > 0u)) return false;
    ipo_delete(path);
    if (ipo_create(path, 0u) < 0) return false;
    int fd = ipo_open(path);
    if (fd < 0) return false;
    size_t off = 0u;
    while (off < len) {
        uint32_t chunk = (uint32_t)((len - off) > 65536u ? 65536u : (len - off));
        int w = ipo_write(fd, buf + off, chunk, (uint64_t)off);
        if (w <= 0) {
            ipo_close(fd);
            return false;
        }
        off += (size_t)w;
    }
    ipo_close(fd);
    return true;
}

bool pal_fs_delete(const char *path) {
    return path && ipo_delete(path) == 0;
}

/* =========================================================================
 * Threads & Mutexes
 * ========================================================================= */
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
