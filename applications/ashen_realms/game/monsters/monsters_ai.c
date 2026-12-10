#include "monsters.h"
#include "../../engine/physics/phys.h"
#include <math.h>
#include <stdio.h>

void monster_ai_step(
    monster_inst_t *m,
    const world_region_t *reg,
    float dt,
    float target_x, float target_y, uint32_t target_id, bool has_target,
    ashen_rng_t *rng,
    const monster_ai_hooks_t *hooks,
    void *sim_ctx) {

    if (!m || !m->alive || !reg) return;
    const monster_def_t *def = monsters_get_def(m->archetype);

    if (m->hit_flash_t > 0.0f) m->hit_flash_t = ASHEN_MAX(0.0f, m->hit_flash_t - dt);
    if (m->attack_timer > 0.0f) m->attack_timer = ASHEN_MAX(0.0f, m->attack_timer - dt);
    if (m->special_timer > 0.0f) m->special_timer = ASHEN_MAX(0.0f, m->special_timer - dt);
    if (m->summon_timer > 0.0f) m->summon_timer = ASHEN_MAX(0.0f, m->summon_timer - dt);

    /* Boss 3-phase state transitions */
    if (m->archetype == MON_ASHEN_KING) {
        float hp_ratio = (float)m->hp / (float)ASHEN_MAX(1, m->max_hp);
        if (m->boss_phase == 1u && hp_ratio <= 0.66f) {
            m->boss_phase = 2u;
            m->special_timer = 0.3f;
            if (hooks && hooks->announce) {
                hooks->announce(sim_ctx, m->region_id,
                    "THE ASHEN KING ignites in Dark Fire!", 0xFF5533u);
            }
            if (hooks && hooks->spawn_hazard) {
                hooks->spawn_hazard(sim_ctx, m, m->x, m->y, 6.0f, 5.5f, DMG_FIRE, STATUS_BURN, 38.0f, '*', 0xFF6633u);
            }
        } else if (m->boss_phase == 2u && hp_ratio <= 0.33f) {
            m->boss_phase = 3u;
            m->special_timer = 0.2f;
            if (hooks && hooks->announce) {
                hooks->announce(sim_ctx, m->region_id,
                    "THE ASHEN KING unleashes the Dying Sun!", 0xFF2255u);
            }
            if (hooks && hooks->summon_add) {
                hooks->summon_add(sim_ctx, m, MON_OBSIDIAN_GUARD, m->x - 5.0f, m->y);
                hooks->summon_add(sim_ctx, m, MON_CITADEL_WARLOCK, m->x + 5.0f, m->y);
            }
        }
    }

    if (combat_status_is_stunned(&m->statuses)) return;

    float spd_mul = combat_status_speed_mul(&m->statuses);
    if (m->archetype == MON_ASHEN_KING && m->boss_phase == 3u) spd_mul *= 1.35f;

    float move_vx = 0.0f, move_vy = 0.0f;
    if (!has_target) {
        /* Idle tether back toward home */
        float hdx = m->home_x - m->x;
        float hdy = m->home_y - m->y;
        float hd = ashen_sqrtf_approx(hdx * hdx + hdy * hdy);
        if (hd > 2.5f) {
            move_vx = (hdx / hd) * def->speed * 0.55f * spd_mul;
            move_vy = (hdy / hd) * def->speed * 0.55f * spd_mul;
        }
    } else {
        float dx = target_x - m->x;
        float dy = target_y - m->y;
        float dist = ashen_sqrtf_approx(dx * dx + dy * dy);
        if (dist < 0.001f) dist = 0.001f;
        float nx = dx / dist, ny = dy / dist;

        /* AI movement based on role */
        if (def->ai_role == AI_ROLE_RANGED || def->ai_role == AI_ROLE_CASTER || def->ai_role == AI_ROLE_SUMMONER) {
            if (dist > def->attack_range * 0.82f) {
                move_vx = nx * def->speed * spd_mul;
                move_vy = ny * def->speed * spd_mul;
            } else if (dist < 3.8f) {
                /* Kite backward slowly */
                move_vx = -nx * def->speed * 0.65f * spd_mul;
                move_vy = -ny * def->speed * 0.65f * spd_mul;
            }
        } else {
            if (dist > def->attack_range * 0.78f) {
                move_vx = nx * def->speed * spd_mul;
                move_vy = ny * def->speed * spd_mul;
            }
        }

        /* Attacks & Special Mechanics */
        if (m->archetype == MON_ASHEN_KING) {
            float p_cd_mul = (m->boss_phase == 3u) ? 0.65f : (m->boss_phase == 2u ? 0.80f : 1.0f);
            float p_dmg_mul = (m->boss_phase == 3u) ? 1.40f : (m->boss_phase == 2u ? 1.20f : 1.0f);

            if (m->attack_timer <= 0.0f) {
                if (dist <= 3.6f && hooks && hooks->deal_melee) {
                    hooks->deal_melee(sim_ctx, m, target_id, p_dmg_mul, DMG_PHYSICAL, STATUS_BLEED, 0.55f);
                } else if (hooks && hooks->spawn_proj) {
                    /* Dark flame spread */
                    int bolts = (m->boss_phase >= 2u) ? 3 : 1;
                    for (int b = -bolts / 2; b <= bolts / 2; b++) {
                        float ang = ashen_atan2f(ny, nx) + (float)b * 0.24f;
                        hooks->spawn_proj(sim_ctx, m, ashen_cosf(ang), ashen_sinf(ang), 10.5f,
                                          (m->boss_phase >= 2u) ? DMG_SHADOW : DMG_FIRE,
                                          (m->boss_phase >= 2u) ? STATUS_CURSE : STATUS_BURN,
                                          0.95f * p_dmg_mul, '*', 0xFF4433u);
                    }
                }
                m->attack_timer = def->attack_cd * p_cd_mul;
            }

            if (m->special_timer <= 0.0f && hooks) {
                if (m->boss_phase == 1u) {
                    /* Phase 1: AoE Ash Shockwave */
                    if (hooks->spawn_hazard) {
                        hooks->spawn_hazard(sim_ctx, m, target_x, target_y, 2.8f, 3.5f, DMG_FIRE, STATUS_BURN, 24.0f, '~', 0xFF7733u);
                    }
                    m->special_timer = 6.0f;
                } else if (m->boss_phase == 2u) {
                    /* Phase 2: Ring of Cursed Sigils */
                    if (hooks->spawn_hazard) {
                        for (int k = 0; k < 4; k++) {
                            float ang = (float)k * 1.5707f + ashen_rng_float01(rng) * 0.4f;
                            hooks->spawn_hazard(sim_ctx, m,
                                target_x + ashen_cosf(ang) * 3.5f,
                                target_y + ashen_sinf(ang) * 3.5f,
                                2.4f, 5.0f, DMG_SHADOW, STATUS_CURSE, 32.0f, '#', 0xD044FFu);
                        }
                    }
                    m->special_timer = 5.0f;
                } else {
                    /* Phase 3: Meteor Cross + Charge */
                    if (hooks->spawn_hazard) {
                        hooks->spawn_hazard(sim_ctx, m, target_x, target_y, 3.4f, 4.5f, DMG_FIRE, STATUS_BURN, 48.0f, '%', 0xFF2244u);
                    }
                    if (hooks->spawn_proj) {
                        for (int r = 0; r < 8; r++) {
                            float ang = (float)r * 0.78539f;
                            hooks->spawn_proj(sim_ctx, m, ashen_cosf(ang), ashen_sinf(ang), 9.0f,
                                              DMG_FIRE, STATUS_BURN, 1.05f, '@', 0xFF5522u);
                        }
                    }
                    m->special_timer = 3.6f;
                }
            }

            if (m->summon_timer <= 0.0f && hooks && hooks->summon_add) {
                monster_archetype_t add_t = (m->boss_phase == 1u) ? MON_GRAVE_SKELETON :
                                            (m->boss_phase == 2u) ? MON_DEMON_CULTIST : MON_OBSIDIAN_GUARD;
                hooks->summon_add(sim_ctx, m, add_t, m->x + (float)ashen_rng_range_i32(rng, -6, 6), m->y + 4.0f);
                m->summon_timer = (m->boss_phase == 3u) ? 9.0f : 13.0f;
            }
        } else {
            if (m->attack_timer <= 0.0f && dist <= def->attack_range) {
                if ((def->ai_role == AI_ROLE_RANGED || def->ai_role == AI_ROLE_CASTER) && hooks && hooks->spawn_proj) {
                    hooks->spawn_proj(sim_ctx, m, nx, ny, 9.5f, def->dmg_type, def->status_proc, 1.0f,
                                      (def->dmg_type == DMG_ICE) ? '*' : (def->dmg_type == DMG_POISON ? '&' : '-'),
                                      def->color_rgb);
                } else if (hooks && hooks->deal_melee) {
                    hooks->deal_melee(sim_ctx, m, target_id, 1.0f, def->dmg_type, def->status_proc, def->status_chance);
                }
                m->attack_timer = def->attack_cd;
            }
            if ((def->ai_role == AI_ROLE_CHARGER) && m->special_timer <= 0.0f && dist > 3.5f && dist < 8.5f) {
                move_vx = nx * def->speed * 2.4f * spd_mul;
                move_vy = ny * def->speed * 2.4f * spd_mul;
                m->special_timer = 4.5f;
            }
            if ((def->ai_role == AI_ROLE_SUMMONER) && m->summon_timer <= 0.0f && hooks && hooks->summon_add) {
                hooks->summon_add(sim_ctx, m, MON_RISEN_THRALL, m->x + 2.0f, m->y + 2.0f);
                m->summon_timer = 14.0f;
            }
        }
    }

    float rad = (def->size_cells >= 5) ? 1.8f : (def->size_cells >= 3 ? 1.1f : 0.42f);
    if (move_vx != 0.0f || move_vy != 0.0f) {
        phys_move_slide(reg, world_tile_is_solid, &m->x, &m->y, rad, move_vx * dt, move_vy * dt);
    }
    m->vx = move_vx;
    m->vy = move_vy;
}
