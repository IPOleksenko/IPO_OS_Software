#ifndef ASHEN_WORLD_H
#define ASHEN_WORLD_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "../../engine/util/types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WORLD_MAP_W 128
#define WORLD_MAP_H 72

typedef enum {
    REGION_FORGOTTEN_LANDS = 0,
    REGION_GLOOMY_FOREST,
    REGION_CURSED_SWAMP,
    REGION_ABANDONED_CEMETERY,
    REGION_ANCIENT_RUINS,
    REGION_CATACOMBS,
    REGION_DEMON_CAVES,
    REGION_FROZEN_WASTES,
    REGION_FIERY_LANDS,
    REGION_CITADEL,
    REGION_ASHEN_THRONE,
    REGION_COUNT
} region_id_t;

typedef enum {
    TILE_VOID = 0,
    TILE_FLOOR,          /* . */
    TILE_ROAD,           /* , */
    TILE_TALL_GRASS,     /* ; */
    TILE_STONE_FLOOR,    /* : */
    TILE_WALL,           /* # (elevated pseudo-3D stone/obsidian) */
    TILE_TREE,           /* T (elevated canopy + shadow) */
    TILE_PILLAR,         /* O / % */
    TILE_WATER,          /* ~ */
    TILE_SWAMP_MIRE,     /* & (poison hazard + slow) */
    TILE_LAVA,           /* ~ hot orange-red (burn hazard) */
    TILE_ICE,            /* _ (slippery/chill hazard) */
    TILE_BRIDGE,         /* = */
    TILE_ILLUSION_WALL,  /* ? breaks open on interact/attack -> reveals secret */
    TILE_SANCTUARY       /* + safe camp aura */
} tile_kind_t;

#define TILE_FLAG_SOLID   (1u << 0)
#define TILE_FLAG_OPAQUE  (1u << 1)
#define TILE_FLAG_LIQUID  (1u << 2)
#define TILE_FLAG_HAZARD  (1u << 3)
#define TILE_FLAG_SAFE    (1u << 4)
#define TILE_FLAG_SECRET  (1u << 5)

typedef struct {
    uint8_t  kind;     /* tile_kind_t */
    uint8_t  height;   /* 0..3 pseudo-3D elevation */
    uint8_t  flags;    /* TILE_FLAG_* */
    uint8_t  decor;    /* subtle deterministic variant */
} world_tile_t;

typedef enum {
    OBJ_PORTAL = 1,
    OBJ_CHEST,
    OBJ_TRAP,
    OBJ_SHRINE,
    OBJ_TORCH,
    OBJ_NPC_MERCHANT,
    OBJ_NPC_BLACKSMITH,
    OBJ_NPC_ENCHANTER,
    OBJ_NPC_HEALER,
    OBJ_NPC_ELDER,
    OBJ_EVENT_OBELISK
} world_obj_kind_t;

typedef struct {
    uint32_t id;
    uint8_t  kind;       /* world_obj_kind_t */
    uint8_t  sub;        /* destination region / trap type / NPC id / rarity */
    uint8_t  active;     /* 1 = active/armed/unopened */
    uint8_t  secret;
    int16_t  x, y;
    int16_t  dest_x, dest_y;
    uint32_t cooldown_ms;
    char     label[32];
} world_obj_t;

#define WORLD_MAX_OBJS_PER_REGION 64

typedef struct {
    region_id_t id;
    const char *name_en;
    const char *subtitle;
    uint8_t     min_level;
    uint8_t     max_level;
    bool        is_dungeon;
    bool        has_sanctuary;
    uint32_t    ambient_rgb;
    uint32_t    wall_top_rgb;
    uint32_t    wall_face_rgb;
    uint32_t    floor_rgb_a;
    uint32_t    floor_rgb_b;
    uint8_t     default_mat; /* biome material_id_t */
} region_meta_t;

typedef struct {
    region_id_t  id;
    uint64_t     seed;
    world_tile_t tiles[WORLD_MAP_W * WORLD_MAP_H];
    world_obj_t  objs[WORLD_MAX_OBJS_PER_REGION];
    uint8_t      obj_count;
    int16_t      spawn_x, spawn_y;
    bool         secret_discovered;
    bool         miniboss_alive;
    bool         world_event_active;
    uint32_t     world_event_timer_ms;
    char         world_event_name[40];
} world_region_t;

const region_meta_t *world_get_region_meta(region_id_t id);
void world_get_region_spawn(region_id_t id, uint32_t world_seed, int16_t *out_x, int16_t *out_y);
void world_generate_region(world_region_t *reg, region_id_t id, uint64_t world_seed);
uint32_t world_hash_layout(const world_region_t *reg);

/* Tile physics helpers compatible with phys_tile_fn_t */
bool world_tile_is_solid(const void *region_ctx, int tx, int ty);
bool world_tile_is_opaque(const void *region_ctx, int tx, int ty);
const world_tile_t *world_get_tile(const world_region_t *reg, int tx, int ty);
void world_reveal_secret_at(world_region_t *reg, int tx, int ty);
world_obj_t *world_find_obj_near(world_region_t *reg, float x, float y, float max_dist, int filter_kind);

#ifdef __cplusplus
}
#endif

#endif /* ASHEN_WORLD_H */
