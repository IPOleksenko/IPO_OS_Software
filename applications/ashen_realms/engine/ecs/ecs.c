#include "ecs.h"
#include <stdlib.h>
#include <string.h>

static ecs_id_t make_id(uint32_t idx, uint16_t gen) {
    return ((uint32_t)gen << 16) | ((idx + 1u) & 0xFFFFu);
}

static uint32_t id_index(ecs_id_t id) {
    return (id & 0xFFFFu) - 1u;
}

static uint16_t id_gen(ecs_id_t id) {
    return (uint16_t)(id >> 16);
}

void ecs_pool_init(ecs_pool_t *p) {
    if (!p) return;
    memset(p, 0, sizeof(*p));
}

void ecs_pool_free(ecs_pool_t *p) {
    if (!p) return;
    free(p->slots);
    free(p->free_stack);
    memset(p, 0, sizeof(*p));
}

ecs_id_t ecs_alloc(ecs_pool_t *p, uint16_t kind, float x, float y, float radius, void *userdata) {
    if (!p) return ECS_INVALID_ID;
    uint32_t idx;
    if (p->free_count > 0u) {
        idx = p->free_stack[--p->free_count];
    } else {
        size_t need = p->cap ? p->cap : 64u;
        if (p->cap == 0u || p->alive_count + 1u > p->cap) {
            while (need <= p->alive_count) {
                if (need >= 65534u) return ECS_INVALID_ID;
                need *= 2u;
                if (need > 65534u) need = 65534u;
            }
            ecs_slot_t *ns = (ecs_slot_t *)realloc(p->slots, need * sizeof(ecs_slot_t));
            if (!ns) return ECS_INVALID_ID;
            memset(ns + p->cap, 0, (need - p->cap) * sizeof(ecs_slot_t));
            for (size_t i = p->cap; i < need; i++) ns[i].gen = 1u;
            /* Push newly grown indices above existing cap? Easier: scan if no free_stack */
            p->slots = ns;
            size_t old_cap = p->cap;
            p->cap = need;
            /* Grow free_stack to accommodate new slots in reverse so lowest allocates first */
            if (p->free_cap < need) {
                uint32_t *nfs = (uint32_t *)realloc(p->free_stack, need * sizeof(uint32_t));
                if (!nfs) return ECS_INVALID_ID;
                p->free_stack = nfs;
                p->free_cap = need;
            }
            for (size_t i = need; i > old_cap; i--) {
                p->free_stack[p->free_count++] = (uint32_t)(i - 1u);
            }
        }
        idx = p->free_stack[--p->free_count];
    }
    ecs_slot_t *s = &p->slots[idx];
    s->alive = true;
    if (s->gen == 0u) s->gen = 1u;
    s->kind = kind;
    s->x = x;
    s->y = y;
    s->vx = 0.0f;
    s->vy = 0.0f;
    s->radius = radius;
    s->userdata = userdata;
    p->alive_count++;
    return make_id(idx, s->gen);
}

void ecs_destroy(ecs_pool_t *p, ecs_id_t id) {
    ecs_slot_t *s = ecs_get(p, id);
    if (!s) return;
    uint32_t idx = id_index(id);
    s->alive = false;
    s->gen++;
    if (s->gen == 0u) s->gen = 1u;
    s->userdata = NULL;
    if (p->free_count < p->free_cap) {
        p->free_stack[p->free_count++] = idx;
    }
    if (p->alive_count > 0u) p->alive_count--;
}

ecs_slot_t *ecs_get(ecs_pool_t *p, ecs_id_t id) {
    if (!p || id == ECS_INVALID_ID) return NULL;
    uint32_t idx = id_index(id);
    if (idx >= p->cap) return NULL;
    ecs_slot_t *s = &p->slots[idx];
    if (!s->alive || s->gen != id_gen(id)) return NULL;
    return s;
}

const ecs_slot_t *ecs_get_const(const ecs_pool_t *p, ecs_id_t id) {
    return ecs_get((ecs_pool_t *)p, id);
}

/* Spatial Grid */
bool spatial_grid_init(spatial_grid_t *g, int map_w, int map_h, int cell_shift) {
    if (!g || map_w <= 0 || map_h <= 0) return false;
    memset(g, 0, sizeof(*g));
    g->cell_shift = (cell_shift >= 1 && cell_shift <= 5) ? cell_shift : 2;
    int cs = 1 << g->cell_shift;
    g->grid_w = (map_w + cs - 1) / cs;
    g->grid_h = (map_h + cs - 1) / cs;
    size_t n = (size_t)g->grid_w * (size_t)g->grid_h;
    g->head = (uint32_t *)malloc(n * sizeof(uint32_t));
    if (!g->head) return false;
    memset(g->head, 0xFF, n * sizeof(uint32_t));
    return true;
}

void spatial_grid_free(spatial_grid_t *g) {
    if (!g) return;
    free(g->head);
    free(g->next);
    memset(g, 0, sizeof(*g));
}

void spatial_grid_rebuild(spatial_grid_t *g, const ecs_pool_t *p) {
    if (!g || !g->head || !p) return;
    size_t ncells = (size_t)g->grid_w * (size_t)g->grid_h;
    memset(g->head, 0xFF, ncells * sizeof(uint32_t));

    if (p->cap > g->next_cap) {
        uint32_t *nn = (uint32_t *)realloc(g->next, p->cap * sizeof(uint32_t));
        if (!nn) return;
        g->next = nn;
        g->next_cap = p->cap;
    }
    if (g->next_cap > 0u) memset(g->next, 0xFF, p->cap * sizeof(uint32_t));

    for (size_t i = 0u; i < p->cap; i++) {
        if (!p->slots[i].alive) continue;
        int gx = ((int)p->slots[i].x) >> g->cell_shift;
        int gy = ((int)p->slots[i].y) >> g->cell_shift;
        gx = ASHEN_CLAMP(gx, 0, g->grid_w - 1);
        gy = ASHEN_CLAMP(gy, 0, g->grid_h - 1);
        size_t b = (size_t)gy * (size_t)g->grid_w + (size_t)gx;
        g->next[i] = g->head[b];
        g->head[b] = (uint32_t)i;
    }
}

int spatial_grid_query_radius(const spatial_grid_t *g, const ecs_pool_t *p,
                               float cx, float cy, float radius,
                               ecs_id_t *out_ids, int max_out) {
    if (!g || !g->head || !p || !out_ids || max_out <= 0) return 0;
    int gx0 = ASHEN_CLAMP(((int)(cx - radius)) >> g->cell_shift, 0, g->grid_w - 1);
    int gx1 = ASHEN_CLAMP(((int)(cx + radius)) >> g->cell_shift, 0, g->grid_w - 1);
    int gy0 = ASHEN_CLAMP(((int)(cy - radius)) >> g->cell_shift, 0, g->grid_h - 1);
    int gy1 = ASHEN_CLAMP(((int)(cy + radius)) >> g->cell_shift, 0, g->grid_h - 1);
    float r2 = radius * radius;
    int found = 0;

    for (int gy = gy0; gy <= gy1 && found < max_out; gy++) {
        for (int gx = gx0; gx <= gx1 && found < max_out; gx++) {
            uint32_t idx = g->head[(size_t)gy * (size_t)g->grid_w + (size_t)gx];
            while (idx != UINT32_MAX && idx < p->cap && found < max_out) {
                const ecs_slot_t *s = &p->slots[idx];
                if (s->alive) {
                    float dx = s->x - cx;
                    float dy = s->y - cy;
                    if (dx * dx + dy * dy <= r2) {
                        out_ids[found++] = make_id(idx, s->gen);
                    }
                }
                idx = g->next[idx];
            }
        }
    }
    return found;
}

char ascii_anim_sample(const ascii_anim_t *anim, uint32_t now_ms, uint32_t seed_phase) {
    if (!anim || !anim->frames || anim->frame_count == 0u) return '?';
    uint32_t dur = anim->frame_ms ? anim->frame_ms : 150u;
    uint32_t idx = ((now_ms + seed_phase) / dur) % anim->frame_count;
    return anim->frames[idx];
}

void event_bus_init(event_bus_t *bus) {
    if (bus) ashen_vec_init(&bus->subs, sizeof(ev_bus_sub_t));
}

void event_bus_free(event_bus_t *bus) {
    if (bus) ashen_vec_free(&bus->subs);
}

bool event_bus_subscribe(event_bus_t *bus, ev_bus_cb_t cb, void *ctx) {
    if (!bus || !cb) return false;
    ev_bus_sub_t sub = { .cb = cb, .ctx = ctx };
    return ashen_vec_push(&bus->subs, &sub) != NULL;
}

void event_bus_emit(event_bus_t *bus, const ev_bus_msg_t *msg) {
    if (!bus || !msg) return;
    ev_bus_sub_t *subs = (ev_bus_sub_t *)bus->subs.data;
    for (size_t i = 0u; i < bus->subs.count; i++) {
        if (subs[i].cb) subs[i].cb(msg, subs[i].ctx);
    }
}
