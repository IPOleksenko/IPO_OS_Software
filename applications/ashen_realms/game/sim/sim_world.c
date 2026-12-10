#include "sim.h"
#include "../../engine/physics/phys.h"
#include "../../engine/gfx/ascii_fb.h"
#include "../../engine/save/save_sys.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static void push_notice(sim_world_t *sim, uint8_t reg_id, const char *text, uint32_t col) {
    if (!sim || !text) return;
    int slot = 0;
    for (int i = 0; i < 8; i++) {
        if (!sim->notices[i].in_use) { slot = i; break; }
        if (sim->notices[i].age_ms > sim->notices[slot].age_ms) slot = i;
    }
    sim->notices[slot].in_use = true;
    sim->notices[slot].region_id = reg_id;
    sim->notices[slot].age_ms = 0u;
    sim->notices[slot].seq = ++sim->next_notice_seq;
    sim->notices[slot].color = col;
    ashen_strlcpy(sim->notices[slot].text, text, sizeof(sim->notices[slot].text));
}

static void spawn_fx(sim_world_t *sim, uint8_t reg_id, float x, float y, char glyph, uint32_t col, int16_t num) {
    if (!sim || sim->fx.count > 256u) return;
    fx_particle_t f;
    memset(&f, 0, sizeof(f));
    f.active = true;
    f.region_id = reg_id;
    f.x = x;
    f.y = y;
    f.vx = (ashen_rng_float01(&sim->rng) - 0.5f) * 2.2f;
    f.vy = -1.6f - ashen_rng_float01(&sim->rng) * 1.2f;
    f.ttl = 0.55f;
    f.glyph = glyph;
    f.color_rgb = col;
    f.number = num;
    ashen_vec_push(&sim->fx, &f);
}

static void ai_hook_announce(void *ctx, uint8_t reg_id, const char *text, uint32_t col) {
    push_notice((sim_world_t *)ctx, reg_id, text, col);
}

static void ai_hook_spawn_proj(void *ctx, monster_inst_t *m, float dx, float dy, float speed,
                               dmg_type_t dt, status_type_t st, float mul, char glyph, uint32_t col) {
    sim_world_t *sim = (sim_world_t *)ctx;
    const monster_def_t *def = monsters_get_def(m->archetype);
    projectile_t pr;
    memset(&pr, 0, sizeof(pr));
    pr.active = true;
    pr.id = ++sim->next_entity_id;
    pr.owner_id = m->id;
    pr.from_player = (m->owner_player_id != 0u);
    pr.region_id = m->region_id;
    pr.dmg_type = (uint8_t)dt;
    pr.status_proc = (uint8_t)st;
    pr.status_chance = def->status_chance;
    pr.x = m->x;
    pr.y = m->y;
    pr.vx = dx * speed;
    pr.vy = dy * speed;
    pr.radius = 0.55f;
    pr.ttl = 1.6f;
    pr.damage = (float)def->base_dmg * (1.0f + (float)m->level * 0.05f) * mul;
    pr.glyph = glyph;
    pr.color_rgb = col;
    ashen_vec_push(&sim->projectiles, &pr);
}

static void ai_hook_spawn_hazard(void *ctx, monster_inst_t *m, float x, float y, float radius, float ttl,
                                 dmg_type_t dt, status_type_t st, float dps, char glyph, uint32_t col) {
    sim_world_t *sim = (sim_world_t *)ctx;
    hazard_zone_t hz;
    memset(&hz, 0, sizeof(hz));
    hz.active = true;
    hz.id = ++sim->next_entity_id;
    hz.owner_id = m->id;
    hz.from_player = false;
    hz.region_id = m->region_id;
    hz.dmg_type = (uint8_t)dt;
    hz.status_proc = (uint8_t)st;
    hz.x = x;
    hz.y = y;
    hz.radius = radius;
    hz.ttl = ttl;
    hz.dps = dps;
    hz.glyph = glyph;
    hz.color_rgb = col;
    ashen_vec_push(&sim->hazards, &hz);
}

static void ai_hook_summon_add(void *ctx, monster_inst_t *m, monster_archetype_t arch, float x, float y) {
    sim_world_t *sim = (sim_world_t *)ctx;
    monster_inst_t nm;
    monster_spawn(&nm, ++sim->next_entity_id, arch, (region_id_t)m->region_id, x, y, m->level);
    if (!world_tile_is_solid(&sim->regions[m->region_id], (int)nm.x, (int)nm.y)) {
        ashen_vec_push(&sim->monsters, &nm);
    }
}

static float diff_hp_mul(uint8_t d) {
    switch (d) {
        case DIFF_EASY:      return 0.65f;
        case DIFF_HARD:      return 1.55f;
        case DIFF_NIGHTMARE: return 2.40f;
        default:             return 1.0f;
    }
}
static float diff_dmg_mul(uint8_t d) {
    switch (d) {
        case DIFF_EASY:      return 0.60f;
        case DIFF_HARD:      return 1.45f;
        case DIFF_NIGHTMARE: return 2.15f;
        default:             return 1.0f;
    }
}
static float diff_xp_mul(uint8_t d) {
    switch (d) {
        case DIFF_EASY:      return 1.15f;
        case DIFF_HARD:      return 1.40f;
        case DIFF_NIGHTMARE: return 2.00f;
        case DIFF_CREATIVE:  return 1.50f;
        default:             return 1.0f;
    }
}

static void damage_player(sim_world_t *sim, sim_player_t *p, float base_power, dmg_type_t dt,
                          status_type_t st_proc, float st_chance, uint32_t src_id) {
    if (!p || !p->connected || p->downed || p->dodge_timer > 0.0f) return;
    if (sim->difficulty == DIFF_CREATIVE && sim->creative_god) return;
    if ((sim->regions[p->region_id].tiles[(int)p->y * WORLD_MAP_W + (int)p->x].flags & TILE_FLAG_SAFE) != 0u) return;

    base_power *= diff_dmg_mul(sim->difficulty);
    int dodge_pct = (int)p->sheet.eff_attrs[ATTR_AGI] / 2;
    combat_hit_result_t res = combat_resolve_hit(
        &sim->rng, base_power, dt, 5, dodge_pct, p->blocking,
        p->sheet.eff_attrs[ATTR_DEF], p->sheet.eff_res, NULL, &p->statuses);

    if (res.was_dodged) {
        spawn_fx(sim, p->region_id, p->x, p->y - 0.5f, '>', ASHEN_RGB(160, 240, 255), 0);
        return;
    }

    p->sheet.hp -= res.final_dmg;
    spawn_fx(sim, p->region_id, p->x, p->y - 0.5f, '*', ASHEN_RGB(255, 70, 70), (int16_t)res.final_dmg);
    if (st_proc != STATUS_NONE && ashen_rng_float01(&sim->rng) <= st_chance) {
        combat_apply_status(&p->statuses, st_proc, 4.0f, ASHEN_MAX(4.0f, base_power * 0.16f), src_id);
    }
    if (p->sheet.hp <= 0) {
        p->sheet.hp = 0;
        p->downed = true;
        char note[96];
        snprintf(note, sizeof(note), "%s has fallen in battle!", p->sheet.name);
        push_notice(sim, p->region_id, note, 0xFF5555u);
    }
    p->rpg_dirty = true;
}

static void ai_hook_deal_melee(void *ctx, monster_inst_t *m, uint32_t target_pid, float mul,
                               dmg_type_t dt, status_type_t st, float chance) {
    sim_world_t *sim = (sim_world_t *)ctx;
    const monster_def_t *def = monsters_get_def(m->archetype);
    float dmg = (float)def->base_dmg * (1.0f + (float)m->level * 0.06f) * mul;
    if (m->owner_player_id != 0u) {
        /* Allied summon attacking monster target_pid */
        monster_inst_t *ms = (monster_inst_t *)sim->monsters.data;
        for (size_t i = 0u; i < sim->monsters.count; i++) {
            if (ms[i].alive && ms[i].id == target_pid) {
                ms[i].hp -= (int32_t)dmg;
                ms[i].hit_flash_t = 0.18f;
                spawn_fx(sim, ms[i].region_id, ms[i].x, ms[i].y, '/', ASHEN_RGB(180, 240, 210), (int16_t)dmg);
                if (ms[i].hp <= 0) ms[i].alive = false;
                return;
            }
        }
        return;
    }
    sim_player_t *p = sim_find_player(sim, target_pid);
    if (p) damage_player(sim, p, dmg, dt, st, chance, m->id);
}

static const monster_ai_hooks_t s_ai_hooks = {
    ai_hook_deal_melee,
    ai_hook_spawn_proj,
    ai_hook_spawn_hazard,
    ai_hook_summon_add,
    ai_hook_announce
};

static uint32_t pick_round_robin_owner(sim_world_t *sim, uint8_t reg_id) {
    if (sim->loot_mode == LOOT_SHARED) return 0u;
    uint32_t cands[32];
    int nc = 0;
    for (size_t i = 0u; i < sim->players_cap && nc < 32; i++) {
        if (sim->players[i].connected && sim->players[i].region_id == reg_id) {
            cands[nc++] = sim->players[i].player_id;
        }
    }
    if (nc == 0) return 0u;
    sim->round_robin_idx = (uint8_t)((sim->round_robin_idx + 1u) % (uint8_t)nc);
    return cands[sim->round_robin_idx];
}

static void on_monster_killed(sim_world_t *sim, monster_inst_t *m, sim_player_t *killer) {
    if (!m->alive) return;
    m->alive = false;
    const monster_def_t *def = monsters_get_def(m->archetype);
    const region_meta_t *rm = world_get_region_meta((region_id_t)m->region_id);

    /* Grant XP respecting Difficulty Multiplier + Party sharing + STRICT primary_class-only rule */
    uint32_t xp = (uint32_t)((float)def->xp_reward * diff_xp_mul(sim->difficulty));
    if (killer && killer->party_id != 0u) {
        sim_party_t *pt = &sim->parties[killer->party_id];
        for (uint8_t mi = 0u; mi < pt->count; mi++) {
            sim_player_t *ally = sim_find_player(sim, pt->members[mi]);
            if (!ally || !ally->connected || ally->region_id != m->region_id) continue;
            bool lvl = false;
            if (rpg_sheet_grant_xp(&ally->sheet, xp, &lvl) && lvl) {
                char msg[96];
                snprintf(msg, sizeof(msg), "%s reached Level %u!", ally->sheet.name, (unsigned)ally->sheet.primary_level);
                push_notice(sim, ally->region_id, msg, 0xFFE066u);
            }
            ally->rpg_dirty = true;
        }
    } else if (killer) {
        bool lvl = false;
        if (rpg_sheet_grant_xp(&killer->sheet, xp, &lvl) && lvl) {
            char msg[96];
            snprintf(msg, sizeof(msg), "%s reached Level %u!", killer->sheet.name, (unsigned)killer->sheet.primary_level);
            push_notice(sim, killer->region_id, msg, 0xFFE066u);
        }
    }

    if (killer) {
        killer->sheet.kills++;
        if (def->tier == MTIER_MINIBOSS || def->tier == MTIER_FINAL_BOSS) killer->sheet.bosses_slain++;
        for (uint8_t q = 0u; q < killer->sheet.quest_count; q++) {
            rpg_quest_state_t *qs = &killer->sheet.quests[q];
            if (qs->completed) continue;
            if ((qs->target_region == m->region_id && qs->id < 2u) ||
                (qs->id == 2u && def->tier == MTIER_MINIBOSS) ||
                (qs->id == 3u && m->archetype == MON_ASHEN_KING)) {
                qs->progress++;
                if (qs->progress >= qs->required) {
                    qs->completed = 1u;
                    qs->claimed = 1u;
                    killer->sheet.gold += qs->reward_gold;
                    bool lvl = false;
                    rpg_sheet_grant_xp(&killer->sheet, qs->reward_xp, &lvl);
                    char qmsg[96];
                    snprintf(qmsg, sizeof(qmsg), "Quest Completed! +%ug +%uXP", (unsigned)qs->reward_gold, (unsigned)qs->reward_xp);
                    push_notice(sim, killer->region_id, qmsg, 0x66FF99u);
                }
            }
        }
        killer->rpg_dirty = true;
    }

    /* Special Final Boss Victory Unlock + Endgame Progression */
    if (m->archetype == MON_ASHEN_KING) {
        for (size_t i = 0u; i < sim->players_cap; i++) {
            if (!sim->players[i].connected) continue;
            sim->players[i].sheet.ashen_king_slain = true;
            if (sim->players[i].sheet.endgame_tier < 20u) sim->players[i].sheet.endgame_tier++;
            sim->players[i].rpg_dirty = true;
            sim_save_player_ab(sim, &sim->players[i]);
        }
        push_notice(sim, m->region_id, "THE ASHEN KING HAS FALLEN! Ascension Tier unlocked!", 0xFFDD44u);
    }

    if (def->tier == MTIER_MINIBOSS) {
        sim->regions[m->region_id].miniboss_alive = false;
    }

    /* Loot drops honoring Difficulty + Personal/Shared/Round-Robin */
    float luck = (killer ? (float)killer->sheet.eff_attrs[ATTR_LUCK] : 5.0f) +
                 ((sim->difficulty == DIFF_NIGHTMARE) ? 35.0f :
                  ((sim->difficulty == DIFF_HARD) ? 15.0f :
                   ((sim->difficulty == DIFF_CREATIVE) ? 40.0f : 0.0f)));
    bool drop_item = (def->tier >= MTIER_STRONG) || (ashen_rng_float01(&sim->rng) < 0.42f);
    world_drop_t wd;
    memset(&wd, 0, sizeof(wd));
    wd.active = true;
    wd.id = ++sim->next_entity_id;
    wd.region_id = m->region_id;
    wd.x = m->x;
    wd.y = m->y;
    wd.ttl = 90.0f;
    float gmul = (sim->difficulty == DIFF_NIGHTMARE) ? 1.80f : ((sim->difficulty == DIFF_HARD) ? 1.35f : 1.0f);
    wd.gold = (uint32_t)((float)(def->gold_reward + (uint32_t)ashen_rng_range_i32(&sim->rng, 0, (int)def->gold_reward / 2)) * gmul);

    if (sim->loot_mode == LOOT_PERSONAL && killer) wd.owner_pid = killer->player_id;
    else if (sim->loot_mode == LOOT_ROUND_ROBIN)     wd.owner_pid = pick_round_robin_owner(sim, m->region_id);
    else                                             wd.owner_pid = 0u;

    if (drop_item) {
        wd.has_item = true;
        if (m->archetype == MON_ASHEN_KING) {
            wd.item = (ashen_rng_float01(&sim->rng) < 0.45f)
                    ? rpg_make_unique_relic(9, &sim->rng)
                    : rpg_generate_loot(&sim->rng, (int)m->level + 5, luck, true, true);
        } else if (def->tier == MTIER_MINIBOSS) {
            wd.item = (ashen_rng_float01(&sim->rng) < 0.20f)
                    ? rpg_make_unique_relic((int)m->level / 5 + 2, &sim->rng)
                    : rpg_generate_loot(&sim->rng, (int)m->level + 2, luck, true, false);
        } else if (ashen_rng_float01(&sim->rng) < 0.35f) {
            wd.item = rpg_make_material((material_id_t)rm->default_mat, (uint8_t)ashen_rng_range_i32(&sim->rng, 1, 2));
        } else {
            wd.item = rpg_generate_loot(&sim->rng, (int)m->level, luck, false, false);
        }
    }
    ashen_vec_push(&sim->drops, &wd);

    /* Very rare companion Pet drops (guaranteed Ashen Hatchling on final boss kill) */
    float pet_chance = (m->archetype == MON_ASHEN_KING) ? 1.0f :
                       ((def->tier == MTIER_MINIBOSS) ? 0.14f :
                        ((def->tier >= MTIER_STRONG) ? 0.030f : 0.012f));
    pet_chance *= (1.0f + luck * 0.015f);
    if (ashen_rng_float01(&sim->rng) < pet_chance) {
        pet_id_t pid = PET_SANCTUM_OWL;
        if (m->archetype == MON_ASHEN_KING) {
            pid = PET_ASHEN_HATCHLING;
        } else {
            switch (m->region_id) {
                case REGION_DEMON_CAVES:         pid = PET_EMBER_IMP; break;
                case REGION_FIERY_LANDS:         pid = (ashen_rng_float01(&sim->rng) < 0.45f) ? PET_PHOENIX_CHICK : PET_EMBER_IMP; break;
                case REGION_FROZEN_WASTES:       pid = PET_FROST_WISP; break;
                case REGION_ABANDONED_CEMETERY:
                case REGION_CATACOMBS:           pid = PET_SHADOW_CROW; break;
                case REGION_ANCIENT_RUINS:
                case REGION_CURSED_SWAMP:        pid = PET_BONE_HOUND; break;
                case REGION_CITADEL:
                case REGION_ASHEN_THRONE:        pid = (ashen_rng_float01(&sim->rng) < 0.45f) ? PET_VOID_SERAPH : PET_SANCTUM_OWL; break;
                default: {
                    uint32_t pool[7] = { PET_EMBER_IMP, PET_FROST_WISP, PET_SHADOW_CROW, PET_BONE_HOUND, PET_SANCTUM_OWL, PET_PHOENIX_CHICK, PET_VOID_SERAPH };
                    pid = (pet_id_t)pool[ashen_rng_next_u32(&sim->rng) % 7u];
                    break;
                }
            }
        }
        world_drop_t pd;
        memset(&pd, 0, sizeof(pd));
        pd.active = true;
        pd.id = ++sim->next_entity_id;
        pd.region_id = m->region_id;
        pd.x = m->x + 0.6f;
        pd.y = m->y + 0.3f;
        pd.ttl = 120.0f;
        pd.has_item = true;
        item_rarity_t prar = (pid == PET_ASHEN_HATCHLING) ? RARITY_ARTIFACT :
                             ((def->tier == MTIER_MINIBOSS) ? RARITY_LEGENDARY : RARITY_EPIC);
        pd.item = rpg_make_pet(pid, prar, &sim->rng);
        pd.owner_pid = wd.owner_pid;
        ashen_vec_push(&sim->drops, &pd);
        char pnote[96];
        snprintf(pnote, sizeof(pnote), "Rare Companion Found: %s!", pd.item.name);
        push_notice(sim, m->region_id, pnote, 0xFFAAFFu);
    }

    /* Ultra-Rare Mount Drops (strictly rarer than pets, ONLY from Strong+ foes & Bosses!) */
    if (def->tier >= MTIER_STRONG) {
        float mount_chance = (m->archetype == MON_ASHEN_KING) ? 0.28f :
                             ((def->tier == MTIER_MINIBOSS) ? 0.045f : 0.006f);
        mount_chance *= (1.0f + luck * 0.01f);
        if (ashen_rng_float01(&sim->rng) < mount_chance) {
            mount_id_t mid = MOUNT_DUSK_STEED;
            if (m->archetype == MON_ASHEN_KING) {
                mid = MOUNT_ASHEN_DRAKE;
            } else {
                switch (m->region_id) {
                    case REGION_FROZEN_WASTES:       mid = MOUNT_FROST_SABER; break;
                    case REGION_ABANDONED_CEMETERY:
                    case REGION_CATACOMBS:           mid = MOUNT_BONE_STALLION; break;
                    case REGION_DEMON_CAVES:
                    case REGION_FIERY_LANDS:         mid = (ashen_rng_float01(&sim->rng) < 0.45f) ? MOUNT_ASHEN_DRAKE : MOUNT_BONE_STALLION; break;
                    case REGION_CITADEL:
                    case REGION_ASHEN_THRONE:        mid = (ashen_rng_float01(&sim->rng) < 0.40f) ? MOUNT_SHADOW_GRIFFIN : MOUNT_SOLAR_PEGASUS; break;
                    case REGION_ANCIENT_RUINS:       mid = (ashen_rng_float01(&sim->rng) < 0.35f) ? MOUNT_SOLAR_PEGASUS : MOUNT_IRON_BOAR; break;
                    default:                         mid = (ashen_rng_float01(&sim->rng) < 0.5f) ? MOUNT_DUSK_STEED : MOUNT_IRON_BOAR; break;
                }
            }
            world_drop_t md_drop;
            memset(&md_drop, 0, sizeof(md_drop));
            md_drop.active = true;
            md_drop.id = ++sim->next_entity_id;
            md_drop.region_id = m->region_id;
            md_drop.x = m->x - 0.6f;
            md_drop.y = m->y + 0.4f;
            md_drop.ttl = 120.0f;
            md_drop.has_item = true;
            item_rarity_t mrar = (m->archetype == MON_ASHEN_KING) ? RARITY_ARTIFACT :
                                 ((def->tier == MTIER_MINIBOSS) ? RARITY_MYTHIC : RARITY_LEGENDARY);
            md_drop.item = rpg_make_mount(mid, mrar, &sim->rng);
            md_drop.owner_pid = wd.owner_pid;
            ashen_vec_push(&sim->drops, &md_drop);
            char mnote[96];
            snprintf(mnote, sizeof(mnote), "Legendary Mount Claimed: %s!", md_drop.item.name);
            push_notice(sim, m->region_id, mnote, 0xFFCC44u);
        }
    }
}

void sim_ensure_region(sim_world_t *sim, region_id_t r) {
    if (!sim || (int)r < 0 || r >= REGION_COUNT) return;
    if (sim->region_loaded[r]) return;
    world_generate_region(&sim->regions[r], r, sim->world_seed);
    sim->region_loaded[r] = true;

    const region_meta_t *rm = world_get_region_meta(r);
    float hmul = diff_hp_mul(sim->difficulty);
    if (r == REGION_ASHEN_THRONE) {
        monster_inst_t boss;
        monster_spawn(&boss, ++sim->next_entity_id, MON_ASHEN_KING, r, 64.0f, 36.0f, rm->max_level);
        boss.max_hp = boss.hp = ASHEN_MAX(1, (int32_t)((float)boss.max_hp * hmul));
        ashen_vec_push(&sim->monsters, &boss);
        return;
    }

    int count = (r == REGION_FORGOTTEN_LANDS) ? 10 : 18;
    for (int i = 0; i < count; i++) {
        for (int tries = 0; tries < 24; tries++) {
            int tx = ashen_rng_range_i32(&sim->rng, 22, WORLD_MAP_W - 12);
            int ty = ashen_rng_range_i32(&sim->rng, 8, WORLD_MAP_H - 8);
            if (world_tile_is_solid(&sim->regions[r], tx, ty)) continue;
            if ((sim->regions[r].tiles[ty * WORLD_MAP_W + tx].flags & TILE_FLAG_SAFE) != 0u) continue;
            monster_archetype_t arch = monsters_pick_for_region(r, &sim->rng, (i % 4 == 0));
            monster_inst_t m;
            uint8_t lv = (uint8_t)ashen_rng_range_i32(&sim->rng, rm->min_level, rm->max_level);
            monster_spawn(&m, ++sim->next_entity_id, arch, r, (float)tx + 0.5f, (float)ty + 0.5f, lv);
            m.max_hp = m.hp = ASHEN_MAX(1, (int32_t)((float)m.max_hp * hmul));
            ashen_vec_push(&sim->monsters, &m);
            break;
        }
    }

    /* Region Mini-Boss (except Forgotten Lands safe hub) */
    if (r >= REGION_GLOOMY_FOREST && r <= REGION_CITADEL) {
        monster_archetype_t mb = monsters_get_region_miniboss(r);
        int bx = WORLD_MAP_W - 22, by = 36;
        for (int dy = -4; dy <= 4; dy++) {
            for (int dx = -4; dx <= 4; dx++) {
                if (!world_tile_is_solid(&sim->regions[r], bx + dx, by + dy)) {
                    monster_inst_t m;
                    monster_spawn(&m, ++sim->next_entity_id, mb, r, (float)(bx + dx) + 0.5f, (float)(by + dy) + 0.5f, rm->max_level);
                    m.max_hp = m.hp = ASHEN_MAX(1, (int32_t)((float)m.max_hp * hmul));
                    ashen_vec_push(&sim->monsters, &m);
                    return;
                }
            }
        }
    }
}

bool sim_world_init_ex(sim_world_t *sim, uint32_t seed, const char *server_name,
                       const char *save_dir, uint16_t max_players, loot_mode_t loot_mode,
                       world_difficulty_t diff, bool force_diff) {
    if (!sim) return false;
    memset(sim, 0, sizeof(*sim));
    sim->world_seed = seed ? seed : 0xA54E1337u;
    ashen_rng_seed(&sim->rng, sim->world_seed);
    ashen_strlcpy(sim->server_name, server_name ? server_name : "Ashen Realms", sizeof(sim->server_name));
    ashen_strlcpy(sim->save_dir, save_dir ? save_dir : "/data/ashen_saves", sizeof(sim->save_dir));
    pal_fs_mkdir_p(sim->save_dir);
    sim->max_players = max_players ? max_players : 16u;
    sim->loot_mode = (uint8_t)ASHEN_CLAMP((int)loot_mode, 0, LOOT_MODE_COUNT - 1);
    sim->difficulty = ((int)diff >= 0 && diff < DIFF_COUNT) ? (uint8_t)diff : (uint8_t)DIFF_NORMAL;
    sim->creative_god = (sim->difficulty == DIFF_CREATIVE);
    sim->players_cap = ASHEN_MAX((size_t)sim->max_players, 16u);
    sim->players = (sim_player_t *)calloc(sim->players_cap, sizeof(sim_player_t));
    if (!sim->players) return false;

    ashen_vec_init(&sim->monsters, sizeof(monster_inst_t));
    ashen_vec_init(&sim->projectiles, sizeof(projectile_t));
    ashen_vec_init(&sim->hazards, sizeof(hazard_zone_t));
    ashen_vec_init(&sim->drops, sizeof(world_drop_t));
    ashen_vec_init(&sim->fx, sizeof(fx_particle_t));
    event_bus_init(&sim->events);
    sim->next_entity_id = 1000u;

    sim_load_world_ab(sim);
    if (force_diff && (int)diff >= 0 && diff < DIFF_COUNT) {
        sim->difficulty = (uint8_t)diff;
        sim->creative_god = (diff == DIFF_CREATIVE);
    }
    sim_ensure_region(sim, REGION_FORGOTTEN_LANDS);
    sim_ensure_region(sim, REGION_GLOOMY_FOREST);
    return true;
}

bool sim_world_init(sim_world_t *sim, uint32_t seed, const char *server_name,
                    const char *save_dir, uint16_t max_players, loot_mode_t loot_mode) {
    return sim_world_init_ex(sim, seed, server_name, save_dir, max_players, loot_mode, DIFF_NORMAL, false);
}

void sim_world_free(sim_world_t *sim) {
    if (!sim) return;
    free(sim->players);
    ashen_vec_free(&sim->monsters);
    ashen_vec_free(&sim->projectiles);
    ashen_vec_free(&sim->hazards);
    ashen_vec_free(&sim->drops);
    ashen_vec_free(&sim->fx);
    event_bus_free(&sim->events);
    memset(sim, 0, sizeof(*sim));
}

sim_player_t *sim_find_player(sim_world_t *sim, uint32_t player_id) {
    if (!sim || player_id == 0u) return NULL;
    for (size_t i = 0u; i < sim->players_cap; i++) {
        if (sim->players[i].connected && sim->players[i].player_id == player_id) return &sim->players[i];
    }
    return NULL;
}

sim_player_t *sim_find_player_by_peer(sim_world_t *sim, int peer_idx) {
    if (!sim || peer_idx < 0) return NULL;
    for (size_t i = 0u; i < sim->players_cap; i++) {
        if (sim->players[i].connected && sim->players[i].peer_idx == peer_idx) return &sim->players[i];
    }
    return NULL;
}

sim_player_t *sim_add_player(sim_world_t *sim, int peer_idx, const char *name,
                             rpg_class_t cls, uint64_t char_uuid, bool *out_loaded_save) {
    if (out_loaded_save) *out_loaded_save = false;
    if (!sim) return NULL;

    size_t slot = sim->players_cap;
    for (size_t i = 0u; i < sim->players_cap; i++) {
        if (!sim->players[i].connected) { slot = i; break; }
    }
    if (slot == sim->players_cap) return NULL;

    sim_player_t *p = &sim->players[slot];
    memset(p, 0, sizeof(*p));
    p->connected = true;
    p->peer_idx = peer_idx;
    p->player_id = (uint32_t)(slot + 1u);
    p->session_token = ashen_rng_next_u32(&sim->rng) | 1u;

    bool loaded = false;
    if (char_uuid != 0ULL) {
        loaded = sim_load_player_ab(sim, char_uuid, &p->sheet, &p->region_id, &p->x, &p->y);
    }
    if (!loaded) {
        uint64_t seed = ashen_hash_u64(char_uuid ? char_uuid : (uint64_t)sim->world_seed ^ (uint64_t)p->player_id);
        rpg_sheet_init(&p->sheet, name, cls, seed);
        if (char_uuid != 0ULL) p->sheet.char_uuid = char_uuid;
        p->region_id = REGION_FORGOTTEN_LANDS;
        sim_ensure_region(sim, REGION_FORGOTTEN_LANDS);
        p->x = (float)sim->regions[0].spawn_x + 0.5f;
        p->y = (float)sim->regions[0].spawn_y + 0.5f;
    } else {
        if (name && *name && strcmp(p->sheet.name, name) != 0) {
            ashen_strlcpy(p->sheet.name, name, sizeof(p->sheet.name));
        }
        if (p->region_id >= REGION_COUNT) p->region_id = REGION_FORGOTTEN_LANDS;
        sim_ensure_region(sim, (region_id_t)p->region_id);
    }
    p->aim_x = 1.0f;
    p->aim_y = 0.0f;
    p->pet_x = p->x - 1.4f;
    p->pet_y = p->y + 0.6f;
    p->pet_cd = 1.0f;
    p->rpg_dirty = true;
    if (out_loaded_save) *out_loaded_save = loaded;
    return p;
}

void sim_remove_player(sim_world_t *sim, uint32_t player_id) {
    sim_player_t *p = sim_find_player(sim, player_id);
    if (!p) return;
    sim_save_player_ab(sim, p);
    if (p->party_id != 0u) sim_handle_party_cmd(sim, p, PCMD_LEAVE, 0u, NULL, 0u);
    p->connected = false;
}

static void cast_skill_from_class(sim_world_t *sim, sim_player_t *p, rpg_class_t cls, int slot, bool is_hybrid) {
    if (!p || p->downed || slot < 0 || slot >= RPG_PASSIVE_SLOT || (int)cls < 0 || cls >= CLASS_COUNT) return;
    const rpg_class_def_t *cd = rpg_get_class_def(cls);
    const rpg_skill_def_t *sk = &cd->skills[slot];
    bool free_cast = (sim->difficulty == DIFF_CREATIVE && sim->creative_god);
    if (!free_cast) {
        if (is_hybrid ? (p->hybrid_cd > 0.0f) : (p->sheet.skill_cd[slot] > 0.0f)) return;
        if (p->sheet.mana < (int32_t)sk->mana_cost) return;
    }

    bool locked = rpg_sheet_is_xp_locked(&p->sheet);
    uint8_t srank = locked ? 1u : p->sheet.primary_skill_ranks[slot];
    if (!free_cast) p->sheet.mana -= (int32_t)sk->mana_cost;
    float haste = 1.0f - ASHEN_MIN(0.35f, (float)p->sheet.eff_attrs[ATTR_SPD] * 0.012f);
    float cd_val = free_cast ? ASHEN_MIN(0.15f, sk->cooldown_s * 0.08f) : (sk->cooldown_s * haste);
    if (is_hybrid) p->hybrid_cd = cd_val;
    else           p->sheet.skill_cd[slot] = cd_val;

    int32_t wpow = p->sheet.has_equipped[SLOT_WEAPON] && !locked
                 ? (p->sheet.equipped[SLOT_WEAPON].power + p->sheet.equipped[SLOT_WEAPON].upgrade * 3)
                 : 10;
    float stat_pow = 0.0f;
    if (cls == CLASS_MAGE || cls == CLASS_NECROMANCER) {
        stat_pow = (float)p->sheet.eff_attrs[ATTR_INT] * 2.4f;
    } else if (cls == CLASS_ARCHER || cls == CLASS_ROGUE) {
        stat_pow = (float)p->sheet.eff_attrs[ATTR_AGI] * 2.2f;
    } else if (cls == CLASS_PALADIN) {
        stat_pow = (float)p->sheet.eff_attrs[ATTR_STR] * 1.6f + (float)p->sheet.eff_attrs[ATTR_INT] * 1.1f;
    } else {
        stat_pow = (float)p->sheet.eff_attrs[ATTR_STR] * 2.3f;
    }
    /* Multiclass characters draw highest weapon/hybrid affinity cleanly */
    if (!locked && p->sheet.hybrid_class < CLASS_COUNT) {
        stat_pow = ASHEN_MAX(stat_pow, ((float)p->sheet.eff_attrs[ATTR_STR] + (float)p->sheet.eff_attrs[ATTR_INT]) * 1.3f);
    }
    float total_power = ((float)wpow + stat_pow) * sk->power_scale * (1.0f + (float)(srank - 1) * 0.14f);

    float ax = p->aim_x, ay = p->aim_y;
    float alen = ashen_sqrtf_approx(ax * ax + ay * ay);
    if (alen < 0.01f) { ax = 1.0f; ay = 0.0f; } else { ax /= alen; ay /= alen; }

    world_region_t *reg = &sim->regions[p->region_id];
    monster_inst_t *ms = (monster_inst_t *)sim->monsters.data;

    if (sk->shape == SKILL_KIND_BUFF) {
        int32_t heal = (int32_t)((float)p->sheet.max_hp * 0.25f + (float)p->sheet.eff_attrs[ATTR_INT] * 2.5f);
        p->sheet.hp = ASHEN_MIN(p->sheet.max_hp, p->sheet.hp + heal);
        if (sk->dmg_type == DMG_HOLY) combat_clear_negative_statuses(&p->statuses);
        spawn_fx(sim, p->region_id, p->x, p->y, '+', sk->color_rgb, (int16_t)heal);
        p->rpg_dirty = true;
        return;
    }

    if (sk->shape == SKILL_KIND_DASH) {
        spawn_fx(sim, p->region_id, p->x, p->y, '~', sk->color_rgb, 0);
        phys_move_slide(reg, world_tile_is_solid, &p->x, &p->y, 0.38f, ax * sk->range, ay * sk->range);
        p->dodge_timer = 0.32f;
        spawn_fx(sim, p->region_id, p->x, p->y, sk->fx_char, sk->color_rgb, 0);
        if (p->sheet.active_class == CLASS_MAGE) {
            int32_t ward_heal = (int32_t)((float)p->sheet.max_hp * 0.14f + (float)p->sheet.eff_attrs[ATTR_INT] * 1.4f);
            p->sheet.hp = ASHEN_MIN(p->sheet.max_hp, p->sheet.hp + ward_heal);
            spawn_fx(sim, p->region_id, p->x, p->y - 0.6f, '+', sk->color_rgb, (int16_t)ward_heal);
        }
        for (size_t i = 0u; i < sim->monsters.count; i++) {
            if (!ms[i].alive || ms[i].region_id != p->region_id || ms[i].owner_player_id != 0u) continue;
            float dx = ms[i].x - p->x, dy = ms[i].y - p->y;
            if (dx * dx + dy * dy <= sk->radius * sk->radius) {
                const monster_def_t *md = monsters_get_def(ms[i].archetype);
                combat_hit_result_t r = combat_resolve_hit(&sim->rng, total_power, sk->dmg_type,
                    p->sheet.eff_attrs[ATTR_CRIT], 0, false, md->base_def, md->res, &p->statuses, &ms[i].statuses);
                ms[i].hp -= r.final_dmg;
                ms[i].hit_flash_t = 0.16f;
                if (sk->status_proc != STATUS_NONE && ashen_rng_float01(&sim->rng) <= sk->status_chance) {
                    combat_apply_status(&ms[i].statuses, sk->status_proc, 3.5f, total_power * 0.25f, p->player_id);
                }
                spawn_fx(sim, p->region_id, ms[i].x, ms[i].y, sk->fx_char, sk->color_rgb, (int16_t)r.final_dmg);
                if (ms[i].hp <= 0) on_monster_killed(sim, &ms[i], p);
            }
        }
        p->rpg_dirty = true;
        return;
    }

    if (sk->shape == SKILL_KIND_CHAIN) {
        float cx = p->x, cy = p->y;
        uint32_t hit_ids[4] = { 0u, 0u, 0u, 0u };
        int hits = 0;
        for (int hop = 0; hop < 4; hop++) {
            float best_d2 = (hop == 0) ? (sk->range * sk->range) : ((sk->radius + 5.0f) * (sk->radius + 5.0f));
            int best_idx = -1;
            for (size_t i = 0u; i < sim->monsters.count; i++) {
                if (!ms[i].alive || ms[i].region_id != p->region_id || ms[i].owner_player_id != 0u) continue;
                bool dup = false;
                for (int h = 0; h < hits; h++) if (hit_ids[h] == ms[i].id) { dup = true; break; }
                if (dup) continue;
                float dx = ms[i].x - cx, dy = ms[i].y - cy;
                float d2 = dx * dx + dy * dy;
                if (d2 <= best_d2) { best_d2 = d2; best_idx = (int)i; }
            }
            if (best_idx < 0) break;
            monster_inst_t *tgt = &ms[best_idx];
            hit_ids[hits++] = tgt->id;
            for (int seg = 1; seg <= 3; seg++) {
                float t = (float)seg * 0.25f;
                spawn_fx(sim, p->region_id, cx + (tgt->x - cx) * t, cy + (tgt->y - cy) * t, '~', sk->color_rgb, 0);
            }
            const monster_def_t *md = monsters_get_def(tgt->archetype);
            combat_hit_result_t r = combat_resolve_hit(&sim->rng, total_power * (1.0f - (float)hop * 0.12f), sk->dmg_type,
                p->sheet.eff_attrs[ATTR_CRIT], 0, false, md->base_def, md->res, &p->statuses, &tgt->statuses);
            tgt->hp -= r.final_dmg;
            tgt->hit_flash_t = 0.18f;
            if (sk->status_proc != STATUS_NONE && ashen_rng_float01(&sim->rng) <= sk->status_chance) {
                combat_apply_status(&tgt->statuses, sk->status_proc, 2.2f, total_power * 0.2f, p->player_id);
            }
            cx = tgt->x; cy = tgt->y;
            spawn_fx(sim, p->region_id, cx, cy - 0.4f, sk->fx_char, r.was_crit ? 0xFFFF77u : sk->color_rgb, (int16_t)r.final_dmg);
            if (tgt->hp <= 0) on_monster_killed(sim, tgt, p);
        }
        p->rpg_dirty = true;
        return;
    }

    if (sk->shape == SKILL_KIND_VORTEX) {
        float vx = p->x + ax * (sk->range * 0.70f);
        float vy = p->y + ay * (sk->range * 0.70f);
        world_reveal_secret_at(reg, (int)vx, (int)vy);
        hazard_zone_t hz;
        memset(&hz, 0, sizeof(hz));
        hz.active = true;
        hz.id = ++sim->next_entity_id;
        hz.owner_id = p->player_id;
        hz.from_player = true;
        hz.region_id = p->region_id;
        hz.dmg_type = (uint8_t)sk->dmg_type;
        hz.status_proc = (uint8_t)sk->status_proc;
        hz.x = vx;
        hz.y = vy;
        hz.radius = sk->radius;
        hz.ttl = 4.0f;
        hz.dps = total_power * 0.55f;
        hz.glyph = '@';
        hz.color_rgb = sk->color_rgb;
        ashen_vec_push(&sim->hazards, &hz);
        spawn_fx(sim, p->region_id, vx, vy, sk->fx_char, sk->color_rgb, 0);
        for (size_t i = 0u; i < sim->monsters.count; i++) {
            if (!ms[i].alive || ms[i].region_id != p->region_id || ms[i].owner_player_id != 0u) continue;
            float dx = vx - ms[i].x, dy = vy - ms[i].y;
            float d2 = dx * dx + dy * dy;
            if (d2 <= (sk->radius + 2.5f) * (sk->radius + 2.5f)) {
                phys_move_slide(reg, world_tile_is_solid, &ms[i].x, &ms[i].y, 0.35f, dx * 0.45f, dy * 0.45f);
                const monster_def_t *md = monsters_get_def(ms[i].archetype);
                combat_hit_result_t r = combat_resolve_hit(&sim->rng, total_power * 0.75f, sk->dmg_type,
                    p->sheet.eff_attrs[ATTR_CRIT], 0, false, md->base_def, md->res, &p->statuses, &ms[i].statuses);
                ms[i].hp -= r.final_dmg;
                ms[i].hit_flash_t = 0.16f;
                if (sk->status_proc != STATUS_NONE) combat_apply_status(&ms[i].statuses, sk->status_proc, 4.0f, total_power * 0.25f, p->player_id);
                spawn_fx(sim, p->region_id, ms[i].x, ms[i].y - 0.5f, sk->fx_char, sk->color_rgb, (int16_t)r.final_dmg);
                if (ms[i].hp <= 0) on_monster_killed(sim, &ms[i], p);
            }
        }
        p->rpg_dirty = true;
        return;
    }

    if (sk->shape == SKILL_KIND_SUMMON) {
        monster_inst_t m;
        monster_spawn(&m, ++sim->next_entity_id, MON_PLAYER_MINION, (region_id_t)p->region_id,
                      p->x + ax * 1.5f, p->y + ay * 1.5f, locked ? 1u : (uint8_t)p->sheet.primary_level);
        m.owner_player_id = p->player_id;
        m.max_hp += p->sheet.eff_attrs[ATTR_INT] * 12;
        m.hp = m.max_hp;
        ashen_vec_push(&sim->monsters, &m);
        spawn_fx(sim, p->region_id, m.x, m.y, 's', sk->color_rgb, 0);
        return;
    }

    if (sk->shape == SKILL_KIND_PROJECTILE) {
        projectile_t pr;
        memset(&pr, 0, sizeof(pr));
        pr.active = true;
        pr.id = ++sim->next_entity_id;
        pr.owner_id = p->player_id;
        pr.from_player = true;
        pr.region_id = p->region_id;
        pr.dmg_type = (uint8_t)sk->dmg_type;
        pr.status_proc = (uint8_t)sk->status_proc;
        pr.status_chance = sk->status_chance;
        pr.x = p->x + ax * 0.6f;
        pr.y = p->y + ay * 0.6f;
        pr.vx = ax * 16.0f;
        pr.vy = ay * 16.0f;
        pr.radius = sk->radius;
        pr.ttl = sk->range / 16.0f;
        pr.damage = total_power;
        pr.glyph = sk->fx_char;
        pr.color_rgb = sk->color_rgb;
        ashen_vec_push(&sim->projectiles, &pr);
        return;
    }

    /* Primary melee or AoE burst */
    float cx = (sk->shape == SKILL_KIND_AOE_SELF) ? p->x : (p->x + ax * (sk->range * 0.65f));
    float cy = (sk->shape == SKILL_KIND_AOE_SELF) ? p->y : (p->y + ay * (sk->range * 0.65f));
    world_reveal_secret_at(reg, (int)cx, (int)cy);
    spawn_fx(sim, p->region_id, cx, cy, sk->fx_char, sk->color_rgb, 0);
    if (sk->status_proc == STATUS_BURN && sk->radius >= 2.0f) {
        hazard_zone_t hz;
        memset(&hz, 0, sizeof(hz));
        hz.active = true;
        hz.id = ++sim->next_entity_id;
        hz.owner_id = p->player_id;
        hz.from_player = true;
        hz.region_id = p->region_id;
        hz.dmg_type = (uint8_t)sk->dmg_type;
        hz.status_proc = (uint8_t)sk->status_proc;
        hz.x = cx; hz.y = cy;
        hz.radius = sk->radius * 0.85f;
        hz.ttl = 3.5f;
        hz.dps = total_power * 0.40f;
        hz.glyph = '^';
        hz.color_rgb = ASHEN_RGB(255, 115, 35);
        ashen_vec_push(&sim->hazards, &hz);
    }

    for (size_t i = 0u; i < sim->monsters.count; i++) {
        if (!ms[i].alive || ms[i].region_id != p->region_id || ms[i].owner_player_id != 0u) continue;
        const monster_def_t *md = monsters_get_def(ms[i].archetype);
        float extra_r = (md->size_cells >= 5) ? 2.0f : (md->size_cells >= 3 ? 1.0f : 0.4f);
        float dx = ms[i].x - cx, dy = ms[i].y - cy;
        float rsum = sk->radius + extra_r;
        if (dx * dx + dy * dy <= rsum * rsum) {
            combat_hit_result_t r = combat_resolve_hit(&sim->rng, total_power, sk->dmg_type,
                p->sheet.eff_attrs[ATTR_CRIT], 0, false, md->base_def, md->res, &p->statuses, &ms[i].statuses);
            ms[i].hp -= r.final_dmg;
            ms[i].hit_flash_t = 0.16f;
            if (sk->status_proc != STATUS_NONE && ashen_rng_float01(&sim->rng) <= sk->status_chance) {
                combat_apply_status(&ms[i].statuses, sk->status_proc, 4.0f, total_power * 0.25f, p->player_id);
            }
            if (p->sheet.active_class == CLASS_NECROMANCER && sk->status_proc == STATUS_HEAL) {
                p->sheet.hp = ASHEN_MIN(p->sheet.max_hp, p->sheet.hp + r.final_dmg / 4);
            }
            uint32_t pop_col = r.was_vulnerable ? 0xFFFF55u : (r.was_crit ? 0xFF8833u : sk->color_rgb);
            spawn_fx(sim, p->region_id, ms[i].x, ms[i].y - 0.5f, sk->fx_char, pop_col, (int16_t)r.final_dmg);
            if (ms[i].hp <= 0) on_monster_killed(sim, &ms[i], p);
        }
    }
    p->rpg_dirty = true;
}

void sim_apply_input(sim_world_t *sim, sim_player_t *p, const client_input_cmd_t *cmd, float dt) {
    if (!sim || !p || !cmd || !p->connected) return;
    p->last_input_seq = (uint16_t)cmd->seq;
    p->last_input = *cmd;
    if (cmd->aim_x != 0.0f || cmd->aim_y != 0.0f) {
        p->aim_x = cmd->aim_x;
        p->aim_y = cmd->aim_y;
    }
    if (p->downed) return;

    world_region_t *reg = &sim->regions[p->region_id];
    p->blocking = (cmd->flags & INPUT_FLAG_BLOCK) != 0u;

    if ((cmd->flags & INPUT_FLAG_DODGE) && p->dodge_cd <= 0.0f && p->sheet.stamina >= 25) {
        p->sheet.stamina -= 25;
        p->dodge_timer = 0.28f;
        p->dodge_cd = 1.6f;
        float dx = (float)cmd->move_x, dy = (float)cmd->move_y;
        if (dx == 0.0f && dy == 0.0f) { dx = p->aim_x; dy = p->aim_y; }
        float l = ashen_sqrtf_approx(dx * dx + dy * dy);
        if (l > 0.01f) phys_move_slide(reg, world_tile_is_solid, &p->x, &p->y, 0.35f, (dx / l) * 3.5f, (dy / l) * 3.5f);
        spawn_fx(sim, p->region_id, p->x, p->y, '>', ASHEN_RGB(180, 235, 255), 0);
    }

    if (!combat_status_is_stunned(&p->statuses) && (cmd->move_x != 0 || cmd->move_y != 0)) {
        float mx = (float)ASHEN_CLAMP(cmd->move_x, -1, 1);
        float my = (float)ASHEN_CLAMP(cmd->move_y, -1, 1);
        float ml = ashen_sqrtf_approx(mx * mx + my * my);
        mx /= ml; my /= ml;
        float speed = 5.2f + (float)p->sheet.eff_attrs[ATTR_SPD] * 0.16f;
        if (p->blocking) speed *= 0.55f;
        if (!rpg_sheet_is_xp_locked(&p->sheet) && p->sheet.mounted && p->sheet.has_equipped[SLOT_MOUNT]) {
            speed *= rpg_mount_speed_mul((mount_id_t)p->sheet.equipped[SLOT_MOUNT].sub_id);
            if ((sim->tick % 4u) == 0u) {
                uint32_t mcol = rpg_mount_color((mount_id_t)p->sheet.equipped[SLOT_MOUNT].sub_id);
                spawn_fx(sim, p->region_id, p->x - mx * 0.8f, p->y + 0.2f, ',', mcol, 0);
            }
        }
        speed *= combat_status_speed_mul(&p->statuses);
        phys_move_slide(reg, world_tile_is_solid, &p->x, &p->y, 0.35f, mx * speed * dt, my * speed * dt);
    }

    if (cmd->flags & INPUT_FLAG_ATTACK) cast_skill_from_class(sim, p, (rpg_class_t)p->sheet.active_class, 0, false);
    if (cmd->flags & INPUT_FLAG_SKILL1) cast_skill_from_class(sim, p, (rpg_class_t)p->sheet.active_class, 1, false);
    if (cmd->flags & INPUT_FLAG_SKILL2) cast_skill_from_class(sim, p, (rpg_class_t)p->sheet.active_class, 2, false);
    if (cmd->flags & INPUT_FLAG_SKILL3) cast_skill_from_class(sim, p, (rpg_class_t)p->sheet.active_class, 3, false);
    if (cmd->flags & INPUT_FLAG_SKILL4) cast_skill_from_class(sim, p, (rpg_class_t)p->sheet.active_class, 4, false);
    if (cmd->flags & INPUT_FLAG_SKILL5) cast_skill_from_class(sim, p, (rpg_class_t)p->sheet.active_class, 5, false);
    if ((cmd->flags & INPUT_FLAG_HYBRID) && p->sheet.hybrid_class < CLASS_COUNT &&
        p->sheet.hybrid_class != p->sheet.active_class && !rpg_sheet_is_xp_locked(&p->sheet)) {
        cast_skill_from_class(sim, p, (rpg_class_t)p->sheet.hybrid_class, 1, true);
    }

    if (cmd->flags & INPUT_FLAG_HEAL_POT) {
        for (int i = 0; i < (int)p->sheet.inv_count; i++) {
            if (p->sheet.inventory[i].kind == IKIND_CONSUMABLE &&
                (p->sheet.inventory[i].sub_id == CONS_HP_POTION ||
                 p->sheet.inventory[i].sub_id == CONS_GREATER_HP_POTION ||
                 p->sheet.inventory[i].sub_id == CONS_OMEGA_ELIXIR ||
                 p->sheet.inventory[i].sub_id == CONS_FORTITUDE_BREW)) {
                uint8_t cure = 0u; bool scroll = false;
                if (rpg_use_consumable(&p->sheet, i, &cure, &scroll)) {
                    spawn_fx(sim, p->region_id, p->x, p->y, '+', ASHEN_RGB(100, 255, 130), 0);
                    p->rpg_dirty = true;
                }
                break;
            }
        }
    }

    if (cmd->flags & INPUT_FLAG_INTERACT) {
        char msg[96] = {0};
        sim_handle_rpg_action(sim, p, RACT_INTERACT_OBJECT, 0, 0, msg, sizeof(msg));
        if (!msg[0]) sim_handle_rpg_action(sim, p, RACT_PICKUP_NEAREST, 0, 0, msg, sizeof(msg));
        if (msg[0]) push_notice(sim, p->region_id, msg, 0xFFDD88u);
    }
}

bool sim_handle_rpg_action(sim_world_t *sim, sim_player_t *p, rpg_action_t act,
                           int32_t a0, int32_t a1, char *out_msg, size_t cap) {
    if (!sim || !p || !p->connected) return false;
    world_region_t *reg = &sim->regions[p->region_id];
    bool ok = false;

    switch (act) {
        case RACT_SWITCH_CLASS:
            ok = rpg_sheet_switch_class(&p->sheet, (rpg_class_t)a0);
            if (ok && out_msg) {
                snprintf(out_msg, cap, "Switched to %s (%s)",
                         rpg_get_class_def((rpg_class_t)p->sheet.active_class)->name_en,
                         rpg_sheet_is_xp_locked(&p->sheet) ? "Practice Stance - No XP" : "Main Class Restored");
            }
            break;
        case RACT_REPROFILE_CLASS:
            ok = rpg_sheet_reprofile_class(&p->sheet, (rpg_class_t)a0, true);
            if (ok && out_msg) {
                const char *nm = rpg_get_class_def((rpg_class_t)p->sheet.primary_class)->name_en;
                if (p->sheet.hybrid_class < CLASS_COUNT) {
                    snprintf(out_msg, cap, "Trained as %s (Hybrid [6]: %s)!",
                             nm, rpg_get_class_def((rpg_class_t)p->sheet.hybrid_class)->name_en);
                } else {
                    snprintf(out_msg, cap, "Main Class changed to %s!", nm);
                }
            }
            break;
        case RACT_RESPEC_ATTRS:
            ok = rpg_sheet_respec_attrs(&p->sheet);
            if (out_msg) snprintf(out_msg, cap, ok ? "Attributes refunded!" : "Nothing to respec.");
            break;
        case RACT_ALLOC_ATTR:
            ok = rpg_sheet_alloc_attr(&p->sheet, (rpg_attr_t)a0);
            break;
        case RACT_UPGRADE_SKILL:
            ok = rpg_sheet_upgrade_skill(&p->sheet, (int)a0);
            break;
        case RACT_EQUIP_ITEM:
            ok = rpg_equip_from_inv(&p->sheet, (int)a0);
            break;
        case RACT_UNEQUIP_SLOT:
            ok = rpg_unequip_to_inv(&p->sheet, (equip_slot_t)a0);
            break;
        case RACT_USE_ITEM: {
            uint8_t used_sub = (a0 >= 0 && a0 < (int)p->sheet.inv_count) ? p->sheet.inventory[a0].sub_id : 0u;
            uint8_t cure = 0u; bool scroll = false;
            ok = rpg_use_consumable(&p->sheet, (int)a0, &cure, &scroll);
            if (ok && cure > 0u) combat_clear_negative_statuses(&p->statuses);
            if (ok && scroll) {
                int sp = (used_sub == CONS_FROST_SCROLL) ? 2 : ((used_sub == CONS_VORTEX_SCROLL) ? 4 : 1);
                cast_skill_from_class(sim, p, CLASS_MAGE, sp, true);
            }
            if (ok && used_sub == CONS_XP_TOME && out_msg) {
                snprintf(out_msg, cap, "Tome of Wisdom studied! +450 XP (%s Lv.%u)",
                         rpg_get_class_def((rpg_class_t)p->sheet.primary_class)->name_en,
                         (unsigned)p->sheet.primary_level);
            }
            break;
        }
        case RACT_UPGRADE_GEAR: {
            bool free_c = (sim->difficulty == DIFF_CREATIVE);
            uint32_t saved_g = p->sheet.gold;
            if (free_c && a0 >= 0 && a0 < (int)p->sheet.inv_count && p->sheet.inventory[a0].kind < EQUIP_SLOT_COUNT &&
                p->sheet.inventory[a0].upgrade < 10u) {
                rpg_item_t *it = &p->sheet.inventory[a0];
                it->upgrade++;
                it->power = (int16_t)(it->power + 4 + (int)it->rarity);
                if (out_msg) snprintf(out_msg, cap, "[Creative] Tempered %s -> +%u!", it->name, (unsigned)it->upgrade);
                ok = true;
            } else {
                (void)saved_g;
                ok = rpg_upgrade_item(&p->sheet, (int)a0, out_msg ? out_msg : (char[64]){0}, out_msg ? cap : 64u);
            }
            break;
        }
        case RACT_ENCHANT_GEAR:
            if (sim->difficulty == DIFF_CREATIVE && a0 >= 0 && a0 < (int)p->sheet.inv_count && p->sheet.inventory[a0].kind < EQUIP_SLOT_COUNT) {
                rpg_item_t *it = &p->sheet.inventory[a0];
                dmg_type_t elem = (dmg_type_t)ASHEN_CLAMP(a1, 0, DMG_TYPE_COUNT - 1);
                it->dmg_type = (uint8_t)elem;
                it->enchant_id = (uint8_t)(elem + 1);
                it->res_bonus[elem] = (int8_t)ASHEN_MIN(40, it->res_bonus[elem] + 10);
                it->attr_bonus[ATTR_INT] = (int16_t)(it->attr_bonus[ATTR_INT] + 2);
                if (out_msg) snprintf(out_msg, cap, "[Creative] Enchanted %s with %s!", it->name, rpg_dmg_type_name(elem));
                ok = true;
            } else {
                ok = rpg_enchant_item(&p->sheet, (int)a0, (dmg_type_t)a1, out_msg ? out_msg : (char[64]){0}, out_msg ? cap : 64u);
            }
            break;
        case RACT_CRAFT_RECIPE:
            if (sim->difficulty == DIFF_CREATIVE && a0 >= 0 && a0 < rpg_get_recipe_count()) {
                rpg_item_t gift = (a0 == 0) ? rpg_make_consumable(CONS_HP_POTION, 2u) :
                                  (a0 == 1) ? rpg_make_consumable(CONS_GREATER_HP_POTION, 2u) :
                                  (a0 == 2) ? rpg_generate_loot(&sim->rng, (int)p->sheet.primary_level + 4, 25.0f, true, true) :
                                  (a0 == 3) ? rpg_generate_loot(&sim->rng, (int)p->sheet.primary_level + 4, 25.0f, true, true) :
                                  (a0 == 4) ? rpg_make_consumable(CONS_SCROLL_SANCTUARY, 2u) :
                                  (a0 == 5) ? rpg_make_consumable(CONS_OMEGA_ELIXIR, 2u) :
                                  (a0 == 6) ? rpg_make_consumable(CONS_XP_TOME, 2u) :
                                              rpg_make_unique_relic((int)p->sheet.primary_level / 4 + 3, &sim->rng);
                if (a0 == 2) gift.kind = IKIND_WEAPON;
                if (a0 == 3) gift.kind = IKIND_ARMOR;
                ok = rpg_inv_add(&p->sheet, &gift);
                if (out_msg) snprintf(out_msg, cap, ok ? "[Creative] Crafted %s!" : "Inventory full!", gift.name);
            } else {
                ok = rpg_craft_recipe(&p->sheet, (int)a0, &sim->rng, out_msg ? out_msg : (char[64]){0}, out_msg ? cap : 64u);
            }
            break;
        case RACT_SHOP_BUY: {
            static const uint32_t costs[6] = { 30u, 85u, 40u, 110u, 150u, 280u };
            bool free_c = (sim->difficulty == DIFF_CREATIVE);
            if (a0 >= 0 && a0 < 6 && (free_c || p->sheet.gold >= costs[a0])) {
                rpg_item_t bought = (a0 == 0) ? rpg_make_consumable(CONS_HP_POTION, 1u) :
                                    (a0 == 1) ? rpg_make_consumable(CONS_GREATER_HP_POTION, 1u) :
                                    (a0 == 2) ? rpg_make_consumable(CONS_MANA_ELIXIR, 1u) :
                                    (a0 == 3) ? rpg_generate_loot(&sim->rng, (int)p->sheet.primary_level + 1, (float)p->sheet.eff_attrs[ATTR_LUCK], true, false) :
                                    (a0 == 4) ? rpg_make_consumable(CONS_FROST_SCROLL, 1u) :
                                                rpg_make_consumable(CONS_XP_TOME, 1u);
                if (rpg_inv_add(&p->sheet, &bought)) {
                    if (!free_c) p->sheet.gold -= costs[a0];
                    ok = true;
                    if (out_msg) snprintf(out_msg, cap, "Purchased %s!", bought.name);
                } else if (out_msg) {
                    snprintf(out_msg, cap, "Inventory full!");
                }
            } else if (out_msg) {
                snprintf(out_msg, cap, "Not enough gold!");
            }
            break;
        }
        case RACT_SHOP_SELL:
            if (a0 >= 0 && a0 < (int)p->sheet.inv_count) {
                uint32_t val = ASHEN_MAX(5u, p->sheet.inventory[a0].gold_value / 2u);
                p->sheet.gold += val;
                rpg_inv_remove(&p->sheet, (int)a0, 1u);
                ok = true;
                if (out_msg) snprintf(out_msg, cap, "Sold item for %ug.", (unsigned)val);
            }
            break;
        case RACT_PICKUP_NEAREST: {
            world_drop_t *ds = (world_drop_t *)sim->drops.data;
            for (size_t i = 0u; i < sim->drops.count; i++) {
                if (!ds[i].active || ds[i].region_id != p->region_id) continue;
                float dx = ds[i].x - p->x, dy = ds[i].y - p->y;
                if (dx * dx + dy * dy <= 2.5f * 2.5f) {
                    if (ds[i].owner_pid != 0u && ds[i].owner_pid != p->player_id) continue;
                    p->sheet.gold += ds[i].gold;
                    bool took = true;
                    if (ds[i].has_item) took = rpg_inv_add(&p->sheet, &ds[i].item);
                    if (took) {
                        if (out_msg) {
                            if (ds[i].has_item) {
                                snprintf(out_msg, cap, "Picked up %s (+%ug)", ds[i].item.name, (unsigned)ds[i].gold);
                            } else {
                                snprintf(out_msg, cap, "Looted +%ug", (unsigned)ds[i].gold);
                            }
                        }
                        ashen_vec_swap_remove(&sim->drops, i);
                        ok = true;
                    } else if (out_msg) {
                        snprintf(out_msg, cap, "Inventory full!");
                    }
                    break;
                }
            }
            break;
        }
        case RACT_INTERACT_OBJECT: {
            world_reveal_secret_at(reg, (int)p->x, (int)p->y);
            world_obj_t *obj = world_find_obj_near(reg, p->x, p->y, 2.8f, 0);
            if (!obj) break;
            if (obj->kind == OBJ_PORTAL) {
                region_id_t dst = (region_id_t)obj->sub;
                sim_ensure_region(sim, dst);
                p->region_id = (uint8_t)dst;
                p->x = (float)obj->dest_x + 0.5f;
                p->y = (float)obj->dest_y + 0.5f;
                ok = true;
                if (out_msg) snprintf(out_msg, cap, "Entered %s", world_get_region_meta(dst)->name_en);
            } else if (obj->kind == OBJ_CHEST && obj->active) {
                obj->active = 0u;
                rpg_item_t loot = rpg_generate_loot(&sim->rng, world_get_region_meta(reg->id)->max_level,
                                                    (float)p->sheet.eff_attrs[ATTR_LUCK], true, obj->secret != 0u);
                uint32_t g = 40u + (uint32_t)reg->id * 25u;
                p->sheet.gold += g;
                rpg_inv_add(&p->sheet, &loot);
                float pc = obj->secret ? 0.25f : 0.04f;
                float mc = (obj->secret && reg->id >= REGION_ANCIENT_RUINS) ? 0.035f : 0.0f;
                if (mc > 0.0f && ashen_rng_float01(&sim->rng) < mc) {
                    mount_id_t mid = (mount_id_t)(1 + (ashen_rng_next_u32(&sim->rng) % (MOUNT_COUNT - 1)));
                    rpg_item_t mt_it = rpg_make_mount(mid, RARITY_MYTHIC, &sim->rng);
                    rpg_inv_add(&p->sheet, &mt_it);
                    if (out_msg) snprintf(out_msg, cap, "Chest: %s + MOUNT %s +%ug!", loot.name, mt_it.name, (unsigned)g);
                } else if (ashen_rng_float01(&sim->rng) < pc) {
                    pet_id_t pid = (pet_id_t)(1 + (ashen_rng_next_u32(&sim->rng) % (PET_COUNT - 2)));
                    rpg_item_t pet_it = rpg_make_pet(pid, obj->secret ? RARITY_LEGENDARY : RARITY_RARE, &sim->rng);
                    rpg_inv_add(&p->sheet, &pet_it);
                    if (out_msg) snprintf(out_msg, cap, "Chest: %s + PET %s +%ug!", loot.name, pet_it.name, (unsigned)g);
                } else if (out_msg) {
                    snprintf(out_msg, cap, "Chest: %s + %ug!", loot.name, (unsigned)g);
                }
                ok = true;
            } else if (obj->kind == OBJ_SHRINE && obj->active) {
                obj->active = 0u;
                p->sheet.hp = p->sheet.max_hp;
                p->sheet.mana = p->sheet.max_mana;
                combat_apply_status(&p->statuses, STATUS_HEAL, 8.0f, 15.0f, p->player_id);
                ok = true;
                if (out_msg) snprintf(out_msg, cap, "Shrine blessing restored HP/Mana!");
            } else if (obj->kind == OBJ_EVENT_OBELISK && obj->active) {
                obj->active = 0u;
                reg->world_event_active = true;
                reg->world_event_timer_ms = 45000u;
                snprintf(reg->world_event_name, sizeof(reg->world_event_name), "Cursed Rift Surge");
                for (int s = 0; s < 3; s++) {
                    monster_inst_t m;
                    monster_archetype_t arch = monsters_pick_for_region(reg->id, &sim->rng, true);
                    monster_spawn(&m, ++sim->next_entity_id, arch, reg->id,
                                  (float)obj->x + (float)(s - 1) * 2.5f, (float)obj->y + 2.5f,
                                  world_get_region_meta(reg->id)->max_level + 1);
                    ashen_vec_push(&sim->monsters, &m);
                }
                ok = true;
                if (out_msg) snprintf(out_msg, cap, "World Event: Cursed Rift Surge!");
            } else if (obj->kind >= OBJ_NPC_MERCHANT && obj->kind <= OBJ_NPC_ELDER) {
                if (obj->kind == OBJ_NPC_HEALER) {
                    p->sheet.hp = p->sheet.max_hp;
                    p->sheet.mana = p->sheet.max_mana;
                    combat_clear_negative_statuses(&p->statuses);
                }
                ok = true;
                if (out_msg) snprintf(out_msg, cap, "%s greets you. Open [B] Shop / [C] Craft.", obj->label);
            }
            break;
        }
        case RACT_RESPAWN:
            if (p->downed) {
                p->downed = false;
                p->region_id = REGION_FORGOTTEN_LANDS;
                p->x = (float)sim->regions[0].spawn_x + 0.5f;
                p->y = (float)sim->regions[0].spawn_y + 0.5f;
                p->sheet.hp = p->sheet.max_hp;
                p->sheet.mana = p->sheet.max_mana;
                combat_clear_negative_statuses(&p->statuses);
                ok = true;
            }
            break;
        case RACT_SET_LOOT_MODE:
            sim->loot_mode = (uint8_t)ASHEN_CLAMP(a0, 0, LOOT_MODE_COUNT - 1);
            ok = true;
            break;
        case RACT_SAVE_NOW:
            ok = sim_save_player_ab(sim, p) && sim_save_world_ab(sim);
            if (out_msg) snprintf(out_msg, cap, ok ? "Game saved." : "Save failed!");
            break;
        case RACT_TOGGLE_MOUNT:
            if (!p->sheet.has_equipped[SLOT_MOUNT] || p->sheet.equipped[SLOT_MOUNT].sub_id == MOUNT_NONE) {
                if (out_msg) snprintf(out_msg, cap, "Equip a Mount in Inventory [I] first!");
            } else {
                p->sheet.mounted = !p->sheet.mounted;
                ok = true;
                if (out_msg) snprintf(out_msg, cap, "%s %s.",
                                      p->sheet.mounted ? "Mounted" : "Dismounted",
                                      rpg_mount_name((mount_id_t)p->sheet.equipped[SLOT_MOUNT].sub_id));
            }
            break;
        case RACT_CREATIVE_SPAWN: {
            if (sim->difficulty != DIFF_CREATIVE) {
                if (out_msg) snprintf(out_msg, cap, "Available only in Creative worlds.");
                break;
            }
            if (a0 == 0 || a0 == 1) {
                rpg_item_t gen = rpg_generate_loot(&sim->rng, (int)p->sheet.primary_level + 15, 50.0f, true, true);
                if (a0 == 0) {
                    gen.kind = IKIND_WEAPON;
                } else if (gen.kind == IKIND_WEAPON) {
                    gen.kind = (uint8_t)ashen_rng_range_i32(&sim->rng, IKIND_ARMOR, IKIND_AMULET);
                }
                ok = rpg_inv_add(&p->sheet, &gen);
                if (out_msg) snprintf(out_msg, cap, ok ? "Conjured %s!" : "Inventory full!", gen.name);
            } else if (a0 == 2) {
                pet_id_t pid = (pet_id_t)(1 + ((sim->tick + p->sheet.inv_count) % (PET_COUNT - 1)));
                rpg_item_t pet_it = rpg_make_pet(pid, RARITY_ARTIFACT, &sim->rng);
                ok = rpg_inv_add(&p->sheet, &pet_it);
                if (out_msg) snprintf(out_msg, cap, ok ? "Summoned Pet: %s!" : "Inventory full!", pet_it.name);
            } else if (a0 == 3) {
                mount_id_t mid = (mount_id_t)(1 + ((sim->tick + p->sheet.inv_count) % (MOUNT_COUNT - 1)));
                rpg_item_t mt_it = rpg_make_mount(mid, RARITY_ARTIFACT, &sim->rng);
                ok = rpg_inv_add(&p->sheet, &mt_it);
                if (out_msg) snprintf(out_msg, cap, ok ? "Summoned Mount: %s!" : "Inventory full!", mt_it.name);
            } else if (a0 == 4) {
                rpg_item_t e0 = rpg_make_consumable(CONS_OMEGA_ELIXIR, 3u);
                rpg_item_t e1 = rpg_make_consumable(CONS_XP_TOME, 3u);
                rpg_item_t e2 = rpg_make_consumable(CONS_FROST_SCROLL, 2u);
                rpg_item_t e3 = rpg_make_consumable(CONS_VORTEX_SCROLL, 2u);
                rpg_inv_add(&p->sheet, &e0); rpg_inv_add(&p->sheet, &e1);
                rpg_inv_add(&p->sheet, &e2); rpg_inv_add(&p->sheet, &e3);
                ok = true;
                if (out_msg) snprintf(out_msg, cap, "Conjured Elixirs, Scrolls & XP Tomes!");
            } else if (a0 == 5) {
                for (int m = 0; m < MAT_COUNT; m++) {
                    rpg_item_t mat = rpg_make_material((material_id_t)m, 25u);
                    rpg_inv_add(&p->sheet, &mat);
                }
                ok = true;
                if (out_msg) snprintf(out_msg, cap, "Added x25 of all Crafting Materials!");
            } else if (a0 == 6) {
                rpg_item_t uq = rpg_make_unique_relic(9, &sim->rng);
                ok = rpg_inv_add(&p->sheet, &uq);
                if (out_msg) snprintf(out_msg, cap, ok ? "Forged Relic: %s!" : "Inventory full!", uq.name);
            } else if (a0 == 7) {
                p->sheet.gold += 5000u;
                p->sheet.hp = p->sheet.max_hp;
                p->sheet.mana = p->sheet.max_mana;
                p->sheet.stamina = p->sheet.max_stamina;
                ok = true;
                if (out_msg) snprintf(out_msg, cap, "+5000 Gold & Full Vitals!");
            } else if (a0 == 8) {
                bool lvl = false;
                rpg_sheet_grant_xp(&p->sheet, 2500u, &lvl);
                ok = true;
                if (out_msg) snprintf(out_msg, cap, "+2500 XP -> %s Lv.%u!",
                                      rpg_get_class_def((rpg_class_t)p->sheet.primary_class)->name_en,
                                      (unsigned)p->sheet.primary_level);
            } else if (a0 == 9) {
                monster_archetype_t mb = (p->region_id == REGION_ASHEN_THRONE) ? MON_ASHEN_KING :
                                         ((p->region_id == REGION_FORGOTTEN_LANDS) ? MON_BOSS_TREANT :
                                          monsters_get_region_miniboss((region_id_t)p->region_id));
                monster_inst_t m;
                uint8_t lv = world_get_region_meta((region_id_t)p->region_id)->max_level;
                monster_spawn(&m, ++sim->next_entity_id, mb, (region_id_t)p->region_id,
                              p->x + p->aim_x * 5.0f, p->y + p->aim_y * 4.0f, lv);
                ashen_vec_push(&sim->monsters, &m);
                ok = true;
                if (out_msg) snprintf(out_msg, cap, "Summoned %s!", monsters_get_def(mb)->name);
            }
            break;
        }
        case RACT_CREATIVE_TELEPORT:
            if (sim->difficulty == DIFF_CREATIVE && a0 >= 0 && a0 < REGION_COUNT) {
                region_id_t dst = (region_id_t)a0;
                sim_ensure_region(sim, dst);
                p->region_id = (uint8_t)dst;
                p->x = (float)sim->regions[dst].spawn_x + 0.5f;
                p->y = (float)sim->regions[dst].spawn_y + 0.5f;
                ok = true;
                if (out_msg) snprintf(out_msg, cap, "Traveled to %s!", world_get_region_meta(dst)->name_en);
            }
            break;
        case RACT_CREATIVE_TOGGLE_GOD:
            if (sim->difficulty == DIFF_CREATIVE) {
                sim->creative_god = !sim->creative_god;
                if (sim->creative_god) {
                    p->downed = false;
                    p->sheet.hp = p->sheet.max_hp;
                    p->sheet.mana = p->sheet.max_mana;
                    p->sheet.stamina = p->sheet.max_stamina;
                }
                ok = true;
                if (out_msg) snprintf(out_msg, cap, "Immortal Mode: %s", sim->creative_god ? "ON" : "OFF");
            }
            break;
        case RACT_SET_DIFFICULTY:
            if (a0 >= 0 && a0 < DIFF_COUNT) {
                sim->difficulty = (uint8_t)a0;
                sim->creative_god = (sim->difficulty == DIFF_CREATIVE);
                sim_save_world_ab(sim);
                ok = true;
                if (out_msg) snprintf(out_msg, cap, "World difficulty set to %s!", sim_difficulty_name((world_difficulty_t)a0));
            }
            break;
        default:
            break;
    }

    if (ok) p->rpg_dirty = true;
    return ok;
}

void sim_handle_party_cmd(sim_world_t *sim, sim_player_t *p, party_cmd_t cmd, uint32_t target_pid,
                          char *out_msg, size_t cap) {
    if (!sim || !p) return;
    switch (cmd) {
        case PCMD_CREATE:
            if (p->party_id != 0u) break;
            for (uint8_t i = 1u; i <= SIM_MAX_PARTIES; i++) {
                if (!sim->parties[i].active) {
                    sim->parties[i].active = true;
                    sim->parties[i].leader_pid = p->player_id;
                    sim->parties[i].members[0] = p->player_id;
                    sim->parties[i].count = 1u;
                    p->party_id = i;
                    if (out_msg) snprintf(out_msg, cap, "Party #%u formed.", (unsigned)i);
                    break;
                }
            }
            break;
        case PCMD_INVITE:
            if (p->party_id == 0u) sim_handle_party_cmd(sim, p, PCMD_CREATE, 0u, NULL, 0u);
            if (p->party_id != 0u) {
                sim->parties[p->party_id].pending_invite_pid = target_pid;
                if (out_msg) snprintf(out_msg, cap, "Invited player #%u to party.", (unsigned)target_pid);
            }
            break;
        case PCMD_ACCEPT:
            for (uint8_t i = 1u; i <= SIM_MAX_PARTIES; i++) {
                sim_party_t *pt = &sim->parties[i];
                if (pt->active && pt->pending_invite_pid == p->player_id && pt->count < 6u) {
                    pt->members[pt->count++] = p->player_id;
                    pt->pending_invite_pid = 0u;
                    p->party_id = i;
                    if (out_msg) snprintf(out_msg, cap, "Joined party #%u!", (unsigned)i);
                    break;
                }
            }
            break;
        case PCMD_LEAVE:
        case PCMD_KICK: {
            uint32_t rm_pid = (cmd == PCMD_KICK) ? target_pid : p->player_id;
            if (p->party_id == 0u) break;
            sim_party_t *pt = &sim->parties[p->party_id];
            for (uint8_t i = 0u; i < pt->count; i++) {
                if (pt->members[i] == rm_pid) {
                    for (uint8_t j = i; j + 1u < pt->count; j++) pt->members[j] = pt->members[j + 1u];
                    pt->count--;
                    sim_player_t *rp = sim_find_player(sim, rm_pid);
                    if (rp) rp->party_id = 0u;
                    break;
                }
            }
            if (pt->count == 0u) memset(pt, 0, sizeof(*pt));
            else if (pt->leader_pid == rm_pid) pt->leader_pid = pt->members[0];
            break;
        }
        case PCMD_REVIVE_ALLY: {
            sim_player_t *ally = sim_find_player(sim, target_pid);
            if (ally && ally->downed && ally->region_id == p->region_id) {
                float dx = ally->x - p->x, dy = ally->y - p->y;
                if (dx * dx + dy * dy <= 4.0f * 4.0f) {
                    ally->downed = false;
                    ally->sheet.hp = ASHEN_MAX(1, ally->sheet.max_hp / 2);
                    ally->rpg_dirty = true;
                    if (out_msg) snprintf(out_msg, cap, "Revived %s!", ally->sheet.name);
                }
            }
            break;
        }
    }
}

void sim_handle_trade_cmd(sim_world_t *sim, sim_player_t *p, trade_cmd_t cmd, uint32_t a0, uint32_t a1,
                          char *out_msg, size_t cap) {
    if (!sim || !p) return;
    sim_trade_t *tr = NULL;
    for (int i = 0; i < SIM_MAX_TRADES; i++) {
        if (sim->trades[i].active && (sim->trades[i].p1_id == p->player_id || sim->trades[i].p2_id == p->player_id)) {
            tr = &sim->trades[i];
            break;
        }
    }

    if (cmd == TCMD_REQUEST) {
        if (tr) return;
        sim_player_t *other = sim_find_player(sim, a0);
        if (!other || other->player_id == p->player_id) return;
        for (int i = 0; i < SIM_MAX_TRADES; i++) {
            if (!sim->trades[i].active) {
                sim->trades[i].active = true;
                sim->trades[i].p1_id = p->player_id;
                sim->trades[i].p2_id = other->player_id;
                sim->trades[i].p1_inv_idx = -1;
                sim->trades[i].p2_inv_idx = -1;
                if (out_msg) snprintf(out_msg, cap, "Trade offered to %s.", other->sheet.name);
                break;
            }
        }
        return;
    }

    if (!tr) return;
    bool is_p1 = (tr->p1_id == p->player_id);
    if (cmd == TCMD_CANCEL) {
        memset(tr, 0, sizeof(*tr));
        if (out_msg) snprintf(out_msg, cap, "Trade cancelled.");
    } else if (cmd == TCMD_ADD_ITEM) {
        if (is_p1) { tr->p1_inv_idx = (int)a0; tr->p1_lock = false; tr->p2_lock = false; }
        else       { tr->p2_inv_idx = (int)a0; tr->p1_lock = false; tr->p2_lock = false; }
    } else if (cmd == TCMD_SET_GOLD) {
        uint32_t g = ASHEN_MIN(a0, p->sheet.gold);
        if (is_p1) tr->p1_gold = g; else tr->p2_gold = g;
        tr->p1_lock = false; tr->p2_lock = false;
    } else if (cmd == TCMD_LOCK || cmd == TCMD_CONFIRM) {
        (void)a1;
        if (is_p1) tr->p1_lock = true; else tr->p2_lock = true;
        if (tr->p1_lock && tr->p2_lock) {
            sim_player_t *p1 = sim_find_player(sim, tr->p1_id);
            sim_player_t *p2 = sim_find_player(sim, tr->p2_id);
            if (p1 && p2 && p1->sheet.gold >= tr->p1_gold && p2->sheet.gold >= tr->p2_gold) {
                p1->sheet.gold = p1->sheet.gold - tr->p1_gold + tr->p2_gold;
                p2->sheet.gold = p2->sheet.gold - tr->p2_gold + tr->p1_gold;
                if (tr->p1_inv_idx >= 0 && tr->p1_inv_idx < (int)p1->sheet.inv_count) {
                    rpg_item_t it = p1->sheet.inventory[tr->p1_inv_idx];
                    if (rpg_inv_add(&p2->sheet, &it)) rpg_inv_remove(&p1->sheet, tr->p1_inv_idx, 1u);
                }
                if (tr->p2_inv_idx >= 0 && tr->p2_inv_idx < (int)p2->sheet.inv_count) {
                    rpg_item_t it = p2->sheet.inventory[tr->p2_inv_idx];
                    if (rpg_inv_add(&p1->sheet, &it)) rpg_inv_remove(&p2->sheet, tr->p2_inv_idx, 1u);
                }
                p1->rpg_dirty = true; p2->rpg_dirty = true;
                sim_save_player_ab(sim, p1);
                sim_save_player_ab(sim, p2);
                if (out_msg) snprintf(out_msg, cap, "Trade completed & saved!");
            }
            memset(tr, 0, sizeof(*tr));
        }
    }
}

void sim_world_step(sim_world_t *sim, float dt, uint32_t now_ms, net_endpoint_t *ep) {
    if (!sim) return;
    if (dt <= 0.0f || dt > 0.25f) dt = 0.05f;
    sim->tick++;

    /* Age notices */
    for (int i = 0; i < 8; i++) {
        if (sim->notices[i].in_use) {
            sim->notices[i].age_ms += (uint16_t)(dt * 1000.0f);
            if (sim->notices[i].age_ms > 5000u) sim->notices[i].in_use = false;
        }
    }

    /* Update Players: cooldowns, passive HP/Mana/Stamina regen, biome hazards, traps */
    for (size_t i = 0u; i < sim->players_cap; i++) {
        sim_player_t *p = &sim->players[i];
        if (!p->connected) continue;
        for (int k = 0; k < RPG_CLASS_SKILLS; k++) {
            if (p->sheet.skill_cd[k] > 0.0f) p->sheet.skill_cd[k] = ASHEN_MAX(0.0f, p->sheet.skill_cd[k] - dt);
        }
        if (p->hybrid_cd > 0.0f) p->hybrid_cd = ASHEN_MAX(0.0f, p->hybrid_cd - dt);
        if (p->dodge_timer > 0.0f) p->dodge_timer = ASHEN_MAX(0.0f, p->dodge_timer - dt);
        if (p->dodge_cd > 0.0f) p->dodge_cd = ASHEN_MAX(0.0f, p->dodge_cd - dt);
        if (p->downed) continue;

        if (sim->difficulty == DIFF_CREATIVE && sim->creative_god) {
            p->sheet.hp = p->sheet.max_hp;
            p->sheet.mana = p->sheet.max_mana;
            p->sheet.stamina = p->sheet.max_stamina;
        }

        p->regen_accum += dt;
        if (p->regen_accum >= 1.0f) {
            p->regen_accum -= 1.0f;
            int32_t h_rec = 2 + p->sheet.eff_attrs[ATTR_VIT] / 4;
            int32_t m_rec = 4 + p->sheet.eff_attrs[ATTR_INT] / 2;
            p->sheet.hp = ASHEN_MIN(p->sheet.max_hp, p->sheet.hp + h_rec);
            p->sheet.mana = ASHEN_MIN(p->sheet.max_mana, p->sheet.mana + m_rec);
            p->sheet.stamina = ASHEN_MIN(p->sheet.max_stamina, p->sheet.stamina + 18);
        }

        const world_tile_t *tl = world_get_tile(&sim->regions[p->region_id], (int)p->x, (int)p->y);
        if (tl && (tl->flags & TILE_FLAG_HAZARD)) {
            if (tl->kind == TILE_SWAMP_MIRE) {
                combat_apply_status(&p->statuses, STATUS_POISON, 2.0f, 6.0f, 0u);
            } else if (tl->kind == TILE_ICE) {
                combat_apply_status(&p->statuses, STATUS_FREEZE, 1.5f, 0.0f, 0u);
            }
        }

        world_obj_t *trap = world_find_obj_near(&sim->regions[p->region_id], p->x, p->y, 0.9f, OBJ_TRAP);
        if (trap && trap->active) {
            trap->active = 0u;
            trap->cooldown_ms = 8000u;
            damage_player(sim, p, 18.0f + (float)p->region_id * 4.0f,
                          (trap->sub == 2u) ? DMG_FIRE : DMG_PHYSICAL,
                          (trap->sub == 1u) ? STATUS_POISON : STATUS_BLEED, 0.90f, trap->id);
        }

        int32_t net_st = combat_tick_statuses(&p->statuses, dt,
            (p->last_input.move_x != 0 || p->last_input.move_y != 0),
            p->sheet.eff_res[DMG_POISON], p->sheet.eff_res[DMG_FIRE]);
        if (net_st != 0) {
            p->sheet.hp = ASHEN_CLAMP(p->sheet.hp + net_st, 0, p->sheet.max_hp);
            if (p->sheet.hp == 0) p->downed = true;
        }

        /* Collectible Companion Pet Follow + Combat/Support Assist */
        if (p->sheet.has_equipped[SLOT_PET] && p->sheet.equipped[SLOT_PET].sub_id != PET_NONE) {
            float tx = p->x - p->aim_x * 1.4f;
            float ty = p->y - p->aim_y * 1.1f + 0.6f;
            float dx = tx - p->pet_x, dy = ty - p->pet_y;
            float d2 = dx * dx + dy * dy;
            if (d2 > 144.0f) {
                p->pet_x = tx; p->pet_y = ty;
            } else {
                float alpha = ASHEN_MIN(1.0f, dt * 6.5f);
                p->pet_x += dx * alpha;
                p->pet_y += dy * alpha;
            }
            if (p->pet_cd > 0.0f) p->pet_cd -= dt;
            if (p->pet_cd <= 0.0f) {
                pet_id_t pid = (pet_id_t)p->sheet.equipped[SLOT_PET].sub_id;
                if (pid == PET_SANCTUM_OWL) {
                    if (p->sheet.hp < p->sheet.max_hp) {
                        int32_t h = 8 + (int32_t)p->sheet.primary_level * 2;
                        p->sheet.hp = ASHEN_MIN(p->sheet.max_hp, p->sheet.hp + h);
                        spawn_fx(sim, p->region_id, p->x, p->y - 0.5f, '+', rpg_pet_color(pid), (int16_t)h);
                        p->rpg_dirty = true;
                    }
                    p->pet_cd = 2.6f;
                } else {
                    monster_inst_t *ms = (monster_inst_t *)sim->monsters.data;
                    float best_d2 = 81.0f;
                    int best_mi = -1;
                    for (size_t mi = 0u; mi < sim->monsters.count; mi++) {
                        if (!ms[mi].alive || ms[mi].region_id != p->region_id || ms[mi].owner_player_id != 0u) continue;
                        float mdx = ms[mi].x - p->pet_x, mdy = ms[mi].y - p->pet_y;
                        float md2 = mdx * mdx + mdy * mdy;
                        if (md2 < best_d2) { best_d2 = md2; best_mi = (int)mi; }
                    }
                    if (best_mi >= 0) {
                        monster_inst_t *tm = &ms[best_mi];
                        const monster_def_t *md = monsters_get_def(tm->archetype);
                        float pdmg = 12.0f + (float)p->sheet.equipped[SLOT_PET].power + (float)p->sheet.primary_level * 3.0f;
                        combat_hit_result_t r = combat_resolve_hit(&sim->rng, pdmg,
                            (dmg_type_t)p->sheet.equipped[SLOT_PET].dmg_type, p->sheet.eff_attrs[ATTR_CRIT],
                            0, false, md->base_def, md->res, &p->statuses, &tm->statuses);
                        tm->hp -= r.final_dmg;
                        tm->hit_flash_t = 0.14f;
                        spawn_fx(sim, p->region_id, tm->x, tm->y - 0.4f, '*', rpg_pet_color(pid), (int16_t)r.final_dmg);
                        if (tm->hp <= 0) on_monster_killed(sim, tm, p);
                        p->pet_cd = 1.6f;
                    } else {
                        p->pet_cd = 0.5f;
                    }
                }
            }
        }
    }

    /* Update Region Trap cooldowns & World Events */
    for (int r = 0; r < REGION_COUNT; r++) {
        if (!sim->region_loaded[r]) continue;
        world_region_t *reg = &sim->regions[r];
        for (uint8_t oi = 0u; oi < reg->obj_count; oi++) {
            if (reg->objs[oi].kind == OBJ_TRAP && !reg->objs[oi].active) {
                uint32_t ms = (uint32_t)(dt * 1000.0f);
                if (reg->objs[oi].cooldown_ms <= ms) { reg->objs[oi].active = 1u; reg->objs[oi].cooldown_ms = 0u; }
                else reg->objs[oi].cooldown_ms -= ms;
            }
        }
        if (reg->world_event_active) {
            uint32_t ms = (uint32_t)(dt * 1000.0f);
            if (reg->world_event_timer_ms <= ms) { reg->world_event_active = false; reg->world_event_timer_ms = 0u; }
            else reg->world_event_timer_ms -= ms;
        }
    }

    /* Update Monsters AI + Status ticks */
    size_t m_idx = 0u;
    while (m_idx < sim->monsters.count) {
        monster_inst_t *ms = (monster_inst_t *)sim->monsters.data;
        monster_inst_t *m = &ms[m_idx];
        if (!m->alive) {
            ashen_vec_swap_remove(&sim->monsters, m_idx);
            continue;
        }
        const monster_def_t *def = monsters_get_def(m->archetype);

        int32_t net_hp = combat_tick_statuses(&m->statuses, dt, (m->vx != 0.0f || m->vy != 0.0f),
                                              def->res[DMG_POISON], def->res[DMG_FIRE]);
        if (net_hp < 0) {
            m->hp += net_hp;
            if (m->hp <= 0) {
                on_monster_killed(sim, m, NULL);
                m_idx++;
                continue;
            }
        }

        /* Target selection: nearest connected player (or hostile monster if allied minion) */
        bool has_tgt = false;
        float tx = 0.0f, ty = 0.0f;
        uint32_t tid = 0u;
        float best_d2 = def->aggro_range * def->aggro_range;

        if (m->owner_player_id != 0u) {
            for (size_t j = 0u; j < sim->monsters.count; j++) {
                monster_inst_t *em = &ms[j];
                if (!em->alive || em->region_id != m->region_id || em->owner_player_id != 0u) continue;
                float dx = em->x - m->x, dy = em->y - m->y;
                float d2 = dx * dx + dy * dy;
                if (d2 < best_d2) { best_d2 = d2; tx = em->x; ty = em->y; tid = em->id; has_tgt = true; }
            }
        } else {
            for (size_t j = 0u; j < sim->players_cap; j++) {
                sim_player_t *p = &sim->players[j];
                if (!p->connected || p->downed || p->region_id != m->region_id) continue;
                if ((sim->regions[p->region_id].tiles[(int)p->y * WORLD_MAP_W + (int)p->x].flags & TILE_FLAG_SAFE) != 0u) continue;
                float dx = p->x - m->x, dy = p->y - m->y;
                float d2 = dx * dx + dy * dy;
                if (d2 < best_d2) { best_d2 = d2; tx = p->x; ty = p->y; tid = p->player_id; has_tgt = true; }
            }
        }

        monster_ai_step(m, &sim->regions[m->region_id], dt, tx, ty, tid, has_tgt, &sim->rng, &s_ai_hooks, sim);
        m_idx++;
    }

    /* Update Projectiles */
    size_t pi = 0u;
    while (pi < sim->projectiles.count) {
        projectile_t *pr = &((projectile_t *)sim->projectiles.data)[pi];
        pr->ttl -= dt;
        pr->x += pr->vx * dt;
        pr->y += pr->vy * dt;
        world_region_t *reg = &sim->regions[pr->region_id];
        world_reveal_secret_at(reg, (int)pr->x, (int)pr->y);

        bool hit = (pr->ttl <= 0.0f) || world_tile_is_solid(reg, (int)pr->x, (int)pr->y);
        if (!hit && pr->from_player) {
            sim_player_t *owner = sim_find_player(sim, pr->owner_id);
            monster_inst_t *ms = (monster_inst_t *)sim->monsters.data;
            for (size_t mi = 0u; mi < sim->monsters.count; mi++) {
                if (!ms[mi].alive || ms[mi].region_id != pr->region_id || ms[mi].owner_player_id != 0u) continue;
                const monster_def_t *md = monsters_get_def(ms[mi].archetype);
                float rad = pr->radius + (md->size_cells >= 5 ? 1.8f : (md->size_cells >= 3 ? 1.0f : 0.45f));
                float dx = ms[mi].x - pr->x, dy = ms[mi].y - pr->y;
                if (dx * dx + dy * dy <= rad * rad) {
                    combat_hit_result_t r = combat_resolve_hit(&sim->rng, pr->damage, (dmg_type_t)pr->dmg_type,
                        owner ? owner->sheet.eff_attrs[ATTR_CRIT] : 5, 0, false, md->base_def, md->res,
                        owner ? &owner->statuses : NULL, &ms[mi].statuses);
                    ms[mi].hp -= r.final_dmg;
                    ms[mi].hit_flash_t = 0.14f;
                    spawn_fx(sim, pr->region_id, ms[mi].x, ms[mi].y, pr->glyph, pr->color_rgb, (int16_t)r.final_dmg);
                    if (ms[mi].hp <= 0) on_monster_killed(sim, &ms[mi], owner);
                    hit = true;
                    break;
                }
            }
        } else if (!hit && !pr->from_player) {
            for (size_t pj = 0u; pj < sim->players_cap; pj++) {
                sim_player_t *pl = &sim->players[pj];
                if (!pl->connected || pl->downed || pl->region_id != pr->region_id) continue;
                float dx = pl->x - pr->x, dy = pl->y - pr->y;
                if (dx * dx + dy * dy <= (pr->radius + 0.45f) * (pr->radius + 0.45f)) {
                    damage_player(sim, pl, pr->damage, (dmg_type_t)pr->dmg_type,
                                  (status_type_t)pr->status_proc, pr->status_chance, pr->owner_id);
                    hit = true;
                    break;
                }
            }
        }
        if (hit) ashen_vec_swap_remove(&sim->projectiles, pi);
        else pi++;
    }

    /* Update Hazard Zones */
    size_t hi = 0u;
    while (hi < sim->hazards.count) {
        hazard_zone_t *hz = &((hazard_zone_t *)sim->hazards.data)[hi];
        hz->ttl -= dt;
        hz->tick_accum += dt;
        if (hz->tick_accum >= 0.5f) {
            hz->tick_accum -= 0.5f;
            if (hz->from_player) {
                sim_player_t *owner = sim_find_player(sim, hz->owner_id);
                monster_inst_t *ms = (monster_inst_t *)sim->monsters.data;
                world_region_t *hreg = &sim->regions[hz->region_id];
                for (size_t mi = 0u; mi < sim->monsters.count; mi++) {
                    if (!ms[mi].alive || ms[mi].region_id != hz->region_id || ms[mi].owner_player_id != 0u) continue;
                    float dx = hz->x - ms[mi].x, dy = hz->y - ms[mi].y;
                    if (dx * dx + dy * dy <= (hz->radius + 0.8f) * (hz->radius + 0.8f)) {
                        if (hz->glyph == '@') {
                            phys_move_slide(hreg, world_tile_is_solid, &ms[mi].x, &ms[mi].y, 0.35f, dx * 0.25f, dy * 0.25f);
                        }
                        const monster_def_t *md = monsters_get_def(ms[mi].archetype);
                        combat_hit_result_t r = combat_resolve_hit(&sim->rng, hz->dps * 0.5f, (dmg_type_t)hz->dmg_type,
                            owner ? owner->sheet.eff_attrs[ATTR_CRIT] : 5, 0, false, md->base_def, md->res,
                            owner ? &owner->statuses : NULL, &ms[mi].statuses);
                        ms[mi].hp -= r.final_dmg;
                        ms[mi].hit_flash_t = 0.12f;
                        spawn_fx(sim, hz->region_id, ms[mi].x, ms[mi].y - 0.3f, hz->glyph, hz->color_rgb, (int16_t)r.final_dmg);
                        if (ms[mi].hp <= 0) on_monster_killed(sim, &ms[mi], owner);
                    }
                }
            } else {
                for (size_t pj = 0u; pj < sim->players_cap; pj++) {
                    sim_player_t *pl = &sim->players[pj];
                    if (!pl->connected || pl->downed || pl->region_id != hz->region_id) continue;
                    float dx = pl->x - hz->x, dy = pl->y - hz->y;
                    if (dx * dx + dy * dy <= hz->radius * hz->radius) {
                        damage_player(sim, pl, hz->dps * 0.5f, (dmg_type_t)hz->dmg_type,
                                      (status_type_t)hz->status_proc, 0.70f, hz->owner_id);
                    }
                }
            }
        }
        if (hz->ttl <= 0.0f) ashen_vec_swap_remove(&sim->hazards, hi);
        else hi++;
    }

    /* Age Drops & FX Particles */
    size_t di = 0u;
    while (di < sim->drops.count) {
        world_drop_t *wd = &((world_drop_t *)sim->drops.data)[di];
        wd->ttl -= dt;
        if (!wd->active || wd->ttl <= 0.0f) ashen_vec_swap_remove(&sim->drops, di);
        else di++;
    }
    size_t fi = 0u;
    while (fi < sim->fx.count) {
        fx_particle_t *f = &((fx_particle_t *)sim->fx.data)[fi];
        f->ttl -= dt;
        f->x += f->vx * dt;
        f->y += f->vy * dt;
        if (f->ttl <= 0.0f) ashen_vec_swap_remove(&sim->fx, fi);
        else fi++;
    }

    /* Periodic Auto-Save (every 20s) + push dirty RPG sync packets */
    if (ep && (sim->tick % 2u) == 0u) {
        uint8_t snap[ASHEN_MAX_PACKET_SZ];
        for (size_t i = 0u; i < sim->players_cap; i++) {
            sim_player_t *p = &sim->players[i];
            if (!p->connected || p->peer_idx < 0) continue;
            size_t slen = sim_encode_snapshot(sim, p, snap, sizeof(snap));
            if (slen > 0u) net_ep_send(ep, p->peer_idx, OP_SNAPSHOT, snap, slen, false, now_ms);
            if (p->rpg_dirty) {
                uint8_t rbuf[4096];
                size_t rpos = 0u;
                rpg_sheet_write(&p->sheet, rbuf, &rpos, sizeof(rbuf));
                if (rpos <= ASHEN_MAX_PACKET_SZ - WIRE_HDR_SIZE) {
                    net_ep_send(ep, p->peer_idx, OP_RPG_SYNC, rbuf, rpos, true, now_ms);
                }
                p->rpg_dirty = false;
            }
        }
    }

    if (sim->last_autosave_ms == 0u) sim->last_autosave_ms = now_ms ? now_ms : 1u;
    if (now_ms - (uint32_t)sim->last_autosave_ms >= 20000u) {
        sim->last_autosave_ms = now_ms;
        sim_save_world_ab(sim);
        for (size_t i = 0u; i < sim->players_cap; i++) {
            if (sim->players[i].connected) sim_save_player_ab(sim, &sim->players[i]);
        }
    }
}
