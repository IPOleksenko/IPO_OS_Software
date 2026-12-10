#ifndef ASHEN_PHYS_H
#define ASHEN_PHYS_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef bool (*phys_tile_fn_t)(const void *ctx, int tx, int ty);

/* Smooth sliding 2D movement against tilemap solids (separates X and Y axes + substeps) */
bool phys_move_slide(const void *map_ctx, phys_tile_fn_t is_solid,
                     float *io_x, float *io_y, float radius,
                     float dx, float dy);

/* Exact Bresenham Line of Sight */
bool phys_los_clear(const void *map_ctx, phys_tile_fn_t is_opaque,
                    int x0, int y0, int x1, int y1);

/* Marks visible tiles within max_radius into vis_map (0=unchanged, 2=visible) */
void phys_compute_fov(const void *map_ctx, phys_tile_fn_t is_opaque,
                      int map_w, int map_h,
                      int origin_x, int origin_y, int radius,
                      uint8_t *vis_map);

#ifdef __cplusplus
}
#endif

#endif /* ASHEN_PHYS_H */
