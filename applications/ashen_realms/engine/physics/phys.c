#include "phys.h"
#include "../util/types.h"
#include <math.h>

static bool circle_collides_tiles(const void *map_ctx, phys_tile_fn_t is_solid,
                                  float cx, float cy, float r) {
    if (!is_solid) return false;
    int x0 = (int)floorf(cx - r);
    int x1 = (int)floorf(cx + r);
    int y0 = (int)floorf(cy - r);
    int y1 = (int)floorf(cy + r);
    for (int ty = y0; ty <= y1; ty++) {
        for (int tx = x0; tx <= x1; tx++) {
            if (!is_solid(map_ctx, tx, ty)) continue;
            float nx = ASHEN_CLAMP(cx, (float)tx, (float)(tx + 1));
            float ny = ASHEN_CLAMP(cy, (float)ty, (float)(ty + 1));
            float ddx = cx - nx;
            float ddy = cy - ny;
            if (ddx * ddx + ddy * ddy < r * r) return true;
        }
    }
    return false;
}

static float min_solid_clearance2(const void *map_ctx, phys_tile_fn_t is_solid,
                                  float cx, float cy, float r) {
    if (!is_solid) return 100.0f;
    float best = 100.0f;
    int x0 = (int)floorf(cx - r - 1.0f);
    int x1 = (int)floorf(cx + r + 1.0f);
    int y0 = (int)floorf(cy - r - 1.0f);
    int y1 = (int)floorf(cy + r + 1.0f);
    for (int ty = y0; ty <= y1; ty++) {
        for (int tx = x0; tx <= x1; tx++) {
            if (!is_solid(map_ctx, tx, ty)) continue;
            float nx = ASHEN_CLAMP(cx, (float)tx, (float)(tx + 1));
            float ny = ASHEN_CLAMP(cy, (float)ty, (float)(ty + 1));
            float ddx = cx - nx;
            float ddy = cy - ny;
            float d2 = ddx * ddx + ddy * ddy;
            if (d2 < best) best = d2;
        }
    }
    return best;
}

static bool accept_slide_pos(const void *map_ctx, phys_tile_fn_t is_solid,
                             float cur_x, float cur_y, float cand_x, float cand_y, float r) {
    if (!circle_collides_tiles(map_ctx, is_solid, cand_x, cand_y, r)) return true;
    /* Overlap recovery: if already grazing/overlapping a solid corner (e.g. knockback/blink), allow moves that strictly increase clearance onto non-solid tiles! */
    if (!is_solid || is_solid(map_ctx, (int)floorf(cand_x), (int)floorf(cand_y))) return false;
    float cur_c = min_solid_clearance2(map_ctx, is_solid, cur_x, cur_y, r);
    float new_c = min_solid_clearance2(map_ctx, is_solid, cand_x, cand_y, r);
    return (new_c > cur_c + 1e-5f);
}

bool phys_move_slide(const void *map_ctx, phys_tile_fn_t is_solid,
                     float *io_x, float *io_y, float radius,
                     float dx, float dy) {
    if (!io_x || !io_y) return false;
    float max_d = ASHEN_MAX(fabsf(dx), fabsf(dy));
    int steps = (int)ceilf(max_d / 0.20f);
    if (steps < 1) steps = 1;
    if (steps > 32) steps = 32;

    float sx = dx / (float)steps;
    float sy = dy / (float)steps;
    bool hit = false;

    for (int i = 0; i < steps; i++) {
        float nx = *io_x + sx;
        if (accept_slide_pos(map_ctx, is_solid, *io_x, *io_y, nx, *io_y, radius)) {
            *io_x = nx;
        } else {
            hit = true;
        }
        float ny = *io_y + sy;
        if (accept_slide_pos(map_ctx, is_solid, *io_x, *io_y, *io_x, ny, radius)) {
            *io_y = ny;
        } else {
            hit = true;
        }
    }
    return !hit;
}

bool phys_los_clear(const void *map_ctx, phys_tile_fn_t is_opaque,
                    int x0, int y0, int x1, int y1) {
    if (!is_opaque) return true;
    int dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    int sx = (x0 < x1) ? 1 : -1;
    int dy = -((y1 > y0) ? (y1 - y0) : (y0 - y1));
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;

    int x = x0, y = y0;
    for (;;) {
        if (x == x1 && y == y1) return true;
        if (!(x == x0 && y == y0) && is_opaque(map_ctx, x, y)) return false;
        int e2 = 2 * err;
        if (e2 >= dy) {
            if (x == x1) break;
            err += dy;
            x += sx;
        }
        if (e2 <= dx) {
            if (y == y1) break;
            err += dx;
            y += sy;
        }
    }
    return true;
}

void phys_compute_fov(const void *map_ctx, phys_tile_fn_t is_opaque,
                      int map_w, int map_h,
                      int origin_x, int origin_y, int radius,
                      uint8_t *vis_map) {
    if (!vis_map || map_w <= 0 || map_h <= 0 || radius <= 0) return;

    /* Demote previously VISIBLE (2) cells to REMEMBERED (1) inside full map */
    size_t total = (size_t)map_w * (size_t)map_h;
    for (size_t i = 0u; i < total; i++) {
        if (vis_map[i] == 2u) vis_map[i] = 1u;
    }

    int x0 = ASHEN_MAX(0, origin_x - radius);
    int x1 = ASHEN_MIN(map_w - 1, origin_x + radius);
    int y0 = ASHEN_MAX(0, origin_y - radius);
    int y1 = ASHEN_MIN(map_h - 1, origin_y + radius);
    int r2 = radius * radius;

    for (int ty = y0; ty <= y1; ty++) {
        for (int tx = x0; tx <= x1; tx++) {
            int dx = tx - origin_x;
            int dy = ty - origin_y;
            if (dx * dx + dy * dy > r2) continue;
            if (phys_los_clear(map_ctx, is_opaque, origin_x, origin_y, tx, ty)) {
                vis_map[(size_t)ty * (size_t)map_w + (size_t)tx] = 2u;
            }
        }
    }
}
