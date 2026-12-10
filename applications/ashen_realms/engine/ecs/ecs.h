#ifndef ASHEN_ECS_H
#define ASHEN_ECS_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "../util/types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t ecs_id_t;
#define ECS_INVALID_ID 0u

typedef struct {
    bool     alive;
    uint16_t gen;
    uint16_t kind;
    float    x, y;
    float    vx, vy;
    float    radius;
    void    *userdata;
} ecs_slot_t;

typedef struct {
    ecs_slot_t *slots;
    size_t      cap;
    size_t      alive_count;
    uint32_t   *free_stack;
    size_t      free_count;
    size_t      free_cap;
} ecs_pool_t;

void     ecs_pool_init(ecs_pool_t *p);
void     ecs_pool_free(ecs_pool_t *p);
ecs_id_t ecs_alloc(ecs_pool_t *p, uint16_t kind, float x, float y, float radius, void *userdata);
void     ecs_destroy(ecs_pool_t *p, ecs_id_t id);
ecs_slot_t *ecs_get(ecs_pool_t *p, ecs_id_t id);
const ecs_slot_t *ecs_get_const(const ecs_pool_t *p, ecs_id_t id);

/* 2D Spatial Hash Grid for O(1) neighbor queries */
typedef struct {
    uint32_t *head;      /* bucket heads: index or UINT32_MAX */
    uint32_t *next;      /* parallel to entity slot index */
    size_t    next_cap;
    int       grid_w;
    int       grid_h;
    int       cell_shift;
} spatial_grid_t;

bool spatial_grid_init(spatial_grid_t *g, int map_w, int map_h, int cell_shift);
void spatial_grid_free(spatial_grid_t *g);
void spatial_grid_rebuild(spatial_grid_t *g, const ecs_pool_t *p);
int  spatial_grid_query_radius(const spatial_grid_t *g, const ecs_pool_t *p,
                               float cx, float cy, float radius,
                               ecs_id_t *out_ids, int max_out);

/* ASCII Sprite Animation */
typedef struct {
    const char *frames;
    uint32_t    frame_count;
    uint32_t    frame_ms;
    uint32_t    fg_color;
} ascii_anim_t;

char ascii_anim_sample(const ascii_anim_t *anim, uint32_t now_ms, uint32_t seed_phase);

/* Event Bus */
typedef enum {
    EV_BUS_DAMAGE = 1,
    EV_BUS_KILL,
    EV_BUS_LOOT_DROP,
    EV_BUS_LOOT_PICKUP,
    EV_BUS_LEVEL_UP,
    EV_BUS_REGION_CHANGE,
    EV_BUS_BOSS_PHASE,
    EV_BUS_STATUS_APPLY,
    EV_BUS_COUNT
} ev_bus_type_t;

typedef struct {
    ev_bus_type_t type;
    uint32_t      src_id;
    uint32_t      dst_id;
    int32_t       value;
    int32_t       aux;
    float         x, y;
} ev_bus_msg_t;

typedef void (*ev_bus_cb_t)(const ev_bus_msg_t *msg, void *ctx);

typedef struct {
    ev_bus_cb_t cb;
    void       *ctx;
} ev_bus_sub_t;

typedef struct {
    ashen_vec_t subs;
} event_bus_t;

void event_bus_init(event_bus_t *bus);
void event_bus_free(event_bus_t *bus);
bool event_bus_subscribe(event_bus_t *bus, ev_bus_cb_t cb, void *ctx);
void event_bus_emit(event_bus_t *bus, const ev_bus_msg_t *msg);

#ifdef __cplusplus
}
#endif

#endif /* ASHEN_ECS_H */
