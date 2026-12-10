#include "ui.h"
#include <stdio.h>
#include <string.h>

void ui_state_init(ui_state_t *ui) {
    if (!ui) return;
    memset(ui, 0, sizeof(*ui));
    ui->screen = SCR_MAIN_MENU;
    ashen_strlcpy(ui->player_name, "Arden", sizeof(ui->player_name));
    ui->selected_class = CLASS_WARRIOR;
    ashen_strlcpy(ui->base_save_dir, "/data/ashen_saves", sizeof(ui->base_save_dir));
    for (int i = 0; i < SIM_MAX_WORLD_SLOTS; i++) ui->slot_diff[i] = DIFF_NORMAL;
    ashen_strlcpy(ui->connect_host, "127.0.0.1", sizeof(ui->connect_host));
    snprintf(ui->connect_port_str, sizeof(ui->connect_port_str), "%u", (unsigned)ASHEN_DEFAULT_PORT);
    ashen_strlcpy(ui->host_name, "Ashen Realms Co-op", sizeof(ui->host_name));
    ui->sound_enabled = true;
    ui->show_fps_sys = false;
    ui->fps_avg = 60.0f;
    ui->fov_last_reg = -1;
    ashen_rng_t r;
    ashen_rng_seed(&r, pal_now_ns() ^ 0x9E3779B9ULL);
    ui->char_uuid = ashen_rng_next_u64(&r);
}

void ui_refresh_world_slots(ui_state_t *ui) {
    if (!ui) return;
    for (int i = 0; i < SIM_MAX_WORLD_SLOTS; i++) {
        sim_probe_world_slot(ui->base_save_dir, i, ui->char_uuid, &ui->slot_info[i]);
        if (ui->slot_info[i].exists && !ui->slot_diff_dirty[i]) {
            ui->slot_diff[i] = (world_difficulty_t)ui->slot_info[i].difficulty;
        }
    }
}

void ui_push_chat(ui_state_t *ui, const char *text, uint32_t col) {
    if (!ui || !text || !*text) return;
    if (ui->chat_count >= UI_CHAT_LOG_LINES) {
        for (int i = 0; i + 1 < UI_CHAT_LOG_LINES; i++) {
            ashen_strlcpy(ui->chat_lines[i], ui->chat_lines[i + 1], 96u);
            ui->chat_colors[i] = ui->chat_colors[i + 1];
        }
        ui->chat_count = UI_CHAT_LOG_LINES - 1;
    }
    ashen_strlcpy(ui->chat_lines[ui->chat_count], text, 96u);
    ui->chat_colors[ui->chat_count] = col;
    ui->chat_count++;
}

void ui_set_banner(ui_state_t *ui, const char *text, uint32_t col, uint32_t now_ms) {
    if (!ui || !text) return;
    ashen_strlcpy(ui->status_banner, text, sizeof(ui->status_banner));
    ui->status_col = col;
    ui->status_until_ms = now_ms + 3500u;
}

static void text_edit_key(char *buf, size_t max_chars, const pal_event_t *ev, ui_state_t *ui) {
    size_t len = strlen(buf);
    if (ev->type == PAL_EV_KEY_DOWN) {
        if (ev->key == PAL_KEY_BACKSPACE) {
            if (len > 0u) buf[len - 1u] = '\0';
            return;
        }
        if (ev->key == PAL_KEY_DEL ||
            ((ev->modifiers & PAL_MOD_CTRL) && (ev->codepoint == 'u' || ev->codepoint == 'U'))) {
            buf[0] = '\0';
            return;
        }
    }
    if (ev->type == PAL_EV_TEXT && ev->codepoint >= 32u && ev->codepoint <= 126u) {
        if (len + 1u < max_chars) {
            buf[len] = (char)ev->codepoint;
            buf[len + 1u] = '\0';
            if (ui) ui->status_banner[0] = '\0';
        }
    }
}

static void trim_hero_name(char *name, size_t cap) {
    if (!name || cap == 0u) return;
    size_t i = 0u;
    while (name[i] == ' ' || name[i] == '\t') i++;
    if (i > 0u) memmove(name, name + i, strlen(name + i) + 1u);
    size_t len = strlen(name);
    while (len > 0u && (name[len - 1u] == ' ' || name[len - 1u] == '\t')) {
        name[--len] = '\0';
    }
}

static bool confirm_char_create(ui_state_t *ui, uint32_t now_ms) {
    trim_hero_name(ui->player_name, sizeof(ui->player_name));
    if (!ui->player_name[0]) {
        ui_set_banner(ui, "Please enter a Hero Name before saving!", ASHEN_RGB(255, 210, 95), now_ms);
        return false;
    }
    ui->status_banner[0] = '\0';
    ui->screen = (ui->char_return_screen == SCR_WORLD_SLOTS) ? SCR_WORLD_SLOTS : SCR_MAIN_MENU;
    if (ui->screen == SCR_WORLD_SLOTS) ui_refresh_world_slots(ui);
    return true;
}

static void roll_hero_name(ui_state_t *ui) {
    static const char *const k_names[12] = {
        "Vaelor", "Lyra", "Kaelen", "Seraphina",
        "Draven", "Sylvara", "Mordecai", "Isolde",
        "Alaric", "Vespera", "Theron", "Arden"
    };
    ui->name_roll_idx = (uint8_t)((ui->name_roll_idx + 1u) % 12u);
    if (strcmp(ui->player_name, k_names[ui->name_roll_idx]) == 0) {
        ui->name_roll_idx = (uint8_t)((ui->name_roll_idx + 1u) % 12u);
    }
    ui->status_banner[0] = '\0';
    ashen_strlcpy(ui->player_name, k_names[ui->name_roll_idx], sizeof(ui->player_name));
}

#define ASHEN_MENU_BOX_Y 10

void ui_render_menus(ascii_fb_t *fb, const ui_state_t *ui, uint32_t now_ms) {
    if (!fb || !ui) return;
    uint32_t bg = ASHEN_RGB(10, 9, 14);
    ascii_fb_clear(fb, '.', ASHEN_RGB(28, 22, 26), bg);

    int cols = fb->cols, rows = fb->rows;
    int bw = ASHEN_MIN(112, cols - 6);
    int bx = (cols - bw) / 2;
    int py = ASHEN_MENU_BOX_Y;
    int ph = ASHEN_MIN(32, rows - (ASHEN_MENU_BOX_Y + 3));

    static const char *const logo[8] = {
        " /######\\    /#######\\  ###    ###  #########  ####   ###      ########\\   #########   /######\\   ###        ####    ####   /#######\\",
        "/##/  \\##\\  /##/   \\##  ###    ###  ###//////  #####  ###      ###   \\##\\  ###//////  /##/  \\##\\  ###        #####  #####  /##/   \\##",
        "###    ###  ###\\        ###    ###  ###        ###### ###      ###    ###  ###        ###    ###  ###        ############  ###\\      ",
        "##########   \\######\\   ##########  #######    ### ######      ########/   #######    ##########  ###        ### #### ###   \\######\\ ",
        "###    ###        \\###  ###    ###  ###////    ###  #####      ###  \\##\\   ###////    ###    ###  ###        ###  ##  ###        \\###",
        "###    ###  ##\\    ###  ###    ###  ###        ###   ####      ###   \\##\\  ###        ###    ###  ###        ###      ###  ##\\    ###",
        "###    ###  \\########/  ###    ###  #########  ###    ###      ###    \\##  #########  ###    ###  #########  ###      ###  \\########/",
        "///    ///   ////////   ///    ///  /////////  ///    ///      ///     //  /////////  ///    ///  /////////  ///      ///   //////// "
    };
    int logo_w = (int)strlen(logo[0]);
    int lx = ASHEN_MAX(0, (cols - logo_w) / 2);

    /* Animated Rising Ash & Ember Particles Across Backdrop (excluding menu box & title band) */
    uint32_t tick_e = now_ms / 130u;
    for (int e = 0; e < 42; e++) {
        uint32_t h = (uint32_t)e * 2654435761u;
        int ex = (int)((h + tick_e / (2u + (h & 3u))) % (uint32_t)cols);
        int ey = (int)(((uint32_t)rows * 100u - tick_e - (h >> 8)) % (uint32_t)rows);
        if (ex >= bx && ex < bx + bw && ey >= py && ey < py + ph) continue;
        if (ex >= lx - 2 && ex < lx + logo_w + 2 && ey >= 1 && ey <= 8) continue;
        char ec = (e % 5 == 0) ? '*' : ((e % 2 == 0) ? '\'' : '.');
        uint32_t ecol = (e % 4 == 0) ? ASHEN_RGB(255, 130, 55) : ASHEN_RGB(125, 85, 70);
        ascii_fb_put(fb, ex, ey, (uint32_t)(uint8_t)ec, ecol, bg, (e % 4 == 0) ? 1u : 0u);
    }

    uint32_t pulse = (now_ms / 240u) & 3u;
    uint32_t sh_col = ASHEN_RGB(62, 22, 28);
    /* Pass 1: subtle cast depth shadow cleanly behind main glyphs */
    for (int i = 0; i < 7; i++) {
        const char *row_s = logo[i];
        for (int cx = 0; row_s[cx] != '\0'; cx++) {
            if (row_s[cx] != '#') continue;
            int sx = lx + cx + 1;
            int sy = 1 + i + 1;
            if (sx < cols && sy < py - 1) {
                ascii_fb_put(fb, sx, sy, (uint32_t)':', sh_col, bg, 0u);
            }
        }
    }
    /* Pass 2: sharp forged gold -> molten orange -> crimson letter faces */
    for (int i = 0; i < 8; i++) {
        const char *row_s = logo[i];
        int fl = (i < 7 && pulse == 1u) ? 10 : ((pulse == 3u) ? -10 : 0);
        uint32_t face_c = ASHEN_RGB(
            ASHEN_CLAMP(255 - i * 14 + fl, 145, 255),
            ASHEN_CLAMP(224 - i * 26 + fl / 2, 48, 255),
            ASHEN_CLAMP(132 - i * 14, 42, 160));
        uint32_t edge_c = ASHEN_RGB(
            ASHEN_CLAMP(188 - i * 12, 90, 220),
            ASHEN_CLAMP(108 - i * 9, 32, 140),
            ASHEN_CLAMP(74 - i * 4, 30, 100));
        for (int cx = 0; row_s[cx] != '\0'; cx++) {
            char ch = row_s[cx];
            if (ch == ' ') continue;
            bool is_edge = (ch == '/' || ch == '\\');
            ascii_fb_put(fb, lx + cx, 1 + i, (uint32_t)(uint8_t)ch, is_edge ? edge_c : face_c, bg, is_edge ? 0u : 1u);
        }
    }

    ascii_fb_draw_box(fb, bx, py, bw, ph, ASHEN_RGB(185, 95, 75), ASHEN_RGB(16, 14, 20), true, NULL);
    uint32_t pbg = ASHEN_RGB(16, 14, 20);

    if (ui->screen == SCR_MAIN_MENU) {
        static const char *items[6] = {
            "1. Play (Worlds & Save Slots)",
            "2. Character Creation (Name & Class)",
            "3. Find LAN Games",
            "4. Join Game by IP",
            "5. Host Co-op Game",
            "6. Exit Game"
        };
        ascii_fb_draw_text(fb, bx + 4, py + 2, bw - 8, "MAIN MENU:", ASHEN_RGB(245, 200, 125), pbg, 1u);
        for (int i = 0; i < 6; i++) {
            bool sel = (ui->menu_cursor == i);
            ascii_fb_draw_text(fb, bx + 6, py + 5 + i * 2, bw - 12, items[i],
                               sel ? ASHEN_RGB(255, 245, 175) : ASHEN_RGB(190, 185, 195),
                               sel ? ASHEN_RGB(56, 30, 38) : pbg, sel ? 1u : 0u);
        }
        char curc[160];
        const rpg_class_def_t *cd = rpg_get_class_def(ui->selected_class);
        snprintf(curc, sizeof(curc), "Active Hero: %s (%s)   |   World Slot %d [%s]",
                 ui->player_name, cd->name_en, ui->world_slot + 1,
                 sim_difficulty_name(ui->slot_diff[ui->world_slot]));
        ascii_fb_draw_text(fb, bx + 4, py + ph - 5, bw - 8, curc, ASHEN_RGB(145, 215, 255), pbg, 0u);
        ascii_fb_draw_text(fb, bx + 4, py + ph - 3, bw - 8, "[Up/Down/W/S] Navigate   [Enter/Click] Select   [F3] Performance", ASHEN_RGB(150, 145, 155), pbg, 0u);
    } else if (ui->screen == SCR_WORLD_SLOTS) {
        ascii_fb_draw_text(fb, bx + 4, py + 2, bw - 8, "REALM SAVE SLOTS & WORLD DIFFICULTY:", ASHEN_RGB(255, 215, 125), pbg, 1u);
        {
            char hline[96];
            snprintf(hline, sizeof(hline), "Active Hero: %s (%s)   |   [C] Customize Name & Class",
                     ui->player_name[0] ? ui->player_name : "Arden",
                     rpg_get_class_def(ui->selected_class)->name_en);
            ascii_fb_draw_text(fb, bx + 4, py + 3, bw - 8, hline, ASHEN_RGB(145, 225, 255), pbg, 0u);
        }
        for (int s = 0; s < SIM_MAX_WORLD_SLOTS; s++) {
            const sim_world_slot_info_t *inf = &ui->slot_info[s];
            world_difficulty_t sd = ui->slot_diff[s];
            bool sel = (ui->world_slot == s);
            uint32_t dcol = (sd == DIFF_CREATIVE) ? ASHEN_RGB(130, 255, 215) :
                            (sd == DIFF_NIGHTMARE ? ASHEN_RGB(255, 90, 90) :
                            (sd == DIFF_HARD ? ASHEN_RGB(255, 175, 85) :
                            (sd == DIFF_EASY ? ASHEN_RGB(145, 235, 145) : ASHEN_RGB(215, 220, 235))));
            int ry = py + 5 + s * 5;
            ascii_fb_fill_rect(fb, bx + 4, ry, bw - 8, 4, ' ', ASHEN_RGB(200, 200, 200), sel ? ASHEN_RGB(40, 32, 52) : ASHEN_RGB(22, 20, 28));
            char top[160], sub[160];
            if (inf->exists) {
                snprintf(top, sizeof(top), "%c SLOT %d [SAVED REALM]   |   Difficulty: %-10s   |   World #%08X",
                         sel ? '>' : ' ', s + 1, sim_difficulty_name(sd), (unsigned)inf->world_seed);
                if (inf->has_hero) {
                    snprintf(sub, sizeof(sub), "    Hero: %s (%s Lv.%u)   |   Loot: %s",
                             inf->hero_name, rpg_get_class_def((rpg_class_t)inf->hero_class)->name_en,
                             (unsigned)inf->hero_level, inf->loot_mode == 1 ? "Shared" : (inf->loot_mode == 2 ? "Round-Robin" : "Personal"));
                } else {
                    snprintf(sub, sizeof(sub), "    Loot: %s   |   Press [Enter] to enter as %s",
                             inf->loot_mode == 1 ? "Shared" : (inf->loot_mode == 2 ? "Round-Robin" : "Personal"),
                             ui->player_name);
                }
            } else {
                snprintf(top, sizeof(top), "%c SLOT %d [NEW REALM]     |   Difficulty: %-10s   |   Loot: %s",
                         sel ? '>' : ' ', s + 1, sim_difficulty_name(sd),
                         ui->host_loot_mode == 1 ? "Shared" : (ui->host_loot_mode == 2 ? "Round-Robin" : "Personal"));
                snprintf(sub, sizeof(sub), "    %s",
                         (sd == DIFF_CREATIVE) ? "Creative Mode: Sandbox forge, immortal powers & realm fast travel."
                                               : "Uncharted dark fantasy realm awaiting a hero.");
            }
            ascii_fb_draw_text(fb, bx + 5, ry + 1, bw - 10, top, sel ? dcol : ASHEN_RGB(190, 195, 205), sel ? ASHEN_RGB(40, 32, 52) : ASHEN_RGB(22, 20, 28), 1u);
            ascii_fb_draw_text(fb, bx + 5, ry + 2, bw - 10, sub, ASHEN_RGB(165, 175, 185), sel ? ASHEN_RGB(40, 32, 52) : ASHEN_RGB(22, 20, 28), 0u);
        }
        ascii_fb_draw_text(fb, bx + 4, py + ph - 5, bw - 8,
            "[Up/Down] Slot   [Left/Right/D] Difficulty (Easy/Normal/Hard/Nightmare/Creative)   [N] Reset",
            ASHEN_RGB(165, 225, 255), pbg, 0u);
        ascii_fb_draw_text(fb, bx + 4, py + ph - 3, bw - 8,
            "[Enter] Play Solo   [H] Host Co-op   [C] Hero/Name   [L] Loot   [Esc] Back",
            ASHEN_RGB(165, 245, 175), pbg, 1u);
    } else if (ui->screen == SCR_CHAR_CREATE) {
        ascii_fb_draw_text(fb, bx + 4, py + 2, bw - 8, "CREATE YOUR HERO (Name & Starting Class):", ASHEN_RGB(255, 215, 125), pbg, 1u);
        int left_w = bw - 41;
        ascii_fb_fill_rect(fb, bx + 4, py + 4, left_w, 1, ' ', ASHEN_RGB(255, 255, 210), ASHEN_RGB(38, 30, 52));
        char nb[64];
        if (ui->player_name[0]) {
            snprintf(nb, sizeof(nb), "Hero Name: %s_", ui->player_name);
        } else {
            snprintf(nb, sizeof(nb), "Hero Name: <type name>_");
        }
        ascii_fb_draw_text(fb, bx + 5, py + 4, left_w - 22, nb,
                           ui->player_name[0] ? ASHEN_RGB(255, 255, 200) : ASHEN_RGB(175, 165, 195),
                           ASHEN_RGB(38, 30, 52), 1u);
        ascii_fb_draw_text(fb, bx + 4 + left_w - 20, py + 4, 10, "[Del]Clr", ASHEN_RGB(255, 185, 145), ASHEN_RGB(56, 36, 48), 0u);
        ascii_fb_draw_text(fb, bx + 4 + left_w - 10, py + 4, 10, "[F2]Roll", ASHEN_RGB(155, 225, 255), ASHEN_RGB(32, 46, 62), 0u);
        ascii_fb_draw_text(fb, bx + 4, py + 5, left_w,
                           "Type letters directly to choose your name   |   [F4] New Save Identity",
                           ASHEN_RGB(155, 150, 175), pbg, 0u);
        ascii_fb_draw_text(fb, bx + 4, py + 7, left_w, "Choose Starting Class ([Up/Down] or Click):", ASHEN_RGB(185, 225, 255), pbg, 1u);
        for (int c = 0; c < CLASS_COUNT; c++) {
            const rpg_class_def_t *cd = rpg_get_class_def((rpg_class_t)c);
            bool sel = ((int)ui->selected_class == c);
            char cl[128];
            snprintf(cl, sizeof(cl), "%c %-11s | %-24s | S:%2d A:%2d I:%2d V:%2d D:%2d",
                     sel ? '>' : ' ', cd->name_en, cd->weapon_label,
                     cd->base_attrs[ATTR_STR], cd->base_attrs[ATTR_AGI], cd->base_attrs[ATTR_INT],
                     cd->base_attrs[ATTR_VIT], cd->base_attrs[ATTR_DEF]);
            ascii_fb_draw_text(fb, bx + 4, py + 9 + c * 2, left_w, cl,
                               sel ? ASHEN_RGB(255, 255, 255) : cd->color_rgb,
                               sel ? ASHEN_RGB(50, 38, 60) : pbg, sel ? 1u : 0u);
        }

        /* Animated Live ASCII Hero Showcase Box */
        const rpg_class_def_t *scd = rpg_get_class_def(ui->selected_class);
        int pvx = bx + bw - 36;
        int pvy = py + 4;
        int pvw = 32;
        int pvh = ph - 9;
        uint32_t sbg = ASHEN_RGB(18, 16, 26);
        ascii_fb_draw_box(fb, pvx, pvy, pvw, pvh, scd->color_rgb, sbg, false, "Hero Preview");
        ascii_fb_fill_rect(fb, pvx + 2, pvy + 2, pvw - 4, 9, '.', ASHEN_RGB(48, 44, 62), ASHEN_RGB(14, 14, 22));
        ui_draw_hero_rig(fb, pvx + pvw / 2, pvy + 8, pvx + 2, pvy + 2, pvw - 4, 9,
                         ui->selected_class, scd->color_rgb, 0u, 0u, 1.0f, 0.0f, now_ms, true, true);
        ascii_fb_draw_text(fb, pvx + 2, pvy + 12, pvw - 4, scd->name_en, scd->color_rgb, sbg, 1u);
        for (int sk = 0; sk < RPG_CLASS_SKILLS && (pvy + 14 + sk) < (pvy + pvh - 1); sk++) {
            char skl[48];
            snprintf(skl, sizeof(skl), "%s %s", (sk == RPG_PASSIVE_SLOT) ? "[P]" : "*", scd->skills[sk].name_en);
            ascii_fb_draw_text(fb, pvx + 2, pvy + 14 + sk, pvw - 4, skl, scd->skills[sk].color_rgb, sbg, 0u);
        }

        ascii_fb_draw_text(fb, bx + 4, py + ph - 3, bw - 8, "[Enter] Save Hero & Back   [Del] Clear Name   [F2] Random Name   [Esc] Cancel", ASHEN_RGB(175, 240, 175), pbg, 1u);
    } else if (ui->screen == SCR_SERVER_BROWSER) {
        ascii_fb_draw_text(fb, bx + 4, py + 2, bw - 8, "LOCAL NETWORK GAMES ([R] Scan, [Enter] Join):", ASHEN_RGB(145, 225, 255), pbg, 1u);
        if (ui->discovered_count == 0) {
            ascii_fb_draw_text(fb, bx + 6, py + 6, bw - 12, "No local games found yet. Press [R] to scan again or Join by IP.", ASHEN_RGB(190, 185, 175), pbg, 0u);
        } else {
            for (int i = 0; i < ui->discovered_count && i < 10; i++) {
                const net_discovered_server_t *ds = &ui->discovered[i];
                char abuf[64], line[160];
                pal_addr_format(&ds->addr, abuf, sizeof(abuf));
                bool sel = (ui->list_cursor == i);
                snprintf(line, sizeof(line), "%c %-24s | %-28s | %u/%u | Ping:%ums",
                         sel ? '>' : ' ', ds->name, abuf, (unsigned)ds->players, (unsigned)ds->max_players, (unsigned)ds->ping_ms);
                ascii_fb_draw_text(fb, bx + 4, py + 5 + i * 2, bw - 8, line,
                                   sel ? ASHEN_RGB(255, 245, 165) : ASHEN_RGB(200, 225, 210),
                                   sel ? ASHEN_RGB(48, 38, 58) : pbg, sel ? 1u : 0u);
            }
        }
        ascii_fb_draw_text(fb, bx + 4, py + ph - 3, bw - 8, "[R] Refresh LAN   [Enter] Connect Selected   [Esc] Back", ASHEN_RGB(165, 165, 180), pbg, 0u);
    } else if (ui->screen == SCR_DIRECT_CONNECT) {
        ascii_fb_draw_text(fb, bx + 4, py + 2, bw - 8, "JOIN GAME BY ADDRESS:", ASHEN_RGB(145, 225, 255), pbg, 1u);
        char l0[128], l1[48], l2[96];
        snprintf(l0, sizeof(l0), "  Host / IP Address: %s%s", ui->connect_host, ui->edit_field == 0 ? "_" : "");
        snprintf(l1, sizeof(l1), "  Port (default 44777): %s%s", ui->connect_port_str, ui->edit_field == 1 ? "_" : "");
        snprintf(l2, sizeof(l2), "  Connection Mode ([Space]): %s", ui->connect_use_tcp ? "TCP (Reliable Stream)" : "UDP (Low Latency)");
        ascii_fb_draw_text(fb, bx + 4, py + 6,  bw - 8, l0, ui->edit_field == 0 ? ASHEN_RGB(255, 245, 175) : ASHEN_RGB(210, 210, 220), ui->edit_field == 0 ? ASHEN_RGB(45, 36, 56) : pbg, 1u);
        ascii_fb_draw_text(fb, bx + 4, py + 9,  bw - 8, l1, ui->edit_field == 1 ? ASHEN_RGB(255, 245, 175) : ASHEN_RGB(210, 210, 220), ui->edit_field == 1 ? ASHEN_RGB(45, 36, 56) : pbg, 1u);
        ascii_fb_draw_text(fb, bx + 4, py + 12, bw - 8, l2, ASHEN_RGB(145, 245, 185), pbg, 1u);
        ascii_fb_draw_text(fb, bx + 4, py + ph - 3, bw - 8, "[Tab] Switch Field   [Space] UDP/TCP   [Enter] Connect   [Esc] Back", ASHEN_RGB(175, 175, 190), pbg, 0u);
    } else if (ui->screen == SCR_HOST_SETUP) {
        ascii_fb_draw_text(fb, bx + 4, py + 2, bw - 8, "HOST CO-OP GAME:", ASHEN_RGB(255, 195, 105), pbg, 1u);
        char l0[72], l1[64], l2[64], l3[96];
        snprintf(l0, sizeof(l0), "  Room Name: %s_", ui->host_name);
        snprintf(l1, sizeof(l1), "  Port: %s (LAN & Direct IP Ready)", ui->connect_port_str);
        snprintf(l2, sizeof(l2), "  Loot Mode ([Space]): %s", ui->host_loot_mode == 0 ? "Personal" : (ui->host_loot_mode == 1 ? "Shared" : "Round-Robin"));
        snprintf(l3, sizeof(l3), "  Save Slot ([Tab]): Slot %d   |   World Difficulty ([Up/Down]): %s",
                 ui->world_slot + 1, sim_difficulty_name(ui->slot_diff[ui->world_slot]));
        ascii_fb_draw_text(fb, bx + 4, py + 6,  bw - 8, l0, ASHEN_RGB(255, 245, 175), pbg, 1u);
        ascii_fb_draw_text(fb, bx + 4, py + 9,  bw - 8, l1, ASHEN_RGB(185, 225, 255), pbg, 0u);
        ascii_fb_draw_text(fb, bx + 4, py + 12, bw - 8, l2, ASHEN_RGB(145, 245, 175), pbg, 1u);
        ascii_fb_draw_text(fb, bx + 4, py + 15, bw - 8, l3, ASHEN_RGB(255, 215, 125), pbg, 1u);
        ascii_fb_draw_text(fb, bx + 4, py + ph - 3, bw - 8, "[Tab] Slot   [Up/Down] Difficulty   [Space] Loot   [Enter] Start Co-op   [Esc] Back", ASHEN_RGB(175, 245, 175), pbg, 1u);
    }

    if (ui->status_banner[0] && now_ms < ui->status_until_ms) {
        int sb_y = (ui->screen == SCR_CHAR_CREATE || ui->screen == SCR_WORLD_SLOTS) ? (py + ph - 4) : (py + ph - 7);
        ascii_fb_draw_text(fb, bx + 4, sb_y, bw - 8, ui->status_banner, ui->status_col, pbg, 1u);
    }
}

bool ui_handle_menu_event(ui_state_t *ui, const pal_event_t *ev, uint32_t now_ms, int *out_action) {
    if (out_action) *out_action = 0;
    if (!ui || !ev) return false;

    if (ui->screen == SCR_MAIN_MENU) {
        if (ev->type == PAL_EV_MOUSE_DOWN && ev->button == PAL_BTN_LEFT) {
            int row = ev->mouse_y / ASHEN_CELL_H;
            int first_row = ASHEN_MENU_BOX_Y + 5;
            if (row >= first_row && row <= first_row + 10 && ((row - first_row) % 2) == 0) {
                int idx = (row - first_row) / 2;
                ui->menu_cursor = idx;
                switch (idx) {
                    case 0: ui->screen = SCR_WORLD_SLOTS; ui_refresh_world_slots(ui); break;
                    case 1:
                        ashen_strlcpy(ui->prev_player_name, ui->player_name, sizeof(ui->prev_player_name));
                        ui->char_return_screen = SCR_MAIN_MENU;
                        ui->screen = SCR_CHAR_CREATE;
                        break;
                    case 2: ui->screen = SCR_SERVER_BROWSER; if (out_action) *out_action = 5; break;
                    case 3: ui->screen = SCR_DIRECT_CONNECT; ui->edit_field = 0; break;
                    case 4: ui->screen = SCR_HOST_SETUP; ui_refresh_world_slots(ui); break;
                    case 5: if (out_action) *out_action = 4; break;
                }
                return true;
            }
        }
        if (ev->type == PAL_EV_KEY_DOWN) {
            if (ev->key == PAL_KEY_UP || ev->codepoint == 'w' || ev->codepoint == 'W') {
                ui->menu_cursor = (ui->menu_cursor + 5) % 6;
            } else if (ev->key == PAL_KEY_DOWN || ev->codepoint == 's' || ev->codepoint == 'S') {
                ui->menu_cursor = (ui->menu_cursor + 1) % 6;
            } else if (ev->key == PAL_KEY_ENTER) {
                switch (ui->menu_cursor) {
                    case 0: ui->screen = SCR_WORLD_SLOTS; ui_refresh_world_slots(ui); break;
                    case 1:
                        ashen_strlcpy(ui->prev_player_name, ui->player_name, sizeof(ui->prev_player_name));
                        ui->char_return_screen = SCR_MAIN_MENU;
                        ui->screen = SCR_CHAR_CREATE;
                        break;
                    case 2: ui->screen = SCR_SERVER_BROWSER; if (out_action) *out_action = 5; break;
                    case 3: ui->screen = SCR_DIRECT_CONNECT; ui->edit_field = 0; break;
                    case 4: ui->screen = SCR_HOST_SETUP; ui_refresh_world_slots(ui); break;
                    case 5: if (out_action) *out_action = 4; break;
                }
            }
        }
        return true;
    }

    if (ev->type == PAL_EV_KEY_DOWN && ev->key == PAL_KEY_ESC) {
        if (ui->screen == SCR_CHAR_CREATE) {
            if (!ui->player_name[0]) {
                ashen_strlcpy(ui->player_name, ui->prev_player_name[0] ? ui->prev_player_name : "Arden", sizeof(ui->player_name));
            }
            ui->screen = (ui->char_return_screen == SCR_WORLD_SLOTS) ? SCR_WORLD_SLOTS : SCR_MAIN_MENU;
            if (ui->screen == SCR_WORLD_SLOTS) ui_refresh_world_slots(ui);
        } else {
            ui->screen = SCR_MAIN_MENU;
        }
        return true;
    }

    if (ui->screen == SCR_WORLD_SLOTS) {
        if (ev->type == PAL_EV_MOUSE_DOWN && ev->button == PAL_BTN_LEFT) {
            int row = ev->mouse_y / ASHEN_CELL_H;
            if (row == ASHEN_MENU_BOX_Y + 3) {
                ashen_strlcpy(ui->prev_player_name, ui->player_name, sizeof(ui->prev_player_name));
                ui->char_return_screen = SCR_WORLD_SLOTS;
                ui->screen = SCR_CHAR_CREATE;
                return true;
            }
            for (int s = 0; s < SIM_MAX_WORLD_SLOTS; s++) {
                int ry = ASHEN_MENU_BOX_Y + 5 + s * 5;
                if (row >= ry && row < ry + 4) { ui->world_slot = s; return true; }
            }
        }
        if (ev->type == PAL_EV_KEY_DOWN) {
            if (ev->key == PAL_KEY_UP || ev->codepoint == 'w' || ev->codepoint == 'W') {
                ui->world_slot = (ui->world_slot + SIM_MAX_WORLD_SLOTS - 1) % SIM_MAX_WORLD_SLOTS;
            } else if (ev->key == PAL_KEY_DOWN || ev->codepoint == 's' || ev->codepoint == 'S') {
                ui->world_slot = (ui->world_slot + 1) % SIM_MAX_WORLD_SLOTS;
            } else if (ev->codepoint == 'c' || ev->codepoint == 'C') {
                ashen_strlcpy(ui->prev_player_name, ui->player_name, sizeof(ui->prev_player_name));
                ui->char_return_screen = SCR_WORLD_SLOTS;
                ui->screen = SCR_CHAR_CREATE;
                return true;
            } else if (ev->key == PAL_KEY_RIGHT || ev->codepoint == 'd' || ev->codepoint == 'D') {
                ui->slot_diff[ui->world_slot] = (world_difficulty_t)(((int)ui->slot_diff[ui->world_slot] + 1) % DIFF_COUNT);
                ui->slot_diff_dirty[ui->world_slot] = true;
                if (ui->slot_info[ui->world_slot].exists) {
                    sim_set_world_slot_difficulty(ui->base_save_dir, ui->world_slot, ui->slot_diff[ui->world_slot]);
                }
            } else if (ev->key == PAL_KEY_LEFT) {
                ui->slot_diff[ui->world_slot] = (world_difficulty_t)(((int)ui->slot_diff[ui->world_slot] + DIFF_COUNT - 1) % DIFF_COUNT);
                ui->slot_diff_dirty[ui->world_slot] = true;
                if (ui->slot_info[ui->world_slot].exists) {
                    sim_set_world_slot_difficulty(ui->base_save_dir, ui->world_slot, ui->slot_diff[ui->world_slot]);
                }
            } else if (ev->codepoint == 'l' || ev->codepoint == 'L' || ev->key == PAL_KEY_SPACE) {
                ui->host_loot_mode = (uint8_t)((ui->host_loot_mode + 1u) % LOOT_MODE_COUNT);
            } else if (ev->codepoint == 'n' || ev->codepoint == 'N') {
                sim_reset_world_slot(ui->base_save_dir, ui->world_slot);
                ui->slot_diff_dirty[ui->world_slot] = false;
                ui_refresh_world_slots(ui);
                ui_set_banner(ui, "Cleared selected save slot.", 0xFFCC88u, now_ms);
            } else if (ev->key == PAL_KEY_ENTER) {
                if (out_action) *out_action = 1;
            } else if (ev->codepoint == 'h' || ev->codepoint == 'H') {
                if (out_action) *out_action = 2;
            }
        }
        return true;
    }

    if (ui->screen == SCR_CHAR_CREATE) {
        if (ev->type == PAL_EV_MOUSE_DOWN && ev->button == PAL_BTN_LEFT) {
            int vw = 1280, vh = 720;
            pal_video_get_size(&vw, &vh);
            int cols = vw / ASHEN_CELL_W;
            int rows = vh / ASHEN_CELL_H;
            int bw = ASHEN_MIN(112, cols - 6);
            int bx = (cols - bw) / 2;
            int left_w = bw - 41;
            int py = ASHEN_MENU_BOX_Y;
            int ph = ASHEN_MIN(32, rows - (ASHEN_MENU_BOX_Y + 3));
            int col = ev->mouse_x / ASHEN_CELL_W;
            int row = ev->mouse_y / ASHEN_CELL_H;
            if (row == py + 4) {
                if (col >= bx + 4 + left_w - 20 && col < bx + 4 + left_w - 10) {
                    ui->player_name[0] = '\0';
                } else if (col >= bx + 4 + left_w - 10 && col < bx + 4 + left_w) {
                    roll_hero_name(ui);
                }
                return true;
            }
            for (int c = 0; c < CLASS_COUNT; c++) {
                if (row == py + 9 + c * 2 && col >= bx + 4 && col < bx + 4 + left_w) {
                    ui->selected_class = (rpg_class_t)c;
                    return true;
                }
            }
            if (row == py + ph - 3 && col >= bx + 4 && col < bx + 32) {
                (void)confirm_char_create(ui, now_ms);
                return true;
            }
        }
        if (ev->type == PAL_EV_KEY_DOWN) {
            if (ev->key == PAL_KEY_UP) {
                ui->selected_class = (rpg_class_t)(((int)ui->selected_class + CLASS_COUNT - 1) % CLASS_COUNT);
            } else if (ev->key == PAL_KEY_DOWN) {
                ui->selected_class = (rpg_class_t)(((int)ui->selected_class + 1) % CLASS_COUNT);
            } else if (ev->key == PAL_KEY_F2) {
                roll_hero_name(ui);
            } else if (ev->key == PAL_KEY_F4) {
                ashen_rng_t nr;
                ashen_rng_seed(&nr, pal_now_ns() ^ ((uint64_t)now_ms * 2654435761ULL));
                ui->char_uuid = ashen_rng_next_u64(&nr) | 1ULL;
                ui_set_banner(ui, "Created fresh Hero Identity for new save progression.", ASHEN_RGB(145, 245, 195), now_ms);
            } else if (ev->key == PAL_KEY_ENTER) {
                (void)confirm_char_create(ui, now_ms);
                return true;
            }
        }
        text_edit_key(ui->player_name, sizeof(ui->player_name), ev, ui);
    } else if (ui->screen == SCR_SERVER_BROWSER) {
        if (ev->type == PAL_EV_KEY_DOWN) {
            if (ev->codepoint == 'r' || ev->codepoint == 'R') {
                if (out_action) *out_action = 5;
            } else if (ev->key == PAL_KEY_UP && ui->discovered_count > 0) {
                ui->list_cursor = (ui->list_cursor + ui->discovered_count - 1) % ui->discovered_count;
            } else if (ev->key == PAL_KEY_DOWN && ui->discovered_count > 0) {
                ui->list_cursor = (ui->list_cursor + 1) % ui->discovered_count;
            } else if (ev->key == PAL_KEY_ENTER && ui->list_cursor < ui->discovered_count) {
                char abuf[64];
                pal_addr_format(&ui->discovered[ui->list_cursor].addr, abuf, sizeof(abuf));
                /* Strip :port (and optional [ ] around IPv6) into connect_host */
                ashen_strlcpy(ui->connect_host, abuf, sizeof(ui->connect_host));
                char *c = strrchr(ui->connect_host, ':');
                if (c) *c = '\0';
                if (ui->connect_host[0] == '[') {
                    size_t hl = strlen(ui->connect_host);
                    if (hl >= 2u && ui->connect_host[hl - 1u] == ']') ui->connect_host[hl - 1u] = '\0';
                    memmove(ui->connect_host, ui->connect_host + 1, strlen(ui->connect_host + 1) + 1u);
                }
                snprintf(ui->connect_port_str, sizeof(ui->connect_port_str), "%u", (unsigned)ui->discovered[ui->list_cursor].port);
                ui->connect_use_tcp = false;
                if (out_action) *out_action = 3;
            }
        }
    } else if (ui->screen == SCR_DIRECT_CONNECT) {
        if (ev->type == PAL_EV_KEY_DOWN) {
            if (ev->key == PAL_KEY_TAB) { ui->edit_field = (ui->edit_field + 1) % 2; return true; }
            if (ev->key == PAL_KEY_SPACE) { ui->connect_use_tcp = !ui->connect_use_tcp; return true; }
            if (ev->key == PAL_KEY_ENTER) { if (out_action) *out_action = 3; return true; }
        }
        if (ev->type == PAL_EV_TEXT && (ev->key == PAL_KEY_SPACE || ev->codepoint == ' ')) return true;
        if (ui->edit_field == 0) text_edit_key(ui->connect_host, sizeof(ui->connect_host), ev, NULL);
        else text_edit_key(ui->connect_port_str, sizeof(ui->connect_port_str), ev, NULL);
    } else if (ui->screen == SCR_HOST_SETUP) {
        if (ev->type == PAL_EV_KEY_DOWN) {
            if (ev->key == PAL_KEY_SPACE) { ui->host_loot_mode = (uint8_t)((ui->host_loot_mode + 1u) % LOOT_MODE_COUNT); return true; }
            if (ev->key == PAL_KEY_TAB) { ui->world_slot = (ui->world_slot + 1) % SIM_MAX_WORLD_SLOTS; return true; }
            if ((ev->codepoint == 'd' || ev->codepoint == 'D') && ev->key != PAL_KEY_BACKSPACE) {
                /* Only cycle diff when pressing 'd' while using Shift or Tab-focus? Wait: room name uses letters! Use F1/F2 or Up/Down in HOST_SETUP! */
            }
            if (ev->key == PAL_KEY_UP || ev->key == PAL_KEY_DOWN) {
                int delta = (ev->key == PAL_KEY_DOWN) ? 1 : (DIFF_COUNT - 1);
                ui->slot_diff[ui->world_slot] = (world_difficulty_t)(((int)ui->slot_diff[ui->world_slot] + delta) % DIFF_COUNT);
                ui->slot_diff_dirty[ui->world_slot] = true;
                if (ui->slot_info[ui->world_slot].exists) {
                    sim_set_world_slot_difficulty(ui->base_save_dir, ui->world_slot, ui->slot_diff[ui->world_slot]);
                }
                return true;
            }
            if (ev->key == PAL_KEY_ENTER) { if (out_action) *out_action = 2; return true; }
        }
        if (ev->type == PAL_EV_TEXT && (ev->key == PAL_KEY_SPACE || ev->codepoint == ' ')) return true;
        text_edit_key(ui->host_name, sizeof(ui->host_name), ev, NULL);
    }
    (void)now_ms;
    return true;
}

bool ui_handle_game_modal_event(ui_state_t *ui, const pal_event_t *ev,
                                rpg_action_t *out_act, int32_t *out_a0, int32_t *out_a1,
                                party_cmd_t *out_pcmd, uint32_t *out_parg,
                                trade_cmd_t *out_tcmd, uint32_t *out_ta0,
                                bool *out_send_chat, char *out_chat_text,
                                bool *out_disconnect) {
    *out_act = (rpg_action_t)0; *out_a0 = 0; *out_a1 = 0;
    *out_pcmd = (party_cmd_t)0; *out_parg = 0u;
    *out_tcmd = (trade_cmd_t)0; *out_ta0 = 0u;
    *out_send_chat = false;
    *out_disconnect = false;

    if (ui->chat_typing) {
        if (ev->type == PAL_EV_KEY_DOWN) {
            if (ev->key == PAL_KEY_ESC) { ui->chat_typing = false; return true; }
            if (ev->key == PAL_KEY_ENTER) {
                ui->chat_typing = false;
                if (ui->chat_input[0]) {
                    ashen_strlcpy(out_chat_text, ui->chat_input, 80u);
                    ui->chat_input[0] = '\0';
                    ui->chat_input_len = 0;
                    *out_send_chat = true;
                }
                return true;
            }
        }
        text_edit_key(ui->chat_input, sizeof(ui->chat_input), ev, NULL);
        return true;
    }

    if (ui->modal == MODAL_DEATH && ev->type == PAL_EV_KEY_DOWN && ev->key == PAL_KEY_ENTER) {
        *out_act = RACT_RESPAWN;
        ui->modal = MODAL_NONE;
        return true;
    }

    if (ui->modal == MODAL_VICTORY && ev->type == PAL_EV_KEY_DOWN) {
        if (ev->key == PAL_KEY_ENTER || ev->key == PAL_KEY_ESC) {
            ui->modal = MODAL_NONE;
            ui_push_chat(ui, "Ascension unlocked! Explore all realms in the endgame.", 0x66FFAAu);
            return true;
        }
        if (ev->codepoint == 'q' || ev->codepoint == 'Q') { *out_disconnect = true; return true; }
        return true;
    }

    if (ui->modal == MODAL_NONE) return false;
    if (ev->type != PAL_EV_KEY_DOWN) return false;

    if (ev->key == PAL_KEY_ESC) { ui->modal = MODAL_NONE; return true; }

    if (ui->modal == MODAL_INVENTORY) {
        if (ev->key == PAL_KEY_UP && ui->my_sheet.inv_count > 0u) {
            ui->list_cursor = (ui->list_cursor + ui->my_sheet.inv_count - 1) % ui->my_sheet.inv_count;
        } else if (ev->key == PAL_KEY_DOWN && ui->my_sheet.inv_count > 0u) {
            ui->list_cursor = (ui->list_cursor + 1) % ui->my_sheet.inv_count;
        } else if ((ev->key == PAL_KEY_ENTER || ev->codepoint == 'e' || ev->codepoint == 'E') &&
                   ui->list_cursor < (int)ui->my_sheet.inv_count) {
            const rpg_item_t *it = &ui->my_sheet.inventory[ui->list_cursor];
            *out_act = (it->kind == IKIND_CONSUMABLE) ? RACT_USE_ITEM : RACT_EQUIP_ITEM;
            *out_a0 = ui->list_cursor;
        } else if ((ev->codepoint == 'u' || ev->codepoint == 'U') && ui->list_cursor < (int)ui->my_sheet.inv_count) {
            *out_act = RACT_UPGRADE_GEAR;
            *out_a0 = ui->list_cursor;
        } else if ((ev->codepoint == 'n' || ev->codepoint == 'N') && ui->list_cursor < (int)ui->my_sheet.inv_count) {
            *out_act = RACT_ENCHANT_GEAR;
            *out_a0 = ui->list_cursor;
            *out_a1 = DMG_FIRE;
        }
        return true;
    }

    if (ui->modal == MODAL_CHARACTER) {
        if (ev->codepoint >= '1' && ev->codepoint <= '8') {
            *out_act = RACT_ALLOC_ATTR;
            *out_a0 = (int32_t)(ev->codepoint - '1');
        } else if (ev->key == PAL_KEY_UP) {
            ui->class_cursor = (ui->class_cursor + CLASS_COUNT - 1) % CLASS_COUNT;
        } else if (ev->key == PAL_KEY_DOWN) {
            ui->class_cursor = (ui->class_cursor + 1) % CLASS_COUNT;
        } else if (ev->key == PAL_KEY_ENTER || ev->codepoint == 'c' || ev->codepoint == 'C') {
            *out_act = RACT_REPROFILE_CLASS;
            *out_a0 = (int32_t)ui->class_cursor;
        } else if (ev->codepoint == 'r' || ev->codepoint == 'R' || ev->key == PAL_KEY_BACKSPACE) {
            *out_act = RACT_RESPEC_ATTRS;
        } else if (ev->key >= PAL_KEY_F1 && ev->key <= PAL_KEY_F6) {
            *out_act = RACT_SWITCH_CLASS;
            *out_a0 = (int32_t)(ev->key - PAL_KEY_F1);
        }
        return true;
    }

    if (ui->modal == MODAL_SHOP_CRAFT) {
        if (ev->codepoint >= '1' && ev->codepoint <= '6') {
            *out_act = RACT_SHOP_BUY;
            *out_a0 = (int32_t)(ev->codepoint - '1');
        } else if (ev->key >= PAL_KEY_F1 && ev->key <= PAL_KEY_F8) {
            *out_act = RACT_CRAFT_RECIPE;
            *out_a0 = (int32_t)(ev->key - PAL_KEY_F1);
        }
        return true;
    }

    if (ui->modal == MODAL_CREATIVE) {
        if (ev->codepoint == '0') {
            *out_act = RACT_CREATIVE_TOGGLE_GOD;
        } else if (ev->codepoint >= '1' && ev->codepoint <= '9') {
            *out_act = RACT_CREATIVE_SPAWN;
            *out_a0 = (int32_t)(ev->codepoint - '1');
        } else if (ev->codepoint == 'm' || ev->codepoint == 'M' || ev->codepoint == 'b' || ev->codepoint == 'B') {
            *out_act = RACT_CREATIVE_SPAWN;
            *out_a0 = 9;
        } else if (ev->key == PAL_KEY_LEFT || ev->key == PAL_KEY_UP) {
            ui->creative_region_cursor = (ui->creative_region_cursor + REGION_COUNT - 1) % REGION_COUNT;
        } else if (ev->key == PAL_KEY_RIGHT || ev->key == PAL_KEY_DOWN) {
            ui->creative_region_cursor = (ui->creative_region_cursor + 1) % REGION_COUNT;
        } else if (ev->codepoint == 't' || ev->codepoint == 'T' || ev->key == PAL_KEY_ENTER) {
            *out_act = RACT_CREATIVE_TELEPORT;
            *out_a0 = (int32_t)ui->creative_region_cursor;
        } else if (ev->codepoint == 'v' || ev->codepoint == 'V') {
            ui->modal = MODAL_NONE;
        }
        return true;
    }

    if (ui->modal == MODAL_PARTY_TRADE) {
        uint32_t near_pid = 0u;
        for (uint8_t i = 0u; i < ui->snap.n_players; i++) {
            if (ui->snap.players[i].player_id != ui->my_player_id) {
                near_pid = ui->snap.players[i].player_id;
                break;
            }
        }
        switch (ev->codepoint) {
            case '1': *out_pcmd = PCMD_CREATE; break;
            case '2': *out_pcmd = PCMD_INVITE; *out_parg = near_pid; break;
            case '3': *out_pcmd = PCMD_ACCEPT; break;
            case '4': *out_pcmd = PCMD_LEAVE;  break;
            case '5': *out_pcmd = PCMD_REVIVE_ALLY; *out_parg = near_pid; break;
            case '6': *out_tcmd = TCMD_REQUEST; *out_ta0 = near_pid; break;
            case '7': *out_tcmd = TCMD_ADD_ITEM; *out_ta0 = (uint32_t)ui->list_cursor; break;
            case '8': *out_tcmd = TCMD_CONFIRM; break;
            default: break;
        }
        return true;
    }

    if (ui->modal == MODAL_PAUSE) {
        if (ev->key == PAL_KEY_ENTER || ev->codepoint == 's' || ev->codepoint == 'S') { *out_act = RACT_SAVE_NOW; }
        else if (ev->codepoint == 'o' || ev->codepoint == 'O') { *out_act = RACT_TOGGLE_COOP_HOST; }
        else if (ev->codepoint == 'd' || ev->codepoint == 'D') {
            *out_act = RACT_SET_DIFFICULTY;
            *out_a0 = (int32_t)((ui->snap.difficulty + 1u) % DIFF_COUNT);
        } else if (ev->codepoint == 'm' || ev->codepoint == 'M') { ui->sound_enabled = !ui->sound_enabled; }
        else if (ev->codepoint == 'l' || ev->codepoint == 'L') {
            *out_act = RACT_SET_LOOT_MODE;
            *out_a0 = (int32_t)((ui->snap.loot_mode + 1u) % LOOT_MODE_COUNT);
        } else if (ev->codepoint == 'q' || ev->codepoint == 'Q') {
            *out_act = RACT_SAVE_NOW;
            *out_disconnect = true;
        }
        return true;
    }

    return true;
}
