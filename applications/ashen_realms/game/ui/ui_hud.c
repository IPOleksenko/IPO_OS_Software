#include "ui.h"
#include <stdio.h>
#include <string.h>

static void render_minimap(ascii_fb_t *fb, const ui_state_t *ui, int mx, int my, int mw, int mh) {
    ascii_fb_draw_box(fb, mx, my, mw, mh, ASHEN_RGB(165, 145, 110), ASHEN_RGB(14, 14, 18), false, "Minimap");
    const world_region_t *reg = &ui->view_region;
    const uint8_t *fog = ui->fog_vis[reg->id];
    int inner_w = mw - 2, inner_h = mh - 2;
    if (inner_w <= 0 || inner_h <= 0) return;

    for (int ry = 0; ry < inner_h; ry++) {
        int ty = (ry * WORLD_MAP_H) / inner_h;
        for (int rx = 0; rx < inner_w; rx++) {
            int tx = (rx * WORLD_MAP_W) / inner_w;
            uint8_t v = fog[ty * WORLD_MAP_W + tx];
            char ch = ' ';
            uint32_t col = ASHEN_RGB(18, 18, 24);
            if (v > 0u) {
                const world_tile_t *t = &reg->tiles[ty * WORLD_MAP_W + tx];
                if (t->kind == TILE_WALL || t->kind == TILE_TREE || t->kind == TILE_PILLAR) {
                    ch = '#'; col = ASHEN_RGB(105, 98, 92);
                } else if (t->kind == TILE_LAVA) {
                    ch = '~'; col = ASHEN_RGB(220, 85, 35);
                } else if (t->kind == TILE_WATER || t->kind == TILE_SWAMP_MIRE) {
                    ch = '~'; col = ASHEN_RGB(60, 115, 180);
                } else {
                    ch = '.'; col = (v == 2u) ? ASHEN_RGB(78, 82, 72) : ASHEN_RGB(42, 46, 44);
                }
            }
            ascii_fb_put(fb, mx + 1 + rx, my + 1 + ry, (uint32_t)(uint8_t)ch, col, ASHEN_RGB(14, 14, 18), 0u);
        }
    }

    for (uint8_t oi = 0u; oi < reg->obj_count; oi++) {
        if (reg->objs[oi].kind == OBJ_PORTAL) {
            int rx = ((int)reg->objs[oi].x * inner_w) / WORLD_MAP_W;
            int ry = ((int)reg->objs[oi].y * inner_h) / WORLD_MAP_H;
            ascii_fb_put(fb, mx + 1 + rx, my + 1 + ry, 'O', ASHEN_RGB(95, 225, 255), ASHEN_RGB(14, 14, 18), 1u);
        }
    }
    int prx = ((int)ui->pred_x * inner_w) / WORLD_MAP_W;
    int pry = ((int)ui->pred_y * inner_h) / WORLD_MAP_H;
    ascii_fb_put(fb, mx + 1 + ASHEN_CLAMP(prx, 0, inner_w - 1),
                 my + 1 + ASHEN_CLAMP(pry, 0, inner_h - 1), '@', ASHEN_RGB(255, 240, 110), ASHEN_RGB(14, 14, 18), 1u);
}

void ui_render_hud(ascii_fb_t *fb, const ui_state_t *ui, uint32_t now_ms) {
    if (!fb || !ui) return;
    int cols = fb->cols, rows = fb->rows;
    int right_w = 34;
    int view_w = cols - right_w;
    int top_h = 3;
    int bot_h = 4;

    const region_meta_t *rm = world_get_region_meta((region_id_t)ui->view_region.id);
    const rpg_class_def_t *cd = rpg_get_class_def((rpg_class_t)ui->my_sheet.active_class);

    /* Top Header Bar */
    ascii_fb_fill_rect(fb, 0, 0, cols, top_h, ' ', ASHEN_RGB(220, 215, 200), ASHEN_RGB(16, 15, 20));
    char hdr[192];
    const char *dname = sim_difficulty_name((world_difficulty_t)ui->snap.difficulty);
    snprintf(hdr, sizeof(hdr), " ASHEN REALMS | %s [Lv%u-%u] | Pos:(%d,%d) | Diff:%s%s | Loot:%s",
             rm->name_en, (unsigned)rm->min_level, (unsigned)rm->max_level,
             (int)ui->pred_x, (int)ui->pred_y,
             dname, (ui->snap.difficulty == DIFF_CREATIVE && ui->snap.creative_god) ? " IMMORTAL" : "",
             ui->snap.loot_mode == 0 ? "Personal" : (ui->snap.loot_mode == 1 ? "Shared" : "Round-Robin"));
    ascii_fb_draw_text(fb, 0, 0, cols, hdr, ASHEN_RGB(240, 205, 130), ASHEN_RGB(16, 15, 20), 1u);

    char sub[192];
    bool locked = rpg_sheet_is_xp_locked(&ui->my_sheet);
    const char *pet_lbl = (ui->my_sheet.has_equipped[SLOT_PET] && ui->my_sheet.equipped[SLOT_PET].sub_id != PET_NONE)
                          ? rpg_pet_name((pet_id_t)ui->my_sheet.equipped[SLOT_PET].sub_id) : "None";
    const char *mnt_lbl = (ui->my_sheet.has_equipped[SLOT_MOUNT] && ui->my_sheet.equipped[SLOT_MOUNT].sub_id != MOUNT_NONE)
                          ? rpg_mount_name((mount_id_t)ui->my_sheet.equipped[SLOT_MOUNT].sub_id) : "None";
    char asc_tag[28] = "";
    if (ui->my_sheet.ashen_king_slain) {
        snprintf(asc_tag, sizeof(asc_tag), " [ASCENDED T%u]", (unsigned)ASHEN_MAX(1u, ui->my_sheet.endgame_tier));
    }
    char hyb_tag[28] = "";
    if (!locked && ui->my_sheet.hybrid_class < CLASS_COUNT && ui->my_sheet.hybrid_class != ui->my_sheet.active_class) {
        snprintf(hyb_tag, sizeof(hyb_tag), "/%s", rpg_get_class_def((rpg_class_t)ui->my_sheet.hybrid_class)->name_en);
    }
    char net_tag[32];
    if (ui->in_local_host) {
        snprintf(net_tag, sizeof(net_tag), "Co-op Host");
    } else if (ui->in_local_solo) {
        snprintf(net_tag, sizeof(net_tag), "Solo");
    } else {
        snprintf(net_tag, sizeof(net_tag), "Ping:%ums", (unsigned)ui->ping_ms);
    }
    snprintf(sub, sizeof(sub), " %s (%s%s) Lv.%u | Gold:%u | Kills:%u | Pet:%s | Mount:%s%s%s%s | %s",
             ui->my_sheet.name, cd->name_en, hyb_tag,
             (unsigned)(locked ? 1u : ui->my_sheet.primary_level),
             (unsigned)ui->my_sheet.gold,
             (unsigned)ui->my_sheet.kills,
             pet_lbl, mnt_lbl,
             (ui->my_sheet.has_equipped[SLOT_MOUNT] && ui->my_sheet.mounted && !locked) ? " [RIDING]" : "",
             locked ? " [STANCE - NO XP]" : "",
             asc_tag,
             net_tag);
    ascii_fb_draw_text(fb, 0, 1, cols, sub,
                       locked ? ASHEN_RGB(255, 165, 95) : ASHEN_RGB(190, 225, 255),
                       ASHEN_RGB(16, 15, 20), 0u);

    /* Top line 2: HP, Mana, XP bars */
    ascii_fb_draw_text(fb, 1, 2, 4, "HP ", ASHEN_RGB(245, 95, 95), ASHEN_RGB(16, 15, 20), 1u);
    ascii_fb_draw_bar(fb, 4, 2, 22, ui->my_sheet.hp, ui->my_sheet.max_hp, ASHEN_RGB(225, 65, 65), ASHEN_RGB(65, 25, 25), ASHEN_RGB(16, 15, 20));
    char valb[32];
    snprintf(valb, sizeof(valb), "%d/%d", (int)ui->my_sheet.hp, (int)ui->my_sheet.max_hp);
    ascii_fb_draw_text(fb, 27, 2, 12, valb, ASHEN_RGB(240, 200, 200), ASHEN_RGB(16, 15, 20), 0u);

    ascii_fb_draw_text(fb, 41, 2, 4, "MP ", ASHEN_RGB(95, 175, 255), ASHEN_RGB(16, 15, 20), 1u);
    ascii_fb_draw_bar(fb, 44, 2, 20, ui->my_sheet.mana, ui->my_sheet.max_mana, ASHEN_RGB(80, 160, 255), ASHEN_RGB(25, 45, 80), ASHEN_RGB(16, 15, 20));
    snprintf(valb, sizeof(valb), "%d/%d", (int)ui->my_sheet.mana, (int)ui->my_sheet.max_mana);
    ascii_fb_draw_text(fb, 65, 2, 12, valb, ASHEN_RGB(195, 220, 255), ASHEN_RGB(16, 15, 20), 0u);

    ascii_fb_draw_text(fb, 79, 2, 4, "XP ", ASHEN_RGB(240, 205, 80), ASHEN_RGB(16, 15, 20), 1u);
    ascii_fb_draw_bar(fb, 82, 2, 20, (int)ui->my_sheet.primary_xp, (int)ASHEN_MAX(1u, ui->my_sheet.primary_xp_next),
                      locked ? ASHEN_RGB(110, 110, 110) : ASHEN_RGB(235, 195, 65), ASHEN_RGB(48, 44, 28), ASHEN_RGB(16, 15, 20));

    /* Side Panel: Minimap + Party Allies + Controls/Telemetry + Chat Log */
    int rx = view_w;
    ascii_fb_fill_rect(fb, rx, top_h, right_w, rows - top_h, ' ', ASHEN_RGB(200, 200, 200), ASHEN_RGB(14, 14, 18));
    render_minimap(fb, ui, rx, top_h, right_w, 13);

    int py = top_h + 13;
    ascii_fb_draw_box(fb, rx, py, right_w, 9, ASHEN_RGB(145, 140, 165), ASHEN_RGB(14, 14, 18), false, "Players & Party");
    int rowp = py + 1;
    for (uint8_t i = 0u; i < ui->snap.n_players && rowp < py + 8; i++) {
        const snap_player_t *sp = &ui->snap.players[i];
        char pln[32];
        snprintf(pln, sizeof(pln), "%c%-10s Lv%u %d/%d",
                 (sp->player_id == ui->my_player_id) ? '*' : ' ',
                 sp->name, (unsigned)sp->level, (int)sp->hp, (int)sp->max_hp);
        ascii_fb_draw_text(fb, rx + 1, rowp++, right_w - 2, pln,
                           (sp->flags & 1u) ? ASHEN_RGB(255, 85, 85) : ASHEN_RGB(190, 225, 205), ASHEN_RGB(14, 14, 18), 0u);
    }

    int cy = py + 9;
    int ch = rows - cy - bot_h;
    if (ch >= 6) {
        ascii_fb_draw_box(fb, rx, cy, right_w, ch, ASHEN_RGB(130, 125, 115), ASHEN_RGB(14, 14, 18), false, "Combat & Chat [Enter]");
        int max_lines = ch - 2;
        int start = ASHEN_MAX(0, ui->chat_count - max_lines);
        int ly = cy + 1;
        for (int i = start; i < ui->chat_count && ly < cy + ch - 1; i++) {
            ascii_fb_draw_text(fb, rx + 1, ly++, right_w - 2, ui->chat_lines[i], ui->chat_colors[i], ASHEN_RGB(14, 14, 18), 0u);
        }
    }

    /* Bottom Skill & Menu Hotbar (6 Active Skills: Spc, 1..5 + Hybrid [6]) */
    int by = rows - bot_h;
    ascii_fb_draw_box(fb, 0, by, cols, bot_h, ASHEN_RGB(140, 125, 100), ASHEN_RGB(16, 15, 20), false, NULL);
    int sx = 2;
    static const char *skeys[6] = { "Spc", "1", "2", "3", "4", "5" };
    bool has_hybrid = (!locked && ui->my_sheet.hybrid_class < CLASS_COUNT && ui->my_sheet.hybrid_class != ui->my_sheet.active_class);
    int slot_step = has_hybrid ? 22 : 25;
    for (int k = 0; k < 6; k++) {
        const rpg_skill_def_t *sk = &cd->skills[k];
        char sb[40];
        float rem = ui->my_sheet.skill_cd[k];
        if (rem > 0.05f) {
            snprintf(sb, sizeof(sb), "[%s:%.10s %.1fs]", skeys[k], sk->name_en, rem);
            ascii_fb_draw_text(fb, sx, by + 1, slot_step, sb, ASHEN_RGB(135, 130, 130), ASHEN_RGB(16, 15, 20), 0u);
        } else {
            snprintf(sb, sizeof(sb), "[%s:%.14s]", skeys[k], sk->name_en);
            ascii_fb_draw_text(fb, sx, by + 1, slot_step, sb, sk->color_rgb, ASHEN_RGB(16, 15, 20), 1u);
        }
        sx += slot_step;
    }
    if (has_hybrid) {
        const rpg_skill_def_t *hsk = &rpg_get_class_def((rpg_class_t)ui->my_sheet.hybrid_class)->skills[1];
        char hb[36];
        if (ui->hybrid_cd > 0.05f) {
            snprintf(hb, sizeof(hb), "[6:%.10s %.1fs]", hsk->name_en, ui->hybrid_cd);
            ascii_fb_draw_text(fb, sx, by + 1, 22, hb, ASHEN_RGB(135, 130, 130), ASHEN_RGB(16, 15, 20), 0u);
        } else {
            snprintf(hb, sizeof(hb), "[6:%.14s]", hsk->name_en);
            ascii_fb_draw_text(fb, sx, by + 1, 22, hb, ASHEN_RGB(255, 195, 105), ASHEN_RGB(16, 15, 20), 1u);
        }
    }

    if (ui->chat_typing) {
        char cbuf[96];
        snprintf(cbuf, sizeof(cbuf), "SAY> %s_", ui->chat_input);
        ascii_fb_draw_text(fb, 2, by + 2, cols - 4, cbuf, ASHEN_RGB(255, 240, 150), ASHEN_RGB(28, 26, 36), 1u);
    } else {
        const char *help = (ui->snap.difficulty == DIFF_CREATIVE)
            ? "[WASD] Move [R] Dodge [F] Block [E] Use [Q] Pot [G] Mount [V] Creative [I] Inv [K] Class [B] Shop [M] Map [P] Party [Esc] Menu"
            : "[WASD] Move [R] Dodge [F] Block [E] Use [Q] Pot [G] Mount [I] Inv [K] Stats/Class [B] Shop [M] Map [J] Quests [P] Party [F3] Perf [Esc] Menu";
        ascii_fb_draw_text(fb, 2, by + 2, cols - 4, help, ASHEN_RGB(185, 180, 170), ASHEN_RGB(16, 15, 20), 0u);
    }

    /* Optional System & Network Telemetry Overlay (F3), cached every 400ms to keep 60+ FPS! */
    if (ui->show_fps_sys) {
        static pal_sys_metrics_t s_met;
        static uint32_t s_met_ms = 0u;
        if (s_met_ms == 0u || (now_ms - s_met_ms) >= 400u) {
            pal_get_sys_metrics(&s_met);
            s_met_ms = now_ms ? now_ms : 1u;
        }
        char sysb[256];
        if (ui->in_local_solo || ui->in_local_host) {
            snprintf(sysb, sizeof(sysb), "FPS: %.1f | LAN: %s | IPv6: %s",
                     ui->fps_avg, s_met.ipv4_str, s_met.ipv6_str);
        } else {
            snprintf(sysb, sizeof(sysb), "FPS: %.1f | Ping: %ums | LAN: %s | IPv6: %s",
                     ui->fps_avg, (unsigned)ui->ping_ms, s_met.ipv4_str, s_met.ipv6_str);
        }
        ascii_fb_draw_text(fb, 2, top_h, view_w - 4, sysb, ASHEN_RGB(140, 255, 195), ASHEN_RGB(12, 22, 18), 1u);
    }

    /* Transient Status Banner */
    if (ui->status_banner[0] && now_ms < ui->status_until_ms) {
        int bx = ASHEN_MAX(2, (view_w - (int)strlen(ui->status_banner)) / 2);
        ascii_fb_draw_text(fb, bx, top_h + 1, view_w - 4, ui->status_banner, ui->status_col, ASHEN_RGB(22, 14, 18), 1u);
    }

    if (ui->modal != MODAL_NONE) {
        ui_render_modal(fb, ui);
    }
}

void ui_render_modal(ascii_fb_t *fb, const ui_state_t *ui) {
    int cols = fb->cols, rows = fb->rows;
    int mw = ASHEN_MIN(92, cols - 40);
    if (mw < 60) mw = ASHEN_MIN(92, cols - 8);
    int mh = ASHEN_MIN(34, rows - 6);
    int mx = ASHEN_MAX(2, (cols - 34 - mw) / 2);
    int my = (rows - mh) / 2;
    uint32_t bg = ASHEN_RGB(20, 18, 26);

    switch (ui->modal) {
        case MODAL_INVENTORY: {
            ascii_fb_draw_box(fb, mx, my, mw, mh, ASHEN_RGB(235, 195, 110), bg, true, "Inventory & Equipment [Esc Close]");
            ascii_fb_draw_text(fb, mx + 2, my + 2, mw - 4, "EQUIPPED GEAR & COMPANIONS:", ASHEN_RGB(255, 220, 140), bg, 1u);
            static const char *snames[EQUIP_SLOT_COUNT] = { "Weapon", "Armor", "Helm", "Boots", "Ring", "Amulet", "Pet", "Mount" };
            for (int sl = 0; sl < EQUIP_SLOT_COUNT; sl++) {
                char line[128];
                if (ui->my_sheet.has_equipped[sl]) {
                    const rpg_item_t *it = &ui->my_sheet.equipped[sl];
                    snprintf(line, sizeof(line), "  %-6s: +%u %s (%s Pwr:%d %s)", snames[sl], (unsigned)it->upgrade,
                             it->name, rpg_rarity_name((item_rarity_t)it->rarity), (int)it->power, rpg_dmg_type_name((dmg_type_t)it->dmg_type));
                    ascii_fb_draw_text(fb, mx + 2, my + 3 + sl, mw - 4, line, rpg_rarity_color((item_rarity_t)it->rarity), bg, 0u);
                } else {
                    snprintf(line, sizeof(line), "  %-6s: <empty>", snames[sl]);
                    ascii_fb_draw_text(fb, mx + 2, my + 3 + sl, mw - 4, line, ASHEN_RGB(115, 115, 125), bg, 0u);
                }
            }
            ascii_fb_draw_text(fb, mx + 2, my + 12, mw - 4, "BACKPACK ([Up/Down] Select, [Enter/E] Equip/Use, [U] Upgrade+):", ASHEN_RGB(220, 210, 185), bg, 1u);
            int max_rows = mh - 16;
            int start = ASHEN_MAX(0, ui->list_cursor - max_rows / 2);
            for (int i = start; i < (int)ui->my_sheet.inv_count && (i - start) < max_rows; i++) {
                const rpg_item_t *it = &ui->my_sheet.inventory[i];
                bool sel = (i == ui->list_cursor);
                char line[128];
                snprintf(line, sizeof(line), "%c [%2d] %-30s x%-2u (+%u Pwr:%d %ug)",
                         sel ? '>' : ' ', i, it->name, (unsigned)it->stack_count, (unsigned)it->upgrade, (int)it->power, (unsigned)it->gold_value);
                ascii_fb_draw_text(fb, mx + 2, my + 13 + (i - start), mw - 4, line,
                                   sel ? ASHEN_RGB(255, 255, 255) : rpg_rarity_color((item_rarity_t)it->rarity),
                                   sel ? ASHEN_RGB(48, 42, 68) : bg, sel ? 1u : 0u);
            }
            break;
        }
        case MODAL_CHARACTER: {
            ascii_fb_draw_box(fb, mx, my, mw, mh, ASHEN_RGB(145, 210, 255), bg, true, "Character Sheet & Classes [Esc]");
            const rpg_class_def_t *pcd = rpg_get_class_def((rpg_class_t)ui->my_sheet.primary_class);
            const rpg_class_def_t *acd = rpg_get_class_def((rpg_class_t)ui->my_sheet.active_class);
            bool locked = rpg_sheet_is_xp_locked(&ui->my_sheet);
            char info[160];
            if (!locked && ui->my_sheet.hybrid_class < CLASS_COUNT && ui->my_sheet.hybrid_class != ui->my_sheet.active_class) {
                const rpg_class_def_t *hcd = rpg_get_class_def((rpg_class_t)ui->my_sheet.hybrid_class);
                snprintf(info, sizeof(info), "Main: %s Lv.%u | Hybrid [6]: %s (Lv.%u) | Attr Pts: %u",
                         pcd->name_en, (unsigned)ui->my_sheet.primary_level,
                         hcd->name_en, (unsigned)ui->my_sheet.class_levels[ui->my_sheet.hybrid_class],
                         (unsigned)ui->my_sheet.primary_attr_points);
            } else {
                snprintf(info, sizeof(info), "Main: %s Lv.%u | Stance: %s | Attr Pts: %u",
                         pcd->name_en, (unsigned)ui->my_sheet.primary_level,
                         locked ? "PRACTICE STANCE (NO XP)" : acd->name_en,
                         (unsigned)ui->my_sheet.primary_attr_points);
            }
            ascii_fb_draw_text(fb, mx + 2, my + 2, mw - 4, info, ASHEN_RGB(255, 230, 145), bg, 1u);

            ascii_fb_draw_text(fb, mx + 2, my + 4, mw - 4, "8 ATTRIBUTES ([1..8] Spend Pt, [R/Backspace] Respec Pts):", ASHEN_RGB(180, 225, 255), bg, 1u);
            for (int a = 0; a < ATTR_COUNT; a++) {
                char al[48];
                snprintf(al, sizeof(al), "  [%d] %-5s : %3d", a + 1, rpg_attr_name((rpg_attr_t)a), (int)ui->my_sheet.eff_attrs[a]);
                ascii_fb_draw_text(fb, mx + 2 + (a % 2) * 38, my + 5 + (a / 2), 36, al, ASHEN_RGB(220, 225, 235), bg, 0u);
            }

            ascii_fb_draw_text(fb, mx + 2, my + 10, mw - 4, "ACTIVE SKILLS:", ASHEN_RGB(180, 255, 195), bg, 1u);
            for (int k = 0; k < RPG_CLASS_SKILLS; k++) {
                char sl[128];
                uint8_t rk = locked ? 1u : ui->my_sheet.primary_skill_ranks[k];
                snprintf(sl, sizeof(sl), "  %-18s [Rk %u] - %s", acd->skills[k].name_en, (unsigned)rk, acd->skills[k].desc);
                ascii_fb_draw_text(fb, mx + 2, my + 11 + k, mw - 4, sl, acd->skills[k].color_rgb, bg, 0u);
            }

            ascii_fb_draw_text(fb, mx + 2, my + 19, mw - 4,
                "CLASS TRAINING ([Up/Down] + [Enter/C] Switch Main Class | [F1..F6] Practice Stance):",
                ASHEN_RGB(255, 195, 110), bg, 1u);
            for (int c = 0; c < CLASS_COUNT; c++) {
                const rpg_class_def_t *d = rpg_get_class_def((rpg_class_t)c);
                bool sel = (ui->class_cursor == c);
                bool is_pri = (c == (int)ui->my_sheet.primary_class);
                bool is_hyb = (c == (int)ui->my_sheet.hybrid_class);
                uint16_t clv = ui->my_sheet.class_levels[c];
                char cl[96];
                snprintf(cl, sizeof(cl), "%c [F%d] %-12s (Lv.%2u) %s",
                         sel ? '>' : ' ', c + 1, d->name_en, (unsigned)clv,
                         is_pri ? "[MAIN CLASS]" : (is_hyb ? "[HYBRID SLOT 6]" : (clv > 0 ? "[LEARNED]" : "")));
                ascii_fb_draw_text(fb, mx + 2, my + 20 + c, mw - 4, cl,
                                   sel ? ASHEN_RGB(255, 255, 255) : d->color_rgb,
                                   sel ? ASHEN_RGB(48, 40, 66) : bg, sel ? 1u : 0u);
            }
            break;
        }
        case MODAL_SHOP_CRAFT: {
            bool free_c = (ui->snap.difficulty == DIFF_CREATIVE);
            ascii_fb_draw_box(fb, mx, my, mw, mh, ASHEN_RGB(255, 195, 100), bg, true, "Merchant, Blacksmith & Crafting [Esc]");
            char gb[160];
            snprintf(gb, sizeof(gb), "Gold: %ug%s | Ash:%d Shadow:%d Horn:%d Frost:%d Sunlit:%d Rune:%d",
                     (unsigned)ui->my_sheet.gold, free_c ? " [FREE]" : "",
                     rpg_inv_count_material(&ui->my_sheet, MAT_ASH_SHARD),
                     rpg_inv_count_material(&ui->my_sheet, MAT_SHADOW_ESSENCE),
                     rpg_inv_count_material(&ui->my_sheet, MAT_DEMON_HORN),
                     rpg_inv_count_material(&ui->my_sheet, MAT_FROST_CORE),
                     rpg_inv_count_material(&ui->my_sheet, MAT_SUNLIT_DUST),
                     rpg_inv_count_material(&ui->my_sheet, MAT_ANCIENT_RUNE));
            ascii_fb_draw_text(fb, mx + 2, my + 2, mw - 4, gb, ASHEN_RGB(255, 225, 120), bg, 1u);

            ascii_fb_draw_text(fb, mx + 2, my + 4, mw - 4, "MERCHANT SHOP ([1..6] Buy):", ASHEN_RGB(140, 240, 175), bg, 1u);
            ascii_fb_draw_text(fb, mx + 4, my + 5, mw - 6, "[1] Crimson Potion (30g)      [2] Greater Crimson (85g)", ASHEN_RGB(215, 215, 215), bg, 0u);
            ascii_fb_draw_text(fb, mx + 4, my + 6, mw - 6, "[3] Mana Elixir (40g)         [4] Rare Mystery Gear (110g)", ASHEN_RGB(215, 215, 215), bg, 0u);
            ascii_fb_draw_text(fb, mx + 4, my + 7, mw - 6, "[5] Blizzard Scroll (150g)    [6] Tome of Wisdom +450XP (280g)", ASHEN_RGB(215, 235, 255), bg, 0u);

            ascii_fb_draw_text(fb, mx + 2, my + 9, mw - 4, "CRAFTING RECIPES ([F1..F8] Craft):", ASHEN_RGB(255, 180, 110), bg, 1u);
            for (int r = 0; r < rpg_get_recipe_count(); r++) {
                char rd[96], line[160];
                rpg_get_recipe_desc(r, rd, sizeof(rd));
                snprintf(line, sizeof(line), "[F%d] %s", r + 1, rd);
                ascii_fb_draw_text(fb, mx + 4, my + 10 + r, mw - 6, line, ASHEN_RGB(220, 210, 195), bg, 0u);
            }
            ascii_fb_draw_text(fb, mx + 2, my + 20, mw - 4, "Tip: Select item in [I] Inventory & press [U] Temper (+1..+10) or [N] Enchant.", ASHEN_RGB(175, 175, 200), bg, 0u);
            break;
        }
        case MODAL_CREATIVE: {
            ascii_fb_draw_box(fb, mx, my, mw, mh, ASHEN_RGB(120, 255, 215), ASHEN_RGB(14, 24, 24), true, "Creative Sandbox [V / Esc Close]");
            uint32_t cbg = ASHEN_RGB(14, 24, 24);
            ascii_fb_draw_text(fb, mx + 2, my + 2, mw - 4, "ARCANE FORGE & SANDBOX POWERS:", ASHEN_RGB(140, 255, 220), cbg, 1u);
            ascii_fb_draw_text(fb, mx + 4, my + 4, mw - 6, "[1] Forge Artifact Weapon          [2] Forge Artifact Armor / Relic", ASHEN_RGB(255, 225, 130), cbg, 0u);
            ascii_fb_draw_text(fb, mx + 4, my + 6, mw - 6, "[3] Summon Artifact Companion Pet  [4] Summon Artifact Mount", ASHEN_RGB(255, 165, 245), cbg, 0u);
            ascii_fb_draw_text(fb, mx + 4, my + 8, mw - 6, "[5] Conjure Elixirs & Tomes        [6] Add x25 All Crafting Materials", ASHEN_RGB(145, 245, 175), cbg, 0u);
            ascii_fb_draw_text(fb, mx + 4, my + 10, mw - 6, "[7] Forge Unique Boss Relic        [8] +5000 Gold & Restore Vitals", ASHEN_RGB(255, 215, 95), cbg, 0u);
            ascii_fb_draw_text(fb, mx + 4, my + 12, mw - 6, "[9] Grant +2500 XP                 [M] Summon Region Mini-Boss", ASHEN_RGB(175, 225, 255), cbg, 0u);
            char gline[96];
            snprintf(gline, sizeof(gline), "[0] Immortal Mode (No Damage & Instant Cast): %s", ui->snap.creative_god ? "ON" : "OFF");
            ascii_fb_draw_text(fb, mx + 4, my + 15, mw - 6, gline, ui->snap.creative_god ? ASHEN_RGB(115, 255, 145) : ASHEN_RGB(255, 145, 145), cbg, 1u);
            ascii_fb_draw_text(fb, mx + 2, my + 18, mw - 4, "REALM FAST TRAVEL ([Left/Right/Up/Down] Select Region, [T/Enter] Travel):", ASHEN_RGB(140, 225, 255), cbg, 1u);
            const region_meta_t *rmt = world_get_region_meta((region_id_t)ui->creative_region_cursor);
            char tline[128];
            snprintf(tline, sizeof(tline), "  < [%2d / %d] %s (Lv.%u-%u) %s >",
                     ui->creative_region_cursor + 1, REGION_COUNT, rmt->name_en,
                     (unsigned)rmt->min_level, (unsigned)rmt->max_level,
                     rmt->is_dungeon ? "[DUNGEON]" : "");
            ascii_fb_draw_text(fb, mx + 4, my + 20, mw - 6, tline, ASHEN_RGB(255, 245, 155), ASHEN_RGB(28, 46, 46), 1u);
            break;
        }
        case MODAL_WORLD_MAP: {
            ascii_fb_draw_box(fb, mx, my, mw, mh, ASHEN_RGB(115, 220, 255), bg, true, "World Atlas - The Eleven Realms [Esc]");
            for (int r = 0; r < REGION_COUNT; r++) {
                const region_meta_t *rm = world_get_region_meta((region_id_t)r);
                bool here = (ui->view_region.id == (region_id_t)r);
                char ml[128];
                snprintf(ml, sizeof(ml), "%c [%2d] %-32s Lv.%2u-%2u %s",
                         here ? '*' : ' ', r + 1, rm->name_en,
                         (unsigned)rm->min_level, (unsigned)rm->max_level,
                         rm->is_dungeon ? "[DUNGEON]" : "");
                ascii_fb_draw_text(fb, mx + 2, my + 3 + r * 2, mw - 4, ml,
                                   here ? ASHEN_RGB(255, 235, 110) : rm->wall_top_rgb, bg, here ? 1u : 0u);
            }
            break;
        }
        case MODAL_QUESTS: {
            ascii_fb_draw_box(fb, mx, my, mw, mh, ASHEN_RGB(255, 220, 125), bg, true, "Quest Log [Esc]");
            static const char *qtitles[4] = {
                "1. Hunt Beasts in Gloomy Forest",
                "2. Purge Undead in Abandoned Cemetery",
                "3. Vanquish Any Region Mini-Boss",
                "4. Defeat THE ASHEN KING (Citadel -> Sanctum)"
            };
            for (uint8_t q = 0u; q < ui->my_sheet.quest_count; q++) {
                const rpg_quest_state_t *qs = &ui->my_sheet.quests[q];
                char ql[128];
                snprintf(ql, sizeof(ql), "%s  [%u / %u]  %s  (Reward: %ug + %uXP)",
                         qtitles[q < 4 ? q : 0], (unsigned)qs->progress, (unsigned)qs->required,
                         qs->completed ? "[COMPLETED]" : "[ACTIVE]",
                         (unsigned)qs->reward_gold, (unsigned)qs->reward_xp);
                ascii_fb_draw_text(fb, mx + 2, my + 4 + q * 3, mw - 4, ql,
                                   qs->completed ? ASHEN_RGB(115, 245, 145) : ASHEN_RGB(225, 215, 185), bg, 1u);
            }
            break;
        }
        case MODAL_PARTY_TRADE: {
            ascii_fb_draw_box(fb, mx, my, mw, mh, ASHEN_RGB(150, 255, 175), bg, true, "Multiplayer Party & Trade [Esc]");
            ascii_fb_draw_text(fb, mx + 2, my + 3, mw - 4, "PARTY ACTIONS:", ASHEN_RGB(180, 255, 195), bg, 1u);
            ascii_fb_draw_text(fb, mx + 4, my + 4, mw - 6, "[1] Create Party   [2] Invite Nearest Player   [3] Accept Pending Invite", ASHEN_RGB(220, 220, 220), bg, 0u);
            ascii_fb_draw_text(fb, mx + 4, my + 5, mw - 6, "[4] Leave Party    [5] Revive Downed Ally Nearby", ASHEN_RGB(220, 220, 220), bg, 0u);
            ascii_fb_draw_text(fb, mx + 2, my + 8, mw - 4, "PLAYER TRADE:", ASHEN_RGB(255, 220, 120), bg, 1u);
            ascii_fb_draw_text(fb, mx + 4, my + 9, mw - 6, "[6] Offer Trade w/ Nearest Player  [7] Offer Selected Inv Item + Lock  [8] Confirm", ASHEN_RGB(220, 220, 220), bg, 0u);
            break;
        }
        case MODAL_PAUSE: {
            ascii_fb_draw_box(fb, mx + 10, my + 3, mw - 20, 20, ASHEN_RGB(220, 190, 140), bg, true, "Game Menu [Esc Resume]");
            ascii_fb_draw_text(fb, mx + 14, my + 6,  60, "[Enter/S] Save Progress", ASHEN_RGB(165, 245, 175), bg, 1u);
            if (ui->in_local_solo || ui->in_local_host) {
                char coline[96], dline[96];
                snprintf(coline, sizeof(coline), "[O] %s",
                         ui->in_local_host ? "Co-op Session: OPEN on Port 44777"
                                           : "Open World to Co-op Players");
                ascii_fb_draw_text(fb, mx + 14, my + 8, 62, coline,
                                   ui->in_local_host ? ASHEN_RGB(115, 255, 165) : ASHEN_RGB(255, 225, 120), bg, 1u);
                snprintf(dline, sizeof(dline), "[D] Change World Difficulty (Current: %s)", sim_difficulty_name((world_difficulty_t)ui->snap.difficulty));
                ascii_fb_draw_text(fb, mx + 14, my + 10, 62, dline, ASHEN_RGB(145, 225, 255), bg, 1u);
            }
            ascii_fb_draw_text(fb, mx + 14, my + 12, 60, "[M] Toggle Sound / Ambient", ASHEN_RGB(215, 215, 225), bg, 0u);
            ascii_fb_draw_text(fb, mx + 14, my + 14, 60, "[L] Cycle Loot Mode (Personal/Shared/RR)", ASHEN_RGB(215, 215, 225), bg, 0u);
            ascii_fb_draw_text(fb, mx + 14, my + 16, 60, "[Q] Save & Exit to Main Menu", ASHEN_RGB(255, 125, 125), bg, 1u);
            break;
        }
        case MODAL_DEATH: {
            ascii_fb_draw_box(fb, mx + 14, my + 7, mw - 28, 12, ASHEN_RGB(255, 75, 75), ASHEN_RGB(28, 10, 12), true, "YOU HAVE FALLEN");
            ascii_fb_draw_text(fb, mx + 17, my + 11, mw - 34, "Darkness claims the Ashen Realms...", ASHEN_RGB(240, 175, 175), ASHEN_RGB(28, 10, 12), 0u);
            ascii_fb_draw_text(fb, mx + 17, my + 13, mw - 34, "[Enter] Respawn at Sanctuary (or wait for Ally Revive)", ASHEN_RGB(255, 235, 145), ASHEN_RGB(28, 10, 12), 1u);
            break;
        }
        case MODAL_VICTORY: {
            ascii_fb_draw_box(fb, mx + 8, my + 5, mw - 16, 18, ASHEN_RGB(255, 225, 85), ASHEN_RGB(26, 20, 12), true, "VICTORY — THE ASHEN KING VANQUISHED!");
            ascii_fb_draw_text(fb, mx + 12, my + 9,  64, "You shattered the Ashen Crown and broke the ancient curse!", ASHEN_RGB(255, 240, 165), ASHEN_RGB(26, 20, 12), 1u);
            ascii_fb_draw_text(fb, mx + 12, my + 11, 64, "Ascension Tier unlocked — mythic treasures await across the realms.", ASHEN_RGB(165, 255, 195), ASHEN_RGB(26, 20, 12), 0u);
            ascii_fb_draw_text(fb, mx + 12, my + 14, 64, "[Enter / Esc] Continue Adventure   |   [Q] Save & Main Menu", ASHEN_RGB(235, 235, 245), ASHEN_RGB(26, 20, 12), 1u);
            break;
        }
        default: break;
    }
}
