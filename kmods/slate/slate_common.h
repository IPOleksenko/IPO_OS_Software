#ifndef SLATE_COMMON_H
#define SLATE_COMMON_H

#include "../kmd_api.h"
#include "../../include/slate_settings.h"
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdarg.h>

/* ============================================================================
 * Kernel Symbol Imports (Verified CDECL public symbols in IPO_OS)
 * ============================================================================ */

typedef enum {
    WM_DECOR_DEFAULT = 0,
    WM_DECOR_THIN    = 1,
    WM_DECOR_NONE    = 2
} wm_decor_style_t;

#define WM_EVENT_KEY_DOWN          0x00000001u
#define WM_EVENT_KEY_UP            0x00000002u
#define WM_EVENT_KEY_EXT           0x00000004u
#define WM_EVENT_FOCUS_IN          0x00000010u
#define WM_EVENT_FOCUS_OUT         0x00000020u
#define WM_EVENT_CLOSE             0x00000100u
#define WM_EVENT_RESIZE            0x00000200u
#define WM_EVENT_MOVE              0x00000400u
#define WM_EVENT_CLICK             0x00001000u
#define WM_EVENT_SHORTCUT          0x00002000u
#define WM_EVENT_MOUSE_MOVE        0x00004000u
#define WM_EVENT_MOUSE_UP          0x00008000u
#define WM_EVENT_MOUSE_RIGHT_DOWN  0x00010000u
#define WM_EVENT_MOUSE_RIGHT_UP    0x00020000u
#define WM_EVENT_MOUSE_MIDDLE_DOWN 0x00040000u
#define WM_EVENT_MOUSE_MIDDLE_UP   0x00080000u
#define WM_EVENT_MOUSE_WHEEL       0x00100000u

typedef struct {
    uint32_t type;
    uint32_t data;
} wm_event_t;

typedef struct wm_window wm_window_t;

struct wm_window {
    int16_t  x, y;
    uint16_t w, h;
    bool     fullscreen;
    bool     minimized;
    bool     maximized;
    int16_t  saved_x, saved_y;
    uint16_t saved_w, saved_h;
    int16_t  fullscreen_saved_x, fullscreen_saved_y;
    uint16_t fullscreen_saved_w, fullscreen_saved_h;

    char *title;

    wm_decor_style_t decor_style;
    uint8_t  bg_color;
    uint8_t  border_color;
    uint8_t  title_bg;
    uint8_t  title_fg;

    uint8_t *framebuf;
    bool     framebuf_owned;

    const uint8_t *shape_mask;
    uint16_t mask_w, mask_h;
    bool     shape_mask_owned;

    void         *user_data;
    uint32_t      owner_pid;
    int           window_id;

    bool dirty;

    wm_window_t *prev;
    wm_window_t *next;

    wm_event_t *event_queue;
    size_t      event_cap;
    size_t      event_head;
    size_t      event_tail;
    uint32_t   close_requested_ms;
    bool       cursor_hidden;

    bool       surf_active;
    bool       surf_dirty_only;
    uint32_t   surf_w;
    uint32_t   surf_h;
    uint32_t   surf_fmt_id;
    uint32_t   surf_tonemap;
    double     surf_exposure;
    uint32_t  *surf_xrgb;
    size_t     surf_xrgb_cap;
    void      *surf_hdr;
    size_t     surf_hdr_cap;
    bool       surf_has_alpha;
    bool       client8_dirty;
    int32_t    surf_dirty_x0;
    int32_t    surf_dirty_y0;
    int32_t    surf_dirty_x1;
    int32_t    surf_dirty_y1;
    size_t     framebuf_cap;
    void      *retired_fbs;
    bool       has_custom_palette;
    uint32_t  *palette_xrgb;
    size_t     palette_xrgb_cap;
};

typedef struct {
    int32_t x, y;
    int32_t col, row;
    int32_t dx, dy, dz;
    int32_t scroll_pos;
    int32_t max_x, max_y;
    bool left_button, right_button, middle_button;
    bool has_wheel;
    uint8_t dev_id, packet_size;
    uint8_t *raw_packet;
    size_t raw_packet_len;
    uint32_t buttons;
    uint32_t event_count;
} mouse_state_t;

#define MOUSE_BTN_LEFT   0x01
#define MOUSE_BTN_RIGHT  0x02
#define MOUSE_BTN_MIDDLE 0x04

#define IPO_KEY_FLAG_BREAK    (1u << 0)
#define IPO_KEY_FLAG_EXT_E0   (1u << 1)
#define IPO_KEY_FLAG_EXT_E1   (1u << 2)
#define IPO_KEY_FLAG_REPEAT   (1u << 3)

#define IPO_MOD_SHIFT (1u << 0)
#define IPO_MOD_CTRL  (1u << 1)
#define IPO_MOD_ALT   (1u << 2)
#define IPO_MOD_SUPER (1u << 3)
#define IPO_MOD_CAPS  (1u << 4)
#define IPO_MOD_NUM   (1u << 5)

typedef struct {
    uint32_t keycode;
    uint32_t modifiers;
    uint32_t flags;
    uint32_t source_dev_id;
    uint64_t timestamp_ms;
    uint8_t *raw_bytes;
    uint32_t raw_cap;
    uint32_t raw_len;
} ipo_key_event_t;

typedef struct {
    uint8_t  state;
    uint8_t  e1_b1;
    uint32_t len;
    uint32_t cap;
    uint8_t *raw_buf;
} ipo_key_decoder_t;

#define IPO_INODE_TYPE_DIR  0x1u
#define IPO_INODE_TYPE_FILE 0x2u

struct __attribute__((packed)) ipo_extent {
    uint64_t logical_block;
    uint64_t physical_block;
    uint32_t block_count;
    uint32_t flags;
};

struct __attribute__((packed)) ipo_inode {
    uint32_t mode;
    uint32_t links_count;
    uint64_t size;
    struct ipo_extent extent0;
    struct ipo_extent extent1;
    struct ipo_extent extent2;
    struct ipo_extent extent3;
    uint64_t next_extent_node;
    uint64_t reserved;
};

typedef struct {
    size_t heap_total;
    size_t heap_used;
    size_t alloc_bytes;
    size_t free_bytes;
    size_t alloc_blocks;
    size_t free_blocks;
    size_t block_header;
} k_kmalloc_stats_t;

typedef struct {
    uint32_t pid;
    uint32_t async_cnt;
    uint32_t mem_kb;
    char     state[16];
    char    *name;
} de_mon_proc_t;

typedef struct k_custom_binfmt {
    char *name;
    uint8_t *magic;
    uint32_t magic_len;
    uint32_t offset;
    char *runner_path;
    struct k_custom_binfmt *next;
} k_custom_binfmt_t;

typedef struct {
    uint32_t irq_count;
    uint32_t refill_count;
    uint32_t timer_poll_calls;
    uint32_t underrun_count;
    uint32_t overrun_count;
    uint32_t ring_frames;
    uint32_t period_frames;
    uint32_t last_fill_frames;
    uint32_t queued_frames;
    uint32_t sample_rate;
    uint8_t  running;
    uint8_t  pending_work;
    uint8_t  backend;
    uint8_t  reserved;
} k_audio_stats_t;

typedef struct {
    uint32_t id;
    uint32_t owner_pid;
    uint32_t flags;
    uint32_t call_count;
    uint32_t update_count;
    char     *name;
    uint32_t name_cap;
    uint32_t name_len;
    char     *category;
    uint32_t category_cap;
    uint32_t category_len;
    char     *description;
    uint32_t desc_cap;
    uint32_t desc_len;
} k_ipo_ext_info_t;

#define IPO_EXT_FLAG_KERNEL     (1u << 0)
#define IPO_EXT_FLAG_USER       (1u << 1)
#define IPO_EXT_FLAG_ACTIVE     (1u << 2)
#define IPO_EXT_FLAG_UPDATABLE  (1u << 3)

typedef int (*k_ipo_ext_invoke_t)(uint32_t op, uintptr_t a0, uintptr_t a1,
                                  uintptr_t a2, uintptr_t a3, void *priv);

typedef struct {
    const char *name;
    const char *category;
    const char *description;
    uint32_t    flags;
    k_ipo_ext_invoke_t invoke;
    void       *ops_table;
    uint32_t    ops_size;
    void       *priv_data;
} k_ipo_ext_desc_t;

/* C runtime & Kernel exports */
extern int snprintf(char *str, size_t size, const char *fmt, ...);
extern int vsnprintf(char *str, size_t size, const char *fmt, va_list ap);
extern char *strncpy(char *dest, const char *src, size_t n);
extern int strncmp(const char *a, const char *b, size_t n);
extern char *strchr(const char *s, int c);
extern char *strrchr(const char *s, int c);
extern char *strstr(const char *hay, const char *needle);
extern void *memmove(void *dst, const void *src, size_t n);
extern int memcmp(const void *a, const void *b, size_t n);
extern int printf(const char *fmt, ...);
extern void *krealloc(void *ptr, size_t size);
extern bool timer_elapsed_ms(uint32_t since_ms);
extern uint64_t timer_nanos(void);
extern uint32_t smp_get_current_cpu_id(void);
extern uint32_t smp_get_active_cpu_count(void);
extern void smp_get_cpu_brand(char *buf, size_t max_len);
extern uint64_t memory_map_get_total_ram(void);
extern void kmalloc_get_stats(k_kmalloc_stats_t *out);

extern int dynmod_authorize(uint32_t pid, uint32_t token);
extern int dynmod_resolve_symbol(const char *name, uint32_t *out_addr);
extern int dynmod_hook_function(uint32_t target_fn, uint32_t replacement_fn,
                                uint32_t *out_patch_id, uint32_t caller_pid);
extern int dynmod_restore(uint32_t patch_id, uint32_t caller_pid);

extern int driver_register(driver_t *drv);
extern int driver_unregister(const char *name);
extern int kmod_register_hooks(const kmod_hooks_t *hooks);
extern int kmod_unregister_hooks(const char *name);
extern uint32_t ipo_ext_register(const k_ipo_ext_desc_t *desc, uint32_t owner_pid);
extern int ipo_ext_unregister(uint32_t ext_id, uint32_t caller_pid);
extern int ipo_ext_call(const char *name, uint32_t op, uintptr_t a0, uintptr_t a1, uintptr_t a2, uintptr_t a3);
extern uint32_t ipo_ext_list(k_ipo_ext_info_t *out_arr, uint32_t max_count);
extern void ipo_register_syscall(uint32_t num, void *handler);
extern void ipo_unregister_syscall(uint32_t num);
extern bool ipo_syscall_user_buf_ok(const void *ptr, size_t length);
extern bool ipo_syscall_user_str_ok(const char *s);

extern volatile uint16_t *vga_get_memory(void);
extern uint16_t vga_get_width(void);
extern uint16_t vga_get_height(void);
extern uint16_t vga_get_cursor_position(void);
extern void vga_set_cursor(uint16_t offset);
extern void vga_show_cursor(void);
extern void vga_hide_cursor(void);
extern bool vga_is_cursor_visible(void);
extern bool vga_gfx_set_mode_ex(int width, int height, int bpp);
extern bool vga_gfx_get_saved_text_buffer(uint16_t **out_vram, size_t *out_cells, uint16_t **out_cursor_pos);
extern void vga_gfx_scroll_saved_text(void);
extern bool vga_gfx_get_hw_fb_info_ex(volatile void **out_fb, int *out_w, int *out_h,
                                      int *out_bpp, uint32_t *out_pitch_bytes);
extern void vga_gfx_blit_xrgb8888_rect(const uint32_t *buf, int source_width,
                                       int source_height, int stride_pixels,
                                       bool scale_to_display, int src_x, int src_y,
                                       int src_w, int src_h);
extern void vga_gfx_init_default_palette(void);
extern const uint32_t *vga_gfx_get_palette_xrgb8888(void);
extern bool vga_is_graphics_mode(void);
extern void vga_set_mode_13h_hardware(void);
extern void vga_set_mode_text_hardware(void);
extern bool vbe_bga_is_enabled(void);
extern bool virtio_gpu_scanout_has_display(void);
extern const uint8_t *vga_default_font_get_glyph(uint8_t char_code);
extern const uint8_t *vga_font_get_cached_glyph(uint8_t slot);
extern const uint8_t *vga_font_get_cached_glyph_ex(uint32_t char_code, size_t *out_w, size_t *out_h, size_t *out_len);
extern size_t vga_font_get_glyph_width(void);
extern size_t vga_font_get_glyph_height(void);

extern void mouse_poll(void);
extern void mouse_get_state(mouse_state_t *out_state);
extern void mouse_set_bounds(int32_t max_x, int32_t max_y);
extern bool mouse_consume_latched_press(int button, int32_t *out_x, int32_t *out_y);

extern void keyboard_capture_ps2_hw(void);
extern uint8_t keyboard_get_scancode(void);
extern uint8_t keyboard_get_scancode_raw(void);
extern void keyboard_flush_queue(void);
extern void keyboard_flush_hardware(void);
extern void keyboard_set_held_modifiers(bool lctrl, bool rctrl, bool lshift, bool rshift, bool lalt, bool ralt);
extern void update_hot_key_state(uint8_t scancode);
extern bool keyboard_is_ctrl_pressed(void);
extern bool keyboard_is_shift_pressed(void);
extern bool keyboard_is_alt_pressed(void);
extern const char *keyboard_get_key_string(uint8_t scancode);
extern void dynamic_keymap_cycle_next(void);
extern void dynamic_keymap_cycle_prev(void);
extern const char *dynamic_keymap_get_name(void);
extern uint32_t dynamic_keymap_get_count(void);
extern uint32_t dynamic_keymap_get_active_index(void);
extern const char *dynamic_keymap_get_slot_name(uint32_t idx);
extern bool dynamic_keymap_is_slot_enabled(uint32_t idx);
extern void dynamic_keymap_select(uint32_t idx);
extern int dynamic_keymap_enable(const char *id_or_name);
extern int dynamic_keymap_disable(const char *id_or_name);

extern void ipo_key_decoder_reset(ipo_key_decoder_t *dec);
extern bool ipo_key_decoder_feed(ipo_key_decoder_t *dec, uint8_t raw_byte, ipo_key_event_t *out_ev);
extern bool ipo_input_process_key_event(const ipo_key_event_t *in_ev,
                                        uint32_t wm_window_handle,
                                        uint32_t target_pid,
                                        bool in_wm,
                                        bool *out_consumed);

extern void wm_session_start(void);
extern void wm_session_stop(void);
extern bool wm_session_active(void);
extern void wm_compositor_tick(void);
extern void wm_independent_service_tick_from_ap(void);
extern void wm_cursor_service_tick(void);
extern void wm_render_frame(int sw, int sh, int cursor_x, int cursor_y, bool blit_hw);
extern void wm_render_frame32(int sw, int sh, int hw_w, int hw_h,
                              int cursor_x, int cursor_y, bool blit_hw);
extern void wm_set_logical_size(int lw, int lh);
extern void wm_get_screen_bounds(int *out_w, int *out_h);
extern void wm_lock(void);
extern void wm_unlock(void);
extern bool wm_is_locked(void);
extern bool wm_is_locked_by_current_cpu(void);
extern wm_window_t *wm_get_focused(void);
extern void wm_set_focus(wm_window_t *win);
extern void wm_move(wm_window_t *win, int16_t nx, int16_t ny);
extern bool wm_resize(wm_window_t *win, uint16_t nw, uint16_t nh);
extern void wm_minimize(wm_window_t *win);
extern void wm_restore(wm_window_t *win);
extern void wm_toggle_maximize(wm_window_t *win);
extern void wm_set_fullscreen(wm_window_t *win, bool enable);
extern void wm_invalidate_all(void);
extern bool wm_is_window_valid(wm_window_t *win);
extern void wm_notify_window_event(wm_window_t *win, uint32_t type, uint32_t data);
extern bool wm_pump_keyboard_events(void);
extern void wm_destroy_window(wm_window_t *win);
extern bool wm_has_windows_for_pid(uint32_t pid);
extern bool wm_pid_has_keyboard_focus(uint32_t pid);
extern wm_window_t *wm_head;
extern wm_window_t *wm_tail;
extern bool wm_sess_active;
extern bool wm_surface_dirty;
extern int wm_count;

extern void terminal_console(void);
extern void terminal_poll_serial_commands(void);
extern const char *terminal_get_cwd(void);
extern int terminal_set_cwd(const char *path);
extern int try_execute_command(const char *cmdline);
extern void terminal_auto_scroll(void);
extern void terminal_scroll_up(void);
extern void terminal_scroll_down(void);
extern void terminal_render_language_bar(void);
extern bool terminal_is_input_locked(void);
extern void terminal_inject_input(const char *text, bool auto_execute);

extern bool process_is_alive(uint32_t pid);
extern void *process_get_current(void);
extern void *process_find_by_pid(uint32_t pid);
extern void process_mark_dead_nonblocking(void *proc);
extern int process_kill_by_pid(uint32_t pid);
extern void process_list_print(void);
extern bool process_wm_has_focus(void);
extern bool process_is_batch_active(void);
extern bool process_is_foreground(void);
extern bool process_get_separate_windows(void);
extern bool syscall_process_has_kbd_focus(void);
extern uint32_t process_get_batch_owner_cpu(void);
extern bool process_in_process_context(void);
extern void process_request_ws_switch(int dir);
extern bool process_hotkey_os_suppressed(uint32_t check_flags);
extern void system_request_interrupt(void);
extern bool system_is_interrupted(void);
extern k_custom_binfmt_t *g_binfmt_list;

#ifndef IPO_HOTKEY_MODE_DEFAULT
#define IPO_HOTKEY_MODE_DEFAULT         0x00u
#define IPO_HOTKEY_MODE_DISABLE_OS      0x01u
#define IPO_HOTKEY_MODE_OVERRIDE_APP    0x02u
#define IPO_HOTKEY_MODE_INCLUDE_CTRL_C  0x04u
#endif

extern void rtc_poll(void);
extern int  rtc_format_buf(const char *fmt, char *out_buf, size_t cap);
extern void rtc_get_seconds_parts(uint64_t *out_sec_low, uint32_t *out_ms);
extern bool rtc_set_time_format(const char *fmt);
extern int  rtc_get_time_format_buf(char *out_buf, size_t cap);
extern bool rtc_set_date_format(const char *fmt);
extern int  rtc_get_date_format_buf(char *out_buf, size_t cap);
extern bool rtc_set_components(const char *year_dec, uint32_t month, uint32_t day,
                               uint32_t hour, uint32_t minute, uint32_t second,
                               uint32_t ms, int *out_err);

extern int  ipo_fs_list_dir(const char *path, char *out, int out_size);
extern bool ipo_fs_stat(const char *path, struct ipo_inode *out);
extern int  ipo_fs_open(const char *path);
extern int  ipo_fs_close(int fd);
extern int  ipo_fs_read(int fd, void *buffer, uint32_t size, uint32_t offset);
extern int  ipo_fs_write(int fd, const void *buffer, uint32_t size, uint32_t offset);
extern int64_t ipo_fs_create(const char *path, uint8_t type);
extern bool ipo_fs_truncate(const char *path, uint64_t size);
extern bool ipo_fs_mkdir(const char *path);
extern bool ipo_fs_rmdir(const char *path);
extern bool ipo_fs_delete(const char *path);
extern bool ipo_fs_rename(const char *oldpath, const char *newpath);
extern bool ipo_fs_write_text(const char *path, const char *text, bool append);
extern bool ipo_fs_get_inode_stats(uint64_t *out_total, uint64_t *out_used, uint64_t *out_free, uint64_t *out_dyn);
extern bool ipo_fs_get_block_stats(uint64_t *out_total, uint64_t *out_used, uint64_t *out_free);
extern uint32_t ipo_fs_get_generation(void);

extern int  ipo_audio_set_master_volume(uint8_t left, uint8_t right);
extern int  ipo_audio_get_master_volume(uint8_t *out_left, uint8_t *out_right);
extern const char *audio_get_backend_name(void);
extern void audio_get_stats(k_audio_stats_t *out_stats);
extern void sound_beep(uint32_t frequency, uint32_t duration);

static inline bool de_ext_win_visible(const wm_window_t *w) {
    return (w != NULL) && (w->owner_pid == 0u || process_is_alive(w->owner_pid));
}

static inline void de_force_close_ext_win(wm_window_t *win) {
    if (!win || !wm_is_window_valid(win)) return;
    uint32_t owner_pid = win->owner_pid;
    wm_destroy_window(win);
    if (owner_pid != 0u && !wm_has_windows_for_pid(owner_pid)) {
        void *owner = process_find_by_pid(owner_pid);
        if (owner) process_mark_dead_nonblocking(owner);
    }
    wm_surface_dirty = true;
}

static inline void de_close_ext_win(wm_window_t *win) {
    if (!win || !wm_is_window_valid(win)) return;
    if (win->owner_pid == 0u || !process_is_alive(win->owner_pid) || win->close_requested_ms != 0u) {
        de_force_close_ext_win(win);
        return;
    }
    uint32_t now = timer_millis();
    win->close_requested_ms = now ? now : 1u;
    wm_notify_window_event(win, WM_EVENT_CLOSE, 0u);
}

/* ============================================================================
 * Slate Graphical Shell (IPO_OS) — Configuration, Theme & Modular State
 * ============================================================================ */

#define DE_SYS_CFG_DIR      "/system/config"
#define DE_CFG_PATH         "/system/config/desktop.cfg"
#define DE_META_DIR         "/system/meta"
#define DE_ASSOC_PATH       "/system/config/associations.cfg"
#define DE_RECENT_PATH      "/system/config/recent.cfg"
#define DE_USERS_PATH       "/system/config/users.cfg"
#define DE_AUTOSTART_PATH   "/system/config/autostart.cfg"
#define DE_THEMES_DIR       "/system/themes"
#define DE_LAYOUTS_DIR      "/system/layouts"
#define DE_LOCALE_DIR       "/system/locale"
#define DE_ICONS_DIR        "/system/icons"
#define DE_DESKTOP_DIR      "/home/user/Desktop"

/* Visual Icon Categories & Defaults */
enum {
    DE_ICON_FILES    = 0,
    DE_ICON_TERM     = 1,
    DE_ICON_GAME     = 2,
    DE_ICON_DIR      = 3,
    DE_ICON_DRV      = 4,
    DE_ICON_DOC      = 5,
    DE_ICON_APP      = 6,
    DE_ICON_SETTINGS = 7,
    DE_ICON_MONITOR  = 8,
    DE_ICON_EDITOR   = 9,
    DE_ICON_IMAGE    = 10,
    DE_ICON_POWER    = 11,
    DE_ICON_VIDEO    = 12,
    DE_ICON_AUDIO    = 13,
    DE_ICON_CONFIG   = 14,
    DE_ICON_SCRIPT   = 15,
    DE_ICON_THEME    = 16,
    DE_ICON_LAYOUT   = 17,
    DE_ICON_COUNT
};

/* File / Magic Classifications */
enum {
    DE_FTYPE_DIR     = 0,
    DE_FTYPE_ELF32   = 1,
    DE_FTYPE_ELF64   = 2,
    DE_FTYPE_BINFMT  = 3,
    DE_FTYPE_FLATEXE = 4,
    DE_FTYPE_DRV     = 5,
    DE_FTYPE_IMAGE   = 6,
    DE_FTYPE_THEME   = 7,
    DE_FTYPE_TEXT    = 8,
    DE_FTYPE_DATA    = 9,
    DE_FTYPE_BUILTIN = 10
};

/* App Categories */
enum {
    DE_CAT_ALL    = 0,
    DE_CAT_PINNED = 1,
    DE_CAT_RECENT = 2,
    DE_CAT_SYS    = 3,
    DE_CAT_TOOLS  = 4,
    DE_CAT_DEV    = 5,
    DE_CAT_GAMES  = 6,
    DE_CAT_DRV    = 7,
    DE_CAT_COUNT
};

/* Built-in Windows */
enum {
    DE_WIN_FILES    = 0,
    DE_WIN_TERM     = 1,
    DE_WIN_SETTINGS = 2,
    DE_WIN_MON      = 3,
    DE_WIN_EDITOR   = 4,
    DE_WIN_VIEWER   = 5,
    DE_WIN_COUNT    = 6
};

/* Context Menu Modes */
enum {
    DE_CTX_DESKTOP  = 0,
    DE_CTX_DESK_PIN = 1,
    DE_CTX_PAN_PIN  = 2,
    DE_CTX_PAN_DE   = 3,
    DE_CTX_PAN_EXT  = 4,
    DE_CTX_FS_ITEM  = 5,
    DE_CTX_START_APP= 6,
    DE_CTX_TASKBAR  = 7
};

/* Confirmation / Modal Actions */
enum {
    DE_MODAL_NONE      = 0,
    DE_MODAL_CONFIRM   = 1,
    DE_MODAL_OPEN_WITH = 2,
    DE_MODAL_PROPS     = 3
};

enum {
    DE_ACT_NONE      = 0,
    DE_ACT_SHUTDOWN  = 1,
    DE_ACT_REBOOT    = 2,
    DE_ACT_LOGOUT    = 3,
    DE_ACT_DEL_FILES = 4
};

typedef struct {
    char    *name;
    uint32_t wp_mode;      /* 0=OceanSlate, 1=Horizon, 2=MatrixGrid, 3=Solid */
    uint32_t wp_grid;      /* 0=clean glow, 1=draw subtle grid */
    uint32_t bg_top;
    uint32_t bg_bot;
    uint32_t bg_glow;
    uint32_t panel_bg;
    uint32_t panel_border;
    uint32_t panel_highlight;
    uint32_t btn_idle;
    uint32_t btn_hover;
    uint32_t btn_active;
    uint32_t btn_close_bg;
    uint32_t btn_close_fg;
    uint32_t accent;
    uint32_t accent_hi;
    uint32_t orange;
    uint32_t green;
    uint32_t amber;
    uint32_t red;
    uint32_t win_bg;
    uint32_t win_hdr_act;
    uint32_t win_hdr_idle;
    uint32_t win_border;
    uint32_t win_active_border;
    uint32_t text;
    uint32_t text_dim;
    uint32_t text_muted;
    uint32_t desktop_sel_bg;
    uint32_t desktop_sel_border;
    uint32_t desktop_text;
    uint32_t desktop_text_shadow;
    uint32_t sidebar_bg;
    uint32_t start_footer_bg;
    uint32_t search_bg;
    uint32_t list_alt;
    uint32_t term_bg;
} de_theme_t;

enum {
    DE_EDGE_BOTTOM  = 0,
    DE_EDGE_TOP     = 1,
    DE_ALIGN_LEFT   = 0,
    DE_ALIGN_CENTER = 1,
    DE_ALIGN_RIGHT  = 2,
    DE_START_MODERN = 0,
    DE_START_CLASSIC= 1,
    DE_BTN_FLAT     = 0,
    DE_BTN_PILL     = 1
};

typedef struct {
    char   *name;
    char   *file_id;          /* filename stem, e.g. slate_modern */
    /* Desktop Icons & Labels */
    int     desk_pad_x;
    int     desk_pad_y;
    int     desk_cell_w;
    int     desk_cell_h;
    int     desk_icon_sz;     /* 0 -> cfg.icon_size */
    int     desk_icon_y;
    int     desk_label_y;
    uint8_t desk_label_align; /* DE_ALIGN_LEFT / CENTER / RIGHT */
    int     desk_label_lines; /* 1..2 */
    bool    desk_label_shadow;

    /* Taskbar */
    uint8_t tb_edge;          /* DE_EDGE_BOTTOM / DE_EDGE_TOP */
    int     tb_height;        /* 0 -> cfg.panel_h */
    bool    tb_floating;
    int     tb_margin_x;
    int     tb_margin_y;
    int     tb_radius;        /* 0=flat, 1=rounded */
    uint8_t tb_item_align;    /* DE_ALIGN_LEFT / CENTER */
    int     tb_start_w;
    bool    tb_start_text;
    int     tb_search_w;      /* >0 shows taskbar search pill */
    int     tb_pin_w;         /* 0 -> tb_height - 8 */
    int     tb_win_w;
    int     tb_btn_gap;
    bool    tb_show_labels;
    uint8_t tb_indicator_pos; /* DE_EDGE_BOTTOM / DE_EDGE_TOP */
    int     tb_indicator_w;
    int     tb_indicator_h;
    bool    tb_show_fps;
    bool    tb_show_vol;
    bool    tb_show_lang;
    bool    tb_show_notif;
    bool    tb_show_clock;
    bool    tb_show_desktop_btn;

    /* Start Menu */
    uint8_t sm_style;         /* DE_START_MODERN / DE_START_CLASSIC */
    int     sm_w;
    int     sm_h;
    int8_t  sm_align;         /* -1=auto, 0=left, 1=center */
    int     sm_offset_x;
    int     sm_offset_y;
    int     sm_radius;
    int     sm_pad;
    int     sm_search_h;
    int     sm_rail_w;
    int     sm_row_h;
    int     sm_header_h;
    int     sm_footer_h;
    bool    sm_show_folders;
    int     sm_cols;

    /* Window Decorations & Buttons */
    int     win_title_h;      /* 0 -> cfg.titlebar_h */
    int     win_border_px;    /* 0 -> cfg.border_px */
    int     win_radius;
    bool    win_shadow;
    uint8_t win_title_align;  /* DE_ALIGN_LEFT / CENTER */
    char    win_btn_order[24];/* e.g. "min,max,close" */
    uint8_t win_btn_side;     /* 0=right, 1=left */
    uint8_t win_btn_style;    /* DE_BTN_FLAT / DE_BTN_PILL */
    int     win_btn_w;
    int     win_btn_h;
    int     win_btn_gap;
    bool    win_close_accent;
    bool    win_resize_grip;

    /* Explorer, Context Menu & Flyouts */
    int     fs_toolbar_h;
    int     fs_sidebar_w;
    int     fs_preview_w;
    int     fs_row_h;
    int     fs_grid_cell_w;
    int     fs_grid_cell_h;
    uint8_t fs_grid_label_align;
    int     ctx_w;
    int     ctx_row_h;
    int     flyout_radius;
    int     notif_w;
    int     notif_h;
    int     quick_w;
    int     quick_h;
    int     clock_w;
    int     clock_h;
} de_layout_t;

typedef struct { int x, y, w, h; } de_box_t;

typedef struct {
    uint8_t kind; /* 0=min, 1=max, 2=close */
    int x, y, w, h;
} de_win_btn_t;

typedef struct {
    int count;
    de_win_btn_t btns[3];
    int title_x0;
    int title_x1;
    int icon_x;
} de_win_chrome_geo_t;

typedef struct {
    de_box_t panel;
    de_box_t start_btn;
    de_box_t search_btn;
    de_box_t pin_rects[24];
    int      pin_idxs[24];
    int      pin_count;
    struct {
        bool is_ext;
        int  de_idx;
        wm_window_t *ext_win;
        de_box_t rect;
        int  close_x0, close_x1;
    } win_btns[24];
    int      win_count;
    int      sep_x;
    int      tray_x;
    de_box_t fps_btn;
    de_box_t vol_btn;
    de_box_t lang_btn;
    de_box_t notif_btn;
    de_box_t clock_btn;
    de_box_t show_desk_btn;
} de_panel_layout_t;

typedef struct {
    int  panel_h;          /* 30..56 */
    int  titlebar_h;       /* 22..40 */
    int  icon_size;        /* 24/32/40/48 */
    int  font_scale;       /* 1..2 */
    int  border_px;        /* 1..3 */
    bool anim_enabled;
    bool show_fps_tray;
    int  mouse_speed_pct;  /* 50..250 */
    int  dbl_click_ms;     /* 250..700 */
    int  cursor_scale;     /* 1..3 */
    bool swap_buttons;
    int  master_vol;       /* 0..100 */
    bool muted;
    bool explorer_icons;   /* false=list, true=grid */
    int  explorer_sort;    /* 0=Name, 1=Size, 2=Type */
    char *theme_name;
    char *layout_name;
    uint32_t custom_wp_mode;
    uint32_t custom_wp_c1;
    uint32_t custom_wp_c2;
    char *user_name;
    uint32_t user_avatar_col;
    char *lock_pin;
    char *locale_code;
} de_cfg_t;

typedef struct {
    char *code;
    char *name;
    char *path;
} de_loc_meta_t;

typedef struct {
    char *key;
    char *val;
} de_loc_kv_t;

typedef struct {
    bool    used;
    char   *cmd;
    char   *label;
    char   *icon_path;
    uint8_t icon_kind;
} de_pin_t;

typedef struct {
    char    *name;
    char    *display_name;
    char    *full_path;
    bool     is_dir;
    bool     selected;
    uint32_t size;
    uint8_t  icon_kind;
    uint8_t  ftype;
    char     type_label[24];
} de_fs_entry_t;

typedef struct {
    char    *name;
    char    *desc;
    char    *exec_cmd;
    char    *icon_path;
    char    *args;
    char    *exts;
    uint8_t  icon_kind;
    uint8_t  category;     /* DE_CAT_* */
    uint8_t  exec_type;    /* 0=auto, 1=gui, 2=cli, 3=drv, 4=builtin */
    bool     autostart;
    uint32_t launch_count;
    uint32_t last_launch_seq;
} de_app_entry_t;

typedef struct {
    char    *path;
    char    *name;
    uint8_t  icon_kind;
    uint32_t last_used_seq;
} de_recent_t;

typedef struct {
    char *ext;
    char *runner;
    char *label;
} de_assoc_t;

typedef struct {
    char *name;
    char *file_path;
    int  w, h;
    int  req_sz;
    uint32_t *pixels; /* ARGB8888 */
    uint32_t last_use_ms;
    uint32_t file_size;
} de_icon_bmp_t;

typedef struct {
    uint32_t id;
    char *title;
    char *msg;
    uint32_t timestamp_ms;
    uint32_t accent;
    bool unread;
} de_notif_t;

typedef struct {
    int  match_kind; /* 0=app, 1=setting, 2=folder, 3=file */
    int  score;
    char *title;
    char *subtitle;
    char *target;
    uint8_t icon_kind;
    int  extra_idx;
} de_search_hit_t;

typedef struct {
    ipo_de_settings_item_t spec;
    bool changed;
} de_ext_item_t;

typedef struct {
    bool     active;
    uint32_t id;
    uint32_t owner_pid;
    char    *tab_id;
    char    *title;
    char    *subtitle;
    ipo_de_setting_change_fn_t  on_change;
    ipo_de_setting_refresh_fn_t on_refresh;
    void    *ctx;
    de_ext_item_t *items;
    int      item_count;
    int      item_cap;
    ipo_de_settings_event_t *ev_queue;
    int      ev_count;
    int      ev_cap;
} de_ext_provider_t;

typedef struct {
    bool open;
    bool minimized;
    bool maximized;
    bool fullscreen;
    int  x, y, w, h;
    int  saved_x, saved_y, saved_w, saved_h;
    int  fs_x, fs_y, fs_w, fs_h;
    char *title;
} de_win_t;

typedef struct {
    bool open;
    int  x, y, w, h;
    int  hover_idx;
    int  tab_kind;
    int  target_idx;
    wm_window_t *target_ext;
    char *target_cmd;
    char *target_label;
    uint8_t target_icon;
    int  item_count;
    char *labels[8];
    uint8_t actions[8];
} de_ctx_menu_t;

/* Convenience theme macro for consistent palette access */
#define T_COL(field) (g_de.theme.field)

typedef struct {
    int  fb_w, fb_h;
    bool gfx_active;
    bool locked;
    bool logged_out;
    bool autostart_done;
    uint32_t boot_ms;

    de_theme_t  theme;
    de_layout_t layout;
    de_cfg_t    cfg;
    de_theme_t  *themes;
    int          theme_count;
    int          theme_cap;
    de_layout_t *layouts;
    int          layout_count;
    int          layout_cap;
    bool         all_minimized;

    de_loc_meta_t *locales;
    int            locale_count;
    int            locale_cap;
    de_loc_kv_t   *loc_kv;
    int            loc_count;
    int            loc_cap;

    /* Windows & Z-order (bottom index 0 -> top DE_WIN_COUNT-1) */
    bool     de_top_focus;
    int      active_de_win;
    int      z_order[DE_WIN_COUNT];
    de_win_t wins[DE_WIN_COUNT];

    /* Dynamic Pins */
    de_pin_t *desk_pins;
    int       desk_pin_count;
    int       desk_pin_cap;
    int       desk_sel_idx;
    uint32_t  desk_last_click_ms;
    int       desk_last_click_idx;
    bool      desk_dragging;
    int       desk_drag_src;

    de_pin_t *panel_pins;
    int       panel_pin_count;
    int       panel_pin_cap;

    de_pin_t *start_pins;
    int       start_pin_count;
    int       start_pin_cap;

    /* Dynamic App Catalog, Recent Files, Associations & Cache */
    de_app_entry_t *apps;
    int             app_count;
    int             app_cap;
    uint32_t        apps_scan_epoch;
    uint32_t        fs_epoch;
    uint32_t        seq_counter;

    de_recent_t    *recents;
    int             recent_count;
    int             recent_cap;

    de_assoc_t     *assocs;
    int             assoc_count;
    int             assoc_cap;

    de_icon_bmp_t  *icon_cache;
    int             icon_cache_count;
    int             icon_cache_cap;
    size_t          icon_cache_bytes;

    /* Start Menu */
    bool start_open;
    float start_anim;      /* 0.0..1.0 smoothed animation */
    int  start_cat;        /* DE_CAT_* */
    int  start_scroll;
    int  start_hover;
    bool start_power_open;
    char *start_search;
    int  start_search_len;
    int  start_search_cap;
    bool start_search_focus;
    de_search_hit_t *search_hits;
    int  search_hit_count;
    int  search_hit_cap;

    /* Flyouts & Popups */
    bool notif_open;
    bool quick_open;
    bool clock_flyout_open;
    de_notif_t *notifs;
    int  notif_count;
    int  notif_cap;
    int  notif_unread;
    uint32_t notif_id_seq;

    /* Modal Dialogs & Lock Screen */
    int  modal_kind;       /* DE_MODAL_* */
    int  modal_action;     /* DE_ACT_* */
    char *modal_title;
    char *modal_msg;
    char *modal_path;
    int  modal_scroll;
    int  modal_sel;
    bool modal_remember;
    char *lock_input;
    int  lock_input_len;
    int  lock_input_cap;
    bool lock_bad_pin;

    de_ctx_menu_t ctx;

    /* Window & File Dragging */
    int  drag_kind; /* 0=none, 1=move_de, 2=resize_de, 3=move_ext, 4=fs_dnd, 5=desk_icon */
    int  drag_de_idx;
    wm_window_t *drag_ext_win;
    int  drag_off_x, drag_off_y;
    int  drag_start_w, drag_start_h, drag_start_mx, drag_start_my;
    char *drag_fs_path;

    /* Explorer State */
    char *fs_cwd;
    char **fs_hist;
    int  fs_hist_pos;
    int  fs_hist_len;
    int  fs_hist_cap;
    de_fs_entry_t *fs_entries;
    int  fs_count;
    int  fs_cap;
    uint64_t fs_dir_hash;
    uint32_t fs_last_sync_ms;
    int  fs_sel;
    int  fs_scroll;
    uint32_t fs_last_click_ms;
    int  fs_last_click_idx;
    char *fs_filter;
    int  fs_filter_len;
    int  fs_filter_cap;
    bool fs_filter_focus;
    bool fs_addr_edit;
    char *fs_addr_buf;
    int  fs_addr_len;
    int  fs_addr_cap;
    char *fs_prompt_buf;
    int  fs_prompt_len;
    int  fs_prompt_cap;
    int  fs_prompt_mode;   /* 0=none, 1=mkdir, 2=mkfile, 3=rename, 4=new_theme */
    char *fs_preview;
    int  fs_preview_len;
    int  fs_preview_cap;
    char *fs_preview_path;
    /* Multi-select / Clipboard */
    char **clip_paths;
    int    clip_count;
    int    clip_cap;
    bool   clip_cut;
    uint64_t disk_free_kb;
    uint64_t disk_total_kb;

    /* Settings Window */
    int  set_tab; /* 0..8 built-in, >=9 dynamic extension tabs */
    int  set_scroll;
    char *set_theme_new;
    int  set_theme_new_len;
    int  set_theme_new_cap;
    bool set_theme_focus;
    bool set_user_focus;
    bool set_pin_focus;
    char *set_pin_buf;
    int  set_pin_len;
    int  set_pin_cap;
    char *set_assoc_ext;
    int  set_assoc_ext_len;
    int  set_assoc_ext_cap;
    int  set_assoc_focus; /* 0=none, 1=ext */
    char *set_status;

    /* System Monitor Window */
    int  mon_tab; /* 0=Processes, 1=Performance, 2=Storage & Ext */
    int  mon_scroll;
    int  mon_sel_pid;
    uint32_t fps_hist[48];
    uint32_t heap_hist[48];
    int  hist_head;
    uint32_t last_mon_sample_ms;
    de_mon_proc_t *mon_procs;
    int  mon_proc_count;
    int  mon_proc_cap;
    volatile bool mon_capture;
    char *mon_cap_line;
    int  mon_cap_col;
    int  mon_cap_cap;

    /* Text Editor Window */
    char *ed_path;
    char *ed_buf;
    int   ed_len;
    int   ed_cap;
    int   ed_cursor;
    int   ed_scroll_y;
    bool  ed_dirty;
    char *ed_status;

    /* Image Viewer Window */
    char *iv_path;
    uint32_t *iv_pixels;
    int  iv_w, iv_h;
    int  iv_zoom; /* 1..4 */
    char *iv_status;

    /* Original Console Window Mirror State */
    volatile bool term_dirty;
    uint32_t      term_last_input_ms;
    bool          term_last_blink_on;

    /* Dynamic Settings Providers (External Drivers & Apps) */
    de_ext_provider_t *providers;
    int  provider_count;
    int  provider_cap;
    uint32_t provider_id_seq;

    /* Performance & Tray Telemetry */
    uint32_t fps_value;
    uint32_t fps_frames;
    uint32_t fps_window_start_ms;
    uint32_t last_frame_ns;
    uint32_t last_render_us;
    uint32_t last_clock_poll_ms;
    uint32_t last_ui_tick_ms;
    char     clock_str[20];
    char     date_str[20];
    char     lang_str[16];
    int      ext_last_count;
    wm_window_t *ext_last_focused;

    /* Mouse motion fractional accumulator (pointer acceleration) */
    int32_t  ptr_frac_x;
    int32_t  ptr_frac_y;
    int32_t  virt_mx;
    int32_t  virt_my;
    int32_t  last_hw_mx;
    int32_t  last_hw_my;
    bool     ptr_init;

    /* Deferred Execution outside WM Lock */
    bool pending_exec;
    bool pending_capture;
    char *pending_cmd;
    int  pending_power; /* 0=none, 1=shutdown, 2=reboot */
} ipo_de_state_t;

extern ipo_de_state_t g_de;

#define DE_S(p) ((p) ? (p) : "")

static inline const char *de_tail_view(const char *s, int max_chars) {
    if (!s || max_chars <= 0) return "";
    int len = (int)strlen(s);
    return (len > max_chars) ? (s + len - max_chars) : s;
}

/* Safe String & Dynamic Array Helpers */
static inline int de_tolower(int c) {
    return (c >= 'A' && c <= 'Z') ? (c + ('a' - 'A')) : c;
}

static inline int de_strcasecmp(const char *a, const char *b) {
    if (!a) a = "";
    if (!b) b = "";
    while (*a && *b) {
        int da = de_tolower((unsigned char)*a);
        int db = de_tolower((unsigned char)*b);
        if (da != db) return da - db;
        a++; b++;
    }
    return de_tolower((unsigned char)*a) - de_tolower((unsigned char)*b);
}

static inline bool de_strcasestr(const char *hay, const char *needle) {
    if (!hay || !needle || !needle[0]) return true;
    size_t nl = strlen(needle);
    for (const char *p = hay; *p; p++) {
        size_t i = 0u;
        while (i < nl && p[i] && de_tolower((unsigned char)p[i]) == de_tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == nl) return true;
    }
    return false;
}

static inline void de_strlcpy(char *dst, const char *src, size_t cap) {
    if (!dst || cap == 0u) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t i = 0u;
    while (i + 1u < cap && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static inline void de_strlcat(char *dst, const char *src, size_t cap) {
    if (!dst || !src || cap == 0u) return;
    size_t dlen = strlen(dst);
    if (dlen + 1u >= cap) return;
    de_strlcpy(dst + dlen, src, cap - dlen);
}

/* ============================================================================
 * Module APIs
 * ============================================================================ */

/* slate_fs_cache.c */
char *de_strdup(const char *s);
char *de_strndup(const char *s, size_t n);
bool  de_set_str(char **dst, const char *s);
bool  de_set_strn(char **dst, const char *s, size_t n);
char *de_str_fmt(const char *fmt, ...);
bool  de_str_set_fmt(char **dst, const char *fmt, ...);
bool  de_edit_append(char **buf, int *len, int *cap, const char *ins);
bool  de_edit_append_ch(char **buf, int *len, int *cap, char ch);
bool  de_edit_insert(char **buf, int *len, int *cap, int pos, const char *ins);
void  de_edit_bksp(char *buf, int *len);
void  de_edit_del_at(char *buf, int *len, int pos);
void  de_edit_clear(char **buf, int *len, int *cap);
bool  de_edit_set(char **buf, int *len, int *cap, const char *s);

char *de_norm_path_alloc(const char *in);
char *de_join_path_alloc(const char *dir, const char *name);
char *de_parent_path_alloc(const char *path);
char *de_fs_list_dir_alloc(const char *path, int *out_bytes);
char *de_fs_read_text_alloc(const char *path, int *out_len);
bool  de_theme_assign(de_theme_t *dst, const de_theme_t *src);
void  de_theme_free(de_theme_t *t);
bool  de_layout_assign(de_layout_t *dst, const de_layout_t *src);
void  de_layout_free(de_layout_t *l);

void de_norm_path(const char *in, char *out, size_t cap);
void de_join_path(const char *dir, const char *name, char *out, size_t cap);
void de_parent_path(const char *path, char *out, size_t cap);
bool de_ends_with_ci(const char *s, const char *ext);
uint8_t de_classify_icon(const char *full_path, bool is_dir);
const char *de_basename(const char *path);

void de_ensure_dir(const char *path);
void de_fs_ensure_system_tree(void);
void de_apps_init_defaults(void);
void de_cfg_load(void);
void de_cfg_save(void);
void de_free_all_state(void);

bool de_pin_exists(const de_pin_t *arr, int count, const char *cmd);
bool de_pin_add(int target_list /* 0=desk, 1=panel, 2=start */, const char *cmd,
                const char *label, uint8_t icon_kind, const char *icon_path);
bool de_pin_remove(int target_list, const char *cmd);

void de_themes_init(void);
bool de_theme_apply(const char *name);
bool de_theme_save_custom(const char *name, const de_theme_t *t);

void de_layouts_init(void);
bool de_layout_apply(const char *name);
bool de_layout_save_custom(const char *name, const de_layout_t *l);
void de_reload_all_styles(void);

int de_eff_panel_h(void);
int de_eff_title_h(void);
int de_eff_border_px(void);
int de_eff_desk_icon_sz(void);
void de_work_area(int *ox, int *oy, int *ow, int *oh);
void de_get_panel_rect(int *ox, int *oy, int *ow, int *oh);
void de_compute_win_chrome(int tx, int ty, int tw, int th, de_win_chrome_geo_t *out);
void de_compute_panel_layout(de_panel_layout_t *out);
void de_show_desktop_toggle(void);

void de_locales_init(void);
bool de_locale_load(const char *code);
void de_locale_free(void);
const char *de_tr(const char *key, const char *en_fallback);
#define TR(k, fb) de_tr((k), (fb))

void de_icons_seed_defaults(void);
const de_icon_bmp_t *de_icon_get_sized_cached(const char *path, int want_sz);
const de_icon_bmp_t *de_icon_get_cached(const char *path);
const char *de_icon_path_for_target(const char *target, bool is_dir, uint8_t kind, char *buf, size_t cap);
void de_icon_cache_clear(void);

void de_catalog_scan_apps(bool force);
void de_catalog_scan_apps_if_dir_changed(void);
void de_catalog_probe_binary_meta(const char *exec_path, const char *type_lbl,
                                  uint8_t ftype, uint8_t *io_icon_kind);
const char *de_app_display_name(const char *exec_path);
void de_catalog_record_launch(const char *cmd_or_path);
void de_recent_add(const char *path, uint8_t icon_kind);
const de_assoc_t *de_assoc_find(const char *path);
void de_assoc_set(const char *ext, const char *runner, const char *label);

bool de_safe_write_text(const char *path, const char *text);
bool de_fs_copy_file(const char *src, const char *dst);
bool de_fs_move_file(const char *src, const char *dst);
bool de_fs_delete_recursive(const char *path);
void de_fs_refresh_storage_stats(void);
void de_fs_notify_mutated(void);

/* slate_gfx.c */
bool de_gfx_ensure_buffers(int w, int h);
void de_gfx_rebuild_wallpaper(void);
void de_gfx_free_buffers(void);
void de_gfx_invalidate_all(void);
void de_gfx_invalidate_rect(int x, int y, int w, int h);
bool de_gfx_is_dirty(void);
void de_gfx_render(int cursor_x, int cursor_y, bool hide_cursor, bool blit_hw);
bool de_gfx_try_fast_fullscreen_present(int cursor_x, int cursor_y, bool hide_cursor);

void de_draw_rect_clip(int x, int y, int w, int h, uint32_t col, int cx0, int cy0, int cx1, int cy1);
void de_draw_rect_outline_clip(int x, int y, int w, int h, uint32_t col, int cx0, int cy0, int cx1, int cy1);
void de_draw_round_rect_clip(int x, int y, int w, int h, uint32_t fill, uint32_t border, int cx0, int cy0, int cx1, int cy1);
void de_draw_box_radius_clip(int x, int y, int w, int h, int radius, uint32_t fill, uint32_t border, int cx0, int cy0, int cx1, int cy1);
void de_draw_shadow_clip(int x, int y, int w, int h, int cx0, int cy0, int cx1, int cy1);
void de_draw_text_clip(int x, int y, const char *str, uint32_t col, int scale, int cx0, int cy0, int cx1, int cy1);
void de_draw_text_maxw_clip(int x, int y, int max_w, const char *str, uint32_t col, int scale, int cx0, int cy0, int cx1, int cy1);
void de_draw_text_aligned_wrapped_clip(int bx, int by, int bw, const char *str,
                                       uint32_t col, uint32_t shadow_col, bool draw_shadow,
                                       uint8_t align, int max_lines, int line_h,
                                       int cx0, int cy0, int cx1, int cy1);
void de_draw_win_btn_glyph_clip(int x, int y, int w, int h, uint8_t kind, bool maximized, uint32_t col,
                                int cx0, int cy0, int cx1, int cy1);
void de_draw_vga_cell_clip(int x, int y, int scale, uint8_t vga_ch, uint32_t fg_col, uint32_t bg_col,
                           bool draw_bg, bool draw_cursor, uint32_t cur_col, bool cur_left_edge,
                           int cx0, int cy0, int cx1, int cy1);
void de_draw_icon_sized_clip(int x, int y, int sz, uint8_t kind, const char *custom_path, int cx0, int cy0, int cx1, int cy1);
void de_draw_icon_target_clip(int x, int y, int sz, const char *target, bool is_dir, uint8_t kind, const char *explicit_path, int cx0, int cy0, int cx1, int cy1);
void de_draw_icon32_clip(int x, int y, uint8_t kind, int cx0, int cy0, int cx1, int cy1);
void de_draw_icon16_clip(int x, int y, uint8_t kind, int cx0, int cy0, int cx1, int cy1);
void de_draw_cursor_bitmap_check(int cx, int cy);

/* slate_explorer.c */
void de_fs_open_dir(const char *path);
void de_fs_open_dir_push(const char *path, bool push_hist);
void de_fs_tick_sync(void);
void de_fs_select(int idx);
void de_fs_activate_selected(void);
void de_fs_draw(const de_win_t *w, bool focused, int cx0, int cy0, int cx1, int cy1);
bool de_fs_on_mouse(int rx, int ry, bool left_pressed, bool right_pressed, int wheel, int w_w, int w_h);
bool de_fs_on_key(uint8_t make, bool shift, bool ctrl, const ipo_key_event_t *kev);

void de_editor_open(const char *path);
void de_editor_draw(const de_win_t *w, bool focused, int cx0, int cy0, int cx1, int cy1);
bool de_editor_on_mouse(int rx, int ry, bool left_pressed, int wheel, int w_w, int w_h);
bool de_editor_on_key(uint8_t make, bool shift, bool ctrl, const ipo_key_event_t *kev);

void de_viewer_open(const char *path);
void de_viewer_draw(const de_win_t *w, bool focused, int cx0, int cy0, int cx1, int cy1);
bool de_viewer_on_mouse(int rx, int ry, bool left_pressed, int wheel, int w_w, int w_h);
bool de_viewer_on_key(uint8_t make, bool shift, bool ctrl, const ipo_key_event_t *kev);

/* slate_start_panel.c */
void de_push_notif(const char *title, const char *msg, uint32_t accent);
void de_start_close(void);
void de_start_update_search(void);
void de_open_ctx_menu(int kind, int idx, wm_window_t *ext, const char *cmd,
                       const char *lbl, uint8_t icon, int mx, int my);
void de_draw_start_menu(int cx0, int cy0, int cx1, int cy1);
void de_draw_panel(int cx0, int cy0, int cx1, int cy1);
void de_draw_flyouts_and_modals(int cx0, int cy0, int cx1, int cy1);
void de_draw_context_menu(int cx0, int cy0, int cx1, int cy1);
void de_draw_lock_screen(int cx0, int cy0, int cx1, int cy1);
bool de_handle_modal_mouse(int mx, int my, bool left_pressed, int wheel);
bool de_handle_modal_key(uint8_t make, bool shift, bool ctrl, const ipo_key_event_t *kev);
bool de_handle_ctx_menu_click(int mx, int my, bool left_pressed);
bool de_handle_start_mouse(int mx, int my, bool left_pressed, bool right_pressed, int wheel);
bool de_handle_start_key(uint8_t make, bool shift, bool ctrl, const ipo_key_event_t *kev);
bool de_handle_flyouts_mouse(int mx, int my, bool left_pressed, int wheel);
bool de_handle_panel_click(int mx, int my, bool left_pressed, bool right_pressed);

/* slate_settings_tools.c */
void de_settings_init(void);
void de_settings_mic_tick(void);
void de_settings_draw(const de_win_t *w, bool focused, int cx0, int cy0, int cx1, int cy1);
bool de_settings_on_mouse(int rx, int ry, bool left_pressed, int wheel, int w_w, int w_h);
bool de_settings_on_key(uint8_t make, bool shift, bool ctrl, const ipo_key_event_t *kev);

void de_mon_draw(const de_win_t *w, bool focused, int cx0, int cy0, int cx1, int cy1);
bool de_mon_on_mouse(int rx, int ry, bool left_pressed, int wheel, int w_w, int w_h);
bool de_mon_on_key(uint8_t make, bool shift, bool ctrl, const ipo_key_event_t *kev);

void de_term_init(void);
void de_term_free(void);
void de_term_enqueue_key(const ipo_key_event_t *kev);
int  de_term_pop_scancode(void);
bool de_term_has_pending_keys(void);
void de_term_mark_dirty(void);
bool de_term_consume_dirty(void);
void de_term_draw(const de_win_t *w, bool focused, int cx0, int cy0, int cx1, int cy1);
bool de_term_on_mouse(int rx, int ry, bool left_pressed, int wheel, int w_w, int w_h);

/* slate_core.c */
void de_open_de_win(int win_idx, const char *opt_arg);
void de_close_de_win(int win_idx);
void de_focus_de_win(int win_idx);
void de_focus_ext_win(wm_window_t *ew);
void de_toggle_maximize_de(int idx);
void de_launch_target(const char *cmd, const char *opt_arg);
void de_show_open_with(const char *path);
void de_show_confirm(int action, const char *title, const char *msg, const char *path);
void de_apply_resolution(int w, int h);
void de_lock_session(void);
void de_logout_session(void);
void de_suspend_to_text_mode(void);
void de_mon_capture_exec(void (*fn)(void));
const char *de_key_string_with_fallback(uint8_t make, bool shift);

int  de_ext_settings_invoke(uint32_t op, uintptr_t a0, uintptr_t a1, uintptr_t a2, uintptr_t a3, void *priv);
uint32_t de_ext_syscall_handler(uint32_t num, uint32_t argc, uint32_t *argv);

#endif /* SLATE_COMMON_H */
