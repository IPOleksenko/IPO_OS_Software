#include "world.h"
#include "../rpg/rpg.h"
#include "../../engine/gfx/ascii_fb.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const region_meta_t s_regions[REGION_COUNT] = {
    {
        REGION_FORGOTTEN_LANDS, "Forgotten Lands",
        "Ashen Crossroads & Survivor Bastion", 1, 5, false, true,
        ASHEN_RGB(88, 84, 78), ASHEN_RGB(132, 124, 114), ASHEN_RGB(78, 72, 66),
        ASHEN_RGB(56, 62, 48), ASHEN_RGB(48, 52, 42), MAT_ASH_SHARD
    },
    {
        REGION_GLOOMY_FOREST, "Gloomy Forest",
        "Twisted Pines & Pale Fog", 3, 8, false, false,
        ASHEN_RGB(60, 74, 62), ASHEN_RGB(52, 86, 48), ASHEN_RGB(34, 54, 34),
        ASHEN_RGB(34, 48, 30), ASHEN_RGB(28, 40, 26), MAT_ASH_SHARD
    },
    {
        REGION_CURSED_SWAMP, "Cursed Swamp",
        "Blighted Marshes & Sunken Fens", 6, 11, false, false,
        ASHEN_RGB(62, 80, 56), ASHEN_RGB(78, 88, 60), ASHEN_RGB(48, 54, 38),
        ASHEN_RGB(42, 54, 36), ASHEN_RGB(36, 44, 32), MAT_SHADOW_ESSENCE
    },
    {
        REGION_ABANDONED_CEMETERY, "Abandoned Cemetery",
        "Shattered Crypts & Restless Dead", 9, 14, false, false,
        ASHEN_RGB(68, 70, 86), ASHEN_RGB(122, 126, 138), ASHEN_RGB(70, 74, 86),
        ASHEN_RGB(46, 48, 54), ASHEN_RGB(38, 40, 48), MAT_SHADOW_ESSENCE
    },
    {
        REGION_ANCIENT_RUINS, "Ancient Kingdom Ruins",
        "Fallen Colonnades & Vaulted Halls", 12, 18, false, true,
        ASHEN_RGB(82, 76, 68), ASHEN_RGB(148, 136, 118), ASHEN_RGB(92, 82, 70),
        ASHEN_RGB(64, 58, 52), ASHEN_RGB(52, 48, 44), MAT_ANCIENT_RUNE
    },
    {
        REGION_CATACOMBS, "Underground Catacombs",
        "Labyrinth of Bone & Torchlight", 16, 22, true, false,
        ASHEN_RGB(42, 38, 44), ASHEN_RGB(118, 108, 102), ASHEN_RGB(66, 58, 56),
        ASHEN_RGB(42, 36, 38), ASHEN_RGB(34, 30, 32), MAT_SHADOW_ESSENCE
    },
    {
        REGION_DEMON_CAVES, "Demon Caves",
        "Brimstone Caverns & Abyssal Vents", 20, 26, true, false,
        ASHEN_RGB(68, 40, 34), ASHEN_RGB(124, 64, 54), ASHEN_RGB(72, 34, 30),
        ASHEN_RGB(48, 28, 26), ASHEN_RGB(38, 22, 22), MAT_DEMON_HORN
    },
    {
        REGION_FROZEN_WASTES, "Frozen Wastes",
        "Shattered Glaciers & Howling Frost", 24, 30, false, false,
        ASHEN_RGB(70, 86, 106), ASHEN_RGB(142, 178, 210), ASHEN_RGB(82, 112, 144),
        ASHEN_RGB(58, 72, 88), ASHEN_RGB(48, 62, 78), MAT_FROST_CORE
    },
    {
        REGION_FIERY_LANDS, "Fiery Lands",
        "Scorched Basalt & Molten Chasms", 28, 35, false, false,
        ASHEN_RGB(88, 50, 36), ASHEN_RGB(144, 72, 48), ASHEN_RGB(84, 40, 28),
        ASHEN_RGB(56, 34, 28), ASHEN_RGB(46, 26, 22), MAT_DEMON_HORN
    },
    {
        REGION_CITADEL, "Citadel of Darkness",
        "Obsidian Fortress of the Ashen Host", 32, 42, true, false,
        ASHEN_RGB(54, 44, 68), ASHEN_RGB(118, 96, 144), ASHEN_RGB(66, 52, 84),
        ASHEN_RGB(38, 32, 48), ASHEN_RGB(30, 26, 40), MAT_SUNLIT_DUST
    },
    {
        REGION_ASHEN_THRONE, "Sanctum of the Ashen King",
        "Final Boss Arena - Heart of Ashes", 36, 55, true, false,
        ASHEN_RGB(58, 36, 44), ASHEN_RGB(154, 112, 96), ASHEN_RGB(88, 54, 48),
        ASHEN_RGB(44, 30, 34), ASHEN_RGB(34, 22, 26), MAT_ANCIENT_RUNE
    }
};

const region_meta_t *world_get_region_meta(region_id_t id) {
    if ((int)id < 0 || id >= REGION_COUNT) return &s_regions[0];
    return &s_regions[id];
}

static uint32_t hash2d(uint64_t seed, int x, int y) {
    uint64_t v = seed ^ ((uint64_t)(uint32_t)x * 0x9E3779B97F4A7C15ULL) ^
                        ((uint64_t)(uint32_t)y * 0xBF58476D1CE4E5B9ULL);
    v = ashen_hash_u64(v);
    return (uint32_t)(v ^ (v >> 32));
}

static float value_noise2d(uint64_t seed, float fx, float fy) {
    int ix = (int)fx, iy = (int)fy;
    float tx = fx - (float)ix, ty = fy - (float)iy;
    float ux = tx * tx * (3.0f - 2.0f * tx);
    float uy = ty * ty * (3.0f - 2.0f * ty);
    float a = (float)(hash2d(seed, ix,     iy)     & 0xFFFFu) / 65535.0f;
    float b = (float)(hash2d(seed, ix + 1, iy)     & 0xFFFFu) / 65535.0f;
    float c = (float)(hash2d(seed, ix,     iy + 1) & 0xFFFFu) / 65535.0f;
    float d = (float)(hash2d(seed, ix + 1, iy + 1) & 0xFFFFu) / 65535.0f;
    float x0 = a + (b - a) * ux;
    float x1 = c + (d - c) * ux;
    return x0 + (x1 - x0) * uy;
}

static void set_tile(world_region_t *reg, int x, int y, tile_kind_t kind, uint8_t h) {
    if (x < 0 || y < 0 || x >= WORLD_MAP_W || y >= WORLD_MAP_H) return;
    world_tile_t *t = &reg->tiles[y * WORLD_MAP_W + x];
    t->kind = (uint8_t)kind;
    t->height = h;
    t->flags = 0u;
    switch (kind) {
        case TILE_WALL:
        case TILE_TREE:
        case TILE_PILLAR:
            t->flags = TILE_FLAG_SOLID | TILE_FLAG_OPAQUE;
            break;
        case TILE_ILLUSION_WALL:
            t->flags = TILE_FLAG_SOLID | TILE_FLAG_OPAQUE | TILE_FLAG_SECRET;
            break;
        case TILE_WATER:
        case TILE_LAVA:
            t->flags = TILE_FLAG_SOLID | TILE_FLAG_LIQUID | ((kind == TILE_LAVA) ? TILE_FLAG_HAZARD : 0u);
            break;
        case TILE_SWAMP_MIRE:
        case TILE_ICE:
            t->flags = TILE_FLAG_HAZARD;
            break;
        case TILE_SANCTUARY:
            t->flags = TILE_FLAG_SAFE;
            break;
        default:
            break;
    }
}

static void carve_rect(world_region_t *reg, int x0, int y0, int w, int h, tile_kind_t k, uint8_t elev) {
    for (int y = y0; y < y0 + h; y++) {
        for (int x = x0; x < x0 + w; x++) {
            set_tile(reg, x, y, k, elev);
        }
    }
}

static void carve_road_or_bridge_cell(world_region_t *reg, int x, int y, tile_kind_t road_kind) {
    if (x < 2 || y < 2 || x >= WORLD_MAP_W - 2 || y >= WORLD_MAP_H - 2) return;
    const world_tile_t *cur = &reg->tiles[y * WORLD_MAP_W + x];
    if (cur->kind == TILE_WATER || cur->kind == TILE_LAVA || cur->kind == TILE_SWAMP_MIRE) {
        set_tile(reg, x, y, TILE_BRIDGE, 1u);
    } else if (cur->kind != TILE_SANCTUARY && cur->kind != TILE_BRIDGE) {
        set_tile(reg, x, y, road_kind, 0u);
    }
}

static void carve_winding_road(world_region_t *reg, ashen_rng_t *rng, int x0, int y0, int x1, int y1, tile_kind_t road_kind, int half_w) {
    int x = x0, y = y0;
    int steps = 0;
    while ((x != x1 || y != y1) && steps++ < 600) {
        for (int dy = -half_w; dy <= half_w; dy++) {
            for (int dx = -half_w; dx <= half_w; dx++) {
                carve_road_or_bridge_cell(reg, x + dx, y + dy, road_kind);
            }
        }
        int dx = x1 - x;
        int dy = y1 - y;
        if (dx != 0 && dy != 0) {
            if (ashen_rng_float01(rng) < 0.58f) x += (dx > 0) ? 1 : -1;
            else                                y += (dy > 0) ? 1 : -1;
            /* Occasional organic lateral meander */
            if (steps % 9 == 0 && x > 10 && x < WORLD_MAP_W - 10 && y > 8 && y < WORLD_MAP_H - 8) {
                y += ashen_rng_range_i32(rng, -1, 1);
            }
        } else if (dx != 0) {
            x += (dx > 0) ? 1 : -1;
        } else if (dy != 0) {
            y += (dy > 0) ? 1 : -1;
        }
    }
}

static void add_obj(world_region_t *reg, world_obj_kind_t k, uint8_t sub, int x, int y,
                    int dx, int dy, bool secret, const char *label) {
    if (reg->obj_count >= WORLD_MAX_OBJS_PER_REGION) return;
    world_obj_t *o = &reg->objs[reg->obj_count++];
    memset(o, 0, sizeof(*o));
    o->id = ((uint32_t)reg->id << 16) | (uint32_t)reg->obj_count;
    o->kind = (uint8_t)k;
    o->sub = sub;
    o->active = 1u;
    o->secret = secret ? 1u : 0u;
    o->x = (int16_t)x;
    o->y = (int16_t)y;
    o->dest_x = (int16_t)dx;
    o->dest_y = (int16_t)dy;
    ashen_strlcpy(o->label, label ? label : "", sizeof(o->label));
}

void world_get_region_spawn(region_id_t id, uint32_t world_seed, int16_t *out_x, int16_t *out_y) {
    uint64_t rseed = ashen_hash_u64((uint64_t)world_seed ^ ((uint64_t)id * 0x9E3779B97F4A7C15ULL));
    ashen_rng_t rng;
    ashen_rng_seed(&rng, rseed);
    int16_t sx = 18, sy = 36;
    if (id == REGION_ASHEN_THRONE) {
        sx = 18;
        sy = (int16_t)ashen_rng_range_i32(&rng, 28, 44);
    } else if (id == REGION_FORGOTTEN_LANDS) {
        sx = (int16_t)ashen_rng_range_i32(&rng, 16, 22);
        sy = (int16_t)ashen_rng_range_i32(&rng, 28, 42);
    } else {
        sx = (int16_t)ashen_rng_range_i32(&rng, 14, 24);
        sy = (int16_t)ashen_rng_range_i32(&rng, 22, 48);
    }
    if (out_x) *out_x = sx;
    if (out_y) *out_y = sy;
}

static void add_portal_pair(world_region_t *reg, ashen_rng_t *rng, uint32_t world_seed,
                            region_id_t dst, int x, int y) {
    const region_meta_t *dm = world_get_region_meta(dst);
    int16_t dx = 18, dy = 36;
    world_get_region_spawn(dst, world_seed, &dx, &dy);
    char lbl[32];
    snprintf(lbl, sizeof(lbl), "-> %s", dm->name_en);
    carve_rect(reg, x - 3, y - 3, 7, 7, TILE_ROAD, 0u);
    add_obj(reg, OBJ_PORTAL, (uint8_t)dst, x, y, dx, dy, false, lbl);
    add_obj(reg, OBJ_TORCH, 0u, x - 2, y - 2, 0, 0, false, "Brazier");
    add_obj(reg, OBJ_TORCH, 0u, x + 2, y - 2, 0, 0, false, "Brazier");
    carve_winding_road(reg, rng, reg->spawn_x, reg->spawn_y, x, y, TILE_ROAD, 1);
}

static int seed_coord(uint64_t s, int tag, int lo, int hi) {
    uint32_t h = (uint32_t)ashen_hash_u64(s ^ ((uint64_t)tag * 0xD6E8FEB86659FD93ULL));
    return lo + (int)(h % (uint32_t)(hi - lo + 1));
}

void world_generate_region(world_region_t *reg, region_id_t id, uint64_t world_seed) {
    if (!reg) return;
    memset(reg, 0, sizeof(*reg));
    reg->id = id;
    uint32_t wseed32 = (uint32_t)(world_seed ? world_seed : 0xA54E2026u);
    reg->seed = ashen_hash_u64((uint64_t)wseed32 ^ ((uint64_t)id * 0x9E3779B97F4A7C15ULL));
    reg->miniboss_alive = true;

    ashen_rng_t rng;
    ashen_rng_seed(&rng, reg->seed);
    const region_meta_t *meta = world_get_region_meta(id);

    tile_kind_t base_floor = meta->is_dungeon ? TILE_STONE_FLOOR : TILE_FLOOR;
    tile_kind_t border_wall = (id == REGION_GLOOMY_FOREST) ? TILE_TREE : TILE_WALL;

    /* Procedural terrain noise & jagged natural borders */
    float n_ox = (float)(ashen_rng_next_u32(&rng) & 255u);
    float n_oy = (float)(ashen_rng_next_u32(&rng) & 255u);
    for (int y = 0; y < WORLD_MAP_H; y++) {
        for (int x = 0; x < WORLD_MAP_W; x++) {
            uint8_t dec = (uint8_t)(ashen_rng_next_u32(&rng) & 0xFFu);
            reg->tiles[y * WORLD_MAP_W + x].decor = dec;
            float bn = value_noise2d(reg->seed, (float)x * 0.18f, (float)y * 0.18f);
            int margin = 2 + (int)(bn * 3.0f);
            if (x < margin || y < margin || x >= WORLD_MAP_W - margin || y >= WORLD_MAP_H - margin) {
                set_tile(reg, x, y, border_wall, 3u);
            } else if (meta->is_dungeon) {
                set_tile(reg, x, y, TILE_WALL, (bn > 0.55f) ? 3u : 2u);
            } else {
                float fn = value_noise2d(reg->seed ^ 0x55AAULL, (float)x * 0.12f + n_ox, (float)y * 0.12f + n_oy);
                tile_kind_t tk = base_floor;
                if (id == REGION_GLOOMY_FOREST && fn > 0.56f) tk = TILE_TALL_GRASS;
                else if (id == REGION_FROZEN_WASTES && fn > 0.60f) tk = TILE_ICE;
                else if (id == REGION_CURSED_SWAMP && fn > 0.54f) tk = TILE_SWAMP_MIRE;
                else if (id == REGION_ANCIENT_RUINS && fn > 0.62f) tk = TILE_STONE_FLOOR;
                else if (id == REGION_FORGOTTEN_LANDS && fn > 0.66f) tk = TILE_TALL_GRASS;
                set_tile(reg, x, y, tk, 0u);
            }
        }
    }

    world_get_region_spawn(id, wseed32, &reg->spawn_x, &reg->spawn_y);

    if (id == REGION_ASHEN_THRONE) {
        carve_rect(reg, 8, 7, WORLD_MAP_W - 16, WORLD_MAP_H - 14, TILE_STONE_FLOOR, 0u);
        carve_rect(reg, 44, 20, 40, 32, TILE_ROAD, 1u);
        carve_winding_road(reg, &rng, reg->spawn_x, reg->spawn_y, 64, 36, TILE_ROAD, 2);
        static const int px[8] = {34, 64, 94, 34, 94, 34, 64, 94};
        static const int py[8] = {18, 16, 18, 36, 36, 54, 56, 54};
        for (int i = 0; i < 8; i++) {
            int jx = px[i] + ashen_rng_range_i32(&rng, -2, 2);
            int jy = py[i] + ashen_rng_range_i32(&rng, -2, 2);
            carve_rect(reg, jx - 1, jy - 1, 3, 3, TILE_PILLAR, 3u);
            add_obj(reg, OBJ_TORCH, 1u, jx, jy + 2, 0, 0, false, "Ashen Brazier");
        }
        carve_rect(reg, 10, 9, 10, 7, TILE_LAVA, 0u);
        carve_rect(reg, WORLD_MAP_W - 20, 9, 10, 7, TILE_LAVA, 0u);
        carve_rect(reg, 10, WORLD_MAP_H - 16, 10, 7, TILE_LAVA, 0u);
        carve_rect(reg, WORLD_MAP_W - 20, WORLD_MAP_H - 16, 10, 7, TILE_LAVA, 0u);
    } else if (meta->is_dungeon) {
        int nrooms = 12;
        int rx[12], ry[12], rw[12], rh[12];
        for (int i = 0; i < nrooms; i++) {
            rw[i] = ashen_rng_range_i32(&rng, 14, 24);
            rh[i] = ashen_rng_range_i32(&rng, 10, 16);
            if (i == 0) {
                rx[i] = ASHEN_CLAMP(reg->spawn_x - rw[i] / 2, 6, WORLD_MAP_W - rw[i] - 8);
                ry[i] = ASHEN_CLAMP(reg->spawn_y - rh[i] / 2, 6, WORLD_MAP_H - rh[i] - 8);
            } else if (i == nrooms - 1) {
                rx[i] = WORLD_MAP_W - rw[i] - ashen_rng_range_i32(&rng, 10, 16);
                ry[i] = ashen_rng_range_i32(&rng, 24, 36);
            } else {
                rx[i] = ashen_rng_range_i32(&rng, 10, WORLD_MAP_W - rw[i] - 10);
                ry[i] = ashen_rng_range_i32(&rng, 6, WORLD_MAP_H - rh[i] - 6);
            }
            carve_rect(reg, rx[i], ry[i], rw[i], rh[i], TILE_STONE_FLOOR, 0u);
            if (rw[i] >= 18 && rh[i] >= 12 && (i % 3 == 1)) {
                set_tile(reg, rx[i] + 3, ry[i] + 3, TILE_PILLAR, 3u);
                set_tile(reg, rx[i] + rw[i] - 4, ry[i] + 3, TILE_PILLAR, 3u);
                set_tile(reg, rx[i] + 3, ry[i] + rh[i] - 4, TILE_PILLAR, 3u);
                set_tile(reg, rx[i] + rw[i] - 4, ry[i] + rh[i] - 4, TILE_PILLAR, 3u);
            }
            if (i > 0) {
                carve_winding_road(reg, &rng,
                    rx[i - 1] + rw[i - 1] / 2, ry[i - 1] + rh[i - 1] / 2,
                    rx[i] + rw[i] / 2, ry[i] + rh[i] / 2, TILE_ROAD, 1);
            }
            if (id == REGION_DEMON_CAVES && (i % 2 == 1)) {
                carve_rect(reg, rx[i] + 2, ry[i] + 2, 3, 2, TILE_LAVA, 0u);
            }
            if ((i & 1) == 0) {
                add_obj(reg, OBJ_TORCH, 0u, rx[i] + 2, ry[i] + 2, 0, 0, false, "Sconce");
            }
            if (i >= 2 && i <= nrooms - 2) {
                add_obj(reg, OBJ_TRAP, (uint8_t)(id == REGION_DEMON_CAVES ? 2 : 0),
                        rx[i] + rw[i] / 2, ry[i] + rh[i] / 2, 0, 0, false, "Rune Trap");
            }
        }
    } else {
        /* Procedural exterior biome: meandering river, scattered cliffs/groves/ruins */
        int river_mid = seed_coord(reg->seed, 10, 52, 76);
        float freq = 0.09f + ashen_rng_float01(&rng) * 0.08f;
        float phase = ashen_rng_float01(&rng) * 6.28f;
        float amp = 4.0f + ashen_rng_float01(&rng) * 6.5f;
        tile_kind_t river_k = (id == REGION_FIERY_LANDS) ? TILE_LAVA :
                              (id == REGION_CURSED_SWAMP) ? TILE_SWAMP_MIRE : TILE_WATER;
        for (int y = 4; y < WORLD_MAP_H - 4; y++) {
            int cx = river_mid + (int)(ashen_sinf((float)y * freq + phase) * amp);
            int rw_half = 1 + (y % 7 == 0 ? 1 : 0);
            for (int w = -rw_half; w <= rw_half; w++) {
                set_tile(reg, cx + w, y, river_k, 0u);
            }
        }

        /* Seeded natural tree groves, stone crags & ruin chambers */
        int clusters = (id == REGION_GLOOMY_FOREST) ? 68 : 42;
        for (int c = 0; c < clusters; c++) {
            int cx = ashen_rng_range_i32(&rng, 7, WORLD_MAP_W - 11);
            int cy = ashen_rng_range_i32(&rng, 6, WORLD_MAP_H - 9);
            if (abs(cx - reg->spawn_x) < 11 && abs(cy - reg->spawn_y) < 10) continue;
            int cw = ashen_rng_range_i32(&rng, 2, 6);
            int ch = ashen_rng_range_i32(&rng, 2, 5);
            tile_kind_t wk = (id == REGION_GLOOMY_FOREST || id == REGION_CURSED_SWAMP || id == REGION_FORGOTTEN_LANDS)
                             ? ((c % 5 == 0) ? TILE_WALL : TILE_TREE)
                             : TILE_WALL;
            carve_rect(reg, cx, cy, cw, ch, wk, (uint8_t)ashen_rng_range_i32(&rng, 2, 3));
            if (wk == TILE_WALL && cw >= 5 && ch >= 4 && (c % 4 == 0)) {
                /* Hollow ruin chamber with pillar */
                carve_rect(reg, cx + 1, cy + 1, cw - 2, ch - 2, TILE_STONE_FLOOR, 0u);
                set_tile(reg, cx + cw / 2, cy + ch - 1, TILE_ROAD, 0u);
            }
        }

        if (meta->has_sanctuary) {
            carve_rect(reg, reg->spawn_x - 8, reg->spawn_y - 6, 17, 13, TILE_SANCTUARY, 0u);
            add_obj(reg, OBJ_TORCH, 1u, reg->spawn_x - 5, reg->spawn_y - 4, 0, 0, false, "Campfire");
            add_obj(reg, OBJ_TORCH, 1u, reg->spawn_x + 5, reg->spawn_y - 4, 0, 0, false, "Campfire");
            add_obj(reg, OBJ_TORCH, 1u, reg->spawn_x, reg->spawn_y + 4, 0, 0, false, "Campfire");
        } else {
            carve_rect(reg, reg->spawn_x - 4, reg->spawn_y - 4, 9, 9, base_floor, 0u);
        }
    }

    /* Procedural Secret Room with Illusion Wall `?` in varied quadrant */
    {
        int quad = (int)(hash2d(reg->seed, 77, 99) & 1u);
        int sx = WORLD_MAP_W - ashen_rng_range_i32(&rng, 14, 24);
        int sy = quad ? (WORLD_MAP_H - ashen_rng_range_i32(&rng, 14, 18)) : ashen_rng_range_i32(&rng, 8, 14);
        carve_rect(reg, sx - 1, sy - 1, 9, 7, TILE_WALL, 3u);
        carve_rect(reg, sx, sy, 7, 5, TILE_STONE_FLOOR, 0u);
        int iy = quad ? (sy - 1) : (sy + 5);
        int cy_out = quad ? (iy - 4) : (iy + 4);
        set_tile(reg, sx + 3, iy, TILE_ILLUSION_WALL, 2u);
        carve_winding_road(reg, &rng, reg->spawn_x, reg->spawn_y, sx + 3, cy_out, TILE_ROAD, 1);
        add_obj(reg, OBJ_CHEST, (uint8_t)ASHEN_MIN(RARITY_MYTHIC, RARITY_RARE + (id / 3)),
                sx + 3, sy + 2, 0, 0, true, "Secret Vault");
    }

    /* Seeded chests, shrines, traps & event obelisk connected nicely */
    for (int i = 0; i < 4; i++) {
        for (int tr = 0; tr < 12; tr++) {
            int tx = ashen_rng_range_i32(&rng, 20, WORLD_MAP_W - 18);
            int ty = ashen_rng_range_i32(&rng, 10, WORLD_MAP_H - 10);
            if (!world_tile_is_solid(reg, tx, ty)) {
                add_obj(reg, OBJ_CHEST, (uint8_t)ASHEN_MIN(RARITY_EPIC, RARITY_UNCOMMON + (id / 4)),
                        tx, ty, 0, 0, false, "Iron Chest");
                break;
            }
        }
    }
    if (id != REGION_ASHEN_THRONE) {
        int shx = seed_coord(reg->seed, 21, 40, 62), shy = seed_coord(reg->seed, 22, 16, 30);
        int obx = seed_coord(reg->seed, 23, 68, 92), oby = seed_coord(reg->seed, 24, 42, 58);
        carve_rect(reg, shx - 2, shy - 2, 5, 5, TILE_STONE_FLOOR, 0u);
        carve_rect(reg, obx - 2, oby - 2, 5, 5, TILE_STONE_FLOOR, 0u);
        add_obj(reg, OBJ_SHRINE, 0u, shx, shy, 0, 0, false, "Ancient Shrine");
        add_obj(reg, OBJ_EVENT_OBELISK, 0u, obx, oby, 0, 0, false, "Cursed Obelisk");
        carve_winding_road(reg, &rng, reg->spawn_x, reg->spawn_y, shx, shy, TILE_ROAD, 1);
        carve_winding_road(reg, &rng, reg->spawn_x, reg->spawn_y, obx, oby, TILE_ROAD, 1);
        for (int t = 0; t < 4; t++) {
            int tx = ashen_rng_range_i32(&rng, 26, WORLD_MAP_W - 22);
            int ty = ashen_rng_range_i32(&rng, 12, WORLD_MAP_H - 12);
            if (!world_tile_is_solid(reg, tx, ty)) {
                add_obj(reg, OBJ_TRAP, (uint8_t)(t % 3), tx, ty, 0, 0, false, "Rune Trap");
            }
        }
    }

    if (id == REGION_FORGOTTEN_LANDS || id == REGION_ANCIENT_RUINS) {
        add_obj(reg, OBJ_NPC_MERCHANT,   0u, reg->spawn_x - 4, reg->spawn_y - 3, 0, 0, false, "Merchant Mara");
        add_obj(reg, OBJ_NPC_BLACKSMITH, 0u, reg->spawn_x + 4, reg->spawn_y - 3, 0, 0, false, "Smith Torin");
        add_obj(reg, OBJ_NPC_ENCHANTER,  0u, reg->spawn_x - 4, reg->spawn_y + 3, 0, 0, false, "Mystic Vael");
        add_obj(reg, OBJ_NPC_HEALER,     0u, reg->spawn_x + 4, reg->spawn_y + 3, 0, 0, false, "Sister Elen");
        add_obj(reg, OBJ_NPC_ELDER,      0u, reg->spawn_x,     reg->spawn_y - 4, 0, 0, false, "Elder Aldric");
    }

    /* Seeded Bidirectional World Graph Portals */
    int py_e = seed_coord(reg->seed, 31, 22, 50);
    int py_w = seed_coord(reg->seed, 32, 22, 50);
    int px_n = seed_coord(reg->seed, 33, 44, 84);
    int px_s = seed_coord(reg->seed, 34, 44, 84);
    switch (id) {
        case REGION_FORGOTTEN_LANDS:
            add_portal_pair(reg, &rng, wseed32, REGION_GLOOMY_FOREST, WORLD_MAP_W - 10, py_e);
            add_portal_pair(reg, &rng, wseed32, REGION_ABANDONED_CEMETERY, px_n, 8);
            break;
        case REGION_GLOOMY_FOREST:
            add_portal_pair(reg, &rng, wseed32, REGION_FORGOTTEN_LANDS, 8, py_w);
            add_portal_pair(reg, &rng, wseed32, REGION_CURSED_SWAMP, WORLD_MAP_W - 10, py_e);
            break;
        case REGION_CURSED_SWAMP:
            add_portal_pair(reg, &rng, wseed32, REGION_GLOOMY_FOREST, 8, py_w);
            add_portal_pair(reg, &rng, wseed32, REGION_ABANDONED_CEMETERY, WORLD_MAP_W - 10, py_e);
            break;
        case REGION_ABANDONED_CEMETERY:
            add_portal_pair(reg, &rng, wseed32, REGION_CURSED_SWAMP, 8, py_w);
            add_portal_pair(reg, &rng, wseed32, REGION_ANCIENT_RUINS, WORLD_MAP_W - 10, py_e);
            add_portal_pair(reg, &rng, wseed32, REGION_FORGOTTEN_LANDS, px_s, WORLD_MAP_H - 8);
            break;
        case REGION_ANCIENT_RUINS:
            add_portal_pair(reg, &rng, wseed32, REGION_ABANDONED_CEMETERY, 8, py_w);
            add_portal_pair(reg, &rng, wseed32, REGION_CATACOMBS, WORLD_MAP_W - 10, py_e);
            add_portal_pair(reg, &rng, wseed32, REGION_FROZEN_WASTES, px_n, 8);
            break;
        case REGION_CATACOMBS:
            add_portal_pair(reg, &rng, wseed32, REGION_ANCIENT_RUINS, 12, py_w);
            add_portal_pair(reg, &rng, wseed32, REGION_DEMON_CAVES, WORLD_MAP_W - 12, py_e);
            break;
        case REGION_DEMON_CAVES:
            add_portal_pair(reg, &rng, wseed32, REGION_CATACOMBS, 12, py_w);
            add_portal_pair(reg, &rng, wseed32, REGION_FIERY_LANDS, WORLD_MAP_W - 12, py_e);
            break;
        case REGION_FROZEN_WASTES:
            add_portal_pair(reg, &rng, wseed32, REGION_ANCIENT_RUINS, 8, py_w);
            add_portal_pair(reg, &rng, wseed32, REGION_FIERY_LANDS, WORLD_MAP_W - 10, py_e);
            break;
        case REGION_FIERY_LANDS:
            add_portal_pair(reg, &rng, wseed32, REGION_DEMON_CAVES, 8, py_w);
            add_portal_pair(reg, &rng, wseed32, REGION_FROZEN_WASTES, px_n, 8);
            add_portal_pair(reg, &rng, wseed32, REGION_CITADEL, WORLD_MAP_W - 10, py_e);
            break;
        case REGION_CITADEL:
            add_portal_pair(reg, &rng, wseed32, REGION_FIERY_LANDS, 12, py_w);
            add_portal_pair(reg, &rng, wseed32, REGION_ASHEN_THRONE, WORLD_MAP_W - 12, py_e);
            break;
        case REGION_ASHEN_THRONE:
            add_portal_pair(reg, &rng, wseed32, REGION_CITADEL, 12, py_w);
            break;
        default:
            break;
    }
}

uint32_t world_hash_layout(const world_region_t *reg) {
    if (!reg) return 0u;
    uint32_t h = 2166136261u;
    for (int i = 0; i < WORLD_MAP_W * WORLD_MAP_H; i++) {
        h ^= (uint32_t)reg->tiles[i].kind;
        h *= 16777619u;
    }
    h ^= (uint32_t)(reg->spawn_x << 16) ^ (uint32_t)reg->spawn_y;
    for (uint8_t o = 0u; o < reg->obj_count; o++) {
        h ^= ((uint32_t)reg->objs[o].x << 8) ^ (uint32_t)reg->objs[o].y;
        h *= 16777619u;
    }
    return h;
}

bool world_tile_is_solid(const void *region_ctx, int tx, int ty) {
    const world_region_t *reg = (const world_region_t *)region_ctx;
    if (!reg || tx < 0 || ty < 0 || tx >= WORLD_MAP_W || ty >= WORLD_MAP_H) return true;
    return (reg->tiles[ty * WORLD_MAP_W + tx].flags & TILE_FLAG_SOLID) != 0u;
}

bool world_tile_is_opaque(const void *region_ctx, int tx, int ty) {
    const world_region_t *reg = (const world_region_t *)region_ctx;
    if (!reg || tx < 0 || ty < 0 || tx >= WORLD_MAP_W || ty >= WORLD_MAP_H) return true;
    return (reg->tiles[ty * WORLD_MAP_W + tx].flags & TILE_FLAG_OPAQUE) != 0u;
}

const world_tile_t *world_get_tile(const world_region_t *reg, int tx, int ty) {
    if (!reg || tx < 0 || ty < 0 || tx >= WORLD_MAP_W || ty >= WORLD_MAP_H) return NULL;
    return &reg->tiles[ty * WORLD_MAP_W + tx];
}

void world_reveal_secret_at(world_region_t *reg, int tx, int ty) {
    if (!reg) return;
    for (int dy = -2; dy <= 2; dy++) {
        for (int dx = -2; dx <= 2; dx++) {
            int x = tx + dx, y = ty + dy;
            if (x < 1 || y < 1 || x >= WORLD_MAP_W - 1 || y >= WORLD_MAP_H - 1) continue;
            world_tile_t *t = &reg->tiles[y * WORLD_MAP_W + x];
            if (t->kind == TILE_ILLUSION_WALL) {
                set_tile(reg, x, y, TILE_ROAD, 0u);
                reg->secret_discovered = true;
            }
        }
    }
}

world_obj_t *world_find_obj_near(world_region_t *reg, float x, float y, float max_dist, int filter_kind) {
    if (!reg) return NULL;
    float best_d2 = max_dist * max_dist;
    world_obj_t *best = NULL;
    for (uint8_t i = 0u; i < reg->obj_count; i++) {
        world_obj_t *o = &reg->objs[i];
        if (filter_kind > 0 && o->kind != (uint8_t)filter_kind) continue;
        if (filter_kind == 0) {
            if (o->kind == OBJ_TORCH || o->kind == OBJ_TRAP) continue;
            if (o->kind != OBJ_PORTAL && o->kind < OBJ_NPC_MERCHANT && o->active == 0u) continue;
        }
        float dx = (float)o->x + 0.5f - x;
        float dy = (float)o->y + 0.5f - y;
        float d2 = dx * dx + dy * dy;
        if (d2 <= best_d2) {
            best_d2 = d2;
            best = o;
        }
    }
    return best;
}
