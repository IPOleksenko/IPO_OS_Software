#include "sim.h"
#include "../../engine/save/save_sys.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t pack_status_bits(const combat_statuses_t *st) {
    uint16_t mask = 0u;
    for (int i = 0; i < STATUS_COUNT; i++) {
        if (st->timer[i] > 0.0f) mask |= (uint16_t)(1u << i);
    }
    return mask;
}

static void player_save_prefix(const sim_world_t *sim, uint64_t uuid, char *out, size_t cap) {
    snprintf(out, cap, "%s/char_%08x%08x",
             sim->save_dir,
             (unsigned)(uuid >> 32),
             (unsigned)(uuid & 0xFFFFFFFFu));
}

bool sim_save_player_ab(const sim_world_t *sim, const sim_player_t *p) {
    if (!sim || !p || p->sheet.char_uuid == 0ULL) return false;
    uint8_t buf[8192];
    proto_wr_t w;
    proto_wr_init(&w, buf, sizeof(buf));
    proto_wr_u8(&w, p->region_id);
    proto_wr_f32(&w, p->x);
    proto_wr_f32(&w, p->y);
    size_t pos = w.pos;
    rpg_sheet_write(&p->sheet, buf, &pos, sizeof(buf));
    char prefix[256];
    player_save_prefix(sim, p->sheet.char_uuid, prefix, sizeof(prefix));
    return save_sys_write_ab(prefix, 1u, pal_unix_sec(), buf, pos, NULL);
}

bool sim_load_player_ab(const sim_world_t *sim, uint64_t uuid, rpg_sheet_t *out_sheet,
                        uint8_t *out_reg, float *out_x, float *out_y) {
    if (!sim || uuid == 0ULL || !out_sheet) return false;
    char prefix[256];
    player_save_prefix(sim, uuid, prefix, sizeof(prefix));
    uint8_t *pay = NULL;
    size_t plen = 0u;
    if (!save_sys_read_ab(prefix, &pay, &plen, NULL)) return false;

    proto_rd_t r;
    proto_rd_init(&r, pay, plen);
    uint8_t reg = proto_rd_u8(&r);
    float x = proto_rd_f32(&r);
    float y = proto_rd_f32(&r);
    size_t pos = r.pos;
    bool ok = !r.underflow && rpg_sheet_read(out_sheet, pay, &pos, plen);
    free(pay);
    if (!ok) return false;
    if (out_reg) *out_reg = reg;
    if (out_x) *out_x = x;
    if (out_y) *out_y = y;
    return true;
}

bool sim_save_world_ab(const sim_world_t *sim) {
    if (!sim) return false;
    uint8_t buf[256];
    proto_wr_t w;
    proto_wr_init(&w, buf, sizeof(buf));
    proto_wr_u32(&w, sim->world_seed);
    proto_wr_u8(&w, sim->loot_mode);
    uint16_t mb_mask = 0u;
    for (int r = 0; r < REGION_COUNT; r++) {
        if (sim->region_loaded[r] && !sim->regions[r].miniboss_alive) mb_mask |= (uint16_t)(1u << r);
    }
    proto_wr_u16(&w, mb_mask);
    proto_wr_u8(&w, sim->difficulty);
    proto_wr_u8(&w, sim->creative_god ? 1u : 0u);
    char prefix[256];
    snprintf(prefix, sizeof(prefix), "%s/world_state", sim->save_dir);
    return save_sys_write_ab(prefix, 2u, pal_unix_sec(), buf, w.pos, NULL);
}

bool sim_load_world_ab(sim_world_t *sim) {
    if (!sim) return false;
    char prefix[256];
    snprintf(prefix, sizeof(prefix), "%s/world_state", sim->save_dir);
    uint8_t *pay = NULL;
    size_t plen = 0u;
    if (!save_sys_read_ab(prefix, &pay, &plen, NULL)) return false;
    proto_rd_t r;
    proto_rd_init(&r, pay, plen);
    uint32_t seed = proto_rd_u32(&r);
    uint8_t lm = proto_rd_u8(&r);
    uint16_t mb_mask = proto_rd_u16(&r);
    bool ok = !r.underflow;
    if (ok && r.pos + 2u <= plen) {
        uint8_t diff = proto_rd_u8(&r);
        uint8_t cgod = proto_rd_u8(&r);
        if (diff < DIFF_COUNT) {
            sim->difficulty = diff;
            sim->creative_god = (cgod != 0u) && (diff == DIFF_CREATIVE);
        }
    }
    free(pay);
    if (!ok) return false;
    if (seed != 0u) sim->world_seed = seed;
    if (lm < LOOT_MODE_COUNT) sim->loot_mode = lm;
    (void)mb_mask;
    return true;
}

const char *sim_difficulty_name(world_difficulty_t diff) {
    static const char *names[DIFF_COUNT] = {
        "Easy", "Normal", "Hard", "Nightmare", "Creative"
    };
    return ((int)diff >= 0 && diff < DIFF_COUNT) ? names[diff] : "Normal";
}

void sim_format_slot_dir(const char *base_save_dir, int slot_idx, char *out, size_t cap) {
    const char *base = (base_save_dir && *base_save_dir) ? base_save_dir : "/data/ashen_saves";
    if (slot_idx <= 0 || slot_idx >= SIM_MAX_WORLD_SLOTS) {
        ashen_strlcpy(out, base, cap);
    } else {
        snprintf(out, cap, "%s/slot%d", base, slot_idx + 1);
    }
}

bool sim_probe_world_slot(const char *base_save_dir, int slot_idx, uint64_t opt_uuid, sim_world_slot_info_t *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    out->difficulty = DIFF_NORMAL;
    sim_format_slot_dir(base_save_dir, slot_idx, out->save_dir, sizeof(out->save_dir));
    char prefix[256];
    snprintf(prefix, sizeof(prefix), "%s/world_state", out->save_dir);
    uint8_t *pay = NULL;
    size_t plen = 0u;
    if (save_sys_read_ab(prefix, &pay, &plen, NULL)) {
        proto_rd_t r;
        proto_rd_init(&r, pay, plen);
        out->world_seed = proto_rd_u32(&r);
        out->loot_mode  = proto_rd_u8(&r);
        (void)proto_rd_u16(&r);
        if (!r.underflow) {
            out->exists = true;
            if (r.pos + 2u <= plen) {
                uint8_t diff = proto_rd_u8(&r);
                uint8_t cgod = proto_rd_u8(&r);
                if (diff < DIFF_COUNT) out->difficulty = diff;
                out->creative_god = (cgod != 0u);
            }
        }
        free(pay);
    }
    if (opt_uuid != 0ULL) {
        char cpref[256];
        snprintf(cpref, sizeof(cpref), "%s/char_%08x%08x",
                 out->save_dir, (unsigned)(opt_uuid >> 32), (unsigned)(opt_uuid & 0xFFFFFFFFu));
        uint8_t *cpay = NULL; size_t cplen = 0u;
        if (save_sys_read_ab(cpref, &cpay, &cplen, NULL)) {
            proto_rd_t cr;
            proto_rd_init(&cr, cpay, cplen);
            (void)proto_rd_u8(&cr);
            (void)proto_rd_f32(&cr);
            (void)proto_rd_f32(&cr);
            size_t pos = cr.pos;
            rpg_sheet_t sh;
            if (!cr.underflow && rpg_sheet_read(&sh, cpay, &pos, cplen)) {
                out->has_hero = true;
                ashen_strlcpy(out->hero_name, sh.name, sizeof(out->hero_name));
                out->hero_class = sh.primary_class;
                out->hero_level = sh.primary_level;
            }
            free(cpay);
        }
    }
    return out->exists;
}

bool sim_set_world_slot_difficulty(const char *base_save_dir, int slot_idx, world_difficulty_t diff) {
    if ((int)diff < 0 || diff >= DIFF_COUNT) return false;
    sim_world_slot_info_t info;
    sim_probe_world_slot(base_save_dir, slot_idx, 0ULL, &info);
    if (!info.exists) return false;
    uint8_t buf[32];
    proto_wr_t w;
    proto_wr_init(&w, buf, sizeof(buf));
    proto_wr_u32(&w, info.world_seed ? info.world_seed : 0xA54E1337u);
    proto_wr_u8(&w, info.loot_mode);
    proto_wr_u16(&w, 0u);
    proto_wr_u8(&w, (uint8_t)diff);
    proto_wr_u8(&w, (diff == DIFF_CREATIVE) ? 1u : 0u);
    char prefix[256];
    snprintf(prefix, sizeof(prefix), "%s/world_state", info.save_dir);
    return save_sys_write_ab(prefix, 2u, pal_unix_sec(), buf, w.pos, NULL);
}

bool sim_reset_world_slot(const char *base_save_dir, int slot_idx) {
    char dir[160];
    sim_format_slot_dir(base_save_dir, slot_idx, dir, sizeof(dir));
    static const char *exts[3] = { ".a.sav", ".b.sav", ".bak.sav" };
    char path[256];
    for (int i = 0; i < 3; i++) {
        snprintf(path, sizeof(path), "%s/world_state%s", dir, exts[i]);
        pal_fs_delete(path);
    }
    return true;
}

size_t sim_encode_snapshot(const sim_world_t *sim, const sim_player_t *viewer, uint8_t *out, size_t cap) {
    if (!sim || !viewer || !out || cap < 64u) return 0u;
    proto_wr_t w;
    proto_wr_init(&w, out, cap);

    uint8_t rid = viewer->region_id;
    const world_region_t *reg = &sim->regions[rid];
    proto_wr_u32(&w, sim->tick);
    proto_wr_u8(&w, rid);
    proto_wr_u8(&w, sim->loot_mode);
    proto_wr_u8(&w, sim->difficulty);
    proto_wr_u8(&w, sim->creative_god ? 1u : 0u);
    proto_wr_u8(&w, reg->world_event_active ? 1u : 0u);
    proto_wr_u32(&w, viewer->player_id);
    proto_wr_u16(&w, viewer->last_input_seq);
    proto_wr_f32(&w, viewer->x);
    proto_wr_f32(&w, viewer->y);

    uint32_t m0 = 0u, m1 = 0u;
    for (uint8_t i = 0u; i < reg->obj_count && i < 64u; i++) {
        if (reg->objs[i].active) {
            if (i < 32u) m0 |= (1u << i);
            else         m1 |= (1u << (i - 32u));
        }
    }
    proto_wr_u32(&w, m0);
    proto_wr_u32(&w, m1);

    size_t cnt_pos = w.pos;
    proto_wr_u8(&w, 0u);
    proto_wr_u8(&w, 0u);
    proto_wr_u8(&w, 0u);
    proto_wr_u8(&w, 0u);
    proto_wr_u8(&w, 0u);
    proto_wr_u8(&w, 0u);

    uint8_t np = 0u;
    for (size_t i = 0u; i < sim->players_cap && np < SNAP_MAX_PLAYERS && w.pos + 56u < cap; i++) {
        const sim_player_t *p = &sim->players[i];
        if (!p->connected || p->region_id != rid) continue;
        proto_wr_u32(&w, p->player_id);
        proto_wr_u8(&w, p->sheet.active_class);
        uint8_t fl = (p->downed ? 1u : 0u) | (p->blocking ? 2u : 0u) | (p->dodge_timer > 0.0f ? 4u : 0u) |
                     ((p->sheet.mounted && p->sheet.has_equipped[SLOT_MOUNT] && !rpg_sheet_is_xp_locked(&p->sheet)) ? 8u : 0u);
        proto_wr_u8(&w, fl);
        proto_wr_u8(&w, p->party_id);
        proto_wr_u16(&w, p->sheet.primary_level);
        proto_wr_i16(&w, (int16_t)(p->x * 16.0f));
        proto_wr_i16(&w, (int16_t)(p->y * 16.0f));
        proto_wr_i16(&w, (int16_t)p->sheet.mana);
        proto_wr_i32(&w, p->sheet.hp);
        proto_wr_i32(&w, p->sheet.max_hp);
        proto_wr_u16(&w, pack_status_bits(&p->statuses));
        uint8_t pet_id = p->sheet.has_equipped[SLOT_PET] ? p->sheet.equipped[SLOT_PET].sub_id : 0u;
        uint8_t mount_id = p->sheet.has_equipped[SLOT_MOUNT] ? p->sheet.equipped[SLOT_MOUNT].sub_id : 0u;
        proto_wr_u8(&w, pet_id);
        proto_wr_u8(&w, mount_id);
        proto_wr_i16(&w, (int16_t)(p->pet_x * 16.0f));
        proto_wr_i16(&w, (int16_t)(p->pet_y * 16.0f));
        proto_wr_str(&w, p->sheet.name, 16u);
        np++;
    }

    uint8_t nm = 0u;
    const monster_inst_t *ms = (const monster_inst_t *)sim->monsters.data;
    for (size_t i = 0u; i < sim->monsters.count && nm < SNAP_MAX_MONSTERS && w.pos + 24u < cap; i++) {
        const monster_inst_t *m = &ms[i];
        if (!m->alive || m->region_id != rid) continue;
        float dx = m->x - viewer->x, dy = m->y - viewer->y;
        if (dx * dx + dy * dy > 42.0f * 42.0f) continue;
        proto_wr_u32(&w, m->id);
        proto_wr_u16(&w, (uint16_t)m->archetype);
        proto_wr_u8(&w, m->level);
        uint8_t fl = (m->boss_phase & 3u) | (m->owner_player_id ? 4u : 0u) | (m->hit_flash_t > 0.0f ? 8u : 0u);
        proto_wr_u8(&w, fl);
        proto_wr_i16(&w, (int16_t)(m->x * 16.0f));
        proto_wr_i16(&w, (int16_t)(m->y * 16.0f));
        proto_wr_i32(&w, m->hp);
        proto_wr_i32(&w, m->max_hp);
        proto_wr_u16(&w, pack_status_bits(&m->statuses));
        nm++;
    }

    uint8_t npr = 0u;
    const projectile_t *prs = (const projectile_t *)sim->projectiles.data;
    for (size_t i = 0u; i < sim->projectiles.count && npr < SNAP_MAX_PROJ && w.pos + 12u < cap; i++) {
        if (!prs[i].active || prs[i].region_id != rid) continue;
        proto_wr_i16(&w, (int16_t)(prs[i].x * 16.0f));
        proto_wr_i16(&w, (int16_t)(prs[i].y * 16.0f));
        proto_wr_u8(&w, (uint8_t)prs[i].glyph);
        proto_wr_u32(&w, prs[i].color_rgb);
        npr++;
    }

    uint8_t nhz = 0u;
    const hazard_zone_t *hzs = (const hazard_zone_t *)sim->hazards.data;
    for (size_t i = 0u; i < sim->hazards.count && nhz < SNAP_MAX_HAZARDS && w.pos + 12u < cap; i++) {
        if (!hzs[i].active || hzs[i].region_id != rid) continue;
        proto_wr_i16(&w, (int16_t)(hzs[i].x * 16.0f));
        proto_wr_i16(&w, (int16_t)(hzs[i].y * 16.0f));
        proto_wr_u8(&w, (uint8_t)(hzs[i].radius * 4.0f));
        proto_wr_u8(&w, (uint8_t)hzs[i].glyph);
        proto_wr_u32(&w, hzs[i].color_rgb);
        nhz++;
    }

    uint8_t ndr = 0u;
    const world_drop_t *drs = (const world_drop_t *)sim->drops.data;
    for (size_t i = 0u; i < sim->drops.count && ndr < SNAP_MAX_DROPS && w.pos + 12u < cap; i++) {
        if (!drs[i].active || drs[i].region_id != rid) continue;
        proto_wr_i16(&w, (int16_t)(drs[i].x * 16.0f));
        proto_wr_i16(&w, (int16_t)(drs[i].y * 16.0f));
        proto_wr_u8(&w, drs[i].has_item ? drs[i].item.rarity : 0u);
        proto_wr_u8(&w, drs[i].has_item ? 1u : 0u);
        ndr++;
    }

    uint8_t nfx = 0u;
    const fx_particle_t *fxs = (const fx_particle_t *)sim->fx.data;
    for (size_t i = 0u; i < sim->fx.count && nfx < SNAP_MAX_FX && w.pos + 12u < cap; i++) {
        if (!fxs[i].active || fxs[i].region_id != rid) continue;
        proto_wr_i16(&w, (int16_t)(fxs[i].x * 16.0f));
        proto_wr_i16(&w, (int16_t)(fxs[i].y * 16.0f));
        proto_wr_u8(&w, (uint8_t)fxs[i].glyph);
        proto_wr_i16(&w, fxs[i].number);
        proto_wr_u32(&w, fxs[i].color_rgb);
        nfx++;
    }

    out[cnt_pos + 0u] = np;
    out[cnt_pos + 1u] = nm;
    out[cnt_pos + 2u] = npr;
    out[cnt_pos + 3u] = nhz;
    out[cnt_pos + 4u] = ndr;
    out[cnt_pos + 5u] = nfx;
    return w.overflow ? 0u : w.pos;
}

bool sim_decode_snapshot(const uint8_t *in, size_t len, client_snapshot_t *out_snap) {
    if (!in || len < 32u || !out_snap) return false;
    memset(out_snap, 0, sizeof(*out_snap));
    proto_rd_t r;
    proto_rd_init(&r, in, len);

    out_snap->tick         = proto_rd_u32(&r);
    out_snap->region_id    = proto_rd_u8(&r);
    out_snap->loot_mode    = proto_rd_u8(&r);
    out_snap->difficulty   = proto_rd_u8(&r);
    out_snap->creative_god = proto_rd_u8(&r);
    out_snap->event_active = proto_rd_u8(&r);
    out_snap->your_pid     = proto_rd_u32(&r);
    out_snap->your_ack_seq = proto_rd_u16(&r);
    out_snap->your_x       = proto_rd_f32(&r);
    out_snap->your_y       = proto_rd_f32(&r);
    out_snap->obj_active_mask[0] = proto_rd_u32(&r);
    out_snap->obj_active_mask[1] = proto_rd_u32(&r);

    out_snap->n_players  = proto_rd_u8(&r);
    out_snap->n_monsters = proto_rd_u8(&r);
    out_snap->n_proj     = proto_rd_u8(&r);
    out_snap->n_hazards  = proto_rd_u8(&r);
    out_snap->n_drops    = proto_rd_u8(&r);
    out_snap->n_fx       = proto_rd_u8(&r);

    for (uint8_t i = 0u; i < out_snap->n_players && i < SNAP_MAX_PLAYERS; i++) {
        snap_player_t *p = &out_snap->players[i];
        p->player_id   = proto_rd_u32(&r);
        p->cls         = proto_rd_u8(&r);
        p->flags       = proto_rd_u8(&r);
        p->party_id    = proto_rd_u8(&r);
        p->level       = proto_rd_u16(&r);
        p->x           = (float)proto_rd_i16(&r) / 16.0f;
        p->y           = (float)proto_rd_i16(&r) / 16.0f;
        p->mana        = (int32_t)proto_rd_i16(&r);
        p->hp          = proto_rd_i32(&r);
        p->max_hp      = proto_rd_i32(&r);
        p->status_mask = proto_rd_u16(&r);
        p->pet_id      = proto_rd_u8(&r);
        p->mount_id    = proto_rd_u8(&r);
        p->pet_x       = (float)proto_rd_i16(&r) / 16.0f;
        p->pet_y       = (float)proto_rd_i16(&r) / 16.0f;
        proto_rd_str(&r, p->name, sizeof(p->name));
    }
    for (uint8_t i = 0u; i < out_snap->n_monsters && i < SNAP_MAX_MONSTERS; i++) {
        snap_monster_t *m = &out_snap->monsters[i];
        m->id          = proto_rd_u32(&r);
        m->archetype   = proto_rd_u16(&r);
        m->level       = proto_rd_u8(&r);
        m->flags       = proto_rd_u8(&r);
        m->x           = (float)proto_rd_i16(&r) / 16.0f;
        m->y           = (float)proto_rd_i16(&r) / 16.0f;
        m->hp          = proto_rd_i32(&r);
        m->max_hp      = proto_rd_i32(&r);
        m->status_mask = proto_rd_u16(&r);
    }
    for (uint8_t i = 0u; i < out_snap->n_proj && i < SNAP_MAX_PROJ; i++) {
        out_snap->proj[i].active    = true;
        out_snap->proj[i].x         = (float)proto_rd_i16(&r) / 16.0f;
        out_snap->proj[i].y         = (float)proto_rd_i16(&r) / 16.0f;
        out_snap->proj[i].glyph     = (char)proto_rd_u8(&r);
        out_snap->proj[i].color_rgb = proto_rd_u32(&r);
    }
    for (uint8_t i = 0u; i < out_snap->n_hazards && i < SNAP_MAX_HAZARDS; i++) {
        out_snap->hazards[i].active    = true;
        out_snap->hazards[i].x         = (float)proto_rd_i16(&r) / 16.0f;
        out_snap->hazards[i].y         = (float)proto_rd_i16(&r) / 16.0f;
        out_snap->hazards[i].radius    = (float)proto_rd_u8(&r) / 4.0f;
        out_snap->hazards[i].glyph     = (char)proto_rd_u8(&r);
        out_snap->hazards[i].color_rgb = proto_rd_u32(&r);
    }
    for (uint8_t i = 0u; i < out_snap->n_drops && i < SNAP_MAX_DROPS; i++) {
        out_snap->drops[i].active       = true;
        out_snap->drops[i].x            = (float)proto_rd_i16(&r) / 16.0f;
        out_snap->drops[i].y            = (float)proto_rd_i16(&r) / 16.0f;
        out_snap->drops[i].item.rarity  = proto_rd_u8(&r);
        out_snap->drops[i].has_item     = proto_rd_u8(&r) != 0u;
    }
    for (uint8_t i = 0u; i < out_snap->n_fx && i < SNAP_MAX_FX; i++) {
        out_snap->fx[i].active    = true;
        out_snap->fx[i].x         = (float)proto_rd_i16(&r) / 16.0f;
        out_snap->fx[i].y         = (float)proto_rd_i16(&r) / 16.0f;
        out_snap->fx[i].glyph     = (char)proto_rd_u8(&r);
        out_snap->fx[i].number    = proto_rd_i16(&r);
        out_snap->fx[i].color_rgb = proto_rd_u32(&r);
    }
    return !r.underflow;
}

static void send_chunked_rpg_sync(net_endpoint_t *ep, int peer_idx, const rpg_sheet_t *sheet, uint32_t now_ms) {
    uint8_t raw[4096];
    size_t rpos = 0u;
    rpg_sheet_write(sheet, raw, &rpos, sizeof(raw));
    size_t off = 0u;
    while (off < rpos) {
        size_t chunk = ASHEN_MIN((size_t)960u, rpos - off);
        uint8_t pkt[4u + 960u];
        ashen_wr_u16(pkt + 0, (uint16_t)off);
        ashen_wr_u16(pkt + 2, (uint16_t)rpos);
        memcpy(pkt + 4, raw + off, chunk);
        net_ep_send(ep, peer_idx, OP_RPG_SYNC, pkt, 4u + chunk, true, now_ms);
        off += chunk;
    }
}

static void send_world_event_msg(net_endpoint_t *ep, int peer_idx, const char *text, uint32_t col, uint32_t now_ms) {
    if (!text || !*text) return;
    uint8_t buf[128];
    proto_wr_t w;
    proto_wr_init(&w, buf, sizeof(buf));
    proto_wr_u32(&w, col);
    proto_wr_str(&w, text, 96u);
    net_ep_send(ep, peer_idx, OP_WORLD_EVENT, buf, w.pos, true, now_ms);
}

void sim_pump_network(sim_world_t *sim, net_endpoint_t *ep, uint32_t now_ms) {
    if (!sim || !ep) return;
    net_rx_msg_t msgs[64];
    int n = net_ep_poll(ep, now_ms, msgs, 64);

    for (int i = 0; i < n; i++) {
        net_rx_msg_t *m = &msgs[i];
        proto_rd_t r;
        proto_rd_init(&r, m->payload, m->hdr.payload_len);

        if (m->hdr.opcode == OP_PING) {
            net_ep_send_unconnected(ep, &m->from, OP_PONG, m->payload, m->hdr.payload_len, m->hdr.session_token);
            continue;
        }

        if (m->hdr.opcode == OP_DISCOVER_REQ) {
            uint8_t resp[160];
            proto_wr_t w;
            proto_wr_init(&w, resp, sizeof(resp));
            proto_wr_u32(&w, ASHEN_NET_PROTO_VER);
            proto_wr_str(&w, sim->server_name, 47u);
            proto_wr_str(&w, world_get_region_meta(REGION_FORGOTTEN_LANDS)->name_en, 39u);
            uint8_t pcnt = 0u;
            for (size_t k = 0u; k < sim->players_cap; k++) if (sim->players[k].connected) pcnt++;
            proto_wr_u8(&w, pcnt);
            proto_wr_u8(&w, (uint8_t)ASHEN_MIN(sim->max_players, 255));
            proto_wr_u8(&w, sim->loot_mode);
            proto_wr_u16(&w, ep->listen_port);
            net_ep_send_unconnected(ep, &m->from, OP_DISCOVER_RESP, resp, w.pos, 0u);
            continue;
        }

        if (m->hdr.opcode == OP_HELLO && m->peer_idx != UINT32_MAX) {
            uint32_t ver = proto_rd_u32(&r);
            uint8_t cls = proto_rd_u8(&r);
            uint64_t uuid = proto_rd_u64(&r);
            char pname[24];
            proto_rd_str(&r, pname, sizeof(pname));
            if (ver != ASHEN_NET_PROTO_VER || r.underflow) continue;

            sim_player_t *existing = sim_find_player_by_peer(sim, (int)m->peer_idx);
            if (!existing) {
                bool loaded = false;
                existing = sim_add_player(sim, (int)m->peer_idx, pname, (rpg_class_t)cls, uuid, &loaded);
            }
            if (existing) {
                ep->peers[m->peer_idx].session_token = existing->session_token;
                uint8_t wbuf[96];
                proto_wr_t w;
                proto_wr_init(&w, wbuf, sizeof(wbuf));
                proto_wr_u32(&w, existing->player_id);
                proto_wr_u32(&w, sim->world_seed);
                proto_wr_u32(&w, existing->session_token);
                proto_wr_u8(&w, existing->region_id);
                proto_wr_u8(&w, sim->loot_mode);
                proto_wr_u64(&w, existing->sheet.char_uuid);
                proto_wr_u8(&w, sim->difficulty);
                proto_wr_u8(&w, sim->creative_god ? 1u : 0u);
                net_ep_send(ep, (int)m->peer_idx, OP_WELCOME, wbuf, w.pos, true, now_ms);
                send_chunked_rpg_sync(ep, (int)m->peer_idx, &existing->sheet, now_ms);
                existing->rpg_dirty = false;
                char jmsg[96];
                snprintf(jmsg, sizeof(jmsg), "%s entered the Ashen Realms.", existing->sheet.name);
                for (size_t k = 0u; k < sim->players_cap; k++) {
                    if (sim->players[k].connected && sim->players[k].peer_idx >= 0) {
                        send_world_event_msg(ep, sim->players[k].peer_idx, jmsg, 0x99EEFFu, now_ms);
                    }
                }
            }
            continue;
        }

        if (m->peer_idx == UINT32_MAX) continue;
        sim_player_t *pl = sim_find_player_by_peer(sim, (int)m->peer_idx);
        if (!pl) continue;

        if (m->hdr.opcode == OP_DISCONNECT) {
            char lmsg[96];
            snprintf(lmsg, sizeof(lmsg), "%s left the Ashen Realms.", pl->sheet.name);
            sim_remove_player(sim, pl->player_id);
            net_ep_drop_peer(ep, (int)m->peer_idx);
            for (size_t k = 0u; k < sim->players_cap; k++) {
                if (sim->players[k].connected && sim->players[k].peer_idx >= 0) {
                    send_world_event_msg(ep, sim->players[k].peer_idx, lmsg, 0xFFB888u, now_ms);
                }
            }
            continue;
        }

        if (m->hdr.opcode == OP_CLIENT_INPUT) {
            client_input_cmd_t cmd;
            cmd.seq    = proto_rd_u16(&r);
            cmd.move_x = (int8_t)proto_rd_u8(&r);
            cmd.move_y = (int8_t)proto_rd_u8(&r);
            cmd.aim_x  = proto_rd_f32(&r);
            cmd.aim_y  = proto_rd_f32(&r);
            cmd.flags  = proto_rd_u16(&r);
            if (!r.underflow) sim_apply_input(sim, pl, &cmd, 0.05f);
        } else if (m->hdr.opcode == OP_RPG_ACTION) {
            uint8_t act = proto_rd_u8(&r);
            int32_t a0 = proto_rd_i32(&r);
            int32_t a1 = proto_rd_i32(&r);
            char msg[96] = {0};
            if (!r.underflow && sim_handle_rpg_action(sim, pl, (rpg_action_t)act, a0, a1, msg, sizeof(msg))) {
                send_chunked_rpg_sync(ep, (int)m->peer_idx, &pl->sheet, now_ms);
                pl->rpg_dirty = false;
            }
            if (msg[0]) send_world_event_msg(ep, (int)m->peer_idx, msg, 0xFFE088u, now_ms);
        } else if (m->hdr.opcode == OP_PARTY_CMD) {
            uint8_t cmd = proto_rd_u8(&r);
            uint32_t tid = proto_rd_u32(&r);
            char msg[96] = {0};
            if (!r.underflow) sim_handle_party_cmd(sim, pl, (party_cmd_t)cmd, tid, msg, sizeof(msg));
            if (msg[0]) send_world_event_msg(ep, (int)m->peer_idx, msg, 0x88FFAAu, now_ms);
        } else if (m->hdr.opcode == OP_TRADE_CMD) {
            uint8_t cmd = proto_rd_u8(&r);
            uint32_t a0 = proto_rd_u32(&r);
            uint32_t a1 = proto_rd_u32(&r);
            char msg[96] = {0};
            if (!r.underflow) sim_handle_trade_cmd(sim, pl, (trade_cmd_t)cmd, a0, a1, msg, sizeof(msg));
            if (msg[0]) send_world_event_msg(ep, (int)m->peer_idx, msg, 0xFFCC55u, now_ms);
        } else if (m->hdr.opcode == OP_CHAT) {
            char ctext[96];
            proto_rd_str(&r, ctext, sizeof(ctext));
            if (!r.underflow && ctext[0]) {
                char line[128];
                snprintf(line, sizeof(line), "[%s]: %s", pl->sheet.name, ctext);
                for (size_t k = 0u; k < sim->players_cap; k++) {
                    if (sim->players[k].connected && sim->players[k].peer_idx >= 0) {
                        uint8_t out[128];
                        proto_wr_t w;
                        proto_wr_init(&w, out, sizeof(out));
                        proto_wr_str(&w, line, 120u);
                        net_ep_send(ep, sim->players[k].peer_idx, OP_CHAT, out, w.pos, true, now_ms);
                    } else if (sim->players[k].connected && sim->players[k].peer_idx < 0) {
                        for (int ni = 0; ni < 8; ni++) {
                            if (!sim->notices[ni].in_use) {
                                sim->notices[ni].in_use = true;
                                sim->notices[ni].region_id = sim->players[k].region_id;
                                sim->notices[ni].age_ms = 0u;
                                sim->notices[ni].seq = ++sim->next_notice_seq;
                                ashen_strlcpy(sim->notices[ni].text, line, sizeof(sim->notices[ni].text));
                                sim->notices[ni].color = 0xD8E8FFu;
                                break;
                            }
                        }
                    }
                }
            }
        } else if (m->hdr.opcode == OP_RELAY_FWD && m->hdr.payload_len > 4u) {
            uint32_t room_id = proto_rd_u32(&r);
            for (size_t k = 0u; k < ep->peers_cap; k++) {
                if (ep->peers[k].in_use && (uint32_t)k != m->peer_idx && ep->peers[k].session_token == room_id) {
                    net_ep_send(ep, (int)k, OP_RELAY_FWD, m->payload, m->hdr.payload_len, false, now_ms);
                }
            }
        } else if (m->hdr.opcode == OP_RELAY_JOIN && m->hdr.payload_len >= 4u) {
            uint32_t room_id = proto_rd_u32(&r);
            if (room_id != 0u) ep->peers[m->peer_idx].session_token = room_id;
        }
    }

    /* Check peer timeout (20s silent drop -> save character safely) */
    for (size_t i = 0u; i < ep->peers_cap; i++) {
        if (!ep->peers[i].in_use) continue;
        if (now_ms - ep->peers[i].last_rx_ms > 20000u) {
            sim_player_t *pl = sim_find_player_by_peer(sim, (int)i);
            if (pl) sim_remove_player(sim, pl->player_id);
            net_ep_drop_peer(ep, (int)i);
        }
    }
}
