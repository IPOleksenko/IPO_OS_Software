#include "ipo_app_ui.h"
#include "ipo_media.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define INITIAL_LAYERS 8
#define INITIAL_UNDOS  16

enum {
    TOOL_BRUSH = 0,
    TOOL_ERASER,
    TOOL_FILL,
    TOOL_LINE,
    TOOL_RECT,
    TOOL_ELLIPSE,
    TOOL_PICKER,
    TOOL_COUNT
};

enum {
    BLEND_NORMAL = 0,
    BLEND_ADD,
    BLEND_MUL,
    BLEND_SCREEN,
    BLEND_OVERLAY,
    BLEND_COUNT
};

static const char *tool_name_tr(int t) {
    switch (t) {
    case TOOL_BRUSH:   return UI_TR("paint.tool.brush",   "Brush");
    case TOOL_ERASER:  return UI_TR("paint.tool.eraser",  "Eraser");
    case TOOL_FILL:    return UI_TR("paint.tool.fill",    "Fill");
    case TOOL_LINE:    return UI_TR("paint.tool.line",    "Line");
    case TOOL_RECT:    return UI_TR("paint.tool.rect",    "Rect");
    case TOOL_ELLIPSE: return UI_TR("paint.tool.ellipse", "Ellipse");
    case TOOL_PICKER:  return UI_TR("paint.tool.picker",  "Picker");
    default:           return "";
    }
}

static const char *blend_name_tr(int b) {
    switch (b) {
    case BLEND_NORMAL:  return UI_TR("paint.blend.normal",  "Normal");
    case BLEND_ADD:     return UI_TR("paint.blend.add",     "Add+");
    case BLEND_MUL:     return UI_TR("paint.blend.mul",     "Multiply");
    case BLEND_SCREEN:  return UI_TR("paint.blend.screen",  "Screen");
    case BLEND_OVERLAY: return UI_TR("paint.blend.overlay", "Overlay");
    default:            return "Normal";
    }
}

typedef struct {
    char      *name;
    bool       visible;
    float      opacity;
    int        blend;
    ipo_imgf_t img;
} paint_layer_t;

typedef struct {
    int    layer_idx;
    int    w, h;
    float *rgba;
} undo_step_t;

typedef struct {
    int cw, ch;
    paint_layer_t *layers;      /* Dynamically growable layer stack (no fixed limit) */
    int            layer_count;
    int            layer_cap;
    int            layer_scroll;
    int            cur_layer;

    uint32_t     *comp_argb; /* Flattened canvas ARGB8 cache for 60+ FPS blit */
    float        *comp_f;    /* Scratch flattened float row/canvas */
    bool          comp_dirty;
    int           dx0, dy0, dx1, dy1;

    int   tool;
    bool  shape_fill;
    float radius;
    float hardness;
    float col_rgba[4];     /* Primary RGBA [0..1] */
    float col_boost;       /* HDR intensity 1.0..4.0 for RGBA+ */
    float alt_rgba[4];

    float view_exposure;
    float view_zoom;
    int   pan_x, pan_y;
    int   bg_mode;

    /* Interactive photo adjustment sliders */
    float adj_bright;      /* -0.5 .. +0.5 */
    float adj_contrast;    /* 0.25 .. 2.0 */
    float adj_sat;         /* 0.0 .. 2.0 */
    float fill_tol;        /* 0.02 .. 0.6 */

    /* Stroke / Shape drag state */
    bool  drawing;
    bool  panning;
    int   pan_mx0, pan_my0, pan_ox0, pan_oy0;
    int   stroke_px, stroke_py;
    int   shape_x0, shape_y0, shape_x1, shape_y1;
    bool  shape_preview;

    /* Dynamically growable Undo history stack (no fixed limit) */
    undo_step_t *undo;
    int          undo_count;
    int          undo_cap;

    /* Slider capture */
    int  drag_slider; /* 0=none, 1..4=RGBA, 5=boost, 6=rad, 7=hard, 8=layer_op, 9=bright, 10=contrast, 11=sat, 12=exp */

    ui_file_dlg_t fdlg;
    bool          dlg_is_save;
    char         *cur_path;
    char          status[128];
} paint_app_t;

static inline float cf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

static bool ensure_layer_cap(paint_app_t *p, int need) {
    if (need <= p->layer_cap) return true;
    int ncap = p->layer_cap > 0 ? p->layer_cap : INITIAL_LAYERS;
    while (ncap < need) ncap *= 2;
    paint_layer_t *nl = (paint_layer_t *)realloc(p->layers, (size_t)ncap * sizeof(paint_layer_t));
    if (!nl) return false;
    memset(nl + p->layer_cap, 0, (size_t)(ncap - p->layer_cap) * sizeof(paint_layer_t));
    p->layers = nl;
    p->layer_cap = ncap;
    return true;
}

static void init_blank_canvas(paint_app_t *p, int w, int h) {
    for (int i = 0; i < p->layer_count; i++) {
        free(p->layers[i].name); p->layers[i].name = NULL;
        ipo_imgf_free(&p->layers[i].img);
    }
    p->layer_count = 0;
    p->layer_scroll = 0;
    free(p->comp_argb); free(p->comp_f);
    for (int i = 0; i < p->undo_count; i++) { free(p->undo[i].rgba); p->undo[i].rgba = NULL; }
    p->undo_count = 0;

    if (!ensure_layer_cap(p, 2)) return;
    p->cw = w; p->ch = h;
    p->layer_count = 2;
    p->cur_layer = 1;

    (void)ui_str_set(&p->layers[0].name, UI_TR("paint.layer.bg", "Background"));
    p->layers[0].visible = true; p->layers[0].opacity = 1.0f; p->layers[0].blend = BLEND_NORMAL;
    p->layers[0].img = ipo_imgf_create(w, h);

    (void)ui_str_set(&p->layers[1].name, "Layer 1");
    p->layers[1].visible = true; p->layers[1].opacity = 1.0f; p->layers[1].blend = BLEND_NORMAL;
    p->layers[1].img = ipo_imgf_create(w, h);

    p->comp_argb = (uint32_t *)calloc((size_t)w * (size_t)h, sizeof(uint32_t));
    p->comp_f = (float *)calloc((size_t)w * (size_t)h * 4u, sizeof(float));
    p->comp_dirty = true;
    p->dx0 = 0; p->dy0 = 0; p->dx1 = w; p->dy1 = h;
    p->view_zoom = 0.0f;
    p->pan_x = 0; p->pan_y = 0;
}

static void push_undo(paint_app_t *p) {
    if (p->cur_layer < 0 || p->cur_layer >= p->layer_count) return;
    const paint_layer_t *ly = &p->layers[p->cur_layer];
    if (!ly->img.rgba) return;
    if (p->undo_count >= p->undo_cap) {
        int ncap = p->undo_cap > 0 ? p->undo_cap * 2 : INITIAL_UNDOS;
        undo_step_t *nu = (undo_step_t *)realloc(p->undo, (size_t)ncap * sizeof(undo_step_t));
        if (!nu) return;
        p->undo = nu;
        p->undo_cap = ncap;
    }
    undo_step_t *u = &p->undo[p->undo_count];
    size_t bytes = (size_t)ly->img.w * (size_t)ly->img.h * 4u * sizeof(float);
    u->rgba = (float *)malloc(bytes);
    if (!u->rgba) return;
    memcpy(u->rgba, ly->img.rgba, bytes);
    u->w = ly->img.w;
    u->h = ly->img.h;
    u->layer_idx = p->cur_layer;
    p->undo_count++;
}

static void do_undo(paint_app_t *p) {
    if (p->undo_count <= 0) return;
    p->undo_count--;
    undo_step_t *u = &p->undo[p->undo_count];
    if (u->rgba && u->layer_idx >= 0 && u->layer_idx < p->layer_count) {
        paint_layer_t *ly = &p->layers[u->layer_idx];
        if (ly->img.w == u->w && ly->img.h == u->h && ly->img.rgba) {
            memcpy(ly->img.rgba, u->rgba, (size_t)u->w * (size_t)u->h * 4u * sizeof(float));
            p->cur_layer = u->layer_idx;
            p->comp_dirty = true;
            p->dx0 = 0; p->dy0 = 0; p->dx1 = p->cw; p->dy1 = p->ch;
            ui_strlcpy(p->status, UI_TR("paint.st.undo", "Undo (Ctrl+Z)"), sizeof(p->status));
        }
    }
    free(u->rgba); u->rgba = NULL;
}

static inline float blend_ch(float dst, float src, int mode) {
    if (mode == BLEND_ADD) return dst + src;
    if (mode == BLEND_MUL) return dst * cf(src, 0.0f, 1.0f);
    if (mode == BLEND_SCREEN) {
        float sc = cf(src, 0.0f, 1.0f), dc = cf(dst, 0.0f, 1.0f);
        return 1.0f - (1.0f - dc) * (1.0f - sc);
    }
    if (mode == BLEND_OVERLAY) {
        float dc = cf(dst, 0.0f, 1.0f), sc = cf(src, 0.0f, 1.0f);
        return (dc < 0.5f) ? (2.0f * dc * sc) : (1.0f - 2.0f * (1.0f - dc) * (1.0f - sc));
    }
    return src;
}

static void mark_dirty(paint_app_t *p, int x0, int y0, int x1, int y1) {
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > p->cw) x1 = p->cw;
    if (y1 > p->ch) y1 = p->ch;
    if (!p->comp_dirty) {
        p->dx0 = x0; p->dy0 = y0; p->dx1 = x1; p->dy1 = y1;
        p->comp_dirty = true;
    } else {
        if (x0 < p->dx0) p->dx0 = x0;
        if (y0 < p->dy0) p->dy0 = y0;
        if (x1 > p->dx1) p->dx1 = x1;
        if (y1 > p->dy1) p->dy1 = y1;
    }
}

static void recomposite_dirty(paint_app_t *p) {
    if (!p->comp_dirty || !p->comp_argb || !p->comp_f) return;
    int x0 = p->dx0 < 0 ? 0 : p->dx0;
    int y0 = p->dy0 < 0 ? 0 : p->dy0;
    int x1 = p->dx1 > p->cw ? p->cw : p->dx1;
    int y1 = p->dy1 > p->ch ? p->ch : p->dy1;
    p->comp_dirty = false;
    if (x0 >= x1 || y0 >= y1) return;

    float ev_sc = powf(2.0f, p->view_exposure);

    for (int y = y0; y < y1; y++) {
        size_t row_off = (size_t)y * (size_t)p->cw;
        for (int x = x0; x < x1; x++) {
            size_t pi = row_off + (size_t)x;
            float dr = 0.0f, dg = 0.0f, db = 0.0f, da = 0.0f;

            for (int l = 0; l < p->layer_count; l++) {
                const paint_layer_t *ly = &p->layers[l];
                if (!ly->visible || ly->opacity <= 0.001f || !ly->img.rgba) continue;
                const float *sp = &ly->img.rgba[pi * 4u];
                float sa = cf(sp[3], 0.0f, 1.0f) * ly->opacity;
                if (sa <= 0.0005f) continue;

                float sr = sp[0], sg = sp[1], sb = sp[2];
                if (ly->blend == BLEND_ADD) {
                    dr += sr * sa; dg += sg * sa; db += sb * sa;
                    da = da + sa * (1.0f - da);
                } else {
                    float mr = blend_ch(dr, sr, ly->blend);
                    float mg = blend_ch(dg, sg, ly->blend);
                    float mb = blend_ch(db, sb, ly->blend);
                    float out_a = sa + da * (1.0f - sa);
                    if (out_a > 0.0005f) {
                        dr = (mr * sa + dr * da * (1.0f - sa)) / out_a;
                        dg = (mg * sa + dg * da * (1.0f - sa)) / out_a;
                        db = (mb * sa + db * da * (1.0f - sa)) / out_a;
                    }
                    da = out_a;
                }
            }
            p->comp_f[pi * 4 + 0] = dr;
            p->comp_f[pi * 4 + 1] = dg;
            p->comp_f[pi * 4 + 2] = db;
            p->comp_f[pi * 4 + 3] = da;

            /* Live Exposure + Soft HDR rolloff preview */
            float pr = dr * ev_sc, pg = dg * ev_sc, pb = db * ev_sc;
            pr = pr / (1.0f + 0.15f * (pr > 1.0f ? pr - 1.0f : 0.0f));
            pg = pg / (1.0f + 0.15f * (pg > 1.0f ? pg - 1.0f : 0.0f));
            pb = pb / (1.0f + 0.15f * (pb > 1.0f ? pb - 1.0f : 0.0f));
            uint8_t R = (uint8_t)(cf(pr, 0.0f, 1.0f) * 255.0f + 0.5f);
            uint8_t G = (uint8_t)(cf(pg, 0.0f, 1.0f) * 255.0f + 0.5f);
            uint8_t B = (uint8_t)(cf(pb, 0.0f, 1.0f) * 255.0f + 0.5f);
            uint8_t A = (uint8_t)(cf(da, 0.0f, 1.0f) * 255.0f + 0.5f);
            p->comp_argb[pi] = ((uint32_t)A << 24) | ((uint32_t)R << 16) | ((uint32_t)G << 8) | B;
        }
    }
}

/* ============================================================================
 * Raster Drawing & Flood Fill Primitives on Active Layer (Full RGBA+)
 * ============================================================================ */

static void dab_brush(paint_app_t *p, float fx, float fy, bool erase) {
    paint_layer_t *ly = &p->layers[p->cur_layer];
    if (!ly->img.rgba) return;
    float r = p->radius;
    int x0 = (int)floorf(fx - r - 1.0f), y0 = (int)floorf(fy - r - 1.0f);
    int x1 = (int)ceilf(fx + r + 1.0f),  y1 = (int)ceilf(fy + r + 1.0f);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > p->cw) x1 = p->cw;
    if (y1 > p->ch) y1 = p->ch;

    float sr = p->col_rgba[0] * p->col_boost;
    float sg = p->col_rgba[1] * p->col_boost;
    float sb = p->col_rgba[2] * p->col_boost;
    float sa_base = cf(p->col_rgba[3], 0.0f, 1.0f);

    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            float dx = (float)x + 0.5f - fx, dy = (float)y + 0.5f - fy;
            float dist = sqrtf(dx * dx + dy * dy);
            if (dist > r) continue;
            float t = (r > 0.5f) ? (dist / r) : 0.0f;
            float falloff = (t <= p->hardness) ? 1.0f
                          : cf(1.0f - (t - p->hardness) / (1.0f - p->hardness + 0.001f), 0.0f, 1.0f);
            float *px = &ly->img.rgba[((size_t)y * (size_t)p->cw + (size_t)x) * 4u];
            if (erase) {
                float k = 1.0f - falloff * sa_base;
                px[3] = cf(px[3] * k, 0.0f, 1.0f);
            } else {
                float sa = sa_base * falloff;
                float da = cf(px[3], 0.0f, 1.0f);
                float oa = sa + da * (1.0f - sa);
                if (oa > 0.0005f) {
                    px[0] = (sr * sa + px[0] * da * (1.0f - sa)) / oa;
                    px[1] = (sg * sa + px[1] * da * (1.0f - sa)) / oa;
                    px[2] = (sb * sa + px[2] * da * (1.0f - sa)) / oa;
                }
                px[3] = oa;
            }
        }
    }
    mark_dirty(p, x0, y0, x1, y1);
}

static void draw_stroke(paint_app_t *p, int x0, int y0, int x1, int y1, bool erase) {
    float dx = (float)(x1 - x0), dy = (float)(y1 - y0);
    float dist = sqrtf(dx * dx + dy * dy);
    float step = p->radius * 0.3f;
    if (step < 1.0f) step = 1.0f;
    int steps = (int)(dist / step) + 1;
    for (int i = 0; i <= steps; i++) {
        float t = (steps > 0) ? ((float)i / (float)steps) : 0.0f;
        dab_brush(p, (float)x0 + dx * t, (float)y0 + dy * t, erase);
    }
}

static void commit_shape(paint_app_t *p) {
    int x0 = p->shape_x0, y0 = p->shape_y0, x1 = p->shape_x1, y1 = p->shape_y1;
    if (p->tool == TOOL_LINE) {
        draw_stroke(p, x0, y0, x1, y1, false);
        return;
    }
    int bx0 = x0 < x1 ? x0 : x1, bx1 = x0 > x1 ? x0 : x1;
    int by0 = y0 < y1 ? y0 : y1, by1 = y0 > y1 ? y0 : y1;
    paint_layer_t *ly = &p->layers[p->cur_layer];
    if (!ly->img.rgba) return;

    float sr = p->col_rgba[0] * p->col_boost, sg = p->col_rgba[1] * p->col_boost;
    float sb = p->col_rgba[2] * p->col_boost, sa = cf(p->col_rgba[3], 0.0f, 1.0f);
    int thick = (int)cf(p->radius * 0.6f, 1.0f, 16.0f);

    if (p->tool == TOOL_RECT) {
        if (bx0 < 0) bx0 = 0;
        if (by0 < 0) by0 = 0;
        if (bx1 >= p->cw) bx1 = p->cw - 1;
        if (by1 >= p->ch) by1 = p->ch - 1;
        for (int y = by0; y <= by1; y++) {
            for (int x = bx0; x <= bx1; x++) {
                bool edge = (x - bx0 < thick || bx1 - x < thick || y - by0 < thick || by1 - y < thick);
                if (!p->shape_fill && !edge) continue;
                float *px = &ly->img.rgba[((size_t)y * (size_t)p->cw + (size_t)x) * 4u];
                float oa = sa + px[3] * (1.0f - sa);
                if (oa > 0.0005f) {
                    px[0] = (sr * sa + px[0] * px[3] * (1.0f - sa)) / oa;
                    px[1] = (sg * sa + px[1] * px[3] * (1.0f - sa)) / oa;
                    px[2] = (sb * sa + px[2] * px[3] * (1.0f - sa)) / oa;
                }
                px[3] = oa;
            }
        }
        mark_dirty(p, bx0, by0, bx1 + 1, by1 + 1);
    } else if (p->tool == TOOL_ELLIPSE) {
        float cx = 0.5f * (float)(bx0 + bx1), cy = 0.5f * (float)(by0 + by1);
        float rx = 0.5f * (float)(bx1 - bx0), ry = 0.5f * (float)(by1 - by0);
        if (rx < 1.0f || ry < 1.0f) return;
        float irx = rx - (float)thick, iry = ry - (float)thick;
        for (int y = by0; y <= by1; y++) {
            if (y < 0 || y >= p->ch) continue;
            for (int x = bx0; x <= bx1; x++) {
                if (x < 0 || x >= p->cw) continue;
                float dx = ((float)x - cx) / rx, dy = ((float)y - cy) / ry;
                float d2 = dx * dx + dy * dy;
                if (d2 > 1.0f) continue;
                if (!p->shape_fill && irx > 0.5f && iry > 0.5f) {
                    float idx = ((float)x - cx) / irx, idy = ((float)y - cy) / iry;
                    if (idx * idx + idy * idy < 1.0f) continue;
                }
                float *px = &ly->img.rgba[((size_t)y * (size_t)p->cw + (size_t)x) * 4u];
                float oa = sa + px[3] * (1.0f - sa);
                if (oa > 0.0005f) {
                    px[0] = (sr * sa + px[0] * px[3] * (1.0f - sa)) / oa;
                    px[1] = (sg * sa + px[1] * px[3] * (1.0f - sa)) / oa;
                    px[2] = (sb * sa + px[2] * px[3] * (1.0f - sa)) / oa;
                }
                px[3] = oa;
            }
        }
        mark_dirty(p, bx0, by0, bx1 + 1, by1 + 1);
    }
}

static void flood_fill(paint_app_t *p, int sx, int sy) {
    if (sx < 0 || sy < 0 || sx >= p->cw || sy >= p->ch) return;
    paint_layer_t *ly = &p->layers[p->cur_layer];
    if (!ly->img.rgba) return;

    size_t npx = (size_t)p->cw * (size_t)p->ch;
    const float *tp = &ly->img.rgba[((size_t)sy * (size_t)p->cw + (size_t)sx) * 4u];
    float tr = tp[0], tg = tp[1], tb = tp[2], ta = tp[3];
    float fr = p->col_rgba[0] * p->col_boost, fg = p->col_rgba[1] * p->col_boost;
    float fb = p->col_rgba[2] * p->col_boost, fa = cf(p->col_rgba[3], 0.0f, 1.0f);
    float tol = p->fill_tol;

    int *stk = (int *)malloc(npx * 2u * sizeof(int));
    uint8_t *vis = (uint8_t *)calloc(npx, 1u);
    if (!stk || !vis) { free(stk); free(vis); return; }

    int sp = 0;
    stk[sp++] = sx; stk[sp++] = sy;
    vis[(size_t)sy * (size_t)p->cw + (size_t)sx] = 1u;

    while (sp >= 2) {
        int cy = stk[--sp], cx = stk[--sp];
        size_t pi = (size_t)cy * (size_t)p->cw + (size_t)cx;
        float *px = &ly->img.rgba[pi * 4u];
        px[0] = fr; px[1] = fg; px[2] = fb; px[3] = fa;

        static const int dx[4] = {1,-1,0,0}, dy[4] = {0,0,1,-1};
        for (int k = 0; k < 4; k++) {
            int nx = cx + dx[k], ny = cy + dy[k];
            if (nx < 0 || ny < 0 || nx >= p->cw || ny >= p->ch) continue;
            size_t ni = (size_t)ny * (size_t)p->cw + (size_t)nx;
            if (vis[ni]) continue;
            const float *np = &ly->img.rgba[ni * 4u];
            if (fabsf(np[0] - tr) <= tol && fabsf(np[1] - tg) <= tol &&
                fabsf(np[2] - tb) <= tol && fabsf(np[3] - ta) <= tol) {
                vis[ni] = 1u;
                if (sp + 2 <= (int)(npx * 2u)) { stk[sp++] = nx; stk[sp++] = ny; }
            }
        }
    }
    free(stk); free(vis);
    mark_dirty(p, 0, 0, p->cw, p->ch);
}

/* ============================================================================
 * Essential Photo-Editor Operations on Active Layer
 * ============================================================================ */

static void apply_color_grade(paint_app_t *p) {
    paint_layer_t *ly = &p->layers[p->cur_layer];
    if (!ly->img.rgba) return;
    push_undo(p);
    size_t n = (size_t)p->cw * (size_t)p->ch;
    for (size_t i = 0; i < n; i++) {
        float *px = &ly->img.rgba[i * 4u];
        if (px[3] <= 0.001f) continue;
        float r = (px[0] - 0.5f) * p->adj_contrast + 0.5f + p->adj_bright;
        float g = (px[1] - 0.5f) * p->adj_contrast + 0.5f + p->adj_bright;
        float b = (px[2] - 0.5f) * p->adj_contrast + 0.5f + p->adj_bright;
        float lum = 0.2126f * r + 0.7152f * g + 0.0722f * b;
        px[0] = cf(lum + (r - lum) * p->adj_sat, 0.0f, 8.0f);
        px[1] = cf(lum + (g - lum) * p->adj_sat, 0.0f, 8.0f);
        px[2] = cf(lum + (b - lum) * p->adj_sat, 0.0f, 8.0f);
    }
    p->adj_bright = 0.0f; p->adj_contrast = 1.0f; p->adj_sat = 1.0f;
    mark_dirty(p, 0, 0, p->cw, p->ch);
    ui_strlcpy(p->status, "Color adjustments applied", sizeof(p->status));
}

static void apply_filter_3x3(paint_app_t *p, bool sharpen) {
    paint_layer_t *ly = &p->layers[p->cur_layer];
    if (!ly->img.rgba) return;
    push_undo(p);
    ipo_imgf_t src = ipo_imgf_clone(&ly->img);
    if (!src.rgba) return;
    int w = p->cw, h = p->ch;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            float acc[4] = {0, 0, 0, 0};
            for (int ky = -1; ky <= 1; ky++) {
                int sy = y + ky; if (sy < 0) sy = 0; if (sy >= h) sy = h - 1;
                for (int kx = -1; kx <= 1; kx++) {
                    int sx = x + kx; if (sx < 0) sx = 0; if (sx >= w) sx = w - 1;
                    float wt;
                    if (!sharpen) wt = ((kx == 0 && ky == 0) ? 4.0f : ((kx == 0 || ky == 0) ? 2.0f : 1.0f)) / 16.0f;
                    else wt = (kx == 0 && ky == 0) ? 5.0f : ((kx == 0 || ky == 0) ? -1.0f : 0.0f);
                    const float *sp = &src.rgba[((size_t)sy * (size_t)w + (size_t)sx) * 4u];
                    for (int c = 0; c < 4; c++) acc[c] += sp[c] * wt;
                }
            }
            float *dp = &ly->img.rgba[((size_t)y * (size_t)w + (size_t)x) * 4u];
            dp[0] = cf(acc[0], 0.0f, 8.0f); dp[1] = cf(acc[1], 0.0f, 8.0f);
            dp[2] = cf(acc[2], 0.0f, 8.0f); dp[3] = cf(acc[3], 0.0f, 1.0f);
        }
    }
    ipo_imgf_free(&src);
    mark_dirty(p, 0, 0, w, h);
    ui_strlcpy(p->status, sharpen ? "Sharpen filter applied" : "Blur filter applied", sizeof(p->status));
}

static void apply_invert(paint_app_t *p) {
    paint_layer_t *ly = &p->layers[p->cur_layer];
    if (!ly->img.rgba) return;
    push_undo(p);
    size_t n = (size_t)p->cw * (size_t)p->ch;
    for (size_t i = 0; i < n; i++) {
        float *px = &ly->img.rgba[i * 4u];
        px[0] = 1.0f - cf(px[0], 0.0f, 1.0f);
        px[1] = 1.0f - cf(px[1], 0.0f, 1.0f);
        px[2] = 1.0f - cf(px[2], 0.0f, 1.0f);
    }
    mark_dirty(p, 0, 0, p->cw, p->ch);
}

static void transform_flip(paint_app_t *p, bool horiz) {
    for (int l = 0; l < p->layer_count; l++) {
        float *d = p->layers[l].img.rgba;
        if (!d) continue;
        int w = p->cw, h = p->ch;
        for (int y = 0; y < (horiz ? h : h / 2); y++) {
            for (int x = 0; x < (horiz ? w / 2 : w); x++) {
                int ox = horiz ? (w - 1 - x) : x;
                int oy = horiz ? y : (h - 1 - y);
                float *a = &d[((size_t)y * (size_t)w + (size_t)x) * 4u];
                float *b = &d[((size_t)oy * (size_t)w + (size_t)ox) * 4u];
                for (int c = 0; c < 4; c++) { float t = a[c]; a[c] = b[c]; b[c] = t; }
            }
        }
    }
    mark_dirty(p, 0, 0, p->cw, p->ch);
    ui_strlcpy(p->status, horiz ? "Flipped horizontally" : "Flipped vertically", sizeof(p->status));
}

static void transform_rot90(paint_app_t *p) {
    int nw = p->ch, nh = p->cw;
    for (int l = 0; l < p->layer_count; l++) {
        ipo_imgf_t dst = ipo_imgf_create(nw, nh);
        if (!dst.rgba || !p->layers[l].img.rgba) continue;
        for (int y = 0; y < p->ch; y++) {
            for (int x = 0; x < p->cw; x++) {
                int nx = p->ch - 1 - y, ny = x;
                memcpy(&dst.rgba[((size_t)ny * (size_t)nw + (size_t)nx) * 4u],
                       &p->layers[l].img.rgba[((size_t)y * (size_t)p->cw + (size_t)x) * 4u],
                       4u * sizeof(float));
            }
        }
        ipo_imgf_free(&p->layers[l].img);
        p->layers[l].img = dst;
    }
    p->cw = nw; p->ch = nh;
    free(p->comp_argb); free(p->comp_f);
    p->comp_argb = (uint32_t *)calloc((size_t)nw * (size_t)nh, sizeof(uint32_t));
    p->comp_f = (float *)calloc((size_t)nw * (size_t)nh * 4u, sizeof(float));
    mark_dirty(p, 0, 0, nw, nh);
    ui_strlcpy(p->status, "Rotated 90 deg", sizeof(p->status));
}

/* ============================================================================
 * File Open / Save (Images + Multi-Layer .ipop Projects)
 * ============================================================================ */

static void open_image_path(paint_app_t *p, const char *path) {
    ipo_imgf_t img = {0, 0, NULL};
    char fmt[32] = "";
    if (!ipo_img_load_file(path, &img, NULL, NULL, fmt, sizeof(fmt)) || !img.rgba) {
        snprintf(p->status, sizeof(p->status), "Read error: %s", path);
        return;
    }
    init_blank_canvas(p, img.w, img.h);
    ipo_imgf_free(&p->layers[0].img);
    p->layers[0].img = img;
    (void)ui_str_set(&p->layers[0].name, "Image");
    p->cur_layer = 0;
    (void)ui_str_set(&p->cur_path, path);
    snprintf(p->status, sizeof(p->status), "Opened [%s] %dx%d", fmt, img.w, img.h);
}

static void save_flattened_path(paint_app_t *p, const char *path) {
    mark_dirty(p, 0, 0, p->cw, p->ch);
    recomposite_dirty(p);
    ipo_imgf_t flat = { p->cw, p->ch, p->comp_f };
    float ev_sc = powf(2.0f, p->view_exposure);
    if (ipo_imgf_save_file(path, &flat, ev_sc)) {
        (void)ui_str_set(&p->cur_path, path);
        snprintf(p->status, sizeof(p->status), "Saved: %s", ui_path_basename(path));
    } else {
        snprintf(p->status, sizeof(p->status), "Write error: %s", ui_path_basename(path));
    }
}

/* ============================================================================
 * Viewport Coords <-> Canvas Pixels
 * ============================================================================ */

static void canvas_vp_rect(const ipo_app_win_t *a, int *vx, int *vy, int *vw, int *vh) {
    *vx = 198; *vy = 38;
    *vw = a->w - 198 - 208; if (*vw < 80) *vw = 80;
    *vh = a->h - 38 - 26;   if (*vh < 80) *vh = 80;
}

static bool screen_to_canvas(const ipo_app_win_t *a, const paint_app_t *p, int sx, int sy, int *cx, int *cy) {
    int vx, vy, vw, vh;
    canvas_vp_rect(a, &vx, &vy, &vw, &vh);
    if (!ui_in_rect(sx, sy, vx, vy, vw, vh)) return false;
    float zoom = p->view_zoom;
    if (zoom <= 0.0f) {
        float zx = (float)vw / (float)p->cw, zy = (float)vh / (float)p->ch;
        zoom = zx < zy ? zx : zy;
    }
    int dw = (int)((float)p->cw * zoom + 0.5f), dh = (int)((float)p->ch * zoom + 0.5f);
    int ox = vx + (vw - dw) / 2 + p->pan_x, oy = vy + (vh - dh) / 2 + p->pan_y;
    int px = (int)floorf((float)(sx - ox) / zoom);
    int py = (int)floorf((float)(sy - oy) / zoom);
    if (px < 0 || py < 0 || px >= p->cw || py >= p->ch) return false;
    *cx = px; *cy = py;
    return true;
}

/* ============================================================================
 * Rendering Entire Studio UI
 * ============================================================================ */

static void draw_paint_ui(ipo_app_win_t *a, paint_app_t *p) {
    ui_rect(a, 0, 0, a->w, a->h, UIC_BG);

    /* Top Bar */
    ui_rect(a, 0, 0, a->w, 36, UIC_TOOLBAR);
    ui_rect(a, 0, 36, a->w, 1, UIC_BORDER);
    ui_draw_btn(a, 8,   6, 68, 24, UI_TR("paint.new", "New"), false, false);
    ui_draw_btn(a, 80,  6, 76, 24, UI_TR("paint.open", "Open"), false, false);
    ui_draw_btn(a, 160, 6, 84, 24, UI_TR("paint.save", "Save PNG"), false, true);
    ui_draw_btn(a, 248, 6, 76, 24, UI_TR("paint.undo", "Undo"), false, false);
    ui_draw_btn(a, 328, 6, 48, 24, "-Zoom", false, false);
    ui_draw_btn(a, 380, 6, 48, 24, "+Zoom", false, false);
    ui_draw_btn(a, 432, 6, 44, 24, "1:1", false, false);
    ui_draw_btn(a, 480, 6, 82, 24, p->bg_mode == 0 ? "BG:Grid" : (p->bg_mode == 1 ? "BG:Black" : "BG:White"),
                false, false);

    char fbuf[32];
    snprintf(fbuf, sizeof(fbuf), "%dx%d %uFPS", p->cw, p->ch, (unsigned)a->fps_val);
    ui_text_maxw(a, 574, 10, a->w - 582, fbuf, UIC_GREEN);

    /* Left Rail: Tools + RGBA+ Sliders */
    int ly = 38, lh = a->h - 64;
    ui_rect(a, 0, ly, 196, lh, UIC_PANEL);
    ui_rect(a, 196, ly, 1, lh, UIC_BORDER);
    ui_text(a, 8, ly + 6, "TOOLS", UIC_TEXT_MUTED);
    for (int i = 0; i < TOOL_COUNT; i++) {
        int col_i = i & 1, row_i = i >> 1;
        ui_draw_btn(a, 8 + col_i * 92, ly + 24 + row_i * 26, 88, 23, tool_name_tr(i), p->tool == i, false);
    }
    ui_draw_btn(a, 100, ly + 102, 88, 23, p->shape_fill ? "Fill:Yes" : "Outline", p->shape_fill, false);

    char sb[40];
    snprintf(sb, sizeof(sb), "Size: %.0f px", p->radius);
    ui_draw_slider(a, 8, ly + 132, 180, 20, (p->radius - 1.0f) / 47.0f, UIC_ACCENT, sb);
    snprintf(sb, sizeof(sb), "Hard: %d%%", (int)(p->hardness * 100.0f));
    ui_draw_slider(a, 8, ly + 156, 180, 20, p->hardness, UIC_ACCENT, sb);

    /* Color Swatches Preview + Primary/Secondary RGBA+ */
    ui_text(a, 8, ly + 184, "RGBA+ COLOR (HDR)", UIC_TEXT_MUTED);
    ui_draw_checker(a, 8, ly + 204, 42, 34, 6);
    uint8_t cr = (uint8_t)(cf(p->col_rgba[0] * p->col_boost, 0.0f, 1.0f) * 255.0f);
    uint8_t cg = (uint8_t)(cf(p->col_rgba[1] * p->col_boost, 0.0f, 1.0f) * 255.0f);
    uint8_t cb = (uint8_t)(cf(p->col_rgba[2] * p->col_boost, 0.0f, 1.0f) * 255.0f);
    uint8_t ca = (uint8_t)(cf(p->col_rgba[3], 0.0f, 1.0f) * 255.0f);
    for (int py = 0; py < 34; py++) {
        for (int px = 0; px < 42; px++) {
            a->fb[(size_t)(ly + 204 + py) * (size_t)a->w + (size_t)(8 + px)] =
                ui_blend_over(a->fb[(size_t)(ly + 204 + py) * (size_t)a->w + (size_t)(8 + px)], cr, cg, cb, ca);
        }
    }
    ui_text_maxw(a, 56, ly + 204, 134, "X:Swap", UIC_TEXT_DIM);
    snprintf(sb, sizeof(sb), "#%02X%02X%02X A%02X", cr, cg, cb, ca);
    ui_text_maxw(a, 56, ly + 222, 134, sb, UIC_TEXT);

    static const uint32_t s_sw[12] = {
        0xFFFFFFFFu,0xFF000000u,0xFFEF4444u,0xFFF97316u,0xFFFACC15u,0xFF22C55Eu,
        0xFF06B6D4u,0xFF3B82F6u,0xFFA855F7u,0xFFEC4899u,0x80FFFFFFu,0x00000000u
    };
    for (int i = 0; i < 12; i++) {
        int sx = 8 + (i % 6) * 30, sy = ly + 244 + (i / 6) * 20;
        ui_draw_checker(a, sx, sy, 26, 16, 4);
        uint32_t c = s_sw[i];
        uint8_t sa = (uint8_t)(c >> 24);
        for (int py = 0; py < 16; py++) {
            for (int px = 0; px < 26; px++) {
                a->fb[(size_t)(sy + py) * (size_t)a->w + (size_t)(sx + px)] =
                    ui_blend_over(a->fb[(size_t)(sy + py) * (size_t)a->w + (size_t)(sx + px)],
                                  (uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c, sa);
            }
        }
    }

    snprintf(sb, sizeof(sb), "R: %d", (int)(p->col_rgba[0] * 255.0f));
    ui_draw_slider(a, 8, ly + 290, 180, 18, p->col_rgba[0], 0xFFDC2626u, sb);
    snprintf(sb, sizeof(sb), "G: %d", (int)(p->col_rgba[1] * 255.0f));
    ui_draw_slider(a, 8, ly + 312, 180, 18, p->col_rgba[1], 0xFF16A34Au, sb);
    snprintf(sb, sizeof(sb), "B: %d", (int)(p->col_rgba[2] * 255.0f));
    ui_draw_slider(a, 8, ly + 334, 180, 18, p->col_rgba[2], 0xFF2563EBu, sb);
    snprintf(sb, sizeof(sb), "Alpha: %d%%", (int)(p->col_rgba[3] * 100.0f));
    ui_draw_slider(a, 8, ly + 356, 180, 18, p->col_rgba[3], 0xFF64748Bu, sb);
    snprintf(sb, sizeof(sb), "HDR+: %.1fx", p->col_boost);
    ui_draw_slider(a, 8, ly + 378, 180, 18, (p->col_boost - 1.0f) / 3.0f, UIC_AMBER, sb);

    /* Right Rail: Unlimited Layers + Photo Corrections */
    int rx = a->w - 208;
    ui_rect(a, rx, ly, 208, lh, UIC_PANEL);
    ui_rect(a, rx, ly, 1, lh, UIC_BORDER);
    snprintf(sb, sizeof(sb), "LAYERS (%d)", p->layer_count);
    ui_text_maxw(a, rx + 8, ly + 6, 138, sb, UIC_TEXT_MUTED);
    ui_draw_btn(a, rx + 150, ly + 4, 22, 18, "^", false, false);
    ui_draw_btn(a, rx + 176, ly + 4, 22, 18, "v", false, false);
    ui_draw_btn(a, rx + 8,   ly + 24, 46, 22, "+Lyr", false, false);
    ui_draw_btn(a, rx + 58,  ly + 24, 46, 22, "-Lyr", false, false);
    ui_draw_btn(a, rx + 108, ly + 24, 92, 22, blend_name_tr(p->layers[p->cur_layer].blend), false, false);

    for (int i = 0; i < 4; i++) {
        int li = p->layer_count - 1 - p->layer_scroll - i;
        if (li < 0) break;
        const paint_layer_t *L = &p->layers[li];
        int ry = ly + 50 + i * 24;
        bool act = (li == p->cur_layer);
        ui_frame(a, rx + 8, ry, 192, 22, act ? UIC_ACCENT : UIC_BTN, act ? UIC_ACCENT_HI : UIC_BORDER);
        ui_draw_btn(a, rx + 10, ry + 2, 22, 18, L->visible ? "V" : "-", L->visible, false);
        ui_text_maxw(a, rx + 36, ry + 3, 158, L->name, act ? 0xFFFFFFFFu : UIC_TEXT);
    }

    snprintf(sb, sizeof(sb), "Layer Opac: %d%%", (int)(p->layers[p->cur_layer].opacity * 100.0f));
    ui_draw_slider(a, rx + 8, ly + 150, 192, 18, p->layers[p->cur_layer].opacity, UIC_ACCENT, sb);

    ui_rect(a, rx + 8, ly + 174, 192, 1, UIC_BORDER);
    ui_text(a, rx + 8, ly + 180, "PHOTO ADJUST", UIC_ACCENT_HI);
    snprintf(sb, sizeof(sb), "Expo EV: %+.1f", p->view_exposure);
    ui_draw_slider(a, rx + 8, ly + 200, 192, 18, (p->view_exposure + 2.0f) / 4.0f, UIC_AMBER, sb);
    snprintf(sb, sizeof(sb), "Bright: %+.2f", p->adj_bright);
    ui_draw_slider(a, rx + 8, ly + 222, 192, 18, p->adj_bright + 0.5f, UIC_ACCENT, sb);
    snprintf(sb, sizeof(sb), "Contrast: %.2f", p->adj_contrast);
    ui_draw_slider(a, rx + 8, ly + 244, 192, 18, (p->adj_contrast - 0.25f) / 1.75f, UIC_ACCENT, sb);
    snprintf(sb, sizeof(sb), "Saturat: %.2f", p->adj_sat);
    ui_draw_slider(a, rx + 8, ly + 266, 192, 18, p->adj_sat * 0.5f, UIC_ACCENT, sb);
    ui_draw_btn(a, rx + 8, ly + 288, 192, 24, "Apply Color", false, true);

    ui_draw_btn(a, rx + 8,   ly + 318, 92, 22, "Blur", false, false);
    ui_draw_btn(a, rx + 106, ly + 318, 94, 22, "Sharpen", false, false);
    ui_draw_btn(a, rx + 8,   ly + 344, 92, 22, "Invert", false, false);
    ui_draw_btn(a, rx + 106, ly + 344, 94, 22, "Rotate 90", false, false);
    ui_draw_btn(a, rx + 8,   ly + 370, 92, 22, "Flip H", false, false);
    ui_draw_btn(a, rx + 106, ly + 370, 94, 22, "Flip V", false, false);

    /* Center Viewport Canvas */
    int vx, vy, vw, vh;
    canvas_vp_rect(a, &vx, &vy, &vw, &vh);
    ui_rect(a, vx, vy, vw, vh, UIC_CANVAS_BG);
    recomposite_dirty(p);
    ipo_blit_argb_scaled(a->fb, a->w, a->h, vx, vy, vw, vh,
                         p->comp_argb, p->cw, p->ch, true, p->bg_mode, 12,
                         p->pan_x, p->pan_y, p->view_zoom);

    /* Bottom Status Bar */
    ui_rect(a, 0, a->h - 26, a->w, 26, UIC_TOOLBAR);
    ui_rect(a, 0, a->h - 26, a->w, 1, UIC_BORDER);
    ui_text_maxw(a, 10, a->h - 20, a->w - 20,
                 p->status[0] ? p->status : "RMB=Picker | Wheel=Zoom | MMB=Pan | F11=Fullscreen",
                 UIC_TEXT_DIM);

    ui_fdlg_draw(a, &p->fdlg);
}

static void apply_slider(paint_app_t *p, int sid, float frac) {
    frac = cf(frac, 0.0f, 1.0f);
    if (sid >= 1 && sid <= 4) p->col_rgba[sid - 1] = frac;
    else if (sid == 5) p->col_boost = 1.0f + frac * 3.0f;
    else if (sid == 6) p->radius = 1.0f + frac * 47.0f;
    else if (sid == 7) p->hardness = frac;
    else if (sid == 8) { p->layers[p->cur_layer].opacity = frac; mark_dirty(p, 0, 0, p->cw, p->ch); }
    else if (sid == 9)  p->adj_bright = frac - 0.5f;
    else if (sid == 10) p->adj_contrast = 0.25f + frac * 1.75f;
    else if (sid == 11) p->adj_sat = frac * 2.0f;
    else if (sid == 12) { p->view_exposure = -2.0f + frac * 4.0f; mark_dirty(p, 0, 0, p->cw, p->ch); }
}

int main(int argc, char **argv) {
    ui_loc_load();
    ipo_app_win_t *a = ui_win_create(UI_TR("paint.win", "ChromaForge - RGBA+ Paint & Photo Studio"), 1040, 620);
    if (!a) { ui_loc_free(); return 1; }

    paint_app_t *p = (paint_app_t *)calloc(1, sizeof(paint_app_t));
    if (!p) { ui_win_destroy(a); ui_loc_free(); return 1; }
    p->tool = TOOL_BRUSH;
    p->radius = 8.0f;
    p->hardness = 0.7f;
    p->col_rgba[0] = 0.25f; p->col_rgba[1] = 0.65f; p->col_rgba[2] = 0.98f; p->col_rgba[3] = 1.0f;
    p->col_boost = 1.0f;
    p->alt_rgba[0] = 1.0f; p->alt_rgba[1] = 1.0f; p->alt_rgba[2] = 1.0f; p->alt_rgba[3] = 1.0f;
    p->adj_contrast = 1.0f;
    p->adj_sat = 1.0f;
    p->fill_tol = 0.12f;

    init_blank_canvas(p, 640, 480);
    ui_strlcpy(p->status, "Ready | RGBA+ 128-bit Float Unlimited Layers", sizeof(p->status));
    if (argc >= 2 && argv[1] && argv[1][0]) {
        snprintf(p->status, sizeof(p->status), "Opening %s...", ui_path_basename(argv[1]));
        draw_paint_ui(a, p);
        ui_win_present(a);
        open_image_path(p, argv[1]);
    }

    ui_event_t evs[32];
    while (a->running) {
        int nev = ui_win_poll(a, evs, 32);
        for (int i = 0; i < nev; i++) {
            ui_event_t *e = &evs[i];
            if (e->type == UIEV_QUIT) { a->running = false; break; }
            if (ui_fdlg_event(a, &p->fdlg, e)) {
                if (p->fdlg.accepted) {
                    p->fdlg.accepted = false;
                    snprintf(p->status, sizeof(p->status), p->dlg_is_save ? "Saving %s..." : "Opening %s...",
                             ui_path_basename(p->fdlg.result_path));
                    draw_paint_ui(a, p);
                    ui_win_present(a);
                    if (p->dlg_is_save) save_flattened_path(p, p->fdlg.result_path);
                    else open_image_path(p, p->fdlg.result_path);
                }
                continue;
            }
            if (e->type == UIEV_KEY_DOWN) {
                if (e->ctrl && (e->ch == 'z' || e->ch == 'Z')) do_undo(p);
                else if (e->ctrl && (e->ch == 'o' || e->ch == 'O')) {
                    p->dlg_is_save = false;
                    ui_fdlg_open(&p->fdlg, false, "/home/user/Pictures", "",
                                 ".png|.jpg|.jpeg|.bmp|.tga|.gif|.webp|.hdr|.qoi|.psd|.ppm");
                } else if (e->ctrl && (e->ch == 's' || e->ch == 'S')) {
                    p->dlg_is_save = true;
                    ui_fdlg_open(&p->fdlg, true, "/home/user/Pictures", "artwork.png", "");
                } else if (e->ch == 'x' || e->ch == 'X') {
                    for (int c = 0; c < 4; c++) { float t = p->col_rgba[c]; p->col_rgba[c] = p->alt_rgba[c]; p->alt_rgba[c] = t; }
                } else if (e->ch == '[') {
                    p->radius = cf(p->radius - 2.0f, 1.0f, 48.0f);
                } else if (e->ch == ']') {
                    p->radius = cf(p->radius + 2.0f, 1.0f, 48.0f);
                }
            } else if (e->type == UIEV_MOUSE_WHEEL) {
                int vx, vy, vw, vh; canvas_vp_rect(a, &vx, &vy, &vw, &vh);
                if (ui_in_rect(e->x, e->y, vx, vy, vw, vh)) {
                    if (p->view_zoom <= 0.0f) {
                        float zx = (float)vw / (float)p->cw, zy = (float)vh / (float)p->ch;
                        p->view_zoom = zx < zy ? zx : zy;
                    }
                    p->view_zoom = cf(p->view_zoom * (e->dz > 0 ? 1.15f : 0.87f), 0.1f, 8.0f);
                }
            } else if (e->type == UIEV_MOUSE_DOWN) {
                if (e->button == 3 || (e->button == 1 && e->alt)) {
                    p->panning = true; p->pan_mx0 = e->x; p->pan_my0 = e->y;
                    p->pan_ox0 = p->pan_x; p->pan_oy0 = p->pan_y;
                    continue;
                }
                if (e->button == 2) {
                    int cx = 0, cy = 0;
                    if (screen_to_canvas(a, p, e->x, e->y, &cx, &cy) && p->comp_f) {
                        const float *fp = &p->comp_f[((size_t)cy * (size_t)p->cw + (size_t)cx) * 4u];
                        p->col_rgba[0] = cf(fp[0], 0.0f, 1.0f);
                        p->col_rgba[1] = cf(fp[1], 0.0f, 1.0f);
                        p->col_rgba[2] = cf(fp[2], 0.0f, 1.0f);
                        p->col_rgba[3] = cf(fp[3], 0.0f, 1.0f);
                        snprintf(p->status, sizeof(p->status), "Picker (%d,%d)", cx, cy);
                    }
                    continue;
                }
                if (e->button == 1) {
                    /* Top Bar clicks */
                    if (e->y < 36) {
                        if (ui_in_rect(e->x, e->y, 8, 6, 68, 24)) init_blank_canvas(p, 640, 480);
                        else if (ui_in_rect(e->x, e->y, 80, 6, 76, 24)) {
                            p->dlg_is_save = false;
                            ui_fdlg_open(&p->fdlg, false, "/home/user/Pictures", "",
                                         ".png|.jpg|.jpeg|.bmp|.tga|.gif|.webp|.hdr|.qoi|.psd|.ppm");
                        } else if (ui_in_rect(e->x, e->y, 160, 6, 84, 24)) {
                            p->dlg_is_save = true;
                            ui_fdlg_open(&p->fdlg, true, "/home/user/Pictures", "painting.png", "");
                        } else if (ui_in_rect(e->x, e->y, 248, 6, 76, 24)) do_undo(p);
                        else if (ui_in_rect(e->x, e->y, 328, 6, 48, 24)) p->view_zoom = cf((p->view_zoom > 0 ? p->view_zoom : 1.0f) * 0.8f, 0.1f, 8.0f);
                        else if (ui_in_rect(e->x, e->y, 380, 6, 48, 24)) p->view_zoom = cf((p->view_zoom > 0 ? p->view_zoom : 1.0f) * 1.25f, 0.1f, 8.0f);
                        else if (ui_in_rect(e->x, e->y, 432, 6, 44, 24)) { p->view_zoom = 1.0f; p->pan_x = p->pan_y = 0; }
                        else if (ui_in_rect(e->x, e->y, 480, 6, 82, 24)) p->bg_mode = (p->bg_mode + 1) % 3;
                        continue;
                    }
                    int ly = 38, rx = a->w - 208;
                    /* Left panel clicks */
                    if (e->x < 196) {
                        for (int t = 0; t < TOOL_COUNT; t++) {
                            if (ui_in_rect(e->x, e->y, 8 + (t & 1) * 92, ly + 24 + (t >> 1) * 26, 88, 23)) p->tool = t;
                        }
                        if (ui_in_rect(e->x, e->y, 100, ly + 102, 88, 23)) p->shape_fill = !p->shape_fill;
                        if (ui_in_rect(e->x, e->y, 8, ly + 132, 180, 20)) { p->drag_slider = 6; apply_slider(p, 6, (float)(e->x - 8) / 180.0f); }
                        if (ui_in_rect(e->x, e->y, 8, ly + 156, 180, 20)) { p->drag_slider = 7; apply_slider(p, 7, (float)(e->x - 8) / 180.0f); }
                        for (int s = 0; s < 12; s++) {
                            if (ui_in_rect(e->x, e->y, 8 + (s % 6) * 30, ly + 244 + (s / 6) * 20, 26, 16)) {
                                static const uint32_t sw[12] = {
                                    0xFFFFFFFFu,0xFF000000u,0xFFEF4444u,0xFFF97316u,0xFFFACC15u,0xFF22C55Eu,
                                    0xFF06B6D4u,0xFF3B82F6u,0xFFA855F7u,0xFFEC4899u,0x80FFFFFFu,0x00000000u
                                };
                                uint32_t c = sw[s];
                                p->col_rgba[0] = (float)((c >> 16) & 255) / 255.0f;
                                p->col_rgba[1] = (float)((c >> 8) & 255) / 255.0f;
                                p->col_rgba[2] = (float)(c & 255) / 255.0f;
                                p->col_rgba[3] = (float)((c >> 24) & 255) / 255.0f;
                            }
                        }
                        if (ui_in_rect(e->x, e->y, 8, ly + 290, 180, 18)) { p->drag_slider = 1; apply_slider(p, 1, (float)(e->x - 8) / 180.0f); }
                        if (ui_in_rect(e->x, e->y, 8, ly + 312, 180, 18)) { p->drag_slider = 2; apply_slider(p, 2, (float)(e->x - 8) / 180.0f); }
                        if (ui_in_rect(e->x, e->y, 8, ly + 334, 180, 18)) { p->drag_slider = 3; apply_slider(p, 3, (float)(e->x - 8) / 180.0f); }
                        if (ui_in_rect(e->x, e->y, 8, ly + 356, 180, 18)) { p->drag_slider = 4; apply_slider(p, 4, (float)(e->x - 8) / 180.0f); }
                        if (ui_in_rect(e->x, e->y, 8, ly + 378, 180, 18)) { p->drag_slider = 5; apply_slider(p, 5, (float)(e->x - 8) / 180.0f); }
                        continue;
                    }
                    /* Right panel clicks */
                    if (e->x >= rx) {
                        if (ui_in_rect(e->x, e->y, rx + 150, ly + 4, 22, 18) && p->layer_scroll > 0) {
                            p->layer_scroll--;
                        } else if (ui_in_rect(e->x, e->y, rx + 176, ly + 4, 22, 18) && p->layer_scroll + 4 < p->layer_count) {
                            p->layer_scroll++;
                        } else if (ui_in_rect(e->x, e->y, rx + 8, ly + 24, 46, 22)) {
                            if (ensure_layer_cap(p, p->layer_count + 1)) {
                                paint_layer_t *nl = &p->layers[p->layer_count];
                                char lnm[32];
                                snprintf(lnm, sizeof(lnm), "Layer %d", p->layer_count);
                                nl->name = ui_strdup(lnm);
                                nl->visible = true; nl->opacity = 1.0f; nl->blend = BLEND_NORMAL;
                                nl->img = ipo_imgf_create(p->cw, p->ch);
                                if (nl->img.rgba) {
                                    p->cur_layer = p->layer_count++;
                                    p->layer_scroll = 0;
                                    mark_dirty(p, 0, 0, p->cw, p->ch);
                                } else {
                                    free(nl->name); nl->name = NULL;
                                    ui_strlcpy(p->status, "Out of memory allocating layer", sizeof(p->status));
                                }
                            }
                        } else if (ui_in_rect(e->x, e->y, rx + 58, ly + 24, 46, 22) && p->layer_count > 1) {
                            free(p->layers[p->cur_layer].name);
                            p->layers[p->cur_layer].name = NULL;
                            ipo_imgf_free(&p->layers[p->cur_layer].img);
                            for (int k = p->cur_layer; k + 1 < p->layer_count; k++) p->layers[k] = p->layers[k + 1];
                            memset(&p->layers[--p->layer_count], 0, sizeof(paint_layer_t));
                            if (p->cur_layer >= p->layer_count) p->cur_layer = p->layer_count - 1;
                            if (p->layer_scroll > 0 && p->layer_scroll + 4 > p->layer_count) p->layer_scroll--;
                            mark_dirty(p, 0, 0, p->cw, p->ch);
                        } else if (ui_in_rect(e->x, e->y, rx + 108, ly + 24, 92, 22)) {
                            p->layers[p->cur_layer].blend = (p->layers[p->cur_layer].blend + 1) % BLEND_COUNT;
                            mark_dirty(p, 0, 0, p->cw, p->ch);
                        }
                        for (int ii = 0; ii < 4; ii++) {
                            int li = p->layer_count - 1 - p->layer_scroll - ii; if (li < 0) break;
                            int lry = ly + 50 + ii * 24;
                            if (ui_in_rect(e->x, e->y, rx + 8, lry, 192, 22)) {
                                if (e->x < rx + 34) {
                                    p->layers[li].visible = !p->layers[li].visible;
                                    mark_dirty(p, 0, 0, p->cw, p->ch);
                                } else {
                                    p->cur_layer = li;
                                }
                            }
                        }
                        if (ui_in_rect(e->x, e->y, rx + 8, ly + 150, 192, 18)) { p->drag_slider = 8; apply_slider(p, 8, (float)(e->x - (rx + 8)) / 192.0f); }
                        if (ui_in_rect(e->x, e->y, rx + 8, ly + 200, 192, 18)) { p->drag_slider = 12; apply_slider(p, 12, (float)(e->x - (rx + 8)) / 192.0f); }
                        if (ui_in_rect(e->x, e->y, rx + 8, ly + 222, 192, 18)) { p->drag_slider = 9; apply_slider(p, 9, (float)(e->x - (rx + 8)) / 192.0f); }
                        if (ui_in_rect(e->x, e->y, rx + 8, ly + 244, 192, 18)) { p->drag_slider = 10; apply_slider(p, 10, (float)(e->x - (rx + 8)) / 192.0f); }
                        if (ui_in_rect(e->x, e->y, rx + 8, ly + 266, 192, 18)) { p->drag_slider = 11; apply_slider(p, 11, (float)(e->x - (rx + 8)) / 192.0f); }
                        if (ui_in_rect(e->x, e->y, rx + 8, ly + 288, 192, 24)) apply_color_grade(p);
                        if (ui_in_rect(e->x, e->y, rx + 8, ly + 318, 92, 22)) apply_filter_3x3(p, false);
                        if (ui_in_rect(e->x, e->y, rx + 106, ly + 318, 94, 22)) apply_filter_3x3(p, true);
                        if (ui_in_rect(e->x, e->y, rx + 8, ly + 344, 92, 22)) apply_invert(p);
                        if (ui_in_rect(e->x, e->y, rx + 106, ly + 344, 94, 22)) transform_rot90(p);
                        if (ui_in_rect(e->x, e->y, rx + 8, ly + 370, 92, 22)) transform_flip(p, true);
                        if (ui_in_rect(e->x, e->y, rx + 106, ly + 370, 94, 22)) transform_flip(p, false);
                        continue;
                    }
                    /* Canvas Tool Trigger */
                    int cx = 0, cy = 0;
                    if (screen_to_canvas(a, p, e->x, e->y, &cx, &cy)) {
                        if (p->tool == TOOL_PICKER && p->comp_f) {
                            const float *fp = &p->comp_f[((size_t)cy * (size_t)p->cw + (size_t)cx) * 4u];
                            p->col_rgba[0] = cf(fp[0], 0.0f, 1.0f);
                            p->col_rgba[1] = cf(fp[1], 0.0f, 1.0f);
                            p->col_rgba[2] = cf(fp[2], 0.0f, 1.0f);
                            p->col_rgba[3] = cf(fp[3], 0.0f, 1.0f);
                        } else if (p->tool == TOOL_FILL) {
                            push_undo(p);
                            flood_fill(p, cx, cy);
                        } else if (p->tool == TOOL_BRUSH || p->tool == TOOL_ERASER) {
                            push_undo(p);
                            p->drawing = true; p->stroke_px = cx; p->stroke_py = cy;
                            dab_brush(p, (float)cx + 0.5f, (float)cy + 0.5f, p->tool == TOOL_ERASER);
                        } else {
                            push_undo(p);
                            p->drawing = true; p->shape_preview = true;
                            p->shape_x0 = p->shape_x1 = cx; p->shape_y0 = p->shape_y1 = cy;
                        }
                    }
                }
            } else if (e->type == UIEV_MOUSE_MOVE) {
                if (p->panning) {
                    p->pan_x = p->pan_ox0 + (e->x - p->pan_mx0);
                    p->pan_y = p->pan_oy0 + (e->y - p->pan_my0);
                } else if (p->drag_slider > 0) {
                    int rx = a->w - 208;
                    if (p->drag_slider <= 7) apply_slider(p, p->drag_slider, (float)(e->x - 8) / 180.0f);
                    else apply_slider(p, p->drag_slider, (float)(e->x - (rx + 8)) / 192.0f);
                } else if (p->drawing) {
                    int cx = 0, cy = 0;
                    if (screen_to_canvas(a, p, e->x, e->y, &cx, &cy)) {
                        if (p->tool == TOOL_BRUSH || p->tool == TOOL_ERASER) {
                            draw_stroke(p, p->stroke_px, p->stroke_py, cx, cy, p->tool == TOOL_ERASER);
                            p->stroke_px = cx; p->stroke_py = cy;
                        } else {
                            p->shape_x1 = cx; p->shape_y1 = cy;
                        }
                    }
                }
            } else if (e->type == UIEV_MOUSE_UP) {
                if (p->drawing && p->shape_preview) {
                    commit_shape(p);
                    p->shape_preview = false;
                }
                p->drawing = false;
                p->panning = false;
                p->drag_slider = 0;
            }
        }

        draw_paint_ui(a, p);
        ui_win_present(a);
        ui_yield();
    }

    for (int i = 0; i < p->layer_count; i++) { free(p->layers[i].name); ipo_imgf_free(&p->layers[i].img); }
    free(p->layers);
    free(p->cur_path);
    for (int i = 0; i < p->undo_count; i++) free(p->undo[i].rgba);
    free(p->undo);
    free(p->comp_argb);
    free(p->comp_f);
    ui_fdlg_free(&p->fdlg);
    free(p);
    ui_loc_free();
    ui_win_destroy(a);
    return 0;
}
