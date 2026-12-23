#include "slate_common.h"

extern void de_mon_capture_char(char c);

/* Patch IDs for dynmod_hook_function / dynmod_restore */
static uint32_t s_patch_term_console     = 0u;
static uint32_t s_patch_wm_comp_tick     = 0u;
static uint32_t s_patch_wm_ap_tick       = 0u;
static uint32_t s_patch_wm_cur_tick      = 0u;
static uint32_t s_patch_wm_render        = 0u;
static uint32_t s_patch_wm_render32      = 0u;
static uint32_t s_patch_wm_pump_kbd      = 0u;
static uint32_t s_patch_wm_start         = 0u;
static uint32_t s_patch_wm_stop          = 0u;
static uint32_t s_patch_vga_mem          = 0u;
static uint32_t s_patch_vga_get_cur      = 0u;
static uint32_t s_patch_vga_set_cur      = 0u;
static uint32_t s_patch_vga_txt_hw       = 0u;
static uint32_t s_patch_vga_scroll       = 0u;
static uint32_t s_patch_kbd_get_sc       = 0u;
static uint32_t s_patch_try_exec         = 0u;
static uint32_t s_patch_km_next          = 0u;
static uint32_t s_patch_km_prev          = 0u;
static uint32_t s_patch_proc_is_fg       = 0u;
static uint32_t s_patch_kbd_focus        = 0u;

static uint32_t s_ext_settings_id        = 0u;
static bool     s_syscall_reg            = false;

static volatile bool s_de_installed      = false;
static volatile bool s_de_booted         = false;
static volatile bool s_de_text_paused    = false;
static volatile bool s_vga_text_restore_active = false;
static volatile bool s_con_mirror_feeding      = false;
static volatile bool s_con_prompt_inited       = false;
static volatile bool s_con_inject_pending      = false;
static volatile bool s_cpu0_in_console_or_exec = false;
static volatile uint16_t *s_hw_vga_mem         = NULL;
static int s_try_exec_depth                    = 0;

typedef struct {
    bool    lctrl;
    bool    rctrl;
    bool    lshift;
    bool    rshift;
    bool    lalt;
    bool    ralt;
    uint8_t ext_state;
} de_mod_track_t;

static de_mod_track_t s_live_mods = {0};
static de_mod_track_t s_term_mods = {0};

static void track_mod_byte(de_mod_track_t *m, uint8_t data) {
    if (!m || data == 0x00u) return;
    if (m->ext_state == 0u) {
        if (data == 0xE0u)      m->ext_state = 1u;
        else if (data == 0xE1u) m->ext_state = 2u;
        else if (data == 0x1Du) m->lctrl = true;
        else if (data == 0x9Du) m->lctrl = false;
        else if (data == 0x2Au) m->lshift = true;
        else if (data == 0xAAu) m->lshift = false;
        else if (data == 0x36u) m->rshift = true;
        else if (data == 0xB6u) m->rshift = false;
        else if (data == 0x38u) m->lalt = true;
        else if (data == 0xB8u) m->lalt = false;
    } else if (m->ext_state == 1u) {
        if (data == 0x1Du)      m->rctrl = true;
        else if (data == 0x9Du) m->rctrl = false;
        else if (data == 0x38u) m->ralt = true;
        else if (data == 0xB8u) m->ralt = false;
        m->ext_state = 0u;
    } else {
        m->ext_state++;
        if (m->ext_state >= 4u) m->ext_state = 0u;
    }
}

static void apply_mod_track(const de_mod_track_t *m) {
    if (!m) return;
    keyboard_set_held_modifiers(m->lctrl, m->rctrl, m->lshift, m->rshift, m->lalt, m->ralt);
}

static ipo_key_decoder_t s_de_decoder = {0};
static bool s_de_decoder_armed = false;

static bool s_prev_left = false;
static bool s_prev_right = false;
static bool s_prev_middle = false;
static bool s_wheel_init = false;
static int32_t s_prev_scroll_pos = 0;
static int  s_prev_ev_mx = -1;
static int  s_prev_ev_my = -1;
static bool s_toast_cleared = true;
static volatile uint32_t s_exec_captured_chars = 0u;

/* Forward declarations */
static void de_terminal_console(void);
static void de_wm_compositor_tick(void);
static void de_wm_ap_service_tick(void);
static void de_wm_cursor_service_tick(void);
static void de_wm_render_frame(int sw, int sh, int cursor_x, int cursor_y, bool blit_hw);
static void de_wm_render_frame32(int sw, int sh, int hw_w, int hw_h,
                                 int cursor_x, int cursor_y, bool blit_hw);
static bool de_wm_pump_keyboard_events(void);
static void de_wm_session_start(void);
static void de_wm_session_stop(void);
static volatile uint16_t *de_vga_get_memory(void);
static uint16_t de_vga_get_cursor_position(void);
static void de_vga_set_cursor(uint16_t offset);
static void de_vga_set_mode_text_hardware(void);
static void de_vga_gfx_scroll_saved_text(void);
static uint8_t de_kbd_get_scancode(void);
static int de_try_execute_command(const char *cmdline);
static void de_keymap_cycle_next(void);
static void de_keymap_cycle_prev(void);
static bool de_process_is_foreground(void);
static bool de_syscall_process_has_kbd_focus(void);

/* ============================================================================
 * Scancode -> Character Fallback & Keyboard Mapping
 * ============================================================================ */

static char sc_to_ascii_fallback(uint8_t sc, bool shift) {
    static const char lower_map[58] = {
        0, 0, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', 0, 0,
        'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', 0, 0,
        'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`', 0, '\\',
        'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0, '*', 0, ' '
    };
    static const char shift_map[58] = {
        0, 0, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', 0, 0,
        'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', 0, 0,
        'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~', 0, '|',
        'Z', 'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?', 0, '*', 0, ' '
    };
    if (sc >= 58u) return 0;
    return shift ? shift_map[sc] : lower_map[sc];
}

const char *de_key_string_with_fallback(uint8_t make, bool shift) {
    static char s_fb[2];
    const char *k = keyboard_get_key_string(make);
    if (k && k[0]) return k;
    char c = sc_to_ascii_fallback(make, shift);
    if (!c) return NULL;
    s_fb[0] = c; s_fb[1] = '\0';
    return s_fb;
}

/* ============================================================================
 * Kernel WM Function Hook Installation & Display Control
 * ============================================================================ */

static int install_wm_hooks(void) {
    if (!s_patch_wm_comp_tick) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&wm_compositor_tick,
                                   (uint32_t)(uintptr_t)&de_wm_compositor_tick,
                                   &s_patch_wm_comp_tick, 0u);
    }
    if (!s_patch_wm_ap_tick) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&wm_independent_service_tick_from_ap,
                                   (uint32_t)(uintptr_t)&de_wm_ap_service_tick,
                                   &s_patch_wm_ap_tick, 0u);
    }
    if (!s_patch_wm_cur_tick) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&wm_cursor_service_tick,
                                   (uint32_t)(uintptr_t)&de_wm_cursor_service_tick,
                                   &s_patch_wm_cur_tick, 0u);
    }
    if (!s_patch_wm_render) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&wm_render_frame,
                                   (uint32_t)(uintptr_t)&de_wm_render_frame,
                                   &s_patch_wm_render, 0u);
    }
    if (!s_patch_wm_render32) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&wm_render_frame32,
                                   (uint32_t)(uintptr_t)&de_wm_render_frame32,
                                   &s_patch_wm_render32, 0u);
    }
    if (!s_patch_wm_pump_kbd) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&wm_pump_keyboard_events,
                                   (uint32_t)(uintptr_t)&de_wm_pump_keyboard_events,
                                   &s_patch_wm_pump_kbd, 0u);
    }
    if (!s_patch_wm_start) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&wm_session_start,
                                   (uint32_t)(uintptr_t)&de_wm_session_start,
                                   &s_patch_wm_start, 0u);
    }
    if (!s_patch_wm_stop) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&wm_session_stop,
                                   (uint32_t)(uintptr_t)&de_wm_session_stop,
                                   &s_patch_wm_stop, 0u);
    }
    if (!s_patch_vga_mem) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&vga_get_memory,
                                   (uint32_t)(uintptr_t)&de_vga_get_memory,
                                   &s_patch_vga_mem, 0u);
    }
    if (!s_patch_vga_get_cur) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&vga_get_cursor_position,
                                   (uint32_t)(uintptr_t)&de_vga_get_cursor_position,
                                   &s_patch_vga_get_cur, 0u);
    }
    if (!s_patch_vga_set_cur) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&vga_set_cursor,
                                   (uint32_t)(uintptr_t)&de_vga_set_cursor,
                                   &s_patch_vga_set_cur, 0u);
    }
    if (!s_patch_vga_txt_hw) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&vga_set_mode_text_hardware,
                                   (uint32_t)(uintptr_t)&de_vga_set_mode_text_hardware,
                                   &s_patch_vga_txt_hw, 0u);
    }
    if (!s_patch_vga_scroll) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&vga_gfx_scroll_saved_text,
                                   (uint32_t)(uintptr_t)&de_vga_gfx_scroll_saved_text,
                                   &s_patch_vga_scroll, 0u);
    }
    if (!s_patch_kbd_get_sc) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&keyboard_get_scancode,
                                   (uint32_t)(uintptr_t)&de_kbd_get_scancode,
                                   &s_patch_kbd_get_sc, 0u);
    }
    if (!s_patch_try_exec) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&try_execute_command,
                                   (uint32_t)(uintptr_t)&de_try_execute_command,
                                   &s_patch_try_exec, 0u);
    }
    if (!s_patch_km_next) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&dynamic_keymap_cycle_next,
                                   (uint32_t)(uintptr_t)&de_keymap_cycle_next,
                                   &s_patch_km_next, 0u);
    }
    if (!s_patch_km_prev) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&dynamic_keymap_cycle_prev,
                                   (uint32_t)(uintptr_t)&de_keymap_cycle_prev,
                                   &s_patch_km_prev, 0u);
    }
    if (!s_patch_proc_is_fg) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&process_is_foreground,
                                   (uint32_t)(uintptr_t)&de_process_is_foreground,
                                   &s_patch_proc_is_fg, 0u);
    }
    if (!s_patch_kbd_focus) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&syscall_process_has_kbd_focus,
                                   (uint32_t)(uintptr_t)&de_syscall_process_has_kbd_focus,
                                   &s_patch_kbd_focus, 0u);
    }
    return 0;
}

static void remove_wm_hooks(void) {
    if (s_patch_kbd_focus)    { (void)dynmod_restore(s_patch_kbd_focus, 0u);    s_patch_kbd_focus = 0u; }
    if (s_patch_proc_is_fg)   { (void)dynmod_restore(s_patch_proc_is_fg, 0u);   s_patch_proc_is_fg = 0u; }
    if (s_patch_km_prev)      { (void)dynmod_restore(s_patch_km_prev, 0u);      s_patch_km_prev = 0u; }
    if (s_patch_km_next)      { (void)dynmod_restore(s_patch_km_next, 0u);      s_patch_km_next = 0u; }
    if (s_patch_try_exec)     { (void)dynmod_restore(s_patch_try_exec, 0u);     s_patch_try_exec = 0u; }
    if (s_patch_kbd_get_sc)   { (void)dynmod_restore(s_patch_kbd_get_sc, 0u);   s_patch_kbd_get_sc = 0u; }
    if (s_patch_vga_scroll)   { (void)dynmod_restore(s_patch_vga_scroll, 0u);   s_patch_vga_scroll = 0u; }
    if (s_patch_vga_txt_hw)   { (void)dynmod_restore(s_patch_vga_txt_hw, 0u);   s_patch_vga_txt_hw = 0u; }
    if (s_patch_vga_set_cur)  { (void)dynmod_restore(s_patch_vga_set_cur, 0u);  s_patch_vga_set_cur = 0u; }
    if (s_patch_vga_get_cur)  { (void)dynmod_restore(s_patch_vga_get_cur, 0u);  s_patch_vga_get_cur = 0u; }
    if (s_patch_vga_mem)      { (void)dynmod_restore(s_patch_vga_mem, 0u);      s_patch_vga_mem = 0u; }
    if (s_patch_wm_comp_tick) { (void)dynmod_restore(s_patch_wm_comp_tick, 0u); s_patch_wm_comp_tick = 0u; }
    if (s_patch_wm_ap_tick)   { (void)dynmod_restore(s_patch_wm_ap_tick, 0u);   s_patch_wm_ap_tick = 0u; }
    if (s_patch_wm_cur_tick)  { (void)dynmod_restore(s_patch_wm_cur_tick, 0u);  s_patch_wm_cur_tick = 0u; }
    if (s_patch_wm_render)    { (void)dynmod_restore(s_patch_wm_render, 0u);    s_patch_wm_render = 0u; }
    if (s_patch_wm_render32)  { (void)dynmod_restore(s_patch_wm_render32, 0u);  s_patch_wm_render32 = 0u; }
    if (s_patch_wm_pump_kbd)  { (void)dynmod_restore(s_patch_wm_pump_kbd, 0u);  s_patch_wm_pump_kbd = 0u; }
    if (s_patch_wm_start)     { (void)dynmod_restore(s_patch_wm_start, 0u);     s_patch_wm_start = 0u; }
    if (s_patch_wm_stop)      { (void)dynmod_restore(s_patch_wm_stop, 0u);      s_patch_wm_stop = 0u; }
}

void de_apply_resolution(int w, int h) {
    if (w < 640 || h < 480) return;
    if (!vga_gfx_set_mode_ex(w, h, 32)) {
        de_push_notif(TR("notif.display", "Display"),
                      TR("notif.mode_unsupported", "Mode not supported by adapter"), T_COL(red));
        return;
    }
    volatile void *hw_fb = NULL;
    int hw_w = 0, hw_h = 0, hw_bpp = 0;
    if (vga_gfx_get_hw_fb_info_ex(&hw_fb, &hw_w, &hw_h, &hw_bpp, NULL) && hw_w >= 640 && hw_h >= 400) {
        w = hw_w; h = hw_h;
    }
    wm_set_logical_size(w, h);
    mouse_set_bounds(w, h);
    g_de.fb_w = w;
    g_de.fb_h = h;
    (void)de_gfx_ensure_buffers(w, h);

    /* Keep open windows inside updated work area */
    int wx = 0, wy = 0, ww = w, wh = h;
    de_work_area(&wx, &wy, &ww, &wh);
    for (int i = 0; i < DE_WIN_COUNT; i++) {
        de_win_t *dw = &g_de.wins[i];
        if (dw->maximized) {
            dw->x = wx + 4;
            dw->y = wy + 4;
            dw->w = ww - 8;
            dw->h = wh - 8;
        } else {
            if (dw->x + dw->w > wx + ww) dw->x = wx + ww - dw->w;
            if (dw->x < wx + 4) dw->x = wx + 4;
            if (dw->y + dw->h > wy + wh) dw->y = wy + wh - dw->h;
            if (dw->y < wy + 4) dw->y = wy + 4;
        }
    }
    de_gfx_invalidate_all();
}

static bool de_activate_desktop_mode(void) {
    remove_wm_hooks();

    int tw = 1280, th = 720;
    if (!vga_gfx_set_mode_ex(1280, 720, 32)) {
        if (vga_gfx_set_mode_ex(1024, 768, 32)) { tw = 1024; th = 768; }
        else if (vga_gfx_set_mode_ex(800, 600, 32)) { tw = 800; th = 600; }
        else return false;
    }

    if (!wm_session_active()) wm_session_start();
    else if (!vga_is_graphics_mode()) vga_set_mode_13h_hardware();

    volatile void *hw_fb = NULL;
    int hw_w = 0, hw_h = 0, hw_bpp = 0;
    if (vga_gfx_get_hw_fb_info_ex(&hw_fb, &hw_w, &hw_h, &hw_bpp, NULL) && hw_w >= 640 && hw_h >= 400) {
        tw = hw_w; th = hw_h;
    }

    wm_set_logical_size(tw, th);
    mouse_set_bounds(tw, th);
    keyboard_flush_queue();
    keyboard_flush_hardware();

    g_de.fb_w = tw;
    g_de.fb_h = th;
    g_de.gfx_active = de_gfx_ensure_buffers(tw, th);
    g_de.boot_ms = timer_millis();

    install_wm_hooks();
    s_de_text_paused = false;
    s_de_booted = true;
    de_gfx_invalidate_all();

    mouse_state_t ms;
    mouse_get_state(&ms);
    g_de.virt_mx = ms.x;
    g_de.virt_my = ms.y;
    g_de.last_hw_mx = ms.x;
    g_de.last_hw_my = ms.y;
    g_de.ptr_init = true;
    s_prev_scroll_pos = ms.scroll_pos;
    s_wheel_init = true;

    de_gfx_render(g_de.virt_mx, g_de.virt_my, false, true);
    serial_printf("[slate] Active Slate Desktop %dx%d 32bpp (pins: desk=%d panel=%d apps=%d)\n",
                  tw, th, g_de.desk_pin_count, g_de.panel_pin_count, g_de.app_count);
    return true;
}

void de_suspend_to_text_mode(void) {
    de_cfg_save();
    remove_wm_hooks();
    if (wm_session_active()) wm_session_stop();
    s_de_text_paused = true;
    g_de.gfx_active = false;
    g_de.start_open = false;
    g_de.ctx.open = false;
    g_de.modal_kind = DE_MODAL_NONE;
    s_wheel_init = false;
    serial_printf("[slate] Suspended to text console\n");
}

void de_lock_session(void) {
    g_de.locked = true;
    de_edit_clear(&g_de.lock_input, &g_de.lock_input_len, &g_de.lock_input_cap);
    g_de.lock_bad_pin = false;
    g_de.start_open = false;
    g_de.ctx.open = false;
    g_de.notif_open = false;
    g_de.quick_open = false;
    g_de.clock_flyout_open = false;
    de_gfx_invalidate_all();
    serial_printf("[slate] Session locked\n");
}

void de_logout_session(void) {
    de_cfg_save();
    for (int k = 0; k < DE_WIN_COUNT; k++) g_de.wins[k].open = false;
    for (wm_window_t *ew = wm_head; ew; ew = ew->next) de_close_ext_win(ew);
    de_suspend_to_text_mode();
}

void de_show_confirm(int action, const char *title, const char *msg, const char *path) {
    g_de.modal_kind = DE_MODAL_CONFIRM;
    g_de.modal_action = action;
    (void)de_set_str(&g_de.modal_title, title ? title : TR("dlg.confirm", "Confirmation"));
    (void)de_set_str(&g_de.modal_msg, msg ? msg : "");
    (void)de_set_str(&g_de.modal_path, path ? path : "");
    de_gfx_invalidate_all();
}

void de_show_open_with(const char *path) {
    de_catalog_scan_apps(false);
    g_de.modal_kind = DE_MODAL_OPEN_WITH;
    g_de.modal_scroll = 0;
    g_de.modal_sel = 0;
    g_de.modal_remember = false;
    (void)de_set_str(&g_de.modal_path, path ? path : "");
    de_gfx_invalidate_all();
}

/* ============================================================================
 * Window Manager Stacking, Focus & Unified Target Execution
 * ============================================================================ */

void de_focus_de_win(int win_idx) {
    if (win_idx < 0 || win_idx >= DE_WIN_COUNT) return;
    g_de.all_minimized = false;
    g_de.wins[win_idx].minimized = false;
    g_de.active_de_win = win_idx;
    g_de.de_top_focus = true;

    /* Move win_idx to top (z_order[DE_WIN_COUNT - 1]) preserving relative order */
    int pos = -1;
    for (int i = 0; i < DE_WIN_COUNT; i++) {
        if (g_de.z_order[i] == win_idx) { pos = i; break; }
    }
    if (pos >= 0 && pos < DE_WIN_COUNT - 1) {
        for (int i = pos; i + 1 < DE_WIN_COUNT; i++) g_de.z_order[i] = g_de.z_order[i + 1];
        g_de.z_order[DE_WIN_COUNT - 1] = win_idx;
    }
    de_gfx_invalidate_all();
}

void de_open_de_win(int win_idx, const char *opt_arg) {
    if (win_idx < 0 || win_idx >= DE_WIN_COUNT) return;
    de_win_t *w = &g_de.wins[win_idx];
    int wx = 0, wy = 0, max_w = (g_de.fb_w > 120) ? g_de.fb_w : 1280;
    int max_h = (g_de.fb_h > 120) ? g_de.fb_h : 720;
    de_work_area(&wx, &wy, &max_w, &max_h);

    if (!w->open) {
        w->open = true;
        w->minimized = false;
        w->maximized = false;
        w->fullscreen = false;
        if (win_idx == DE_WIN_FILES) {
            w->w = (max_w >= 1000) ? 840 : (max_w - 40);
            w->h = (max_h >= 600) ? 510 : (max_h - 30);
            w->x = wx + 120; w->y = wy + 44;
            (void)de_str_set_fmt(&w->title, "%s - %s", TR("win.files", "Files"), DE_S(g_de.fs_cwd));
        } else if (win_idx == DE_WIN_TERM) {
            w->w = (max_w >= 800) ? 660 : (max_w - 40);
            w->h = (max_h >= 500) ? 444 : (max_h - 30);
            w->x = wx + 260; w->y = wy + 96;
            (void)de_str_set_fmt(&w->title, "%s - IPO_OS", TR("win.terminal", "Terminal"));
        } else if (win_idx == DE_WIN_SETTINGS) {
            w->w = (max_w >= 960) ? 760 : (max_w - 40);
            w->h = (max_h >= 560) ? 470 : (max_h - 40);
            w->x = wx + 180; w->y = wy + 60;
            (void)de_str_set_fmt(&w->title, "%s - Slate", TR("win.settings", "Settings"));
        } else if (win_idx == DE_WIN_MON) {
            w->w = (max_w >= 920) ? 680 : (max_w - 60);
            w->h = (max_h >= 520) ? 410 : (max_h - 60);
            w->x = wx + 220; w->y = wy + 80;
            (void)de_str_set_fmt(&w->title, "%s - Slate", TR("win.monitor", "System Monitor"));
        } else if (win_idx == DE_WIN_EDITOR) {
            w->w = (max_w >= 920) ? 700 : (max_w - 60);
            w->h = (max_h >= 520) ? 440 : (max_h - 60);
            w->x = wx + 240; w->y = wy + 72;
            if (!w->title || !w->title[0]) (void)de_str_set_fmt(&w->title, "%s", TR("win.editor", "DraftPad"));
        } else {
            w->w = 540; w->h = 390; w->x = wx + 300; w->y = wy + 88;
            if (!w->title || !w->title[0]) (void)de_str_set_fmt(&w->title, "%s", TR("win.viewer", "PixView"));
        }
        if (w->x + w->w > wx + max_w - 8) w->x = wx + max_w - w->w - 8;
        if (w->x < wx + 8) w->x = wx + 8;
        if (w->y + w->h > wy + max_h - 8) w->y = wy + max_h - w->h - 8;
        if (w->y < wy + 8) w->y = wy + 8;
    }

    if (win_idx == DE_WIN_FILES && opt_arg && opt_arg[0]) {
        de_fs_open_dir_push(opt_arg, true);
    } else if (win_idx == DE_WIN_TERM && opt_arg && opt_arg[0]) {
        struct ipo_inode st;
        if (ipo_fs_stat(opt_arg, &st) && (st.mode & IPO_INODE_TYPE_DIR) != 0) {
            char *nc = de_norm_path_alloc(opt_arg);
            if (nc) {
                const char *cur = terminal_get_cwd();
                if (!cur || strcmp(cur, nc) != 0) {
                    char *cd_cmd = de_str_fmt("cd \"%s\"", nc);
                    if (cd_cmd) {
                        terminal_inject_input(cd_cmd, true);
                        s_con_inject_pending = true;
                        kfree(cd_cmd);
                    }
                }
                kfree(nc);
            }
        }
    }
    de_focus_de_win(win_idx);
}

void de_close_de_win(int win_idx) {
    if (win_idx < 0 || win_idx >= DE_WIN_COUNT) return;
    g_de.wins[win_idx].open = false;
    g_de.wins[win_idx].minimized = false;
    g_de.wins[win_idx].fullscreen = false;
    if (g_de.active_de_win == win_idx) {
        g_de.active_de_win = -1;
        for (int zi = DE_WIN_COUNT - 1; zi >= 0; zi--) {
            int k = g_de.z_order[zi];
            if (k >= 0 && k < DE_WIN_COUNT && g_de.wins[k].open && !g_de.wins[k].minimized) {
                g_de.active_de_win = k;
                break;
            }
        }
        if (g_de.active_de_win == -1 && wm_get_focused() != NULL) g_de.de_top_focus = false;
    }
    de_gfx_invalidate_all();
}

void de_focus_ext_win(wm_window_t *ew) {
    if (!ew) return;
    g_de.all_minimized = false;
    ew->minimized = false;
    wm_set_focus(ew);
    g_de.de_top_focus = false;
    de_gfx_invalidate_all();
}

void de_toggle_maximize_de(int idx) {
    de_win_t *w = &g_de.wins[idx];
    if (!w->open) return;
    w->fullscreen = false;
    if (!w->maximized) {
        int wx = 0, wy = 0, ww = g_de.fb_w, wh = g_de.fb_h;
        de_work_area(&wx, &wy, &ww, &wh);
        w->saved_x = w->x; w->saved_y = w->y; w->saved_w = w->w; w->saved_h = w->h;
        w->x = wx + 4; w->y = wy + 4; w->w = ww - 8; w->h = wh - 8;
        w->maximized = true;
    } else {
        w->x = w->saved_x; w->y = w->saved_y; w->w = w->saved_w; w->h = w->saved_h;
        w->maximized = false;
    }
    de_gfx_invalidate_all();
}

void de_launch_target(const char *cmd, const char *opt_arg) {
    if (!cmd || !cmd[0]) return;
    de_start_close();
    g_de.ctx.open = false;
    de_catalog_record_launch(cmd);

    if (strcmp(cmd, "builtin:files") == 0)    { de_open_de_win(DE_WIN_FILES, opt_arg); return; }
    if (strcmp(cmd, "builtin:terminal") == 0) { de_open_de_win(DE_WIN_TERM, opt_arg); return; }
    if (strcmp(cmd, "builtin:settings") == 0) { de_open_de_win(DE_WIN_SETTINGS, opt_arg); return; }
    if (strcmp(cmd, "builtin:monitor") == 0)  { de_open_de_win(DE_WIN_MON, opt_arg); return; }
    if (strcmp(cmd, "builtin:editor") == 0)   { de_editor_open(opt_arg); return; }
    if (strcmp(cmd, "builtin:viewer") == 0)   { de_viewer_open(opt_arg); return; }

    /* If external file/dir clicked directly, route directories cleanly */
    struct ipo_inode st;
    bool path_exists = (cmd[0] == '/') && ipo_fs_stat(cmd, &st);
    if (opt_arg == NULL && path_exists && (st.mode & IPO_INODE_TYPE_DIR) != 0) {
        de_open_de_win(DE_WIN_FILES, cmd);
        return;
    }

    bool quote_cmd = path_exists || (cmd[0] == '/' && strchr(cmd, ' ') != NULL);
    if (opt_arg && opt_arg[0]) {
        (void)de_str_set_fmt(&g_de.pending_cmd, quote_cmd ? "\"%s\" \"%s\"" : "%s \"%s\"", cmd, opt_arg);
    } else if (quote_cmd) {
        (void)de_str_set_fmt(&g_de.pending_cmd, "\"%s\"", cmd);
    } else {
        (void)de_set_str(&g_de.pending_cmd, cmd);
    }
    g_de.pending_capture = true;
    g_de.pending_exec = true;
    de_gfx_invalidate_all();
}

/* ============================================================================
 * Settings Provider Extension API ("ipo.de.settings" + Syscall 0x2250)
 * ============================================================================ */

static de_ext_provider_t *find_provider_by_id(uint32_t id) {
    for (int i = 0; i < g_de.provider_count; i++) {
        if (g_de.providers[i].active && g_de.providers[i].id == id) return &g_de.providers[i];
    }
    return NULL;
}

static de_ext_provider_t *find_provider_by_tab(const char *tab_id) {
    for (int i = 0; i < g_de.provider_count; i++) {
        if (g_de.providers[i].active && strcmp(DE_S(g_de.providers[i].tab_id), tab_id) == 0) return &g_de.providers[i];
    }
    return NULL;
}

static uint32_t register_settings_tab_internal(const ipo_de_settings_tab_t *tab) {
    if (!tab || tab->magic != IPO_DE_SETTINGS_ABI_MAGIC || tab->version != IPO_DE_SETTINGS_ABI_VERSION) return 0u;
    if (!tab->tab_id[0]) return 0u;

    de_ext_provider_t *p = find_provider_by_tab(tab->tab_id);
    if (!p) {
        for (int i = 0; i < g_de.provider_count; i++) {
            if (!g_de.providers[i].active) { p = &g_de.providers[i]; break; }
        }
    }
    if (!p) {
        if (g_de.provider_count >= g_de.provider_cap) {
            int ncap = g_de.provider_cap > 0 ? g_de.provider_cap * 2 : 8;
            de_ext_provider_t *np = (de_ext_provider_t *)krealloc(
                g_de.providers, (size_t)ncap * sizeof(de_ext_provider_t));
            if (!np) return 0u;
            memset(np + g_de.provider_cap, 0, (size_t)(ncap - g_de.provider_cap) * sizeof(de_ext_provider_t));
            g_de.providers = np; g_de.provider_cap = ncap;
        }
        p = &g_de.providers[g_de.provider_count++];
    }
    if (p->items) { kfree(p->items); p->items = NULL; p->item_count = 0; p->item_cap = 0; }
    if (p->ev_queue) { kfree(p->ev_queue); p->ev_queue = NULL; p->ev_count = 0; p->ev_cap = 0; }
    p->active = true;
    p->id = ++g_de.provider_id_seq;
    p->owner_pid = tab->owner_pid;
    (void)de_set_str(&p->tab_id, tab->tab_id);
    (void)de_set_str(&p->title, tab->title[0] ? tab->title : tab->tab_id);
    (void)de_set_str(&p->subtitle, tab->subtitle);
    p->on_change = tab->on_change;
    p->on_refresh = tab->on_refresh;
    p->ctx = tab->ctx;
    de_gfx_invalidate_all();
    return p->id;
}

static int add_settings_item_internal(uint32_t pid_id, const ipo_de_settings_item_t *item) {
    if (!item || !item->key[0]) return -1;
    de_ext_provider_t *p = find_provider_by_id(pid_id);
    if (!p) return -1;
    for (int i = 0; i < p->item_count; i++) {
        if (strcmp(p->items[i].spec.key, item->key) == 0) {
            p->items[i].spec = *item;
            return 0;
        }
    }
    if (p->item_count >= p->item_cap) {
        int ncap = p->item_cap > 0 ? p->item_cap * 2 : 8;
        de_ext_item_t *ni = (de_ext_item_t *)krealloc(p->items, (size_t)ncap * sizeof(de_ext_item_t));
        if (!ni) return -1;
        p->items = ni; p->item_cap = ncap;
    }
    de_ext_item_t *slot = &p->items[p->item_count++];
    slot->spec = *item;
    slot->changed = false;
    de_gfx_invalidate_all();
    return 0;
}

int de_ext_settings_invoke(uint32_t op, uintptr_t a0, uintptr_t a1, uintptr_t a2, uintptr_t a3, void *priv) {
    (void)priv; (void)a3;
    switch (op) {
    case IPO_DE_SET_OP_PING:
        return (int)IPO_DE_SETTINGS_ABI_VERSION;
    case IPO_DE_SET_OP_REGISTER_TAB:
        return (int)register_settings_tab_internal((const ipo_de_settings_tab_t *)a0);
    case IPO_DE_SET_OP_UNREGISTER: {
        de_ext_provider_t *p = find_provider_by_id((uint32_t)a0);
        if (!p) return -1;
        p->active = false;
        if (p->items) { kfree(p->items); p->items = NULL; p->item_count = 0; p->item_cap = 0; }
        if (p->ev_queue) { kfree(p->ev_queue); p->ev_queue = NULL; p->ev_count = 0; p->ev_cap = 0; }
        de_gfx_invalidate_all();
        return 0;
    }
    case IPO_DE_SET_OP_ADD_ITEM:
        return add_settings_item_internal((uint32_t)a0, (const ipo_de_settings_item_t *)a1);
    case IPO_DE_SET_OP_SET_VALUE: {
        de_ext_provider_t *p = find_provider_by_id((uint32_t)a0);
        const char *key = (const char *)a1;
        if (!p || !key) return -1;
        for (int i = 0; i < p->item_count; i++) {
            if (strcmp(p->items[i].spec.key, key) == 0) {
                p->items[i].spec.int_val = (int32_t)a2;
                if (a3) de_strlcpy(p->items[i].spec.str_val, (const char *)a3, sizeof(p->items[i].spec.str_val));
                de_gfx_invalidate_all();
                return 0;
            }
        }
        return -1;
    }
    default:
        return -1;
    }
}

uint32_t de_ext_syscall_handler(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 1u || !argv) return 0xFFFFFFFFu;
    uint32_t op = argv[0];
    if (op == IPO_DE_SET_OP_PING) return IPO_DE_SETTINGS_ABI_VERSION;
    if (op == IPO_DE_SET_OP_REGISTER_TAB && argc >= 2u) {
        const ipo_de_settings_tab_t *ut = (const ipo_de_settings_tab_t *)(uintptr_t)argv[1];
        if (!ipo_syscall_user_buf_ok(ut, sizeof(*ut))) return 0u;
        ipo_de_settings_tab_t kt = *ut;
        kt.on_change = NULL;
        kt.on_refresh = NULL;
        kt.ctx = NULL;
        return register_settings_tab_internal(&kt);
    }
    if (op == IPO_DE_SET_OP_UNREGISTER && argc >= 2u) {
        return (uint32_t)de_ext_settings_invoke(IPO_DE_SET_OP_UNREGISTER, argv[1], 0u, 0u, 0u, NULL);
    }
    if (op == IPO_DE_SET_OP_ADD_ITEM && argc >= 3u) {
        const ipo_de_settings_item_t *ui = (const ipo_de_settings_item_t *)(uintptr_t)argv[2];
        if (!ipo_syscall_user_buf_ok(ui, sizeof(*ui))) return 0xFFFFFFFFu;
        return (uint32_t)add_settings_item_internal(argv[1], ui);
    }
    if (op == IPO_DE_SET_OP_GET_VALUE && argc >= 5u) {
        const char *ukey = (const char *)(uintptr_t)argv[2];
        int32_t *u_iv = (int32_t *)(uintptr_t)argv[3];
        char *u_sv = (char *)(uintptr_t)argv[4];
        if (!ipo_syscall_user_str_ok(ukey)) return 0xFFFFFFFFu;
        de_ext_provider_t *p = find_provider_by_id(argv[1]);
        if (!p) return 0xFFFFFFFFu;
        for (int i = 0; i < p->item_count; i++) {
            if (strcmp(p->items[i].spec.key, ukey) == 0) {
                if (u_iv && ipo_syscall_user_buf_ok(u_iv, sizeof(int32_t))) *u_iv = p->items[i].spec.int_val;
                if (u_sv && ipo_syscall_user_buf_ok(u_sv, 64u)) de_strlcpy(u_sv, p->items[i].spec.str_val, 64u);
                return 0u;
            }
        }
        return 0xFFFFFFFFu;
    }
    if (op == IPO_DE_SET_OP_POLL_EVENT && argc >= 3u) {
        ipo_de_settings_event_t *uev = (ipo_de_settings_event_t *)(uintptr_t)argv[2];
        if (!ipo_syscall_user_buf_ok(uev, sizeof(*uev))) return 0xFFFFFFFFu;
        de_ext_provider_t *p = find_provider_by_id(argv[1]);
        if (!p || p->ev_count <= 0) return 0u;
        *uev = p->ev_queue[0];
        for (int i = 1; i < p->ev_count; i++) p->ev_queue[i - 1] = p->ev_queue[i];
        p->ev_count--;
        return 1u;
    }
    return 0xFFFFFFFFu;
}

/* ============================================================================
 * Telemetry, Autostart Trigger & Animations
 * ============================================================================ */

static void de_refresh_tray_telemetry(void) {
    uint32_t now = timer_millis();
    int px = 0, py = 0, pw = 0, ph = 0;
    de_get_panel_rect(&px, &py, &pw, &ph);
    int wx = 0, wy = 0, ww = g_de.fb_w, wh = g_de.fb_h;
    de_work_area(&wx, &wy, &ww, &wh);

    if (g_de.fps_window_start_ms == 0u) g_de.fps_window_start_ms = now;
    if ((uint32_t)(now - g_de.fps_window_start_ms) >= 1000u) {
        uint32_t new_fps = g_de.fps_frames;
        g_de.fps_frames = 0u;
        g_de.fps_window_start_ms = now;
        if (new_fps != g_de.fps_value) {
            g_de.fps_value = new_fps;
            if (g_de.cfg.show_fps_tray) {
                de_gfx_invalidate_rect(px + pw - 370, py, 370, ph);
            }
        }
    }

    /* Non-blocking smooth Start animation step & transient toast expiration */
    if ((uint32_t)(now - g_de.last_ui_tick_ms) >= 16u) {
        g_de.last_ui_tick_ms = now;
        if (g_de.start_open && g_de.cfg.anim_enabled && g_de.start_anim < 1.0f) {
            g_de.start_anim += 0.25f;
            if (g_de.start_anim >= 1.0f) g_de.start_anim = 1.0f;
            de_gfx_invalidate_rect(wx, wy, ww, wh);
        }
        if (g_de.notif_count > 0 && !g_de.notif_open) {
            bool active = ((uint32_t)(now - g_de.notifs[0].timestamp_ms) < 3500u);
            if (!active && !s_toast_cleared) {
                s_toast_cleared = true;
                de_gfx_invalidate_rect(g_de.fb_w - 280, wy + 8, 270, 62);
            } else if (active) {
                s_toast_cleared = false;
            }
        }
    }

    if ((uint32_t)(now - g_de.last_clock_poll_ms) >= 250u) {
        g_de.last_clock_poll_ms = now;
        rtc_poll();

        char tbuf[24], dbuf[24];
        memset(tbuf, 0, sizeof(tbuf));
        memset(dbuf, 0, sizeof(dbuf));
        if (rtc_format_buf("HH:MM:SS", tbuf, sizeof(tbuf)) >= 0 && tbuf[0] >= '0' && tbuf[0] <= '9') {
            tbuf[8] = '\0';
            if (strcmp(tbuf, g_de.clock_str) != 0) {
                de_strlcpy(g_de.clock_str, tbuf, sizeof(g_de.clock_str));
                de_gfx_invalidate_rect(px + pw - 160, py, 160, ph);
            }
        }
        if (rtc_format_buf("DD.MM.YYYY", dbuf, sizeof(dbuf)) >= 0 && dbuf[0] >= '0' && dbuf[0] <= '9') {
            dbuf[10] = '\0';
            if (strcmp(dbuf, g_de.date_str) != 0) {
                de_strlcpy(g_de.date_str, dbuf, sizeof(g_de.date_str));
                de_gfx_invalidate_rect(px + pw - 160, py, 160, ph);
            }
        }

        const char *kname = dynamic_keymap_get_name();
        if (!kname || !kname[0]) kname = "EN";
        char kshort[8];
        if (de_strcasecmp(kname, "English") == 0) de_strlcpy(kshort, "EN", sizeof(kshort));
        else if (de_strcasestr(kname, "Russian")) de_strlcpy(kshort, "RU", sizeof(kshort));
        else if (de_strcasestr(kname, "Ukrain")) de_strlcpy(kshort, "UA", sizeof(kshort));
        else de_strlcpy(kshort, kname, sizeof(kshort));
        if (strcmp(kshort, g_de.lang_str) != 0) {
            de_strlcpy(g_de.lang_str, kshort, sizeof(g_de.lang_str));
            de_gfx_invalidate_rect(px + pw - 260, py, 120, ph);
        }

        de_fs_tick_sync();
        de_settings_mic_tick();
        if (terminal_is_input_locked() && g_de.wins[DE_WIN_TERM].open && !g_de.wins[DE_WIN_TERM].minimized) {
            de_term_mark_dirty();
        }
    }

    /* Trigger saved Autostart apps slightly after initial desktop render */
    if (!g_de.autostart_done && (uint32_t)(now - g_de.boot_ms) >= 600u) {
        g_de.autostart_done = true;
        for (int i = 0; i < g_de.app_count; i++) {
            if (g_de.apps[i].autostart && g_de.apps[i].exec_cmd[0]) {
                de_launch_target(g_de.apps[i].exec_cmd, NULL);
                break; /* Run cleanly sequentially via pending queue */
            }
        }
    }
}

static bool de_is_cursor_hidden_at(int cx, int cy) {
    if (g_de.locked || g_de.drag_kind != 0 || g_de.de_top_focus ||
        g_de.start_open || g_de.ctx.open || g_de.modal_kind != DE_MODAL_NONE) {
        return false;
    }
    wm_window_t *fw = wm_get_focused();
    if (!fw || fw->minimized || !fw->cursor_hidden || !de_ext_win_visible(fw)) return false;
    return (cx >= (int)fw->x && cx < (int)fw->x + (int)fw->w &&
            cy >= (int)fw->y && cy < (int)fw->y + (int)fw->h);
}

/* ============================================================================
 * Hotkey Window Cycling, Maximize & Close
 * ============================================================================ */

static void de_cycle_all_windows(bool reverse) {
    void *ptrs[32];
    int types[32];
    int n = 0;
    for (int k = 0; k < DE_WIN_COUNT && n < 32; k++) {
        if (g_de.wins[k].open) { ptrs[n] = (void *)(uintptr_t)k; types[n] = 0; n++; }
    }
    for (wm_window_t *ew = wm_head; ew && n < 32; ew = ew->next) {
        if (!de_ext_win_visible(ew)) continue;
        ptrs[n] = ew; types[n] = 1; n++;
    }
    if (n == 0) return;

    int cur = -1;
    wm_window_t *fw = wm_get_focused();
    for (int i = 0; i < n; i++) {
        if (g_de.de_top_focus && types[i] == 0 && (int)(uintptr_t)ptrs[i] == g_de.active_de_win) { cur = i; break; }
        if (!g_de.de_top_focus && types[i] == 1 && ptrs[i] == fw) { cur = i; break; }
    }
    int nxt = (cur < 0) ? 0 : (reverse ? ((cur - 1 + n) % n) : ((cur + 1) % n));
    if (types[nxt] == 0) de_focus_de_win((int)(uintptr_t)ptrs[nxt]);
    else de_focus_ext_win((wm_window_t *)ptrs[nxt]);
}

static void de_toggle_fullscreen_active(void) {
    if (g_de.de_top_focus && g_de.active_de_win >= 0 && g_de.wins[g_de.active_de_win].open) {
        de_win_t *w = &g_de.wins[g_de.active_de_win];
        w->fullscreen = !w->fullscreen;
        if (w->fullscreen) {
            w->fs_x = w->x; w->fs_y = w->y; w->fs_w = w->w; w->fs_h = w->h;
            w->x = 0; w->y = 0; w->w = g_de.fb_w; w->h = g_de.fb_h;
        } else {
            w->x = w->fs_x; w->y = w->fs_y; w->w = w->fs_w; w->h = w->fs_h;
        }
        de_gfx_invalidate_all();
    } else if (!g_de.de_top_focus) {
        wm_window_t *fw = wm_get_focused();
        if (fw) { wm_set_fullscreen(fw, !fw->fullscreen); de_gfx_invalidate_all(); }
    }
}

static void de_close_active_window(void) {
    if (g_de.ctx.open) { g_de.ctx.open = false; de_gfx_invalidate_all(); return; }
    if (g_de.modal_kind != DE_MODAL_NONE) { g_de.modal_kind = DE_MODAL_NONE; de_gfx_invalidate_all(); return; }
    if (g_de.start_open) { de_start_close(); de_gfx_invalidate_all(); return; }
    if (g_de.de_top_focus && g_de.active_de_win >= 0 && g_de.wins[g_de.active_de_win].open) {
        de_close_de_win(g_de.active_de_win);
        return;
    }
    wm_window_t *fw = wm_get_focused();
    if (fw) { de_close_ext_win(fw); de_gfx_invalidate_all(); }
}

/* ============================================================================
 * Mouse Input Hit-Testing (DE Windows, Ext WM, Desktop Icons, Drag-and-Drop)
 * ============================================================================ */

static bool hit_test_de_win_click(int widx, int mx, int my, bool left_pressed, bool right_pressed, int wheel) {
    de_win_t *w = &g_de.wins[widx];
    if (!w->open || w->minimized) return false;
    if (mx < w->x || my < w->y || mx >= w->x + w->w || my >= w->y + w->h) return false;

    if (left_pressed || right_pressed) de_focus_de_win(widx);
    int th = de_eff_title_h();

    if (!w->fullscreen && my < w->y + th + 2) {
        if (left_pressed) {
            de_win_chrome_geo_t geo;
            de_compute_win_chrome(w->x, w->y, w->w, th, &geo);
            for (int i = 0; i < geo.count; i++) {
                const de_win_btn_t *b = &geo.btns[i];
                if (mx >= b->x && mx < b->x + b->w && my >= b->y && my < b->y + b->h) {
                    if (b->kind == 2) de_close_de_win(widx);
                    else if (b->kind == 1) de_toggle_maximize_de(widx);
                    else { w->minimized = true; de_gfx_invalidate_all(); }
                    return true;
                }
            }
            g_de.drag_kind = 1;
            g_de.drag_de_idx = widx;
            g_de.drag_off_x = mx - w->x;
            g_de.drag_off_y = my - w->y;
        }
        return true;
    }

    if (!w->fullscreen && left_pressed && mx >= w->x + w->w - 12 && my >= w->y + w->h - 12) {
        g_de.drag_kind = 2;
        g_de.drag_de_idx = widx;
        g_de.drag_start_w = w->w;
        g_de.drag_start_h = w->h;
        g_de.drag_start_mx = mx;
        g_de.drag_start_my = my;
        return true;
    }

    int rx = mx - (w->x + 1);
    int ry = my - (w->y + (w->fullscreen ? 0 : (th + 2)));
    if (rx < 0) rx = 0;
    if (ry < 0) ry = 0;

    if (widx == DE_WIN_FILES)         (void)de_fs_on_mouse(rx, ry, left_pressed, right_pressed, wheel, w->w, w->h);
    else if (widx == DE_WIN_TERM)     (void)de_term_on_mouse(rx, ry, left_pressed, wheel, w->w, w->h);
    else if (widx == DE_WIN_SETTINGS) (void)de_settings_on_mouse(rx, ry, left_pressed, wheel, w->w, w->h);
    else if (widx == DE_WIN_MON)      (void)de_mon_on_mouse(rx, ry, left_pressed, wheel, w->w, w->h);
    else if (widx == DE_WIN_EDITOR)   (void)de_editor_on_mouse(rx, ry, left_pressed, wheel, w->w, w->h);
    else if (widx == DE_WIN_VIEWER)   (void)de_viewer_on_mouse(rx, ry, left_pressed, wheel, w->w, w->h);
    return true;
}

static bool hit_test_ext_win_click(wm_window_t *ew, int mx, int my, bool left_pressed) {
    if (!ew || ew->minimized || !de_ext_win_visible(ew)) return false;
    int th = de_eff_title_h();
    int bpx = de_eff_border_px();
    int wx0 = ew->fullscreen ? 0 : ((int)ew->x - bpx);
    int wy0 = ew->fullscreen ? 0 : ((int)ew->y - (ew->decor_style == WM_DECOR_DEFAULT ? th : 0) - bpx);
    int wx1 = (int)ew->x + (int)ew->w + bpx;
    int wy1 = (int)ew->y + (int)ew->h + bpx;
    if (mx < wx0 || my < wy0 || mx >= wx1 || my >= wy1) return false;

    if (left_pressed) {
        de_focus_ext_win(ew);
        if (!ew->fullscreen && ew->decor_style == WM_DECOR_DEFAULT && my < (int)ew->y) {
            de_win_chrome_geo_t geo;
            de_compute_win_chrome((int)ew->x - bpx, (int)ew->y - th - bpx, (int)ew->w + bpx * 2, th, &geo);
            for (int i = 0; i < geo.count; i++) {
                const de_win_btn_t *b = &geo.btns[i];
                if (mx >= b->x && mx < b->x + b->w && my >= b->y && my < b->y + b->h) {
                    if (b->kind == 2) de_close_ext_win(ew);
                    else if (b->kind == 1) wm_toggle_maximize(ew);
                    else wm_minimize(ew);
                    de_gfx_invalidate_all();
                    return true;
                }
            }
            g_de.drag_kind = 3;
            g_de.drag_ext_win = ew;
            g_de.drag_off_x = mx - (int)ew->x;
            g_de.drag_off_y = my - (int)ew->y;
            return true;
        }
        if (mx >= (int)ew->x && mx < (int)ew->x + (int)ew->w &&
            my >= (int)ew->y && my < (int)ew->y + (int)ew->h) {
            uint32_t cdata = (((uint32_t)(mx - (int)ew->x) & 0xFFFFu) << 16) | ((uint32_t)(my - (int)ew->y) & 0xFFFFu);
            wm_notify_window_event(ew, WM_EVENT_CLICK, cdata);
        }
    }
    return true;
}

static void handle_desktop_icon_mouse(int mx, int my, bool left_pressed, bool right_pressed) {
    int wx = 0, wy = 0, ww = g_de.fb_w, wh = g_de.fb_h;
    de_work_area(&wx, &wy, &ww, &wh);
    (void)ww;

    int isz = de_eff_desk_icon_sz();
    int cell_w = (g_de.layout.desk_cell_w > isz + 24) ? g_de.layout.desk_cell_w : (isz + 60);
    int cell_h = (g_de.layout.desk_cell_h > isz + 44) ? g_de.layout.desk_cell_h : (isz + 58);
    int pad_x = (g_de.layout.desk_pad_x > 0) ? g_de.layout.desk_pad_x : 18;
    int pad_y = (g_de.layout.desk_pad_y > 0) ? g_de.layout.desk_pad_y : 18;
    int col = 0, row = 0, hit = -1;

    for (int i = 0; i < g_de.desk_pin_count; i++) {
        if (!g_de.desk_pins[i].used) continue;
        int ix = wx + pad_x + col * cell_w;
        int iy = wy + pad_y + row * cell_h;
        if (mx >= ix && mx < ix + cell_w && my >= iy && my < iy + cell_h) {
            hit = i; break;
        }
        row++;
        if (wy + pad_y + (row + 1) * cell_h > wy + wh - 4) { row = 0; col++; }
    }

    if (hit >= 0) {
        g_de.de_top_focus = true;
        g_de.active_de_win = -1;
        if (left_pressed) {
            uint32_t now = timer_millis();
            bool dbl = (hit == g_de.desk_last_click_idx &&
                        (now - g_de.desk_last_click_ms) < (uint32_t)g_de.cfg.dbl_click_ms);
            g_de.desk_last_click_idx = hit;
            g_de.desk_last_click_ms = now;
            g_de.desk_sel_idx = hit;
            de_gfx_invalidate_all();
            if (dbl) de_launch_target(g_de.desk_pins[hit].cmd, NULL);
        } else if (right_pressed) {
            g_de.desk_sel_idx = hit;
            de_open_ctx_menu(DE_CTX_DESK_PIN, hit, NULL, g_de.desk_pins[hit].cmd,
                             g_de.desk_pins[hit].label, g_de.desk_pins[hit].icon_kind, mx, my);
        }
    } else {
        if (left_pressed && g_de.desk_sel_idx != -1) {
            g_de.desk_sel_idx = -1; de_gfx_invalidate_all();
        }
        if (right_pressed) {
            de_open_ctx_menu(DE_CTX_DESKTOP, 0, NULL, "", "", 0, mx, my);
        }
    }
}

static void handle_file_drop(int mx, int my) {
    if (!g_de.drag_fs_path || !g_de.drag_fs_path[0]) return;
    int th = de_eff_title_h();
    int sw_fs = (g_de.layout.fs_sidebar_w >= 100) ? g_de.layout.fs_sidebar_w : 148;
    int wx = 0, wy = 0, ww = g_de.fb_w, wh = g_de.fb_h;
    de_work_area(&wx, &wy, &ww, &wh);
    /* Check if dropped over Explorer Quick Access sidebar folders -> Move/Copy there */
    const de_win_t *fw = &g_de.wins[DE_WIN_FILES];
    if (fw->open && !fw->minimized && mx >= fw->x && mx < fw->x + sw_fs + 2 &&
        my >= fw->y + th + 95 && my < fw->y + fw->h) {
        static const char *const places[10] = {
            "/home/user", "/home/user/Desktop", "/home/user/Documents", "/home/user/Downloads",
            "/home/user/Pictures", "/applications", "/system", "/kmods", "/drivers", "/"
        };
        int idx = (my - (fw->y + th + 95)) / 25;
        if (idx >= 0 && idx < 10 && strcmp(DE_S(g_de.fs_cwd), places[idx]) != 0) {
            char *dst = de_join_path_alloc(places[idx], de_basename(g_de.drag_fs_path));
            if (dst) {
                if (de_fs_copy_file(g_de.drag_fs_path, dst)) {
                    de_push_notif(TR("notif.dnd", "Drag & Drop"), dst, T_COL(green));
                    de_fs_open_dir_push(DE_S(g_de.fs_cwd), false);
                }
                kfree(dst);
            }
            return;
        }
    }
    /* Dropped onto Desktop blank space outside Explorer window -> Pin shortcut to Desktop! */
    if (!fw->open || mx < fw->x || mx >= fw->x + fw->w || my < fw->y || my >= fw->y + fw->h) {
        if (my >= wy && my < wy + wh) {
            const char *lbl = de_app_display_name(g_de.drag_fs_path);
            if (!lbl || !lbl[0]) lbl = de_basename(g_de.drag_fs_path);
            de_pin_add(0, g_de.drag_fs_path, lbl,
                       de_classify_icon(g_de.drag_fs_path, false), "");
            de_cfg_save();
            de_push_notif(TR("notif.desktop", "Desktop"),
                          TR("notif.shortcut_added", "Shortcut added to Desktop"), T_COL(accent));
        }
    }
}

static void de_pump_mouse_and_windows(void) {
    mouse_poll();
    mouse_state_t ms;
    mouse_get_state(&ms);

    bool raw_l = ms.left_button;
    bool raw_r = ms.right_button;
    bool left_now  = g_de.cfg.swap_buttons ? raw_r : raw_l;
    bool right_now = g_de.cfg.swap_buttons ? raw_l : raw_r;
    bool middle_now = ms.middle_button;

    bool left_pressed = left_now && !s_prev_left;
    if (!left_pressed) {
        int32_t lx = 0, ly = 0;
        if (mouse_consume_latched_press(g_de.cfg.swap_buttons ? MOUSE_BTN_RIGHT : MOUSE_BTN_LEFT, &lx, &ly)) {
            left_pressed = true;
            if (!left_now) { ms.x = lx; ms.y = ly; }
        }
    } else {
        (void)mouse_consume_latched_press(g_de.cfg.swap_buttons ? MOUSE_BTN_RIGHT : MOUSE_BTN_LEFT, NULL, NULL);
    }

    bool right_pressed = right_now && !s_prev_right;
    if (!right_pressed) {
        int32_t rx = 0, ry = 0;
        if (mouse_consume_latched_press(g_de.cfg.swap_buttons ? MOUSE_BTN_LEFT : MOUSE_BTN_RIGHT, &rx, &ry)) {
            right_pressed = true;
            if (!right_now) { ms.x = rx; ms.y = ry; }
        }
    } else {
        (void)mouse_consume_latched_press(g_de.cfg.swap_buttons ? MOUSE_BTN_LEFT : MOUSE_BTN_RIGHT, NULL, NULL);
    }

    bool left_released = !left_now && s_prev_left;
    bool right_released = !right_now && s_prev_right;
    bool middle_pressed = middle_now && !s_prev_middle;
    bool middle_released = !middle_now && s_prev_middle;
    s_prev_left = left_now; s_prev_right = right_now; s_prev_middle = middle_now;

    wm_window_t *fw_ext = wm_get_focused();
    bool ext_fs = (!g_de.locked && !g_de.de_top_focus && fw_ext && fw_ext->fullscreen &&
                   !fw_ext->minimized && de_ext_win_visible(fw_ext));

    if (!g_de.ptr_init) {
        g_de.virt_mx = ms.x; g_de.virt_my = ms.y;
        g_de.last_hw_mx = ms.x; g_de.last_hw_my = ms.y;
        g_de.ptr_init = true;
    } else if (ext_fs || g_de.cfg.mouse_speed_pct == 100) {
        g_de.virt_mx = ms.x; g_de.virt_my = ms.y;
        g_de.last_hw_mx = ms.x; g_de.last_hw_my = ms.y;
    } else {
        int32_t ddx = (ms.x - g_de.last_hw_mx) * g_de.cfg.mouse_speed_pct + g_de.ptr_frac_x;
        int32_t ddy = (ms.y - g_de.last_hw_my) * g_de.cfg.mouse_speed_pct + g_de.ptr_frac_y;
        g_de.last_hw_mx = ms.x; g_de.last_hw_my = ms.y;
        g_de.ptr_frac_x = ddx % 100;
        g_de.ptr_frac_y = ddy % 100;
        g_de.virt_mx += ddx / 100;
        g_de.virt_my += ddy / 100;
        if (g_de.virt_mx < 0) g_de.virt_mx = 0;
        if (g_de.virt_my < 0) g_de.virt_my = 0;
        if (g_de.virt_mx >= g_de.fb_w) g_de.virt_mx = g_de.fb_w - 1;
        if (g_de.virt_my >= g_de.fb_h) g_de.virt_my = g_de.fb_h - 1;
    }

    int wheel = 0;
    if (!s_wheel_init) {
        s_prev_scroll_pos = ms.scroll_pos;
        s_wheel_init = true;
    } else {
        wheel = (int)(int32_t)((uint32_t)ms.scroll_pos - (uint32_t)s_prev_scroll_pos);
        s_prev_scroll_pos = ms.scroll_pos;
    }
    int mx = (int)g_de.virt_mx, my = (int)g_de.virt_my;

    if (g_de.locked) {
        if (left_pressed) {
            int cx = g_de.fb_w / 2, cy = g_de.fb_h / 2;
            if (mx >= cx - 60 && mx < cx + 60 && my >= cy + 82 && my < cy + 112) {
                if (!g_de.cfg.lock_pin[0] || strcmp(g_de.lock_input, g_de.cfg.lock_pin) == 0) {
                    g_de.locked = false;
                    g_de.lock_bad_pin = false;
                } else {
                    g_de.lock_bad_pin = true;
                    g_de.lock_input_len = 0; g_de.lock_input[0] = '\0';
                }
                de_gfx_invalidate_all();
            }
        }
        return;
    }

    /* External focus tracking */
    if (fw_ext != g_de.ext_last_focused) {
        if (fw_ext != NULL) {
            g_de.de_top_focus = false;
            de_start_close();
            g_de.ctx.open = false;
        } else if (g_de.active_de_win >= 0 && g_de.wins[g_de.active_de_win].open) {
            g_de.de_top_focus = true;
        }
        g_de.ext_last_focused = fw_ext;
        de_gfx_invalidate_all();
    }

    if (left_now && g_de.drag_kind != 0) {
        int wx = 0, wy = 0, ww = g_de.fb_w, wh = g_de.fb_h;
        de_work_area(&wx, &wy, &ww, &wh);
        if (g_de.drag_kind == 1 && g_de.drag_de_idx >= 0) {
            de_win_t *w = &g_de.wins[g_de.drag_de_idx];
            int nx = mx - g_de.drag_off_x, ny = my - g_de.drag_off_y;
            if (ny < wy) ny = wy;
            if (ny > wy + wh - 30) ny = wy + wh - 30;
            if (nx < wx + 40 - w->w) nx = wx + 40 - w->w;
            if (nx > wx + ww - 40) nx = wx + ww - 40;
            if (nx != w->x || ny != w->y) {
                de_gfx_invalidate_rect(w->x - 4, w->y - 4, w->w + 10, w->h + 10);
                w->x = nx; w->y = ny; w->maximized = false;
                de_gfx_invalidate_rect(w->x - 4, w->y - 4, w->w + 10, w->h + 10);
            }
        } else if (g_de.drag_kind == 2 && g_de.drag_de_idx >= 0) {
            de_win_t *w = &g_de.wins[g_de.drag_de_idx];
            int nw = g_de.drag_start_w + (mx - g_de.drag_start_mx);
            int nh = g_de.drag_start_h + (my - g_de.drag_start_my);
            if (nw < 380) nw = 380;
            if (nh < 220) nh = 220;
            if (w->x + nw > wx + ww - 2) nw = wx + ww - 2 - w->x;
            if (w->y + nh > wy + wh - 2) nh = wy + wh - 2 - w->y;
            if (nw != w->w || nh != w->h) {
                de_gfx_invalidate_rect(w->x - 4, w->y - 4, w->w + 10, w->h + 10);
                w->w = nw; w->h = nh; w->maximized = false;
                de_gfx_invalidate_rect(w->x - 4, w->y - 4, w->w + 10, w->h + 10);
            }
        } else if (g_de.drag_kind == 3 && g_de.drag_ext_win) {
            wm_move(g_de.drag_ext_win, (int16_t)(mx - g_de.drag_off_x), (int16_t)(my - g_de.drag_off_y));
            de_gfx_invalidate_all();
        } else if (g_de.drag_kind == 4) {
            de_gfx_invalidate_rect(mx - 20, my - 20, 200, 65);
        }
        return;
    }

    if (left_released && g_de.drag_kind != 0) {
        if (g_de.drag_kind == 4) handle_file_drop(mx, my);
        g_de.drag_kind = 0;
        g_de.drag_de_idx = -1;
        g_de.drag_ext_win = NULL;
        g_de.drag_fs_path[0] = '\0';
        de_gfx_invalidate_all();
        return;
    }

    if (ext_fs) {
        uint32_t evd = (((uint32_t)(mx - (int)fw_ext->x) & 0xFFFFu) << 16) | ((uint32_t)(my - (int)fw_ext->y) & 0xFFFFu);
        if (left_pressed) wm_notify_window_event(fw_ext, WM_EVENT_CLICK, evd);
        if (left_released) wm_notify_window_event(fw_ext, WM_EVENT_MOUSE_UP, evd);
        if (mx != s_prev_ev_mx || my != s_prev_ev_my) {
            wm_notify_window_event(fw_ext, WM_EVENT_MOUSE_MOVE, evd);
            s_prev_ev_mx = mx; s_prev_ev_my = my;
        }
        if (right_pressed) wm_notify_window_event(fw_ext, WM_EVENT_MOUSE_RIGHT_DOWN, evd);
        if (right_released) wm_notify_window_event(fw_ext, WM_EVENT_MOUSE_RIGHT_UP, evd);
        if (middle_pressed) wm_notify_window_event(fw_ext, WM_EVENT_MOUSE_MIDDLE_DOWN, evd);
        if (middle_released) wm_notify_window_event(fw_ext, WM_EVENT_MOUSE_MIDDLE_UP, evd);
        if (wheel != 0) wm_notify_window_event(fw_ext, WM_EVENT_MOUSE_WHEEL, (uint32_t)wheel);
        return;
    }

    if (de_handle_modal_mouse(mx, my, left_pressed, wheel)) return;
    if (de_handle_ctx_menu_click(mx, my, left_pressed)) return;
    if (de_handle_flyouts_mouse(mx, my, left_pressed, wheel)) return;
    if (de_handle_start_mouse(mx, my, left_pressed, right_pressed, wheel)) return;
    if (de_handle_panel_click(mx, my, left_pressed, right_pressed)) return;

    if (left_pressed || right_pressed || wheel != 0) {
        bool hit = false;
        if (g_de.de_top_focus) {
            for (int zi = DE_WIN_COUNT - 1; zi >= 0 && !hit; zi--) {
                hit = hit_test_de_win_click(g_de.z_order[zi], mx, my, left_pressed, right_pressed, wheel);
            }
            for (wm_window_t *ew = wm_tail; ew && !hit; ew = ew->prev) {
                hit = hit_test_ext_win_click(ew, mx, my, left_pressed);
            }
        } else {
            for (wm_window_t *ew = wm_tail; ew && !hit; ew = ew->prev) {
                hit = hit_test_ext_win_click(ew, mx, my, left_pressed);
            }
            for (int zi = DE_WIN_COUNT - 1; zi >= 0 && !hit; zi--) {
                hit = hit_test_de_win_click(g_de.z_order[zi], mx, my, left_pressed, right_pressed, wheel);
            }
        }
        if (!hit) {
            int wx = 0, wy = 0, ww = g_de.fb_w, wh = g_de.fb_h;
            de_work_area(&wx, &wy, &ww, &wh);
            if (mx >= wx && mx < wx + ww && my >= wy && my < wy + wh) {
                handle_desktop_icon_mouse(mx, my, left_pressed, right_pressed);
            }
        }
    }

    /* Forward pointer motion & releases to focused floating external window */
    fw_ext = wm_get_focused();
    if (!g_de.de_top_focus && fw_ext && !fw_ext->minimized && de_ext_win_visible(fw_ext)) {
        if (mx >= (int)fw_ext->x && mx < (int)fw_ext->x + (int)fw_ext->w &&
            my >= (int)fw_ext->y && my < (int)fw_ext->y + (int)fw_ext->h) {
            uint32_t evd = (((uint32_t)(mx - (int)fw_ext->x) & 0xFFFFu) << 16) | ((uint32_t)(my - (int)fw_ext->y) & 0xFFFFu);
            if (left_released) wm_notify_window_event(fw_ext, WM_EVENT_MOUSE_UP, evd);
            if (mx != s_prev_ev_mx || my != s_prev_ev_my) {
                wm_notify_window_event(fw_ext, WM_EVENT_MOUSE_MOVE, evd);
                s_prev_ev_mx = mx; s_prev_ev_my = my;
            }
            if (right_pressed) wm_notify_window_event(fw_ext, WM_EVENT_MOUSE_RIGHT_DOWN, evd);
            if (right_released) wm_notify_window_event(fw_ext, WM_EVENT_MOUSE_RIGHT_UP, evd);
            if (middle_pressed) wm_notify_window_event(fw_ext, WM_EVENT_MOUSE_MIDDLE_DOWN, evd);
            if (middle_released) wm_notify_window_event(fw_ext, WM_EVENT_MOUSE_MIDDLE_UP, evd);
            if (wheel != 0) wm_notify_window_event(fw_ext, WM_EVENT_MOUSE_WHEEL, (uint32_t)wheel);
        }
    }
}

/* ============================================================================
 * Keyboard Pump (Lock Security + Start + DE Windows + OS Hotkeys + Ext WM)
 * ============================================================================ */

static void de_pump_keyboard_locked(void) {
    if (!s_de_decoder_armed) {
        ipo_key_decoder_reset(&s_de_decoder);
        s_de_decoder_armed = true;
    }
    if (!process_wm_has_focus()) return;

    uint8_t sc;
    ipo_key_event_t kev;
    memset(&kev, 0, sizeof(kev));
    while ((sc = keyboard_get_scancode_raw()) != 0u) {
        track_mod_byte(&s_live_mods, sc);
        uint32_t km_before = dynamic_keymap_get_active_index();
        update_hot_key_state(sc);
        if (dynamic_keymap_get_active_index() != km_before) {
            terminal_render_language_bar();
            de_term_mark_dirty();
            de_gfx_invalidate_all();
        }
        if (!ipo_key_decoder_feed(&s_de_decoder, sc, &kev)) continue;

        bool is_break = (kev.flags & IPO_KEY_FLAG_BREAK) != 0;
        bool is_e0    = (kev.flags & IPO_KEY_FLAG_EXT_E0) != 0;
        bool is_e1    = (kev.flags & IPO_KEY_FLAG_EXT_E1) != 0;
        uint8_t make  = (uint8_t)(kev.keycode & 0x7Fu);
        bool ctrl  = keyboard_is_ctrl_pressed()  || ((kev.modifiers & IPO_MOD_CTRL) != 0);
        bool shift = keyboard_is_shift_pressed() || ((kev.modifiers & IPO_MOD_SHIFT) != 0);
        bool alt   = keyboard_is_alt_pressed()   || ((kev.modifiers & IPO_MOD_ALT) != 0);

        /* Security Guard: Block ALL system shortcuts while Lock Screen is active */
        if (g_de.locked) {
            if (!is_break && !is_e0 && !is_e1) {
                if (make == 0x1Cu) {
                    if (!g_de.cfg.lock_pin || !g_de.cfg.lock_pin[0] ||
                        strcmp(DE_S(g_de.lock_input), g_de.cfg.lock_pin) == 0) {
                        g_de.locked = false;
                        g_de.lock_bad_pin = false;
                        serial_printf("[slate] Session unlocked\n");
                    } else {
                        g_de.lock_bad_pin = true;
                        de_edit_clear(&g_de.lock_input, &g_de.lock_input_len, &g_de.lock_input_cap);
                        serial_printf("[slate] Bad PIN attempt\n");
                    }
                    de_gfx_invalidate_all();
                } else if (make == 0x0Eu && g_de.lock_input_len > 0) {
                    de_edit_bksp(g_de.lock_input, &g_de.lock_input_len);
                    de_gfx_invalidate_all();
                } else if (!ctrl && !alt) {
                    const char *k = de_key_string_with_fallback(make, shift);
                    if (k && (unsigned char)k[0] >= 0x20u) {
                        (void)de_edit_append(&g_de.lock_input, &g_de.lock_input_len, &g_de.lock_input_cap, k);
                        de_gfx_invalidate_all();
                    }
                }
            }
            continue;
        }

        wm_window_t *fw_ext = wm_get_focused();
        uint32_t fw_handle = (!g_de.de_top_focus && fw_ext) ? (uint32_t)(uintptr_t)fw_ext : 0u;
        uint32_t target_pid = (!g_de.de_top_focus && fw_ext) ? fw_ext->owner_pid : 0u;
        bool consumed = false;
        (void)ipo_input_process_key_event(&kev, fw_handle, target_pid, true, &consumed);
        if (consumed) continue;

        bool app_override = (!g_de.de_top_focus && fw_ext &&
                             process_hotkey_os_suppressed(IPO_HOTKEY_MODE_DISABLE_OS | IPO_HOTKEY_MODE_OVERRIDE_APP));

        /* Global DE & OS Shortcuts */
        if (!is_e1 && !is_break) {
            if ((is_e0 && (make == 0x5Bu || make == 0x5Cu)) || (!is_e0 && alt && make == 0x3Bu)) {
                if (!g_de.start_open) {
                    de_edit_clear(&g_de.start_search, &g_de.start_search_len, &g_de.start_search_cap);
                    g_de.start_open = true;
                    g_de.start_power_open = false;
                    g_de.start_hover = -1;
                    g_de.start_scroll = 0;
                    g_de.start_anim = g_de.cfg.anim_enabled ? 0.25f : 1.0f;
                    g_de.start_search_focus = true;
                    de_catalog_scan_apps(false);
                } else {
                    de_start_close();
                }
                de_gfx_invalidate_all();
                continue;
            }
            if (!is_e0 && ctrl && alt && make == 0x14u) { de_start_close(); de_open_de_win(DE_WIN_TERM, NULL); continue; }
            if (!is_e0 && ctrl && alt && make == 0x12u) { de_start_close(); de_open_de_win(DE_WIN_FILES, NULL); continue; }
            if (!is_e0 && alt && make == 0x3Eu) { de_close_active_window(); continue; }
            if (is_e0 && (make == 0x26u) && ctrl) { de_lock_session(); continue; } /* Ctrl+Super+L fallback */
            if (!app_override) {
                if (!is_e0 && make == 0x3Cu) { dynamic_keymap_cycle_next(); terminal_render_language_bar(); de_term_mark_dirty(); de_gfx_invalidate_all(); continue; }
                if (!is_e0 && make == 0x57u) { de_toggle_fullscreen_active(); continue; }
                if (!is_e0 && ctrl && !alt && make == 0x0Fu) { de_cycle_all_windows(shift); continue; }
                if (ctrl && (make == 0x49u || make == 0x51u) && process_is_batch_active()) {
                    process_request_ws_switch((make == 0x49u) ? -1 : 1);
                    if (kev.raw_bytes) kfree(kev.raw_bytes);
                    return;
                }
            }
        }

        if (g_de.de_top_focus && g_de.active_de_win == DE_WIN_TERM &&
            !g_de.start_open && g_de.modal_kind == DE_MODAL_NONE &&
            g_de.wins[DE_WIN_TERM].open && !g_de.wins[DE_WIN_TERM].minimized) {
            if (!is_break && ctrl && !alt && make == 0x2Eu && terminal_is_input_locked()) {
                system_request_interrupt();
            }
            de_term_enqueue_key(&kev);
            continue;
        }

        if (!is_break) {
            if (de_handle_modal_key(make, shift, ctrl, &kev)) continue;
            if (de_handle_start_key(make, shift, ctrl, &kev)) continue;
            if (g_de.de_top_focus && g_de.active_de_win >= 0 &&
                g_de.wins[g_de.active_de_win].open && !g_de.wins[g_de.active_de_win].minimized) {
                int widx = g_de.active_de_win;
                if (widx == DE_WIN_FILES)         { if (de_fs_on_key(make, shift, ctrl, &kev)) continue; }
                else if (widx == DE_WIN_SETTINGS) { if (de_settings_on_key(make, shift, ctrl, &kev)) continue; }
                else if (widx == DE_WIN_MON)      { if (de_mon_on_key(make, shift, ctrl, &kev)) continue; }
                else if (widx == DE_WIN_EDITOR)   { if (de_editor_on_key(make, shift, ctrl, &kev)) continue; }
                else if (widx == DE_WIN_VIEWER)   { if (de_viewer_on_key(make, shift, ctrl, &kev)) continue; }
                continue;
            }
            if (g_de.de_top_focus && g_de.desk_sel_idx >= 0 && make == 0x1Cu) {
                de_launch_target(g_de.desk_pins[g_de.desk_sel_idx].cmd, NULL);
                continue;
            }
        }

        if (!g_de.de_top_focus && fw_ext) {
            uint32_t ext_data = (kev.keycode & 0x7FFFFFFFu) | (is_break ? 0x80000000u : 0u);
            wm_notify_window_event(fw_ext, WM_EVENT_KEY_EXT, ext_data);
            for (uint32_t bi = 0u; bi < kev.raw_len && kev.raw_bytes; bi++) {
                uint8_t b = kev.raw_bytes[bi];
                uint32_t ev_t = (b == 0xE0u || b == 0xE1u) ? WM_EVENT_KEY_DOWN
                                : ((b & 0x80u) ? WM_EVENT_KEY_UP : WM_EVENT_KEY_DOWN);
                wm_notify_window_event(fw_ext, ev_t, (uint32_t)b);
            }
        }
    }
    if (kev.raw_bytes) kfree(kev.raw_bytes);
}

/* ============================================================================
 * Outside-Lock Execution & Power Actions
 * ============================================================================ */

static void execute_pending_outside_lock(void) {
    if (g_de.pending_power != 0) {
        int p = g_de.pending_power;
        g_de.pending_power = 0;
        de_cfg_save();
        de_suspend_to_text_mode();
        (void)try_execute_command((p == 1) ? "shutdown" : "reboot");
        return;
    }

    if (!g_de.pending_exec || !g_de.pending_cmd) return;
    bool cap = g_de.pending_capture;
    char *cmd = de_strdup(g_de.pending_cmd);
    g_de.pending_exec = false;
    g_de.pending_capture = false;
    if (!cmd) return;

    s_cpu0_in_console_or_exec = true;
    wm_window_t *prev_tail = wm_tail;
    s_exec_captured_chars = 0u;
    (void)cap;
    (void)try_execute_command(cmd);
    s_cpu0_in_console_or_exec = false;

    if (g_de.gfx_active && !s_de_text_paused) {
        volatile void *hw_fb = NULL;
        int hw_w = 0, hw_h = 0, hw_bpp = 0;
        if (!vga_is_graphics_mode() ||
            !vga_gfx_get_hw_fb_info_ex(&hw_fb, &hw_w, &hw_h, &hw_bpp, NULL) ||
            hw_bpp < 15 || hw_w != g_de.fb_w || hw_h != g_de.fb_h) {
            (void)vga_gfx_set_mode_ex(g_de.fb_w, g_de.fb_h, 32);
            if (!vga_is_graphics_mode()) vga_set_mode_13h_hardware();
            wm_set_logical_size(g_de.fb_w, g_de.fb_h);
            mouse_set_bounds(g_de.fb_w, g_de.fb_h);
        }
        wm_window_t *fw = wm_get_focused();
        g_de.ext_last_focused = fw;
        if (fw == NULL) g_de.de_top_focus = true;
        de_term_mark_dirty();

        /* If console command produced output without opening a WM window, open Terminal automatically */
        if (s_exec_captured_chars > 0u && wm_tail == prev_tail && fw == NULL && !g_de.wins[DE_WIN_TERM].open) {
            de_open_de_win(DE_WIN_TERM, NULL);
        }

        de_fs_notify_mutated();
        if (g_de.wins[DE_WIN_FILES].open) de_fs_open_dir_push(DE_S(g_de.fs_cwd), false);
        de_catalog_scan_apps_if_dir_changed();
        de_gfx_invalidate_all();
    }
    kfree(cmd);
}

/* ============================================================================
 * Original Kernel Console VGA/Keyboard Redirect Hooks & Driver Dispatch
 * ============================================================================ */

static volatile uint16_t *de_vga_get_memory(void) {
    uint16_t *sv = NULL;
    size_t scells = 0u;
    uint16_t *scur = NULL;
    if (!s_vga_text_restore_active && vga_is_graphics_mode() &&
        vga_gfx_get_saved_text_buffer(&sv, &scells, &scur) && sv && scells > 0u) {
        return (volatile uint16_t *)sv;
    }
    return s_hw_vga_mem ? s_hw_vga_mem : (volatile uint16_t *)(uintptr_t)0xB8000u;
}

static uint16_t de_vga_get_cursor_position(void) {
    uint16_t *sv = NULL;
    size_t scells = 0u;
    uint16_t *scur = NULL;
    if (!s_vga_text_restore_active && vga_is_graphics_mode() &&
        vga_gfx_get_saved_text_buffer(&sv, &scells, &scur) && scur) {
        return *scur;
    }
    if (g_de.mon_capture && vga_is_graphics_mode()) return 0u;
    if (s_patch_vga_get_cur) {
        (void)dynmod_restore(s_patch_vga_get_cur, 0u);
        s_patch_vga_get_cur = 0u;
    }
    uint16_t pos = vga_get_cursor_position();
    if (s_de_installed && !s_de_text_paused && g_de.gfx_active) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&vga_get_cursor_position,
                                   (uint32_t)(uintptr_t)&de_vga_get_cursor_position,
                                   &s_patch_vga_get_cur, 0u);
    }
    return pos;
}

static void de_vga_set_cursor(uint16_t offset) {
    uint16_t *sv = NULL;
    size_t scells = 0u;
    uint16_t *scur = NULL;
    if (!s_vga_text_restore_active && vga_is_graphics_mode() &&
        vga_gfx_get_saved_text_buffer(&sv, &scells, &scur) && scur && scells > 0u) {
        if ((size_t)offset >= scells) offset = (uint16_t)(scells - 1u);
        *scur = offset;
        de_term_mark_dirty();
        return;
    }
    if (g_de.mon_capture && vga_is_graphics_mode()) return;
    if (s_patch_vga_set_cur) {
        (void)dynmod_restore(s_patch_vga_set_cur, 0u);
        s_patch_vga_set_cur = 0u;
    }
    vga_set_cursor(offset);
    if (s_de_installed && !s_de_text_paused && g_de.gfx_active) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&vga_set_cursor,
                                   (uint32_t)(uintptr_t)&de_vga_set_cursor,
                                   &s_patch_vga_set_cur, 0u);
    }
}

static void de_vga_set_mode_text_hardware(void) {
    if (s_de_installed && !s_de_text_paused && g_de.gfx_active && s_cpu0_in_console_or_exec) {
        de_term_mark_dirty();
        return;
    }
    s_vga_text_restore_active = true;
    if (s_patch_vga_txt_hw) {
        (void)dynmod_restore(s_patch_vga_txt_hw, 0u);
        s_patch_vga_txt_hw = 0u;
    }
    vga_set_mode_text_hardware();
    if (s_de_installed && !s_de_text_paused && g_de.gfx_active) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&vga_set_mode_text_hardware,
                                   (uint32_t)(uintptr_t)&de_vga_set_mode_text_hardware,
                                   &s_patch_vga_txt_hw, 0u);
    }
    s_vga_text_restore_active = false;
}

static void de_vga_gfx_scroll_saved_text(void) {
    if (s_de_installed && g_de.gfx_active && !s_vga_text_restore_active) {
        terminal_auto_scroll();
        de_term_mark_dirty();
        return;
    }
    if (s_patch_vga_scroll) {
        (void)dynmod_restore(s_patch_vga_scroll, 0u);
        s_patch_vga_scroll = 0u;
    }
    vga_gfx_scroll_saved_text();
    if (s_de_installed && !s_de_text_paused && g_de.gfx_active) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&vga_gfx_scroll_saved_text,
                                   (uint32_t)(uintptr_t)&de_vga_gfx_scroll_saved_text,
                                   &s_patch_vga_scroll, 0u);
    }
}

static uint8_t de_kbd_get_scancode(void) {
    bool term_fg_active = g_de.gfx_active && !s_de_text_paused &&
                          g_de.wins[DE_WIN_TERM].open && !g_de.wins[DE_WIN_TERM].minimized &&
                          g_de.de_top_focus && g_de.active_de_win == DE_WIN_TERM &&
                          !g_de.start_open && g_de.modal_kind == DE_MODAL_NONE;
    if (s_con_mirror_feeding || term_fg_active) {
        int b = de_term_pop_scancode();
        if (b > 0) {
            track_mod_byte(&s_term_mods, (uint8_t)b);
            apply_mod_track(&s_term_mods);
            de_term_mark_dirty();
        }
        return (uint8_t)b;
    }
    if (process_is_batch_active() && !process_is_foreground()) {
        return 0x00u;
    }
    return keyboard_get_scancode_raw();
}

static bool de_syscall_process_has_kbd_focus(void) {
    if (!process_in_process_context()) return true;
    const uint32_t *cur_pid_ptr = (const uint32_t *)process_get_current();
    if (!cur_pid_ptr) return true;
    uint32_t cur_pid = *cur_pid_ptr;
    if (s_de_installed && g_de.gfx_active && !s_de_text_paused && !g_de.locked && wm_sess_active) {
        if (wm_has_windows_for_pid(cur_pid)) {
            return !g_de.de_top_focus && !g_de.start_open &&
                   (g_de.modal_kind == DE_MODAL_NONE) && wm_pid_has_keyboard_focus(cur_pid);
        }
        if (!process_get_separate_windows()) {
            return g_de.wins[DE_WIN_TERM].open && !g_de.wins[DE_WIN_TERM].minimized &&
                   g_de.de_top_focus && g_de.active_de_win == DE_WIN_TERM &&
                   !g_de.start_open && (g_de.modal_kind == DE_MODAL_NONE);
        }
    }
    if (s_patch_kbd_focus) {
        (void)dynmod_restore(s_patch_kbd_focus, 0u);
        s_patch_kbd_focus = 0u;
    }
    bool res = syscall_process_has_kbd_focus();
    if (s_de_installed && !s_de_text_paused && g_de.gfx_active) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&syscall_process_has_kbd_focus,
                                   (uint32_t)(uintptr_t)&de_syscall_process_has_kbd_focus,
                                   &s_patch_kbd_focus, 0u);
    }
    return res;
}

static bool de_process_is_foreground(void) {
    if (!process_is_batch_active() || !process_in_process_context()) {
        return true;
    }
    if (!process_get_separate_windows() && s_de_installed &&
        g_de.gfx_active && !s_de_text_paused && !g_de.locked && process_wm_has_focus()) {
        return true;
    }
    if (s_patch_proc_is_fg) {
        (void)dynmod_restore(s_patch_proc_is_fg, 0u);
        s_patch_proc_is_fg = 0u;
    }
    bool res = process_is_foreground();
    if (s_de_installed && !s_de_text_paused && g_de.gfx_active) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&process_is_foreground,
                                   (uint32_t)(uintptr_t)&de_process_is_foreground,
                                   &s_patch_proc_is_fg, 0u);
    }
    return res;
}

static void de_keymap_cycle_next(void) {
    if (s_con_mirror_feeding) return;
    if (s_patch_km_next) {
        (void)dynmod_restore(s_patch_km_next, 0u);
        s_patch_km_next = 0u;
    }
    dynamic_keymap_cycle_next();
    if (s_de_installed && !s_de_text_paused && g_de.gfx_active) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&dynamic_keymap_cycle_next,
                                   (uint32_t)(uintptr_t)&de_keymap_cycle_next,
                                   &s_patch_km_next, 0u);
    }
}

static void de_keymap_cycle_prev(void) {
    if (s_con_mirror_feeding) return;
    if (s_patch_km_prev) {
        (void)dynmod_restore(s_patch_km_prev, 0u);
        s_patch_km_prev = 0u;
    }
    dynamic_keymap_cycle_prev();
    if (s_de_installed && !s_de_text_paused && g_de.gfx_active) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&dynamic_keymap_cycle_prev,
                                   (uint32_t)(uintptr_t)&de_keymap_cycle_prev,
                                   &s_patch_km_prev, 0u);
    }
}

static bool de_vga_get_saved_text_suppressed(uint16_t **out_vram, size_t *out_cells, uint16_t **out_cursor_pos) {
    if (out_vram) *out_vram = NULL;
    if (out_cells) *out_cells = 0u;
    if (out_cursor_pos) *out_cursor_pos = NULL;
    return false;
}

void de_mon_capture_exec(void (*fn)(void)) {
    if (!fn) return;
    uint32_t patch_saved_buf = 0u;
    bool hooked = (dynmod_hook_function((uint32_t)(uintptr_t)&vga_gfx_get_saved_text_buffer,
                                        (uint32_t)(uintptr_t)&de_vga_get_saved_text_suppressed,
                                        &patch_saved_buf, 0u) == 0);
    fn();
    if (hooked && patch_saved_buf != 0u) {
        (void)dynmod_restore(patch_saved_buf, 0u);
    }
}

static int de_try_execute_command(const char *cmdline) {
    int d = s_try_exec_depth++;
    bool prev_exec = s_cpu0_in_console_or_exec;
    bool prev_wm = wm_sess_active;
    bool prev_feed = s_con_mirror_feeding;
    s_cpu0_in_console_or_exec = true;
    if (g_de.gfx_active && !s_de_text_paused) wm_sess_active = true;
    s_con_mirror_feeding = false;
    if (prev_feed) apply_mod_track(&s_live_mods);

    if (d == 0 && s_patch_try_exec) {
        (void)dynmod_restore(s_patch_try_exec, 0u);
        s_patch_try_exec = 0u;
    }
    int rc = try_execute_command(cmdline);
    if (d == 0 && s_de_installed && !s_de_text_paused && g_de.gfx_active && !s_patch_try_exec) {
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&try_execute_command,
                                   (uint32_t)(uintptr_t)&de_try_execute_command,
                                   &s_patch_try_exec, 0u);
    }
    s_con_mirror_feeding = prev_feed;
    if (prev_feed) apply_mod_track(&s_term_mods);
    if (g_de.gfx_active && !s_de_text_paused) {
        wm_sess_active = prev_wm;
        de_term_mark_dirty();
        de_fs_notify_mutated();
        if (g_de.wins[DE_WIN_FILES].open) de_fs_open_dir_push(DE_S(g_de.fs_cwd), false);
        de_gfx_invalidate_all();
    }
    s_cpu0_in_console_or_exec = prev_exec;
    s_try_exec_depth--;
    return rc;
}

static void de_drive_original_console(void) {
    if (!g_de.gfx_active || s_de_text_paused || g_de.locked) return;
    if (smp_get_current_cpu_id() != 0u) return;
    if (terminal_is_input_locked() || process_is_batch_active()) return;
    if (s_con_prompt_inited && !de_term_has_pending_keys() && !s_con_inject_pending) return;

    static bool s_driving = false;
    if (s_driving) return;
    s_driving = true;
    s_cpu0_in_console_or_exec = true;

    if (s_patch_term_console) {
        (void)dynmod_restore(s_patch_term_console, 0u);
        s_patch_term_console = 0u;
    }

    bool prev_wm = wm_sess_active;
    wm_sess_active = false;
    s_con_mirror_feeding = true;
    apply_mod_track(&s_term_mods);

    terminal_console();

    s_con_mirror_feeding = false;
    s_con_inject_pending = false;
    apply_mod_track(&s_live_mods);
    if (g_de.gfx_active && !s_de_text_paused) {
        wm_sess_active = prev_wm;
        s_con_prompt_inited = true;
        de_term_mark_dirty();
        if (!s_patch_term_console && s_de_installed) {
            (void)dynmod_hook_function((uint32_t)(uintptr_t)&terminal_console,
                                       (uint32_t)(uintptr_t)&de_terminal_console,
                                       &s_patch_term_console, 0u);
        }
        if (g_de.wins[DE_WIN_TERM].open && !g_de.wins[DE_WIN_TERM].minimized) {
            de_win_t *tw = &g_de.wins[DE_WIN_TERM];
            de_gfx_invalidate_rect(tw->x, tw->y, tw->w, tw->h);
        }
    }
    s_cpu0_in_console_or_exec = false;
    s_driving = false;
}

/* ============================================================================
 * Hooked Kernel Compositor Entrypoints
 * ============================================================================ */

static uint32_t         s_last_kern_fs_gen = 1u;
static void de_poll_kernel_fs_sync(void) {
    if (!g_de.gfx_active || s_de_text_paused) return;

    uint32_t gen = ipo_fs_get_generation();
    if (gen == 0u || gen == s_last_kern_fs_gen) return;
    s_last_kern_fs_gen = gen;

    wm_lock();
    de_fs_notify_mutated();
    if (g_de.wins[DE_WIN_FILES].open) {
        de_fs_open_dir_push(DE_S(g_de.fs_cwd), false);
    }
    de_catalog_scan_apps_if_dir_changed();
    if (g_de.start_open) {
        de_start_update_search();
    }
    de_gfx_invalidate_all();
    wm_unlock();
    serial_printf("[slate] External FS gen=%u refreshed\n", gen);
}

static void de_wm_compositor_tick(void) {
    if (smp_get_current_cpu_id() == (process_is_batch_active() ? process_get_batch_owner_cpu() : 0u)) {
        terminal_poll_serial_commands();
    }
    if (!wm_sess_active) return;
    wm_lock();
    if (!wm_sess_active || !process_wm_has_focus() || !vga_is_graphics_mode()) {
        s_de_decoder_armed = false;
        wm_unlock();
        return;
    }

    keyboard_capture_ps2_hw();
    de_pump_mouse_and_windows();
    de_pump_keyboard_locked();
    {
        for (wm_window_t *cw = wm_head; cw; ) {
            wm_window_t *cnext = cw->next;
            if (cw->close_requested_ms != 0u &&
                (uint32_t)(timer_millis() - cw->close_requested_ms) >= 800u) {
                de_force_close_ext_win(cw);
                de_gfx_invalidate_all();
            }
            cw = cnext;
        }
    }
    de_refresh_tray_telemetry();

    if (g_de.wins[DE_WIN_TERM].open && !g_de.wins[DE_WIN_TERM].minimized) {
        uint32_t now_t = timer_millis();
        bool cur_blink = ((now_t - g_de.term_last_input_ms) < 500u) || (((now_t / 500u) & 1u) == 0u);
        if (de_term_consume_dirty() ||
            (cur_blink != g_de.term_last_blink_on && vga_is_cursor_visible() && !terminal_is_input_locked())) {
            de_win_t *tw = &g_de.wins[DE_WIN_TERM];
            de_gfx_invalidate_rect(tw->x, tw->y, tw->w, tw->h);
        }
    }

    g_de.fps_frames++;
    bool hide_cur = de_is_cursor_hidden_at(g_de.virt_mx, g_de.virt_my);
    if (!de_gfx_try_fast_fullscreen_present(g_de.virt_mx, g_de.virt_my, hide_cur)) {
        de_gfx_render(g_de.virt_mx, g_de.virt_my, hide_cur, true);
    }
    wm_unlock();

    if (!wm_is_locked_by_current_cpu()) {
        de_poll_kernel_fs_sync();
        if (g_de.pending_exec || g_de.pending_power != 0) execute_pending_outside_lock();
        de_drive_original_console();
    }
}

static void de_wm_ap_service_tick(void) {
    if (s_cpu0_in_console_or_exec || s_con_mirror_feeding || s_try_exec_depth > 0 ||
        !wm_sess_active || !process_wm_has_focus() || wm_is_locked()) return;
    de_wm_cursor_service_tick();
}

static void de_wm_cursor_service_tick(void) {
    if (s_cpu0_in_console_or_exec || s_con_mirror_feeding || s_try_exec_depth > 0 ||
        !wm_sess_active || wm_is_locked()) return;
    wm_lock();
    if (s_cpu0_in_console_or_exec || s_con_mirror_feeding || s_try_exec_depth > 0 ||
        !wm_sess_active || !process_wm_has_focus() || !vga_is_graphics_mode()) {
        wm_unlock(); return;
    }
    keyboard_capture_ps2_hw();
    mouse_poll();
    if (g_de.cfg.mouse_speed_pct == 100) {
        mouse_state_t ms; mouse_get_state(&ms);
        g_de.virt_mx = ms.x; g_de.virt_my = ms.y;
    }
    bool hide_cur = de_is_cursor_hidden_at(g_de.virt_mx, g_de.virt_my);
    de_gfx_render(g_de.virt_mx, g_de.virt_my, hide_cur, true);
    wm_unlock();
}

static void de_wm_render_frame(int sw, int sh, int cursor_x, int cursor_y, bool blit_hw) {
    (void)sw; (void)sh; (void)cursor_x; (void)cursor_y; (void)blit_hw;
    if (!g_de.gfx_active) return;
    g_de.fps_frames++;
    if (wm_surface_dirty) { wm_surface_dirty = false; de_gfx_invalidate_all(); }
    bool hide_cur = de_is_cursor_hidden_at(g_de.virt_mx, g_de.virt_my);
    if (!de_gfx_try_fast_fullscreen_present(g_de.virt_mx, g_de.virt_my, hide_cur)) {
        de_gfx_render(g_de.virt_mx, g_de.virt_my, hide_cur, true);
    }
}

static void de_wm_render_frame32(int sw, int sh, int hw_w, int hw_h,
                                 int cursor_x, int cursor_y, bool blit_hw) {
    (void)sw; (void)sh; (void)hw_w; (void)hw_h; (void)cursor_x; (void)cursor_y; (void)blit_hw;
    if (!g_de.gfx_active) return;
    volatile void *fb = NULL;
    int r_w = 0, r_h = 0, r_bpp = 0;
    if (vga_gfx_get_hw_fb_info_ex(&fb, &r_w, &r_h, &r_bpp, NULL) &&
        r_w >= 640 && r_h >= 400 && (r_w != g_de.fb_w || r_h != g_de.fb_h)) {
        g_de.fb_w = r_w; g_de.fb_h = r_h;
        (void)de_gfx_ensure_buffers(r_w, r_h);
        wm_set_logical_size(r_w, r_h);
        mouse_set_bounds(r_w, r_h);
    }
    g_de.fps_frames++;
    if (wm_surface_dirty) { wm_surface_dirty = false; de_gfx_invalidate_all(); }
    bool hide_cur = de_is_cursor_hidden_at(g_de.virt_mx, g_de.virt_my);
    if (!de_gfx_try_fast_fullscreen_present(g_de.virt_mx, g_de.virt_my, hide_cur)) {
        wm_window_t *fw = wm_get_focused();
        int th = de_eff_title_h();
        if (fw && !fw->fullscreen && !fw->minimized && de_ext_win_visible(fw)) {
            de_gfx_invalidate_rect((int)fw->x - 2, (int)fw->y - th - 2,
                                   (int)fw->w + 8, (int)fw->h + th + 8);
        } else {
            de_gfx_invalidate_all();
        }
        de_gfx_render(g_de.virt_mx, g_de.virt_my, hide_cur, true);
    }
}

static bool de_wm_pump_keyboard_events(void) {
    if (!wm_sess_active) { s_de_decoder_armed = false; return false; }
    if (!process_wm_has_focus()) return false;
    de_pump_keyboard_locked();
    return true;
}

static void de_wm_session_start(void) {
    if (!g_de.gfx_active) (void)de_activate_desktop_mode();
}

static void de_wm_session_stop(void) {
    de_suspend_to_text_mode();
}

static void de_terminal_console(void) {
    if (!s_de_booted && !s_de_text_paused && !process_in_process_context()) {
        (void)de_activate_desktop_mode();
    }
    if (g_de.gfx_active && wm_session_active()) {
        de_wm_compositor_tick();
        if (g_de.pending_exec || g_de.pending_power != 0) execute_pending_outside_lock();
        return;
    }
    if (s_patch_term_console) {
        (void)dynmod_restore(s_patch_term_console, 0u);
        s_patch_term_console = 0u;
        terminal_console();
        (void)dynmod_hook_function((uint32_t)(uintptr_t)&terminal_console,
                                   (uint32_t)(uintptr_t)&de_terminal_console,
                                   &s_patch_term_console, 0u);
    }
}

/* ============================================================================
 * KMD Driver Registration, Diagnostics & Clean Unload
 * ============================================================================ */

static char de_on_char_output(char c) {
    if (g_de.mon_capture && g_de.gfx_active) {
        de_mon_capture_char(c);
        return c;
    }
    if (g_de.gfx_active && !s_de_text_paused) {
        s_exec_captured_chars++;
        de_term_mark_dirty();
    }
    return c;
}

static int de_on_command(const char *cmd, int argc, char **argv) {
    (void)argc; (void)argv;
    if (strcmp(cmd, "startde") == 0) {
        s_de_text_paused = false;
        g_de.locked = false;
        (void)de_activate_desktop_mode();
        return 0;
    }
    if (strcmp(cmd, "stopde") == 0) {
        de_suspend_to_text_mode();
        return 0;
    }
    if (g_de.gfx_active && !s_de_text_paused) {
        if (strcmp(cmd, "monitor") == 0) {
            bool lk = !wm_is_locked_by_current_cpu();
            if (lk) wm_lock();
            de_open_de_win(DE_WIN_MON, NULL);
            if (lk) wm_unlock();
            return 0;
        }
        if (strcmp(cmd, "files") == 0 || strcmp(cmd, "explorer") == 0) {
            bool lk = !wm_is_locked_by_current_cpu();
            if (lk) wm_lock();
            de_open_de_win(DE_WIN_FILES, (argc >= 2 && argv[1]) ? argv[1] : NULL);
            if (lk) wm_unlock();
            return 0;
        }
        if (strcmp(cmd, "settings") == 0) {
            bool lk = !wm_is_locked_by_current_cpu();
            if (lk) wm_lock();
            de_open_de_win(DE_WIN_SETTINGS, NULL);
            if (lk) wm_unlock();
            return 0;
        }
        if (strcmp(cmd, "edit") == 0 && argc >= 2 && argv[1]) {
            const char *cwd = terminal_get_cwd();
            char *fp = de_join_path_alloc(cwd ? cwd : "/", argv[1]);
            if (fp) {
                bool lk = !wm_is_locked_by_current_cpu();
                if (lk) wm_lock();
                de_editor_open(fp);
                if (lk) wm_unlock();
                kfree(fp);
            }
            return 0;
        }
        if (strcmp(cmd, "view") == 0 && argc >= 2 && argv[1]) {
            const char *cwd = terminal_get_cwd();
            char *fp = de_join_path_alloc(cwd ? cwd : "/", argv[1]);
            if (fp) {
                bool lk = !wm_is_locked_by_current_cpu();
                if (lk) wm_lock();
                de_viewer_open(fp);
                if (lk) wm_unlock();
                kfree(fp);
            }
            return 0;
        }
    }
    if (strcmp(cmd, "slate") == 0 || strcmp(cmd, "de") == 0) {
        if (argc >= 2 && strcmp(argv[1], "reload") == 0) {
            bool lk = !wm_is_locked_by_current_cpu();
            if (lk) wm_lock();
            de_reload_all_styles();
            if (lk) wm_unlock();
            return 0;
        }
        if (argc >= 3 && (strcmp(argv[1], "layout") == 0 || strcmp(argv[1], "theme") == 0)) {
            char arg_buf[128];
            arg_buf[0] = '\0';
            size_t pos = 0u;
            for (int i = 2; i < argc && argv[i]; i++) {
                if (i > 2 && pos + 1u < sizeof(arg_buf)) arg_buf[pos++] = ' ';
                size_t l = strlen(argv[i]);
                if (pos + l >= sizeof(arg_buf)) l = sizeof(arg_buf) - pos - 1u;
                memcpy(arg_buf + pos, argv[i], l);
                pos += l;
            }
            arg_buf[pos] = '\0';
            bool is_lay = (strcmp(argv[1], "layout") == 0);
            bool lk = !wm_is_locked_by_current_cpu();
            if (lk) wm_lock();
            bool ok = false;
            if (is_lay) {
                ok = de_layout_apply(arg_buf);
            } else {
                g_de.cfg.custom_wp_c1 = 0u; g_de.cfg.custom_wp_c2 = 0u; g_de.cfg.custom_wp_mode = 99u;
                ok = de_theme_apply(arg_buf);
            }
            if (ok) de_cfg_save();
            if (lk) wm_unlock();
            serial_printf("[slate] %s '%s' -> %s\n", argv[1], arg_buf, ok ? "OK" : "not found");
            return 0;
        }
        k_kmalloc_stats_t ks; kmalloc_get_stats(&ks);
        serial_printf("[slate] status active=%d res=%dx%d fps=%u render_us=%u theme=%s layout=%s apps=%d themes=%d layouts=%d ext=%d kheap_used=%u\n",
                      g_de.gfx_active ? 1 : 0, g_de.fb_w, g_de.fb_h,
                      (unsigned)g_de.fps_value, (unsigned)g_de.last_render_us,
                      DE_S(g_de.theme.name), DE_S(g_de.layout.name),
                      g_de.app_count, g_de.theme_count, g_de.layout_count, g_de.provider_count,
                      (unsigned)ks.heap_used);
        if (argc >= 2 && strcmp(argv[1], "bench") == 0 && g_de.gfx_active) {
            bool need_lock = !wm_is_locked_by_current_cpu();
            if (need_lock) wm_lock();
            /* Direct micro-benchmark: warmup once so steady-state leak delta is measured accurately */
            char *saved_cwd = de_strdup(DE_S(g_de.fs_cwd));
            (void)de_edit_set(&g_de.start_search, &g_de.start_search_len, &g_de.start_search_cap, "maze");
            de_start_update_search();
            de_edit_clear(&g_de.start_search, &g_de.start_search_len, &g_de.start_search_cap);
            de_start_update_search();
            de_fs_open_dir_push("/applications", false);
            de_fs_open_dir_push("/system", false);
            de_fs_open_dir_push(saved_cwd ? saved_cwd : "/home/user", false);

            k_kmalloc_stats_t k0, k1;
            kmalloc_get_stats(&k0);
            uint64_t t0 = timer_nanos();
            for (int i = 0; i < 60; i++) {
                g_de.start_open = !g_de.start_open;
                de_gfx_invalidate_all();
                de_gfx_render(g_de.virt_mx, g_de.virt_my, false, true);
            }
            g_de.start_open = false;
            de_gfx_invalidate_all();
            de_gfx_render(g_de.virt_mx, g_de.virt_my, false, true);
            uint64_t start_toggle_us = (timer_nanos() - t0) / 1000ULL;

            uint64_t t1 = timer_nanos();
            de_start_update_search();
            for (int i = 0; i < 40; i++) {
                (void)de_edit_set(&g_de.start_search, &g_de.start_search_len, &g_de.start_search_cap, "maze");
                de_start_update_search();
                de_edit_clear(&g_de.start_search, &g_de.start_search_len, &g_de.start_search_cap);
                de_start_update_search();
            }
            uint64_t search_40_us = (timer_nanos() - t1) / 1000ULL;

            uint64_t t2 = timer_nanos();
            for (int i = 0; i < 40; i++) {
                de_fs_open_dir_push("/applications", false);
                de_fs_open_dir_push("/system", false);
            }
            de_fs_open_dir_push(saved_cwd ? saved_cwd : "/home/user", false);
            uint64_t dir_80_us = (timer_nanos() - t2) / 1000ULL;
            kmalloc_get_stats(&k1);
            if (saved_cwd) kfree(saved_cwd);
            if (need_lock) wm_unlock();

            serial_printf("[slate_bench] start_60_frames_us=%llu search_40_us=%llu dir_80_us=%llu heap_before=%u heap_after=%u delta=%d\n",
                          (unsigned long long)start_toggle_us,
                          (unsigned long long)search_40_us,
                          (unsigned long long)dir_80_us,
                          (unsigned)k0.heap_used, (unsigned)k1.heap_used,
                          (int)k1.heap_used - (int)k0.heap_used);
        }
        return 0;
    }
    return -1;
}

static kmod_hooks_t s_ipo_de_hooks = {
    .name           = "slate",
    .flags          = 0u,
    .on_tick        = NULL,
    .on_key         = NULL,
    .on_command     = de_on_command,
    .on_char_output = de_on_char_output,
};

int kmd_main_init(void) {
    if (s_de_installed) return 0;
    (void)dynmod_authorize(0u, 0x49504F4Du);
    s_hw_vga_mem = vga_get_memory();
    s_vga_text_restore_active = false;
    s_con_mirror_feeding = false;
    s_con_prompt_inited = false;
    s_con_inject_pending = false;
    s_cpu0_in_console_or_exec = false;
    s_try_exec_depth = 0;
    memset(&s_live_mods, 0, sizeof(s_live_mods));
    memset(&s_term_mods, 0, sizeof(s_term_mods));

    memset(&g_de, 0, sizeof(g_de));
    for (int i = 0; i < DE_WIN_COUNT; i++) g_de.z_order[i] = i;
    g_de.active_de_win = -1;
    g_de.desk_sel_idx = -1;
    g_de.fs_sel = -1;
    g_de.start_hover = -1;
    g_de.mon_sel_pid = -1;
    g_de.de_top_focus = true;
    de_strlcpy(g_de.clock_str, "--:--:--", sizeof(g_de.clock_str));
    de_strlcpy(g_de.date_str, "--.--.----", sizeof(g_de.date_str));
    de_strlcpy(g_de.lang_str, "EN", sizeof(g_de.lang_str));

    de_apps_init_defaults();
    de_fs_ensure_system_tree();
    de_locales_init();
    de_cfg_load();
    (void)de_locale_load((g_de.cfg.locale_code && g_de.cfg.locale_code[0]) ? g_de.cfg.locale_code : "en");
    de_themes_init();
    de_layouts_init();
    de_settings_init();
    de_term_init();
    de_catalog_scan_apps(true);
    de_fs_open_dir_push("/home/user", true);
    de_fs_refresh_storage_stats();

    /* Register Shared Settings Hook API before exposing driver */
    k_ipo_ext_desc_t ed;
    memset(&ed, 0, sizeof(ed));
    ed.name        = SLATE_SETTINGS_EXT_NAME;
    ed.category    = "desktop";
    ed.description = "Slate Shell Extensible Settings Registry";
    ed.flags       = IPO_EXT_FLAG_KERNEL | IPO_EXT_FLAG_ACTIVE | IPO_EXT_FLAG_UPDATABLE;
    ed.invoke      = de_ext_settings_invoke;
    s_ext_settings_id = ipo_ext_register(&ed, 0u);
    ipo_register_syscall(IPO_SYSCALL_SLATE_SETTINGS_CALL, (void *)&de_ext_syscall_handler);
    s_syscall_reg = true;

    if (kmod_register_hooks(&s_ipo_de_hooks) != 0) {
        serial_printf("[slate] failed to register kmod hooks\n");
        return -1;
    }

    if (dynmod_hook_function((uint32_t)(uintptr_t)&terminal_console,
                             (uint32_t)(uintptr_t)&de_terminal_console,
                             &s_patch_term_console, 0u) != 0) {
        kmod_unregister_hooks("slate");
        serial_printf("[slate] failed to hook terminal_console\n");
        return -1;
    }

    s_de_installed = true;
    s_last_kern_fs_gen = ipo_fs_get_generation();
    de_push_notif("Slate", TR("notif.ready", "Slate shell loaded and ready"), T_COL(green));
    serial_printf("[slate] Initialized Slate Graphical Shell (theme=%s, layout=%s)\n",
                  DE_S(g_de.theme.name), DE_S(g_de.layout.name));
    return 0;
}

int kmd_main_cleanup(void) {
    if (!s_de_installed) return 0;
    de_suspend_to_text_mode();
    if (s_patch_term_console) {
        (void)dynmod_restore(s_patch_term_console, 0u);
        s_patch_term_console = 0u;
    }
    if (s_syscall_reg) {
        ipo_unregister_syscall(IPO_SYSCALL_SLATE_SETTINGS_CALL);
        s_syscall_reg = false;
    }
    if (s_ext_settings_id != 0u) {
        (void)ipo_ext_unregister(s_ext_settings_id, 0u);
        s_ext_settings_id = 0u;
    }
    de_gfx_free_buffers();
    de_free_all_state();
    kmod_unregister_hooks("slate");
    s_de_installed = false;
    s_de_booted = false;
    return 0;
}
