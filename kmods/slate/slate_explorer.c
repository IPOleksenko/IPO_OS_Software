#include "slate_common.h"

extern void de_classify_file_magic(const char *full_path, bool is_dir, uint32_t file_size,
                                   uint8_t *out_ftype, char *out_lbl, size_t lbl_cap, uint8_t *out_icon);

/* ============================================================================
 * Fast FNV-1a Hash & Directory Snapshot Cache
 * ============================================================================ */

static uint64_t fnv1a_hash(const char *s, int len) {
    uint64_t h = 14695981039346656037ULL;
    for (int i = 0; i < len; i++) {
        h ^= (uint8_t)s[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static bool fs_ensure_cap(int need) {
    if (need <= g_de.fs_cap) return true;
    int new_cap = (g_de.fs_cap > 0) ? (g_de.fs_cap * 2) : 64;
    while (new_cap < need) new_cap *= 2;
    de_fs_entry_t *ne = (de_fs_entry_t *)krealloc(g_de.fs_entries, (size_t)new_cap * sizeof(de_fs_entry_t));
    if (!ne) return false;
    memset(ne + g_de.fs_cap, 0, (size_t)(new_cap - g_de.fs_cap) * sizeof(de_fs_entry_t));
    g_de.fs_entries = ne;
    g_de.fs_cap = new_cap;
    return true;
}

static void fs_clear_entries(void) {
    if (g_de.fs_entries) {
        for (int i = 0; i < g_de.fs_count; i++) {
            if (g_de.fs_entries[i].name) { kfree(g_de.fs_entries[i].name); g_de.fs_entries[i].name = NULL; }
            if (g_de.fs_entries[i].display_name) { kfree(g_de.fs_entries[i].display_name); g_de.fs_entries[i].display_name = NULL; }
            if (g_de.fs_entries[i].full_path) { kfree(g_de.fs_entries[i].full_path); g_de.fs_entries[i].full_path = NULL; }
        }
    }
    g_de.fs_count = 0;
}

static const char *fs_entry_label(const de_fs_entry_t *e) {
    if (!e) return "";
    return (e->display_name && e->display_name[0]) ? e->display_name : DE_S(e->name);
}

static bool fs_entry_matches_filter(const de_fs_entry_t *e) {
    if (g_de.fs_filter_len <= 0 || !g_de.fs_filter) return true;
    return de_strcasestr(DE_S(e->name), g_de.fs_filter) ||
           de_strcasestr(DE_S(e->display_name), g_de.fs_filter);
}
#define entry_matches_filter fs_entry_matches_filter

static void fs_sort_entries(void) {
    for (int i = 0; i < g_de.fs_count; i++) {
        for (int j = i + 1; j < g_de.fs_count; j++) {
            const de_fs_entry_t *a = &g_de.fs_entries[i];
            const de_fs_entry_t *b = &g_de.fs_entries[j];
            const char *la = fs_entry_label(a);
            const char *lb = fs_entry_label(b);
            bool swap = false;
            if (b->is_dir != a->is_dir) {
                if (b->is_dir) swap = true;
            } else if (g_de.cfg.explorer_sort == 1) {
                if (b->size > a->size || (b->size == a->size && de_strcasecmp(la, lb) > 0)) swap = true;
            } else if (g_de.cfg.explorer_sort == 2) {
                int c = de_strcasecmp(a->type_label, b->type_label);
                if (c > 0 || (c == 0 && de_strcasecmp(la, lb) > 0)) swap = true;
            } else {
                if (de_strcasecmp(la, lb) > 0) swap = true;
            }
            if (swap) {
                de_fs_entry_t tmp = g_de.fs_entries[i];
                g_de.fs_entries[i] = g_de.fs_entries[j];
                g_de.fs_entries[j] = tmp;
            }
        }
    }
}

static void fs_load_preview(const char *path) {
    de_edit_clear(&g_de.fs_preview, &g_de.fs_preview_len, &g_de.fs_preview_cap);
    (void)de_set_str(&g_de.fs_preview_path, "");
    if (!path || !path[0]) return;
    (void)de_set_str(&g_de.fs_preview_path, path);

    struct ipo_inode st;
    if (!ipo_fs_stat(path, &st)) return;
    if ((st.mode & IPO_INODE_TYPE_DIR) != 0) {
        char *msg = de_str_fmt("Directory\nPath: %s\n\nDouble-click to open.\nRight-click for Copy/Move/Rename.", path);
        if (msg) {
            (void)de_edit_set(&g_de.fs_preview, &g_de.fs_preview_len, &g_de.fs_preview_cap, msg);
            kfree(msg);
        }
        return;
    }

    uint8_t ftype = 0, ico = 0;
    char tlbl[24];
    de_classify_file_magic(path, false, (uint32_t)st.size, &ftype, tlbl, sizeof(tlbl), &ico);
    if (ftype != DE_FTYPE_TEXT && ftype != DE_FTYPE_THEME && ftype != DE_FTYPE_BINFMT) {
        char *msg = de_str_fmt("%s\nPath: %s\nSize: %u bytes\n\nDouble-click to open/run.\nRight-click -> Open With...",
                               tlbl, path, (unsigned)st.size);
        if (msg) {
            (void)de_edit_set(&g_de.fs_preview, &g_de.fs_preview_len, &g_de.fs_preview_cap, msg);
            kfree(msg);
        }
        return;
    }

    int fd = ipo_fs_open(path);
    if (fd < 0) return;
    uint32_t want = (uint32_t)st.size;
    if (want > 4095u) want = 4095u;
    if (want == 0u) {
        ipo_fs_close(fd);
        (void)de_edit_set(&g_de.fs_preview, &g_de.fs_preview_len, &g_de.fs_preview_cap, "(Empty file, 0 bytes)");
        return;
    }
    char *tmp = (char *)kmalloc(want + 1u);
    if (!tmp) { ipo_fs_close(fd); return; }
    int nr = ipo_fs_read(fd, tmp, want, 0u);
    ipo_fs_close(fd);
    if (nr <= 0) {
        kfree(tmp);
        (void)de_edit_set(&g_de.fs_preview, &g_de.fs_preview_len, &g_de.fs_preview_cap, "(Empty file, 0 bytes)");
        return;
    }
    for (int i = 0; i < nr; i++) if (tmp[i] == '\0') tmp[i] = ' ';
    tmp[nr] = '\0';
    (void)de_edit_set(&g_de.fs_preview, &g_de.fs_preview_len, &g_de.fs_preview_cap, tmp);
    kfree(tmp);
}

static void fs_populate_from_raw(const char *raw, int rlen) {
    fs_clear_entries();
    g_de.fs_dir_hash = fnv1a_hash(raw ? raw : "", rlen > 0 ? rlen : 0);
    g_de.fs_last_sync_ms = timer_millis();

    if (rlen > 0 && raw) {
        const char *p = raw;
        while (*p) {
            const char *eol = strchr(p, '\n');
            size_t el = eol ? (size_t)(eol - p) : strlen(p);
            if (el > 0u) {
                bool is_dir = (p[el - 1u] == '/');
                size_t nl = is_dir ? (el - 1u) : el;
                char *nm = de_strndup(p, nl);
                if (nm) {
                    if (strcmp(nm, ".") != 0 && strcmp(nm, "..") != 0 && fs_ensure_cap(g_de.fs_count + 1)) {
                        de_fs_entry_t *e = &g_de.fs_entries[g_de.fs_count++];
                        memset(e, 0, sizeof(*e));
                        e->name = nm;
                        e->full_path = de_join_path_alloc(DE_S(g_de.fs_cwd), nm);
                        e->is_dir = is_dir;
                        e->size = 0u;
                        struct ipo_inode st;
                        if (e->full_path && ipo_fs_stat(e->full_path, &st)) {
                            e->is_dir = ((st.mode & IPO_INODE_TYPE_DIR) != 0);
                            e->size = (uint32_t)st.size;
                        }
                        de_classify_file_magic(DE_S(e->full_path), e->is_dir, e->size,
                                               &e->ftype, e->type_label, sizeof(e->type_label), &e->icon_kind);
                        if (!e->is_dir && e->full_path) {
                            de_catalog_probe_binary_meta(e->full_path, e->type_label, e->ftype, &e->icon_kind);
                            const char *dn = de_app_display_name(e->full_path);
                            if (dn && dn[0]) e->display_name = de_strdup(dn);
                        }
                    } else {
                        kfree(nm);
                    }
                }
            }
            p = eol ? (eol + 1) : (p + strlen(p));
        }
    }
    fs_sort_entries();
    de_fs_refresh_storage_stats();
}

static void fs_hist_push(const char *path) {
    if (!path || !path[0]) return;
    while (g_de.fs_hist_len > g_de.fs_hist_pos + 1) {
        g_de.fs_hist_len--;
        if (g_de.fs_hist[g_de.fs_hist_len]) {
            kfree(g_de.fs_hist[g_de.fs_hist_len]);
            g_de.fs_hist[g_de.fs_hist_len] = NULL;
        }
    }
    if (g_de.fs_hist_len >= g_de.fs_hist_cap) {
        int ncap = (g_de.fs_hist_cap > 0) ? (g_de.fs_hist_cap * 2) : 16;
        char **nh = (char **)krealloc(g_de.fs_hist, (size_t)ncap * sizeof(char *));
        if (!nh) return;
        memset(nh + g_de.fs_hist_cap, 0, (size_t)(ncap - g_de.fs_hist_cap) * sizeof(char *));
        g_de.fs_hist = nh;
        g_de.fs_hist_cap = ncap;
    }
    g_de.fs_hist[g_de.fs_hist_len] = de_strdup(path);
    if (g_de.fs_hist[g_de.fs_hist_len]) {
        g_de.fs_hist_pos = g_de.fs_hist_len;
        g_de.fs_hist_len++;
    }
}

void de_fs_open_dir_push(const char *path, bool push_hist) {
    char *target = de_norm_path_alloc(path);
    if (!target) return;
    struct ipo_inode st;
    if (!ipo_fs_stat(target, &st) || (st.mode & IPO_INODE_TYPE_DIR) == 0) {
        if (strcmp(target, "/") != 0) {
            kfree(target);
            de_push_notif(TR("win.files", "Files"),
                          TR("fs.dir_not_found", "Directory not found in IPO_FS"), T_COL(amber));
            return;
        }
    }

    if (push_hist && g_de.fs_cwd && g_de.fs_cwd[0] && strcmp(target, g_de.fs_cwd) != 0) {
        if (g_de.fs_hist_len == 0) fs_hist_push(g_de.fs_cwd);
        fs_hist_push(target);
    } else if (g_de.fs_hist_len == 0) {
        fs_hist_push(target);
    }

    (void)de_set_str(&g_de.fs_cwd, target);
    kfree(target);
    (void)de_edit_set(&g_de.fs_addr_buf, &g_de.fs_addr_len, &g_de.fs_addr_cap, DE_S(g_de.fs_cwd));
    g_de.fs_addr_edit = false;
    (void)de_str_set_fmt(&g_de.wins[DE_WIN_FILES].title, "%s - %s", TR("win.files", "Files"), DE_S(g_de.fs_cwd));

    g_de.fs_scroll = 0;
    g_de.fs_sel = -1;

    int rlen = 0;
    char *raw = de_fs_list_dir_alloc(DE_S(g_de.fs_cwd), &rlen);
    fs_populate_from_raw(raw, rlen);
    if (raw) kfree(raw);

    if (g_de.fs_count > 0) de_fs_select(0);
    else de_fs_select(-1);
    de_gfx_invalidate_all();
}

void de_fs_open_dir(const char *path) {
    de_fs_open_dir_push(path, true);
}

void de_fs_tick_sync(void) {
    if (!g_de.wins[DE_WIN_FILES].open || g_de.wins[DE_WIN_FILES].minimized) return;
    uint32_t now = timer_millis();
    if ((uint32_t)(now - g_de.fs_last_sync_ms) < 350u) return;
    g_de.fs_last_sync_ms = now;

    int rlen = 0;
    char *raw = de_fs_list_dir_alloc(DE_S(g_de.fs_cwd), &rlen);
    if (!raw) return;
    uint64_t nh = fnv1a_hash(raw, rlen > 0 ? rlen : 0);
    if (nh != g_de.fs_dir_hash) {
        int prev_sel = g_de.fs_sel;
        fs_populate_from_raw(raw, rlen);
        if (prev_sel >= 0 && prev_sel < g_de.fs_count) de_fs_select(prev_sel);
        de_icon_cache_clear();
        de_catalog_scan_apps(true);
        de_gfx_invalidate_all();
    }
    kfree(raw);
}

void de_fs_select(int idx) {
    if (g_de.fs_count <= 0) {
        g_de.fs_sel = -1;
        de_edit_clear(&g_de.fs_preview, &g_de.fs_preview_len, &g_de.fs_preview_cap);
        return;
    }
    if (idx < 0) idx = 0;
    if (idx >= g_de.fs_count) idx = g_de.fs_count - 1;
    g_de.fs_sel = idx;
    fs_load_preview(DE_S(g_de.fs_entries[idx].full_path));
    de_gfx_invalidate_all();
}

void de_fs_activate_selected(void) {
    if (g_de.fs_sel < 0 || g_de.fs_sel >= g_de.fs_count) return;
    const de_fs_entry_t *e = &g_de.fs_entries[g_de.fs_sel];
    if (e->is_dir) {
        de_fs_open_dir_push(e->full_path, true);
        return;
    }
    if (e->ftype == DE_FTYPE_ELF32 || e->ftype == DE_FTYPE_ELF64 ||
        e->ftype == DE_FTYPE_BINFMT || e->ftype == DE_FTYPE_FLATEXE ||
        e->ftype == DE_FTYPE_DRV || e->ftype == DE_FTYPE_BUILTIN) {
        de_launch_target(e->full_path, NULL);
        return;
    }
    if (e->ftype == DE_FTYPE_THEME) {
        de_theme_apply(de_basename(e->full_path));
        de_editor_open(e->full_path);
        return;
    }
    const de_assoc_t *assoc = de_assoc_find(e->full_path);
    if (assoc) {
        de_recent_add(e->full_path, e->icon_kind);
        de_launch_target(assoc->runner, e->full_path);
        de_cfg_save();
        return;
    }
    /* Unknown file extension / binary without association -> prompt "Open With..." */
    de_show_open_with(e->full_path);
}

static void fs_clipboard_copy(bool cut) {
    for (int i = 0; i < g_de.clip_count; i++) {
        if (g_de.clip_paths[i]) { kfree(g_de.clip_paths[i]); g_de.clip_paths[i] = NULL; }
    }
    g_de.clip_count = 0;
    g_de.clip_cut = cut;

    for (int i = 0; i < g_de.fs_count; i++) {
        if (g_de.fs_entries[i].selected || (i == g_de.fs_sel && !g_de.fs_entries[i].is_dir)) {
            if (!g_de.fs_entries[i].selected && g_de.fs_sel != i) continue;
            if (g_de.fs_entries[i].is_dir && !cut) continue; /* keep simple file copy safe */
            if (g_de.clip_count >= g_de.clip_cap) {
                int ncap = g_de.clip_cap > 0 ? g_de.clip_cap * 2 : 16;
                char **nc = (char **)krealloc(g_de.clip_paths, (size_t)ncap * sizeof(char *));
                if (!nc) break;
                g_de.clip_paths = nc;
                g_de.clip_cap = ncap;
            }
            size_t len = strlen(g_de.fs_entries[i].full_path) + 1u;
            char *cp = (char *)kmalloc(len);
            if (cp) {
                memcpy(cp, g_de.fs_entries[i].full_path, len);
                g_de.clip_paths[g_de.clip_count++] = cp;
            }
        }
    }
    if (g_de.clip_count > 0) {
        de_push_notif(TR("fs.clipboard", "Clipboard"),
                      cut ? TR("fs.cut_msg", "Files cut (Ctrl+V to move)")
                          : TR("fs.copy_msg", "Files copied (Ctrl+V to paste)"), T_COL(accent));
    }
}

static void fs_clipboard_paste(void) {
    if (g_de.clip_count <= 0) return;
    int done = 0;
    for (int i = 0; i < g_de.clip_count; i++) {
        const char *src = g_de.clip_paths[i];
        if (!src || !src[0]) continue;
        char *dst = de_join_path_alloc(DE_S(g_de.fs_cwd), de_basename(src));
        if (!dst) continue;
        if (strcmp(src, dst) == 0 && !g_de.clip_cut) {
            char *alt = de_str_fmt("%s/copy_%s", DE_S(g_de.fs_cwd), de_basename(src));
            if (alt) { kfree(dst); dst = alt; }
        }
        bool ok = g_de.clip_cut ? de_fs_move_file(src, dst) : de_fs_copy_file(src, dst);
        kfree(dst);
        if (ok) done++;
    }
    if (g_de.clip_cut) {
        for (int i = 0; i < g_de.clip_count; i++) {
            if (g_de.clip_paths[i]) { kfree(g_de.clip_paths[i]); g_de.clip_paths[i] = NULL; }
        }
        g_de.clip_count = 0;
    }
    if (done > 0) {
        de_fs_open_dir_push(DE_S(g_de.fs_cwd), false);
        de_push_notif(TR("win.files", "Files"), TR("fs.paste_done", "Paste completed"), T_COL(green));
    }
}

/* ============================================================================
 * Explorer Drawing & Interaction (List / Icon Grid, Quick Access, Filter, D&D)
 * ============================================================================ */

static const char *const s_places_lbl[10] = {
    "Home", "Desktop", "Documents", "Downloads", "Pictures", "Apps", "System", "KMods", "Drivers", "Root /"
};
static const char *const s_places_dir[10] = {
    "/home/user", "/home/user/Desktop", "/home/user/Documents", "/home/user/Downloads",
    "/home/user/Pictures", "/applications", "/system", "/kmods", "/drivers", "/"
};

void de_fs_draw(const de_win_t *w, bool focused, int cx0, int cy0, int cx1, int cy1) {
    (void)focused;
    int th = de_eff_title_h();
    int bx = w->x + 1;
    int by = w->y + (w->fullscreen ? 0 : (th + 2));
    int bw = w->w - 2;
    int bh = w->h - (w->fullscreen ? 0 : (th + 3));
    if (bw < 380 || bh < 220) return;

    de_draw_rect_clip(bx, by, bw, bh, T_COL(win_bg), cx0, cy0, cx1, cy1);

    /* Top Toolbar Row 1 (34px): Nav + Address Bar + New Dir/File */
    de_draw_rect_clip(bx, by, bw, 66, T_COL(win_hdr_idle), cx0, cy0, cx1, cy1);
    de_draw_rect_clip(bx, by + 66, bw, 1, T_COL(win_border), cx0, cy0, cx1, cy1);

    de_draw_round_rect_clip(bx + 6, by + 4, 28, 26, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
    de_draw_text_clip(bx + 12, by + 9, "<", T_COL(text), 1, cx0, cy0, cx1, cy1);
    de_draw_round_rect_clip(bx + 36, by + 4, 28, 26, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
    de_draw_text_clip(bx + 42, by + 9, ">", T_COL(text), 1, cx0, cy0, cx1, cy1);
    de_draw_round_rect_clip(bx + 66, by + 4, 28, 26, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
    de_draw_text_clip(bx + 76, by + 9, "^", T_COL(text), 1, cx0, cy0, cx1, cy1);
    de_draw_round_rect_clip(bx + 96, by + 4, 30, 26, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
    de_draw_text_clip(bx + 106, by + 9, "R", T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);

    int addr_x = bx + 132;
    int addr_w = bw - 132 - 122;
    if (addr_w > 60) {
        de_draw_round_rect_clip(addr_x, by + 4, addr_w, 26, T_COL(term_bg),
                                g_de.fs_addr_edit ? T_COL(accent_hi) : T_COL(win_border), cx0, cy0, cx1, cy1);
        int maxc = (addr_w - 16) / 8 - 1;
        if (maxc < 8) maxc = 8;
        if (g_de.fs_addr_edit) {
            char *show = de_str_fmt("%s_", de_tail_view(DE_S(g_de.fs_addr_buf), maxc));
            if (show) {
                de_draw_text_maxw_clip(addr_x + 8, by + 9, addr_w - 16, show, T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);
                kfree(show);
            }
        } else {
            de_draw_text_maxw_clip(addr_x + 8, by + 9, addr_w - 16, DE_S(g_de.fs_cwd), T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);
        }
    }
    de_draw_round_rect_clip(bx + bw - 116, by + 4, 54, 26, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
    de_draw_text_clip(bx + bw - 108, by + 9, "+Dir", T_COL(text), 1, cx0, cy0, cx1, cy1);
    de_draw_round_rect_clip(bx + bw - 58, by + 4, 52, 26, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
    de_draw_text_clip(bx + bw - 52, by + 9, "+File", T_COL(text), 1, cx0, cy0, cx1, cy1);

    /* Toolbar Row 2 (32px): View Toggle, Sort Mode, Search Filter, Copy/Paste */
    int r2y = by + 35;
    de_draw_round_rect_clip(bx + 6, r2y, 76, 24,
                            g_de.cfg.explorer_icons ? T_COL(btn_active) : T_COL(btn_idle),
                            T_COL(win_border), cx0, cy0, cx1, cy1);
    de_draw_text_clip(bx + 12, r2y + 4, g_de.cfg.explorer_icons ? "Grid" : "List", T_COL(text), 1, cx0, cy0, cx1, cy1);

    const char *sort_lbl = (g_de.cfg.explorer_sort == 1) ? "Sort:Sz"
                         : (g_de.cfg.explorer_sort == 2) ? "Sort:Tp" : "Sort:Az";
    de_draw_round_rect_clip(bx + 86, r2y, 74, 24, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
    de_draw_text_clip(bx + 92, r2y + 4, sort_lbl, T_COL(text_dim), 1, cx0, cy0, cx1, cy1);

    de_draw_round_rect_clip(bx + 164, r2y, 44, 24, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
    de_draw_text_clip(bx + 170, r2y + 4, "Copy", T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
    de_draw_round_rect_clip(bx + 212, r2y, 50, 24,
                            g_de.clip_count > 0 ? T_COL(accent) : T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
    de_draw_text_clip(bx + 217, r2y + 4, "Paste", T_COL(text), 1, cx0, cy0, cx1, cy1);

    int fbx = bx + 268;
    int fbw = bw - 274;
    if (fbw > 70) {
        de_draw_round_rect_clip(fbx, r2y, fbw, 24, T_COL(term_bg),
                                g_de.fs_filter_focus ? T_COL(accent_hi) : T_COL(win_border), cx0, cy0, cx1, cy1);
        int maxc = (fbw - 64) / 8;
        if (maxc < 4) maxc = 4;
        if (g_de.fs_filter_focus) {
            char *fshow = de_str_fmt("Find: %s_", de_tail_view(DE_S(g_de.fs_filter), maxc));
            if (fshow) {
                de_draw_text_maxw_clip(fbx + 8, r2y + 4, fbw - 14, fshow, T_COL(text), 1, cx0, cy0, cx1, cy1);
                kfree(fshow);
            }
        } else if (g_de.fs_filter_len > 0) {
            char *fshow = de_str_fmt("Find: %s", DE_S(g_de.fs_filter));
            if (fshow) {
                de_draw_text_maxw_clip(fbx + 8, r2y + 4, fbw - 14, fshow, T_COL(text), 1, cx0, cy0, cx1, cy1);
                kfree(fshow);
            }
        } else {
            de_draw_text_maxw_clip(fbx + 8, r2y + 4, fbw - 14, "Search folder...", T_COL(text_muted), 1, cx0, cy0, cx1, cy1);
        }
    }

    int body_y = by + 67;
    int body_h = bh - 67;

    if (g_de.fs_prompt_mode != 0 && g_de.fs_prompt_mode != 4) {
        de_draw_rect_clip(bx, body_y, bw, 28, T_COL(btn_active), cx0, cy0, cx1, cy1);
        de_draw_rect_clip(bx, body_y + 27, bw, 1, T_COL(accent), cx0, cy0, cx1, cy1);
        const char *plbl = (g_de.fs_prompt_mode == 1) ? "New folder"
                         : (g_de.fs_prompt_mode == 2) ? "New file" : "Rename";
        int maxc = (bw - 110) / 8;
        if (maxc < 8) maxc = 8;
        char *pmsg = de_str_fmt("%s: %s_", plbl, de_tail_view(DE_S(g_de.fs_prompt_buf), maxc));
        if (pmsg) {
            de_draw_text_maxw_clip(bx + 12, body_y + 6, bw - 24, pmsg, T_COL(text), 1, cx0, cy0, cx1, cy1);
            kfree(pmsg);
        }
        body_y += 28;
        body_h -= 28;
    }

    /* Quick Access Sidebar */
    int side_w = (g_de.layout.fs_sidebar_w >= 100 && g_de.layout.fs_sidebar_w < bw - 220)
               ? g_de.layout.fs_sidebar_w : 148;
    de_draw_rect_clip(bx, body_y, side_w, body_h, T_COL(sidebar_bg), cx0, cy0, cx1, cy1);
    de_draw_rect_clip(bx + side_w, body_y, 1, body_h, T_COL(win_border), cx0, cy0, cx1, cy1);
    de_draw_text_clip(bx + 10, body_y + 8, "QUICK ACCESS", T_COL(text_muted), 1, cx0, cy0, cx1, cy1);
    for (int i = 0; i < 10; i++) {
        int ry = body_y + 28 + i * 25;
        if (ry + 24 > body_y + body_h - 46) break;
        bool active = (strcmp(DE_S(g_de.fs_cwd), s_places_dir[i]) == 0);
        if (active) {
            de_draw_round_rect_clip(bx + 6, ry, side_w - 12, 22, T_COL(btn_active), T_COL(accent), cx0, cy0, cx1, cy1);
        }
        de_draw_icon16_clip(bx + 10, ry + 3,
                            (i == 6) ? DE_ICON_CONFIG : ((i == 7 || i == 8) ? DE_ICON_DRV : (i == 5 ? DE_ICON_FILES : DE_ICON_DIR)),
                            cx0, cy0, cx1, cy1);
        de_draw_text_maxw_clip(bx + 30, ry + 4, side_w - 36, s_places_lbl[i],
                               active ? T_COL(text) : T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
    }

    /* Disk Free Space Meter at Sidebar Footer */
    if (body_h > 96) {
        int sy = body_y + body_h - 42;
        de_draw_rect_clip(bx + 8, sy, side_w - 16, 1, T_COL(win_border), cx0, cy0, cx1, cy1);
        char dstr[32];
        snprintf(dstr, sizeof(dstr), "%u/%uM free",
                 (unsigned)(g_de.disk_free_kb / 1024ULL),
                 (unsigned)(g_de.disk_total_kb / 1024ULL));
        de_draw_text_maxw_clip(bx + 10, sy + 6, side_w - 20, dstr, T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
        uint32_t bar_w = (uint32_t)(side_w - 20);
        de_draw_rect_clip(bx + 10, sy + 24, (int)bar_w, 6, T_COL(term_bg), cx0, cy0, cx1, cy1);
        if (g_de.disk_total_kb > 0ULL) {
            uint64_t used = g_de.disk_total_kb - g_de.disk_free_kb;
            int fw = (int)((used * bar_w) / g_de.disk_total_kb);
            if (fw < 2 && used > 0) fw = 2;
            de_draw_rect_clip(bx + 10, sy + 24, fw, 6, T_COL(accent), cx0, cy0, cx1, cy1);
        }
    }

    /* File List / Grid + Optional Right Preview */
    int main_x = bx + side_w + 1;
    int cfg_prev_w = (g_de.layout.fs_preview_w > 0) ? g_de.layout.fs_preview_w : 0;
    int prev_w = (bw >= 720 && cfg_prev_w > 0) ? cfg_prev_w : 0;
    int list_w = bw - side_w - 1 - prev_w;
    int c_y = body_y;
    int c_h = body_h;
    int row_h = (g_de.layout.fs_row_h >= 18) ? g_de.layout.fs_row_h : 24;

    if (!g_de.cfg.explorer_icons) {
        /* Header row */
        de_draw_rect_clip(main_x, c_y, list_w, 22, T_COL(list_alt), cx0, cy0, cx1, cy1);
        de_draw_text_clip(main_x + 30, c_y + 3, "Name", T_COL(text_muted), 1, cx0, cy0, cx1, cy1);
        if (list_w > 280) de_draw_text_clip(main_x + list_w - 150, c_y + 3, "Type", T_COL(text_muted), 1, cx0, cy0, cx1, cy1);
        de_draw_text_clip(main_x + list_w - 64, c_y + 3, "Size", T_COL(text_muted), 1, cx0, cy0, cx1, cy1);

        int l_y0 = c_y + 23;
        int visible = (c_h - 24) / row_h;
        int drawn = 0, vis_idx = 0;

        for (int i = 0; i < g_de.fs_count && drawn < visible; i++) {
            const de_fs_entry_t *e = &g_de.fs_entries[i];
            if (!entry_matches_filter(e)) continue;
            if (vis_idx++ < g_de.fs_scroll) continue;

            int ry = l_y0 + drawn * row_h;
            bool sel = (i == g_de.fs_sel) || e->selected;
            if (sel) {
                de_draw_rect_clip(main_x + 2, ry, list_w - 4, row_h - 1, T_COL(btn_active), cx0, cy0, cx1, cy1);
                de_draw_rect_outline_clip(main_x + 2, ry, list_w - 4, row_h - 1, T_COL(accent), cx0, cy0, cx1, cy1);
            } else if ((drawn & 1) != 0) {
                de_draw_rect_clip(main_x + 2, ry, list_w - 4, row_h - 1, T_COL(list_alt), cx0, cy0, cx1, cy1);
            }
            de_draw_icon_target_clip(main_x + 8, ry + (row_h - 16) / 2, 16,
                                     DE_S(e->full_path), e->is_dir, e->icon_kind, NULL,
                                     cx0, cy0, cx1, cy1);
            de_draw_text_maxw_clip(main_x + 30, ry + (row_h - 16) / 2, list_w - 190, fs_entry_label(e),
                                   e->is_dir ? T_COL(amber) : T_COL(text), 1, cx0, cy0, cx1, cy1);
            if (list_w > 280) {
                de_draw_text_maxw_clip(main_x + list_w - 150, ry + (row_h - 16) / 2, 80, e->type_label, T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
            }
            char szbuf[24];
            if (e->is_dir) de_strlcpy(szbuf, "<DIR>", sizeof(szbuf));
            else if (e->size >= 1048576u) snprintf(szbuf, sizeof(szbuf), "%uM", (unsigned)(e->size / 1048576u));
            else if (e->size >= 1024u) snprintf(szbuf, sizeof(szbuf), "%uK", (unsigned)(e->size / 1024u));
            else snprintf(szbuf, sizeof(szbuf), "%uB", (unsigned)e->size);
            de_draw_text_clip(main_x + list_w - 64, ry + (row_h - 16) / 2, szbuf, T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
            drawn++;
        }
    } else {
        /* Icon Grid View (Centered multi-line labels) */
        int isz = (de_eff_desk_icon_sz() >= 40) ? 40 : 32;
        int cw = (g_de.layout.fs_grid_cell_w >= isz + 32) ? g_de.layout.fs_grid_cell_w : (isz + 64);
        int ch = (g_de.layout.fs_grid_cell_h >= isz + 44) ? g_de.layout.fs_grid_cell_h : (isz + 50);
        int cols = (list_w - 12) / cw; if (cols < 1) cols = 1;
        int vis_rows = (c_h - 8) / ch;
        int skip_items = g_de.fs_scroll * cols;
        int vis_idx = 0, slot = 0;

        for (int i = 0; i < g_de.fs_count && slot < cols * (vis_rows + 1); i++) {
            const de_fs_entry_t *e = &g_de.fs_entries[i];
            if (!entry_matches_filter(e)) continue;
            if (vis_idx++ < skip_items) continue;

            int gc = slot % cols, gr = slot / cols;
            int gx = main_x + 8 + gc * cw;
            int gy = c_y + 8 + gr * ch;
            if (gy + ch > c_y + c_h) break;
            bool sel = (i == g_de.fs_sel) || e->selected;
            if (sel) {
                de_draw_box_radius_clip(gx, gy, cw - 6, ch - 6, g_de.layout.win_radius,
                                        T_COL(btn_active), T_COL(accent), cx0, cy0, cx1, cy1);
            }
            de_draw_icon_target_clip(gx + (cw - 6 - isz) / 2, gy + 6, isz,
                                     DE_S(e->full_path), e->is_dir, e->icon_kind, NULL,
                                     cx0, cy0, cx1, cy1);
            de_draw_text_aligned_wrapped_clip(gx + 3, gy + isz + 10, cw - 12, fs_entry_label(e),
                                              e->is_dir ? T_COL(amber) : T_COL(text), 0u, false,
                                              g_de.layout.fs_grid_label_align, 2, 15,
                                              cx0, cy0, cx1, cy1);
            slot++;
        }
    }

    if (g_de.fs_count == 0) {
        de_draw_text_clip(main_x + 20, c_y + 40, "(Empty Directory)", T_COL(text_muted), 1, cx0, cy0, cx1, cy1);
    }

    /* Right Preview Pane */
    if (prev_w > 0) {
        int px = main_x + list_w;
        de_draw_rect_clip(px, body_y, 1, body_h, T_COL(win_border), cx0, cy0, cx1, cy1);
        de_draw_rect_clip(px + 1, body_y, prev_w - 1, body_h, T_COL(sidebar_bg), cx0, cy0, cx1, cy1);
        de_draw_text_clip(px + 10, body_y + 8, "PREVIEW", T_COL(text_muted), 1, cx0, cy0, cx1, cy1);
        if (g_de.fs_sel >= 0 && g_de.fs_sel < g_de.fs_count) {
            const de_fs_entry_t *se = &g_de.fs_entries[g_de.fs_sel];
            de_draw_icon_target_clip(px + 10, body_y + 26, 44,
                                     DE_S(se->full_path), se->is_dir, se->icon_kind, NULL,
                                     cx0, cy0, cx1, cy1);
            de_draw_text_maxw_clip(px + 62, body_y + 28, prev_w - 70, fs_entry_label(se), T_COL(text), 1, cx0, cy0, cx1, cy1);
            de_draw_text_maxw_clip(px + 62, body_y + 48, prev_w - 70, se->type_label, T_COL(accent_hi), 1, cx0, cy0, cx1, cy1);
            de_draw_rect_clip(px + 10, body_y + 72, prev_w - 20, 1, T_COL(win_border), cx0, cy0, cx1, cy1);
            if (g_de.fs_preview && g_de.fs_preview[0]) {
                int py_line = body_y + 80;
                const char *tp = g_de.fs_preview;
                while (*tp && py_line + 16 < body_y + body_h - 6) {
                    const char *eol = strchr(tp, '\n');
                    size_t ll = eol ? (size_t)(eol - tp) : strlen(tp);
                    char *ln = de_strndup(tp, ll);
                    if (ln) {
                        de_draw_text_maxw_clip(px + 10, py_line, prev_w - 20, ln, T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
                        kfree(ln);
                    }
                    py_line += 17;
                    tp = eol ? (eol + 1) : (tp + strlen(tp));
                }
            }
        }
    }
}

bool de_fs_on_mouse(int rx, int ry, bool left_pressed, bool right_pressed, int wheel, int w_w, int w_h) {
    (void)w_h;
    int th = de_eff_title_h();
    int bw = w_w - 2;

    if (wheel != 0) {
        g_de.fs_scroll -= wheel * 2;
        if (g_de.fs_scroll < 0) g_de.fs_scroll = 0;
        de_gfx_invalidate_all();
        return true;
    }
    if (!left_pressed && !right_pressed) return false;

    /* Toolbar Row 1 */
    if (left_pressed && ry >= 4 && ry < 30) {
        if (rx >= 6 && rx < 34) {
            if (g_de.fs_hist_pos > 0) {
                g_de.fs_hist_pos--;
                de_fs_open_dir_push(g_de.fs_hist[g_de.fs_hist_pos], false);
            }
            return true;
        }
        if (rx >= 36 && rx < 64) {
            if (g_de.fs_hist_pos + 1 < g_de.fs_hist_len) {
                g_de.fs_hist_pos++;
                de_fs_open_dir_push(g_de.fs_hist[g_de.fs_hist_pos], false);
            }
            return true;
        }
        if (rx >= 66 && rx < 94) {
            char *p = de_parent_path_alloc(DE_S(g_de.fs_cwd));
            if (p) { de_fs_open_dir_push(p, true); kfree(p); }
            return true;
        }
        if (rx >= 96 && rx < 126) {
            de_fs_notify_mutated();
            de_fs_open_dir_push(DE_S(g_de.fs_cwd), false);
            de_catalog_scan_apps(true);
            return true;
        }
        if (rx >= 132 && rx < bw - 122) {
            g_de.fs_addr_edit = true;
            g_de.fs_filter_focus = false;
            (void)de_edit_set(&g_de.fs_addr_buf, &g_de.fs_addr_len, &g_de.fs_addr_cap, DE_S(g_de.fs_cwd));
            de_gfx_invalidate_all();
            return true;
        }
        if (rx >= bw - 116 && rx < bw - 62) {
            g_de.fs_prompt_mode = 1;
            de_edit_clear(&g_de.fs_prompt_buf, &g_de.fs_prompt_len, &g_de.fs_prompt_cap);
            de_gfx_invalidate_all();
            return true;
        }
        if (rx >= bw - 58 && rx < bw - 6) {
            g_de.fs_prompt_mode = 2;
            de_edit_clear(&g_de.fs_prompt_buf, &g_de.fs_prompt_len, &g_de.fs_prompt_cap);
            de_gfx_invalidate_all();
            return true;
        }
    }

    /* Toolbar Row 2 */
    if (left_pressed && ry >= 35 && ry < 60) {
        if (rx >= 6 && rx < 82) {
            g_de.cfg.explorer_icons = !g_de.cfg.explorer_icons;
            g_de.fs_scroll = 0;
            de_cfg_save();
            de_gfx_invalidate_all();
            return true;
        }
        if (rx >= 86 && rx < 160) {
            g_de.cfg.explorer_sort = (g_de.cfg.explorer_sort + 1) % 3;
            fs_sort_entries();
            de_cfg_save();
            de_gfx_invalidate_all();
            return true;
        }
        if (rx >= 164 && rx < 208) {
            fs_clipboard_copy(false);
            return true;
        }
        if (rx >= 212 && rx < 262) {
            fs_clipboard_paste();
            return true;
        }
        if (rx >= 268) {
            g_de.fs_filter_focus = true;
            g_de.fs_addr_edit = false;
            de_gfx_invalidate_all();
            return true;
        }
    }

    g_de.fs_addr_edit = false;
    g_de.fs_filter_focus = false;

    int body_y = 67 + ((g_de.fs_prompt_mode != 0 && g_de.fs_prompt_mode != 4) ? 28 : 0);
    int side_w = (g_de.layout.fs_sidebar_w >= 100 && g_de.layout.fs_sidebar_w < bw - 220)
               ? g_de.layout.fs_sidebar_w : 148;
    int cfg_prev_w = (g_de.layout.fs_preview_w > 0) ? g_de.layout.fs_preview_w : 0;
    int prev_w = (bw >= 720 && cfg_prev_w > 0) ? cfg_prev_w : 0;
    int list_w = bw - side_w - 1 - prev_w;
    int row_h = (g_de.layout.fs_row_h >= 18) ? g_de.layout.fs_row_h : 24;

    /* Quick Access Sidebar clicks */
    if (left_pressed && rx < side_w && ry >= body_y + 28) {
        int idx = (ry - (body_y + 28)) / 25;
        if (idx >= 0 && idx < 10) de_fs_open_dir_push(s_places_dir[idx], true);
        return true;
    }

    /* Main List or Grid hit-test */
    if (rx >= side_w + 1 && rx < side_w + 1 + list_w && ry >= body_y) {
        int hit_idx = -1;
        if (!g_de.cfg.explorer_icons) {
            if (ry >= body_y + 23) {
                int target_row = g_de.fs_scroll + ((ry - (body_y + 23)) / row_h);
                int vis = 0;
                for (int i = 0; i < g_de.fs_count; i++) {
                    if (!entry_matches_filter(&g_de.fs_entries[i])) continue;
                    if (vis == target_row) { hit_idx = i; break; }
                    vis++;
                }
            }
        } else {
            int isz = (de_eff_desk_icon_sz() >= 40) ? 40 : 32;
            int cw = (g_de.layout.fs_grid_cell_w >= isz + 32) ? g_de.layout.fs_grid_cell_w : (isz + 64);
            int ch = (g_de.layout.fs_grid_cell_h >= isz + 44) ? g_de.layout.fs_grid_cell_h : (isz + 50);
            int cols = (list_w - 12) / cw; if (cols < 1) cols = 1;
            int gc = (rx - (side_w + 9)) / cw;
            int gr = g_de.fs_scroll + ((ry - (body_y + 8)) / ch);
            if (gc >= 0 && gc < cols && gr >= 0) {
                int target_slot = gr * cols + gc;
                int vis = 0;
                for (int i = 0; i < g_de.fs_count; i++) {
                    if (!entry_matches_filter(&g_de.fs_entries[i])) continue;
                    if (vis == target_slot) { hit_idx = i; break; }
                    vis++;
                }
            }
        }

        if (hit_idx >= 0) {
            bool ctrl = keyboard_is_ctrl_pressed();
            bool shift = keyboard_is_shift_pressed();
            if (left_pressed) {
                if (ctrl) {
                    g_de.fs_entries[hit_idx].selected = !g_de.fs_entries[hit_idx].selected;
                } else if (shift && g_de.fs_sel >= 0) {
                    int lo = g_de.fs_sel < hit_idx ? g_de.fs_sel : hit_idx;
                    int hi = g_de.fs_sel > hit_idx ? g_de.fs_sel : hit_idx;
                    for (int k = lo; k <= hi; k++) g_de.fs_entries[k].selected = true;
                } else {
                    for (int k = 0; k < g_de.fs_count; k++) g_de.fs_entries[k].selected = false;
                    g_de.fs_entries[hit_idx].selected = true;
                }
                uint32_t now = timer_millis();
                bool dbl = (!ctrl && !shift && hit_idx == g_de.fs_last_click_idx &&
                            (now - g_de.fs_last_click_ms) < (uint32_t)g_de.cfg.dbl_click_ms);
                g_de.fs_last_click_idx = hit_idx;
                g_de.fs_last_click_ms = now;
                de_fs_select(hit_idx);
                if (dbl) {
                    de_fs_activate_selected();
                } else if (!ctrl && !shift) {
                    /* Start drag-and-drop operation seamlessly */
                    g_de.drag_kind = 4;
                    (void)de_set_str(&g_de.drag_fs_path, DE_S(g_de.fs_entries[hit_idx].full_path));
                }
            } else if (right_pressed) {
                de_fs_select(hit_idx);
                const de_fs_entry_t *e = &g_de.fs_entries[hit_idx];
                const de_win_t *fw = &g_de.wins[DE_WIN_FILES];
                int wx = fw->x + 1 + rx;
                int wy = fw->y + (fw->fullscreen ? 0 : (th + 2)) + ry;
                de_open_ctx_menu(DE_CTX_FS_ITEM, hit_idx, NULL, e->full_path, fs_entry_label(e), e->icon_kind, wx, wy);
            }
            return true;
        }
    }
    de_gfx_invalidate_all();
    return false;
}

bool de_fs_on_key(uint8_t make, bool shift, bool ctrl, const ipo_key_event_t *kev) {
    (void)kev;
    /* Handle inline Prompt (Mkdir / Mkfile / Rename) */
    if (g_de.fs_prompt_mode >= 1 && g_de.fs_prompt_mode <= 3) {
        if (make == 0x01u) { g_de.fs_prompt_mode = 0; de_gfx_invalidate_all(); return true; }
        if (make == 0x1Cu) {
            if (g_de.fs_prompt_len > 0 && g_de.fs_prompt_buf) {
                char *target = de_join_path_alloc(DE_S(g_de.fs_cwd), g_de.fs_prompt_buf);
                if (target) {
                    if (g_de.fs_prompt_mode == 1) {
                        (void)ipo_fs_mkdir(target);
                    } else if (g_de.fs_prompt_mode == 2) {
                        (void)ipo_fs_create(target, IPO_INODE_TYPE_FILE);
                    } else if (g_de.fs_prompt_mode == 3 && g_de.fs_sel >= 0 && g_de.fs_sel < g_de.fs_count) {
                        (void)ipo_fs_rename(DE_S(g_de.fs_entries[g_de.fs_sel].full_path), target);
                    }
                    kfree(target);
                }
                de_fs_notify_mutated();
                de_fs_open_dir_push(DE_S(g_de.fs_cwd), false);
                de_catalog_scan_apps(true);
            }
            g_de.fs_prompt_mode = 0;
            de_gfx_invalidate_all();
            return true;
        }
        if (make == 0x0Eu && g_de.fs_prompt_len > 0) {
            de_edit_bksp(g_de.fs_prompt_buf, &g_de.fs_prompt_len);
            de_gfx_invalidate_all();
            return true;
        }
        const char *k = !ctrl ? de_key_string_with_fallback(make, shift) : NULL;
        if (k && k[0] >= 0x20 && k[0] != '/') {
            (void)de_edit_append(&g_de.fs_prompt_buf, &g_de.fs_prompt_len, &g_de.fs_prompt_cap, k);
            de_gfx_invalidate_all();
        }
        return true;
    }

    /* Address Bar inline editing */
    if (g_de.fs_addr_edit) {
        if (make == 0x01u) { g_de.fs_addr_edit = false; de_gfx_invalidate_all(); return true; }
        if (make == 0x1Cu) {
            g_de.fs_addr_edit = false;
            de_fs_open_dir_push(DE_S(g_de.fs_addr_buf), true);
            return true;
        }
        if (make == 0x0Eu && g_de.fs_addr_len > 0) {
            de_edit_bksp(g_de.fs_addr_buf, &g_de.fs_addr_len);
            de_gfx_invalidate_all();
            return true;
        }
        const char *k = !ctrl ? de_key_string_with_fallback(make, shift) : NULL;
        if (k && k[0] >= 0x20) {
            (void)de_edit_append(&g_de.fs_addr_buf, &g_de.fs_addr_len, &g_de.fs_addr_cap, k);
            de_gfx_invalidate_all();
        }
        return true;
    }

    /* Folder Search Filter */
    if (g_de.fs_filter_focus) {
        if (make == 0x01u || make == 0x1Cu) { g_de.fs_filter_focus = false; de_gfx_invalidate_all(); return true; }
        if (make == 0x0Eu && g_de.fs_filter_len > 0) {
            de_edit_bksp(g_de.fs_filter, &g_de.fs_filter_len);
            g_de.fs_scroll = 0;
            de_gfx_invalidate_all();
            return true;
        }
        const char *k = !ctrl ? de_key_string_with_fallback(make, shift) : NULL;
        if (k && (unsigned char)k[0] >= 0x20u) {
            (void)de_edit_append(&g_de.fs_filter, &g_de.fs_filter_len, &g_de.fs_filter_cap, k);
            g_de.fs_scroll = 0;
            de_gfx_invalidate_all();
        }
        return true;
    }

    if (ctrl && make == 0x2Eu) { fs_clipboard_copy(false); return true; } /* Ctrl+C */
    if (ctrl && make == 0x2Du) { fs_clipboard_copy(true); return true; }  /* Ctrl+X */
    if (ctrl && make == 0x2Fu) { fs_clipboard_paste(); return true; }     /* Ctrl+V */
    if (ctrl && make == 0x21u) { g_de.fs_filter_focus = true; de_gfx_invalidate_all(); return true; } /* Ctrl+F */

    if (make == 0x48u) { de_fs_select(g_de.fs_sel - 1); return true; }
    if (make == 0x50u) { de_fs_select(g_de.fs_sel + 1); return true; }
    if (make == 0x1Cu) { de_fs_activate_selected(); return true; }
    if (make == 0x0Eu) {
        char *p = de_parent_path_alloc(DE_S(g_de.fs_cwd));
        if (p) { de_fs_open_dir_push(p, true); kfree(p); }
        return true;
    }
    if (make == 0x53u && g_de.fs_sel >= 0 && g_de.fs_sel < g_de.fs_count) { /* Delete */
        de_show_confirm(DE_ACT_DEL_FILES, TR("dlg.delete_title", "Delete Item"),
                        DE_S(g_de.fs_entries[g_de.fs_sel].full_path),
                        DE_S(g_de.fs_entries[g_de.fs_sel].full_path));
        return true;
    }
    return false;
}

/* ============================================================================
 * Built-in DraftPad (DE_WIN_EDITOR) & PixView (DE_WIN_VIEWER)
 * ============================================================================ */

void de_editor_open(const char *path) {
    if (!g_de.ed_buf) {
        g_de.ed_cap = 8192;
        g_de.ed_buf = (char *)kmalloc((size_t)g_de.ed_cap);
        if (g_de.ed_buf) g_de.ed_buf[0] = '\0';
    }
    if (!g_de.ed_buf) return;
    g_de.ed_len = 0;
    g_de.ed_cursor = 0;
    g_de.ed_scroll_y = 0;
    g_de.ed_dirty = false;
    g_de.ed_buf[0] = '\0';

    if (path && path[0]) {
        (void)de_set_str(&g_de.ed_path, path);
        struct ipo_inode st;
        if (ipo_fs_stat(path, &st) && (st.mode & IPO_INODE_TYPE_DIR) == 0 && st.size > 0u) {
            int need = (int)st.size + 1024;
            if (need > g_de.ed_cap) {
                char *nb = (char *)krealloc(g_de.ed_buf, (size_t)need);
                if (nb) { g_de.ed_buf = nb; g_de.ed_cap = need; }
            }
            int fd = ipo_fs_open(path);
            if (fd >= 0) {
                int want = (int)st.size;
                if (want >= g_de.ed_cap) want = g_de.ed_cap - 1;
                int nr = ipo_fs_read(fd, g_de.ed_buf, (uint32_t)want, 0u);
                ipo_fs_close(fd);
                if (nr > 0) {
                    /* Sanitize embedded NUL bytes for safe C-string text rendering */
                    for (int i = 0; i < nr; i++) if (g_de.ed_buf[i] == '\0') g_de.ed_buf[i] = ' ';
                    g_de.ed_buf[nr] = '\0';
                    g_de.ed_len = nr;
                    g_de.ed_cursor = nr;
                }
            }
        }
        de_recent_add(path, de_classify_icon(path, false));
        (void)de_set_str(&g_de.ed_status, "Opened");
    } else {
        (void)de_set_str(&g_de.ed_path, "/home/user/Documents/note.txt");
        (void)de_set_str(&g_de.ed_status, "New Document");
    }
    (void)de_str_set_fmt(&g_de.wins[DE_WIN_EDITOR].title,
                         "%s - %s", TR("win.editor", "DraftPad"), de_basename(DE_S(g_de.ed_path)));
    de_open_de_win(DE_WIN_EDITOR, NULL);
}

static bool ed_save(void) {
    if (!g_de.ed_path || !g_de.ed_path[0] || !g_de.ed_buf) return false;
    de_ensure_dir("/home"); de_ensure_dir("/home/user"); de_ensure_dir("/home/user/Documents");
    bool ok = de_safe_write_text(g_de.ed_path, g_de.ed_buf);
    if (ok) {
        g_de.ed_dirty = false;
        (void)de_set_str(&g_de.ed_status, "Saved!");
        de_fs_notify_mutated();
        if (de_ends_with_ci(g_de.ed_path, ".thm")) {
            de_themes_init();
        } else if (de_ends_with_ci(g_de.ed_path, ".lay")) {
            de_layouts_init();
        } else if (de_ends_with_ci(g_de.ed_path, ".lng")) {
            de_locales_init();
            (void)de_locale_load(g_de.cfg.locale_code);
        } else if (strcmp(g_de.ed_path, DE_CFG_PATH) == 0) {
            de_reload_all_styles();
        }
        de_push_notif(TR("win.editor", "DraftPad"), g_de.ed_path, T_COL(green));
    } else {
        (void)de_set_str(&g_de.ed_status, "Save failed");
    }
    de_gfx_invalidate_all();
    return ok;
}

void de_editor_draw(const de_win_t *w, bool focused, int cx0, int cy0, int cx1, int cy1) {
    (void)focused;
    int th = de_eff_title_h();
    int bx = w->x + 1;
    int by = w->y + (w->fullscreen ? 0 : (th + 2));
    int bw = w->w - 2;
    int bh = w->h - (w->fullscreen ? 0 : (th + 3));
    if (bw < 240 || bh < 160) return;

    de_draw_rect_clip(bx, by, bw, bh, T_COL(term_bg), cx0, cy0, cx1, cy1);
    de_draw_rect_clip(bx, by, bw, 32, T_COL(win_hdr_idle), cx0, cy0, cx1, cy1);
    de_draw_round_rect_clip(bx + 8, by + 4, 68, 24, g_de.ed_dirty ? T_COL(accent) : T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
    de_draw_text_clip(bx + 18, by + 8, "Save", T_COL(text), 1, cx0, cy0, cx1, cy1);
    de_draw_round_rect_clip(bx + 82, by + 4, 68, 24, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
    de_draw_text_clip(bx + 90, by + 8, "Reload", T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
    de_draw_text_maxw_clip(bx + 160, by + 8, bw - 260, DE_S(g_de.ed_path), T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
    de_draw_text_maxw_clip(bx + bw - 96, by + 8, 90, DE_S(g_de.ed_status), g_de.ed_dirty ? T_COL(amber) : T_COL(green), 1, cx0, cy0, cx1, cy1);

    if (!g_de.ed_buf) return;
    int y0 = by + 36;
    int rows = (bh - 58) / 17;
    int max_vis = (bw - 48) / 8;
    if (max_vis < 16) max_vis = 16;
    if (max_vis > 250) max_vis = 250;
    int line = 0, drawn = 0;
    int i = 0;
    while (i <= g_de.ed_len && drawn < rows) {
        int line_start = i;
        while (i < g_de.ed_len && g_de.ed_buf[i] != '\n') i++;
        if (line >= g_de.ed_scroll_y) {
            int ly = y0 + drawn * 17;
            char num[8];
            snprintf(num, sizeof(num), "%3d", line + 1);
            de_draw_text_clip(bx + 6, ly, num, T_COL(text_muted), 1, cx0, cy0, cx1, cy1);

            int h_off = 0;
            bool has_cur = (g_de.ed_cursor >= line_start && g_de.ed_cursor <= i);
            int cpos = has_cur ? (g_de.ed_cursor - line_start) : 0;
            if (has_cur && cpos > max_vis - 2) h_off = cpos - (max_vis - 2);
            int avail = (i - line_start) - h_off;
            if (avail < 0) avail = 0;
            int ll = (avail > max_vis) ? max_vis : avail;
            char lbuf[256];
            if (ll > 0) memcpy(lbuf, g_de.ed_buf + line_start + h_off, (size_t)ll);
            lbuf[ll] = '\0';
            de_draw_text_maxw_clip(bx + 40, ly, bw - 48, lbuf, T_COL(text), 1, cx0, cy0, cx1, cy1);

            if (has_cur) {
                int cx = bx + 40 + (cpos - h_off) * 8;
                if (cx < bx + bw - 8) de_draw_rect_clip(cx, ly, 2, 16, T_COL(accent_hi), cx0, cy0, cx1, cy1);
            }
            drawn++;
        }
        line++;
        i++;
    }
    de_draw_rect_clip(bx, by + bh - 20, bw, 20, T_COL(win_hdr_idle), cx0, cy0, cx1, cy1);
    char foot[64];
    snprintf(foot, sizeof(foot), "Bytes: %d  Cursor: %d  [Ctrl+S Save]", g_de.ed_len, g_de.ed_cursor);
    de_draw_text_clip(bx + 8, by + bh - 18, foot, T_COL(text_dim), 1, cx0, cy0, cx1, cy1);
}

bool de_editor_on_mouse(int rx, int ry, bool left_pressed, int wheel, int w_w, int w_h) {
    (void)w_w; (void)w_h;
    if (wheel != 0) {
        g_de.ed_scroll_y -= wheel * 2;
        if (g_de.ed_scroll_y < 0) g_de.ed_scroll_y = 0;
        de_gfx_invalidate_all();
        return true;
    }
    if (left_pressed && ry >= 4 && ry < 28) {
        if (rx >= 8 && rx < 76) { ed_save(); return true; }
        if (rx >= 82 && rx < 150) { de_editor_open(g_de.ed_path); return true; }
    }
    return left_pressed;
}

bool de_editor_on_key(uint8_t make, bool shift, bool ctrl, const ipo_key_event_t *kev) {
    (void)kev;
    if (!g_de.ed_buf) return false;
    if (ctrl && make == 0x1Fu) { ed_save(); return true; } /* Ctrl+S */
    if (make == 0x4Bu && g_de.ed_cursor > 0) { g_de.ed_cursor--; de_gfx_invalidate_all(); return true; }
    if (make == 0x4Du && g_de.ed_cursor < g_de.ed_len) { g_de.ed_cursor++; de_gfx_invalidate_all(); return true; }
    if (make == 0x49u) { g_de.ed_scroll_y -= 5; if (g_de.ed_scroll_y < 0) g_de.ed_scroll_y = 0; de_gfx_invalidate_all(); return true; }
    if (make == 0x51u) { g_de.ed_scroll_y += 5; de_gfx_invalidate_all(); return true; }
    if (make == 0x0Eu && g_de.ed_cursor > 0) {
        memmove(g_de.ed_buf + g_de.ed_cursor - 1, g_de.ed_buf + g_de.ed_cursor, (size_t)(g_de.ed_len - g_de.ed_cursor + 1));
        g_de.ed_len--; g_de.ed_cursor--; g_de.ed_dirty = true;
        de_gfx_invalidate_all();
        return true;
    }
    char ins[8] = {0};
    if (make == 0x1Cu) ins[0] = '\n';
    else {
        const char *k = de_key_string_with_fallback(make, shift);
        if (k && (unsigned char)k[0] >= 0x20u) de_strlcpy(ins, k, sizeof(ins));
    }
    if (ins[0]) {
        int il = (int)strlen(ins);
        if (g_de.ed_len + il + 2 >= g_de.ed_cap) {
            int ncap = g_de.ed_cap * 2;
            char *nb = (char *)krealloc(g_de.ed_buf, (size_t)ncap);
            if (!nb) return true;
            g_de.ed_buf = nb; g_de.ed_cap = ncap;
        }
        memmove(g_de.ed_buf + g_de.ed_cursor + il, g_de.ed_buf + g_de.ed_cursor,
                (size_t)(g_de.ed_len - g_de.ed_cursor + 1));
        memcpy(g_de.ed_buf + g_de.ed_cursor, ins, (size_t)il);
        g_de.ed_len += il;
        g_de.ed_cursor += il;
        g_de.ed_dirty = true;
        de_gfx_invalidate_all();
        return true;
    }
    return false;
}

void de_viewer_open(const char *path) {
    if (g_de.iv_pixels) { kfree(g_de.iv_pixels); g_de.iv_pixels = NULL; }
    g_de.iv_w = 0; g_de.iv_h = 0; g_de.iv_zoom = 4;
    if (path && path[0]) {
        (void)de_set_str(&g_de.iv_path, path);
        const de_icon_bmp_t *img = de_icon_get_cached(path);
        if (img && img->pixels && img->w > 0 && img->h > 0) {
            size_t sz = (size_t)img->w * (size_t)img->h * sizeof(uint32_t);
            g_de.iv_pixels = (uint32_t *)kmalloc(sz);
            if (g_de.iv_pixels) {
                memcpy(g_de.iv_pixels, img->pixels, sz);
                g_de.iv_w = img->w; g_de.iv_h = img->h;
                if (img->w > 128 || img->h > 128) g_de.iv_zoom = 1;
                else if (img->w <= 32) g_de.iv_zoom = 6;
                (void)de_str_set_fmt(&g_de.iv_status, "%dx%d px", img->w, img->h);
            }
            de_recent_add(path, DE_ICON_IMAGE);
        } else {
            (void)de_set_str(&g_de.iv_status, "Unsupported or empty image");
        }
    }
    (void)de_str_set_fmt(&g_de.wins[DE_WIN_VIEWER].title,
                         "%s - %s", TR("win.viewer", "PixView"),
                         (g_de.iv_path && g_de.iv_path[0]) ? de_basename(g_de.iv_path) : TR("fs.no_file", "No file"));
    de_open_de_win(DE_WIN_VIEWER, NULL);
}

void de_viewer_draw(const de_win_t *w, bool focused, int cx0, int cy0, int cx1, int cy1) {
    (void)focused;
    int th = de_eff_title_h();
    int bx = w->x + 1;
    int by = w->y + (w->fullscreen ? 0 : (th + 2));
    int bw = w->w - 2;
    int bh = w->h - (w->fullscreen ? 0 : (th + 3));
    if (bw < 220 || bh < 160) return;

    de_draw_rect_clip(bx, by, bw, bh, T_COL(term_bg), cx0, cy0, cx1, cy1);
    de_draw_rect_clip(bx, by, bw, 32, T_COL(win_hdr_idle), cx0, cy0, cx1, cy1);
    de_draw_round_rect_clip(bx + 8, by + 4, 34, 24, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
    de_draw_text_clip(bx + 20, by + 8, "-", T_COL(text), 1, cx0, cy0, cx1, cy1);
    de_draw_round_rect_clip(bx + 46, by + 4, 34, 24, T_COL(btn_idle), T_COL(win_border), cx0, cy0, cx1, cy1);
    de_draw_text_clip(bx + 58, by + 8, "+", T_COL(text), 1, cx0, cy0, cx1, cy1);
    de_draw_text_maxw_clip(bx + 92, by + 8, bw - 100, DE_S(g_de.iv_status), T_COL(text_dim), 1, cx0, cy0, cx1, cy1);

    if (!g_de.iv_pixels || g_de.iv_w <= 0 || g_de.iv_h <= 0) {
        de_draw_text_clip(bx + 24, by + 60, "Open a .ico, .bmp or .ppm file from Explorer", T_COL(text_muted), 1, cx0, cy0, cx1, cy1);
        return;
    }
    int dw = g_de.iv_w * g_de.iv_zoom;
    int dh = g_de.iv_h * g_de.iv_zoom;
    int ox = bx + (bw - dw) / 2;
    int oy = by + 32 + ((bh - 32 - dh) / 2);
    de_draw_rect_outline_clip(ox - 2, oy - 2, dw + 4, dh + 4, T_COL(win_border), cx0, cy0, cx1, cy1);
    for (int y = 0; y < g_de.iv_h; y++) {
        for (int x = 0; x < g_de.iv_w; x++) {
            uint32_t c = g_de.iv_pixels[y * g_de.iv_w + x];
            if ((c >> 24) < 128u) {
                c = (((x + y) & 1) != 0) ? 0xFF282E38u : 0xFF1F242Du;
            } else {
                c |= 0xFF000000u;
            }
            de_draw_rect_clip(ox + x * g_de.iv_zoom, oy + y * g_de.iv_zoom, g_de.iv_zoom, g_de.iv_zoom, c,
                              cx0, cy0, cx1, cy1);
        }
    }
}

bool de_viewer_on_mouse(int rx, int ry, bool left_pressed, int wheel, int w_w, int w_h) {
    (void)w_w; (void)w_h;
    if (wheel != 0) {
        g_de.iv_zoom += (wheel > 0) ? 1 : -1;
        if (g_de.iv_zoom < 1) g_de.iv_zoom = 1;
        if (g_de.iv_zoom > 12) g_de.iv_zoom = 12;
        de_gfx_invalidate_all();
        return true;
    }
    if (left_pressed && ry >= 4 && ry < 28) {
        if (rx >= 8 && rx < 42 && g_de.iv_zoom > 1) { g_de.iv_zoom--; de_gfx_invalidate_all(); return true; }
        if (rx >= 46 && rx < 80 && g_de.iv_zoom < 12) { g_de.iv_zoom++; de_gfx_invalidate_all(); return true; }
    }
    return left_pressed;
}

bool de_viewer_on_key(uint8_t make, bool shift, bool ctrl, const ipo_key_event_t *kev) {
    (void)make; (void)shift; (void)ctrl; (void)kev;
    return false;
}
