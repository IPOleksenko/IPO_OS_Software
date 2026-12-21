#include "slate_common.h"

static uint32_t *s_fb32 = NULL;
static int s_fb_w = 0;
static int s_fb_h = 0;
static uint32_t *s_wallpaper32 = NULL;
static int s_wp_w = 0;
static int s_wp_h = 0;

/* Cursor backup patch inside cursor-free s_fb32 (supports up to 3x cursor scale: 36x57 <= 64x64) */
static uint32_t *s_cur_patch = NULL;
static int s_cur_px = 0, s_cur_py = 0, s_cur_pw = 0, s_cur_ph = 0;
static bool s_cur_valid = false;
static int s_last_cur_x = -1, s_last_cur_y = -1;
static int s_last_cur_scale = 1;
static bool s_last_cur_hidden = false;

typedef struct { int x0, y0, x1, y1; } de_rect_t;
#define MAX_DIRTY_RECTS 16
static de_rect_t s_dirties[MAX_DIRTY_RECTS];
static int s_dirty_cnt = 0;
static bool s_dirty_all = true;

/* ============================================================================
 * Built-in Crisp 8x16 Unicode (Cyrillic + Typographic) Glyphs (Zero External Deps)
 * Indexes: 0..31 = U+0410..U+042F, 32..63 = U+0430..U+044F,
 *          64 = U+0401, 65 = U+0451, 66 = U+00AB, 67 = U+00BB, 68 = U+2014, 69 = U+2116
 * ============================================================================ */
static const uint8_t s_cyr_8x16[70][16] = {
    /* U+0410 */ {0x00,0x00,0x18,0x24,0x42,0x42,0x42,0x7E,0x42,0x42,0x42,0x42,0x42,0x00,0x00,0x00},
    /* U+0411 */ {0x00,0x00,0x7E,0x40,0x40,0x40,0x7C,0x42,0x42,0x42,0x42,0x42,0x7C,0x00,0x00,0x00},
    /* U+0412 */ {0x00,0x00,0x7C,0x42,0x42,0x42,0x7C,0x42,0x42,0x42,0x42,0x42,0x7C,0x00,0x00,0x00},
    /* U+0413 */ {0x00,0x00,0x7E,0x42,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x00,0x00,0x00},
    /* U+0414 */ {0x00,0x00,0x1E,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x7F,0x41,0x41,0x00,0x00},
    /* U+0415 */ {0x00,0x00,0x7E,0x40,0x40,0x40,0x7C,0x40,0x40,0x40,0x40,0x40,0x7E,0x00,0x00,0x00},
    /* U+0416 */ {0x00,0x00,0x92,0x92,0x54,0x54,0x38,0x38,0x54,0x54,0x92,0x92,0x92,0x00,0x00,0x00},
    /* U+0417 */ {0x00,0x00,0x3C,0x42,0x42,0x02,0x1C,0x02,0x02,0x42,0x42,0x42,0x3C,0x00,0x00,0x00},
    /* U+0418 */ {0x00,0x00,0x42,0x42,0x42,0x46,0x4A,0x52,0x62,0x42,0x42,0x42,0x42,0x00,0x00,0x00},
    /* U+0419 */ {0x00,0x18,0x00,0x42,0x42,0x46,0x4A,0x52,0x62,0x42,0x42,0x42,0x42,0x00,0x00,0x00},
    /* U+041A */ {0x00,0x00,0x42,0x44,0x48,0x50,0x60,0x50,0x48,0x44,0x42,0x42,0x42,0x00,0x00,0x00},
    /* U+041B */ {0x00,0x00,0x1E,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x42,0x82,0x00,0x00,0x00},
    /* U+041C */ {0x00,0x00,0x42,0x66,0x66,0x5A,0x5A,0x42,0x42,0x42,0x42,0x42,0x42,0x00,0x00,0x00},
    /* U+041D */ {0x00,0x00,0x42,0x42,0x42,0x42,0x7E,0x42,0x42,0x42,0x42,0x42,0x42,0x00,0x00,0x00},
    /* U+041E */ {0x00,0x00,0x3C,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x3C,0x00,0x00,0x00},
    /* U+041F */ {0x00,0x00,0x7E,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x00,0x00,0x00},
    /* U+0420 */ {0x00,0x00,0x7C,0x42,0x42,0x42,0x42,0x7C,0x40,0x40,0x40,0x40,0x40,0x00,0x00,0x00},
    /* U+0421 */ {0x00,0x00,0x3C,0x42,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x42,0x3C,0x00,0x00,0x00},
    /* U+0422 */ {0x00,0x00,0xFE,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x00,0x00,0x00},
    /* U+0423 */ {0x00,0x00,0x42,0x42,0x42,0x42,0x24,0x18,0x08,0x08,0x10,0x20,0x40,0x00,0x00,0x00},
    /* U+0424 */ {0x00,0x00,0x18,0x7E,0x5A,0x99,0x99,0x99,0x99,0x5A,0x7E,0x18,0x18,0x00,0x00,0x00},
    /* U+0425 */ {0x00,0x00,0x42,0x42,0x24,0x24,0x18,0x18,0x24,0x24,0x42,0x42,0x42,0x00,0x00,0x00},
    /* U+0426 */ {0x00,0x00,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x7F,0x01,0x01,0x00,0x00},
    /* U+0427 */ {0x00,0x00,0x42,0x42,0x42,0x42,0x42,0x3E,0x02,0x02,0x02,0x02,0x02,0x00,0x00,0x00},
    /* U+0428 */ {0x00,0x00,0x92,0x92,0x92,0x92,0x92,0x92,0x92,0x92,0x92,0x92,0xFE,0x00,0x00,0x00},
    /* U+0429 */ {0x00,0x00,0x92,0x92,0x92,0x92,0x92,0x92,0x92,0x92,0x92,0xFF,0x01,0x01,0x00,0x00},
    /* U+042A */ {0x00,0x00,0xE0,0x20,0x20,0x20,0x3C,0x22,0x22,0x22,0x22,0x22,0x3C,0x00,0x00,0x00},
    /* U+042B */ {0x00,0x00,0x82,0x82,0x82,0x82,0xE2,0x92,0x92,0x92,0x92,0x92,0xE2,0x00,0x00,0x00},
    /* U+042C */ {0x00,0x00,0x40,0x40,0x40,0x40,0x7C,0x42,0x42,0x42,0x42,0x42,0x7C,0x00,0x00,0x00},
    /* U+042D */ {0x00,0x00,0x3C,0x42,0x02,0x02,0x1E,0x02,0x02,0x02,0x42,0x42,0x3C,0x00,0x00,0x00},
    /* U+042E */ {0x00,0x00,0x8C,0x92,0x92,0x92,0xF2,0x92,0x92,0x92,0x92,0x92,0x8C,0x00,0x00,0x00},
    /* U+042F */ {0x00,0x00,0x3E,0x42,0x42,0x42,0x3E,0x12,0x22,0x42,0x42,0x42,0x42,0x00,0x00,0x00},
    /* U+0430 */ {0x00,0x00,0x00,0x00,0x00,0x3C,0x02,0x02,0x3E,0x42,0x42,0x46,0x3A,0x00,0x00,0x00},
    /* U+0431 */ {0x00,0x00,0x0C,0x30,0x40,0x40,0x7C,0x42,0x42,0x42,0x42,0x42,0x3C,0x00,0x00,0x00},
    /* U+0432 */ {0x00,0x00,0x00,0x00,0x00,0x7C,0x42,0x42,0x7C,0x42,0x42,0x42,0x7C,0x00,0x00,0x00},
    /* U+0433 */ {0x00,0x00,0x00,0x00,0x00,0x7E,0x42,0x40,0x40,0x40,0x40,0x40,0x40,0x00,0x00,0x00},
    /* U+0434 */ {0x00,0x00,0x00,0x00,0x00,0x1E,0x22,0x22,0x22,0x22,0x22,0x7F,0x41,0x41,0x00,0x00},
    /* U+0435 */ {0x00,0x00,0x00,0x00,0x00,0x3C,0x42,0x42,0x7E,0x40,0x40,0x42,0x3C,0x00,0x00,0x00},
    /* U+0436 */ {0x00,0x00,0x00,0x00,0x00,0x92,0x54,0x38,0x38,0x54,0x92,0x92,0x92,0x00,0x00,0x00},
    /* U+0437 */ {0x00,0x00,0x00,0x00,0x00,0x3C,0x42,0x02,0x1C,0x02,0x42,0x42,0x3C,0x00,0x00,0x00},
    /* U+0438 */ {0x00,0x00,0x00,0x00,0x00,0x42,0x42,0x46,0x4A,0x52,0x62,0x42,0x42,0x00,0x00,0x00},
    /* U+0439 */ {0x00,0x00,0x18,0x00,0x00,0x42,0x42,0x46,0x4A,0x52,0x62,0x42,0x42,0x00,0x00,0x00},
    /* U+043A */ {0x00,0x00,0x00,0x00,0x00,0x42,0x44,0x48,0x70,0x48,0x44,0x42,0x42,0x00,0x00,0x00},
    /* U+043B */ {0x00,0x00,0x00,0x00,0x00,0x1E,0x22,0x22,0x22,0x22,0x22,0x42,0x82,0x00,0x00,0x00},
    /* U+043C */ {0x00,0x00,0x00,0x00,0x00,0x42,0x66,0x5A,0x42,0x42,0x42,0x42,0x42,0x00,0x00,0x00},
    /* U+043D */ {0x00,0x00,0x00,0x00,0x00,0x42,0x42,0x42,0x7E,0x42,0x42,0x42,0x42,0x00,0x00,0x00},
    /* U+043E */ {0x00,0x00,0x00,0x00,0x00,0x3C,0x42,0x42,0x42,0x42,0x42,0x42,0x3C,0x00,0x00,0x00},
    /* U+043F */ {0x00,0x00,0x00,0x00,0x00,0x7E,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x00,0x00,0x00},
    /* U+0440 */ {0x00,0x00,0x00,0x00,0x00,0x7C,0x42,0x42,0x42,0x42,0x42,0x7C,0x40,0x40,0x40,0x00},
    /* U+0441 */ {0x00,0x00,0x00,0x00,0x00,0x3C,0x42,0x40,0x40,0x40,0x40,0x42,0x3C,0x00,0x00,0x00},
    /* U+0442 */ {0x00,0x00,0x00,0x00,0x00,0xFE,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x00,0x00,0x00},
    /* U+0443 */ {0x00,0x00,0x00,0x00,0x00,0x42,0x42,0x42,0x42,0x24,0x1C,0x04,0x08,0x30,0x00,0x00},
    /* U+0444 */ {0x00,0x00,0x00,0x10,0x10,0x7C,0x92,0x92,0x92,0x92,0x92,0x7C,0x10,0x10,0x10,0x00},
    /* U+0445 */ {0x00,0x00,0x00,0x00,0x00,0x42,0x42,0x24,0x18,0x18,0x24,0x42,0x42,0x00,0x00,0x00},
    /* U+0446 */ {0x00,0x00,0x00,0x00,0x00,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x7F,0x01,0x01,0x00},
    /* U+0447 */ {0x00,0x00,0x00,0x00,0x00,0x42,0x42,0x42,0x42,0x3E,0x02,0x02,0x02,0x00,0x00,0x00},
    /* U+0448 */ {0x00,0x00,0x00,0x00,0x00,0x92,0x92,0x92,0x92,0x92,0x92,0x92,0xFE,0x00,0x00,0x00},
    /* U+0449 */ {0x00,0x00,0x00,0x00,0x00,0x92,0x92,0x92,0x92,0x92,0x92,0x92,0xFF,0x01,0x01,0x00},
    /* U+044A */ {0x00,0x00,0x00,0x00,0x00,0xE0,0x20,0x20,0x3C,0x22,0x22,0x22,0x3C,0x00,0x00,0x00},
    /* U+044B */ {0x00,0x00,0x00,0x00,0x00,0x82,0x82,0x82,0xE2,0x92,0x92,0x92,0xE2,0x00,0x00,0x00},
    /* U+044C */ {0x00,0x00,0x00,0x00,0x00,0x40,0x40,0x40,0x7C,0x42,0x42,0x42,0x7C,0x00,0x00,0x00},
    /* U+044D */ {0x00,0x00,0x00,0x00,0x00,0x3C,0x42,0x02,0x1E,0x02,0x42,0x42,0x3C,0x00,0x00,0x00},
    /* U+044E */ {0x00,0x00,0x00,0x00,0x00,0x8C,0x92,0x92,0xF2,0x92,0x92,0x92,0x8C,0x00,0x00,0x00},
    /* U+044F */ {0x00,0x00,0x00,0x00,0x00,0x3E,0x42,0x42,0x3E,0x12,0x22,0x42,0x42,0x00,0x00,0x00},
    /* U+0401 */ {0x24,0x00,0x7E,0x40,0x40,0x40,0x7C,0x40,0x40,0x40,0x40,0x40,0x7E,0x00,0x00,0x00},
    /* U+0451 */ {0x00,0x24,0x00,0x00,0x00,0x3C,0x42,0x42,0x7E,0x40,0x40,0x42,0x3C,0x00,0x00,0x00},
    /* U+00AB */ {0x00,0x00,0x00,0x00,0x00,0x12,0x24,0x48,0x24,0x12,0x00,0x00,0x00,0x00,0x00,0x00},
    /* U+00BB */ {0x00,0x00,0x00,0x00,0x00,0x48,0x24,0x12,0x24,0x48,0x00,0x00,0x00,0x00,0x00,0x00},
    /* U+2014 */ {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
    /* U+2116 */ {0x00,0x00,0x42,0x62,0x52,0x4A,0x46,0x42,0x00,0x0E,0x0A,0x0E,0x00,0x00,0x00,0x00}
};

/* ============================================================================
 * Wallpaper & Framebuffer Cache Allocation + Dirty Rects
 * ============================================================================ */

static void de_build_wallpaper(int w, int h) {
    if (!s_wallpaper32 || w <= 0 || h <= 0) return;
    uint32_t c1 = g_de.theme.bg_top;
    uint32_t c2 = g_de.theme.bg_bot;
    uint32_t cg = g_de.theme.bg_glow;
    uint32_t mode = g_de.theme.wp_mode;

    int r1 = (int)((c1 >> 16) & 0xFFu), g1 = (int)((c1 >> 8) & 0xFFu), b1 = (int)(c1 & 0xFFu);
    int r2 = (int)((c2 >> 16) & 0xFFu), g2 = (int)((c2 >> 8) & 0xFFu), b2 = (int)(c2 & 0xFFu);
    int gr = (int)((cg >> 16) & 0xFFu), gg = (int)((cg >> 8) & 0xFFu), gb = (int)(cg & 0xFFu);

    for (int y = 0; y < h; y++) {
        int gy = (h > 1) ? ((y * 255) / (h - 1)) : 0;
        uint32_t *row = s_wallpaper32 + (size_t)y * (size_t)w;
        int dy = (mode == 1u) ? (y - (h * 68 / 100)) : (y - (h / 2));
        bool hgrid = ((g_de.theme.wp_grid != 0u) || (mode == 2u)) && ((y % 48) == 0);

        for (int x = 0; x < w; x++) {
            int r = r1, g = g1, b = b1;
            if (mode != 3u) {
                int gx = (w > 1) ? ((x * 255) / (w - 1)) : 0;
                int mix = (mode == 1u) ? gy : ((gx + gy) >> 1);
                r = r1 + (((r2 - r1) * mix) >> 8);
                g = g1 + (((g2 - g1) * mix) >> 8);
                b = b1 + (((b2 - b1) * mix) >> 8);

                int dx = x - (w * 58 / 100);
                int div = (mode == 1u) ? 4200 : 2800;
                int d2 = (dx * dx + dy * dy) / div;
                if (d2 < 240) {
                    int wgt = ((240 - d2) * 80) / 240;
                    r += ((gr - r) * wgt) >> 8;
                    g += ((gg - g) * wgt) >> 8;
                    b += ((gb - b) * wgt) >> 8;
                }
            }
            if (hgrid || (((g_de.theme.wp_grid != 0u) || (mode == 2u)) && (x % 48) == 0)) {
                int delta = (r + g + b > 420) ? -10 : 6;
                r += delta; g += delta; b += delta + 2;
            }
            if (mode == 2u && (x % 24) == 0 && (y % 24) == 0) {
                r += 8; g += 10; b += 14;
            }
            if (r < 0) r = 0;
            if (r > 255) r = 255;
            if (g < 0) g = 0;
            if (g > 255) g = 255;
            if (b < 0) b = 0;
            if (b > 255) b = 255;
            row[x] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        }
    }
    s_wp_w = w;
    s_wp_h = h;
}

void de_gfx_rebuild_wallpaper(void) {
    if (s_wallpaper32 && s_fb_w > 0 && s_fb_h > 0) {
        de_build_wallpaper(s_fb_w, s_fb_h);
        de_gfx_invalidate_all();
    }
}

bool de_gfx_ensure_buffers(int w, int h) {
    if (w <= 0 || h <= 0) return false;
    if (s_fb32 && s_wallpaper32 && s_fb_w == w && s_fb_h == h) return true;

    size_t bytes = (size_t)w * (size_t)h * sizeof(uint32_t);
    uint32_t *nf = (uint32_t *)kmalloc(bytes);
    uint32_t *nw = (uint32_t *)kmalloc(bytes);
    if (!nf || !nw) {
        if (nf) kfree(nf);
        if (nw) kfree(nw);
        return false;
    }
    if (!s_cur_patch) {
        s_cur_patch = (uint32_t *)kmalloc(64u * 64u * sizeof(uint32_t));
    }
    if (s_fb32) kfree(s_fb32);
    if (s_wallpaper32) kfree(s_wallpaper32);
    s_fb32 = nf;
    s_wallpaper32 = nw;
    s_fb_w = w;
    s_fb_h = h;
    s_cur_valid = false;
    de_build_wallpaper(w, h);
    memcpy(s_fb32, s_wallpaper32, bytes);
    de_gfx_invalidate_all();
    return true;
}

void de_gfx_free_buffers(void) {
    if (s_fb32) { kfree(s_fb32); s_fb32 = NULL; }
    if (s_wallpaper32) { kfree(s_wallpaper32); s_wallpaper32 = NULL; }
    if (s_cur_patch) { kfree(s_cur_patch); s_cur_patch = NULL; }
    s_fb_w = 0; s_fb_h = 0;
    s_wp_w = 0; s_wp_h = 0;
    s_cur_valid = false;
}

void de_gfx_invalidate_all(void) {
    s_dirty_all = true;
    s_dirty_cnt = 1;
    s_dirties[0].x0 = 0;
    s_dirties[0].y0 = 0;
    s_dirties[0].x1 = s_fb_w;
    s_dirties[0].y1 = s_fb_h;
}

void de_gfx_invalidate_rect(int x, int y, int w, int h) {
    if (w <= 0 || h <= 0 || s_fb_w <= 0 || s_fb_h <= 0 || s_dirty_all) return;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w; if (x1 > s_fb_w) x1 = s_fb_w;
    int y1 = y + h; if (y1 > s_fb_h) y1 = s_fb_h;
    if (x1 <= x0 || y1 <= y0) return;

    /* Merge with intersecting or touching rectangle if found */
    for (int i = 0; i < s_dirty_cnt; i++) {
        de_rect_t *r = &s_dirties[i];
        if (!(x1 < r->x0 - 2 || x0 > r->x1 + 2 || y1 < r->y0 - 2 || y0 > r->y1 + 2)) {
            if (x0 < r->x0) r->x0 = x0;
            if (y0 < r->y0) r->y0 = y0;
            if (x1 > r->x1) r->x1 = x1;
            if (y1 > r->y1) r->y1 = y1;
            return;
        }
    }
    if (s_dirty_cnt < MAX_DIRTY_RECTS) {
        s_dirties[s_dirty_cnt++] = (de_rect_t){ x0, y0, x1, y1 };
    } else {
        /* Coalesce into bounding box at slot 0 */
        for (int i = 1; i < s_dirty_cnt; i++) {
            if (s_dirties[i].x0 < s_dirties[0].x0) s_dirties[0].x0 = s_dirties[i].x0;
            if (s_dirties[i].y0 < s_dirties[0].y0) s_dirties[0].y0 = s_dirties[i].y0;
            if (s_dirties[i].x1 > s_dirties[0].x1) s_dirties[0].x1 = s_dirties[i].x1;
            if (s_dirties[i].y1 > s_dirties[0].y1) s_dirties[0].y1 = s_dirties[i].y1;
        }
        if (x0 < s_dirties[0].x0) s_dirties[0].x0 = x0;
        if (y0 < s_dirties[0].y0) s_dirties[0].y0 = y0;
        if (x1 > s_dirties[0].x1) s_dirties[0].x1 = x1;
        if (y1 > s_dirties[0].y1) s_dirties[0].y1 = y1;
        s_dirty_cnt = 1;
    }
}

bool de_gfx_is_dirty(void) {
    return s_dirty_all || (s_dirty_cnt > 0);
}

/* ============================================================================
 * Clip-Safe XRGB8888 Drawing Primitives
 * ============================================================================ */

void de_draw_rect_clip(int x, int y, int w, int h, uint32_t col,
                       int cx0, int cy0, int cx1, int cy1) {
    if (!s_fb32 || w <= 0 || h <= 0) return;
    int x0 = x < cx0 ? cx0 : x;
    int y0 = y < cy0 ? cy0 : y;
    int x1 = x + w; if (x1 > cx1) x1 = cx1;
    int y1 = y + h; if (y1 > cy1) y1 = cy1;
    if (x1 <= x0 || y1 <= y0) return;
    int span = x1 - x0;
    for (int py = y0; py < y1; py++) {
        uint32_t *dst = s_fb32 + (size_t)py * (size_t)s_fb_w + (size_t)x0;
        for (int i = 0; i < span; i++) dst[i] = col;
    }
}

void de_draw_rect_outline_clip(int x, int y, int w, int h, uint32_t col,
                               int cx0, int cy0, int cx1, int cy1) {
    if (w <= 0 || h <= 0) return;
    de_draw_rect_clip(x, y, w, 1, col, cx0, cy0, cx1, cy1);
    de_draw_rect_clip(x, y + h - 1, w, 1, col, cx0, cy0, cx1, cy1);
    de_draw_rect_clip(x, y, 1, h, col, cx0, cy0, cx1, cy1);
    de_draw_rect_clip(x + w - 1, y, 1, h, col, cx0, cy0, cx1, cy1);
}

void de_draw_round_rect_clip(int x, int y, int w, int h, uint32_t fill, uint32_t border,
                             int cx0, int cy0, int cx1, int cy1) {
    if (w < 4 || h < 4) {
        de_draw_rect_clip(x, y, w, h, fill, cx0, cy0, cx1, cy1);
        return;
    }
    de_draw_rect_clip(x + 1, y + 1, w - 2, h - 2, fill, cx0, cy0, cx1, cy1);
    de_draw_rect_clip(x + 2, y, w - 4, 1, border, cx0, cy0, cx1, cy1);
    de_draw_rect_clip(x + 2, y + h - 1, w - 4, 1, border, cx0, cy0, cx1, cy1);
    de_draw_rect_clip(x, y + 2, 1, h - 4, border, cx0, cy0, cx1, cy1);
    de_draw_rect_clip(x + w - 1, y + 2, 1, h - 4, border, cx0, cy0, cx1, cy1);
    de_draw_rect_clip(x + 1, y + 1, 1, 1, border, cx0, cy0, cx1, cy1);
    de_draw_rect_clip(x + w - 2, y + 1, 1, 1, border, cx0, cy0, cx1, cy1);
    de_draw_rect_clip(x + 1, y + h - 2, 1, 1, border, cx0, cy0, cx1, cy1);
    de_draw_rect_clip(x + w - 2, y + h - 2, 1, 1, border, cx0, cy0, cx1, cy1);
}

void de_draw_box_radius_clip(int x, int y, int w, int h, int radius, uint32_t fill, uint32_t border,
                             int cx0, int cy0, int cx1, int cy1) {
    if (radius <= 0) {
        de_draw_rect_clip(x, y, w, h, fill, cx0, cy0, cx1, cy1);
        if (border != fill) de_draw_rect_outline_clip(x, y, w, h, border, cx0, cy0, cx1, cy1);
        return;
    }
    de_draw_round_rect_clip(x, y, w, h, fill, border, cx0, cy0, cx1, cy1);
}

void de_draw_shadow_clip(int x, int y, int w, int h, int cx0, int cy0, int cx1, int cy1) {
    if (!s_fb32 || w <= 0 || h <= 0) return;
    int rx0 = x + w; if (rx0 < cx0) rx0 = cx0;
    int rx1 = x + w + 5; if (rx1 > cx1) rx1 = cx1;
    int ry0 = y + 4; if (ry0 < cy0) ry0 = cy0;
    int ry1 = y + h + 5; if (ry1 > cy1) ry1 = cy1;
    for (int py = ry0; py < ry1; py++) {
        uint32_t *row = s_fb32 + (size_t)py * (size_t)s_fb_w;
        for (int px = rx0; px < rx1; px++) {
            row[px] = 0xFF000000u | ((row[px] & 0x00FEFEFEu) >> 1);
        }
    }
    int bx0 = x + 4; if (bx0 < cx0) bx0 = cx0;
    int bx1 = x + w; if (bx1 > cx1) bx1 = cx1;
    int by0 = y + h; if (by0 < cy0) by0 = cy0;
    int by1 = y + h + 5; if (by1 > cy1) by1 = cy1;
    for (int py = by0; py < by1; py++) {
        uint32_t *row = s_fb32 + (size_t)py * (size_t)s_fb_w;
        for (int px = bx0; px < bx1; px++) {
            row[px] = 0xFF000000u | ((row[px] & 0x00FEFEFEu) >> 1);
        }
    }
}

/* ============================================================================
 * Crisp UTF-8 Text Engine (ASCII + Built-in Cyrillic + Scale Support)
 * ============================================================================ */

static const uint8_t *resolve_utf8_glyph(const char *s, size_t max_len, size_t *out_bytes) {
    if (!s || max_len == 0u) { if (out_bytes) *out_bytes = 0u; return NULL; }
    uint8_t b0 = (uint8_t)s[0];
    if (b0 < 0x80u) {
        if (out_bytes) *out_bytes = 1u;
        const uint8_t *g = vga_font_get_cached_glyph(b0);
        return g ? g : vga_default_font_get_glyph(b0);
    }
    uint32_t cp = '?';
    size_t n = 1u;
    if ((b0 & 0xE0u) == 0xC0u && max_len >= 2u && (((uint8_t)s[1] & 0xC0u) == 0x80u)) {
        cp = ((uint32_t)(b0 & 0x1Fu) << 6) | (uint32_t)((uint8_t)s[1] & 0x3Fu);
        n = 2u;
    } else if ((b0 & 0xF0u) == 0xE0u && max_len >= 3u) {
        cp = ((uint32_t)(b0 & 0x0Fu) << 12) | ((uint32_t)((uint8_t)s[1] & 0x3Fu) << 6) |
             (uint32_t)((uint8_t)s[2] & 0x3Fu);
        n = 3u;
    } else if ((b0 & 0xF8u) == 0xF0u && max_len >= 4u) {
        n = 4u;
    }
    if (out_bytes) *out_bytes = n;

    if (cp >= 0x0410u && cp <= 0x042Fu) return s_cyr_8x16[cp - 0x0410u];
    if (cp >= 0x0430u && cp <= 0x044Fu) return s_cyr_8x16[32u + (cp - 0x0430u)];
    if (cp == 0x0401u) return s_cyr_8x16[64];
    if (cp == 0x0451u) return s_cyr_8x16[65];
    if (cp == 0x00ABu) return s_cyr_8x16[66];
    if (cp == 0x00BBu) return s_cyr_8x16[67];
    if (cp == 0x2014u || cp == 0x2013u) return s_cyr_8x16[68];
    if (cp == 0x2116u) return s_cyr_8x16[69];
    return vga_default_font_get_glyph('?');
}

static void draw_glyph_bmp_clip(int x, int y, const uint8_t *bmp, uint32_t col, int scale,
                                int cx0, int cy0, int cx1, int cy1) {
    if (!s_fb32 || !bmp || scale < 1) return;
    int gw = 8 * scale;
    int gh = 16 * scale;
    if (x + gw <= cx0 || x >= cx1 || y + gh <= cy0 || y >= cy1) return;

    for (int row = 0; row < 16; row++) {
        uint8_t bits = bmp[row];
        if (bits == 0u) continue;
        for (int sy = 0; sy < scale; sy++) {
            int py = y + row * scale + sy;
            if (py < cy0 || py >= cy1) continue;
            uint32_t *drow = s_fb32 + (size_t)py * (size_t)s_fb_w;
            for (int c = 0; c < 8; c++) {
                if (bits & (0x80u >> c)) {
                    for (int sx = 0; sx < scale; sx++) {
                        int px = x + c * scale + sx;
                        if (px >= cx0 && px < cx1) drow[px] = col;
                    }
                }
            }
        }
    }
}

void de_draw_vga_cell_clip(int x, int y, int scale, uint8_t vga_ch, uint32_t fg_col, uint32_t bg_col,
                           bool draw_bg, bool draw_cursor, uint32_t cur_col, bool cur_left_edge,
                           int cx0, int cy0, int cx1, int cy1) {
    if (!s_fb32 || scale < 1) return;

    size_t gw = 8u, gh = 16u, glen = 0u;
    const uint8_t *bmp = vga_font_get_cached_glyph_ex((uint32_t)vga_ch, &gw, &gh, &glen);
    if (!bmp) bmp = vga_default_font_get_glyph(vga_ch);
    if (gw == 0u) gw = 8u;
    if (gh == 0u) gh = 16u;

    int cw = (int)gw * scale;
    int ch = (int)gh * scale;
    if (x + cw <= cx0 || x >= cx1 || y + ch <= cy0 || y >= cy1) return;

    if (draw_bg) {
        de_draw_rect_clip(x, y, cw, ch, bg_col, cx0, cy0, cx1, cy1);
    }

    if (bmp && vga_ch != 0x00u && vga_ch != ' ' && vga_ch != 0x1Fu) {
        size_t row_bytes = (gw + 7u) / 8u;
        if (row_bytes == 0u) row_bytes = 1u;
        for (size_t r = 0u; r < gh; r++) {
            const uint8_t *row_ptr = bmp + r * row_bytes;
            for (int sy = 0; sy < scale; sy++) {
                int py = y + (int)r * scale + sy;
                if (py < cy0 || py >= cy1) continue;
                uint32_t *drow = s_fb32 + (size_t)py * (size_t)s_fb_w;
                for (size_t c = 0u; c < gw; c++) {
                    if (row_ptr[c >> 3] & (uint8_t)(0x80u >> (c & 7u))) {
                        for (int sx = 0; sx < scale; sx++) {
                            int px = x + (int)c * scale + sx;
                            if (px >= cx0 && px < cx1) drow[px] = fg_col;
                        }
                    }
                }
            }
        }
    }

    if (draw_cursor) {
        int cur_x = cur_left_edge ? x : (x + cw - scale);
        de_draw_rect_clip(cur_x, y, scale, ch, cur_col, cx0, cy0, cx1, cy1);
    }
}

void de_draw_text_clip(int x, int y, const char *str, uint32_t col, int scale,
                       int cx0, int cy0, int cx1, int cy1) {
    if (!str || scale < 1) return;
    int adv = 8 * scale;
    int cx = x;
    size_t len = strlen(str);
    size_t i = 0u;
    while (i < len) {
        if (str[i] == '\n') {
            cx = x;
            y += 16 * scale;
            i++;
            continue;
        }
        size_t nb = 0u;
        const uint8_t *bmp = resolve_utf8_glyph(&str[i], len - i, &nb);
        if (nb == 0u) { i++; continue; }
        draw_glyph_bmp_clip(cx, y, bmp, col, scale, cx0, cy0, cx1, cy1);
        cx += adv;
        i += nb;
        if (cx >= cx1) break;
    }
}

void de_draw_text_maxw_clip(int x, int y, int max_w, const char *str, uint32_t col, int scale,
                            int cx0, int cy0, int cx1, int cy1) {
    if (!str || max_w <= 0 || scale < 1) return;
    int adv = 8 * scale;
    int max_chars = max_w / adv;
    if (max_chars <= 0) return;

    /* Copy by UTF-8 characters cleanly so multi-byte Russian never breaks mid-codepoint */
    char tmp[256];
    int chars = 0;
    size_t len = strlen(str), out_b = 0u, i = 0u;
    size_t trunc_limit = (max_chars >= 4) ? (size_t)(max_chars - 2) : (size_t)max_chars;
    size_t mark_b = 0u;
    bool truncated = false;

    while (i < len && out_b + 6u < sizeof(tmp)) {
        uint8_t b0 = (uint8_t)str[i];
        size_t cl = 1u;
        if ((b0 & 0xE0u) == 0xC0u && i + 1u < len) cl = 2u;
        else if ((b0 & 0xF0u) == 0xE0u && i + 2u < len) cl = 3u;
        else if ((b0 & 0xF8u) == 0xF0u && i + 3u < len) cl = 4u;

        if (chars == (int)trunc_limit) mark_b = out_b;
        if (chars >= max_chars) {
            truncated = true;
            break;
        }
        memcpy(tmp + out_b, str + i, cl);
        out_b += cl;
        i += cl;
        chars++;
    }
    if (truncated && max_chars >= 4) {
        tmp[mark_b] = '.';
        tmp[mark_b + 1u] = '.';
        tmp[mark_b + 2u] = '\0';
    } else {
        tmp[out_b] = '\0';
    }
    de_draw_text_clip(x, y, tmp, col, scale, cx0, cy0, cx1, cy1);
}

static size_t utf8_next_cp_bytes(const char *s, size_t rem) {
    if (!s || rem == 0u) return 0u;
    uint8_t b0 = (uint8_t)s[0];
    size_t cl = 1u;
    if ((b0 & 0xE0u) == 0xC0u && rem >= 2u) cl = 2u;
    else if ((b0 & 0xF0u) == 0xE0u && rem >= 3u) cl = 3u;
    else if ((b0 & 0xF8u) == 0xF0u && rem >= 4u) cl = 4u;
    return cl;
}

static void draw_aligned_single_line_clip(int bx, int by, int bw, const char *s, int char_cnt,
                                          uint32_t col, uint32_t shadow_col, bool draw_shadow,
                                          uint8_t align, int cx0, int cy0, int cx1, int cy1) {
    int text_w = char_cnt * 8;
    int lx = bx;
    if (align == DE_ALIGN_CENTER) lx = bx + (bw - text_w) / 2;
    else if (align == DE_ALIGN_RIGHT) lx = bx + bw - text_w;
    if (lx < bx) lx = bx;
    if (draw_shadow) {
        de_draw_text_clip(lx + 1, by + 1, s, shadow_col, 1, cx0, cy0, cx1, cy1);
    }
    de_draw_text_clip(lx, by, s, col, 1, cx0, cy0, cx1, cy1);
}

void de_draw_text_aligned_wrapped_clip(int bx, int by, int bw, const char *str,
                                       uint32_t col, uint32_t shadow_col, bool draw_shadow,
                                       uint8_t align, int max_lines, int line_h,
                                       int cx0, int cy0, int cx1, int cy1) {
    if (!str || !str[0] || bw < 8 || max_lines < 1) return;
    int max_chars = bw / 8;
    if (max_chars < 1) max_chars = 1;
    if (line_h < 14) line_h = 16;

    size_t len = strlen(str);
    size_t i = 0u, last_sep_end_b = 0u, l1_end_b = 0u;
    int chars = 0, last_sep_chars = -1, l1_chars = 0;
    bool sep_was_space = false;

    while (i < len && chars < max_chars) {
        size_t cl = utf8_next_cp_bytes(str + i, len - i);
        char c0 = str[i];
        if (cl == 1u && (c0 == ' ' || c0 == '-' || c0 == '_' || c0 == '/')) {
            last_sep_end_b = i + 1u;
            sep_was_space = (c0 == ' ');
            last_sep_chars = sep_was_space ? chars : (chars + 1);
        }
        i += cl;
        chars++;
    }

    if (i >= len) {
        draw_aligned_single_line_clip(bx, by, bw, str, chars, col, shadow_col, draw_shadow,
                                      align, cx0, cy0, cx1, cy1);
        return;
    }

    if (max_lines == 1) {
        char buf[128];
        int keep = (max_chars >= 4) ? (max_chars - 2) : max_chars;
        size_t p = 0u;
        int k = 0;
        while (p < len && k < keep && p + 6u < sizeof(buf)) {
            p += utf8_next_cp_bytes(str + p, len - p);
            k++;
        }
        if (p + 4u >= sizeof(buf)) p = sizeof(buf) - 4u;
        memcpy(buf, str, p);
        int out_chars = k;
        if (max_chars >= 4) { buf[p++] = '.'; buf[p++] = '.'; out_chars += 2; }
        buf[p] = '\0';
        draw_aligned_single_line_clip(bx, by, bw, buf, out_chars, col, shadow_col, draw_shadow,
                                      align, cx0, cy0, cx1, cy1);
        return;
    }

    /* Two-line wrap: prefer clean word break when available */
    size_t next_start = i;
    if (last_sep_chars >= 2) {
        l1_end_b = sep_was_space ? (last_sep_end_b - 1u) : last_sep_end_b;
        l1_chars = last_sep_chars;
        next_start = last_sep_end_b;
        while (next_start < len && str[next_start] == ' ') next_start++;
    } else {
        l1_end_b = i;
        l1_chars = chars;
    }

    char line1[128];
    if (l1_end_b >= sizeof(line1)) l1_end_b = sizeof(line1) - 1u;
    memcpy(line1, str, l1_end_b);
    line1[l1_end_b] = '\0';
    draw_aligned_single_line_clip(bx, by, bw, line1, l1_chars, col, shadow_col, draw_shadow,
                                  align, cx0, cy0, cx1, cy1);

    if (next_start >= len) return;

    /* Format second line cleanly and center its final string */
    const char *s2 = str + next_start;
    size_t rem = strlen(s2);
    size_t p2 = 0u, mark_b = 0u;
    int c2 = 0, mark_c = 0;
    int trunc_limit = (max_chars >= 4) ? (max_chars - 2) : max_chars;
    while (p2 < rem && c2 < max_chars && p2 + 6u < 120u) {
        if (c2 == trunc_limit) { mark_b = p2; mark_c = c2; }
        p2 += utf8_next_cp_bytes(s2 + p2, rem - p2);
        c2++;
    }
    char line2[128];
    int out_c2 = c2;
    if (p2 < rem && max_chars >= 4) {
        memcpy(line2, s2, mark_b);
        line2[mark_b] = '.'; line2[mark_b + 1u] = '.'; line2[mark_b + 2u] = '\0';
        out_c2 = mark_c + 2;
    } else {
        memcpy(line2, s2, p2);
        line2[p2] = '\0';
    }
    draw_aligned_single_line_clip(bx, by + line_h, bw, line2, out_c2, col, shadow_col, draw_shadow,
                                  align, cx0, cy0, cx1, cy1);
}

void de_draw_win_btn_glyph_clip(int x, int y, int w, int h, uint8_t kind, bool maximized, uint32_t col,
                                int cx0, int cy0, int cx1, int cy1) {
    int cx = x + w / 2;
    int cy = y + h / 2;
    if (kind == 0) {
        /* Minimize bar */
        de_draw_rect_clip(cx - 5, cy + 2, 10, 1, col, cx0, cy0, cx1, cy1);
    } else if (kind == 1) {
        if (!maximized) {
            de_draw_rect_outline_clip(cx - 5, cy - 4, 10, 9, col, cx0, cy0, cx1, cy1);
            de_draw_rect_clip(cx - 5, cy - 3, 10, 1, col, cx0, cy0, cx1, cy1);
        } else {
            de_draw_rect_outline_clip(cx - 2, cy - 5, 7, 6, col, cx0, cy0, cx1, cy1);
            de_draw_rect_outline_clip(cx - 5, cy - 2, 7, 6, col, cx0, cy0, cx1, cy1);
        }
    } else {
        /* Crisp symmetric X */
        for (int d = -4; d <= 4; d++) {
            int px1 = cx + d, py1 = cy + d;
            int px2 = cx + d, py2 = cy - d;
            de_draw_rect_clip(px1, py1, 1, 1, col, cx0, cy0, cx1, cy1);
            de_draw_rect_clip(px2, py2, 1, 1, col, cx0, cy0, cx1, cy1);
        }
    }
}

/* ============================================================================
 * File-Driven Layout Geometry Single-Source-Of-Truth Helpers
 * ============================================================================ */

int de_eff_panel_h(void) {
    int h = (g_de.layout.tb_height > 0) ? g_de.layout.tb_height : g_de.cfg.panel_h;
    if (h < 28) h = 28;
    if (h > 64) h = 64;
    return h;
}

int de_eff_title_h(void) {
    int h = (g_de.layout.win_title_h > 0) ? g_de.layout.win_title_h : g_de.cfg.titlebar_h;
    if (h < 22) h = 22;
    if (h > 48) h = 48;
    return h;
}

int de_eff_border_px(void) {
    int b = (g_de.layout.win_border_px > 0) ? g_de.layout.win_border_px : g_de.cfg.border_px;
    if (b < 1) b = 1;
    if (b > 4) b = 4;
    return b;
}

int de_eff_desk_icon_sz(void) {
    int sz = (g_de.layout.desk_icon_sz > 0) ? g_de.layout.desk_icon_sz : g_de.cfg.icon_size;
    if (sz < 24) sz = 24;
    if (sz > 64) sz = 64;
    return sz;
}

void de_get_panel_rect(int *ox, int *oy, int *ow, int *oh) {
    int ph = de_eff_panel_h();
    int mx = g_de.layout.tb_floating ? g_de.layout.tb_margin_x : 0;
    int my = g_de.layout.tb_floating ? g_de.layout.tb_margin_y : 0;
    int pw = g_de.fb_w - mx * 2;
    if (pw < 320) { mx = 0; pw = g_de.fb_w; }
    int py = (g_de.layout.tb_edge == DE_EDGE_TOP) ? my : (g_de.fb_h - ph - my);
    if (ox) *ox = mx;
    if (oy) *oy = py;
    if (ow) *ow = pw;
    if (oh) *oh = ph;
}

void de_work_area(int *ox, int *oy, int *ow, int *oh) {
    int px = 0, py = 0, pw = 0, ph = 0;
    de_get_panel_rect(&px, &py, &pw, &ph);
    (void)px; (void)pw;
    int extra_y = g_de.layout.tb_floating ? (g_de.layout.tb_margin_y * 2) : 0;
    int band = ph + extra_y;
    if (g_de.layout.tb_edge == DE_EDGE_TOP) {
        if (ox) *ox = 0;
        if (oy) *oy = band;
        if (ow) *ow = g_de.fb_w;
        if (oh) *oh = (g_de.fb_h > band) ? (g_de.fb_h - band) : g_de.fb_h;
    } else {
        if (ox) *ox = 0;
        if (oy) *oy = 0;
        if (ow) *ow = g_de.fb_w;
        if (oh) *oh = (g_de.fb_h > band) ? (g_de.fb_h - band) : g_de.fb_h;
    }
}

void de_compute_win_chrome(int tx, int ty, int tw, int th, de_win_chrome_geo_t *out) {
    memset(out, 0, sizeof(*out));
    const char *ord = g_de.layout.win_btn_order;
    if (!ord || !ord[0]) ord = "min,max,close";

    uint8_t seq[3] = { 0, 1, 2 };
    int cnt = 0;
    const char *p = ord;
    while (*p && cnt < 3) {
        while (*p == ' ' || *p == ',') p++;
        if (!*p) break;
        if (strncmp(p, "min", 3) == 0) seq[cnt++] = 0;
        else if (strncmp(p, "max", 3) == 0) seq[cnt++] = 1;
        else if (strncmp(p, "close", 5) == 0) seq[cnt++] = 2;
        while (*p && *p != ',') p++;
    }
    if (cnt == 0) { seq[0] = 0; seq[1] = 1; seq[2] = 2; cnt = 3; }

    int bw = g_de.layout.win_btn_w > 0 ? g_de.layout.win_btn_w : 34;
    int bh = g_de.layout.win_btn_h > 0 ? g_de.layout.win_btn_h : 22;
    int gap = g_de.layout.win_btn_gap;
    if (g_de.layout.win_btn_style == DE_BTN_FLAT) {
        bh = th - 2;
        if (bh < 16) bh = 16;
    } else if (bh > th - 4) {
        bh = th - 4;
    }
    int by = ty + (th - bh) / 2;
    if (g_de.layout.win_btn_style == DE_BTN_FLAT) by = ty + 1;

    int pad_side = (g_de.layout.win_btn_style == DE_BTN_FLAT) ? 2 : 6;
    int group_w = cnt * bw + (cnt - 1) * gap;
    out->count = cnt;

    if (g_de.layout.win_btn_side == 1) {
        /* Left-aligned caption buttons */
        int cur = tx + pad_side;
        for (int i = 0; i < cnt; i++) {
            out->btns[i].kind = seq[i];
            out->btns[i].x = cur;
            out->btns[i].y = by;
            out->btns[i].w = bw;
            out->btns[i].h = bh;
            cur += bw + gap;
        }
        out->icon_x = tx + pad_side + group_w + 8;
        out->title_x0 = out->icon_x + 22;
        out->title_x1 = tx + tw - 8;
    } else {
        /* Right-aligned window caption buttons */
        int cur = tx + tw - pad_side - group_w;
        for (int i = 0; i < cnt; i++) {
            out->btns[i].kind = seq[i];
            out->btns[i].x = cur;
            out->btns[i].y = by;
            out->btns[i].w = bw;
            out->btns[i].h = bh;
            cur += bw + gap;
        }
        out->icon_x = tx + 8;
        out->title_x0 = tx + 28;
        out->title_x1 = tx + tw - pad_side - group_w - 8;
    }
    if (out->title_x1 < out->title_x0 + 16) out->title_x1 = out->title_x0 + 16;
}

/* ============================================================================
 * Unified Scaled .ICO Icon Compositor (Multi-Res Alpha Blending, No Procedural Art)
 * ============================================================================ */

static const char *default_icon_file_for_kind(uint8_t kind) {
    switch (kind) {
    case DE_ICON_FILES:    return "/system/icons/files.ico";
    case DE_ICON_TERM:     return "/system/icons/terminal.ico";
    case DE_ICON_SETTINGS: return "/system/icons/settings.ico";
    case DE_ICON_DIR:      return "/system/icons/folder.ico";
    case DE_ICON_GAME:     return "/system/icons/game.ico";
    case DE_ICON_DRV:      return "/system/icons/driver.ico";
    case DE_ICON_DOC:      return "/system/icons/doc.ico";
    case DE_ICON_MONITOR:  return "/system/icons/monitor.ico";
    case DE_ICON_EDITOR:   return "/system/icons/editor.ico";
    case DE_ICON_IMAGE:    return "/system/icons/image.ico";
    case DE_ICON_POWER:    return "/system/icons/power.ico";
    case DE_ICON_VIDEO:    return "/system/icons/video.ico";
    case DE_ICON_AUDIO:    return "/system/icons/audio.ico";
    case DE_ICON_CONFIG:   return "/system/icons/config.ico";
    case DE_ICON_SCRIPT:   return "/system/icons/script.ico";
    case DE_ICON_THEME:    return "/system/icons/theme.ico";
    case DE_ICON_LAYOUT:   return "/system/icons/layout.ico";
    default:               return "/system/icons/app.ico";
    }
}

static inline uint32_t alpha_blend_argb(uint32_t dst, uint32_t src) {
    uint32_t a = (src >> 24) & 0xFFu;
    if (a == 0u) return dst;
    if (a == 255u) return 0xFF000000u | (src & 0x00FFFFFFu);
    uint32_t ia = 255u - a;
    uint32_t r = ((((src >> 16) & 0xFFu) * a) + (((dst >> 16) & 0xFFu) * ia) + 127u) / 255u;
    uint32_t g = ((((src >>  8) & 0xFFu) * a) + (((dst >>  8) & 0xFFu) * ia) + 127u) / 255u;
    uint32_t b = ((( src        & 0xFFu) * a) + (( dst        & 0xFFu) * ia) + 127u) / 255u;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static void blit_icon_bmp_alpha_clip(const de_icon_bmp_t *bmp, int x, int y, int sz,
                                     int cx0, int cy0, int cx1, int cy1) {
    if (!bmp || !bmp->pixels || bmp->w <= 0 || bmp->h <= 0 || sz <= 0) return;
    int bw = bmp->w, bh = bmp->h;
    int dx0 = (x < cx0) ? (cx0 - x) : 0;
    int dy0 = (y < cy0) ? (cy0 - y) : 0;
    int dx1 = (x + sz > cx1) ? (cx1 - x) : sz;
    int dy1 = (y + sz > cy1) ? (cy1 - y) : sz;
    if (dx1 <= dx0 || dy1 <= dy0) return;

    if (bw == sz && bh == sz) {
        for (int dy = dy0; dy < dy1; dy++) {
            const uint32_t *srow = bmp->pixels + (size_t)dy * (size_t)bw;
            uint32_t *drow = s_fb32 + (size_t)(y + dy) * (size_t)s_fb_w + (size_t)x;
            for (int dx = dx0; dx < dx1; dx++) {
                drow[dx] = alpha_blend_argb(drow[dx], srow[dx]);
            }
        }
        return;
    }

    /* Smooth bilinear sampling across straight-alpha icon pixels */
    for (int dy = dy0; dy < dy1; dy++) {
        int gy_fp = (sz > 1) ? ((dy * (bh - 1) * 256) / (sz - 1)) : 0;
        int sy0 = gy_fp >> 8;
        int fy = gy_fp & 0xFF;
        int sy1 = (sy0 + 1 < bh) ? (sy0 + 1) : sy0;
        const uint32_t *r0 = bmp->pixels + (size_t)sy0 * (size_t)bw;
        const uint32_t *r1 = bmp->pixels + (size_t)sy1 * (size_t)bw;
        uint32_t *drow = s_fb32 + (size_t)(y + dy) * (size_t)s_fb_w + (size_t)x;
        for (int dx = dx0; dx < dx1; dx++) {
            int gx_fp = (sz > 1) ? ((dx * (bw - 1) * 256) / (sz - 1)) : 0;
            int sx0 = gx_fp >> 8;
            int fx = gx_fp & 0xFF;
            int sx1 = (sx0 + 1 < bw) ? (sx0 + 1) : sx0;

            uint32_t c00 = r0[sx0], c10 = r0[sx1], c01 = r1[sx0], c11 = r1[sx1];
            uint32_t w00 = (uint32_t)((256 - fx) * (256 - fy));
            uint32_t w10 = (uint32_t)(fx * (256 - fy));
            uint32_t w01 = (uint32_t)((256 - fx) * fy);
            uint32_t w11 = (uint32_t)(fx * fy);

            uint32_t a00 = (c00 >> 24) & 0xFFu, a10 = (c10 >> 24) & 0xFFu;
            uint32_t a01 = (c01 >> 24) & 0xFFu, a11 = (c11 >> 24) & 0xFFu;
            uint32_t sa = (a00 * w00 + a10 * w10 + a01 * w01 + a11 * w11 + 32768u) >> 16;
            if (sa == 0u) continue;

            uint32_t pr = (((c00 >> 16) & 0xFFu) * a00 * w00 + ((c10 >> 16) & 0xFFu) * a10 * w10 +
                           ((c01 >> 16) & 0xFFu) * a01 * w01 + ((c11 >> 16) & 0xFFu) * a11 * w11);
            uint32_t pg = (((c00 >>  8) & 0xFFu) * a00 * w00 + ((c10 >>  8) & 0xFFu) * a10 * w10 +
                           ((c01 >>  8) & 0xFFu) * a01 * w01 + ((c11 >>  8) & 0xFFu) * a11 * w11);
            uint32_t pb = (( c00        & 0xFFu) * a00 * w00 + ( c10        & 0xFFu) * a10 * w10 +
                           ( c01        & 0xFFu) * a01 * w01 + ( c11        & 0xFFu) * a11 * w11);
            uint32_t aw = (a00 * w00 + a10 * w10 + a01 * w01 + a11 * w11);
            uint32_t sr = (aw > 0u) ? ((pr + (aw >> 1)) / aw) : 0u;
            uint32_t sg = (aw > 0u) ? ((pg + (aw >> 1)) / aw) : 0u;
            uint32_t sb = (aw > 0u) ? ((pb + (aw >> 1)) / aw) : 0u;
            uint32_t blended = (sa << 24) | ((sr & 0xFFu) << 16) | ((sg & 0xFFu) << 8) | (sb & 0xFFu);
            drow[dx] = alpha_blend_argb(drow[dx], blended);
        }
    }
}

void de_draw_icon_sized_clip(int x, int y, int sz, uint8_t kind, const char *custom_path,
                               int cx0, int cy0, int cx1, int cy1) {
    if (!s_fb32 || sz <= 0) return;

    const de_icon_bmp_t *ico = NULL;
    if (custom_path && custom_path[0]) {
        ico = de_icon_get_sized_cached(custom_path, sz);
    }
    if (!ico || !ico->pixels) {
        ico = de_icon_get_sized_cached(default_icon_file_for_kind(kind), sz);
    }
    if (ico && ico->pixels && ico->w > 0 && ico->h > 0) {
        blit_icon_bmp_alpha_clip(ico, x, y, sz, cx0, cy0, cx1, cy1);
        return;
    }

    /* Emergency fallback if /system/icons/ was deleted from disk */
    de_draw_round_rect_clip(x + 1, y + 1, sz - 2, sz - 2, T_COL(btn_idle), T_COL(accent), cx0, cy0, cx1, cy1);
}

void de_draw_icon_target_clip(int x, int y, int sz, const char *target, bool is_dir,
                                uint8_t kind, const char *explicit_path,
                                int cx0, int cy0, int cx1, int cy1) {
    char ibuf[128];
    const char *p = (explicit_path && explicit_path[0]) ? explicit_path
                    : de_icon_path_for_target(target, is_dir, kind, ibuf, sizeof(ibuf));
    de_draw_icon_sized_clip(x, y, sz, kind, p, cx0, cy0, cx1, cy1);
}

void de_draw_icon32_clip(int x, int y, uint8_t kind, int cx0, int cy0, int cx1, int cy1) {
    de_draw_icon_sized_clip(x, y, 32, kind, NULL, cx0, cy0, cx1, cy1);
}

void de_draw_icon16_clip(int x, int y, uint8_t kind, int cx0, int cy0, int cx1, int cy1) {
    de_draw_icon_sized_clip(x, y, 16, kind, NULL, cx0, cy0, cx1, cy1);
}

/* ============================================================================
 * Software Arrow Cursor (1x / 2x / 3x Dynamic Scaling)
 * ============================================================================ */

static const char *const s_cursor_art[19] = {
    "#...........",
    "##..........",
    "#*#.........",
    "#**#........",
    "#***#.......",
    "#****#......",
    "#*****#.....",
    "#******#....",
    "#*******#...",
    "#********#..",
    "#*********#.",
    "#******#####",
    "#***#**#....",
    "#**#.#**#...",
    "#*#..#**#...",
    "##....#**#..",
    "#.....#**#..",
    ".......##...",
    "............"
};

static void cursor_patch_restore(void) {
    if (!s_cur_valid || !s_cur_patch || !s_fb32) return;
    for (int r = 0; r < s_cur_ph; r++) {
        memcpy(s_fb32 + (size_t)(s_cur_py + r) * (size_t)s_fb_w + (size_t)s_cur_px,
               s_cur_patch + (size_t)r * (size_t)s_cur_pw,
               (size_t)s_cur_pw * sizeof(uint32_t));
    }
    s_cur_valid = false;
}

static void cursor_patch_save_and_draw(int cx, int cy) {
    if (!s_cur_patch || !s_fb32) return;
    int sc = g_de.cfg.cursor_scale;
    if (sc < 1) sc = 1;
    if (sc > 3) sc = 3;
    int cw = 12 * sc, ch = 19 * sc;
    int px0 = cx < 0 ? 0 : cx;
    int py0 = cy < 0 ? 0 : cy;
    int px1 = cx + cw; if (px1 > s_fb_w) px1 = s_fb_w;
    int py1 = cy + ch; if (py1 > s_fb_h) py1 = s_fb_h;
    if (px1 <= px0 || py1 <= py0) { s_cur_valid = false; return; }

    s_cur_px = px0; s_cur_py = py0;
    s_cur_pw = px1 - px0; s_cur_ph = py1 - py0;
    for (int r = 0; r < s_cur_ph; r++) {
        memcpy(s_cur_patch + (size_t)r * (size_t)s_cur_pw,
               s_fb32 + (size_t)(s_cur_py + r) * (size_t)s_fb_w + (size_t)s_cur_px,
               (size_t)s_cur_pw * sizeof(uint32_t));
    }
    s_cur_valid = true;

    for (int r = 0; r < 19; r++) {
        for (int c = 0; c < 12; c++) {
            char ch_art = s_cursor_art[r][c];
            if (ch_art == '.') continue;
            uint32_t col = (ch_art == '#') ? 0xFF0A0E14u : 0xFFFFFFFFu;
            for (int sy = 0; sy < sc; sy++) {
                int dy = cy + r * sc + sy;
                if (dy < py0 || dy >= py1) continue;
                uint32_t *dst = s_fb32 + (size_t)dy * (size_t)s_fb_w;
                for (int sx = 0; sx < sc; sx++) {
                    int dx = cx + c * sc + sx;
                    if (dx >= px0 && dx < px1) dst[dx] = col;
                }
            }
        }
    }
}

void de_draw_cursor_bitmap_check(int cx, int cy) { (void)cx; (void)cy; }

/* ============================================================================
 * Desktop Shortcuts + Real /home/user/Desktop Sync & Window Frame Chrome
 * ============================================================================ */

static void draw_desktop_pins(int cx0, int cy0, int cx1, int cy1) {
    int wx = 0, wy = 0, ww = s_fb_w, wh = s_fb_h;
    de_work_area(&wx, &wy, &ww, &wh);
    (void)ww;

    int isz = de_eff_desk_icon_sz();
    int cell_w = (g_de.layout.desk_cell_w > isz + 24) ? g_de.layout.desk_cell_w : (isz + 60);
    int cell_h = (g_de.layout.desk_cell_h > isz + 44) ? g_de.layout.desk_cell_h : (isz + 58);
    int pad_x = (g_de.layout.desk_pad_x > 0) ? g_de.layout.desk_pad_x : 18;
    int pad_y = (g_de.layout.desk_pad_y > 0) ? g_de.layout.desk_pad_y : 18;
    int icon_y = (g_de.layout.desk_icon_y > 0) ? g_de.layout.desk_icon_y : 8;
    int lbl_y = icon_y + isz + 6;
    if (g_de.layout.desk_label_y > icon_y + isz) lbl_y = g_de.layout.desk_label_y;
    int max_lines = (g_de.layout.desk_label_lines == 1) ? 1 : 2;
    int rad = (g_de.layout.win_radius > 0) ? 1 : 0;

    int col = 0, row = 0;
    for (int i = 0; i < g_de.desk_pin_count; i++) {
        if (!g_de.desk_pins[i].used) continue;
        int ix = wx + pad_x + col * cell_w;
        int iy = wy + pad_y + row * cell_h;
        if (ix + cell_w > cx0 && ix < cx1 && iy + cell_h > cy0 && iy < cy1) {
            bool sel = (i == g_de.desk_sel_idx && g_de.de_top_focus && g_de.active_de_win == -1);
            if (sel) {
                de_draw_box_radius_clip(ix + 2, iy + 2, cell_w - 4, cell_h - 4, rad,
                                        T_COL(desktop_sel_bg), T_COL(desktop_sel_border),
                                        cx0, cy0, cx1, cy1);
            }
            int icon_x = ix + (cell_w - isz) / 2;
            de_draw_icon_target_clip(icon_x, iy + icon_y, isz,
                                     DE_S(g_de.desk_pins[i].cmd), false,
                                     g_de.desk_pins[i].icon_kind,
                                     DE_S(g_de.desk_pins[i].icon_path),
                                     cx0, cy0, cx1, cy1);
            de_draw_text_aligned_wrapped_clip(
                ix + 4, iy + lbl_y, cell_w - 8,
                DE_S(g_de.desk_pins[i].label),
                T_COL(desktop_text), T_COL(desktop_text_shadow), g_de.layout.desk_label_shadow,
                g_de.layout.desk_label_align, max_lines, 16,
                cx0, cy0, cx1, cy1);
        }
        row++;
        if (wy + pad_y + (row + 1) * cell_h > wy + wh - 4) { row = 0; col++; }
    }
}

static void draw_window_header_controls_clip(int tx, int ty, int tw, int th,
                                             bool focused, bool maximized,
                                             const char *icon_target, uint8_t icon_kind,
                                             const char *title,
                                             int cx0, int cy0, int cx1, int cy1) {
    de_draw_rect_clip(tx + 1, ty + 1, tw - 2, th,
                      focused ? T_COL(win_hdr_act) : T_COL(win_hdr_idle), cx0, cy0, cx1, cy1);
    de_draw_rect_clip(tx + 1, ty + th + 1, tw - 2, 1, T_COL(win_border), cx0, cy0, cx1, cy1);

    de_win_chrome_geo_t geo;
    de_compute_win_chrome(tx, ty, tw, th, &geo);

    if (icon_target && icon_target[0]) {
        de_draw_icon_target_clip(geo.icon_x, ty + (th - 16) / 2, 16,
                                 icon_target, false, icon_kind, NULL,
                                 cx0, cy0, cx1, cy1);
    } else {
        de_draw_icon16_clip(geo.icon_x, ty + (th - 16) / 2, icon_kind, cx0, cy0, cx1, cy1);
    }

    const char *tstr = (title && title[0]) ? title : "Application";
    int avail_w = geo.title_x1 - geo.title_x0;
    if (g_de.layout.win_title_align == DE_ALIGN_CENTER && avail_w > 32) {
        de_draw_text_aligned_wrapped_clip(geo.title_x0, ty + (th - 16) / 2, avail_w,
                                          tstr, T_COL(text), 0u, false,
                                          DE_ALIGN_CENTER, 1, 16, cx0, cy0, cx1, cy1);
    } else {
        de_draw_text_maxw_clip(geo.title_x0, ty + (th - 16) / 2, avail_w,
                               tstr, T_COL(text), 1, cx0, cy0, cx1, cy1);
    }

    int brad = (g_de.layout.win_btn_style == DE_BTN_PILL) ? 1 : 0;
    for (int i = 0; i < geo.count; i++) {
        const de_win_btn_t *b = &geo.btns[i];
        bool hovered = (g_de.virt_mx >= b->x && g_de.virt_mx < b->x + b->w &&
                        g_de.virt_my >= b->y && g_de.virt_my < b->y + b->h);
        uint32_t bg = (g_de.layout.win_btn_style == DE_BTN_FLAT)
                    ? (focused ? T_COL(win_hdr_act) : T_COL(win_hdr_idle))
                    : T_COL(btn_idle);
        uint32_t brd = bg;
        uint32_t fg = T_COL(text);
        if (b->kind == 2) {
            if (hovered) {
                bg = T_COL(btn_close_bg);
                brd = T_COL(btn_close_bg);
                fg = T_COL(btn_close_fg);
            } else if (g_de.layout.win_close_accent) {
                bg = 0xFF7B2B2Eu;
                brd = (g_de.layout.win_btn_style == DE_BTN_FLAT) ? bg : T_COL(red);
                fg = 0xFFFFFFFFu;
            }
        } else {
            if (hovered) {
                bg = T_COL(btn_hover);
                brd = (g_de.layout.win_btn_style == DE_BTN_FLAT) ? bg : T_COL(win_border);
            } else if (g_de.layout.win_btn_style == DE_BTN_PILL) {
                brd = T_COL(win_border);
            }
        }
        de_draw_box_radius_clip(b->x, b->y, b->w, b->h, brad, bg, brd, cx0, cy0, cx1, cy1);
        de_draw_win_btn_glyph_clip(b->x, b->y, b->w, b->h, b->kind, maximized, fg, cx0, cy0, cx1, cy1);
    }
}

static void draw_ext_wm_window(wm_window_t *w, bool focused, int cx0, int cy0, int cx1, int cy1) {
    if (!w || w->minimized || !de_ext_win_visible(w)) return;
    int th = de_eff_title_h();
    int bpx = de_eff_border_px();

    if (!w->fullscreen && w->decor_style == WM_DECOR_DEFAULT) {
        int tx = (int)w->x - bpx;
        int ty = (int)w->y - th - bpx;
        int tw = (int)w->w + bpx * 2;
        int fh = (int)w->h + th + bpx * 2;
        if (tx + tw <= cx0 || tx >= cx1 || ty + fh <= cy0 || ty >= cy1) return;

        if (g_de.layout.win_shadow) de_draw_shadow_clip(tx, ty, tw, fh, cx0, cy0, cx1, cy1);
        de_draw_box_radius_clip(tx, ty, tw, fh, g_de.layout.win_radius, T_COL(win_bg),
                                focused ? T_COL(win_active_border) : T_COL(win_border), cx0, cy0, cx1, cy1);
        draw_window_header_controls_clip(
            tx, ty, tw, th, focused, w->maximized,
            w->title ? w->title : "", de_classify_icon(w->title ? w->title : "", false),
            w->title ? w->title : "Application", cx0, cy0, cx1, cy1);
    }

    int bx0 = (int)w->x; if (bx0 < cx0) bx0 = cx0;
    int by0 = (int)w->y; if (by0 < cy0) by0 = cy0;
    int bx1 = (int)w->x + (int)w->w; if (bx1 > cx1) bx1 = cx1;
    int by1 = (int)w->y + (int)w->h; if (by1 > cy1) by1 = cy1;
    if (bx1 <= bx0 || by1 <= by0) return;

    if (w->surf_active && w->surf_xrgb && w->surf_w > 0u && w->surf_h > 0u) {
        int sw = (int)w->surf_w, sh = (int)w->surf_h;
        int cw = (int)w->w, ch = (int)w->h;
        if (sw == cw && sh == ch) {
            size_t span = (size_t)(bx1 - bx0);
            int ox = bx0 - (int)w->x;
            for (int py = by0; py < by1; py++) {
                memcpy(s_fb32 + (size_t)py * (size_t)s_fb_w + (size_t)bx0,
                       w->surf_xrgb + (size_t)(py - (int)w->y) * (size_t)sw + (size_t)ox,
                       span * sizeof(uint32_t));
            }
        } else {
            for (int py = by0; py < by1; py++) {
                int sy = ((py - (int)w->y) * sh) / ch;
                const uint32_t *srow = w->surf_xrgb + (size_t)sy * (size_t)sw;
                uint32_t *drow = s_fb32 + (size_t)py * (size_t)s_fb_w;
                for (int px = bx0; px < bx1; px++) {
                    int sx = ((px - (int)w->x) * sw) / cw;
                    drow[px] = srow[sx];
                }
            }
        }
    } else if (w->framebuf) {
        const uint32_t *pal = (w->has_custom_palette && w->palette_xrgb)
                            ? w->palette_xrgb : vga_gfx_get_palette_xrgb8888();
        for (int py = by0; py < by1; py++) {
            const uint8_t *srow = w->framebuf + (size_t)(py - (int)w->y) * (size_t)w->w;
            uint32_t *drow = s_fb32 + (size_t)py * (size_t)s_fb_w;
            for (int px = bx0; px < bx1; px++) {
                uint8_t idx = srow[px - (int)w->x];
                drow[px] = pal ? pal[idx] : 0xFF000000u;
            }
        }
    }
}

static uint8_t de_win_icon_kind(int widx) {
    switch (widx) {
    case DE_WIN_FILES:    return DE_ICON_FILES;
    case DE_WIN_TERM:     return DE_ICON_TERM;
    case DE_WIN_SETTINGS: return DE_ICON_SETTINGS;
    case DE_WIN_MON:      return DE_ICON_MONITOR;
    case DE_WIN_EDITOR:   return DE_ICON_EDITOR;
    case DE_WIN_VIEWER:   return DE_ICON_IMAGE;
    default:              return DE_ICON_APP;
    }
}

static void draw_de_win_chrome(int widx, bool focused, int cx0, int cy0, int cx1, int cy1) {
    const de_win_t *w = &g_de.wins[widx];
    if (!w->open || w->minimized) return;
    if (w->x + w->w <= cx0 || w->x >= cx1 || w->y + w->h <= cy0 || w->y >= cy1) return;

    int th = de_eff_title_h();
    int bpx = de_eff_border_px();

    if (!w->fullscreen) {
        if (g_de.layout.win_shadow) de_draw_shadow_clip(w->x, w->y, w->w, w->h, cx0, cy0, cx1, cy1);
        de_draw_box_radius_clip(w->x, w->y, w->w, w->h, g_de.layout.win_radius, T_COL(win_bg),
                                focused ? T_COL(win_active_border) : T_COL(win_border), cx0, cy0, cx1, cy1);
        for (int b = 1; b < bpx; b++) {
            de_draw_rect_outline_clip(w->x + b, w->y + b, w->w - b * 2, w->h - b * 2,
                                      focused ? T_COL(win_active_border) : T_COL(win_border), cx0, cy0, cx1, cy1);
        }
        draw_window_header_controls_clip(w->x, w->y, w->w, th, focused, w->maximized,
                                         NULL, de_win_icon_kind(widx), DE_S(w->title),
                                         cx0, cy0, cx1, cy1);
    }

    int ic0 = (cx0 > w->x + 1) ? cx0 : (w->x + 1);
    int ir0 = (cy0 > w->y + (w->fullscreen ? 0 : (th + 2))) ? cy0 : (w->y + (w->fullscreen ? 0 : (th + 2)));
    int ic1 = (cx1 < w->x + w->w - 1) ? cx1 : (w->x + w->w - 1);
    int ir1 = (cy1 < w->y + w->h - 1) ? cy1 : (w->y + w->h - 1);
    if (ic1 > ic0 && ir1 > ir0) {
        if (widx == DE_WIN_FILES)         de_fs_draw(w, focused, ic0, ir0, ic1, ir1);
        else if (widx == DE_WIN_TERM)     de_term_draw(w, focused, ic0, ir0, ic1, ir1);
        else if (widx == DE_WIN_SETTINGS) de_settings_draw(w, focused, ic0, ir0, ic1, ir1);
        else if (widx == DE_WIN_MON)      de_mon_draw(w, focused, ic0, ir0, ic1, ir1);
        else if (widx == DE_WIN_EDITOR)   de_editor_draw(w, focused, ic0, ir0, ic1, ir1);
        else if (widx == DE_WIN_VIEWER)   de_viewer_draw(w, focused, ic0, ir0, ic1, ir1);
    }

    if (!w->fullscreen && g_de.layout.win_resize_grip) {
        de_draw_rect_clip(w->x + w->w - 9, w->y + w->h - 4, 6, 2, T_COL(text_muted), cx0, cy0, cx1, cy1);
        de_draw_rect_clip(w->x + w->w - 4, w->y + w->h - 9, 2, 6, T_COL(text_muted), cx0, cy0, cx1, cy1);
    }
}

/* ============================================================================
 * Master Region Compositor + Dirty-Rect Presentation
 * ============================================================================ */

static void composite_region(int rx0, int ry0, int rx1, int ry1) {
    if (!s_fb32 || !s_wallpaper32 || rx1 <= rx0 || ry1 <= ry0) return;

    if (g_de.locked) {
        de_draw_lock_screen(rx0, ry0, rx1, ry1);
        return;
    }

    wm_window_t *fw_ext = wm_get_focused();
    bool ext_fs = (!g_de.de_top_focus && fw_ext && fw_ext->fullscreen &&
                   !fw_ext->minimized && de_ext_win_visible(fw_ext));
    bool de_fs = (g_de.de_top_focus && g_de.active_de_win >= 0 &&
                  g_de.wins[g_de.active_de_win].open &&
                  !g_de.wins[g_de.active_de_win].minimized &&
                  g_de.wins[g_de.active_de_win].fullscreen);

    if (ext_fs) {
        draw_ext_wm_window(fw_ext, true, rx0, ry0, rx1, ry1);
        return;
    }
    if (de_fs) {
        draw_de_win_chrome(g_de.active_de_win, true, rx0, ry0, rx1, ry1);
        return;
    }

    /* Copy clean wallpaper base across entire dirty region (handles top/bottom & floating bars) */
    size_t span = (size_t)(rx1 - rx0);
    for (int py = ry0; py < ry1; py++) {
        memcpy(s_fb32 + (size_t)py * (size_t)s_fb_w + (size_t)rx0,
               s_wallpaper32 + (size_t)py * (size_t)s_fb_w + (size_t)rx0,
               span * sizeof(uint32_t));
    }

    int wx = 0, wy = 0, ww = s_fb_w, wh = s_fb_h;
    de_work_area(&wx, &wy, &ww, &wh);
    (void)wx; (void)ww;
    int wy0 = (ry0 > wy) ? ry0 : wy;
    int wy1 = (ry1 < wy + wh) ? ry1 : (wy + wh);

    if (wy1 > wy0) {
        draw_desktop_pins(rx0, wy0, rx1, wy1);

        if (g_de.de_top_focus) {
            for (wm_window_t *ew = wm_head; ew; ew = ew->next) {
                draw_ext_wm_window(ew, false, rx0, wy0, rx1, wy1);
            }
            for (int zi = 0; zi < DE_WIN_COUNT; zi++) {
                int widx = g_de.z_order[zi];
                if (widx >= 0 && widx < DE_WIN_COUNT) {
                    draw_de_win_chrome(widx, (widx == g_de.active_de_win), rx0, wy0, rx1, wy1);
                }
            }
        } else {
            for (int zi = 0; zi < DE_WIN_COUNT; zi++) {
                int widx = g_de.z_order[zi];
                if (widx >= 0 && widx < DE_WIN_COUNT) {
                    draw_de_win_chrome(widx, false, rx0, wy0, rx1, wy1);
                }
            }
            for (wm_window_t *ew = wm_head; ew; ew = ew->next) {
                draw_ext_wm_window(ew, (ew == fw_ext), rx0, wy0, rx1, wy1);
            }
        }
        if (g_de.start_open || g_de.start_anim > 0.01f) {
            de_draw_start_menu(rx0, wy0, rx1, wy1);
        }
    }

    de_draw_panel(rx0, ry0, rx1, ry1);
    de_draw_flyouts_and_modals(rx0, ry0, rx1, s_fb_h);
    de_draw_context_menu(rx0, ry0, rx1, s_fb_h);

    /* File Drag-and-Drop Ghost Pill following cursor */
    if (g_de.drag_kind == 4 && g_de.drag_fs_path && g_de.drag_fs_path[0]) {
        int gx = g_de.virt_mx + 14, gy = g_de.virt_my + 14;
        de_draw_round_rect_clip(gx, gy, 150, 26, T_COL(btn_active), T_COL(accent_hi), rx0, ry0, rx1, s_fb_h);
        de_draw_text_maxw_clip(gx + 8, gy + 5, 134, de_basename(g_de.drag_fs_path), T_COL(text), 1, rx0, ry0, rx1, s_fb_h);
    }
}

bool de_gfx_try_fast_fullscreen_present(int cursor_x, int cursor_y, bool hide_cursor) {
    if (g_de.locked || g_de.de_top_focus || g_de.start_open || g_de.ctx.open ||
        g_de.modal_kind != DE_MODAL_NONE || g_de.notif_open || g_de.quick_open || g_de.clock_flyout_open) {
        return false;
    }
    wm_window_t *fw = wm_get_focused();
    if (!fw || !fw->fullscreen || fw->minimized || !de_ext_win_visible(fw)) return false;
    if (!fw->surf_active || !fw->surf_xrgb ||
        (int)fw->surf_w != s_fb_w || (int)fw->surf_h != s_fb_h) {
        return false;
    }
    if (!fw->surf_dirty_only || s_dirty_all) return false;

    int dx0 = fw->surf_dirty_x0;
    int dy0 = fw->surf_dirty_y0;
    int dx1 = fw->surf_dirty_x1;
    int dy1 = fw->surf_dirty_y1;
    fw->surf_dirty_only = false;
    fw->client8_dirty = false;
    if (dx0 < 0) dx0 = 0;
    if (dy0 < 0) dy0 = 0;
    if (dx1 > s_fb_w) dx1 = s_fb_w;
    if (dy1 > s_fb_h) dy1 = s_fb_h;
    if (dx1 <= dx0 || dy1 <= dy0) return true;

    if (hide_cursor) {
        vga_gfx_blit_xrgb8888_rect(fw->surf_xrgb, s_fb_w, s_fb_h, s_fb_w, false,
                                   dx0, dy0, dx1 - dx0, dy1 - dy0);
        return true;
    }
    cursor_patch_restore();
    for (int py = dy0; py < dy1; py++) {
        memcpy(s_fb32 + (size_t)py * (size_t)s_fb_w + (size_t)dx0,
               fw->surf_xrgb + (size_t)py * (size_t)s_fb_w + (size_t)dx0,
               (size_t)(dx1 - dx0) * sizeof(uint32_t));
    }
    de_gfx_invalidate_rect(dx0, dy0, dx1 - dx0, dy1 - dy0);
    de_gfx_render(cursor_x, cursor_y, false, true);
    return true;
}

void de_gfx_render(int cursor_x, int cursor_y, bool hide_cursor, bool blit_hw) {
    if (!s_fb32 || !s_wallpaper32 || s_fb_w <= 0 || s_fb_h <= 0) return;

    if (wm_surface_dirty) {
        wm_surface_dirty = false;
        de_gfx_invalidate_all();
    } else if (!s_dirty_all) {
        int th = de_eff_title_h();
        for (wm_window_t *w = wm_head; w; w = w->next) {
            if (!w->minimized && (w->client8_dirty || w->surf_dirty_only || w->dirty)) {
                de_gfx_invalidate_rect((int)w->x - 2, (int)w->y - th - 2,
                                       (int)w->w + 8, (int)w->h + th + 8);
            }
        }
    }

    bool cursor_moved = (cursor_x != s_last_cur_x || cursor_y != s_last_cur_y ||
                         hide_cursor != s_last_cur_hidden ||
                         g_de.cfg.cursor_scale != s_last_cur_scale);
    if (!s_dirty_all && s_dirty_cnt == 0 && !cursor_moved) {
        return;
    }

    uint64_t t0_ns = timer_nanos();

    int ox0 = s_cur_px, oy0 = s_cur_py, ox1 = s_cur_px + s_cur_pw, oy1 = s_cur_py + s_cur_ph;
    bool had_old = s_cur_valid;
    cursor_patch_restore();

    de_rect_t rects[MAX_DIRTY_RECTS];
    int rcnt = 0;
    if (s_dirty_all) {
        rects[0] = (de_rect_t){ 0, 0, s_fb_w, s_fb_h };
        rcnt = 1;
        composite_region(0, 0, s_fb_w, s_fb_h);
    } else {
        for (int i = 0; i < s_dirty_cnt; i++) {
            if (s_dirties[i].x1 > s_dirties[i].x0 && s_dirties[i].y1 > s_dirties[i].y0) {
                rects[rcnt++] = s_dirties[i];
                composite_region(s_dirties[i].x0, s_dirties[i].y0, s_dirties[i].x1, s_dirties[i].y1);
            }
        }
    }

    s_dirty_all = false;
    s_dirty_cnt = 0;
    for (wm_window_t *w = wm_head; w; w = w->next) {
        w->surf_dirty_only = false;
        w->client8_dirty = false;
        w->dirty = false;
    }

    int nx0 = 0, ny0 = 0, nx1 = 0, ny1 = 0;
    if (!hide_cursor) {
        cursor_patch_save_and_draw(cursor_x, cursor_y);
        if (s_cur_valid) {
            nx0 = s_cur_px; ny0 = s_cur_py;
            nx1 = nx0 + s_cur_pw; ny1 = ny0 + s_cur_ph;
        }
    }
    s_last_cur_x = cursor_x;
    s_last_cur_y = cursor_y;
    s_last_cur_scale = g_de.cfg.cursor_scale;
    s_last_cur_hidden = hide_cursor;

    if (!blit_hw) return;

    for (int i = 0; i < rcnt; i++) {
        vga_gfx_blit_xrgb8888_rect(s_fb32, s_fb_w, s_fb_h, s_fb_w, false,
                                   rects[i].x0, rects[i].y0,
                                   rects[i].x1 - rects[i].x0, rects[i].y1 - rects[i].y0);
    }
    if (had_old) {
        bool covered = false;
        for (int i = 0; i < rcnt; i++) {
            if (ox0 >= rects[i].x0 && oy0 >= rects[i].y0 && ox1 <= rects[i].x1 && oy1 <= rects[i].y1) {
                covered = true; break;
            }
        }
        if (!covered) {
            vga_gfx_blit_xrgb8888_rect(s_fb32, s_fb_w, s_fb_h, s_fb_w, false,
                                       ox0, oy0, ox1 - ox0, oy1 - oy0);
        }
    }
    if (nx1 > nx0 && ny1 > ny0) {
        bool covered = false;
        for (int i = 0; i < rcnt; i++) {
            if (nx0 >= rects[i].x0 && ny0 >= rects[i].y0 && nx1 <= rects[i].x1 && ny1 <= rects[i].y1) {
                covered = true; break;
            }
        }
        if (!covered) {
            vga_gfx_blit_xrgb8888_rect(s_fb32, s_fb_w, s_fb_h, s_fb_w, false,
                                       nx0, ny0, nx1 - nx0, ny1 - ny0);
        }
    }

    uint64_t dt_ns = timer_nanos() - t0_ns;
    g_de.last_render_us = (uint32_t)(dt_ns / 1000ULL);
}
