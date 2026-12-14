#include "slate_common.h"
#include <ipo/mic.h>

extern void de_mon_capture_char(char c);
extern int ipo_ext_call(const char *name, uint32_t op, uintptr_t a0, uintptr_t a1, uintptr_t a2, uintptr_t a3);

static ipo_mic_handle_t s_set_mic_h = 0u;
static bool s_set_mic_testing = false;
static uint32_t s_set_mic_last_peak = 0u;
static uint32_t s_set_mic_last_poll_ms = 0u;

static void stop_mic_test_stream(void) {
    if (s_set_mic_h != 0u) {
        (void)ipo_ext_call("audio.microphone", IPO_MIC_OP_CLOSE, (uintptr_t)s_set_mic_h, 0u, 0u, 0u);
        s_set_mic_h = 0u;
    }
    s_set_mic_testing = false;
}

void de_settings_mic_tick(void) {
    bool on_sound = g_de.wins[DE_WIN_SETTINGS].open && !g_de.wins[DE_WIN_SETTINGS].minimized && g_de.set_tab == 2;
    if (!on_sound) {
        if (s_set_mic_testing) stop_mic_test_stream();
        return;
    }
    uint32_t now = timer_millis();
    if ((uint32_t)(now - s_set_mic_last_poll_ms) < 40u) return;
    s_set_mic_last_poll_ms = now;

    if (s_set_mic_testing && s_set_mic_h != 0u) {
        int16_t tmp[512];
        for (int p = 0; p < 4; p++) {
            int got = ipo_ext_call("audio.microphone", IPO_MIC_OP_READ_S16, (uintptr_t)s_set_mic_h, (uintptr_t)tmp, 256u, 0u);
            if (got <= 0) break;
        }
    }
    ipo_mic_info_t mi;
    memset(&mi, 0, sizeof(mi));
    if (ipo_ext_call("audio.microphone", IPO_MIC_OP_GET_INFO, (uintptr_t)&mi, 0u, 0u, 0u) == 0) {
        uint32_t pk = (mi.peak_l > mi.peak_r) ? mi.peak_l : mi.peak_r;
        if (s_set_mic_testing || pk != s_set_mic_last_peak) {
            s_set_mic_last_peak = pk;
            const de_win_t *w = &g_de.wins[DE_WIN_SETTINGS];
            int th = de_eff_title_h();
            de_gfx_invalidate_rect(w->x + 150, w->y + th + 200, w->w - 160, 175);
        }
    }
}

static int s_rtc_edit_yr = 2026;
static int s_rtc_edit_mo = 12;
static int s_rtc_edit_dy = 13;
static int s_rtc_edit_hr = 12;
static int s_rtc_edit_mi = 0;
static int s_rtc_edit_sc = 0;
static bool s_rtc_edit_init = false;
static uint32_t s_mon_last_ps_ms = 0u;

static void sync_rtc_editor_from_hw(void) {
    char tbuf[32], dbuf[32];
    memset(tbuf, 0, sizeof(tbuf));
    memset(dbuf, 0, sizeof(dbuf));
    if (rtc_format_buf("YYYY-MM-DD", dbuf, sizeof(dbuf)) >= 10 && dbuf[0] >= '0' && dbuf[0] <= '9') {
        s_rtc_edit_yr = (dbuf[0]-'0')*1000 + (dbuf[1]-'0')*100 + (dbuf[2]-'0')*10 + (dbuf[3]-'0');
        s_rtc_edit_mo = (dbuf[5]-'0')*10 + (dbuf[6]-'0');
        s_rtc_edit_dy = (dbuf[8]-'0')*10 + (dbuf[9]-'0');
    }
    if (rtc_format_buf("HH:MM:SS", tbuf, sizeof(tbuf)) >= 8 && tbuf[0] >= '0' && tbuf[0] <= '9') {
        s_rtc_edit_hr = (tbuf[0]-'0')*10 + (tbuf[1]-'0');
        s_rtc_edit_mi = (tbuf[3]-'0')*10 + (tbuf[4]-'0');
        s_rtc_edit_sc = (tbuf[6]-'0')*10 + (tbuf[7]-'0');
    }
    s_rtc_edit_init = true;
}

void de_settings_init(void) {
    g_de.set_tab = 0;
    g_de.set_scroll = 0;
    (void)de_edit_set(&g_de.set_theme_new, &g_de.set_theme_new_len, &g_de.set_theme_new_cap, "My Theme");
    (void)de_edit_set(&g_de.set_pin_buf, &g_de.set_pin_len, &g_de.set_pin_cap, DE_S(g_de.cfg.lock_pin));
    (void)de_edit_set(&g_de.set_assoc_ext, &g_de.set_assoc_ext_len, &g_de.set_assoc_ext_cap, ".txt");
    sync_rtc_editor_from_hw();
}

static void save_autostart_cfg(void) {
    char *buf = de_strdup("# IPO_OS Autostart Entries (path|enabled)\n");
    int blen = buf ? (int)strlen(buf) : 0;
    int bcap = buf ? (blen + 1) : 0;
    for (int i = 0; i < g_de.app_count; i++) {
        if (g_de.apps[i].autostart && g_de.apps[i].exec_cmd) {
            char *line = de_str_fmt("%s|1\n", g_de.apps[i].exec_cmd);
            if (line) {
                (void)de_edit_append(&buf, &blen, &bcap, line);
                kfree(line);
            }
        }
    }
    if (buf) {
        (void)de_safe_write_text(DE_AUTOSTART_PATH, buf);
        kfree(buf);
    }
}

static const char *set_tab_label(int i) {
    switch (i) {
    case 0: return TR("set.tab.0", "Personalization");
    case 1: return TR("set.tab.1", "Display");
    case 2: return TR("set.tab.2", "Sound");
    case 3: return TR("set.tab.3", "Keyboard & Mouse");
    case 4: return TR("set.tab.4", "Date & Time");
    case 5: return TR("set.tab.5", "Users");
    case 6: return TR("set.tab.6", "Applications");
    case 7: return TR("set.tab.7", "System");
    case 8: return TR("set.tab.8", "About");
    default: return "";
    }
}

static const uint32_t s_accent_swatches[6] = {
    0xFF3584E4u, 0xFFE59819u, 0xFF3FB950u, 0xFFE95420u, 0xFF9E64E8u, 0xFF14B8A6u
};

static const uint32_t s_wp_swatches[6][2] = {
    { 0xFF10151Fu, 0xFF1C273Au },
    { 0xFF1A1026u, 0xFF32184Au },
    { 0xFF0D201Au, 0xFF163A2Eu },
    { 0xFF231312u, 0xFF421E1Bu },
    { 0xFF0F172Au, 0xFF1E3A5Fu },
    { 0xFFC8D4E6u, 0xFFDDE5F0u }
};

static void draw_btn_pill(int x, int y, int w, int h, const char *lbl, bool active,
                          int cx0, int cy0, int cx1, int cy1) {
    de_draw_round_rect_clip(x, y, w, h, active ? T_COL(accent) : T_COL(btn_idle),
                            active ? T_COL(accent_hi) : T_COL(win_border), cx0, cy0, cx1, cy1);
    de_draw_text_maxw_clip(x + 8, y + (h - 16) / 2, w - 12, lbl,
                           active ? 0xFFFFFFFFu : T_COL(text), 1, cx0, cy0, cx1, cy1);
}

void de_settings_draw(const de_win_t *w, bool focused, int cx0, int cy0, int cx1, int cy1) {
    (void)focused;
    int th = de_eff_title_h();
    int bx = w->x + 1;
    int by = w->y + (w->fullscreen ? 0 : (th + 2));
    int bw = w->w - 2;
    int bh = w->h - (w->fullscreen ? 0 : (th + 3));
    if (bw < 380 || bh < 240) return;

    de_draw_rect_clip(bx, by, bw, bh, T_COL(win_bg), cx0, cy0, cx1, cy1);

    /* Left Category Sidebar (166px) */
    int side_w = 166;
    de_draw_rect_clip(bx, by, side_w, bh, T_COL(sidebar_bg), cx0, cy0, cx1, cy1);
    de_draw_rect_clip(bx + side_w, by, 1, bh, T_COL(win_border), cx0, cy0, cx1, cy1);
    de_draw_text_clip(bx + 10, by + 8, TR("set.title", "SLATE SETTINGS"), T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);

    int ty = by + 32;
    for (int i = 0; i < 9; i++) {
        bool act = (g_de.set_tab == i);
        if (act) de_draw_round_rect_clip(bx + 6, ty, side_w - 12, 24, T_COL(btn_active), T_COL(accent), cx0, cy0, cx1, cy1);
        de_draw_text_maxw_clip(bx + 12, ty + 4, side_w - 20, set_tab_label(i),
                               act ? T_COL(text) : T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        ty += 26;
    }

    if (g_de.provider_count > 0) {
        ty += 4;
        de_draw_rect_clip(bx + 10, ty, side_w - 20, 1, T_COL(win_border), cx0, cy0, cx1, cy1);
        ty += 6;
        de_draw_text_clip(bx + 10, ty, TR("set.extensions", "EXTENSIONS"), T_COL(text_muted), 1, cx0, cy0, cx1, cy1);
        ty += 20;
        int tab_n = 9;
        for (int i = 0; i < g_de.provider_count; i++) {
            if (!g_de.providers[i].active) continue;
            if (ty + 24 > by + bh - 6) break;
            bool act = (g_de.set_tab == tab_n);
            if (act) de_draw_round_rect_clip(bx + 6, ty, side_w - 12, 24, T_COL(btn_active), T_COL(amber), cx0, cy0, cx1, cy1);
            de_draw_text_maxw_clip(bx + 12, ty + 4, side_w - 20, DE_S(g_de.providers[i].title),
                                   act ? T_COL(text) : T_COL(amber), 1, cx0, cy0, cx1, cy1);
            ty += 26;
            tab_n++;
        }
    }

    int px = bx + side_w + 14;
    int py = by + 12;
    int pw = bw - side_w - 24;
    char buf[160];

    if (g_de.set_tab == 0) {
        de_draw_text_clip(px, py, TR("set.pers.title", "Personalization, Themes & Layouts"), T_COL(text), 1, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + pw - 124, py - 2, 124, 22, TR("set.pers.reload", "Reload Files"), false, cx0, cy0, cx1, cy1);

        de_draw_text_clip(px, py + 22, TR("set.pers.themes", "Theme (.thm):"), T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        int tx = px;
        for (int i = 0; i < g_de.theme_count && tx + 128 <= px + pw; i++) {
            bool act = (de_strcasecmp(g_de.themes[i].name, g_de.cfg.theme_name) == 0);
            draw_btn_pill(tx, py + 40, 128, 22, DE_S(g_de.themes[i].name), act, cx0, cy0, cx1, cy1);
            tx += 134;
        }

        de_draw_text_clip(px, py + 68, TR("set.pers.layouts", "Layout (.lay):"), T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        tx = px;
        for (int i = 0; i < g_de.layout_count && tx + 132 <= px + pw; i++) {
            bool act = (de_strcasecmp(g_de.layouts[i].name, DE_S(g_de.layout.name)) == 0);
            draw_btn_pill(tx, py + 86, 132, 22, DE_S(g_de.layouts[i].name), act, cx0, cy0, cx1, cy1);
            tx += 138;
        }

        de_draw_text_clip(px, py + 114, TR("set.pers.accent", "Accent & Wallpaper:"), T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        for (int i = 0; i < 6; i++) {
            bool act = (g_de.theme.accent == s_accent_swatches[i]);
            de_draw_round_rect_clip(px + i * 28, py + 132, 24, 20, s_accent_swatches[i],
                                    act ? 0xFFFFFFFFu : T_COL(win_border), cx0, cy0, cx1, cy1);
        }
        static const char *const wpn[4] = { "Grad", "Horiz", "Grid", "Solid" };
        for (int i = 0; i < 4; i++) {
            draw_btn_pill(px + 180 + i * 58, py + 132, 54, 20, wpn[i], g_de.theme.wp_mode == (uint32_t)i, cx0, cy0, cx1, cy1);
        }
        for (int i = 0; i < 6; i++) {
            de_draw_round_rect_clip(px + i * 38, py + 158, 32, 18, s_wp_swatches[i][0],
                                    (g_de.theme.bg_top == s_wp_swatches[i][0]) ? 0xFFFFFFFFu : T_COL(win_border),
                                    cx0, cy0, cx1, cy1);
        }

        /* Live Layout Toggles (immediately reflected without reboot) */
        draw_btn_pill(px,       py + 184, 108, 22,
                      g_de.layout.tb_edge == DE_EDGE_TOP ? "Bar: Top" : "Bar: Bottom",
                      g_de.layout.tb_edge == DE_EDGE_TOP, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 114, py + 184, 118, 22,
                      g_de.layout.tb_item_align == DE_ALIGN_CENTER ? "Align: Center" : "Align: Left",
                      g_de.layout.tb_item_align == DE_ALIGN_CENTER, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 238, py + 184, 128, 22,
                      g_de.layout.desk_label_align == DE_ALIGN_CENTER ? "Labels: Center" : "Labels: Left",
                      g_de.layout.desk_label_align == DE_ALIGN_CENTER, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 372, py + 184, 118, 22,
                      g_de.layout.sm_style == DE_START_MODERN ? "Start: Modern" : "Start: Classic",
                      g_de.layout.sm_style == DE_START_MODERN, cx0, cy0, cx1, cy1);

        draw_btn_pill(px,       py + 210, 108, 22,
                      g_de.layout.win_btn_style == DE_BTN_FLAT ? "Style: Flat" : "Style: Pill",
                      g_de.layout.win_btn_style == DE_BTN_FLAT, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 114, py + 210, 118, 22,
                      g_de.layout.win_btn_side == 0 ? "Order: Right" : "Order: Left",
                      g_de.layout.win_btn_side == 1, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 238, py + 210, 128, 22,
                      g_de.layout.tb_floating ? "Dock: Float" : "Dock: Full",
                      g_de.layout.tb_floating, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 372, py + 210, 118, 22,
                      g_de.cfg.anim_enabled ? "Anim: On" : "Anim: Off",
                      g_de.cfg.anim_enabled, cx0, cy0, cx1, cy1);

        de_draw_text_clip(px, py + 240, TR("set.pers.newthm", "Name to save custom .thm / .lay:"), T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        de_draw_round_rect_clip(px, py + 258, 194, 24, T_COL(term_bg),
                                g_de.set_theme_focus ? T_COL(accent_hi) : T_COL(win_border), cx0, cy0, cx1, cy1);
        char *tshow = de_str_fmt("%s%s", de_tail_view(DE_S(g_de.set_theme_new), 20), g_de.set_theme_focus ? "_" : "");
        if (tshow) {
            de_draw_text_maxw_clip(px + 8, py + 262, 178, tshow, T_COL(text), 1, cx0, cy0, cx1, cy1);
            kfree(tshow);
        }
        draw_btn_pill(px + 202, py + 258, 96, 24, "Save .thm", true, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 304, py + 258, 96, 24, "Save .lay", true, cx0, cy0, cx1, cy1);

        de_draw_rect_clip(px, py + 290, pw, 1, T_COL(win_border), cx0, cy0, cx1, cy1);
        de_draw_text_clip(px, py + 298, TR("set.pers.sizing", "Live Interface Sizing:"), T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);

        snprintf(buf, sizeof(buf), "Bar:%d", de_eff_panel_h());
        de_draw_text_clip(px, py + 322, buf, T_COL(text), 1, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 72, py + 318, 28, 22, "-", false, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 104, py + 318, 28, 22, "+", false, cx0, cy0, cx1, cy1);

        snprintf(buf, sizeof(buf), "Title:%d", de_eff_title_h());
        de_draw_text_clip(px + 150, py + 322, buf, T_COL(text), 1, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 226, py + 318, 28, 22, "-", false, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 258, py + 318, 28, 22, "+", false, cx0, cy0, cx1, cy1);

        snprintf(buf, sizeof(buf), "Icon:%d", de_eff_desk_icon_sz());
        de_draw_text_clip(px + 304, py + 322, buf, T_COL(text), 1, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 372, py + 318, 28, 22, "-", false, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 404, py + 318, 28, 22, "+", false, cx0, cy0, cx1, cy1);

        snprintf(buf, sizeof(buf), "Brd:%d", de_eff_border_px());
        de_draw_text_clip(px + 448, py + 322, buf, T_COL(text), 1, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 506, py + 318, 34, 22, "+B", false, cx0, cy0, cx1, cy1);

        de_draw_text_maxw_clip(px, py + 350, pw, "Files: /system/themes/*.thm & /system/layouts/*.lay (Ctrl+S reloads)",
                               T_COL(text_muted), 1, cx0, cy0, cx1, cy1);
    } else if (g_de.set_tab == 1) {
        de_draw_text_clip(px, py, TR("set.disp.title", "Display & Graphics Stack"), T_COL(text), 1, cx0, cy0, cx1, cy1);
        snprintf(buf, sizeof(buf), "%s: %d x %d (32bpp ARGB)", TR("set.disp.cur", "Current Resolution"), g_de.fb_w, g_de.fb_h);
        de_draw_text_clip(px, py + 28, buf, T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);
        snprintf(buf, sizeof(buf), "VirtIO-GPU Display: %s | BGA: %s",
                 virtio_gpu_scanout_has_display() ? "Active" : "Standard VBE/LFB",
                 vbe_bga_is_enabled() ? "Enabled" : "No");
        de_draw_text_clip(px, py + 50, buf, T_COL(text_dim), 1, cx0, cy0, cx1, cy1);

        de_draw_text_clip(px, py + 84, TR("set.disp.switch", "Switch Resolution Live:"), T_COL(text), 1, cx0, cy0, cx1, cy1);
        static const char *const res_lbl[4] = { "800x600", "1024x768", "1280x720", "1600x900" };
        static const int res_wh[4][2] = { {800,600}, {1024,768}, {1280,720}, {1600,900} };
        for (int i = 0; i < 4; i++) {
            bool act = (g_de.fb_w == res_wh[i][0] && g_de.fb_h == res_wh[i][1]);
            draw_btn_pill(px + i * 96, py + 110, 90, 28, res_lbl[i], act, cx0, cy0, cx1, cy1);
        }

        draw_btn_pill(px, py + 156, 220, 28,
                      g_de.cfg.show_fps_tray ? TR("set.disp.fps_on", "Tray FPS: Visible")
                                             : TR("set.disp.fps_off", "Tray FPS: Hidden"),
                      g_de.cfg.show_fps_tray, cx0, cy0, cx1, cy1);
    } else if (g_de.set_tab == 2) {
        de_draw_text_clip(px, py, TR("set.snd.title", "Sound & Audio Subsystem"), T_COL(text), 1, cx0, cy0, cx1, cy1);
        const char *bk = audio_get_backend_name();
        k_audio_stats_t ast; memset(&ast, 0, sizeof(ast)); audio_get_stats(&ast);
        snprintf(buf, sizeof(buf), "%s: %s (%u Hz)", TR("set.snd.drv", "Audio Driver"), bk ? bk : "None", (unsigned)ast.sample_rate);
        de_draw_text_clip(px, py + 28, buf, T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);

        snprintf(buf, sizeof(buf), "%s: %d%% %s", TR("set.snd.vol", "Master Volume"), g_de.cfg.master_vol, g_de.cfg.muted ? "(MUTED)" : "");
        de_draw_text_clip(px, py + 62, buf, T_COL(text), 1, cx0, cy0, cx1, cy1);
        draw_btn_pill(px, py + 88, 36, 28, "-", false, cx0, cy0, cx1, cy1);
        de_draw_round_rect_clip(px + 42, py + 88, 180, 28, T_COL(term_bg), T_COL(win_border), cx0, cy0, cx1, cy1);
        de_draw_rect_clip(px + 44, py + 90, (176 * g_de.cfg.master_vol) / 100, 24, T_COL(accent), cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 228, py + 88, 36, 28, "+", false, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 270, py + 88, 76, 28, g_de.cfg.muted ? "Unmute" : "Mute", g_de.cfg.muted, cx0, cy0, cx1, cy1);

        draw_btn_pill(px, py + 132, 160, 28, TR("set.snd.test", "Test Tone"), true, cx0, cy0, cx1, cy1);
        snprintf(buf, sizeof(buf), "Refills: %u | Underruns: %u | IRQs: %u",
                 (unsigned)ast.refill_count, (unsigned)ast.underrun_count, (unsigned)ast.irq_count);
        de_draw_text_clip(px, py + 170, buf, T_COL(text_dim), 1, cx0, cy0, cx1, cy1);

        /* Hardware Microphone Driver Section (audio.microphone) */
        de_draw_rect_clip(px, py + 194, pw, 1, T_COL(win_border), cx0, cy0, cx1, cy1);
        de_draw_text_clip(px, py + 202, "Microphone Input Driver:", T_COL(text), 1, cx0, cy0, cx1, cy1);

        ipo_mic_info_t mi;
        memset(&mi, 0, sizeof(mi));
        bool have_mic = (ipo_ext_call("audio.microphone", IPO_MIC_OP_GET_INFO, (uintptr_t)&mi, 0u, 0u, 0u) == 0);
        if (have_mic) {
            snprintf(buf, sizeof(buf), "Device: %s (%u Hz%s)",
                     mi.device_name, (unsigned)mi.sample_rate,
                     mi.capture_supported ? "" : ", No Capture HW");
            de_draw_text_maxw_clip(px, py + 222, pw, buf,
                                   mi.capture_supported ? T_COL(accent_hi) : T_COL(text_muted), 1, cx0, cy0, cx1, cy1);

            const char *src_n = (mi.source == IPO_MIC_SRC_LINE_IN) ? "Line-In"
                              : (mi.source == IPO_MIC_SRC_MIXER) ? "Mix" : "Mic";
            snprintf(buf, sizeof(buf), "Mic Gain: %u%% | Source: %s %s",
                     (unsigned)mi.gain_pct, src_n, mi.muted ? "(MUTED)" : "");
            de_draw_text_clip(px, py + 242, buf, T_COL(text), 1, cx0, cy0, cx1, cy1);

            draw_btn_pill(px, py + 264, 32, 26, "-", false, cx0, cy0, cx1, cy1);
            de_draw_round_rect_clip(px + 38, py + 264, 140, 26, T_COL(term_bg), T_COL(win_border), cx0, cy0, cx1, cy1);
            int gfill = (136 * (int)mi.gain_pct) / 200;
            if (gfill > 136) gfill = 136;
            if (gfill > 0) de_draw_rect_clip(px + 40, py + 266, gfill, 22, T_COL(accent), cx0, cy0, cx1, cy1);
            draw_btn_pill(px + 184, py + 264, 32, 26, "+", false, cx0, cy0, cx1, cy1);
            draw_btn_pill(px + 222, py + 264, 68, 26, mi.muted ? "Unmute" : "Mute", mi.muted != 0u, cx0, cy0, cx1, cy1);
            draw_btn_pill(px + 296, py + 264, 62, 26, "+20dB", mi.boost_20db != 0u, cx0, cy0, cx1, cy1);
            draw_btn_pill(px + 364, py + 264, 78, 26, src_n, false, cx0, cy0, cx1, cy1);

            draw_btn_pill(px, py + 300, 96, 26, s_set_mic_testing ? "Stop Mic" : "Test Mic",
                          s_set_mic_testing, cx0, cy0, cx1, cy1);
            int vu_w = pw - 108;
            if (vu_w < 120) vu_w = 120;
            de_draw_round_rect_clip(px + 104, py + 300, vu_w, 26, T_COL(term_bg), T_COL(win_border), cx0, cy0, cx1, cy1);
            uint32_t pk = (mi.peak_l > mi.peak_r) ? mi.peak_l : mi.peak_r;
            int pfill = ((vu_w - 4) * (int)pk) / 1000;
            if (pfill > vu_w - 4) pfill = vu_w - 4;
            uint32_t vcol = (pk > 850u) ? 0xFFF87171u : ((pk > 600u) ? 0xFFFBBF24u : 0xFF34D399u);
            if (pfill > 0) de_draw_rect_clip(px + 106, py + 302, pfill, 22, vcol, cx0, cy0, cx1, cy1);

            snprintf(buf, sizeof(buf), "Peak: L=%u%% R=%u%% | RMS: %u%% | Captured: %llu",
                     (unsigned)(mi.peak_l / 10u), (unsigned)(mi.peak_r / 10u),
                     (unsigned)(mi.rms_l / 10u), (unsigned long long)mi.frames_captured);
            de_draw_text_maxw_clip(px, py + 334, pw, buf, T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        } else {
            de_draw_text_clip(px, py + 224, "Microphone driver (/drivers/microphone) not loaded.",
                              T_COL(text_muted), 1, cx0, cy0, cx1, cy1);
        }
    } else if (g_de.set_tab == 3) {
        de_draw_text_clip(px, py, TR("set.inp.title", "Keyboard & Mouse"), T_COL(text), 1, cx0, cy0, cx1, cy1);
        snprintf(buf, sizeof(buf), "%s: %d%%", TR("set.inp.speed", "Pointer Speed"), g_de.cfg.mouse_speed_pct);
        de_draw_text_clip(px, py + 28, buf, T_COL(text), 1, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 210, py + 24, 34, 24, "-", false, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 250, py + 24, 34, 24, "+", false, cx0, cy0, cx1, cy1);

        snprintf(buf, sizeof(buf), "%s: %dx", TR("set.inp.cursz", "Cursor Scale"), g_de.cfg.cursor_scale);
        de_draw_text_clip(px, py + 58, buf, T_COL(text), 1, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 210, py + 54, 34, 24, "1x", g_de.cfg.cursor_scale == 1, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 248, py + 54, 34, 24, "2x", g_de.cfg.cursor_scale == 2, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 286, py + 54, 34, 24, "3x", g_de.cfg.cursor_scale == 3, cx0, cy0, cx1, cy1);

        snprintf(buf, sizeof(buf), "Double Click: %d ms | Swap Buttons: %s",
                 g_de.cfg.dbl_click_ms, g_de.cfg.swap_buttons ? "Yes" : "No");
        de_draw_text_clip(px, py + 88, buf, T_COL(text), 1, cx0, cy0, cx1, cy1);
        draw_btn_pill(px, py + 112, 160, 26, g_de.cfg.swap_buttons ? "Left-hand: On" : "Left-hand: Off",
                      g_de.cfg.swap_buttons, cx0, cy0, cx1, cy1);

        de_draw_rect_clip(px, py + 148, pw, 1, T_COL(win_border), cx0, cy0, cx1, cy1);
        de_draw_text_clip(px, py + 158, TR("set.inp.layouts", "Keyboard Layouts (Kernel Keymap):"), T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);
        uint32_t kcnt = dynamic_keymap_get_count();
        uint32_t kact = dynamic_keymap_get_active_index();
        for (uint32_t i = 0; i < kcnt && i < 6; i++) {
            const char *kn = dynamic_keymap_get_slot_name(i);
            bool en = dynamic_keymap_is_slot_enabled(i);
            snprintf(buf, sizeof(buf), "[%u] %s%s", (unsigned)i, kn ? kn : "?", en ? "" : " (disabled)");
            draw_btn_pill(px, py + 184 + (int)i * 28, 280, 24, buf, i == kact, cx0, cy0, cx1, cy1);
        }
    } else if (g_de.set_tab == 4) {
        if (!s_rtc_edit_init) sync_rtc_editor_from_hw();
        de_draw_text_clip(px, py, TR("set.rtc.title", "Date & Hardware Clock (RTC)"), T_COL(text), 1, cx0, cy0, cx1, cy1);
        snprintf(buf, sizeof(buf), "Current Time: %s  |  Date: %s", g_de.clock_str, g_de.date_str);
        de_draw_text_clip(px, py + 28, buf, T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);

        snprintf(buf, sizeof(buf), "Edit Date: %04d-%02d-%02d  Time: %02d:%02d",
                 s_rtc_edit_yr, s_rtc_edit_mo, s_rtc_edit_dy, s_rtc_edit_hr, s_rtc_edit_mi);
        de_draw_text_clip(px, py + 62, buf, T_COL(text), 1, cx0, cy0, cx1, cy1);

        static const char *const fl[5] = { "Year", "Mon", "Day", "Hour", "Min" };
        for (int i = 0; i < 5; i++) {
            int fx = px + i * 74;
            de_draw_text_clip(fx + 8, py + 88, fl[i], T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
            draw_btn_pill(fx, py + 108, 32, 24, "-", false, cx0, cy0, cx1, cy1);
            draw_btn_pill(fx + 36, py + 108, 32, 24, "+", false, cx0, cy0, cx1, cy1);
        }
        draw_btn_pill(px, py + 146, 170, 28, TR("set.rtc.write", "Write CMOS / RTC"), true, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 180, py + 146, 140, 28, TR("set.rtc.sync", "Sync Fields"), false, cx0, cy0, cx1, cy1);

        de_draw_text_clip(px, py + 190, TR("set.rtc.fmt", "Date Display Format:"), T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        draw_btn_pill(px, py + 212, 110, 26, "DD.MM.YYYY", false, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 116, py + 212, 110, 26, "YYYY-MM-DD", false, cx0, cy0, cx1, cy1);
    } else if (g_de.set_tab == 5) {
        de_draw_text_clip(px, py, TR("set.usr.title", "User Profile & Security"), T_COL(text), 1, cx0, cy0, cx1, cy1);
        de_draw_text_clip(px, py + 32, TR("set.usr.name", "Username:"), T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        de_draw_round_rect_clip(px, py + 52, 220, 26, T_COL(term_bg),
                                g_de.set_user_focus ? T_COL(accent_hi) : T_COL(win_border), cx0, cy0, cx1, cy1);
        char *ushow = de_str_fmt("%s%s", de_tail_view(DE_S(g_de.cfg.user_name), 24), g_de.set_user_focus ? "_" : "");
        if (ushow) {
            de_draw_text_maxw_clip(px + 8, py + 57, 204, ushow, T_COL(text), 1, cx0, cy0, cx1, cy1);
            kfree(ushow);
        }

        de_draw_text_clip(px, py + 92, TR("set.usr.avatar", "Avatar Color:"), T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        for (int i = 0; i < 6; i++) {
            de_draw_round_rect_clip(px + i * 34, py + 112, 28, 24, s_accent_swatches[i],
                                    g_de.cfg.user_avatar_col == s_accent_swatches[i] ? 0xFFFFFFFFu : T_COL(win_border),
                                    cx0, cy0, cx1, cy1);
        }

        de_draw_text_clip(px, py + 150, TR("set.usr.pin", "Lock Screen PIN (empty = no PIN):"), T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        de_draw_round_rect_clip(px, py + 170, 220, 26, T_COL(term_bg),
                                g_de.set_pin_focus ? T_COL(accent_hi) : T_COL(win_border), cx0, cy0, cx1, cy1);
        char stars[28]; int sl = 0;
        for (; sl < g_de.set_pin_len && sl < 20; sl++) stars[sl] = '*';
        if (g_de.set_pin_focus) stars[sl++] = '_';
        stars[sl] = '\0';
        de_draw_text_clip(px + 8, py + 175, stars, T_COL(text), 1, cx0, cy0, cx1, cy1);

        draw_btn_pill(px, py + 212, 160, 28, TR("set.usr.save", "Save Profile"), true, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 170, py + 212, 160, 28, TR("set.usr.locktest", "Test Lock Screen"), false, cx0, cy0, cx1, cy1);
    } else if (g_de.set_tab == 6) {
        de_draw_text_clip(px, py, TR("set.app.title", "Autostart & File Associations"), T_COL(text), 1, cx0, cy0, cx1, cy1);
        de_draw_text_clip(px, py + 24, "Associations (/system/config/associations.cfg):", T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);
        for (int i = 0; i < g_de.assoc_count && i < 6; i++) {
            char *aline = de_str_fmt("%s  ->  %s (%s)", DE_S(g_de.assocs[i].ext), DE_S(g_de.assocs[i].label), DE_S(g_de.assocs[i].runner));
            if (aline) {
                de_draw_text_maxw_clip(px + 4, py + 44 + i * 19, pw - 10, aline, T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
                kfree(aline);
            }
        }
        int ay = py + 168;
        de_draw_rect_clip(px, ay - 6, pw, 1, T_COL(win_border), cx0, cy0, cx1, cy1);
        de_draw_text_clip(px, ay, "Autostart (/system/config/autostart.cfg):", T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);
        int row = 0;
        for (int i = 0; i < g_de.app_count && row < 6; i++) {
            if (strncmp(DE_S(g_de.apps[i].exec_cmd), "/applications/", 14) != 0 &&
                strncmp(DE_S(g_de.apps[i].exec_cmd), "builtin:", 8) != 0) continue;
            int ry = ay + 22 + row * 24;
            de_draw_text_maxw_clip(px + 4, ry + 3, pw - 96, DE_S(g_de.apps[i].name), T_COL(text), 1, cx0, cy0, cx1, cy1);
            draw_btn_pill(px + pw - 86, ry, 80, 21, g_de.apps[i].autostart ? "On" : "Off",
                          g_de.apps[i].autostart, cx0, cy0, cx1, cy1);
            row++;
        }
    } else if (g_de.set_tab == 7) {
        de_draw_text_clip(px, py, TR("set.sys.title", "IPO_OS System Resources & Language"), T_COL(text), 1, cx0, cy0, cx1, cy1);
        k_kmalloc_stats_t ks; kmalloc_get_stats(&ks);
        uint64_t ram = memory_map_get_total_ram();
        char cpu[64];
        memset(cpu, 0, sizeof(cpu));
        smp_get_cpu_brand(cpu, sizeof(cpu));
        snprintf(buf, sizeof(buf), "CPU (%u): %s", (unsigned)smp_get_active_cpu_count(), cpu[0] ? cpu : "x86");
        de_draw_text_maxw_clip(px, py + 28, pw, buf, T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);
        snprintf(buf, sizeof(buf), "RAM: %u MiB | Heap: %u / %u KiB (Free blocks: %u)",
                 (unsigned)(ram / (1024ULL * 1024ULL)),
                 (unsigned)(ks.heap_used / 1024u), (unsigned)(ks.heap_total / 1024u), (unsigned)ks.free_blocks);
        de_draw_text_maxw_clip(px, py + 52, pw, buf, T_COL(text), 1, cx0, cy0, cx1, cy1);

        uint64_t ibt=0, ibu=0, ibf=0, idy=0, bbt=0, bbu=0, bbf=0;
        (void)ipo_fs_get_inode_stats(&ibt, &ibu, &ibf, &idy);
        (void)ipo_fs_get_block_stats(&bbt, &bbu, &bbf);
        snprintf(buf, sizeof(buf), "IPO_FS Blocks: %u/%u free (%u MiB) | Inodes: %u/%u",
                 (unsigned)bbf, (unsigned)bbt, (unsigned)((bbf * 4ULL) / 1024ULL),
                 (unsigned)ibu, (unsigned)ibt);
        de_draw_text_maxw_clip(px, py + 76, pw, buf, T_COL(text_dim), 1, cx0, cy0, cx1, cy1);

        draw_btn_pill(px, py + 110, 176, 28, TR("set.sys.open_mon", "Open Monitor"), true, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 184, py + 110, 196, 28, TR("set.sys.refresh", "Refresh FS/Icons Cache"), false, cx0, cy0, cx1, cy1);

        de_draw_rect_clip(px, py + 148, pw, 1, T_COL(win_border), cx0, cy0, cx1, cy1);
        de_draw_text_clip(px, py + 158, TR("set.sys.lang", "Shell Language (/system/locale/*.lng):"), T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);
        draw_btn_pill(px + 330, py + 154, 130, 24, TR("set.sys.reload_lng", "Reload Locales"), false, cx0, cy0, cx1, cy1);

        int lx = px, ly_row = py + 186;
        for (int i = 0; i < g_de.locale_count; i++) {
            if (lx + 126 > px + pw) { lx = px; ly_row += 30; }
            if (ly_row + 26 > by + bh - 26) break;
            bool act = (de_strcasecmp(g_de.locales[i].code, g_de.cfg.locale_code) == 0);
            char *lbtn = de_str_fmt("%s (%s)", DE_S(g_de.locales[i].name), DE_S(g_de.locales[i].code));
            draw_btn_pill(lx, ly_row, 122, 24, lbtn ? lbtn : DE_S(g_de.locales[i].code), act, cx0, cy0, cx1, cy1);
            if (lbtn) kfree(lbtn);
            lx += 128;
        }
        de_draw_text_maxw_clip(px, ly_row + 32, pw,
                               TR("set.sys.lang_hint", "Copy /system/locale/template.lng to <code>.lng to add a language."),
                               T_COL(text_muted), 1, cx0, cy0, cx1, cy1);
    } else if (g_de.set_tab == 8) {
        de_draw_text_clip(px, py, TR("set.abt.title", "About Slate"), T_COL(text), 2, cx0, cy0, cx1, cy1);
        de_draw_text_clip(px, py + 42, "Environment: Slate Graphical Shell for IPO_OS (Ring-0 KMD)", T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);
        de_draw_text_clip(px, py + 66, "Modular XRGB8888 compositor with Dirty Rectangles,", T_COL(text), 1, cx0, cy0, cx1, cy1);
        de_draw_text_clip(px, py + 86, "dynamic IPO_FS discovery, file associations, .lng locales,", T_COL(text), 1, cx0, cy0, cx1, cy1);
        de_draw_text_clip(px, py + 106, "live theme engine, and driver settings extension API.", T_COL(text), 1, cx0, cy0, cx1, cy1);
        char *abt = de_str_fmt("Theme: %s | Locale: %s | Driver: /drivers/slate", DE_S(g_de.theme.name), DE_S(g_de.cfg.locale_code));
        if (abt) {
            de_draw_text_maxw_clip(px, py + 142, pw, abt, T_COL(green), 1, cx0, cy0, cx1, cy1);
            kfree(abt);
        }
    } else {
        /* Dynamic External Provider Tab */
        int target = g_de.set_tab - 9, cur = 0;
        de_ext_provider_t *prov = NULL;
        for (int i = 0; i < g_de.provider_count; i++) {
            if (!g_de.providers[i].active) continue;
            if (cur == target) { prov = &g_de.providers[i]; break; }
            cur++;
        }
        if (prov) {
            de_draw_text_maxw_clip(px, py, pw, DE_S(prov->title), T_COL(text), 1, cx0, cy0, cx1, cy1);
            de_draw_text_maxw_clip(px, py + 22, pw, DE_S(prov->subtitle), T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);
            int iy = py + 52;
            for (int ii = 0; ii < prov->item_count && iy + 36 < by + bh; ii++) {
                de_ext_item_t *it = &prov->items[ii];
                if (prov->on_refresh && (it->spec.type == IPO_DE_SET_INFO || it->spec.type == IPO_DE_SET_BOOL || it->spec.type == IPO_DE_SET_INT)) {
                    (void)prov->on_refresh(it->spec.key, &it->spec.int_val, it->spec.str_val, sizeof(it->spec.str_val), prov->ctx);
                }
                de_draw_text_maxw_clip(px, iy + 4, pw - 160, it->spec.label, T_COL(text), 1, cx0, cy0, cx1, cy1);
                if (it->spec.type == IPO_DE_SET_BOOL) {
                    draw_btn_pill(px + pw - 90, iy, 82, 24, it->spec.int_val ? "On" : "Off",
                                  it->spec.int_val != 0, cx0, cy0, cx1, cy1);
                } else if (it->spec.type == IPO_DE_SET_INT) {
                    draw_btn_pill(px + pw - 144, iy, 30, 24, "-", false, cx0, cy0, cx1, cy1);
                    snprintf(buf, sizeof(buf), "%d", (int)it->spec.int_val);
                    de_draw_text_clip(px + pw - 108, iy + 4, buf, T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);
                    draw_btn_pill(px + pw - 42, iy, 30, 24, "+", false, cx0, cy0, cx1, cy1);
                } else if (it->spec.type == IPO_DE_SET_BUTTON) {
                    draw_btn_pill(px + pw - 140, iy, 132, 24, it->spec.str_val[0] ? it->spec.str_val : "Run",
                                  true, cx0, cy0, cx1, cy1);
                } else {
                    de_draw_text_maxw_clip(px + pw - 190, iy + 4, 184, it->spec.str_val, T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
                }
                iy += 34;
            }
        }
    }

    if (g_de.set_status && g_de.set_status[0]) {
        de_draw_text_maxw_clip(px, by + bh - 22, pw, g_de.set_status, T_COL(green), 1, cx0, cy0, cx1, cy1);
    }
}

bool de_settings_on_mouse(int rx, int ry, bool left_pressed, int wheel, int w_w, int w_h) {
    (void)wheel; (void)w_h;
    if (!left_pressed) return false;
    int bw = w_w - 2;
    int side_w = 166;

    /* Sidebar Tab Selection */
    if (rx < side_w) {
        if (ry >= 32 && ry < 32 + 9 * 26) {
            g_de.set_tab = (ry - 32) / 26;
            (void)de_set_str(&g_de.set_status, "");
            de_gfx_invalidate_all();
            return true;
        }
        int ext_y = 32 + 9 * 26 + 30;
        if (ry >= ext_y) {
            int idx = (ry - ext_y) / 26;
            g_de.set_tab = 9 + idx;
            (void)de_set_str(&g_de.set_status, "");
            de_gfx_invalidate_all();
            return true;
        }
        return true;
    }

    int prx = rx - (side_w + 14);
    int pry = ry - 12;
    int pw = bw - side_w - 24;
    g_de.set_theme_focus = false;
    g_de.set_user_focus = false;
    g_de.set_pin_focus = false;

    if (g_de.set_tab == 0) {
        if (pry >= -2 && pry < 20 && prx >= pw - 124) {
            de_reload_all_styles();
            (void)de_set_str(&g_de.set_status, "Reloaded .thm & .lay files!");
        } else if (pry >= 40 && pry < 62) {
            int ti = prx / 134;
            if (ti >= 0 && ti < g_de.theme_count && (prx % 134) < 128) {
                g_de.cfg.custom_wp_c1 = 0u; g_de.cfg.custom_wp_c2 = 0u; g_de.cfg.custom_wp_mode = 99u;
                de_theme_apply(g_de.themes[ti].name);
                de_cfg_save();
                (void)de_set_str(&g_de.set_status, "Theme applied");
            }
        } else if (pry >= 86 && pry < 108) {
            int li = prx / 138;
            if (li >= 0 && li < g_de.layout_count && (prx % 138) < 132) {
                de_layout_apply(g_de.layouts[li].name);
                de_cfg_save();
                (void)de_set_str(&g_de.set_status, "Layout applied");
            }
        } else if (pry >= 132 && pry < 152) {
            if (prx >= 0 && prx < 6 * 28) {
                int si = prx / 28;
                g_de.theme.accent = s_accent_swatches[si];
                g_de.theme.accent_hi = s_accent_swatches[si];
                g_de.theme.win_active_border = s_accent_swatches[si];
                de_gfx_invalidate_all();
            } else if (prx >= 180 && prx < 180 + 4 * 58) {
                int wi = (prx - 180) / 58;
                g_de.theme.wp_mode = (uint32_t)wi;
                g_de.cfg.custom_wp_mode = (uint32_t)wi;
                de_gfx_rebuild_wallpaper();
                de_cfg_save();
            }
        } else if (pry >= 158 && pry < 176 && prx >= 0 && prx < 6 * 38) {
            int si = prx / 38;
            g_de.theme.bg_top = s_wp_swatches[si][0];
            g_de.theme.bg_bot = s_wp_swatches[si][1];
            g_de.cfg.custom_wp_c1 = s_wp_swatches[si][0];
            g_de.cfg.custom_wp_c2 = s_wp_swatches[si][1];
            de_gfx_rebuild_wallpaper();
            de_cfg_save();
        } else if (pry >= 184 && pry < 206) {
            if (prx >= 0 && prx < 108) {
                g_de.layout.tb_edge = (g_de.layout.tb_edge == DE_EDGE_TOP) ? DE_EDGE_BOTTOM : DE_EDGE_TOP;
                g_de.layout.tb_indicator_pos = g_de.layout.tb_edge;
                (void)de_set_str(&g_de.set_status, "Taskbar edge toggled");
            } else if (prx >= 114 && prx < 232) {
                g_de.layout.tb_item_align = (g_de.layout.tb_item_align == DE_ALIGN_CENTER) ? DE_ALIGN_LEFT : DE_ALIGN_CENTER;
                (void)de_set_str(&g_de.set_status, "Taskbar alignment toggled");
            } else if (prx >= 238 && prx < 366) {
                uint8_t na = (g_de.layout.desk_label_align == DE_ALIGN_CENTER) ? DE_ALIGN_LEFT : DE_ALIGN_CENTER;
                g_de.layout.desk_label_align = na;
                g_de.layout.fs_grid_label_align = na;
                (void)de_set_str(&g_de.set_status, "Desktop labels toggled");
            } else if (prx >= 372 && prx < 490) {
                g_de.layout.sm_style = (g_de.layout.sm_style == DE_START_MODERN) ? DE_START_CLASSIC : DE_START_MODERN;
                (void)de_set_str(&g_de.set_status, "Start menu style toggled");
            }
        } else if (pry >= 210 && pry < 232) {
            if (prx >= 0 && prx < 108) {
                g_de.layout.win_btn_style = (g_de.layout.win_btn_style == DE_BTN_FLAT) ? DE_BTN_PILL : DE_BTN_FLAT;
                if (g_de.layout.win_btn_style == DE_BTN_FLAT) { g_de.layout.win_btn_w = 34; g_de.layout.win_btn_gap = 1; }
                else { g_de.layout.win_btn_w = 20; g_de.layout.win_btn_h = 18; g_de.layout.win_btn_gap = 4; }
            } else if (prx >= 114 && prx < 232) {
                if (g_de.layout.win_btn_side == 0) {
                    g_de.layout.win_btn_side = 1;
                    de_strlcpy(g_de.layout.win_btn_order, "close,min,max", sizeof(g_de.layout.win_btn_order));
                } else {
                    g_de.layout.win_btn_side = 0;
                    de_strlcpy(g_de.layout.win_btn_order, "min,max,close", sizeof(g_de.layout.win_btn_order));
                }
            } else if (prx >= 238 && prx < 366) {
                g_de.layout.tb_floating = !g_de.layout.tb_floating;
            } else if (prx >= 372 && prx < 490) {
                g_de.cfg.anim_enabled = !g_de.cfg.anim_enabled;
                de_cfg_save();
            }
        } else if (pry >= 258 && pry < 282) {
            if (prx >= 0 && prx < 194) g_de.set_theme_focus = true;
            else if (prx >= 202 && prx < 298 && g_de.set_theme_new && g_de.set_theme_new[0]) {
                if (de_theme_save_custom(g_de.set_theme_new, &g_de.theme)) {
                    (void)de_set_str(&g_de.set_status, "Custom theme .thm saved!");
                }
            } else if (prx >= 304 && prx < 400 && g_de.set_theme_new && g_de.set_theme_new[0]) {
                if (de_layout_save_custom(g_de.set_theme_new, &g_de.layout)) {
                    (void)de_set_str(&g_de.set_status, "Custom layout .lay saved!");
                }
            }
        } else if (pry >= 318 && pry < 340) {
            if (prx >= 72 && prx < 100 && de_eff_panel_h() > 30) {
                g_de.cfg.panel_h = de_eff_panel_h() - 2;
                g_de.layout.tb_height = g_de.cfg.panel_h;
                de_cfg_save();
            } else if (prx >= 104 && prx < 132 && de_eff_panel_h() < 56) {
                g_de.cfg.panel_h = de_eff_panel_h() + 2;
                g_de.layout.tb_height = g_de.cfg.panel_h;
                de_cfg_save();
            } else if (prx >= 226 && prx < 254 && de_eff_title_h() > 22) {
                g_de.cfg.titlebar_h = de_eff_title_h() - 2;
                g_de.layout.win_title_h = g_de.cfg.titlebar_h;
                de_cfg_save();
            } else if (prx >= 258 && prx < 286 && de_eff_title_h() < 42) {
                g_de.cfg.titlebar_h = de_eff_title_h() + 2;
                g_de.layout.win_title_h = g_de.cfg.titlebar_h;
                de_cfg_save();
            } else if (prx >= 372 && prx < 400 && de_eff_desk_icon_sz() > 24) {
                g_de.cfg.icon_size = de_eff_desk_icon_sz() - 4;
                g_de.layout.desk_icon_sz = g_de.cfg.icon_size;
                de_cfg_save();
            } else if (prx >= 404 && prx < 432 && de_eff_desk_icon_sz() < 48) {
                g_de.cfg.icon_size = de_eff_desk_icon_sz() + 4;
                g_de.layout.desk_icon_sz = g_de.cfg.icon_size;
                de_cfg_save();
            } else if (prx >= 506 && prx < 540) {
                g_de.cfg.border_px = (de_eff_border_px() % 3) + 1;
                g_de.layout.win_border_px = g_de.cfg.border_px;
                de_cfg_save();
            }
        }
    } else if (g_de.set_tab == 1) {
        if (pry >= 110 && pry < 138 && prx >= 0 && prx < 4 * 96) {
            static const int rwh[4][2] = { {800,600}, {1024,768}, {1280,720}, {1600,900} };
            int ri = prx / 96;
            de_apply_resolution(rwh[ri][0], rwh[ri][1]);
            (void)de_set_str(&g_de.set_status, "Resolution applied");
        } else if (pry >= 156 && pry < 184 && prx < 220) {
            g_de.cfg.show_fps_tray = !g_de.cfg.show_fps_tray;
            de_cfg_save();
        }
    } else if (g_de.set_tab == 2) {
        if (pry >= 88 && pry < 116) {
            if (prx >= 0 && prx < 36) { g_de.cfg.master_vol -= 10; if (g_de.cfg.master_vol < 0) g_de.cfg.master_vol = 0; }
            else if (prx >= 228 && prx < 264) { g_de.cfg.master_vol += 10; if (g_de.cfg.master_vol > 100) g_de.cfg.master_vol = 100; }
            else if (prx >= 270 && prx < 346) g_de.cfg.muted = !g_de.cfg.muted;
            uint8_t av = g_de.cfg.muted ? 0u : (uint8_t)((g_de.cfg.master_vol * 255) / 100);
            (void)ipo_audio_set_master_volume(av, av);
            de_cfg_save();
        } else if (pry >= 132 && pry < 160 && prx < 160) {
            sound_beep(580u, 150u);
            (void)de_set_str(&g_de.set_status, "Test tone played");
        } else {
            ipo_mic_info_t mi;
            memset(&mi, 0, sizeof(mi));
            if (ipo_ext_call("audio.microphone", IPO_MIC_OP_GET_INFO, (uintptr_t)&mi, 0u, 0u, 0u) == 0) {
                ipo_mic_config_t mc;
                memset(&mc, 0, sizeof(mc));
                mc.struct_size = (uint32_t)sizeof(mc);
                if (pry >= 264 && pry < 290) {
                    if (prx >= 0 && prx < 32) {
                        mc.flags = IPO_MIC_CFG_GAIN;
                        mc.gain_pct = (mi.gain_pct >= 15u) ? (uint16_t)(mi.gain_pct - 15u) : 0u;
                        (void)ipo_ext_call("audio.microphone", IPO_MIC_OP_SET_CONFIG, (uintptr_t)&mc, 0u, 0u, 0u);
                    } else if (prx >= 38 && prx < 178) {
                        mc.flags = IPO_MIC_CFG_GAIN;
                        mc.gain_pct = (uint16_t)(((prx - 38) * 200) / 140);
                        (void)ipo_ext_call("audio.microphone", IPO_MIC_OP_SET_CONFIG, (uintptr_t)&mc, 0u, 0u, 0u);
                    } else if (prx >= 184 && prx < 216) {
                        mc.flags = IPO_MIC_CFG_GAIN;
                        mc.gain_pct = (mi.gain_pct + 15u <= 200u) ? (uint16_t)(mi.gain_pct + 15u) : 200u;
                        (void)ipo_ext_call("audio.microphone", IPO_MIC_OP_SET_CONFIG, (uintptr_t)&mc, 0u, 0u, 0u);
                    } else if (prx >= 222 && prx < 290) {
                        mc.flags = IPO_MIC_CFG_MUTE;
                        mc.muted = mi.muted ? 0u : 1u;
                        (void)ipo_ext_call("audio.microphone", IPO_MIC_OP_SET_CONFIG, (uintptr_t)&mc, 0u, 0u, 0u);
                    } else if (prx >= 296 && prx < 358) {
                        mc.flags = IPO_MIC_CFG_BOOST;
                        mc.boost_20db = mi.boost_20db ? 0u : 1u;
                        (void)ipo_ext_call("audio.microphone", IPO_MIC_OP_SET_CONFIG, (uintptr_t)&mc, 0u, 0u, 0u);
                    } else if (prx >= 364 && prx < 442) {
                        mc.flags = IPO_MIC_CFG_SOURCE;
                        mc.source = (uint8_t)((mi.source + 1u) % 3u);
                        (void)ipo_ext_call("audio.microphone", IPO_MIC_OP_SET_CONFIG, (uintptr_t)&mc, 0u, 0u, 0u);
                    }
                    (void)de_set_str(&g_de.set_status, "Microphone settings updated");
                } else if (pry >= 300 && pry < 326 && prx < 96) {
                    if (s_set_mic_testing) {
                        stop_mic_test_stream();
                        (void)de_set_str(&g_de.set_status, "Microphone test stopped");
                    } else {
                        ipo_mic_open_params_t op;
                        memset(&op, 0, sizeof(op));
                        op.struct_size = (uint32_t)sizeof(op);
                        op.sample_rate = mi.sample_rate ? mi.sample_rate : 44100u;
                        op.channels = 2;
                        op.buffer_frames = 16384u;
                        ipo_mic_handle_t nh = 0u;
                        if (ipo_ext_call("audio.microphone", IPO_MIC_OP_OPEN, (uintptr_t)&op, (uintptr_t)&nh, 0u, 0u) == 0 && nh != 0u) {
                            s_set_mic_h = nh;
                            s_set_mic_testing = true;
                            (void)de_set_str(&g_de.set_status, "Microphone live capture active");
                        } else {
                            (void)de_set_str(&g_de.set_status, "Microphone capture unavailable");
                        }
                    }
                }
            }
        }
    } else if (g_de.set_tab == 3) {
        if (pry >= 24 && pry < 48 && prx >= 210) {
            if (prx < 246 && g_de.cfg.mouse_speed_pct > 50) g_de.cfg.mouse_speed_pct -= 25;
            else if (prx >= 250 && prx < 286 && g_de.cfg.mouse_speed_pct < 250) g_de.cfg.mouse_speed_pct += 25;
            de_cfg_save();
        } else if (pry >= 54 && pry < 78 && prx >= 210) {
            if (prx < 246) g_de.cfg.cursor_scale = 1;
            else if (prx < 284) g_de.cfg.cursor_scale = 2;
            else if (prx < 322) g_de.cfg.cursor_scale = 3;
            de_cfg_save();
        } else if (pry >= 112 && pry < 138 && prx < 160) {
            g_de.cfg.swap_buttons = !g_de.cfg.swap_buttons;
            de_cfg_save();
        } else if (pry >= 184 && prx < 280) {
            uint32_t ki = (uint32_t)((pry - 184) / 28);
            if (ki < dynamic_keymap_get_count()) {
                const char *kn = dynamic_keymap_get_slot_name(ki);
                if (!dynamic_keymap_is_slot_enabled(ki) && kn) (void)dynamic_keymap_enable(kn);
                dynamic_keymap_select(ki);
            }
        }
    } else if (g_de.set_tab == 4) {
        if (pry >= 108 && pry < 132 && prx >= 0 && prx < 5 * 74) {
            int col = prx / 74;
            bool plus = ((prx % 74) >= 34);
            if (col == 0) s_rtc_edit_yr += plus ? 1 : -1;
            else if (col == 1) { s_rtc_edit_mo += plus ? 1 : -1; if (s_rtc_edit_mo < 1) s_rtc_edit_mo = 12; if (s_rtc_edit_mo > 12) s_rtc_edit_mo = 1; }
            else if (col == 2) { s_rtc_edit_dy += plus ? 1 : -1; if (s_rtc_edit_dy < 1) s_rtc_edit_dy = 31; if (s_rtc_edit_dy > 31) s_rtc_edit_dy = 1; }
            else if (col == 3) { s_rtc_edit_hr = (s_rtc_edit_hr + (plus ? 1 : 23)) % 24; }
            else if (col == 4) { s_rtc_edit_mi = (s_rtc_edit_mi + (plus ? 1 : 59)) % 60; }
        } else if (pry >= 146 && pry < 174) {
            if (prx < 170) {
                char ystr[16]; int err = 0;
                snprintf(ystr, sizeof(ystr), "%d", s_rtc_edit_yr);
                bool ok = rtc_set_components(ystr, (uint32_t)s_rtc_edit_mo, (uint32_t)s_rtc_edit_dy,
                                             (uint32_t)s_rtc_edit_hr, (uint32_t)s_rtc_edit_mi,
                                             (uint32_t)s_rtc_edit_sc, 0u, &err);
                (void)de_set_str(&g_de.set_status, ok ? "RTC clock updated!" : "RTC write error");
            } else if (prx >= 180 && prx < 320) {
                sync_rtc_editor_from_hw();
            }
        } else if (pry >= 212 && pry < 238) {
            if (prx < 110) (void)rtc_set_date_format("DD.MM.YYYY");
            else if (prx < 226) (void)rtc_set_date_format("YYYY-MM-DD");
        }
    } else if (g_de.set_tab == 5) {
        if (pry >= 52 && pry < 78 && prx < 220) g_de.set_user_focus = true;
        else if (pry >= 112 && pry < 136 && prx < 6 * 34) g_de.cfg.user_avatar_col = s_accent_swatches[prx / 34];
        else if (pry >= 170 && pry < 196 && prx < 220) g_de.set_pin_focus = true;
        else if (pry >= 212 && pry < 240) {
            if (prx < 160) {
                (void)de_set_str(&g_de.cfg.lock_pin, DE_S(g_de.set_pin_buf));
                de_cfg_save();
                (void)de_set_str(&g_de.set_status, "Profile saved");
            } else if (prx < 330) {
                de_lock_session();
            }
        }
    } else if (g_de.set_tab == 6) {
        int ay = 168;
        if (pry >= ay + 22 && prx >= pw - 86) {
            int target_row = (pry - (ay + 22)) / 24;
            int r = 0;
            for (int i = 0; i < g_de.app_count; i++) {
                if (strncmp(DE_S(g_de.apps[i].exec_cmd), "/applications/", 14) != 0 &&
                    strncmp(DE_S(g_de.apps[i].exec_cmd), "builtin:", 8) != 0) continue;
                if (r == target_row) {
                    g_de.apps[i].autostart = !g_de.apps[i].autostart;
                    save_autostart_cfg();
                    (void)de_set_str(&g_de.set_status, "Autostart updated");
                    break;
                }
                r++;
            }
        }
    } else if (g_de.set_tab == 7) {
        if (pry >= 110 && pry < 138) {
            if (prx < 176) de_open_de_win(DE_WIN_MON, NULL);
            else if (prx >= 184 && prx < 380) {
                de_icon_cache_clear();
                de_fs_notify_mutated();
                de_catalog_scan_apps(true);
                de_locales_init();
                (void)de_set_str(&g_de.set_status, "FS & Icon caches refreshed");
            }
        } else if (pry >= 154 && pry < 178 && prx >= 330 && prx < 460) {
            de_locales_init();
            (void)de_locale_load(g_de.cfg.locale_code);
            (void)de_set_str(&g_de.set_status, "Localization files reloaded");
        } else if (pry >= 186) {
            int row_px = 186, lx = 0;
            for (int i = 0; i < g_de.locale_count; i++) {
                if (lx + 126 > pw) { lx = 0; row_px += 30; }
                if (pry >= row_px && pry < row_px + 24 && prx >= lx && prx < lx + 122) {
                    (void)de_locale_load(g_de.locales[i].code);
                    de_cfg_save();
                    (void)de_str_set_fmt(&g_de.set_status, "Language: %s", DE_S(g_de.locales[i].name));
                    break;
                }
                lx += 128;
            }
        }
    } else {
        /* Dynamic External Provider Interaction */
        int target = g_de.set_tab - 9, cur = 0;
        de_ext_provider_t *prov = NULL;
        for (int i = 0; i < g_de.provider_count; i++) {
            if (!g_de.providers[i].active) continue;
            if (cur == target) { prov = &g_de.providers[i]; break; }
            cur++;
        }
        if (prov && pry >= 52) {
            int ii = (pry - 52) / 34;
            if (ii >= 0 && ii < prov->item_count) {
                de_ext_item_t *it = &prov->items[ii];
                bool fire = false;
                if (it->spec.type == IPO_DE_SET_BOOL && prx >= pw - 90) {
                    it->spec.int_val = it->spec.int_val ? 0 : 1;
                    fire = true;
                } else if (it->spec.type == IPO_DE_SET_INT) {
                    int step = (it->spec.step > 0) ? it->spec.step : 1;
                    if (prx >= pw - 144 && prx < pw - 114) {
                        it->spec.int_val -= step;
                        if (it->spec.int_val < it->spec.min_val) it->spec.int_val = it->spec.min_val;
                        fire = true;
                    } else if (prx >= pw - 42 && prx < pw - 10) {
                        it->spec.int_val += step;
                        if (it->spec.int_val > it->spec.max_val) it->spec.int_val = it->spec.max_val;
                        fire = true;
                    }
                } else if (it->spec.type == IPO_DE_SET_BUTTON && prx >= pw - 140) {
                    fire = true;
                }
                if (fire) {
                    if (prov->on_change) {
                        (void)prov->on_change(it->spec.key, it->spec.int_val, it->spec.str_val, prov->ctx);
                    }
                    if (prov->ev_count >= prov->ev_cap && prov->ev_count < 32) {
                        int ncap = prov->ev_cap > 0 ? prov->ev_cap * 2 : 8;
                        ipo_de_settings_event_t *nq = (ipo_de_settings_event_t *)krealloc(
                            prov->ev_queue, (size_t)ncap * sizeof(ipo_de_settings_event_t));
                        if (nq) { prov->ev_queue = nq; prov->ev_cap = ncap; }
                    }
                    if (prov->ev_count < prov->ev_cap) {
                        ipo_de_settings_event_t *ev = &prov->ev_queue[prov->ev_count++];
                        ev->type = it->spec.type;
                        de_strlcpy(ev->key, it->spec.key, sizeof(ev->key));
                        ev->int_val = it->spec.int_val;
                        de_strlcpy(ev->str_val, it->spec.str_val, sizeof(ev->str_val));
                    }
                    (void)de_set_str(&g_de.set_status, "Driver setting applied");
                }
            }
        }
    }

    de_gfx_invalidate_all();
    return true;
}

bool de_settings_on_key(uint8_t make, bool shift, bool ctrl, const ipo_key_event_t *kev) {
    (void)ctrl; (void)kev;
    if (!g_de.set_theme_focus && !g_de.set_user_focus && !g_de.set_pin_focus) return false;
    if (make == 0x01u || make == 0x1Cu) {
        g_de.set_theme_focus = g_de.set_user_focus = g_de.set_pin_focus = false;
        de_gfx_invalidate_all();
        return true;
    }
    const char *k = !ctrl ? de_key_string_with_fallback(make, shift) : NULL;
    if (g_de.set_theme_focus) {
        if (make == 0x0Eu) de_edit_bksp(g_de.set_theme_new, &g_de.set_theme_new_len);
        else if (k && (unsigned char)k[0] >= 0x20u) (void)de_edit_append(&g_de.set_theme_new, &g_de.set_theme_new_len, &g_de.set_theme_new_cap, k);
    } else if (g_de.set_pin_focus) {
        if (make == 0x0Eu) de_edit_bksp(g_de.set_pin_buf, &g_de.set_pin_len);
        else if (k && (unsigned char)k[0] >= 0x20u) (void)de_edit_append(&g_de.set_pin_buf, &g_de.set_pin_len, &g_de.set_pin_cap, k);
    } else if (g_de.set_user_focus) {
        int ulen = g_de.cfg.user_name ? (int)strlen(g_de.cfg.user_name) : 0;
        int ucap = g_de.cfg.user_name ? (ulen + 1) : 0;
        if (make == 0x0Eu) de_edit_bksp(g_de.cfg.user_name, &ulen);
        else if (k && (unsigned char)k[0] >= 0x20u) (void)de_edit_append(&g_de.cfg.user_name, &ulen, &ucap, k);
    }
    de_gfx_invalidate_all();
    return true;
}

/* ============================================================================
 * System & Process Monitor (DE_WIN_MON)
 * ============================================================================ */

static void mon_parse_captured_line(const char *ln) {
    /* Kernel process_list_print() format: "  <pid> <RUNNING|BACKGROUND> <async> <kb> KiB <name>" */
    while (*ln == ' ') ln++;
    if (*ln < '0' || *ln > '9') return;
    uint32_t pid = 0u;
    while (*ln >= '0' && *ln <= '9') { pid = pid * 10u + (uint32_t)(*ln - '0'); ln++; }
    while (*ln == ' ') ln++;

    char st[16] = "RUN";
    int si = 0;
    while (*ln && *ln != ' ' && si < 15) st[si++] = *ln++;
    st[si] = '\0';
    while (*ln == ' ') ln++;

    uint32_t ac = 0u;
    while (*ln >= '0' && *ln <= '9') { ac = ac * 10u + (uint32_t)(*ln - '0'); ln++; }
    while (*ln == ' ') ln++;

    uint32_t mkb = 0u;
    while (*ln >= '0' && *ln <= '9') { mkb = mkb * 10u + (uint32_t)(*ln - '0'); ln++; }
    while (*ln == ' ' || *ln == 'K' || *ln == 'i' || *ln == 'B') ln++;

    if (g_de.mon_proc_count >= g_de.mon_proc_cap) {
        int ncap = g_de.mon_proc_cap > 0 ? g_de.mon_proc_cap * 2 : 16;
        de_mon_proc_t *np = (de_mon_proc_t *)krealloc(g_de.mon_procs, (size_t)ncap * sizeof(de_mon_proc_t));
        if (!np) return;
        memset(np + g_de.mon_proc_cap, 0, (size_t)(ncap - g_de.mon_proc_cap) * sizeof(de_mon_proc_t));
        g_de.mon_procs = np; g_de.mon_proc_cap = ncap;
    }
    de_mon_proc_t *p = &g_de.mon_procs[g_de.mon_proc_count++];
    memset(p, 0, sizeof(*p));
    p->pid = pid;
    p->async_cnt = ac;
    p->mem_kb = mkb;
    de_strlcpy(p->state, st, sizeof(p->state));
    p->name = de_strdup(*ln ? ln : "process");
}

void de_mon_capture_char(char c) {
    if (c == '\r') return;
    if (c == '\n') {
        if (g_de.mon_cap_line) {
            g_de.mon_cap_line[g_de.mon_cap_col] = '\0';
            mon_parse_captured_line(g_de.mon_cap_line);
        }
        de_edit_clear(&g_de.mon_cap_line, &g_de.mon_cap_col, &g_de.mon_cap_cap);
        return;
    }
    (void)de_edit_append_ch(&g_de.mon_cap_line, &g_de.mon_cap_col, &g_de.mon_cap_cap, c);
}

static void mon_refresh_snapshot(void) {
    uint32_t now = timer_millis();
    if ((uint32_t)(now - s_mon_last_ps_ms) < 900u) return;
    s_mon_last_ps_ms = now;

    for (int i = 0; i < g_de.mon_proc_count; i++) {
        if (g_de.mon_procs[i].name) { kfree(g_de.mon_procs[i].name); g_de.mon_procs[i].name = NULL; }
    }
    g_de.mon_proc_count = 0;
    de_edit_clear(&g_de.mon_cap_line, &g_de.mon_cap_col, &g_de.mon_cap_cap);
    g_de.mon_capture = true;
    de_mon_capture_exec(process_list_print);
    g_de.mon_capture = false;

    k_kmalloc_stats_t ks; kmalloc_get_stats(&ks);
    g_de.fps_hist[g_de.hist_head] = g_de.fps_value;
    g_de.heap_hist[g_de.hist_head] = ks.heap_total ? (uint32_t)((ks.heap_used * 100u) / ks.heap_total) : 0u;
    g_de.hist_head = (g_de.hist_head + 1) % 48;
}

void de_mon_draw(const de_win_t *w, bool focused, int cx0, int cy0, int cx1, int cy1) {
    (void)focused;
    mon_refresh_snapshot();
    int th = de_eff_title_h();
    int bx = w->x + 1;
    int by = w->y + (w->fullscreen ? 0 : (th + 2));
    int bw = w->w - 2;
    int bh = w->h - (w->fullscreen ? 0 : (th + 3));
    if (bw < 320 || bh < 200) return;

    de_draw_rect_clip(bx, by, bw, bh, T_COL(win_bg), cx0, cy0, cx1, cy1);
    de_draw_rect_clip(bx, by, bw, 34, T_COL(win_hdr_idle), cx0, cy0, cx1, cy1);
    draw_btn_pill(bx + 8, by + 5, 104, 24, TR("mon.procs", "Processes"), g_de.mon_tab == 0, cx0, cy0, cx1, cy1);
    draw_btn_pill(bx + 118, by + 5, 170, 24, TR("mon.perf", "Performance"), g_de.mon_tab == 1, cx0, cy0, cx1, cy1);
    draw_btn_pill(bx + 294, by + 5, 136, 24, TR("mon.ext", "Extensions / FS"), g_de.mon_tab == 2, cx0, cy0, cx1, cy1);

    int cy = by + 40;
    char line[140];
    if (g_de.mon_tab == 0) {
        de_draw_rect_clip(bx + 8, cy, bw - 16, 22, T_COL(list_alt), cx0, cy0, cx1, cy1);
        de_draw_text_clip(bx + 14, cy + 3, "PID    STATE       MEM      NAME", T_COL(text_muted), 1, cx0, cy0, cx1, cy1);
        int rows = (bh - 104) / 22;
        if (g_de.mon_proc_count == 0) {
            de_draw_text_clip(bx + 18, cy + 34, "No active user processes", T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        }
        for (int i = 0; i < rows && i + g_de.mon_scroll < g_de.mon_proc_count; i++) {
            const de_mon_proc_t *p = &g_de.mon_procs[i + g_de.mon_scroll];
            int ry = cy + 24 + i * 22;
            bool sel = (g_de.mon_sel_pid == (int)p->pid);
            if (sel) de_draw_rect_clip(bx + 8, ry, bw - 16, 20, T_COL(btn_active), cx0, cy0, cx1, cy1);
            char *pline = de_str_fmt("%-6u %-11s %4u KiB  %s", (unsigned)p->pid, p->state, (unsigned)p->mem_kb, DE_S(p->name));
            if (pline) {
                de_draw_text_maxw_clip(bx + 14, ry + 2, bw - 28, pline, T_COL(text), 1, cx0, cy0, cx1, cy1);
                kfree(pline);
            }
        }
        draw_btn_pill(bx + bw - 150, by + bh - 34, 140, 26, TR("mon.kill", "End Process"), g_de.mon_sel_pid > 0, cx0, cy0, cx1, cy1);
    } else if (g_de.mon_tab == 1) {
        k_kmalloc_stats_t ks; kmalloc_get_stats(&ks);
        snprintf(line, sizeof(line), "Compositor FPS: %u | Render time: %u us",
                 (unsigned)g_de.fps_value, (unsigned)g_de.last_render_us);
        de_draw_text_clip(bx + 14, cy, line, T_COL(green), 1, cx0, cy0, cx1, cy1);
        de_draw_round_rect_clip(bx + 14, cy + 24, bw - 28, 72, T_COL(term_bg), T_COL(win_border), cx0, cy0, cx1, cy1);
        int bar_w = (bw - 40) / 48; if (bar_w < 3) bar_w = 3;
        for (int i = 0; i < 48; i++) {
            uint32_t fv = g_de.fps_hist[(g_de.hist_head + i) % 48];
            int h = (int)(fv > 180u ? 180u : fv) * 60 / 180;
            if (h > 1) de_draw_rect_clip(bx + 20 + i * bar_w, cy + 92 - h, bar_w - 1, h, T_COL(green), cx0, cy0, cx1, cy1);
        }
        snprintf(line, sizeof(line), "Kernel Heap: %u / %u KiB (Alloc blocks: %u)",
                 (unsigned)(ks.heap_used / 1024u), (unsigned)(ks.heap_total / 1024u), (unsigned)ks.alloc_blocks);
        de_draw_text_clip(bx + 14, cy + 110, line, T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);
        de_draw_round_rect_clip(bx + 14, cy + 132, bw - 28, 22, T_COL(term_bg), T_COL(win_border), cx0, cy0, cx1, cy1);
        int hp = ks.heap_total ? (int)(((uint64_t)ks.heap_used * (uint64_t)(bw - 32)) / ks.heap_total) : 0;
        de_draw_rect_clip(bx + 16, cy + 134, hp, 18, T_COL(accent), cx0, cy0, cx1, cy1);
    } else {
        k_ipo_ext_info_t exts[12];
        memset(exts, 0, sizeof(exts));
        uint32_t cnt = ipo_ext_list(exts, 12);
        snprintf(line, sizeof(line), "Registered Kernel Extensions: %u", (unsigned)cnt);
        de_draw_text_clip(bx + 14, cy, line, T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);
        for (uint32_t i = 0; i < cnt && i < 10; i++) {
            snprintf(line, sizeof(line), "[%u] %s (%s) calls=%u",
                     (unsigned)exts[i].id, exts[i].name ? exts[i].name : "?",
                     exts[i].category ? exts[i].category : "-", (unsigned)exts[i].call_count);
            de_draw_text_maxw_clip(bx + 14, cy + 24 + (int)i * 22, bw - 28, line, T_COL(text), 1, cx0, cy0, cx1, cy1);
        }
    }
}

bool de_mon_on_mouse(int rx, int ry, bool left_pressed, int wheel, int w_w, int w_h) {
    (void)wheel;
    int th = de_eff_title_h();
    int bw = w_w - 2;
    int bh = w_h - (g_de.wins[DE_WIN_MON].fullscreen ? 0 : (th + 3));
    if (!left_pressed) return false;
    if (ry >= 5 && ry < 29) {
        if (rx >= 8 && rx < 112) g_de.mon_tab = 0;
        else if (rx >= 118 && rx < 288) g_de.mon_tab = 1;
        else if (rx >= 294 && rx < 430) g_de.mon_tab = 2;
        de_gfx_invalidate_all();
        return true;
    }
    if (g_de.mon_tab == 0) {
        if (ry >= 64 && ry < bh - 40) {
            int row = g_de.mon_scroll + (ry - 64) / 22;
            if (row >= 0 && row < g_de.mon_proc_count) g_de.mon_sel_pid = (int)g_de.mon_procs[row].pid;
            de_gfx_invalidate_all();
            return true;
        }
        if (ry >= bh - 34 && ry < bh - 8 && rx >= bw - 150 && g_de.mon_sel_pid > 0) {
            (void)process_kill_by_pid((uint32_t)g_de.mon_sel_pid);
            s_mon_last_ps_ms = 0u;
            g_de.mon_sel_pid = -1;
            de_gfx_invalidate_all();
            return true;
        }
    }
    return false;
}

bool de_mon_on_key(uint8_t make, bool shift, bool ctrl, const ipo_key_event_t *kev) {
    (void)make; (void)shift; (void)ctrl; (void)kev;
    return false;
}

/* ============================================================================
 * Original IPO_OS Console Mirror & Direct Passthrough (DE_WIN_TERM)
 * Renders and drives the exact kernel VGA 80x25 console without modification.
 * ============================================================================ */

static const uint32_t s_vga16_default[16] = {
    0xFF000000u, 0xFF0000AAu, 0xFF00AA00u, 0xFF00AAAAu,
    0xFFAA0000u, 0xFFAA00AAu, 0xFFAA5500u, 0xFFAAAAAAu,
    0xFF555555u, 0xFF5555FFu, 0xFF55FF55u, 0xFF55FFFFu,
    0xFFFF5555u, 0xFFFF55FFu, 0xFFFFFF55u, 0xFFFFFFFFu
};

static uint8_t *s_term_sc_buf  = NULL;
static int      s_term_sc_cap  = 0;
static int      s_term_sc_head = 0;
static int      s_term_sc_tail = 0;

void de_term_init(void) {
    s_term_sc_head = 0;
    s_term_sc_tail = 0;
    g_de.term_dirty = true;
    g_de.term_last_input_ms = timer_millis();
    g_de.term_last_blink_on = true;
}

void de_term_free(void) {
    if (s_term_sc_buf) {
        kfree(s_term_sc_buf);
        s_term_sc_buf = NULL;
    }
    s_term_sc_cap = 0;
    s_term_sc_head = 0;
    s_term_sc_tail = 0;
}

static bool term_ring_push_byte(uint8_t b) {
    if (s_term_sc_buf == NULL || s_term_sc_cap <= 0) {
        s_term_sc_cap = 256;
        s_term_sc_buf = (uint8_t *)kmalloc((size_t)s_term_sc_cap);
        if (!s_term_sc_buf) { s_term_sc_cap = 0; return false; }
        s_term_sc_head = 0;
        s_term_sc_tail = 0;
    }
    int used = (s_term_sc_head - s_term_sc_tail + s_term_sc_cap) % s_term_sc_cap;
    if (used + 2 >= s_term_sc_cap) {
        int ncap = s_term_sc_cap * 2;
        uint8_t *nb = (uint8_t *)kmalloc((size_t)ncap);
        if (!nb) return false;
        for (int i = 0; i < used; i++) {
            nb[i] = s_term_sc_buf[(s_term_sc_tail + i) % s_term_sc_cap];
        }
        kfree(s_term_sc_buf);
        s_term_sc_buf = nb;
        s_term_sc_cap = ncap;
        s_term_sc_tail = 0;
        s_term_sc_head = used;
    }
    s_term_sc_buf[s_term_sc_head] = b;
    s_term_sc_head = (s_term_sc_head + 1) % s_term_sc_cap;
    return true;
}

void de_term_enqueue_key(const ipo_key_event_t *kev) {
    if (!kev || !kev->raw_bytes || kev->raw_len == 0u) return;
    for (uint32_t i = 0u; i < kev->raw_len; i++) {
        (void)term_ring_push_byte(kev->raw_bytes[i]);
    }
    if ((kev->flags & IPO_KEY_FLAG_BREAK) == 0u) {
        g_de.term_last_input_ms = timer_millis();
        g_de.term_last_blink_on = true;
    }
    g_de.term_dirty = true;
}

int de_term_pop_scancode(void) {
    if (!s_term_sc_buf || s_term_sc_cap <= 0 || s_term_sc_tail == s_term_sc_head) {
        return 0;
    }
    uint8_t b = s_term_sc_buf[s_term_sc_tail];
    s_term_sc_tail = (s_term_sc_tail + 1) % s_term_sc_cap;
    return (int)(unsigned int)b;
}

bool de_term_has_pending_keys(void) {
    return (s_term_sc_buf != NULL && s_term_sc_cap > 0 && s_term_sc_tail != s_term_sc_head);
}

void de_term_mark_dirty(void) {
    g_de.term_dirty = true;
}

bool de_term_consume_dirty(void) {
    bool was = g_de.term_dirty;
    g_de.term_dirty = false;
    return was;
}

void de_term_draw(const de_win_t *w, bool focused, int cx0, int cy0, int cx1, int cy1) {
    (void)focused;
    int th = de_eff_title_h();
    int bx = w->x + 1;
    int by = w->y + (w->fullscreen ? 0 : (th + 2));
    int bw = w->w - 2;
    int bh = w->h - (w->fullscreen ? 0 : (th + 3));
    if (bw < 64 || bh < 48) return;

    const uint32_t *hw_pal = vga_gfx_get_palette_xrgb8888();
    const uint32_t *pal = hw_pal ? hw_pal : s_vga16_default;

    de_draw_rect_clip(bx, by, bw, bh, pal[0], cx0, cy0, cx1, cy1);

    uint16_t *sv = NULL;
    size_t scells = 0u;
    uint16_t *scur = NULL;
    if (!vga_gfx_get_saved_text_buffer(&sv, &scells, &scur) || !sv || scells == 0u) {
        return;
    }

    uint16_t cols = vga_get_width();
    uint16_t rows = vga_get_height();
    if (cols == 0u) cols = 80u;
    if (rows == 0u) rows = 25u;
    size_t gw = vga_font_get_glyph_width();
    size_t gh = vga_font_get_glyph_height();
    if (gw == 0u) gw = 8u;
    if (gh == 0u) gh = 16u;

    int grid_w1 = (int)cols * (int)gw;
    int grid_h1 = (int)rows * (int)gh;
    int scale = (bw >= grid_w1 * 2 && bh >= grid_h1 * 2) ? 2 : 1;
    int cw = (int)gw * scale;
    int ch = (int)gh * scale;
    int tw = (int)cols * cw;
    int th_grid = (int)rows * ch;
    int ox = (bw >= tw) ? (bx + (bw - tw) / 2) : bx;
    int oy = (bh >= th_grid) ? (by + (bh - th_grid) / 2) : by;

    uint16_t cur_pos = scur ? *scur : 0u;
    bool cur_vis = vga_is_cursor_visible() && !terminal_is_input_locked();
    uint32_t now = timer_millis();
    bool blink_on = ((now - g_de.term_last_input_ms) < 500u) || (((now / 500u) & 1u) == 0u);
    g_de.term_last_blink_on = blink_on;

    bool draw_cur_now = cur_vis && blink_on && (cur_pos < (uint16_t)(cols * rows));
    uint16_t cur_target = cur_pos;
    bool cur_left_edge = true;
    if (draw_cur_now && cols > 0u && (cur_pos % cols) != 0u) {
        cur_target = (uint16_t)(cur_pos - 1u);
        cur_left_edge = false;
    }

    for (uint16_t r = 0u; r < rows; r++) {
        int py = oy + (int)r * ch;
        if (py + ch <= cy0 || py >= cy1) continue;
        for (uint16_t c = 0u; c < cols; c++) {
            size_t idx = (size_t)r * (size_t)cols + (size_t)c;
            if (idx >= scells) break;
            int px = ox + (int)c * cw;
            if (px + cw <= cx0 || px >= cx1) continue;

            uint16_t cell = sv[idx];
            uint8_t vga_ch = (uint8_t)(cell & 0xFFu);
            uint8_t fg_i = (uint8_t)((cell >> 8) & 0x0Fu);
            uint8_t bg_i = (uint8_t)((cell >> 12) & 0x0Fu);
            bool is_cur_cell = draw_cur_now && (idx == (size_t)cur_target);

            if ((vga_ch == 0x00u || vga_ch == ' ' || vga_ch == 0x1Fu) && bg_i == 0u && !is_cur_cell) {
                continue;
            }
            uint32_t cur_col = pal[fg_i];
            if (vga_ch == ' ' || vga_ch == 0x00u) {
                cur_col = (bg_i == 7u) ? pal[15] : pal[7];
            } else if (fg_i == bg_i) {
                cur_col = (bg_i == 15u) ? pal[0] : pal[15];
            }
            de_draw_vga_cell_clip(px, py, scale, vga_ch, pal[fg_i], pal[bg_i],
                                  bg_i != 0u, is_cur_cell, cur_col, cur_left_edge,
                                  cx0, cy0, cx1, cy1);
        }
    }
}

bool de_term_on_mouse(int rx, int ry, bool left_pressed, int wheel, int w_w, int w_h) {
    (void)rx; (void)ry; (void)left_pressed; (void)w_w; (void)w_h;
    if (wheel > 0) {
        for (int i = 0; i < 3; i++) terminal_scroll_up();
        de_term_mark_dirty();
        de_gfx_invalidate_all();
        return true;
    }
    if (wheel < 0) {
        for (int i = 0; i < 3; i++) terminal_scroll_down();
        de_term_mark_dirty();
        de_gfx_invalidate_all();
        return true;
    }
    return false;
}
