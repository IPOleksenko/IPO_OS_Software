#include "slate_common.h"

static const char *cat_label_tr(int c) {
    switch (c) {
    case DE_CAT_ALL:    return TR("cat.all",     "All");
    case DE_CAT_PINNED: return TR("cat.pinned",  "Pinned");
    case DE_CAT_RECENT: return TR("cat.recent",  "Recent");
    case DE_CAT_SYS:    return TR("cat.system",  "System");
    case DE_CAT_TOOLS:  return TR("cat.tools",   "Utilities");
    case DE_CAT_DEV:    return TR("cat.dev",     "Developer");
    case DE_CAT_GAMES:  return TR("cat.games",   "Games");
    case DE_CAT_DRV:    return TR("cat.drivers", "Drivers");
    default:            return "Apps";
    }
}

static const char *const s_sys_folders[7][2] = {
    { "Home",      "/home/user" },
    { "Desktop",   "/home/user/Desktop" },
    { "Documents", "/home/user/Documents" },
    { "Downloads", "/home/user/Downloads" },
    { "Pictures",  "/home/user/Pictures" },
    { "Music",     "/home/user/Music" },
    { "Saves",     "/saves" }
};

static void notif_free_fields(de_notif_t *n) {
    if (!n) return;
    if (n->title) { kfree(n->title); n->title = NULL; }
    if (n->msg) { kfree(n->msg); n->msg = NULL; }
}

void de_push_notif(const char *title, const char *msg, uint32_t accent) {
    if (g_de.notif_count >= g_de.notif_cap && g_de.notif_count < 32) {
        int ncap = g_de.notif_cap > 0 ? g_de.notif_cap * 2 : 16;
        de_notif_t *nn = (de_notif_t *)krealloc(g_de.notifs, (size_t)ncap * sizeof(de_notif_t));
        if (nn) { g_de.notifs = nn; g_de.notif_cap = ncap; }
    }
    if (g_de.notif_cap <= 0) return;
    int max_keep = g_de.notif_cap;
    if (g_de.notif_count >= max_keep) notif_free_fields(&g_de.notifs[max_keep - 1]);
    int end = (g_de.notif_count < max_keep) ? g_de.notif_count : (max_keep - 1);
    for (int i = end; i > 0; i--) g_de.notifs[i] = g_de.notifs[i - 1];
    memset(&g_de.notifs[0], 0, sizeof(de_notif_t));
    g_de.notifs[0].id = ++g_de.notif_id_seq;
    g_de.notifs[0].title = de_strdup(title ? title : "IPO_OS");
    g_de.notifs[0].msg = de_strdup(msg ? msg : "");
    g_de.notifs[0].timestamp_ms = timer_millis();
    g_de.notifs[0].accent = accent ? accent : T_COL(accent);
    g_de.notifs[0].unread = true;
    if (g_de.notif_count < max_keep) g_de.notif_count++;
    g_de.notif_unread++;
    de_gfx_invalidate_all();
}

/* ============================================================================
 * Live Global Search (Apps, Settings, Folders, Recent Files, Current Dir)
 * ============================================================================ */

static void clear_search_hits(void) {
    if (g_de.search_hits) {
        for (int i = 0; i < g_de.search_hit_count; i++) {
            if (g_de.search_hits[i].title) { kfree(g_de.search_hits[i].title); g_de.search_hits[i].title = NULL; }
            if (g_de.search_hits[i].subtitle) { kfree(g_de.search_hits[i].subtitle); g_de.search_hits[i].subtitle = NULL; }
            if (g_de.search_hits[i].target) { kfree(g_de.search_hits[i].target); g_de.search_hits[i].target = NULL; }
        }
    }
    g_de.search_hit_count = 0;
}

static void push_search_hit(int kind, int score, const char *title, const char *sub,
                            const char *target, uint8_t icon, int extra_idx) {
    if (g_de.search_hit_count >= g_de.search_hit_cap) {
        int ncap = g_de.search_hit_cap > 0 ? g_de.search_hit_cap * 2 : 32;
        de_search_hit_t *nh = (de_search_hit_t *)krealloc(g_de.search_hits, (size_t)ncap * sizeof(de_search_hit_t));
        if (!nh) return;
        g_de.search_hits = nh;
        g_de.search_hit_cap = ncap;
    }
    de_search_hit_t *h = &g_de.search_hits[g_de.search_hit_count++];
    memset(h, 0, sizeof(*h));
    h->match_kind = kind;
    h->score = score;
    h->title = de_strdup(title);
    h->subtitle = de_strdup(sub);
    h->target = de_strdup(target);
    h->icon_kind = icon;
    h->extra_idx = extra_idx;
}

static int score_match(const char *hay, const char *q) {
    if (!hay || !q || !q[0]) return 0;
    size_t ql = strlen(q);
    /* Manual prefix check (avoid importing libc strncasecmp) */
    bool prefix = true;
    for (size_t i = 0; i < ql; i++) {
        if (!hay[i] || de_tolower((unsigned char)hay[i]) != de_tolower((unsigned char)q[i])) {
            prefix = false; break;
        }
    }
    if (prefix) return 100;
    if (de_strcasestr(hay, q)) return 70;
    return 0;
}

static const char *setting_name_tr(int i) {
    switch (i) {
    case 0: return TR("set.search.0", "Personalization & Themes");
    case 1: return TR("set.search.1", "Display & Resolution");
    case 2: return TR("set.search.2", "Sound & Volume");
    case 3: return TR("set.search.3", "Keyboard & Mouse (Input)");
    case 4: return TR("set.search.4", "Date & Time");
    case 5: return TR("set.search.5", "Users & Security PIN");
    case 6: return TR("set.search.6", "Applications & Associations");
    case 7: return TR("set.search.7", "System Resources & Language");
    case 8: return TR("set.search.8", "About Slate & IPO_OS");
    default: return "Settings";
    }
}

void de_start_update_search(void) {
    clear_search_hits();
    g_de.start_scroll = 0;
    if (g_de.start_search_len <= 0 || !g_de.start_search) return;

    const char *q = g_de.start_search;
    /* 1. Discovered Applications */
    for (int i = 0; i < g_de.app_count; i++) {
        int s = score_match(g_de.apps[i].name, q);
        if (s == 0) s = score_match(g_de.apps[i].desc, q) / 2;
        if (s == 0) s = score_match(g_de.apps[i].exec_cmd, q) / 2;
        if (s > 0) {
            s += (int)(g_de.apps[i].launch_count > 10u ? 10u : g_de.apps[i].launch_count);
            push_search_hit(0, s, g_de.apps[i].name, g_de.apps[i].desc,
                            g_de.apps[i].exec_cmd, g_de.apps[i].icon_kind, i);
        }
    }

    /* 2. Settings Categories & External Tabs */
    for (int i = 0; i < 9; i++) {
        const char *sn = setting_name_tr(i);
        int s = score_match(sn, q);
        if (s > 0) {
            push_search_hit(1, s, sn, TR("set.sub", "System Settings"), "builtin:settings", DE_ICON_SETTINGS, i);
        }
    }
    for (int i = 0; i < g_de.provider_count; i++) {
        if (!g_de.providers[i].active) continue;
        int s = score_match(g_de.providers[i].title, q);
        if (s > 0) {
            push_search_hit(1, s, g_de.providers[i].title, TR("set.ext_sub", "Settings Extension"), "builtin:settings", DE_ICON_DRV, 9 + i);
        }
    }

    /* 3. System Folders */
    for (int i = 0; i < 7; i++) {
        int s = score_match(s_sys_folders[i][0], q);
        if (s == 0) s = score_match(s_sys_folders[i][1], q);
        if (s > 0) {
            push_search_hit(2, s, s_sys_folders[i][0], s_sys_folders[i][1], s_sys_folders[i][1], DE_ICON_DIR, 0);
        }
    }

    /* 4. Live filesystem query across Explorer current dir, /home/user/Documents, /system/config */
    static const char *const extra_dirs[3] = { "/home/user/Documents", "/home/user/Desktop", "/system/config" };
    for (int d = 0; d < 3; d++) {
        char *raw = de_fs_list_dir_alloc(extra_dirs[d], NULL);
        if (raw) {
            const char *p = raw;
            while (*p) {
                const char *eol = strchr(p, '\n');
                size_t el = eol ? (size_t)(eol - p) : strlen(p);
                if (el > 0u) {
                    bool is_dir = (p[el - 1u] == '/');
                    size_t nl = is_dir ? (el - 1u) : el;
                    char *nm = de_strndup(p, nl);
                    if (nm) {
                        if (strcmp(nm, ".") != 0 && strcmp(nm, "..") != 0) {
                            int s = score_match(nm, q);
                            if (s > 0) {
                                char *fp = de_join_path_alloc(extra_dirs[d], nm);
                                if (fp) {
                                    push_search_hit(is_dir ? 2 : 3, s, nm, fp, fp,
                                                    de_classify_icon(fp, is_dir), 0);
                                    kfree(fp);
                                }
                            }
                        }
                        kfree(nm);
                    }
                }
                p = eol ? (eol + 1) : (p + strlen(p));
            }
            kfree(raw);
        }
    }

    for (int i = 0; i < g_de.fs_count; i++) {
        int s = score_match(g_de.fs_entries[i].name, q);
        if (s > 0) {
            push_search_hit(g_de.fs_entries[i].is_dir ? 2 : 3, s,
                            g_de.fs_entries[i].name, g_de.fs_entries[i].full_path,
                            g_de.fs_entries[i].full_path, g_de.fs_entries[i].icon_kind, 0);
        }
    }

    /* Sort by descending score */
    for (int i = 0; i < g_de.search_hit_count; i++) {
        for (int j = i + 1; j < g_de.search_hit_count; j++) {
            if (g_de.search_hits[j].score > g_de.search_hits[i].score) {
                de_search_hit_t tmp = g_de.search_hits[i];
                g_de.search_hits[i] = g_de.search_hits[j];
                g_de.search_hits[j] = tmp;
            }
        }
    }
}

/* ============================================================================
 * Start Menu Layout & App Filtering Helpers
 * ============================================================================ */

void de_start_close(void) {
    g_de.start_open = false;
    g_de.start_power_open = false;
    g_de.start_anim = 0.0f;
    g_de.start_hover = -1;
    g_de.start_scroll = 0;
    de_edit_clear(&g_de.start_search, &g_de.start_search_len, &g_de.start_search_cap);
}

static inline bool pt_in_box(const de_box_t *b, int x, int y) {
    return (b && b->w > 0 && b->h > 0 && x >= b->x && y >= b->y && x < b->x + b->w && y < b->y + b->h);
}

static int start_effective_align(void) {
    int sm_a = g_de.layout.sm_align;
    if (sm_a >= 0) return sm_a;
    return (int)g_de.layout.tb_item_align;
}

static void start_menu_rect(int *ox, int *oy, int *ow, int *oh) {
    int wx = 0, wy = 0, ww = g_de.fb_w, wh = g_de.fb_h;
    de_work_area(&wx, &wy, &ww, &wh);
    int px = 0, py = 0, pw = 0, ph = 0;
    de_get_panel_rect(&px, &py, &pw, &ph);
    (void)pw;

    de_panel_layout_t pl;
    de_compute_panel_layout(&pl);

    int mw = (g_de.layout.sm_w > 340) ? g_de.layout.sm_w : 600;
    int mh = (g_de.layout.sm_h > 300) ? g_de.layout.sm_h : 492;
    if (mw > ww - 16) mw = ww - 16;
    if (mh > wh - 12) mh = wh - 12;

    int eff_align = start_effective_align();
    int mx = (eff_align == DE_ALIGN_CENTER)
           ? (wx + (ww - mw) / 2 + g_de.layout.sm_offset_x)
           : (pl.start_btn.x + g_de.layout.sm_offset_x);
    if (mx < 6) mx = 6;
    if (mx + mw > g_de.fb_w - 6) mx = g_de.fb_w - mw - 6;

    int gap_y = (g_de.layout.sm_offset_y >= 0) ? g_de.layout.sm_offset_y : 6;
    int my = (g_de.layout.tb_edge == DE_EDGE_TOP) ? (py + ph + gap_y) : (py - mh - gap_y);
    if (my < wy + 4) my = wy + 4;
    if (my + mh > wy + wh - 4) my = wy + wh - mh - 4;

    if (g_de.cfg.anim_enabled && g_de.start_anim < 0.99f) {
        int shift = (int)((1.0f - g_de.start_anim) * 28.0f);
        if (g_de.layout.tb_edge == DE_EDGE_TOP) my -= shift;
        else my += shift;
    }
    *ox = mx; *oy = my; *ow = mw; *oh = mh;
}

typedef struct {
    de_box_t card;
    de_box_t hdr_bar;
    de_box_t settings_btn;
    de_box_t power_btn;
    de_box_t power_pop;
    de_box_t search;
    de_box_t cat_chips[DE_CAT_COUNT];
    de_box_t folder_chips[7];
    int      folder_chip_cnt;
    de_box_t rail;
    de_box_t pin_grid;
    int      pin_cols;
    int      pin_shown;
    int      pin_tile_w;
    int      pin_tile_h;
    de_box_t list_box;
    de_box_t recent_box;
    int      recent_max;
    bool     modern;
} start_menu_geo_t;

static void compute_start_menu_geo(start_menu_geo_t *g) {
    memset(g, 0, sizeof(*g));
    int mx, my, mw, mh;
    start_menu_rect(&mx, &my, &mw, &mh);
    g->card = (de_box_t){ mx, my, mw, mh };
    g->modern = (g_de.layout.sm_style == DE_START_MODERN);

    int pad = (g_de.layout.sm_pad >= 4) ? g_de.layout.sm_pad : 12;
    int sh = (g_de.layout.sm_search_h >= 22) ? g_de.layout.sm_search_h : 30;
    int hh = (g_de.layout.sm_header_h >= 34) ? g_de.layout.sm_header_h : 44;
    int fh = (g_de.layout.sm_footer_h >= 32) ? g_de.layout.sm_footer_h : 44;

    if (g->modern) {
        /* Layered modern Start menu layout */
        g->search = (de_box_t){ mx + pad, my + pad, mw - pad * 2, sh };
        int cy = my + pad + sh + 8;
        int cw_avail = mw - pad * 2;
        int chip_gap = 4;
        int chip_widths[DE_CAT_COUNT];
        int total_lbl_w = 0;
        for (int c = 0; c < DE_CAT_COUNT; c++) {
            int lw = (int)strlen(cat_label_tr(c)) * 8 + 10;
            if (lw < 38) lw = 38;
            chip_widths[c] = lw;
            total_lbl_w += lw;
        }
        int free_space = cw_avail - (DE_CAT_COUNT - 1) * chip_gap - total_lbl_w;
        int extra_per = (free_space > 0) ? (free_space / DE_CAT_COUNT) : 0;
        int cx_cur = mx + pad;
        for (int c = 0; c < DE_CAT_COUNT; c++) {
            int w_i = chip_widths[c] + extra_per;
            if (cx_cur + w_i > mx + mw - pad) w_i = (mx + mw - pad) - cx_cur;
            if (w_i < 24) w_i = 24;
            g->cat_chips[c] = (de_box_t){ cx_cur, cy, w_i, 22 };
            cx_cur += w_i + chip_gap;
        }

        int fy = my + mh - fh;
        g->hdr_bar = (de_box_t){ mx + 1, fy, mw - 2, fh - 1 };
        g->power_btn = (de_box_t){ mx + mw - pad - 82, fy + (fh - 28) / 2, 82, 28 };
        g->settings_btn = (de_box_t){ g->power_btn.x - 94, fy + (fh - 28) / 2, 88, 28 };
        g->power_pop = (de_box_t){ mx + mw - pad - 172, fy - 116, 172, 114 };

        int body_top = cy + 28;
        int body_bot = fy - 6;
        int body_h = body_bot - body_top;
        int inner_w = mw - pad * 2;

        if (g_de.layout.sm_show_folders) {
            /* Right-aligned compact folder pills in Pinned / section header line */
            int fcnt = 4;
            int fw = 80;
            g->folder_chip_cnt = fcnt;
            int fx0 = mx + mw - pad - fcnt * (fw + 4) + 4;
            for (int f = 0; f < fcnt; f++) {
                g->folder_chips[f] = (de_box_t){ fx0 + f * (fw + 4), body_top, fw, 18 };
            }
        }

        if (g_de.start_search_len == 0 && g_de.start_cat == DE_CAT_ALL && body_h >= 240) {
            int pg_y = body_top + 22;
            int cols = (g_de.layout.sm_cols >= 3 && g_de.layout.sm_cols <= 7) ? g_de.layout.sm_cols : 5;
            int ph_tile = 68;
            int pw_tile = inner_w / cols;
            g->pin_cols = cols;
            g->pin_tile_w = pw_tile;
            g->pin_tile_h = ph_tile;
            int p_cnt = g_de.start_pin_count < cols ? g_de.start_pin_count : cols;
            g->pin_shown = p_cnt;
            g->pin_grid = (de_box_t){ mx + pad, pg_y, inner_w, ph_tile };

            int rec_h = (g_de.recent_count > 0) ? 54 : 0;
            int app_hdr_y = pg_y + ph_tile + 6;
            int app_y = app_hdr_y + 20;
            int app_h = (body_bot - rec_h) - app_y;
            if (app_h < 60) { app_h += rec_h; rec_h = 0; }
            g->list_box = (de_box_t){ mx + pad, app_y, inner_w, app_h };
            if (rec_h > 0) {
                g->recent_box = (de_box_t){ mx + pad, body_bot - rec_h + 2, inner_w, rec_h - 2 };
                g->recent_max = 2;
            }
        } else {
            int rec_h = (g_de.start_search_len == 0 && g_de.recent_count > 0 && g_de.start_cat == DE_CAT_ALL && body_h >= 190) ? 54 : 0;
            int ay = body_top + (g_de.layout.sm_show_folders ? 22 : 2);
            g->list_box = (de_box_t){ mx + pad, ay, inner_w, (body_bot - rec_h) - ay };
            if (rec_h > 0) {
                g->recent_box = (de_box_t){ mx + pad, body_bot - rec_h + 2, inner_w, rec_h - 2 };
                g->recent_max = 2;
            }
        }
    } else {
        /* Classic sidebar Start menu layout */
        g->hdr_bar = (de_box_t){ mx + 1, my + 1, mw - 2, hh };
        g->settings_btn = (de_box_t){ mx + mw - 188, my + (hh - 28) / 2, 92, 28 };
        g->power_btn = (de_box_t){ mx + mw - 90, my + (hh - 28) / 2, 80, 28 };
        g->power_pop = (de_box_t){ mx + mw - 178, my + hh - 2, 170, 114 };

        int sy = my + hh + 6;
        g->search = (de_box_t){ mx + 10, sy, mw - 20, sh };

        int body_y = sy + sh + 6;
        int body_h = (my + mh) - body_y - 6;
        int rail_w = (g_de.layout.sm_rail_w >= 96) ? g_de.layout.sm_rail_w : 148;
        g->rail = (de_box_t){ mx + 1, body_y, rail_w, body_h };
        for (int c = 0; c < DE_CAT_COUNT; c++) {
            g->cat_chips[c] = (de_box_t){ mx + 6, body_y + 22 + c * 22, rail_w - 10, 20 };
        }
        int fld_y0 = body_y + 22 + DE_CAT_COUNT * 22 + 8 + 18;
        g->folder_chip_cnt = g_de.layout.sm_show_folders ? 7 : 0;
        for (int f = 0; f < g->folder_chip_cnt; f++) {
            int fy = fld_y0 + f * 21;
            if (fy + 20 > my + mh - 4) break;
            g->folder_chips[f] = (de_box_t){ mx + 8, fy, rail_w - 14, 20 };
        }

        int lx = mx + rail_w + 8;
        int lw = mw - rail_w - 16;
        int rec_h = (g_de.start_search_len == 0 && g_de.recent_count > 0 && g_de.start_cat == DE_CAT_ALL && body_h >= 190) ? 74 : 0;
        g->list_box = (de_box_t){ lx, body_y, lw, body_h - rec_h };
        if (rec_h > 0) {
            g->recent_box = (de_box_t){ lx, body_y + body_h - rec_h + 2, lw, rec_h - 2 };
            g->recent_max = 2;
        }
    }
}

static int gather_start_apps(int *out_idx, int max_n) {
    int cnt = 0;
    if (g_de.start_cat == DE_CAT_PINNED) {
        for (int i = 0; i < g_de.start_pin_count && cnt < max_n; i++) {
            for (int a = 0; a < g_de.app_count; a++) {
                if (strcmp(DE_S(g_de.apps[a].exec_cmd), DE_S(g_de.start_pins[i].cmd)) == 0) {
                    out_idx[cnt++] = a;
                    break;
                }
            }
        }
        return cnt;
    }
    if (g_de.start_cat == DE_CAT_RECENT) {
        for (int a = 0; a < g_de.app_count && cnt < max_n; a++) {
            if (g_de.apps[a].launch_count > 0u) out_idx[cnt++] = a;
        }
        for (int i = 0; i < cnt; i++) {
            for (int j = i + 1; j < cnt; j++) {
                if (g_de.apps[out_idx[j]].last_launch_seq > g_de.apps[out_idx[i]].last_launch_seq) {
                    int t = out_idx[i]; out_idx[i] = out_idx[j]; out_idx[j] = t;
                }
            }
        }
        return cnt;
    }
    for (int a = 0; a < g_de.app_count && cnt < max_n; a++) {
        if (g_de.start_cat == DE_CAT_ALL || (int)g_de.apps[a].category == g_de.start_cat) {
            out_idx[cnt++] = a;
        }
    }
    return cnt;
}

void de_draw_start_menu(int cx0, int cy0, int cx1, int cy1) {
    start_menu_geo_t g;
    compute_start_menu_geo(&g);
    int mx = g.card.x, my = g.card.y, mw = g.card.w, mh = g.card.h;
    if (mx + mw <= cx0 || mx >= cx1 || my + mh <= cy0 || my >= cy1) return;

    int sm_rad = g_de.layout.sm_radius;
    int row_h = (g_de.layout.sm_row_h >= 22) ? g_de.layout.sm_row_h : 28;
    de_draw_shadow_clip(mx, my, mw, mh, cx0, cy0, cx1, cy1);
    de_draw_box_radius_clip(mx, my, mw, mh, sm_rad, T_COL(panel_bg), T_COL(accent), cx0, cy0, cx1, cy1);

    /* User Profile + Settings + Power Bar (Footer in Modern mode, Header in Classic) */
    de_draw_rect_clip(g.hdr_bar.x, g.hdr_bar.y, g.hdr_bar.w, g.hdr_bar.h,
                      g.modern ? T_COL(start_footer_bg) : T_COL(win_hdr_act), cx0, cy0, cx1, cy1);
    if (g.modern) {
        de_draw_rect_clip(g.hdr_bar.x, g.hdr_bar.y, g.hdr_bar.w, 1, T_COL(win_border), cx0, cy0, cx1, cy1);
    } else {
        de_draw_rect_clip(g.hdr_bar.x, g.hdr_bar.y + g.hdr_bar.h - 1, g.hdr_bar.w, 1, T_COL(win_border), cx0, cy0, cx1, cy1);
    }

    int av_y = g.hdr_bar.y + (g.hdr_bar.h - 30) / 2;
    de_draw_round_rect_clip(mx + 12, av_y, 30, 30, g_de.cfg.user_avatar_col, T_COL(accent_hi), cx0, cy0, cx1, cy1);
    char init_ch[2] = { (g_de.cfg.user_name && g_de.cfg.user_name[0]) ? g_de.cfg.user_name[0] : 'U', '\0' };
    de_draw_text_clip(mx + 23, av_y + 7, init_ch, 0xFFFFFFFFu, 1, cx0, cy0, cx1, cy1);
    de_draw_text_maxw_clip(mx + 50, av_y + 1, 180, DE_S(g_de.cfg.user_name), T_COL(text), 1, cx0, cy0, cx1, cy1);
    de_draw_text_clip(mx + 50, av_y + 17, "Slate Shell", T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);

    de_draw_box_radius_clip(g.settings_btn.x, g.settings_btn.y, g.settings_btn.w, g.settings_btn.h,
                            sm_rad, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
    de_draw_text_aligned_wrapped_clip(g.settings_btn.x + 2, g.settings_btn.y + (g.settings_btn.h - 16) / 2,
                                      g.settings_btn.w - 4, TR("ui.settings", "Settings"),
                                      T_COL(text), 0u, false, DE_ALIGN_CENTER, 1, 16, cx0, cy0, cx1, cy1);

    de_draw_box_radius_clip(g.power_btn.x, g.power_btn.y, g.power_btn.w, g.power_btn.h,
                            sm_rad, g_de.start_power_open ? T_COL(red) : 0xFF4C2228u, T_COL(red), cx0, cy0, cx1, cy1);
    de_draw_text_aligned_wrapped_clip(g.power_btn.x + 2, g.power_btn.y + (g.power_btn.h - 16) / 2,
                                      g.power_btn.w - 4, TR("ui.power", "Power"),
                                      0xFFFFFFFFu, 0u, false, DE_ALIGN_CENTER, 1, 16, cx0, cy0, cx1, cy1);

    /* Global Search Pill */
    de_draw_box_radius_clip(g.search.x, g.search.y, g.search.w, g.search.h, sm_rad,
                            T_COL(search_bg), g_de.start_search_focus ? T_COL(accent_hi) : T_COL(win_border),
                            cx0, cy0, cx1, cy1);
    int smax = (g.search.w - 92) / 8;
    if (smax < 8) smax = 8;
    const char *pfx = TR("ui.search_prefix", "Search:");
    char *sbuf = (g_de.start_search_len > 0)
        ? de_str_fmt("%s %s_", pfx, de_tail_view(DE_S(g_de.start_search), smax))
        : de_str_fmt("%s%s", TR("ui.search_placeholder", "Search apps, files, settings..."), g_de.start_search_focus ? "_" : "");
    if (sbuf) {
        de_draw_text_maxw_clip(g.search.x + 12, g.search.y + (g.search.h - 16) / 2, g.search.w - 24, sbuf,
                               g_de.start_search_len > 0 ? T_COL(text) : T_COL(text_muted), 1, cx0, cy0, cx1, cy1);
        kfree(sbuf);
    }

    if (!g.modern) {
        /* Classic Left Category & Folder Rail */
        de_draw_rect_clip(g.rail.x, g.rail.y, g.rail.w, g.rail.h, T_COL(sidebar_bg), cx0, cy0, cx1, cy1);
        de_draw_rect_clip(g.rail.x + g.rail.w, g.rail.y, 1, g.rail.h, T_COL(win_border), cx0, cy0, cx1, cy1);
        de_draw_text_clip(g.rail.x + 10, g.rail.y + 4, TR("ui.categories", "CATEGORIES"), T_COL(text_muted), 1, cx0, cy0, cx1, cy1);
        for (int c = 0; c < DE_CAT_COUNT; c++) {
            bool act = (g_de.start_search_len == 0 && g_de.start_cat == c);
            if (act) {
                de_draw_box_radius_clip(g.cat_chips[c].x, g.cat_chips[c].y, g.cat_chips[c].w, g.cat_chips[c].h,
                                        sm_rad, T_COL(btn_active), T_COL(accent), cx0, cy0, cx1, cy1);
            }
            de_draw_text_maxw_clip(g.cat_chips[c].x + 6, g.cat_chips[c].y + 2, g.cat_chips[c].w - 10,
                                   cat_label_tr(c), act ? T_COL(text) : T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        }
        if (g.folder_chip_cnt > 0) {
            int hdr_y = g.folder_chips[0].y - 18;
            de_draw_rect_clip(g.rail.x + 8, hdr_y - 4, g.rail.w - 14, 1, T_COL(win_border), cx0, cy0, cx1, cy1);
            de_draw_text_clip(g.rail.x + 10, hdr_y, TR("ui.folders", "FOLDERS"), T_COL(text_muted), 1, cx0, cy0, cx1, cy1);
            for (int f = 0; f < g.folder_chip_cnt; f++) {
                if (g.folder_chips[f].h <= 0) break;
                de_draw_text_maxw_clip(g.folder_chips[f].x + 4, g.folder_chips[f].y + 2,
                                       g.folder_chips[f].w - 8, s_sys_folders[f][0],
                                       T_COL(amber), 1, cx0, cy0, cx1, cy1);
            }
        }
    } else {
        /* Modern Horizontal Category Chips */
        for (int c = 0; c < DE_CAT_COUNT; c++) {
            bool act = (g_de.start_search_len == 0 && g_de.start_cat == c);
            de_draw_box_radius_clip(g.cat_chips[c].x, g.cat_chips[c].y, g.cat_chips[c].w, g.cat_chips[c].h,
                                    sm_rad, act ? T_COL(accent) : T_COL(btn_idle),
                                    act ? T_COL(accent_hi) : T_COL(win_border), cx0, cy0, cx1, cy1);
            de_draw_text_aligned_wrapped_clip(g.cat_chips[c].x + 2, g.cat_chips[c].y + 3, g.cat_chips[c].w - 4,
                                              cat_label_tr(c), act ? 0xFFFFFFFFu : T_COL(text_dim),
                                              0u, false, DE_ALIGN_CENTER, 1, 16, cx0, cy0, cx1, cy1);
        }

        /* Modern Pinned Tile Grid (when in default All view with empty search) */
        if (g.pin_shown > 0 && g_de.start_search_len == 0) {
            de_draw_text_clip(g.pin_grid.x + 2, g.pin_grid.y - 19, TR("cat.pinned", "Pinned"), T_COL(text), 1, cx0, cy0, cx1, cy1);
            for (int f = 0; f < g.folder_chip_cnt; f++) {
                de_draw_box_radius_clip(g.folder_chips[f].x, g.folder_chips[f].y, g.folder_chips[f].w, g.folder_chips[f].h,
                                        sm_rad, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
                de_draw_text_aligned_wrapped_clip(g.folder_chips[f].x + 2, g.folder_chips[f].y + 1,
                                                  g.folder_chips[f].w - 4, s_sys_folders[f][0],
                                                  T_COL(amber), 0u, false, DE_ALIGN_CENTER, 1, 16, cx0, cy0, cx1, cy1);
            }
            for (int i = 0; i < g.pin_shown; i++) {
                if (!g_de.start_pins[i].used) continue;
                int tx = g.pin_grid.x + i * g.pin_tile_w;
                int ty = g.pin_grid.y;
                de_draw_box_radius_clip(tx + 2, ty + 2, g.pin_tile_w - 4, g.pin_tile_h - 4, sm_rad,
                                        T_COL(list_alt), T_COL(win_border), cx0, cy0, cx1, cy1);
                de_draw_icon_target_clip(tx + (g.pin_tile_w - 32) / 2, ty + 8, 32,
                                         DE_S(g_de.start_pins[i].cmd), false,
                                         g_de.start_pins[i].icon_kind, DE_S(g_de.start_pins[i].icon_path),
                                         cx0, cy0, cx1, cy1);
                de_draw_text_aligned_wrapped_clip(tx + 4, ty + 44, g.pin_tile_w - 8,
                                                  DE_S(g_de.start_pins[i].label),
                                                  T_COL(text), 0u, false, DE_ALIGN_CENTER, 1, 16, cx0, cy0, cx1, cy1);
            }
            de_draw_text_clip(g.list_box.x + 2, g.list_box.y - 18, TR("ui.all_apps", "All Applications"),
                              T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        } else if (g_de.start_search_len == 0) {
            de_draw_text_clip(g.list_box.x + 2, g.list_box.y - 19, cat_label_tr(g_de.start_cat),
                              T_COL(text), 1, cx0, cy0, cx1, cy1);
            for (int f = 0; f < g.folder_chip_cnt; f++) {
                de_draw_box_radius_clip(g.folder_chips[f].x, g.folder_chips[f].y, g.folder_chips[f].w, g.folder_chips[f].h,
                                        sm_rad, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
                de_draw_text_aligned_wrapped_clip(g.folder_chips[f].x + 2, g.folder_chips[f].y + 1,
                                                  g.folder_chips[f].w - 4, s_sys_folders[f][0],
                                                  T_COL(amber), 0u, false, DE_ALIGN_CENTER, 1, 16, cx0, cy0, cx1, cy1);
            }
        }
    }

    /* Main List Area (Search Hits or Application Rows) */
    int lx = g.list_box.x, ly = g.list_box.y, lw = g.list_box.w, lh = g.list_box.h;
    if (g_de.start_search_len > 0) {
        int vis = lh / 36;
        if (g_de.search_hit_count == 0) {
            de_draw_text_clip(lx + 12, ly + 20, TR("ui.nothing_found", "No matches found"), T_COL(text_muted), 1, cx0, cy0, cx1, cy1);
        }
        for (int i = 0; i < vis; i++) {
            int idx = g_de.start_scroll + i;
            if (idx >= g_de.search_hit_count) break;
            const de_search_hit_t *h = &g_de.search_hits[idx];
            int ry = ly + i * 36;
            if (idx == g_de.start_hover) {
                de_draw_box_radius_clip(lx, ry, lw, 34, sm_rad, T_COL(btn_hover), T_COL(accent), cx0, cy0, cx1, cy1);
            }
            de_draw_icon_target_clip(lx + 6, ry + 8, 18,
                                     DE_S(h->target), (h->match_kind == 2), h->icon_kind, NULL,
                                     cx0, cy0, cx1, cy1);
            de_draw_text_maxw_clip(lx + 30, ry + 2, lw - 86, DE_S(h->title), T_COL(text), 1, cx0, cy0, cx1, cy1);
            de_draw_text_maxw_clip(lx + 30, ry + 18, lw - 86, DE_S(h->subtitle), T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
            const char *ktag = (h->match_kind == 0) ? "App" : (h->match_kind == 1) ? "Set"
                             : (h->match_kind == 2) ? "Dir" : "File";
            de_draw_text_clip(lx + lw - 42, ry + 9, ktag, T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);
        }
    } else {
        int cap_n = g_de.app_count > 0 ? g_de.app_count : 1;
        int *app_idxs = (int *)kmalloc((size_t)cap_n * sizeof(int));
        int acnt = app_idxs ? gather_start_apps(app_idxs, cap_n) : 0;
        int vis = lh / row_h;
        for (int i = 0; i < vis; i++) {
            int pos = g_de.start_scroll + i;
            if (pos >= acnt) break;
            const de_app_entry_t *a = &g_de.apps[app_idxs[pos]];
            int ry = ly + i * row_h;
            if (pos == g_de.start_hover) {
                de_draw_box_radius_clip(lx, ry, lw, row_h - 3, sm_rad, T_COL(btn_hover), T_COL(accent), cx0, cy0, cx1, cy1);
            }
            de_draw_icon_target_clip(lx + 6, ry + (row_h - 18) / 2, 18,
                                     DE_S(a->exec_cmd), false, a->icon_kind, DE_S(a->icon_path),
                                     cx0, cy0, cx1, cy1);
            de_draw_text_maxw_clip(lx + 30, ry + (row_h - 16) / 2, lw - 150, DE_S(a->name), T_COL(text), 1, cx0, cy0, cx1, cy1);

            bool on_desk = de_pin_exists(g_de.desk_pins, g_de.desk_pin_count, a->exec_cmd);
            bool on_pan = de_pin_exists(g_de.panel_pins, g_de.panel_pin_count, a->exec_cmd);
            int pby = ry + (row_h - 20) / 2;
            de_draw_box_radius_clip(lx + lw - 114, pby, 54, 20, sm_rad,
                                    on_desk ? T_COL(accent) : T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
            de_draw_text_clip(lx + lw - 109, pby + 2, on_desk ? "Desk-" : "+Desk", T_COL(text), 1, cx0, cy0, cx1, cy1);
            de_draw_box_radius_clip(lx + lw - 56, pby, 52, 20, sm_rad,
                                    on_pan ? T_COL(orange) : T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
            de_draw_text_clip(lx + lw - 51, pby + 2, on_pan ? "Bar-" : "+Bar", T_COL(text), 1, cx0, cy0, cx1, cy1);
        }
        if (app_idxs) kfree(app_idxs);

        if (g.recent_box.h > 0 && g.recent_max > 0) {
            int rfy = g.recent_box.y;
            de_draw_rect_clip(g.recent_box.x, rfy, g.recent_box.w, 1, T_COL(win_border), cx0, cy0, cx1, cy1);
            de_draw_text_clip(g.recent_box.x + 2, rfy + 3, TR("ui.recent_files", "RECENT FILES"), T_COL(text_muted), 1, cx0, cy0, cx1, cy1);
            int max_rf = g_de.recent_count < g.recent_max ? g_de.recent_count : g.recent_max;
            if (g.modern) {
                int half_w = (g.recent_box.w - 8) / 2;
                for (int r = 0; r < max_rf; r++) {
                    int rx_i = g.recent_box.x + r * (half_w + 8);
                    int ry_i = rfy + 20;
                    de_draw_box_radius_clip(rx_i, ry_i, half_w, 26, sm_rad, T_COL(list_alt), T_COL(win_border), cx0, cy0, cx1, cy1);
                    de_draw_icon_target_clip(rx_i + 6, ry_i + 5, 16,
                                             DE_S(g_de.recents[r].path), false, g_de.recents[r].icon_kind, NULL,
                                             cx0, cy0, cx1, cy1);
                    de_draw_text_maxw_clip(rx_i + 26, ry_i + 5, half_w - 32, DE_S(g_de.recents[r].name), T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
                }
            } else {
                for (int r = 0; r < max_rf; r++) {
                    int y = rfy + 21 + r * 22;
                    de_draw_icon_target_clip(g.recent_box.x + 4, y + 2, 16,
                                             DE_S(g_de.recents[r].path), false, g_de.recents[r].icon_kind, NULL,
                                             cx0, cy0, cx1, cy1);
                    de_draw_text_maxw_clip(g.recent_box.x + 24, y + 3, g.recent_box.w - 30, DE_S(g_de.recents[r].path), T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
                }
            }
        }
    }

    if (g_de.start_power_open) {
        de_draw_shadow_clip(g.power_pop.x, g.power_pop.y, g.power_pop.w, g.power_pop.h, cx0, cy0, cx1, cy1);
        de_draw_box_radius_clip(g.power_pop.x, g.power_pop.y, g.power_pop.w, g.power_pop.h, sm_rad,
                                T_COL(win_bg), T_COL(red), cx0, cy0, cx1, cy1);
        const char *pwr_lbl[4] = {
            TR("pwr.lock",     "Lock"),
            TR("pwr.logout",   "Log Out"),
            TR("pwr.reboot",   "Reboot"),
            TR("pwr.shutdown", "Shut Down")
        };
        for (int i = 0; i < 4; i++) {
            int iy = g.power_pop.y + 5 + i * 26;
            uint32_t col = (i >= 2) ? T_COL(red) : T_COL(text);
            de_draw_text_maxw_clip(g.power_pop.x + 12, iy + 4, g.power_pop.w - 20, pwr_lbl[i], col, 1, cx0, cy0, cx1, cy1);
        }
    }
}

bool de_handle_start_mouse(int mx, int my, bool left_pressed, bool right_pressed, int wheel) {
    if (!g_de.start_open) return false;
    start_menu_geo_t g;
    compute_start_menu_geo(&g);

    if (!pt_in_box(&g.card, mx, my)) {
        de_panel_layout_t pl;
        de_compute_panel_layout(&pl);
        if ((left_pressed || right_pressed) &&
            !pt_in_box(&pl.start_btn, mx, my) && !pt_in_box(&pl.search_btn, mx, my)) {
            de_start_close();
            de_gfx_invalidate_all();
        }
        return false;
    }

    if (g_de.start_power_open && pt_in_box(&g.power_pop, mx, my)) {
        if (left_pressed) {
            int pi = (my - g.power_pop.y - 5) / 26;
            de_start_close();
            if (pi == 0) {
                de_lock_session();
            } else if (pi == 1) {
                de_show_confirm(DE_ACT_LOGOUT, TR("pwr.logout", "Log Out"),
                                TR("pwr.logout_msg", "End desktop session and return to text console?"), "");
            } else if (pi == 2) {
                de_show_confirm(DE_ACT_REBOOT, TR("pwr.reboot_title", "Reboot System"),
                                TR("pwr.reboot_msg", "Save settings and reboot IPO_OS?"), "");
            } else if (pi == 3) {
                de_show_confirm(DE_ACT_SHUTDOWN, TR("pwr.shutdown_title", "Shut Down"),
                                TR("pwr.shutdown_msg", "Close running tasks and power off IPO_OS?"), "");
            }
            de_gfx_invalidate_all();
        }
        return true;
    }

    if (wheel != 0) {
        g_de.start_scroll -= wheel * 2;
        if (g_de.start_scroll < 0) g_de.start_scroll = 0;
        de_gfx_invalidate_all();
        return true;
    }

    if (left_pressed) {
        if (pt_in_box(&g.power_btn, mx, my)) {
            g_de.start_power_open = !g_de.start_power_open;
            de_gfx_invalidate_all();
            return true;
        }
        g_de.start_power_open = false;
        if (pt_in_box(&g.settings_btn, mx, my)) {
            de_start_close();
            de_open_de_win(DE_WIN_SETTINGS, NULL);
            return true;
        }
        if (pt_in_box(&g.search, mx, my)) {
            g_de.start_search_focus = true;
            de_gfx_invalidate_all();
            return true;
        }
        for (int c = 0; c < DE_CAT_COUNT; c++) {
            if (pt_in_box(&g.cat_chips[c], mx, my)) {
                g_de.start_cat = c;
                g_de.start_scroll = 0;
                de_edit_clear(&g_de.start_search, &g_de.start_search_len, &g_de.start_search_cap);
                de_gfx_invalidate_all();
                return true;
            }
        }
        for (int f = 0; f < g.folder_chip_cnt; f++) {
            if (pt_in_box(&g.folder_chips[f], mx, my)) {
                de_start_close();
                de_open_de_win(DE_WIN_FILES, s_sys_folders[f][1]);
                return true;
            }
        }
    }

    if (g.pin_shown > 0 && g_de.start_search_len == 0 && pt_in_box(&g.pin_grid, mx, my)) {
        int col = (mx - g.pin_grid.x) / (g.pin_tile_w > 0 ? g.pin_tile_w : 1);
        if (col >= 0 && col < g.pin_shown && g_de.start_pins[col].used) {
            if (left_pressed) {
                char *cmd_copy = de_strdup(DE_S(g_de.start_pins[col].cmd));
                de_start_close();
                if (cmd_copy) { de_launch_target(cmd_copy, NULL); kfree(cmd_copy); }
            } else if (right_pressed) {
                de_open_ctx_menu(DE_CTX_START_APP, col, NULL,
                                 DE_S(g_de.start_pins[col].cmd), DE_S(g_de.start_pins[col].label),
                                 g_de.start_pins[col].icon_kind, mx, my);
            }
            return true;
        }
    }

    if (pt_in_box(&g.list_box, mx, my)) {
        int row_h = (g_de.layout.sm_row_h >= 22) ? g_de.layout.sm_row_h : 28;
        int irx = mx - g.list_box.x;
        int lw = g.list_box.w;
        if (g_de.start_search_len > 0) {
            int idx = g_de.start_scroll + (my - g.list_box.y) / 36;
            if (idx >= 0 && idx < g_de.search_hit_count) {
                if (idx != g_de.start_hover) { g_de.start_hover = idx; de_gfx_invalidate_rect(g.card.x, g.card.y, g.card.w, g.card.h); }
                if (left_pressed) {
                    const de_search_hit_t *h = &g_de.search_hits[idx];
                    de_start_close();
                    if (h->match_kind == 1) { g_de.set_tab = h->extra_idx; de_open_de_win(DE_WIN_SETTINGS, NULL); }
                    else if (h->match_kind == 2) de_open_de_win(DE_WIN_FILES, h->target);
                    else de_launch_target(h->target, NULL);
                    de_gfx_invalidate_all();
                }
            }
        } else {
            int cap_n = g_de.app_count > 0 ? g_de.app_count : 1;
            int *app_idxs = (int *)kmalloc((size_t)cap_n * sizeof(int));
            int acnt = app_idxs ? gather_start_apps(app_idxs, cap_n) : 0;
            int pos = g_de.start_scroll + (my - g.list_box.y) / row_h;
            if (pos >= 0 && pos < acnt) {
                if (pos != g_de.start_hover) { g_de.start_hover = pos; de_gfx_invalidate_rect(g.card.x, g.card.y, g.card.w, g.card.h); }
                const de_app_entry_t *a = &g_de.apps[app_idxs[pos]];
                if (left_pressed) {
                    if (irx >= lw - 114 && irx < lw - 60) {
                        if (de_pin_exists(g_de.desk_pins, g_de.desk_pin_count, a->exec_cmd))
                            de_pin_remove(0, a->exec_cmd);
                        else
                            de_pin_add(0, a->exec_cmd, a->name, a->icon_kind, a->icon_path);
                        de_cfg_save();
                    } else if (irx >= lw - 56 && irx < lw - 4) {
                        if (de_pin_exists(g_de.panel_pins, g_de.panel_pin_count, a->exec_cmd))
                            de_pin_remove(1, a->exec_cmd);
                        else
                            de_pin_add(1, a->exec_cmd, a->name, a->icon_kind, a->icon_path);
                        de_cfg_save();
                    } else {
                        de_start_close();
                        de_launch_target(a->exec_cmd, NULL);
                    }
                    de_gfx_invalidate_all();
                } else if (right_pressed) {
                    de_open_ctx_menu(DE_CTX_START_APP, app_idxs[pos], NULL,
                                     a->exec_cmd, a->name, a->icon_kind, mx, my);
                }
            }
            if (app_idxs) kfree(app_idxs);
        }
        return true;
    }

    if (left_pressed && g.recent_box.h > 0 && pt_in_box(&g.recent_box, mx, my)) {
        int max_rf = g_de.recent_count < g.recent_max ? g_de.recent_count : g.recent_max;
        int r = -1;
        if (g.modern) {
            int half_w = (g.recent_box.w - 8) / 2;
            r = (mx - g.recent_box.x) / (half_w > 0 ? (half_w + 8) : 1);
        } else {
            r = (my - (g.recent_box.y + 21)) / 22;
        }
        if (r >= 0 && r < max_rf) {
            de_start_close();
            const char *rp = g_de.recents[r].path;
            const de_assoc_t *as = de_assoc_find(rp);
            de_launch_target(as ? as->runner : rp, as ? rp : NULL);
        }
        return true;
    }
    return true;
}

bool de_handle_start_key(uint8_t make, bool shift, bool ctrl, const ipo_key_event_t *kev) {
    (void)ctrl; (void)kev;
    if (!g_de.start_open) return false;
    if (make == 0x01u) {
        de_start_close();
        de_gfx_invalidate_all();
        return true;
    }
    if (make == 0x1Cu) {
        if (g_de.start_search_len > 0 && g_de.search_hit_count > 0) {
            int idx = (g_de.start_hover >= 0 && g_de.start_hover < g_de.search_hit_count) ? g_de.start_hover : 0;
            const de_search_hit_t *h = &g_de.search_hits[idx];
            de_start_close();
            if (h->match_kind == 1) { g_de.set_tab = h->extra_idx; de_open_de_win(DE_WIN_SETTINGS, NULL); }
            else if (h->match_kind == 2) de_open_de_win(DE_WIN_FILES, h->target);
            else de_launch_target(h->target, NULL);
            de_gfx_invalidate_all();
            return true;
        }
    }
    if (make == 0x48u && g_de.start_hover > 0) { g_de.start_hover--; de_gfx_invalidate_all(); return true; }
    if (make == 0x50u) { g_de.start_hover++; de_gfx_invalidate_all(); return true; }
    if (make == 0x0Eu && g_de.start_search_len > 0) {
        de_edit_bksp(g_de.start_search, &g_de.start_search_len);
        g_de.start_hover = 0;
        de_start_update_search();
        de_gfx_invalidate_all();
        return true;
    }
    const char *k = de_key_string_with_fallback(make, shift);
    if (k && (unsigned char)k[0] >= 0x20u) {
        if (de_edit_append(&g_de.start_search, &g_de.start_search_len, &g_de.start_search_cap, k)) {
            g_de.start_search_focus = true;
            g_de.start_hover = 0;
            de_start_update_search();
            de_gfx_invalidate_all();
        }
        return true;
    }
    return false;
}

/* ============================================================================
 * Enhanced Taskbar, Tray & Flyouts
 * ============================================================================ */

static const char *de_win_short_name(int idx) {
    switch (idx) {
    case DE_WIN_FILES:    return TR("win.files",    "Files");
    case DE_WIN_TERM:     return TR("win.terminal", "Terminal");
    case DE_WIN_SETTINGS: return TR("win.settings", "Settings");
    case DE_WIN_MON:      return TR("win.monitor",  "Monitor");
    case DE_WIN_EDITOR:   return TR("win.editor",   "DraftPad");
    case DE_WIN_VIEWER:   return TR("win.viewer",   "PixView");
    default:              return "Window";
    }
}

static uint32_t s_sd_de_mask = 0u;
static wm_window_t *s_sd_ext_wins[16];
static int s_sd_ext_cnt = 0;

void de_show_desktop_toggle(void) {
    bool any_open = false;
    for (int k = 0; k < DE_WIN_COUNT; k++) {
        if (g_de.wins[k].open && !g_de.wins[k].minimized) { any_open = true; break; }
    }
    if (!any_open) {
        for (wm_window_t *ew = wm_head; ew; ew = ew->next) {
            if (de_ext_win_visible(ew) && !ew->minimized) { any_open = true; break; }
        }
    }

    if (any_open || !g_de.all_minimized) {
        s_sd_de_mask = 0u;
        s_sd_ext_cnt = 0;
        for (int k = 0; k < DE_WIN_COUNT; k++) {
            if (g_de.wins[k].open && !g_de.wins[k].minimized) {
                s_sd_de_mask |= (1u << k);
                g_de.wins[k].minimized = true;
            }
        }
        for (wm_window_t *ew = wm_head; ew && s_sd_ext_cnt < 16; ew = ew->next) {
            if (de_ext_win_visible(ew) && !ew->minimized) {
                s_sd_ext_wins[s_sd_ext_cnt++] = ew;
                wm_minimize(ew);
            }
        }
        g_de.all_minimized = true;
        de_start_close();
        g_de.notif_open = false; g_de.quick_open = false; g_de.clock_flyout_open = false;
    } else {
        for (int k = 0; k < DE_WIN_COUNT; k++) {
            if ((s_sd_de_mask & (1u << k)) != 0u && g_de.wins[k].open) {
                g_de.wins[k].minimized = false;
            }
        }
        for (int i = 0; i < s_sd_ext_cnt; i++) {
            for (wm_window_t *ew = wm_head; ew; ew = ew->next) {
                if (ew == s_sd_ext_wins[i]) { ew->minimized = false; break; }
            }
        }
        g_de.all_minimized = false;
    }
    de_gfx_invalidate_all();
}

void de_compute_panel_layout(de_panel_layout_t *pl) {
    memset(pl, 0, sizeof(*pl));
    de_get_panel_rect(&pl->panel.x, &pl->panel.y, &pl->panel.w, &pl->panel.h);
    int px = pl->panel.x, py = pl->panel.y, pw = pl->panel.w, ph = pl->panel.h;
    int by = py + 4;
    int bh = ph - 8;
    if (bh < 20) { by = py + 2; bh = ph - 4; }
    int tby = py + 5;
    int tbh = ph - 10;
    if (tbh < 18) { tby = py + 3; tbh = ph - 6; }

    /* Compute right-aligned system tray boxes from right edge inward */
    int rx_end = px + pw;
    if (g_de.layout.tb_show_desktop_btn) {
        pl->show_desk_btn = (de_box_t){ rx_end - 9, py + 2, 8, ph - 4 };
        rx_end -= 12;
    } else {
        rx_end -= 4;
    }
    if (g_de.layout.tb_show_clock) {
        int cw = 96;
        rx_end -= cw;
        pl->clock_btn = (de_box_t){ rx_end, by, cw, bh };
        rx_end -= 4;
    }
    if (g_de.layout.tb_show_notif) {
        int nw = 36;
        rx_end -= nw;
        pl->notif_btn = (de_box_t){ rx_end, tby, nw, tbh };
        rx_end -= 4;
    }
    if (g_de.layout.tb_show_lang) {
        int lw = 38;
        rx_end -= lw;
        pl->lang_btn = (de_box_t){ rx_end, tby, lw, tbh };
        rx_end -= 4;
    }
    if (g_de.layout.tb_show_vol) {
        int vw = 46;
        rx_end -= vw;
        pl->vol_btn = (de_box_t){ rx_end, tby, vw, tbh };
        rx_end -= 4;
    }
    if (g_de.cfg.show_fps_tray && g_de.layout.tb_show_fps) {
        int fw = 68;
        rx_end -= fw;
        pl->fps_btn = (de_box_t){ rx_end, tby, fw, tbh };
        rx_end -= 4;
    }
    pl->tray_x = rx_end;

    /* Compute Start + Search + Pinned + Active Windows strip */
    int gap = (g_de.layout.tb_btn_gap >= 1) ? g_de.layout.tb_btn_gap : 4;
    int start_w = (g_de.layout.tb_start_w >= 28) ? g_de.layout.tb_start_w : 40;
    if (g_de.layout.tb_start_text && start_w < 68) start_w = 72;
    int search_w = g_de.layout.tb_search_w;
    int pin_w = (g_de.layout.tb_pin_w > 0) ? g_de.layout.tb_pin_w : bh;
    if (pin_w < 26) pin_w = 26;

    int win_base_w = g_de.layout.tb_show_labels
                   ? ((g_de.layout.tb_win_w >= 56) ? g_de.layout.tb_win_w : 126)
                   : bh;
    int avail_w = (pl->tray_x - 8) - (px + 6);
    if (avail_w < 120) avail_w = 120;

    int pins_n = 0;
    for (int i = 0; i < g_de.panel_pin_count && pins_n < 12; i++) {
        if (g_de.panel_pins[i].used) pins_n++;
    }
    int wins_n = 0;
    for (int k = 0; k < DE_WIN_COUNT && wins_n < 16; k++) {
        if (g_de.wins[k].open) wins_n++;
    }
    for (wm_window_t *ew = wm_head; ew && wins_n < 24; ew = ew->next) {
        if (de_ext_win_visible(ew)) wins_n++;
    }

    int fixed_w = start_w + (search_w > 0 ? (gap + search_w) : 0) +
                  pins_n * (pin_w + gap) + (wins_n > 0 ? 8 : 0);
    int win_w = win_base_w;
    if (wins_n > 0 && fixed_w + wins_n * (win_w + gap) > avail_w) {
        win_w = (avail_w - fixed_w) / wins_n - gap;
        if (win_w < 42) win_w = 42;
    }
    int total_w = fixed_w + wins_n * (win_w + gap);
    if (total_w > avail_w) total_w = avail_w;

    int cur_x = (g_de.layout.tb_item_align == DE_ALIGN_CENTER)
              ? (px + (pw - total_w) / 2)
              : (px + 8);
    if (cur_x + total_w > pl->tray_x - 8) cur_x = pl->tray_x - 8 - total_w;
    if (cur_x < px + 6) cur_x = px + 6;

    pl->start_btn = (de_box_t){ cur_x, by, start_w, bh };
    cur_x += start_w + gap;

    if (search_w > 0) {
        pl->search_btn = (de_box_t){ cur_x, by, search_w, bh };
        cur_x += search_w + gap;
    }

    for (int i = 0; i < g_de.panel_pin_count && pl->pin_count < 24; i++) {
        if (!g_de.panel_pins[i].used) continue;
        if (cur_x + pin_w > pl->tray_x - 8) break;
        pl->pin_rects[pl->pin_count] = (de_box_t){ cur_x, by, pin_w, bh };
        pl->pin_idxs[pl->pin_count] = i;
        pl->pin_count++;
        cur_x += pin_w + gap;
    }

    pl->sep_x = cur_x + 2;
    cur_x += 7;

    for (int k = 0; k < DE_WIN_COUNT && pl->win_count < 24; k++) {
        if (!g_de.wins[k].open) continue;
        if (cur_x + 36 > pl->tray_x - 4) break;
        int w_actual = (cur_x + win_w > pl->tray_x - 4) ? (pl->tray_x - 4 - cur_x) : win_w;
        int c0 = g_de.layout.tb_show_labels && w_actual >= 64 ? (cur_x + w_actual - 18) : (cur_x + w_actual + 1);
        pl->win_btns[pl->win_count].is_ext = false;
        pl->win_btns[pl->win_count].de_idx = k;
        pl->win_btns[pl->win_count].ext_win = NULL;
        pl->win_btns[pl->win_count].rect = (de_box_t){ cur_x, by, w_actual, bh };
        pl->win_btns[pl->win_count].close_x0 = c0;
        pl->win_btns[pl->win_count].close_x1 = cur_x + w_actual;
        pl->win_count++;
        cur_x += w_actual + gap;
    }
    for (wm_window_t *ew = wm_head; ew && pl->win_count < 24; ew = ew->next) {
        if (!de_ext_win_visible(ew)) continue;
        if (cur_x + 36 > pl->tray_x - 4) break;
        int w_actual = (cur_x + win_w > pl->tray_x - 4) ? (pl->tray_x - 4 - cur_x) : win_w;
        int c0 = g_de.layout.tb_show_labels && w_actual >= 64 ? (cur_x + w_actual - 18) : (cur_x + w_actual + 1);
        pl->win_btns[pl->win_count].is_ext = true;
        pl->win_btns[pl->win_count].de_idx = -1;
        pl->win_btns[pl->win_count].ext_win = ew;
        pl->win_btns[pl->win_count].rect = (de_box_t){ cur_x, by, w_actual, bh };
        pl->win_btns[pl->win_count].close_x0 = c0;
        pl->win_btns[pl->win_count].close_x1 = cur_x + w_actual;
        pl->win_count++;
        cur_x += w_actual + gap;
    }
}

static void draw_panel_indicator(const de_box_t *r, uint32_t col, int cx0, int cy0, int cx1, int cy1) {
    int iw = g_de.layout.tb_indicator_w;
    int ih = g_de.layout.tb_indicator_h;
    if (iw <= 0) iw = r->w - 12;
    if (iw > r->w - 6) iw = r->w - 6;
    if (ih < 1) ih = 2;
    if (ih > 5) ih = 5;
    int ix = r->x + (r->w - iw) / 2;
    int iy = (g_de.layout.tb_indicator_pos == DE_EDGE_TOP) ? (r->y + 1) : (r->y + r->h - ih - 1);
    de_draw_rect_clip(ix, iy, iw, ih, col, cx0, cy0, cx1, cy1);
}

void de_draw_panel(int cx0, int cy0, int cx1, int cy1) {
    de_panel_layout_t pl;
    de_compute_panel_layout(&pl);
    int px = pl.panel.x, py = pl.panel.y, pw = pl.panel.w, ph = pl.panel.h;
    if (cy1 <= py || cy0 >= py + ph || cx1 <= px || cx0 >= px + pw) return;

    int trad = g_de.layout.tb_radius;
    if (g_de.layout.tb_floating) {
        de_draw_shadow_clip(px, py, pw, ph, cx0, cy0, cx1, cy1);
        de_draw_box_radius_clip(px, py, pw, ph, trad, T_COL(panel_bg), T_COL(panel_border), cx0, cy0, cx1, cy1);
    } else {
        de_draw_rect_clip(px, py, pw, ph, T_COL(panel_bg), cx0, cy0, cx1, cy1);
        int brd_y = (g_de.layout.tb_edge == DE_EDGE_TOP) ? (py + ph - 1) : py;
        de_draw_rect_clip(px, brd_y, pw, 1, T_COL(panel_border), cx0, cy0, cx1, cy1);
    }

    /* Start Button */
    de_draw_box_radius_clip(pl.start_btn.x, pl.start_btn.y, pl.start_btn.w, pl.start_btn.h, trad,
                            g_de.start_open ? T_COL(accent) : T_COL(btn_idle),
                            g_de.start_open ? T_COL(accent_hi) : T_COL(panel_border), cx0, cy0, cx1, cy1);
    int ico_sz = (pl.start_btn.h >= 24) ? 18 : 16;
    if (g_de.layout.tb_start_text) {
        de_draw_icon_sized_clip(pl.start_btn.x + 6, pl.start_btn.y + (pl.start_btn.h - ico_sz) / 2,
                                ico_sz, DE_ICON_APP, "/system/icons/start_logo.ico", cx0, cy0, cx1, cy1);
        de_draw_text_maxw_clip(pl.start_btn.x + 28, pl.start_btn.y + (pl.start_btn.h - 16) / 2,
                               pl.start_btn.w - 32, TR("ui.start", "Start"), 0xFFFFFFFFu, 1, cx0, cy0, cx1, cy1);
    } else {
        de_draw_icon_sized_clip(pl.start_btn.x + (pl.start_btn.w - ico_sz) / 2,
                                pl.start_btn.y + (pl.start_btn.h - ico_sz) / 2,
                                ico_sz, DE_ICON_APP, "/system/icons/start_logo.ico", cx0, cy0, cx1, cy1);
    }

    /* Taskbar Search Pill / Button */
    if (pl.search_btn.w > 0) {
        de_draw_box_radius_clip(pl.search_btn.x, pl.search_btn.y, pl.search_btn.w, pl.search_btn.h, trad,
                                T_COL(search_bg), T_COL(panel_border), cx0, cy0, cx1, cy1);
        if (pl.search_btn.w >= 72) {
            de_draw_text_maxw_clip(pl.search_btn.x + 10, pl.search_btn.y + (pl.search_btn.h - 16) / 2,
                                   pl.search_btn.w - 16, TR("ui.search_btn", "Search"),
                                   T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        } else {
            de_draw_text_aligned_wrapped_clip(pl.search_btn.x, pl.search_btn.y + (pl.search_btn.h - 16) / 2,
                                              pl.search_btn.w, "?", T_COL(accent_hi), 0u, false, DE_ALIGN_CENTER, 1, 16,
                                              cx0, cy0, cx1, cy1);
        }
    }

    /* Pinned Quick Launch Badges */
    for (int i = 0; i < pl.pin_count; i++) {
        int idx = pl.pin_idxs[i];
        const de_box_t *r = &pl.pin_rects[i];
        de_draw_box_radius_clip(r->x, r->y, r->w, r->h, trad, T_COL(btn_idle), T_COL(panel_border), cx0, cy0, cx1, cy1);
        de_draw_icon_target_clip(r->x + (r->w - 18) / 2, r->y + (r->h - 18) / 2, 18,
                                 DE_S(g_de.panel_pins[idx].cmd), false,
                                 g_de.panel_pins[idx].icon_kind, DE_S(g_de.panel_pins[idx].icon_path),
                                 cx0, cy0, cx1, cy1);
    }

    if (pl.win_count > 0) {
        de_draw_rect_clip(pl.sep_x, py + 7, 1, ph - 14, T_COL(panel_border), cx0, cy0, cx1, cy1);
    }

    /* Open Windows (DE + External Clients) */
    wm_window_t *fw_ext = wm_get_focused();
    for (int i = 0; i < pl.win_count; i++) {
        const de_box_t *r = &pl.win_btns[i].rect;
        bool act = false, is_min = false;
        const char *ttl = "App";
        const char *ico_t = "";
        uint8_t ik = DE_ICON_APP;

        if (!pl.win_btns[i].is_ext) {
            int k = pl.win_btns[i].de_idx;
            is_min = g_de.wins[k].minimized;
            act = (!is_min && g_de.de_top_focus && g_de.active_de_win == k);
            ttl = de_win_short_name(k);
            ik = (k == DE_WIN_FILES) ? DE_ICON_FILES :
                 (k == DE_WIN_TERM) ? DE_ICON_TERM :
                 (k == DE_WIN_SETTINGS) ? DE_ICON_SETTINGS :
                 (k == DE_WIN_MON) ? DE_ICON_MONITOR :
                 (k == DE_WIN_EDITOR) ? DE_ICON_EDITOR : DE_ICON_IMAGE;
        } else {
            wm_window_t *ew = pl.win_btns[i].ext_win;
            is_min = ew->minimized;
            act = (!g_de.de_top_focus && !is_min && ew == fw_ext);
            ttl = ew->title ? ew->title : "App";
            ico_t = ttl;
            ik = de_classify_icon(ttl, false);
        }

        de_draw_box_radius_clip(r->x, r->y, r->w, r->h, trad,
                                act ? T_COL(panel_highlight) : T_COL(btn_idle),
                                act ? T_COL(accent) : T_COL(panel_border), cx0, cy0, cx1, cy1);
        draw_panel_indicator(r, act ? (pl.win_btns[i].is_ext ? T_COL(green) : T_COL(accent_hi)) : T_COL(text_muted),
                             cx0, cy0, cx1, cy1);

        if (g_de.layout.tb_show_labels && r->w >= 64) {
            de_draw_icon_target_clip(r->x + 6, r->y + (r->h - 16) / 2, 16, ico_t, false, ik, NULL, cx0, cy0, cx1, cy1);
            de_draw_text_maxw_clip(r->x + 25, r->y + (r->h - 16) / 2, r->w - 45, ttl,
                                   is_min ? T_COL(text_muted) : T_COL(text), 1, cx0, cy0, cx1, cy1);
            de_draw_text_clip(r->x + r->w - 15, r->y + (r->h - 16) / 2, "x", T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        } else {
            de_draw_icon_target_clip(r->x + (r->w - 18) / 2, r->y + (r->h - 18) / 2, 18,
                                     ico_t, false, ik, NULL, cx0, cy0, cx1, cy1);
        }
    }

    /* System Tray Pills */
    if (pl.fps_btn.w > 0) {
        char fstr[20];
        if (g_de.fps_value >= 10000u) snprintf(fstr, sizeof(fstr), "%ukFPS", (unsigned)(g_de.fps_value / 1000u));
        else snprintf(fstr, sizeof(fstr), "%uFPS", (unsigned)g_de.fps_value);
        de_draw_box_radius_clip(pl.fps_btn.x, pl.fps_btn.y, pl.fps_btn.w, pl.fps_btn.h, trad,
                                T_COL(btn_idle), T_COL(panel_border), cx0, cy0, cx1, cy1);
        de_draw_text_aligned_wrapped_clip(pl.fps_btn.x + 2, pl.fps_btn.y + (pl.fps_btn.h - 16) / 2,
                                          pl.fps_btn.w - 4, fstr,
                                          (g_de.fps_value >= 60u || g_de.fps_value == 0u) ? T_COL(green) : T_COL(amber),
                                          0u, false, DE_ALIGN_CENTER, 1, 16, cx0, cy0, cx1, cy1);
    }
    if (pl.vol_btn.w > 0) {
        char vstr[12];
        if (g_de.cfg.muted || g_de.cfg.master_vol == 0) de_strlcpy(vstr, "Mute", sizeof(vstr));
        else snprintf(vstr, sizeof(vstr), "V%d", g_de.cfg.master_vol);
        de_draw_box_radius_clip(pl.vol_btn.x, pl.vol_btn.y, pl.vol_btn.w, pl.vol_btn.h, trad,
                                g_de.quick_open ? T_COL(accent) : T_COL(btn_idle), T_COL(panel_border), cx0, cy0, cx1, cy1);
        de_draw_text_aligned_wrapped_clip(pl.vol_btn.x + 2, pl.vol_btn.y + (pl.vol_btn.h - 16) / 2,
                                          pl.vol_btn.w - 4, vstr, T_COL(text), 0u, false, DE_ALIGN_CENTER, 1, 16,
                                          cx0, cy0, cx1, cy1);
    }
    if (pl.lang_btn.w > 0) {
        de_draw_box_radius_clip(pl.lang_btn.x, pl.lang_btn.y, pl.lang_btn.w, pl.lang_btn.h, trad,
                                T_COL(btn_idle), T_COL(panel_border), cx0, cy0, cx1, cy1);
        de_draw_text_aligned_wrapped_clip(pl.lang_btn.x + 2, pl.lang_btn.y + (pl.lang_btn.h - 16) / 2,
                                          pl.lang_btn.w - 4, g_de.lang_str, T_COL(accent_hi), 0u, false, DE_ALIGN_CENTER, 1, 16,
                                          cx0, cy0, cx1, cy1);
    }
    if (pl.notif_btn.w > 0) {
        char nstr[10];
        snprintf(nstr, sizeof(nstr), "N%d", g_de.notif_unread);
        de_draw_box_radius_clip(pl.notif_btn.x, pl.notif_btn.y, pl.notif_btn.w, pl.notif_btn.h, trad,
                                g_de.notif_open ? T_COL(accent) : T_COL(btn_idle),
                                g_de.notif_unread > 0 ? T_COL(amber) : T_COL(panel_border), cx0, cy0, cx1, cy1);
        de_draw_text_aligned_wrapped_clip(pl.notif_btn.x + 2, pl.notif_btn.y + (pl.notif_btn.h - 16) / 2,
                                          pl.notif_btn.w - 4, nstr,
                                          g_de.notif_unread > 0 ? T_COL(amber) : T_COL(text_dim),
                                          0u, false, DE_ALIGN_CENTER, 1, 16, cx0, cy0, cx1, cy1);
    }
    if (pl.clock_btn.w > 0) {
        de_draw_box_radius_clip(pl.clock_btn.x, pl.clock_btn.y, pl.clock_btn.w, pl.clock_btn.h, trad,
                                g_de.clock_flyout_open ? T_COL(btn_active) : T_COL(btn_idle),
                                T_COL(panel_border), cx0, cy0, cx1, cy1);
        if (pl.clock_btn.h >= 30 && g_de.date_str[0]) {
            de_draw_text_aligned_wrapped_clip(pl.clock_btn.x + 2, pl.clock_btn.y + 1, pl.clock_btn.w - 4,
                                              g_de.clock_str, T_COL(text), 0u, false, DE_ALIGN_CENTER, 1, 16,
                                              cx0, cy0, cx1, cy1);
            de_draw_text_aligned_wrapped_clip(pl.clock_btn.x + 2, pl.clock_btn.y + 16, pl.clock_btn.w - 4,
                                              g_de.date_str, T_COL(text_dim), 0u, false, DE_ALIGN_CENTER, 1, 16,
                                              cx0, cy0, cx1, cy1);
        } else {
            de_draw_text_aligned_wrapped_clip(pl.clock_btn.x + 2, pl.clock_btn.y + (pl.clock_btn.h - 16) / 2,
                                              pl.clock_btn.w - 4, g_de.clock_str, T_COL(text), 0u, false, DE_ALIGN_CENTER, 1, 16,
                                              cx0, cy0, cx1, cy1);
        }
    }
    if (pl.show_desk_btn.w > 0) {
        bool hov = pt_in_box(&pl.show_desk_btn, g_de.virt_mx, g_de.virt_my);
        de_draw_rect_clip(pl.show_desk_btn.x - 2, py + 4, 1, ph - 8, T_COL(panel_border), cx0, cy0, cx1, cy1);
        de_draw_rect_clip(pl.show_desk_btn.x, pl.show_desk_btn.y, pl.show_desk_btn.w, pl.show_desk_btn.h,
                          (hov || g_de.all_minimized) ? T_COL(accent) : T_COL(btn_idle), cx0, cy0, cx1, cy1);
    }
}

bool de_handle_panel_click(int mx, int my, bool left_pressed, bool right_pressed) {
    de_panel_layout_t pl;
    de_compute_panel_layout(&pl);
    if (!pt_in_box(&pl.panel, mx, my)) return false;
    if (!left_pressed && !right_pressed) return true;

    int ctx_y = (g_de.layout.tb_edge == DE_EDGE_TOP) ? (pl.panel.y + pl.panel.h + 2) : (my - 116);

    if (left_pressed && pt_in_box(&pl.start_btn, mx, my)) {
        g_de.notif_open = false; g_de.quick_open = false; g_de.clock_flyout_open = false;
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
        return true;
    }

    if (left_pressed && pt_in_box(&pl.search_btn, mx, my)) {
        de_edit_clear(&g_de.start_search, &g_de.start_search_len, &g_de.start_search_cap);
        g_de.start_open = true;
        g_de.start_power_open = false;
        g_de.start_hover = -1;
        g_de.start_scroll = 0;
        g_de.start_anim = 1.0f;
        g_de.start_search_focus = true;
        de_catalog_scan_apps(false);
        de_gfx_invalidate_all();
        return true;
    }

    for (int i = 0; i < pl.pin_count; i++) {
        if (pt_in_box(&pl.pin_rects[i], mx, my)) {
            int idx = pl.pin_idxs[i];
            if (left_pressed) de_launch_target(g_de.panel_pins[idx].cmd, NULL);
            else if (right_pressed) de_open_ctx_menu(DE_CTX_PAN_PIN, idx, NULL, g_de.panel_pins[idx].cmd,
                                                     g_de.panel_pins[idx].label, g_de.panel_pins[idx].icon_kind, mx, ctx_y);
            return true;
        }
    }

    for (int i = 0; i < pl.win_count; i++) {
        if (pt_in_box(&pl.win_btns[i].rect, mx, my)) {
            if (!pl.win_btns[i].is_ext) {
                int k = pl.win_btns[i].de_idx;
                if (right_pressed) {
                    char cmd[48];
                    snprintf(cmd, sizeof(cmd), "builtin:%s",
                             (k == DE_WIN_FILES) ? "files" : (k == DE_WIN_TERM) ? "terminal"
                             : (k == DE_WIN_SETTINGS) ? "settings" : (k == DE_WIN_MON) ? "monitor"
                             : (k == DE_WIN_EDITOR) ? "editor" : "viewer");
                    de_open_ctx_menu(DE_CTX_PAN_DE, k, NULL, cmd, de_win_short_name(k), DE_ICON_APP, mx, ctx_y);
                } else if (mx >= pl.win_btns[i].close_x0) {
                    de_close_de_win(k);
                } else if (g_de.wins[k].minimized || !g_de.de_top_focus || g_de.active_de_win != k) {
                    de_focus_de_win(k);
                } else {
                    g_de.wins[k].minimized = true;
                    de_gfx_invalidate_all();
                }
            } else {
                wm_window_t *ew = pl.win_btns[i].ext_win;
                if (right_pressed) {
                    de_open_ctx_menu(DE_CTX_PAN_EXT, 0, ew, "", ew->title ? ew->title : "App", DE_ICON_GAME, mx, ctx_y);
                } else if (mx >= pl.win_btns[i].close_x0) {
                    de_close_ext_win(ew); de_gfx_invalidate_all();
                } else if (ew->minimized || g_de.de_top_focus || ew != wm_get_focused()) {
                    de_focus_ext_win(ew);
                } else {
                    wm_minimize(ew); de_gfx_invalidate_all();
                }
            }
            return true;
        }
    }

    if (pt_in_box(&pl.fps_btn, mx, my)) {
        if (left_pressed) de_open_de_win(DE_WIN_MON, NULL);
        return true;
    }
    if (pt_in_box(&pl.vol_btn, mx, my)) {
        g_de.quick_open = !g_de.quick_open;
        g_de.notif_open = false; g_de.clock_flyout_open = false; de_start_close();
        de_gfx_invalidate_all();
        return true;
    }
    if (pt_in_box(&pl.lang_btn, mx, my)) {
        if (right_pressed) dynamic_keymap_cycle_prev();
        else dynamic_keymap_cycle_next();
        de_gfx_invalidate_all();
        return true;
    }
    if (pt_in_box(&pl.notif_btn, mx, my)) {
        g_de.notif_open = !g_de.notif_open;
        if (g_de.notif_open) g_de.notif_unread = 0;
        g_de.quick_open = false; g_de.clock_flyout_open = false; de_start_close();
        de_gfx_invalidate_all();
        return true;
    }
    if (pt_in_box(&pl.clock_btn, mx, my)) {
        g_de.clock_flyout_open = !g_de.clock_flyout_open;
        g_de.notif_open = false; g_de.quick_open = false; de_start_close();
        de_gfx_invalidate_all();
        return true;
    }
    if (left_pressed && pt_in_box(&pl.show_desk_btn, mx, my)) {
        de_show_desktop_toggle();
        return true;
    }

    if (right_pressed) {
        de_open_ctx_menu(DE_CTX_TASKBAR, 0, NULL, "", "", 0, mx, ctx_y);
    }
    return true;
}

/* ============================================================================
 * Context Menu, Quick Settings/Notification/Clock Flyouts, Modals, Lock Screen
 * ============================================================================ */

void de_open_ctx_menu(int kind, int idx, wm_window_t *ext, const char *cmd,
                       const char *lbl, uint8_t icon, int mx, int my) {
    g_de.ctx.open = true;
    g_de.ctx.tab_kind = kind;
    g_de.ctx.target_idx = idx;
    g_de.ctx.target_ext = ext;
    (void)de_set_str(&g_de.ctx.target_cmd, cmd ? cmd : "");
    (void)de_set_str(&g_de.ctx.target_label, lbl ? lbl : "");
    g_de.ctx.target_icon = icon;
    g_de.ctx.hover_idx = -1;

    int c = 0;
    if (kind == DE_CTX_DESKTOP) {
        (void)de_set_str(&g_de.ctx.labels[c++], TR("ctx.open_term", "Open Terminal"));
        (void)de_set_str(&g_de.ctx.labels[c++], TR("ctx.open_files", "Open Files"));
        (void)de_set_str(&g_de.ctx.labels[c++], TR("ctx.settings", "System Settings"));
        (void)de_set_str(&g_de.ctx.labels[c++], TR("ctx.refresh_desk", "Refresh Desktop"));
    } else if (kind == DE_CTX_DESK_PIN || kind == DE_CTX_PAN_PIN || kind == DE_CTX_START_APP) {
        bool od = de_pin_exists(g_de.desk_pins, g_de.desk_pin_count, cmd);
        bool op = de_pin_exists(g_de.panel_pins, g_de.panel_pin_count, cmd);
        bool os = de_pin_exists(g_de.start_pins, g_de.start_pin_count, cmd);
        (void)de_set_str(&g_de.ctx.labels[c++], TR("ctx.launch", "Launch"));
        (void)de_set_str(&g_de.ctx.labels[c++], os ? TR("ctx.unpin_start", "Unpin from Start") : TR("ctx.pin_start", "Pin to Start"));
        (void)de_set_str(&g_de.ctx.labels[c++], od ? TR("ctx.unpin_desk", "Remove from Desktop") : TR("ctx.pin_desk", "Pin to Desktop"));
        (void)de_set_str(&g_de.ctx.labels[c++], op ? TR("ctx.unpin_panel", "Unpin from Taskbar") : TR("ctx.pin_panel", "Pin to Taskbar"));
        (void)de_set_str(&g_de.ctx.labels[c++], TR("ctx.open_loc", "Open File Location"));
        (void)de_set_str(&g_de.ctx.labels[c++], TR("ctx.props", "Properties"));
    } else if (kind == DE_CTX_FS_ITEM) {
        (void)de_set_str(&g_de.ctx.labels[c++], TR("ctx.open_run", "Open / Run"));
        (void)de_set_str(&g_de.ctx.labels[c++], TR("dlg.open_with", "Open with..."));
        (void)de_set_str(&g_de.ctx.labels[c++], TR("ctx.rename", "Rename"));
        (void)de_set_str(&g_de.ctx.labels[c++], TR("ctx.pin_desk", "Pin to Desktop"));
        (void)de_set_str(&g_de.ctx.labels[c++], TR("ctx.pin_panel", "Pin to Taskbar"));
        (void)de_set_str(&g_de.ctx.labels[c++], TR("ctx.props", "Properties"));
        (void)de_set_str(&g_de.ctx.labels[c++], TR("ctx.delete", "Delete"));
    } else if (kind == DE_CTX_TASKBAR) {
        (void)de_set_str(&g_de.ctx.labels[c++], TR("win.monitor", "System Monitor"));
        (void)de_set_str(&g_de.ctx.labels[c++], TR("ctx.panel_set", "Taskbar Settings"));
        (void)de_set_str(&g_de.ctx.labels[c++], TR("ctx.min_all", "Minimize All"));
        (void)de_set_str(&g_de.ctx.labels[c++], TR("dlg.cancel", "Cancel"));
    } else {
        (void)de_set_str(&g_de.ctx.labels[c++], TR("ctx.restore_min", "Restore / Minimize"));
        (void)de_set_str(&g_de.ctx.labels[c++], TR("ctx.pin_desk", "Pin to Desktop"));
        (void)de_set_str(&g_de.ctx.labels[c++], TR("ctx.pin_panel", "Pin to Taskbar"));
        (void)de_set_str(&g_de.ctx.labels[c++], TR("ctx.close_win", "Close Window"));
    }
    int cw = (g_de.layout.ctx_w >= 140) ? g_de.layout.ctx_w : 194;
    int rh = (g_de.layout.ctx_row_h >= 18) ? g_de.layout.ctx_row_h : 24;
    g_de.ctx.item_count = c;
    g_de.ctx.w = cw;
    g_de.ctx.h = 8 + c * rh;
    g_de.ctx.x = mx;
    g_de.ctx.y = my;
    if (g_de.ctx.x + g_de.ctx.w > g_de.fb_w - 4) g_de.ctx.x = g_de.fb_w - g_de.ctx.w - 4;
    if (g_de.ctx.y + g_de.ctx.h > g_de.fb_h - 4) g_de.ctx.y = g_de.fb_h - g_de.ctx.h - 4;
    if (g_de.ctx.x < 4) g_de.ctx.x = 4;
    if (g_de.ctx.y < 4) g_de.ctx.y = 4;
    de_gfx_invalidate_all();
}

void de_draw_context_menu(int cx0, int cy0, int cx1, int cy1) {
    if (!g_de.ctx.open) return;
    int mx = g_de.ctx.x, my = g_de.ctx.y, mw = g_de.ctx.w, mh = g_de.ctx.h;
    int rh = (g_de.layout.ctx_row_h >= 18) ? g_de.layout.ctx_row_h : 24;
    de_draw_shadow_clip(mx, my, mw, mh, cx0, cy0, cx1, cy1);
    de_draw_box_radius_clip(mx, my, mw, mh, g_de.layout.flyout_radius, T_COL(win_bg), T_COL(accent), cx0, cy0, cx1, cy1);
    for (int i = 0; i < g_de.ctx.item_count; i++) {
        int iy = my + 4 + i * rh;
        if (i == g_de.ctx.hover_idx) {
            de_draw_rect_clip(mx + 4, iy, mw - 8, rh - 2, T_COL(accent), cx0, cy0, cx1, cy1);
        }
        de_draw_text_maxw_clip(mx + 10, iy + (rh - 16) / 2, mw - 20, DE_S(g_de.ctx.labels[i]), T_COL(text), 1, cx0, cy0, cx1, cy1);
    }
}

bool de_handle_ctx_menu_click(int mx, int my, bool left_pressed) {
    if (!g_de.ctx.open) return false;
    int rh = (g_de.layout.ctx_row_h >= 18) ? g_de.layout.ctx_row_h : 24;
    int rx = mx - g_de.ctx.x, ry = my - g_de.ctx.y;
    if (rx < 0 || ry < 0 || rx >= g_de.ctx.w || ry >= g_de.ctx.h) {
        if (left_pressed) { g_de.ctx.open = false; de_gfx_invalidate_all(); }
        return false;
    }
    int item = (ry - 4) / rh;
    if (item < 0 || item >= g_de.ctx.item_count) item = -1;
    if (item != g_de.ctx.hover_idx) {
        g_de.ctx.hover_idx = item;
        de_gfx_invalidate_rect(g_de.ctx.x, g_de.ctx.y, g_de.ctx.w, g_de.ctx.h);
    }
    if (!left_pressed || item < 0) return true;

    int kind = g_de.ctx.tab_kind;
    g_de.ctx.open = false;

    if (kind == DE_CTX_DESKTOP) {
        if (item == 0) de_open_de_win(DE_WIN_TERM, NULL);
        else if (item == 1) de_open_de_win(DE_WIN_FILES, NULL);
        else if (item == 2) de_open_de_win(DE_WIN_SETTINGS, NULL);
        else { de_fs_notify_mutated(); de_fs_open_dir_push(DE_S(g_de.fs_cwd), false); de_catalog_scan_apps(true); }
    } else if (kind == DE_CTX_DESK_PIN || kind == DE_CTX_PAN_PIN || kind == DE_CTX_START_APP) {
        const char *cmd = DE_S(g_de.ctx.target_cmd);
        if (item == 0) {
            de_start_close();
            de_launch_target(cmd, NULL);
        } else if (item == 1) {
            if (de_pin_exists(g_de.start_pins, g_de.start_pin_count, cmd)) de_pin_remove(2, cmd);
            else de_pin_add(2, cmd, DE_S(g_de.ctx.target_label), g_de.ctx.target_icon, "");
            de_cfg_save();
        } else if (item == 2) {
            if (de_pin_exists(g_de.desk_pins, g_de.desk_pin_count, cmd)) de_pin_remove(0, cmd);
            else de_pin_add(0, cmd, DE_S(g_de.ctx.target_label), g_de.ctx.target_icon, "");
            de_cfg_save();
        } else if (item == 3) {
            if (de_pin_exists(g_de.panel_pins, g_de.panel_pin_count, cmd)) de_pin_remove(1, cmd);
            else de_pin_add(1, cmd, DE_S(g_de.ctx.target_label), g_de.ctx.target_icon, "");
            de_cfg_save();
        } else if (item == 4) {
            if (cmd[0] == '/') {
                char *par = de_parent_path_alloc(cmd);
                if (par) {
                    de_start_close();
                    de_open_de_win(DE_WIN_FILES, par);
                    kfree(par);
                }
            }
        } else if (item == 5) {
            g_de.modal_kind = DE_MODAL_PROPS;
            (void)de_set_str(&g_de.modal_path, cmd);
            (void)de_set_str(&g_de.modal_title, DE_S(g_de.ctx.target_label));
        }
    } else if (kind == DE_CTX_FS_ITEM) {
        const char *fp = DE_S(g_de.ctx.target_cmd);
        if (item == 0) de_fs_activate_selected();
        else if (item == 1) de_show_open_with(fp);
        else if (item == 2) {
            g_de.fs_prompt_mode = 3;
            (void)de_edit_set(&g_de.fs_prompt_buf, &g_de.fs_prompt_len, &g_de.fs_prompt_cap, de_basename(fp));
        } else if (item == 3) {
            de_pin_add(0, fp, DE_S(g_de.ctx.target_label), g_de.ctx.target_icon, "");
            de_cfg_save();
        } else if (item == 4) {
            de_pin_add(1, fp, DE_S(g_de.ctx.target_label), g_de.ctx.target_icon, "");
            de_cfg_save();
        } else if (item == 5) {
            g_de.modal_kind = DE_MODAL_PROPS;
            (void)de_set_str(&g_de.modal_path, fp);
            (void)de_set_str(&g_de.modal_title, DE_S(g_de.ctx.target_label));
        } else if (item == 6) {
            de_show_confirm(DE_ACT_DEL_FILES, TR("dlg.delete_title", "Delete Item"), fp, fp);
        }
    } else if (kind == DE_CTX_TASKBAR) {
        if (item == 0) de_open_de_win(DE_WIN_MON, NULL);
        else if (item == 1) { g_de.set_tab = 0; de_open_de_win(DE_WIN_SETTINGS, NULL); }
        else if (item == 2) {
            for (int k = 0; k < DE_WIN_COUNT; k++) if (g_de.wins[k].open) g_de.wins[k].minimized = true;
            for (wm_window_t *ew = wm_head; ew; ew = ew->next) wm_minimize(ew);
        }
    } else {
        if (item == 0) {
            if (kind == DE_CTX_PAN_DE) de_focus_de_win(g_de.ctx.target_idx);
            else de_focus_ext_win(g_de.ctx.target_ext);
        } else if (item == 1 && g_de.ctx.target_cmd && g_de.ctx.target_cmd[0]) {
            de_pin_add(0, g_de.ctx.target_cmd, DE_S(g_de.ctx.target_label), g_de.ctx.target_icon, "");
            de_cfg_save();
        } else if (item == 2 && g_de.ctx.target_cmd && g_de.ctx.target_cmd[0]) {
            de_pin_add(1, g_de.ctx.target_cmd, DE_S(g_de.ctx.target_label), g_de.ctx.target_icon, "");
            de_cfg_save();
        } else if (item == 3) {
            if (kind == DE_CTX_PAN_DE) de_close_de_win(g_de.ctx.target_idx);
            else if (g_de.ctx.target_ext) de_close_ext_win(g_de.ctx.target_ext);
        }
    }
    de_gfx_invalidate_all();
    return true;
}

static de_box_t flyout_box_for(int kind) {
    int px = 0, py = 0, pw = 0, ph = 0;
    de_get_panel_rect(&px, &py, &pw, &ph);
    (void)pw;
    int fw = 272, fh = 200;
    if (kind == 0) {
        fw = (g_de.layout.quick_w >= 220) ? g_de.layout.quick_w : 272;
        fh = (g_de.layout.quick_h >= 160) ? g_de.layout.quick_h : 200;
    } else if (kind == 1) {
        fw = (g_de.layout.notif_w >= 220) ? g_de.layout.notif_w : 302;
        fh = (g_de.layout.notif_h >= 160) ? g_de.layout.notif_h : 260;
    } else {
        fw = (g_de.layout.clock_w >= 190) ? g_de.layout.clock_w : 242;
        fh = (g_de.layout.clock_h >= 130) ? g_de.layout.clock_h : 152;
    }
    int fx = px + pw - fw - 4;
    if (fx < 4) fx = 4;
    int fy = (g_de.layout.tb_edge == DE_EDGE_TOP) ? (py + ph + 8) : (py - fh - 8);
    if (fy < 4) fy = 4;
    if (fy + fh > g_de.fb_h - 4) fy = g_de.fb_h - fh - 4;
    return (de_box_t){ fx, fy, fw, fh };
}

void de_draw_flyouts_and_modals(int cx0, int cy0, int cx1, int cy1) {
    int frad = g_de.layout.flyout_radius;
    /* 1. Quick Settings Flyout */
    if (g_de.quick_open) {
        de_box_t fb = flyout_box_for(0);
        int fx = fb.x, fy = fb.y, fw = fb.w, fh = fb.h;
        de_draw_shadow_clip(fx, fy, fw, fh, cx0, cy0, cx1, cy1);
        de_draw_box_radius_clip(fx, fy, fw, fh, frad, T_COL(win_bg), T_COL(accent), cx0, cy0, cx1, cy1);
        de_draw_text_clip(fx + 12, fy + 10, TR("quick.title", "Quick Settings"), T_COL(text), 1, cx0, cy0, cx1, cy1);
        char vl[32]; snprintf(vl, sizeof(vl), "%s: %d%%", TR("quick.vol", "Volume"), g_de.cfg.master_vol);
        de_draw_text_clip(fx + 12, fy + 38, vl, T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        de_draw_box_radius_clip(fx + 12, fy + 58, 36, 24, frad, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
        de_draw_text_clip(fx + 24, fy + 62, "-", T_COL(text), 1, cx0, cy0, cx1, cy1);
        de_draw_box_radius_clip(fx + 54, fy + 58, 120, 24, frad, T_COL(term_bg), T_COL(win_border), cx0, cy0, cx1, cy1);
        de_draw_rect_clip(fx + 56, fy + 60, (116 * g_de.cfg.master_vol) / 100, 20, T_COL(accent), cx0, cy0, cx1, cy1);
        de_draw_box_radius_clip(fx + 180, fy + 58, 36, 24, frad, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
        de_draw_text_clip(fx + 194, fy + 62, "+", T_COL(text), 1, cx0, cy0, cx1, cy1);
        de_draw_box_radius_clip(fx + 222, fy + 58, 40, 24, frad, g_de.cfg.muted ? T_COL(red) : T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
        de_draw_text_clip(fx + 234, fy + 62, "M", T_COL(text), 1, cx0, cy0, cx1, cy1);

        de_draw_box_radius_clip(fx + 12, fy + 98, 120, 28, frad, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
        de_draw_text_clip(fx + 22, fy + 104, TR("quick.sound_test", "Sound Test"), T_COL(green), 1, cx0, cy0, cx1, cy1);
        de_draw_box_radius_clip(fx + 140, fy + 98, 120, 28, frad, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
        de_draw_text_clip(fx + 150, fy + 104, TR("quick.next_theme", "Next Theme"), T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);

        de_draw_box_radius_clip(fx + 12, fy + 136, 120, 28, frad, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
        de_draw_text_clip(fx + 22, fy + 142, TR("ui.settings", "Settings"), T_COL(text), 1, cx0, cy0, cx1, cy1);
        de_draw_box_radius_clip(fx + 140, fy + 136, 120, 28, frad, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
        de_draw_text_clip(fx + 150, fy + 142, TR("pwr.lock", "Lock"), T_COL(amber), 1, cx0, cy0, cx1, cy1);
    }

    /* 2. Notification Center Flyout */
    if (g_de.notif_open) {
        de_box_t fb = flyout_box_for(1);
        int fx = fb.x, fy = fb.y, fw = fb.w, fh = fb.h;
        de_draw_shadow_clip(fx, fy, fw, fh, cx0, cy0, cx1, cy1);
        de_draw_box_radius_clip(fx, fy, fw, fh, frad, T_COL(win_bg), T_COL(accent), cx0, cy0, cx1, cy1);
        de_draw_text_clip(fx + 12, fy + 10, TR("notif.center", "Notifications"), T_COL(text), 1, cx0, cy0, cx1, cy1);
        de_draw_box_radius_clip(fx + fw - 82, fy + 6, 74, 22, frad, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
        de_draw_text_clip(fx + fw - 66, fy + 9, TR("notif.clear", "Clear"), T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        if (g_de.notif_count == 0) {
            de_draw_text_clip(fx + 20, fy + 60, TR("notif.empty", "No notifications"), T_COL(text_muted), 1, cx0, cy0, cx1, cy1);
        }
        for (int i = 0; i < g_de.notif_count && i < 5; i++) {
            int ny = fy + 38 + i * 42;
            de_draw_box_radius_clip(fx + 8, ny, fw - 16, 38, frad, T_COL(list_alt), g_de.notifs[i].accent, cx0, cy0, cx1, cy1);
            de_draw_text_maxw_clip(fx + 14, ny + 3, fw - 30, DE_S(g_de.notifs[i].title), g_de.notifs[i].accent, 1, cx0, cy0, cx1, cy1);
            de_draw_text_maxw_clip(fx + 14, ny + 19, fw - 30, DE_S(g_de.notifs[i].msg), T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        }
    }

    /* 3. Clock & System Info Flyout */
    if (g_de.clock_flyout_open) {
        de_box_t fb = flyout_box_for(2);
        int fx = fb.x, fy = fb.y, fw = fb.w, fh = fb.h;
        de_draw_shadow_clip(fx, fy, fw, fh, cx0, cy0, cx1, cy1);
        de_draw_box_radius_clip(fx, fy, fw, fh, frad, T_COL(win_bg), T_COL(accent), cx0, cy0, cx1, cy1);
        de_draw_text_clip(fx + 16, fy + 14, g_de.clock_str, T_COL(accent_hi), 2, cx0, cy0, cx1, cy1);
        de_draw_text_clip(fx + 16, fy + 50, g_de.date_str, T_COL(text), 1, cx0, cy0, cx1, cy1);
        char ram[48];
        k_kmalloc_stats_t ks; kmalloc_get_stats(&ks);
        snprintf(ram, sizeof(ram), "Heap: %u/%u KiB", (unsigned)(ks.heap_used / 1024u), (unsigned)(ks.heap_total / 1024u));
        de_draw_text_clip(fx + 16, fy + 78, ram, T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        de_draw_box_radius_clip(fx + 16, fy + 108, fw - 32, 28, frad, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
        de_draw_text_clip(fx + 28, fy + 114, TR("clock.configure", "Date & Time Settings"), T_COL(text), 1, cx0, cy0, cx1, cy1);
    }

    /* 4. Transient Recent Notification Toast (3.5 seconds top-right or workarea corner) */
    if (g_de.notif_count > 0 && !g_de.notif_open) {
        uint32_t age = (uint32_t)(timer_millis() - g_de.notifs[0].timestamp_ms);
        if (age < 3500u) {
            int wx = 0, wy = 0, ww = g_de.fb_w, wh = g_de.fb_h;
            de_work_area(&wx, &wy, &ww, &wh);
            (void)wx; (void)ww; (void)wh;
            int tx = g_de.fb_w - 270, ty = wy + 12, tw = 256, th = 50;
            de_draw_shadow_clip(tx, ty, tw, th, cx0, cy0, cx1, cy1);
            de_draw_box_radius_clip(tx, ty, tw, th, frad, T_COL(panel_bg), g_de.notifs[0].accent, cx0, cy0, cx1, cy1);
            de_draw_text_maxw_clip(tx + 10, ty + 6, tw - 20, DE_S(g_de.notifs[0].title), g_de.notifs[0].accent, 1, cx0, cy0, cx1, cy1);
            de_draw_text_maxw_clip(tx + 10, ty + 25, tw - 20, DE_S(g_de.notifs[0].msg), T_COL(text), 1, cx0, cy0, cx1, cy1);
        }
    }

    /* 5. Center Modals: Confirm / Open With / Properties */
    if (g_de.modal_kind == DE_MODAL_CONFIRM) {
        int mw = 390, mh = 154, mx = (g_de.fb_w - mw) / 2, my = (g_de.fb_h - mh) / 2;
        de_draw_shadow_clip(mx, my, mw, mh, cx0, cy0, cx1, cy1);
        de_draw_round_rect_clip(mx, my, mw, mh, T_COL(win_bg), T_COL(red), cx0, cy0, cx1, cy1);
        de_draw_rect_clip(mx + 1, my + 1, mw - 2, 30, T_COL(win_hdr_act), cx0, cy0, cx1, cy1);
        de_draw_text_maxw_clip(mx + 12, my + 8, mw - 24, DE_S(g_de.modal_title), T_COL(text), 1, cx0, cy0, cx1, cy1);
        de_draw_text_maxw_clip(mx + 14, my + 48, mw - 28, DE_S(g_de.modal_msg), T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        de_draw_round_rect_clip(mx + mw - 190, my + mh - 40, 84, 28, T_COL(red), T_COL(red), cx0, cy0, cx1, cy1);
        de_draw_text_clip(mx + mw - 166, my + mh - 34, TR("dlg.yes", "Yes"), 0xFFFFFFFFu, 1, cx0, cy0, cx1, cy1);
        de_draw_round_rect_clip(mx + mw - 98, my + mh - 40, 84, 28, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
        de_draw_text_clip(mx + mw - 82, my + mh - 34, TR("dlg.cancel", "Cancel"), T_COL(text), 1, cx0, cy0, cx1, cy1);
    } else if (g_de.modal_kind == DE_MODAL_OPEN_WITH) {
        int mw = 400, mh = 320, mx = (g_de.fb_w - mw) / 2, my = (g_de.fb_h - mh) / 2;
        de_draw_shadow_clip(mx, my, mw, mh, cx0, cy0, cx1, cy1);
        de_draw_round_rect_clip(mx, my, mw, mh, T_COL(win_bg), T_COL(accent), cx0, cy0, cx1, cy1);
        de_draw_rect_clip(mx + 1, my + 1, mw - 2, 30, T_COL(win_hdr_act), cx0, cy0, cx1, cy1);
        de_draw_text_clip(mx + 12, my + 8, TR("dlg.open_with", "Open with..."), T_COL(text), 1, cx0, cy0, cx1, cy1);
        de_draw_text_maxw_clip(mx + 12, my + 38, mw - 24, DE_S(g_de.modal_path), T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);

        int vis = 7;
        for (int i = 0; i < vis; i++) {
            int idx = g_de.modal_scroll + i;
            if (idx >= g_de.app_count) break;
            int ry = my + 62 + i * 26;
            bool sel = (idx == g_de.modal_sel);
            if (sel) de_draw_round_rect_clip(mx + 10, ry, mw - 20, 24, T_COL(btn_active), T_COL(accent), cx0, cy0, cx1, cy1);
            de_draw_icon_target_clip(mx + 14, ry + 4, 16,
                                     DE_S(g_de.apps[idx].exec_cmd), false,
                                     g_de.apps[idx].icon_kind, DE_S(g_de.apps[idx].icon_path),
                                     cx0, cy0, cx1, cy1);
            de_draw_text_maxw_clip(mx + 36, ry + 4, mw - 60, DE_S(g_de.apps[idx].name), T_COL(text), 1, cx0, cy0, cx1, cy1);
        }

        de_draw_round_rect_clip(mx + 12, my + mh - 66, 18, 18,
                                g_de.modal_remember ? T_COL(accent) : T_COL(term_bg), T_COL(win_border), cx0, cy0, cx1, cy1);
        de_draw_text_clip(mx + 36, my + mh - 65, TR("dlg.remember_ext", "Remember for this file extension"), T_COL(text_dim), 1, cx0, cy0, cx1, cy1);

        de_draw_round_rect_clip(mx + mw - 186, my + mh - 38, 84, 28, T_COL(accent), T_COL(accent_hi), cx0, cy0, cx1, cy1);
        de_draw_text_clip(mx + mw - 166, my + mh - 32, TR("dlg.open", "Open"), 0xFFFFFFFFu, 1, cx0, cy0, cx1, cy1);
        de_draw_round_rect_clip(mx + mw - 94, my + mh - 38, 84, 28, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
        de_draw_text_clip(mx + mw - 78, my + mh - 32, TR("dlg.cancel", "Cancel"), T_COL(text), 1, cx0, cy0, cx1, cy1);
    } else if (g_de.modal_kind == DE_MODAL_PROPS) {
        int mw = 380, mh = 210, mx = (g_de.fb_w - mw) / 2, my = (g_de.fb_h - mh) / 2;
        de_draw_shadow_clip(mx, my, mw, mh, cx0, cy0, cx1, cy1);
        de_draw_round_rect_clip(mx, my, mw, mh, T_COL(win_bg), T_COL(accent), cx0, cy0, cx1, cy1);
        de_draw_rect_clip(mx + 1, my + 1, mw - 2, 30, T_COL(win_hdr_act), cx0, cy0, cx1, cy1);
        de_draw_text_maxw_clip(mx + 12, my + 8, mw - 24, TR("dlg.properties", "Object Properties"), T_COL(text), 1, cx0, cy0, cx1, cy1);

        struct ipo_inode st;
        bool has_st = g_de.modal_path && ipo_fs_stat(g_de.modal_path, &st);
        char line[96];
        de_draw_text_maxw_clip(mx + 14, my + 44, mw - 28, DE_S(g_de.modal_title), T_COL(text), 1, cx0, cy0, cx1, cy1);
        de_draw_text_maxw_clip(mx + 14, my + 66, mw - 28, DE_S(g_de.modal_path), T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);
        if (has_st) {
            snprintf(line, sizeof(line), "Type: %s | Size: %u bytes",
                     (st.mode & IPO_INODE_TYPE_DIR) ? "Directory" : "Regular File", (unsigned)st.size);
            de_draw_text_clip(mx + 14, my + 94, line, T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
            snprintf(line, sizeof(line), "Mode flags: 0x%X | Links: %u", (unsigned)st.mode, (unsigned)st.links_count);
            de_draw_text_clip(mx + 14, my + 116, line, T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        } else {
            de_draw_text_clip(mx + 14, my + 94, "Type: Built-in System Component", T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        }
        de_draw_round_rect_clip(mx + mw - 94, my + mh - 38, 80, 26, T_COL(accent), T_COL(accent_hi), cx0, cy0, cx1, cy1);
        de_draw_text_clip(mx + mw - 66, my + mh - 33, "OK", 0xFFFFFFFFu, 1, cx0, cy0, cx1, cy1);
    }
}

bool de_handle_flyouts_mouse(int mx, int my, bool left_pressed, int wheel) {
    (void)wheel;
    de_box_t pbox;
    de_get_panel_rect(&pbox.x, &pbox.y, &pbox.w, &pbox.h);
    if (g_de.quick_open) {
        de_box_t fb = flyout_box_for(0);
        int fx = fb.x, fy = fb.y, fw = fb.w;
        if (!pt_in_box(&fb, mx, my)) {
            if (left_pressed && !pt_in_box(&pbox, mx, my)) { g_de.quick_open = false; de_gfx_invalidate_all(); }
            return false;
        }
        if (left_pressed) {
            int rx = mx - fx, ry = my - fy;
            if (ry >= 58 && ry < 82) {
                if (rx >= 12 && rx < 48) { g_de.cfg.master_vol -= 10; if (g_de.cfg.master_vol < 0) g_de.cfg.master_vol = 0; }
                else if (rx >= 180 && rx < 216) { g_de.cfg.master_vol += 10; if (g_de.cfg.master_vol > 100) g_de.cfg.master_vol = 100; }
                else if (rx >= 222 && rx < 262) g_de.cfg.muted = !g_de.cfg.muted;
                uint8_t av = g_de.cfg.muted ? 0u : (uint8_t)((g_de.cfg.master_vol * 255) / 100);
                (void)ipo_audio_set_master_volume(av, av);
                de_cfg_save();
            } else if (ry >= 98 && ry < 126) {
                if (rx >= 12 && rx < 132) sound_beep(520u, 120u);
                else if (rx >= 140 && g_de.theme_count > 1) {
                    int nxt = 0;
                    for (int i = 0; i < g_de.theme_count; i++) {
                        if (de_strcasecmp(g_de.themes[i].name, g_de.cfg.theme_name) == 0) {
                            nxt = (i + 1) % g_de.theme_count; break;
                        }
                    }
                    de_theme_apply(g_de.themes[nxt].name);
                    de_cfg_save();
                }
            } else if (ry >= 136 && ry < 164) {
                g_de.quick_open = false;
                if (rx < 132) de_open_de_win(DE_WIN_SETTINGS, NULL);
                else de_lock_session();
            }
            de_gfx_invalidate_all();
        }
        (void)fw;
        return true;
    }

    if (g_de.notif_open) {
        de_box_t fb = flyout_box_for(1);
        int fx = fb.x, fy = fb.y, fw = fb.w;
        if (!pt_in_box(&fb, mx, my)) {
            if (left_pressed && !pt_in_box(&pbox, mx, my)) { g_de.notif_open = false; de_gfx_invalidate_all(); }
            return false;
        }
        if (left_pressed && my - fy < 30 && mx - fx >= fw - 82) {
            for (int i = 0; i < g_de.notif_count; i++) notif_free_fields(&g_de.notifs[i]);
            g_de.notif_count = 0;
            g_de.notif_unread = 0;
            de_gfx_invalidate_all();
        }
        return true;
    }

    if (g_de.clock_flyout_open) {
        de_box_t fb = flyout_box_for(2);
        int fy = fb.y;
        if (!pt_in_box(&fb, mx, my)) {
            if (left_pressed && !pt_in_box(&pbox, mx, my)) { g_de.clock_flyout_open = false; de_gfx_invalidate_all(); }
            return false;
        }
        if (left_pressed && my - fy >= 108 && my - fy < 136) {
            g_de.clock_flyout_open = false;
            g_de.set_tab = 4;
            de_open_de_win(DE_WIN_SETTINGS, NULL);
        }
        return true;
    }
    return false;
}

static void execute_confirmed_action(void) {
    int act = g_de.modal_action;
    char *target = de_strdup(DE_S(g_de.modal_path));
    g_de.modal_kind = DE_MODAL_NONE;
    g_de.modal_action = DE_ACT_NONE;

    if (act == DE_ACT_SHUTDOWN) {
        de_cfg_save();
        for (wm_window_t *w = wm_head; w; w = w->next) de_close_ext_win(w);
        g_de.pending_power = 1;
    } else if (act == DE_ACT_REBOOT) {
        de_cfg_save();
        for (wm_window_t *w = wm_head; w; w = w->next) de_close_ext_win(w);
        g_de.pending_power = 2;
    } else if (act == DE_ACT_LOGOUT) {
        de_logout_session();
    } else if (act == DE_ACT_DEL_FILES && target && target[0]) {
        (void)de_fs_delete_recursive(target);
        de_fs_open_dir_push(DE_S(g_de.fs_cwd), false);
        de_catalog_scan_apps(true);
    }
    if (target) kfree(target);
    de_gfx_invalidate_all();
}

bool de_handle_modal_mouse(int mx, int my, bool left_pressed, int wheel) {
    if (g_de.modal_kind == DE_MODAL_NONE) return false;

    if (g_de.modal_kind == DE_MODAL_OPEN_WITH && wheel != 0) {
        g_de.modal_scroll -= wheel * 2;
        if (g_de.modal_scroll < 0) g_de.modal_scroll = 0;
        de_gfx_invalidate_all();
        return true;
    }
    if (!left_pressed) return true;

    if (g_de.modal_kind == DE_MODAL_CONFIRM) {
        int mw = 390, mh = 154, x0 = (g_de.fb_w - mw) / 2, y0 = (g_de.fb_h - mh) / 2;
        int rx = mx - x0, ry = my - y0;
        if (ry >= mh - 40 && ry < mh - 12) {
            if (rx >= mw - 190 && rx < mw - 106) { execute_confirmed_action(); return true; }
            if (rx >= mw - 98 && rx < mw - 14) { g_de.modal_kind = DE_MODAL_NONE; de_gfx_invalidate_all(); return true; }
        }
    } else if (g_de.modal_kind == DE_MODAL_OPEN_WITH) {
        int mw = 400, mh = 320, x0 = (g_de.fb_w - mw) / 2, y0 = (g_de.fb_h - mh) / 2;
        int rx = mx - x0, ry = my - y0;
        if (ry >= 62 && ry < 244) {
            int idx = g_de.modal_scroll + (ry - 62) / 26;
            if (idx >= 0 && idx < g_de.app_count) g_de.modal_sel = idx;
            de_gfx_invalidate_all();
        } else if (ry >= mh - 68 && ry < mh - 44 && rx >= 10 && rx < 280) {
            g_de.modal_remember = !g_de.modal_remember;
            de_gfx_invalidate_all();
        } else if (ry >= mh - 38 && ry < mh - 10) {
            if (rx >= mw - 186 && rx < mw - 102 && g_de.modal_sel >= 0 && g_de.modal_sel < g_de.app_count) {
                const de_app_entry_t *ap = &g_de.apps[g_de.modal_sel];
                if (g_de.modal_remember) {
                    const char *dot = strrchr(de_basename(g_de.modal_path), '.');
                    if (dot && dot[0]) {
                        de_assoc_set(dot, ap->exec_cmd, ap->name);
                        de_cfg_save();
                    }
                }
                char *fp = de_strdup(DE_S(g_de.modal_path));
                g_de.modal_kind = DE_MODAL_NONE;
                de_launch_target(ap->exec_cmd, fp);
                if (fp) kfree(fp);
            } else if (rx >= mw - 94 && rx < mw - 10) {
                g_de.modal_kind = DE_MODAL_NONE;
            }
            de_gfx_invalidate_all();
        }
    } else if (g_de.modal_kind == DE_MODAL_PROPS) {
        int mw = 380, mh = 210, x0 = (g_de.fb_w - mw) / 2, y0 = (g_de.fb_h - mh) / 2;
        int rx = mx - x0, ry = my - y0;
        if (ry >= mh - 38 && ry < mh - 12 && rx >= mw - 94 && rx < mw - 14) {
            g_de.modal_kind = DE_MODAL_NONE;
            de_gfx_invalidate_all();
        }
    }
    return true;
}

bool de_handle_modal_key(uint8_t make, bool shift, bool ctrl, const ipo_key_event_t *kev) {
    (void)shift; (void)ctrl; (void)kev;
    if (g_de.modal_kind == DE_MODAL_NONE) return false;
    if (make == 0x01u) { g_de.modal_kind = DE_MODAL_NONE; de_gfx_invalidate_all(); return true; }
    if (make == 0x1Cu) {
        if (g_de.modal_kind == DE_MODAL_CONFIRM) execute_confirmed_action();
        else if (g_de.modal_kind == DE_MODAL_PROPS) { g_de.modal_kind = DE_MODAL_NONE; de_gfx_invalidate_all(); }
        return true;
    }
    return true;
}

void de_draw_lock_screen(int cx0, int cy0, int cx1, int cy1) {
    de_draw_rect_clip(0, 0, g_de.fb_w, g_de.fb_h, T_COL(bg_top), cx0, cy0, cx1, cy1);
    int cx = g_de.fb_w / 2;
    int cy = g_de.fb_h / 2;

    de_draw_text_clip(cx - 64, cy - 130, g_de.clock_str, T_COL(text), 2, cx0, cy0, cx1, cy1);
    de_draw_text_clip(cx - 48, cy - 88, g_de.date_str, T_COL(text_dim), 1, cx0, cy0, cx1, cy1);

    de_draw_round_rect_clip(cx - 160, cy - 52, 320, 176, T_COL(win_bg), T_COL(accent), cx0, cy0, cx1, cy1);
    de_draw_round_rect_clip(cx - 24, cy - 36, 48, 48, g_de.cfg.user_avatar_col, T_COL(accent_hi), cx0, cy0, cx1, cy1);
    char ch[2] = { (g_de.cfg.user_name && g_de.cfg.user_name[0]) ? g_de.cfg.user_name[0] : 'U', '\0' };
    de_draw_text_clip(cx - 8, cy - 28, ch, 0xFFFFFFFFu, 2, cx0, cy0, cx1, cy1);
    de_draw_text_maxw_clip(cx - 100, cy + 20, 200, DE_S(g_de.cfg.user_name), T_COL(text), 1, cx0, cy0, cx1, cy1);

    if (g_de.cfg.lock_pin && g_de.cfg.lock_pin[0]) {
        de_draw_round_rect_clip(cx - 110, cy + 44, 220, 28, T_COL(term_bg),
                                g_de.lock_bad_pin ? T_COL(red) : T_COL(accent_hi), cx0, cy0, cx1, cy1);
        char stars[28];
        int k = 0;
        for (; k < g_de.lock_input_len && k < 20; k++) stars[k] = '*';
        stars[k] = '_'; stars[k + 1] = '\0';
        de_draw_text_clip(cx - 100, cy + 50, stars, T_COL(text), 1, cx0, cy0, cx1, cy1);
    } else {
        de_draw_text_clip(cx - 100, cy + 50, TR("lock.locked", "Session locked"), T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
    }

    de_draw_round_rect_clip(cx - 60, cy + 82, 120, 30, T_COL(accent), T_COL(accent_hi), cx0, cy0, cx1, cy1);
    de_draw_text_clip(cx - 32, cy + 89, TR("lock.unlock", "Unlock"), 0xFFFFFFFFu, 1, cx0, cy0, cx1, cy1);
}
