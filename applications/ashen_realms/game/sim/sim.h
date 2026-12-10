#ifndef ASHEN_SIM_H
#define ASHEN_SIM_H

#include <stdint.h>
#include <stdbool.h>
#include "../rpg/rpg.h"
#include "../world/world.h"
#include "../combat/combat.h"
#include "../monsters/monsters.h"
#include "../../engine/ecs/ecs.h"
#include "../../engine/net/net_proto.h"
#include "../../engine/net/net_transport.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LOOT_PERSONAL = 0,
    LOOT_SHARED,
    LOOT_ROUND_ROBIN,
    LOOT_MODE_COUNT
} loot_mode_t;

typedef enum {
    DIFF_EASY = 0,
    DIFF_NORMAL,
    DIFF_HARD,
    DIFF_NIGHTMARE,
    DIFF_CREATIVE,
    DIFF_COUNT
} world_difficulty_t;

#define SIM_MAX_WORLD_SLOTS 4
#define SIM_MAX_PARTIES 16
#define SIM_MAX_TRADES  8
#define SIM_MAX_DROP_QUEUE 128

#define INPUT_FLAG_ATTACK    (1u << 0)
#define INPUT_FLAG_SKILL1    (1u << 1)
#define INPUT_FLAG_SKILL2    (1u << 2)
#define INPUT_FLAG_SKILL3    (1u << 3)
#define INPUT_FLAG_SKILL4    (1u << 4)
#define INPUT_FLAG_DODGE     (1u << 5)
#define INPUT_FLAG_BLOCK     (1u << 6)
#define INPUT_FLAG_INTERACT  (1u << 7)
#define INPUT_FLAG_HEAL_POT  (1u << 8)
#define INPUT_FLAG_SKILL5    (1u << 9)
#define INPUT_FLAG_HYBRID    (1u << 10)

typedef struct {
    uint32_t seq;
    int8_t   move_x;   /* -1, 0, +1 */
    int8_t   move_y;   /* -1, 0, +1 */
    float    aim_x;    /* relative aim vector */
    float    aim_y;
    uint16_t flags;
} client_input_cmd_t;

typedef struct {
    bool              connected;
    bool              downed;
    int               peer_idx;
    uint32_t          player_id;
    uint32_t          session_token;
    uint8_t           region_id;
    uint8_t           party_id;     /* 0 = none, 1..SIM_MAX_PARTIES */
    float             x, y;
    float             aim_x, aim_y;
    float             dodge_timer;
    float             dodge_cd;
    float             regen_accum;
    bool              blocking;
    uint16_t          last_input_seq;
    client_input_cmd_t last_input;
    combat_statuses_t statuses;
    rpg_sheet_t       sheet;
    bool              rpg_dirty;
    float             pet_x, pet_y;
    float             pet_cd;
    float             hybrid_cd;
} sim_player_t;

typedef struct {
    bool       active;
    uint32_t   id;
    uint8_t    region_id;
    uint32_t   owner_pid;   /* 0 = free-for-all/shared */
    uint32_t   gold;
    bool       has_item;
    rpg_item_t item;
    float      x, y;
    float      ttl;
} world_drop_t;

typedef struct {
    bool     active;
    uint32_t leader_pid;
    uint32_t members[6];
    uint8_t  count;
    uint32_t pending_invite_pid;
} sim_party_t;

typedef struct {
    bool       active;
    uint32_t   p1_id;
    uint32_t   p2_id;
    int        p1_inv_idx;
    int        p2_inv_idx;
    uint32_t   p1_gold;
    uint32_t   p2_gold;
    bool       p1_lock;
    bool       p2_lock;
} sim_trade_t;

typedef struct {
    bool     in_use;
    uint8_t  region_id;
    uint16_t age_ms;
    uint32_t seq;
    char     text[96];
    uint32_t color;
} sim_notice_t;

typedef struct {
    uint32_t       world_seed;
    uint32_t       tick;
    uint8_t        loot_mode;
    uint8_t        difficulty;    /* world_difficulty_t */
    bool           creative_god;
    uint8_t        round_robin_idx;
    uint16_t       max_players;
    char           server_name[48];
    char           save_dir[160];

    world_region_t regions[REGION_COUNT];
    bool           region_loaded[REGION_COUNT];

    sim_player_t  *players;
    size_t         players_cap;

    ashen_vec_t    monsters;    /* monster_inst_t */
    ashen_vec_t    projectiles; /* projectile_t */
    ashen_vec_t    hazards;     /* hazard_zone_t */
    ashen_vec_t    drops;       /* world_drop_t */
    ashen_vec_t    fx;          /* fx_particle_t */

    sim_party_t    parties[SIM_MAX_PARTIES + 1];
    sim_trade_t    trades[SIM_MAX_TRADES];
    sim_notice_t   notices[8];
    uint32_t       next_notice_seq;

    uint32_t       next_entity_id;
    uint64_t       last_autosave_ms;
    ashen_rng_t    rng;
    event_bus_t    events;
} sim_world_t;

/* Compact client-side view decoded from OP_SNAPSHOT */
#define SNAP_MAX_PLAYERS 16
#define SNAP_MAX_MONSTERS 40
#define SNAP_MAX_PROJ 24
#define SNAP_MAX_HAZARDS 16
#define SNAP_MAX_DROPS 16
#define SNAP_MAX_FX 16

typedef struct {
    uint32_t player_id;
    uint8_t  cls;
    uint8_t  flags; /* bit0=downed, bit1=blocking, bit2=dodging, bit3=mounted */
    uint8_t  party_id;
    uint16_t level;
    float    x, y;
    float    aim_x, aim_y;
    int32_t  hp, max_hp;
    int32_t  mana, max_mana;
    uint16_t status_mask;
    uint8_t  pet_id;
    uint8_t  mount_id;
    float    pet_x, pet_y;
    char     name[24];
} snap_player_t;

typedef struct {
    uint32_t id;
    uint16_t archetype;
    uint8_t  level;
    uint8_t  flags; /* bit0=boss_phase bit1..2=phase, bit3=ally, bit4=flashing */
    float    x, y;
    int32_t  hp, max_hp;
    uint16_t status_mask;
} snap_monster_t;

typedef struct {
    uint32_t tick;
    uint8_t  region_id;
    uint8_t  loot_mode;
    uint8_t  difficulty;
    uint8_t  creative_god;
    uint8_t  event_active;
    uint32_t your_pid;
    uint16_t your_ack_seq;
    float    your_x, your_y;
    uint8_t  n_players;
    uint8_t  n_monsters;
    uint8_t  n_proj;
    uint8_t  n_hazards;
    uint8_t  n_drops;
    uint8_t  n_fx;
    uint32_t obj_active_mask[2]; /* bitmask for 64 world_objs in region */
    snap_player_t  players[SNAP_MAX_PLAYERS];
    snap_monster_t monsters[SNAP_MAX_MONSTERS];
    projectile_t   proj[SNAP_MAX_PROJ];
    hazard_zone_t  hazards[SNAP_MAX_HAZARDS];
    world_drop_t   drops[SNAP_MAX_DROPS];
    fx_particle_t  fx[SNAP_MAX_FX];
} client_snapshot_t;

bool sim_world_init(sim_world_t *sim, uint32_t seed, const char *server_name,
                    const char *save_dir, uint16_t max_players, loot_mode_t loot_mode);
bool sim_world_init_ex(sim_world_t *sim, uint32_t seed, const char *server_name,
                       const char *save_dir, uint16_t max_players, loot_mode_t loot_mode,
                       world_difficulty_t diff, bool force_diff);
void sim_world_free(sim_world_t *sim);
void sim_world_step(sim_world_t *sim, float dt, uint32_t now_ms, net_endpoint_t *ep);

sim_player_t *sim_add_player(sim_world_t *sim, int peer_idx, const char *name,
                             rpg_class_t cls, uint64_t char_uuid, bool *out_loaded_save);
void sim_remove_player(sim_world_t *sim, uint32_t player_id);
sim_player_t *sim_find_player(sim_world_t *sim, uint32_t player_id);
sim_player_t *sim_find_player_by_peer(sim_world_t *sim, int peer_idx);
void sim_ensure_region(sim_world_t *sim, region_id_t r);

void sim_apply_input(sim_world_t *sim, sim_player_t *p, const client_input_cmd_t *cmd, float dt);
bool sim_handle_rpg_action(sim_world_t *sim, sim_player_t *p, rpg_action_t act,
                           int32_t a0, int32_t a1, char *out_msg, size_t cap);
void sim_handle_party_cmd(sim_world_t *sim, sim_player_t *p, party_cmd_t cmd, uint32_t target_pid,
                          char *out_msg, size_t cap);
void sim_handle_trade_cmd(sim_world_t *sim, sim_player_t *p, trade_cmd_t cmd, uint32_t a0, uint32_t a1,
                          char *out_msg, size_t cap);

/* Networking & A/B Persistence */
size_t sim_encode_snapshot(const sim_world_t *sim, const sim_player_t *viewer, uint8_t *out, size_t cap);
bool   sim_decode_snapshot(const uint8_t *in, size_t len, client_snapshot_t *out_snap);
void   sim_pump_network(sim_world_t *sim, net_endpoint_t *ep, uint32_t now_ms);
bool   sim_save_player_ab(const sim_world_t *sim, const sim_player_t *p);
bool   sim_load_player_ab(const sim_world_t *sim, uint64_t uuid, rpg_sheet_t *out_sheet,
                          uint8_t *out_reg, float *out_x, float *out_y);
bool   sim_save_world_ab(const sim_world_t *sim);
bool   sim_load_world_ab(sim_world_t *sim);

typedef struct {
    bool     exists;
    uint32_t world_seed;
    uint8_t  loot_mode;
    uint8_t  difficulty;
    bool     creative_god;
    bool     has_hero;
    char     hero_name[24];
    uint8_t  hero_class;
    uint16_t hero_level;
    char     save_dir[160];
} sim_world_slot_info_t;

const char *sim_difficulty_name(world_difficulty_t diff);
void sim_format_slot_dir(const char *base_save_dir, int slot_idx, char *out, size_t cap);
bool sim_probe_world_slot(const char *base_save_dir, int slot_idx, uint64_t opt_uuid, sim_world_slot_info_t *out);
bool sim_set_world_slot_difficulty(const char *base_save_dir, int slot_idx, world_difficulty_t diff);
bool sim_reset_world_slot(const char *base_save_dir, int slot_idx);

#ifdef __cplusplus
}
#endif

#endif /* ASHEN_SIM_H */
