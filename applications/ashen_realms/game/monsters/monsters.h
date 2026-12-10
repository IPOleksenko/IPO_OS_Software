#ifndef ASHEN_MONSTERS_H
#define ASHEN_MONSTERS_H

#include <stdint.h>
#include <stdbool.h>
#include "../rpg/rpg.h"
#include "../combat/combat.h"
#include "../world/world.h"
#include "../../engine/util/types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MTIER_WEAK = 0,
    MTIER_MEDIUM,
    MTIER_STRONG,
    MTIER_MINIBOSS,
    MTIER_FINAL_BOSS,
    MTIER_SUMMON_ALLY
} monster_tier_t;

typedef enum {
    MON_ASH_RAT = 0,
    MON_RISEN_THRALL,
    MON_FERAL_WOLF,
    MON_GLOOM_SPIDER,
    MON_BLIGHT_TOAD,
    MON_SWAMP_LEECH,
    MON_BOG_HAG,
    MON_PLAGUE_SLIME,
    MON_GRAVE_SKELETON,
    MON_WAILING_WRAITH,
    MON_CRYPT_GHOUL,
    MON_TOMB_GARGOYLE,
    MON_RUIN_SENTINEL,
    MON_FALLEN_KNIGHT,
    MON_CURSED_AUTOMATON,
    MON_CATACOMB_SHADE,
    MON_BONE_ARCHER,
    MON_CHARNEL_BRUTE,
    MON_IMP_PYROMANCER,
    MON_HELLHOUND,
    MON_DEMON_CULTIST,
    MON_FROST_SPRITE,
    MON_GLACIAL_YETI,
    MON_ICE_REVENANT,
    MON_MAGMA_ELEMENTAL,
    MON_EMBER_DRAKE,
    MON_CITADEL_WARLOCK,
    MON_OBSIDIAN_GUARD,
    MON_PLAYER_MINION,
    /* Region Mini-Bosses (29..37) */
    MON_BOSS_TREANT,
    MON_BOSS_HYDRA,
    MON_BOSS_CRYPT_LORD,
    MON_BOSS_COLOSSUS,
    MON_BOSS_BONE_ARCHON,
    MON_BOSS_PITLORD,
    MON_BOSS_GLACIAL_LICH,
    MON_BOSS_PYRO_TITAN,
    MON_BOSS_DREADKNIGHT,
    /* Final World Boss */
    MON_ASHEN_KING,
    MON_ARCHETYPE_COUNT
} monster_archetype_t;

typedef enum {
    AI_ROLE_MELEE = 0,
    AI_ROLE_RANGED,
    AI_ROLE_CASTER,
    AI_ROLE_CHARGER,
    AI_ROLE_SUMMONER,
    AI_ROLE_ASHEN_KING
} ai_role_t;

typedef struct {
    monster_archetype_t id;
    const char         *name;
    monster_tier_t      tier;
    ai_role_t           ai_role;
    region_id_t         home_region;
    uint8_t             base_level;
    int32_t             base_hp;
    int16_t             base_dmg;
    int16_t             base_def;
    float               speed;
    float               attack_range;
    float               attack_cd;
    float               aggro_range;
    dmg_type_t          dmg_type;
    status_type_t       status_proc;
    float               status_chance;
    int16_t             res[DMG_TYPE_COUNT]; /* negative = real vulnerability */
    char                glyph;
    uint8_t             size_cells; /* 1=normal, 3=3x3 miniboss, 5=5x5 Ashen King */
    uint32_t            color_rgb;
    uint32_t            xp_reward;
    uint32_t            gold_reward;
} monster_def_t;

typedef struct {
    bool              alive;
    uint32_t          id;
    uint32_t          owner_player_id; /* 0 = hostile monster, >0 = allied summon */
    monster_archetype_t archetype;
    uint8_t           region_id;
    uint8_t           level;
    uint8_t           boss_phase;      /* 1..3 for THE ASHEN KING */
    float             x, y;
    float             home_x, home_y;
    float             vx, vy;
    int32_t           hp, max_hp;
    float             attack_timer;
    float             special_timer;
    float             summon_timer;
    float             hit_flash_t;
    combat_statuses_t statuses;
} monster_inst_t;

const monster_def_t *monsters_get_def(monster_archetype_t id);
monster_archetype_t  monsters_pick_for_region(region_id_t r, ashen_rng_t *rng, bool include_strong);
monster_archetype_t  monsters_get_region_miniboss(region_id_t r);
void                 monster_spawn(monster_inst_t *m, uint32_t id, monster_archetype_t arch,
                                   region_id_t reg, float x, float y, uint8_t level_scale);

/* Multi-cell ASCII boss sprite helper for rendering & telegraphs */
void monsters_get_multicell_sprite(monster_archetype_t arch, uint8_t phase, char out_grid[5][6]);

typedef struct {
    void (*deal_melee)(void *sim, monster_inst_t *m, uint32_t target_pid, float mul, dmg_type_t dt, status_type_t st, float chance);
    void (*spawn_proj)(void *sim, monster_inst_t *m, float dx, float dy, float speed, dmg_type_t dt, status_type_t st, float mul, char glyph, uint32_t col);
    void (*spawn_hazard)(void *sim, monster_inst_t *m, float x, float y, float radius, float ttl, dmg_type_t dt, status_type_t st, float dps, char glyph, uint32_t col);
    void (*summon_add)(void *sim, monster_inst_t *m, monster_archetype_t arch, float x, float y);
    void (*announce)(void *sim, uint8_t reg_id, const char *text, uint32_t col);
} monster_ai_hooks_t;

void monster_ai_step(
    monster_inst_t *m,
    const world_region_t *reg,
    float dt,
    float target_x, float target_y, uint32_t target_id, bool has_target,
    ashen_rng_t *rng,
    const monster_ai_hooks_t *hooks,
    void *sim_ctx);

#ifdef __cplusplus
}
#endif

#endif /* ASHEN_MONSTERS_H */
