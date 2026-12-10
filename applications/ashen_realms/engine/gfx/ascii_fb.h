#ifndef ASHEN_ASCII_FB_H
#define ASHEN_ASCII_FB_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ASHEN_CELL_W 8
#define ASHEN_CELL_H 16

#define ASHEN_RGB(r, g, b) (((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))
#define ASHEN_R(c) (((c) >> 16) & 0xFFu)
#define ASHEN_G(c) (((c) >> 8) & 0xFFu)
#define ASHEN_B(c) ((c) & 0xFFu)

typedef struct {
    uint32_t glyph; /* Unicode codepoint (ASCII, Box Drawing, Cyrillic, etc.) */
    uint32_t fg;    /* 0x00RRGGBB */
    uint32_t bg;    /* 0x00RRGGBB */
    uint8_t  flags; /* bit0=bold/bright, bit1=underline */
} ascii_cell_t;

typedef struct {
    uint32_t codepoint;
    uint8_t  rows[16];
} ifnt_glyph_t;

typedef struct {
    int           cols;
    int           rows;
    int           px_w;
    int           px_h;
    int           origin_x;
    int           origin_y;
    ascii_cell_t *cells;
    ascii_cell_t *prev_cells;
    uint32_t     *pixels;
    bool          full_redraw;
    int           dirty_px_x;
    int           dirty_px_y;
    int           dirty_px_w;
    int           dirty_px_h;
    bool          first_present_done;
    ifnt_glyph_t *font_glyphs;
    size_t        font_count;
    bool          ascii_lut_ok[128];
    uint8_t       ascii_lut[128][16];
} ascii_fb_t;

bool ascii_fb_init(ascii_fb_t *fb, int px_w, int px_h);
void ascii_fb_free(ascii_fb_t *fb);
bool ascii_fb_resize(ascii_fb_t *fb, int px_w, int px_h);
bool ascii_fb_load_ifnt(ascii_fb_t *fb, const char *path);

void ascii_fb_clear(ascii_fb_t *fb, uint32_t glyph, uint32_t fg, uint32_t bg);
void ascii_fb_put(ascii_fb_t *fb, int cx, int cy, uint32_t glyph, uint32_t fg, uint32_t bg, uint8_t flags);
void ascii_fb_fill_rect(ascii_fb_t *fb, int x, int y, int w, int h, uint32_t glyph, uint32_t fg, uint32_t bg);
void ascii_fb_draw_box(ascii_fb_t *fb, int x, int y, int w, int h, uint32_t fg, uint32_t bg, bool double_line, const char *title_utf8);
int  ascii_fb_draw_text(ascii_fb_t *fb, int x, int y, int max_w, const char *utf8, uint32_t fg, uint32_t bg, uint8_t flags);
void ascii_fb_draw_bar(ascii_fb_t *fb, int x, int y, int w, int cur, int max, uint32_t fill_fg, uint32_t empty_fg, uint32_t bg);

void ascii_fb_rasterize(ascii_fb_t *fb);

/* Dark Fantasy Color & Pseudo-3D Lighting Helpers */
uint32_t ascii_rgb_lerp(uint32_t a, uint32_t b, float t);
uint32_t ascii_rgb_scale(uint32_t c, float mul);
uint32_t ascii_rgb_add(uint32_t a, uint32_t b);
uint32_t ascii_rgb_lit(uint32_t albedo, uint32_t light_rgb);

static inline uint32_t ascii_rgb_scale_q8(uint32_t c, uint32_t q8) {
    uint32_t r = (ASHEN_R(c) * q8) >> 8;
    uint32_t g = (ASHEN_G(c) * q8) >> 8;
    uint32_t b = (ASHEN_B(c) * q8) >> 8;
    return ASHEN_RGB(r > 255u ? 255u : r, g > 255u ? 255u : g, b > 255u ? 255u : b);
}

static inline uint32_t ascii_rgb_lit_rgb(uint32_t albedo, uint32_t lr, uint32_t lg, uint32_t lb) {
    uint32_t r = (ASHEN_R(albedo) * (lr > 255u ? 255u : lr)) >> 8;
    uint32_t g = (ASHEN_G(albedo) * (lg > 255u ? 255u : lg)) >> 8;
    uint32_t b = (ASHEN_B(albedo) * (lb > 255u ? 255u : lb)) >> 8;
    return ASHEN_RGB(r, g, b);
}

#ifdef __cplusplus
}
#endif

#endif /* ASHEN_ASCII_FB_H */
