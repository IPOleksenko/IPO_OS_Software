#ifndef ASHEN_COMBAT_H
#define ASHEN_COMBAT_H

#include <stdint.h>
#include <stdbool.h>
#include "../rpg/rpg.h"
#include "../world/world.h"
#include "../../engine/util/types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float timer[STATUS_COUNT];
    float dps[STATUS_COUNT];
    uint32_t applier_id[STATUS_COUNT];
} combat_statuses_t;

typedef struct {
    bool      active;
    uint32_t  id;
    uint32_t  owner_id;
    bool      from_player;
    uint8_t   region_id;
    uint8_t   dmg_type;
    uint8_t   status_proc;
    float     status_chance;
    float     x, y;
    float     vx, vy;
    float     radius;
    float     ttl;
    float     damage;
    char      glyph;
    uint32_t  color_rgb;
} projectile_t;

typedef struct {
    bool      active;
    uint32_t  id;
    uint32_t  owner_id;
    bool      from_player;
    uint8_t   region_id;
    uint8_t   dmg_type;
    uint8_t   status_proc;
    float     x, y;
    float     radius;
    float     ttl;
    float     tick_accum;
    float     dps;
    char      glyph;
    uint32_t  color_rgb;
} hazard_zone_t;

typedef struct {
    bool      active;
    uint8_t   region_id;
    float     x, y;
    float     vx, vy;
    float     ttl;
    char      glyph;
    uint32_t  color_rgb;
    int16_t   number; /* >0 floating damage number if popup, 0 = glyph fx */
} fx_particle_t;

typedef struct {
    int32_t raw_dmg;
    int32_t final_dmg;
    bool    was_crit;
    bool    was_dodged;
    bool    was_blocked;
    bool    was_vulnerable; /* weakness hit (> 1.15x multiplier) */
    bool    was_resisted;   /* resistance hit (< 0.85x multiplier) */
} combat_hit_result_t;

/* Core deterministic damage formula honoring attributes, crits, dodge/block, status, and vulnerabilities */
combat_hit_result_t combat_resolve_hit(
    ashen_rng_t *rng,
    float base_power,
    dmg_type_t dmg_type,
    int crit_chance_pct,
    int dodge_chance_pct,
    bool defender_blocking,
    int defender_def,
    const int16_t defender_res[DMG_TYPE_COUNT],
    const combat_statuses_t *attacker_st,
    const combat_statuses_t *defender_st);

void combat_apply_status(combat_statuses_t *st, status_type_t type, float dur_s, float dps, uint32_t src_id);
void combat_clear_negative_statuses(combat_statuses_t *st);

/* Processes 1 tick of Poison/Bleed/Burn/Heal + returns net HP delta (<0 damage, >0 heal) */
int32_t combat_tick_statuses(combat_statuses_t *st, float dt, bool is_moving,
                             int16_t res_poison, int16_t res_fire);

float combat_status_speed_mul(const combat_statuses_t *st);
bool  combat_status_is_stunned(const combat_statuses_t *st);

#ifdef __cplusplus
}
#endif

#endif /* ASHEN_COMBAT_H */
