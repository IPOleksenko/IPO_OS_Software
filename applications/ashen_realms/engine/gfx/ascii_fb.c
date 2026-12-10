#include "ascii_fb.h"
#include "font_cp437.h"
#include "../pal/pal.h"
#include "../util/types.h"

#include <stdlib.h>
#include <string.h>

static uint32_t utf8_next(const char **p) {
    const uint8_t *s = (const uint8_t *)(*p);
    uint8_t c = s[0];
    if (c == 0u) return 0u;
    if (c < 0x80u) {
        *p += 1;
        return (uint32_t)c;
    }
    if ((c & 0xE0u) == 0xC0u && (s[1] & 0xC0u) == 0x80u) {
        *p += 2;
        return ((uint32_t)(c & 0x1Fu) << 6) | (uint32_t)(s[1] & 0x3Fu);
    }
    if ((c & 0xF0u) == 0xE0u && (s[1] & 0xC0u) == 0x80u && (s[2] & 0xC0u) == 0x80u) {
        *p += 3;
        return ((uint32_t)(c & 0x0Fu) << 12) | ((uint32_t)(s[1] & 0x3Fu) << 6) | (uint32_t)(s[2] & 0x3Fu);
    }
    if ((c & 0xF8u) == 0xF0u && (s[1] & 0xC0u) == 0x80u && (s[2] & 0xC0u) == 0x80u && (s[3] & 0xC0u) == 0x80u) {
        *p += 4;
        return ((uint32_t)(c & 0x07u) << 18) | ((uint32_t)(s[1] & 0x3Fu) << 12) |
               ((uint32_t)(s[2] & 0x3Fu) << 6) | (uint32_t)(s[3] & 0x3Fu);
    }
    *p += 1;
    return '?';
}

/* Fallback CP437 box/block glyph synthesis so UI frames work cleanly without external files */
static bool synth_box_glyph(uint32_t cp, uint8_t out[16]) {
    switch (cp) {
        case 0x2500u: /* ─ */
            memset(out, 0, 16); out[7] = 0xFF; out[8] = 0xFF; return true;
        case 0x2550u: /* ═ */
            memset(out, 0, 16); out[6] = 0xFF; out[9] = 0xFF; return true;
        case 0x2502u: /* │ */
            memset(out, 0x18, 16); return true;
        case 0x2551u: /* ║ */
            memset(out, 0x36, 16); return true;
        case 0x250Cu: /* ┌ */
            memset(out, 0, 16); out[7] = 0x1F; out[8] = 0x1F;
            for (int r = 9; r < 16; r++) out[r] = 0x18;
            return true;
        case 0x2554u: /* ╔ */
            memset(out, 0, 16); out[6] = 0x3F; out[7] = 0x30; out[8] = 0x36; out[9] = 0x37;
            for (int r = 10; r < 16; r++) out[r] = 0x36;
            return true;
        case 0x2510u: /* ┐ */
            memset(out, 0, 16); out[7] = 0xF8; out[8] = 0xF8;
            for (int r = 9; r < 16; r++) out[r] = 0x18;
            return true;
        case 0x2557u: /* ╗ */
            memset(out, 0, 16); out[6] = 0xFC; out[7] = 0x0C; out[8] = 0x6C; out[9] = 0xEC;
            for (int r = 10; r < 16; r++) out[r] = 0x36;
            return true;
        case 0x2514u: /* └ */
            memset(out, 0, 16);
            for (int r = 0; r < 7; r++) out[r] = 0x18;
            out[7] = 0x1F; out[8] = 0x1F;
            return true;
        case 0x255Au: /* ╚ */
            memset(out, 0, 16);
            for (int r = 0; r < 6; r++) out[r] = 0x36;
            out[6] = 0x37; out[7] = 0x30; out[8] = 0x30; out[9] = 0x3F;
            return true;
        case 0x2518u: /* ┘ */
            memset(out, 0, 16);
            for (int r = 0; r < 7; r++) out[r] = 0x18;
            out[7] = 0xF8; out[8] = 0xF8;
            return true;
        case 0x255Du: /* ╝ */
            memset(out, 0, 16);
            for (int r = 0; r < 6; r++) out[r] = 0x36;
            out[6] = 0xEC; out[7] = 0x0C; out[8] = 0x0C; out[9] = 0xFC;
            return true;
        case 0x2588u: /* █ */
            memset(out, 0xFF, 16); return true;
        case 0x2593u: /* ▓ */
            for (int r = 0; r < 16; r++) out[r] = (r & 1) ? 0xEEu : 0xBBu;
            return true;
        case 0x2592u: /* ▒ */
            for (int r = 0; r < 16; r++) out[r] = (r & 1) ? 0xAAu : 0x55u;
            return true;
        case 0x2591u: /* ░ */
            for (int r = 0; r < 16; r++) out[r] = (r & 2) ? ((r & 1) ? 0x88u : 0x00u) : ((r & 1) ? 0x22u : 0x00u);
            return true;
        default:
            return false;
    }
}

static const uint8_t *find_glyph_bitmap(const ascii_fb_t *fb, uint32_t cp, uint8_t scratch[16]) {
    if (cp < 128u && fb->ascii_lut_ok[cp]) {
        return fb->ascii_lut[cp];
    }
    if (fb->font_glyphs && fb->font_count > 0u) {
        size_t lo = 0u, hi = fb->font_count;
        while (lo < hi) {
            size_t mid = lo + (hi - lo) / 2u;
            uint32_t mcp = fb->font_glyphs[mid].codepoint;
            if (mcp == cp) return fb->font_glyphs[mid].rows;
            if (mcp < cp) lo = mid + 1u;
            else hi = mid;
        }
    }
    if (cp >= 32u && cp <= 126u) {
        return g_ashen_fallback_ascii_8x16[cp - 32u];
    }
    if (synth_box_glyph(cp, scratch)) {
        return scratch;
    }
    return g_ashen_fallback_ascii_8x16['?' - 32u];
}

bool ascii_fb_init(ascii_fb_t *fb, int px_w, int px_h) {
    if (!fb) return false;
    memset(fb, 0, sizeof(*fb));
    return ascii_fb_resize(fb, px_w, px_h);
}

void ascii_fb_free(ascii_fb_t *fb) {
    if (!fb) return;
    free(fb->cells);
    free(fb->prev_cells);
    free(fb->pixels);
    free(fb->font_glyphs);
    memset(fb, 0, sizeof(*fb));
}

bool ascii_fb_resize(ascii_fb_t *fb, int px_w, int px_h) {
    if (!fb || px_w < 320 || px_h < 200) return false;
    if (fb->px_w == px_w && fb->px_h == px_h && fb->cells && fb->pixels) return true;

    int cols = px_w / ASHEN_CELL_W;
    int rows = px_h / ASHEN_CELL_H;
    if (cols < 40) cols = 40;
    if (rows < 12) rows = 12;

    size_t ncells = (size_t)cols * (size_t)rows;
    size_t npix   = (size_t)px_w * (size_t)px_h;

    ascii_cell_t *nc = (ascii_cell_t *)calloc(ncells, sizeof(ascii_cell_t));
    ascii_cell_t *np = (ascii_cell_t *)malloc(ncells * sizeof(ascii_cell_t));
    uint32_t *pix    = (uint32_t *)calloc(npix, sizeof(uint32_t));
    if (!nc || !np || !pix) {
        free(nc); free(np); free(pix);
        return false;
    }
    memset(np, 0xFF, ncells * sizeof(ascii_cell_t));

    free(fb->cells);
    free(fb->prev_cells);
    free(fb->pixels);

    fb->cells = nc;
    fb->prev_cells = np;
    fb->pixels = pix;
    fb->cols = cols;
    fb->rows = rows;
    fb->px_w = px_w;
    fb->px_h = px_h;
    fb->origin_x = (px_w - cols * ASHEN_CELL_W) / 2;
    fb->origin_y = (px_h - rows * ASHEN_CELL_H) / 2;
    fb->full_redraw = true;
    fb->first_present_done = false;
    fb->dirty_px_x = 0; fb->dirty_px_y = 0;
    fb->dirty_px_w = px_w; fb->dirty_px_h = px_h;
    return true;
}

static int cmp_ifnt_glyph(const void *a, const void *b) {
    const ifnt_glyph_t *ga = (const ifnt_glyph_t *)a;
    const ifnt_glyph_t *gb = (const ifnt_glyph_t *)b;
    if (ga->codepoint < gb->codepoint) return -1;
    if (ga->codepoint > gb->codepoint) return 1;
    return 0;
}

bool ascii_fb_load_ifnt(ascii_fb_t *fb, const char *path) {
    if (!fb || !path) return false;
    uint8_t *raw = NULL;
    size_t raw_len = 0u;
    if (!pal_fs_read_all(path, &raw, &raw_len)) return false;
    if (raw_len < 8u || memcmp(raw, "IFNT", 4) != 0) {
        free(raw);
        return false;
    }
    uint32_t count = ashen_rd_u32(raw + 4);
    size_t expect = 8u + (size_t)count * 20u;
    if (count == 0u || raw_len < expect) {
        free(raw);
        return false;
    }

    ifnt_glyph_t *table = (ifnt_glyph_t *)malloc((size_t)count * sizeof(ifnt_glyph_t));
    if (!table) {
        free(raw);
        return false;
    }

    memset(fb->ascii_lut_ok, 0, sizeof(fb->ascii_lut_ok));
    for (uint32_t i = 0u; i < count; i++) {
        const uint8_t *rec = raw + 8u + (size_t)i * 20u;
        uint32_t cp = ashen_rd_u32(rec);
        table[i].codepoint = cp;
        memcpy(table[i].rows, rec + 4u, 16u);
        if (cp < 128u) {
            memcpy(fb->ascii_lut[cp], rec + 4u, 16u);
            fb->ascii_lut_ok[cp] = true;
        }
    }
    qsort(table, count, sizeof(ifnt_glyph_t), cmp_ifnt_glyph);
    free(raw);
    free(fb->font_glyphs);
    fb->font_glyphs = table;
    fb->font_count = count;
    fb->full_redraw = true;
    return true;
}

void ascii_fb_clear(ascii_fb_t *fb, uint32_t glyph, uint32_t fg, uint32_t bg) {
    if (!fb || !fb->cells) return;
    size_t n = (size_t)fb->cols * (size_t)fb->rows;
    for (size_t i = 0u; i < n; i++) {
        fb->cells[i].glyph = glyph;
        fb->cells[i].fg = fg;
        fb->cells[i].bg = bg;
        fb->cells[i].flags = 0u;
    }
}

void ascii_fb_put(ascii_fb_t *fb, int cx, int cy, uint32_t glyph, uint32_t fg, uint32_t bg, uint8_t flags) {
    if (!fb || !fb->cells) return;
    if (cx < 0 || cy < 0 || cx >= fb->cols || cy >= fb->rows) return;
    ascii_cell_t *c = &fb->cells[(size_t)cy * (size_t)fb->cols + (size_t)cx];
    c->glyph = glyph;
    c->fg = fg;
    c->bg = bg;
    c->flags = flags;
}

void ascii_fb_fill_rect(ascii_fb_t *fb, int x, int y, int w, int h, uint32_t glyph, uint32_t fg, uint32_t bg) {
    if (!fb || w <= 0 || h <= 0) return;
    int x0 = ASHEN_MAX(0, x), y0 = ASHEN_MAX(0, y);
    int x1 = ASHEN_MIN(fb->cols, x + w), y1 = ASHEN_MIN(fb->rows, y + h);
    for (int py = y0; py < y1; py++) {
        for (int px = x0; px < x1; px++) {
            ascii_fb_put(fb, px, py, glyph, fg, bg, 0u);
        }
    }
}

void ascii_fb_draw_box(ascii_fb_t *fb, int x, int y, int w, int h, uint32_t fg, uint32_t bg, bool double_line, const char *title_utf8) {
    if (!fb || w < 2 || h < 2) return;
    uint32_t tl = double_line ? '+' : '+';
    uint32_t tr = double_line ? '+' : '+';
    uint32_t bl = double_line ? '+' : '+';
    uint32_t br = double_line ? '+' : '+';
    uint32_t hz = double_line ? '=' : '-';
    uint32_t vt = double_line ? '|' : '|';

    /* Pure ASCII box corners & edges (with optional IFNT support preserved) */
    ascii_fb_fill_rect(fb, x, y, w, h, ' ', fg, bg);
    ascii_fb_put(fb, x, y, tl, fg, bg, 1u);
    ascii_fb_put(fb, x + w - 1, y, tr, fg, bg, 1u);
    ascii_fb_put(fb, x, y + h - 1, bl, fg, bg, 1u);
    ascii_fb_put(fb, x + w - 1, y + h - 1, br, fg, bg, 1u);
    for (int cx = x + 1; cx < x + w - 1; cx++) {
        ascii_fb_put(fb, cx, y, hz, fg, bg, 0u);
        ascii_fb_put(fb, cx, y + h - 1, hz, fg, bg, 0u);
    }
    for (int cy = y + 1; cy < y + h - 1; cy++) {
        ascii_fb_put(fb, x, cy, vt, fg, bg, 0u);
        ascii_fb_put(fb, x + w - 1, cy, vt, fg, bg, 0u);
    }
    if (title_utf8 && *title_utf8 && w > 4) {
        ascii_fb_put(fb, x + 2, y, '[', fg, bg, 1u);
        int endx = ascii_fb_draw_text(fb, x + 3, y, w - 5, title_utf8, fg, bg, 1u);
        if (endx < x + w - 1) ascii_fb_put(fb, endx, y, ']', fg, bg, 1u);
    }
}

int ascii_fb_draw_text(ascii_fb_t *fb, int x, int y, int max_w, const char *utf8, uint32_t fg, uint32_t bg, uint8_t flags) {
    if (!fb || !utf8 || y < 0 || y >= fb->rows) return x;
    int limit = (max_w > 0) ? ASHEN_MIN(fb->cols, x + max_w) : fb->cols;
    int cx = x;
    const char *p = utf8;
    while (*p && cx < limit) {
        uint32_t cp = utf8_next(&p);
        if (cp == '\n') break;
        if (cp == '\t') cp = ' ';
        if (cx >= 0) ascii_fb_put(fb, cx, y, cp, fg, bg, flags);
        cx++;
    }
    return cx;
}

void ascii_fb_draw_bar(ascii_fb_t *fb, int x, int y, int w, int cur, int max, uint32_t fill_fg, uint32_t empty_fg, uint32_t bg) {
    if (!fb || w <= 2) return;
    if (max <= 0) max = 1;
    if (cur < 0) cur = 0;
    if (cur > max) cur = max;
    int inner = w - 2;
    int filled = (int)(((int64_t)cur * (int64_t)inner) / (int64_t)max);
    ascii_fb_put(fb, x, y, '[', ASHEN_RGB(160, 155, 145), bg, 0u);
    for (int i = 0; i < inner; i++) {
        if (i < filled) ascii_fb_put(fb, x + 1 + i, y, '#', fill_fg, bg, 1u);
        else            ascii_fb_put(fb, x + 1 + i, y, '-', empty_fg, bg, 0u);
    }
    ascii_fb_put(fb, x + w - 1, y, ']', ASHEN_RGB(160, 155, 145), bg, 0u);
}

void ascii_fb_rasterize(ascii_fb_t *fb) {
    if (!fb || !fb->cells || !fb->prev_cells || !fb->pixels) return;
    int cols = fb->cols;
    int rows = fb->rows;
    int stride = fb->px_w;
    bool force = fb->full_redraw || !fb->first_present_done;
    uint8_t scratch[16];
    int min_cx = cols, min_cy = rows, max_cx = -1, max_cy = -1;

    for (int cy = 0; cy < rows; cy++) {
        size_t row_off = (size_t)cy * (size_t)cols;
        int py0 = fb->origin_y + cy * ASHEN_CELL_H;
        for (int cx = 0; cx < cols; cx++) {
            size_t idx = row_off + (size_t)cx;
            ascii_cell_t c = fb->cells[idx];
            if (!force &&
                c.glyph == fb->prev_cells[idx].glyph &&
                c.fg    == fb->prev_cells[idx].fg &&
                c.bg    == fb->prev_cells[idx].bg &&
                c.flags == fb->prev_cells[idx].flags) {
                continue;
            }
            fb->prev_cells[idx] = c;
            if (cx < min_cx) min_cx = cx;
            if (cx > max_cx) max_cx = cx;
            if (cy < min_cy) min_cy = cy;
            if (cy > max_cy) max_cy = cy;

            uint32_t fg = c.fg;
            uint32_t bg = c.bg;
            if (c.flags & 1u) {
                uint32_t r = ASHEN_MIN(255u, ASHEN_R(fg) + 28u);
                uint32_t g = ASHEN_MIN(255u, ASHEN_G(fg) + 28u);
                uint32_t b = ASHEN_MIN(255u, ASHEN_B(fg) + 28u);
                fg = ASHEN_RGB(r, g, b);
            }
            const uint32_t pair[2] = { bg, fg };
            const uint8_t *bmp = find_glyph_bitmap(fb, c.glyph, scratch);
            int px0 = fb->origin_x + cx * ASHEN_CELL_W;

            uint32_t *dst = fb->pixels + (size_t)py0 * (size_t)stride + (size_t)px0;
            uint8_t ul = (c.flags & 2u) ? 0xFFu : 0u;
            for (int r = 0; r < ASHEN_CELL_H; r++) {
                uint8_t bits = bmp[r];
                if (r == 14) bits |= ul;
                dst[0] = pair[(bits >> 7) & 1u];
                dst[1] = pair[(bits >> 6) & 1u];
                dst[2] = pair[(bits >> 5) & 1u];
                dst[3] = pair[(bits >> 4) & 1u];
                dst[4] = pair[(bits >> 3) & 1u];
                dst[5] = pair[(bits >> 2) & 1u];
                dst[6] = pair[(bits >> 1) & 1u];
                dst[7] = pair[bits & 1u];
                dst += stride;
            }
        }
    }
    if (force) {
        fb->dirty_px_x = 0;
        fb->dirty_px_y = 0;
        fb->dirty_px_w = fb->px_w;
        fb->dirty_px_h = fb->px_h;
    } else if (max_cx >= min_cx && max_cy >= min_cy) {
        fb->dirty_px_x = fb->origin_x + min_cx * ASHEN_CELL_W;
        fb->dirty_px_y = fb->origin_y + min_cy * ASHEN_CELL_H;
        fb->dirty_px_w = (max_cx - min_cx + 1) * ASHEN_CELL_W;
        fb->dirty_px_h = (max_cy - min_cy + 1) * ASHEN_CELL_H;
    } else {
        fb->dirty_px_x = 0;
        fb->dirty_px_y = 0;
        fb->dirty_px_w = 0;
        fb->dirty_px_h = 0;
    }
    fb->full_redraw = false;
    fb->first_present_done = true;
}

uint32_t ascii_rgb_lerp(uint32_t a, uint32_t b, float t) {
    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;
    int dr = (int)ASHEN_R(b) - (int)ASHEN_R(a);
    int dg = (int)ASHEN_G(b) - (int)ASHEN_G(a);
    int db = (int)ASHEN_B(b) - (int)ASHEN_B(a);
    uint32_t r = (uint32_t)((int)ASHEN_R(a) + (int)((float)dr * t));
    uint32_t g = (uint32_t)((int)ASHEN_G(a) + (int)((float)dg * t));
    uint32_t bl = (uint32_t)((int)ASHEN_B(a) + (int)((float)db * t));
    return ASHEN_RGB(r, g, bl);
}

uint32_t ascii_rgb_scale(uint32_t c, float mul) {
    if (mul <= 0.0f) return 0u;
    int r = (int)((float)ASHEN_R(c) * mul);
    int g = (int)((float)ASHEN_G(c) * mul);
    int b = (int)((float)ASHEN_B(c) * mul);
    return ASHEN_RGB(ASHEN_MIN(255, r), ASHEN_MIN(255, g), ASHEN_MIN(255, b));
}

uint32_t ascii_rgb_add(uint32_t a, uint32_t b) {
    uint32_t r = ASHEN_MIN(255u, ASHEN_R(a) + ASHEN_R(b));
    uint32_t g = ASHEN_MIN(255u, ASHEN_G(a) + ASHEN_G(b));
    uint32_t bl = ASHEN_MIN(255u, ASHEN_B(a) + ASHEN_B(b));
    return ASHEN_RGB(r, g, bl);
}

uint32_t ascii_rgb_lit(uint32_t albedo, uint32_t light_rgb) {
    uint32_t r = (ASHEN_R(albedo) * ASHEN_R(light_rgb)) / 255u;
    uint32_t g = (ASHEN_G(albedo) * ASHEN_G(light_rgb)) / 255u;
    uint32_t b = (ASHEN_B(albedo) * ASHEN_B(light_rgb)) / 255u;
    return ASHEN_RGB(ASHEN_MIN(255u, r), ASHEN_MIN(255u, g), ASHEN_MIN(255u, b));
}
