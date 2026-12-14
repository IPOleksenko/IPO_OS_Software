#include "ipo_app_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>

#include <driver/input/keyboard.h>
#include <driver/input/mouse.h>
#include <ipo/gfx.h>
#include <syscall.h>
#include <system/state.h>
#include <system/timer.h>
#include <vga.h>
#include <vga_gfx.h>

/* Built-in 8x16 Cyrillic & Typographic Glyphs matching Slate Shell */
static const uint8_t s_ui_cyr[70][16] = {
    {0x00,0x00,0x18,0x24,0x42,0x42,0x42,0x7E,0x42,0x42,0x42,0x42,0x42,0x00,0x00,0x00}, /* U+0410 */
    {0x00,0x00,0x7E,0x40,0x40,0x40,0x7C,0x42,0x42,0x42,0x42,0x42,0x7C,0x00,0x00,0x00}, /* U+0411 */
    {0x00,0x00,0x7C,0x42,0x42,0x42,0x7C,0x42,0x42,0x42,0x42,0x42,0x7C,0x00,0x00,0x00}, /* U+0412 */
    {0x00,0x00,0x7E,0x42,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x00,0x00,0x00}, /* U+0413 */
    {0x00,0x00,0x1E,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x7F,0x41,0x41,0x00,0x00}, /* U+0414 */
    {0x00,0x00,0x7E,0x40,0x40,0x40,0x7C,0x40,0x40,0x40,0x40,0x40,0x7E,0x00,0x00,0x00}, /* U+0415 */
    {0x00,0x00,0x92,0x92,0x54,0x54,0x38,0x38,0x54,0x54,0x92,0x92,0x92,0x00,0x00,0x00}, /* U+0416 */
    {0x00,0x00,0x3C,0x42,0x42,0x02,0x1C,0x02,0x02,0x42,0x42,0x42,0x3C,0x00,0x00,0x00}, /* U+0417 */
    {0x00,0x00,0x42,0x42,0x42,0x46,0x4A,0x52,0x62,0x42,0x42,0x42,0x42,0x00,0x00,0x00}, /* U+0418 */
    {0x00,0x18,0x00,0x42,0x42,0x46,0x4A,0x52,0x62,0x42,0x42,0x42,0x42,0x00,0x00,0x00}, /* U+0419 */
    {0x00,0x00,0x42,0x44,0x48,0x50,0x60,0x50,0x48,0x44,0x42,0x42,0x42,0x00,0x00,0x00}, /* U+041A */
    {0x00,0x00,0x1E,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x42,0x82,0x00,0x00,0x00}, /* U+041B */
    {0x00,0x00,0x42,0x66,0x66,0x5A,0x5A,0x42,0x42,0x42,0x42,0x42,0x42,0x00,0x00,0x00}, /* U+041C */
    {0x00,0x00,0x42,0x42,0x42,0x42,0x7E,0x42,0x42,0x42,0x42,0x42,0x42,0x00,0x00,0x00}, /* U+041D */
    {0x00,0x00,0x3C,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x3C,0x00,0x00,0x00}, /* U+041E */
    {0x00,0x00,0x7E,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x00,0x00,0x00}, /* U+041F */
    {0x00,0x00,0x7C,0x42,0x42,0x42,0x42,0x7C,0x40,0x40,0x40,0x40,0x40,0x00,0x00,0x00}, /* U+0420 */
    {0x00,0x00,0x3C,0x42,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x42,0x3C,0x00,0x00,0x00}, /* U+0421 */
    {0x00,0x00,0xFE,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x00,0x00,0x00}, /* U+0422 */
    {0x00,0x00,0x42,0x42,0x42,0x42,0x24,0x18,0x08,0x08,0x10,0x20,0x40,0x00,0x00,0x00}, /* U+0423 */
    {0x00,0x00,0x18,0x7E,0x5A,0x99,0x99,0x99,0x99,0x5A,0x7E,0x18,0x18,0x00,0x00,0x00}, /* U+0424 */
    {0x00,0x00,0x42,0x42,0x24,0x24,0x18,0x18,0x24,0x24,0x42,0x42,0x42,0x00,0x00,0x00}, /* U+0425 */
    {0x00,0x00,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x7F,0x01,0x01,0x00,0x00}, /* U+0426 */
    {0x00,0x00,0x42,0x42,0x42,0x42,0x42,0x3E,0x02,0x02,0x02,0x02,0x02,0x00,0x00,0x00}, /* U+0427 */
    {0x00,0x00,0x92,0x92,0x92,0x92,0x92,0x92,0x92,0x92,0x92,0x92,0xFE,0x00,0x00,0x00}, /* U+0428 */
    {0x00,0x00,0x92,0x92,0x92,0x92,0x92,0x92,0x92,0x92,0x92,0xFF,0x01,0x01,0x00,0x00}, /* U+0429 */
    {0x00,0x00,0xE0,0x20,0x20,0x20,0x3C,0x22,0x22,0x22,0x22,0x22,0x3C,0x00,0x00,0x00}, /* U+042A */
    {0x00,0x00,0x82,0x82,0x82,0x82,0xE2,0x92,0x92,0x92,0x92,0x92,0xE2,0x00,0x00,0x00}, /* U+042B */
    {0x00,0x00,0x40,0x40,0x40,0x40,0x7C,0x42,0x42,0x42,0x42,0x42,0x7C,0x00,0x00,0x00}, /* U+042C */
    {0x00,0x00,0x3C,0x42,0x02,0x02,0x1E,0x02,0x02,0x02,0x42,0x42,0x3C,0x00,0x00,0x00}, /* U+042D */
    {0x00,0x00,0x8C,0x92,0x92,0x92,0xF2,0x92,0x92,0x92,0x92,0x92,0x8C,0x00,0x00,0x00}, /* U+042E */
    {0x00,0x00,0x3E,0x42,0x42,0x42,0x3E,0x12,0x22,0x42,0x42,0x42,0x42,0x00,0x00,0x00}, /* U+042F */
    {0x00,0x00,0x00,0x00,0x00,0x3C,0x02,0x02,0x3E,0x42,0x42,0x46,0x3A,0x00,0x00,0x00}, /* U+0430 */
    {0x00,0x00,0x0C,0x30,0x40,0x40,0x7C,0x42,0x42,0x42,0x42,0x42,0x3C,0x00,0x00,0x00}, /* U+0431 */
    {0x00,0x00,0x00,0x00,0x00,0x7C,0x42,0x42,0x7C,0x42,0x42,0x42,0x7C,0x00,0x00,0x00}, /* U+0432 */
    {0x00,0x00,0x00,0x00,0x00,0x7E,0x42,0x40,0x40,0x40,0x40,0x40,0x40,0x00,0x00,0x00}, /* U+0433 */
    {0x00,0x00,0x00,0x00,0x00,0x1E,0x22,0x22,0x22,0x22,0x22,0x7F,0x41,0x41,0x00,0x00}, /* U+0434 */
    {0x00,0x00,0x00,0x00,0x00,0x3C,0x42,0x42,0x7E,0x40,0x40,0x42,0x3C,0x00,0x00,0x00}, /* U+0435 */
    {0x00,0x00,0x00,0x00,0x00,0x92,0x54,0x38,0x38,0x54,0x92,0x92,0x92,0x00,0x00,0x00}, /* U+0436 */
    {0x00,0x00,0x00,0x00,0x00,0x3C,0x42,0x02,0x1C,0x02,0x42,0x42,0x3C,0x00,0x00,0x00}, /* U+0437 */
    {0x00,0x00,0x00,0x00,0x00,0x42,0x42,0x46,0x4A,0x52,0x62,0x42,0x42,0x00,0x00,0x00}, /* U+0438 */
    {0x00,0x00,0x18,0x00,0x00,0x42,0x42,0x46,0x4A,0x52,0x62,0x42,0x42,0x00,0x00,0x00}, /* U+0439 */
    {0x00,0x00,0x00,0x00,0x00,0x42,0x44,0x48,0x70,0x48,0x44,0x42,0x42,0x00,0x00,0x00}, /* U+043A */
    {0x00,0x00,0x00,0x00,0x00,0x1E,0x22,0x22,0x22,0x22,0x22,0x42,0x82,0x00,0x00,0x00}, /* U+043B */
    {0x00,0x00,0x00,0x00,0x00,0x42,0x66,0x5A,0x42,0x42,0x42,0x42,0x42,0x00,0x00,0x00}, /* U+043C */
    {0x00,0x00,0x00,0x00,0x00,0x42,0x42,0x42,0x7E,0x42,0x42,0x42,0x42,0x00,0x00,0x00}, /* U+043D */
    {0x00,0x00,0x00,0x00,0x00,0x3C,0x42,0x42,0x42,0x42,0x42,0x42,0x3C,0x00,0x00,0x00}, /* U+043E */
    {0x00,0x00,0x00,0x00,0x00,0x7E,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x00,0x00,0x00}, /* U+043F */
    {0x00,0x00,0x00,0x00,0x00,0x7C,0x42,0x42,0x42,0x42,0x42,0x7C,0x40,0x40,0x40,0x00}, /* U+0440 */
    {0x00,0x00,0x00,0x00,0x00,0x3C,0x42,0x40,0x40,0x40,0x40,0x42,0x3C,0x00,0x00,0x00}, /* U+0441 */
    {0x00,0x00,0x00,0x00,0x00,0xFE,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x00,0x00,0x00}, /* U+0442 */
    {0x00,0x00,0x00,0x00,0x00,0x42,0x42,0x42,0x42,0x24,0x1C,0x04,0x08,0x30,0x00,0x00}, /* U+0443 */
    {0x00,0x00,0x00,0x10,0x10,0x7C,0x92,0x92,0x92,0x92,0x92,0x7C,0x10,0x10,0x10,0x00}, /* U+0444 */
    {0x00,0x00,0x00,0x00,0x00,0x42,0x42,0x24,0x18,0x18,0x24,0x42,0x42,0x00,0x00,0x00}, /* U+0445 */
    {0x00,0x00,0x00,0x00,0x00,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x7F,0x01,0x01,0x00}, /* U+0446 */
    {0x00,0x00,0x00,0x00,0x00,0x42,0x42,0x42,0x42,0x3E,0x02,0x02,0x02,0x00,0x00,0x00}, /* U+0447 */
    {0x00,0x00,0x00,0x00,0x00,0x92,0x92,0x92,0x92,0x92,0x92,0x92,0xFE,0x00,0x00,0x00}, /* U+0448 */
    {0x00,0x00,0x00,0x00,0x00,0x92,0x92,0x92,0x92,0x92,0x92,0x92,0xFF,0x01,0x01,0x00}, /* U+0449 */
    {0x00,0x00,0x00,0x00,0x00,0xE0,0x20,0x20,0x3C,0x22,0x22,0x22,0x3C,0x00,0x00,0x00}, /* U+044A */
    {0x00,0x00,0x00,0x00,0x00,0x82,0x82,0x82,0xE2,0x92,0x92,0x92,0xE2,0x00,0x00,0x00}, /* U+044B */
    {0x00,0x00,0x00,0x00,0x00,0x40,0x40,0x40,0x7C,0x42,0x42,0x42,0x7C,0x00,0x00,0x00}, /* U+044C */
    {0x00,0x00,0x00,0x00,0x00,0x3C,0x42,0x02,0x1E,0x02,0x42,0x42,0x3C,0x00,0x00,0x00}, /* U+044D */
    {0x00,0x00,0x00,0x00,0x00,0x8C,0x92,0x92,0xF2,0x92,0x92,0x92,0x8C,0x00,0x00,0x00}, /* U+044E */
    {0x00,0x00,0x00,0x00,0x00,0x3E,0x42,0x42,0x3E,0x12,0x22,0x42,0x42,0x00,0x00,0x00}, /* U+044F */
    {0x24,0x00,0x7E,0x40,0x40,0x40,0x7C,0x40,0x40,0x40,0x40,0x40,0x7E,0x00,0x00,0x00}, /* U+0401 */
    {0x00,0x24,0x00,0x00,0x00,0x3C,0x42,0x42,0x7E,0x40,0x40,0x42,0x3C,0x00,0x00,0x00}, /* U+0451 */
    {0x00,0x00,0x00,0x00,0x00,0x12,0x24,0x48,0x24,0x12,0x00,0x00,0x00,0x00,0x00,0x00}, /* « */
    {0x00,0x00,0x00,0x00,0x00,0x48,0x24,0x12,0x24,0x48,0x00,0x00,0x00,0x00,0x00,0x00}, /* » */
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, /* — */
    {0x00,0x00,0x42,0x62,0x52,0x4A,0x46,0x42,0x00,0x0E,0x0A,0x0E,0x00,0x00,0x00,0x00}  /* № */
};

typedef struct { char *k; char *v; } ui_loc_kv_t;
static ui_loc_kv_t *s_ui_loc = NULL;
static int s_ui_loc_n = 0, s_ui_loc_cap = 0;

void ui_loc_free(void) {
    for (int i = 0; i < s_ui_loc_n; i++) { free(s_ui_loc[i].k); free(s_ui_loc[i].v); }
    free(s_ui_loc);
    s_ui_loc = NULL; s_ui_loc_n = 0; s_ui_loc_cap = 0;
}

static int cmp_ui_loc(const void *a, const void *b) {
    return strcmp(((const ui_loc_kv_t *)a)->k, ((const ui_loc_kv_t *)b)->k);
}

static char *ui_read_line_dyn(FILE *fp) {
    if (!fp) return NULL;
    size_t cap = 128u, len = 0u;
    char *buf = (char *)malloc(cap);
    if (!buf) return NULL;
    int ch;
    while ((ch = fgetc(fp)) != EOF) {
        if (len + 2u >= cap) {
            size_t nc = cap * 2u;
            char *nb = (char *)realloc(buf, nc);
            if (!nb) { free(buf); return NULL; }
            buf = nb; cap = nc;
        }
        buf[len++] = (char)ch;
        if (ch == '\n') break;
    }
    if (len == 0u && ch == EOF) { free(buf); return NULL; }
    buf[len] = '\0';
    return buf;
}

void ui_loc_load(void) {
    ui_loc_free();
    char *code = ui_strdup("en");
    FILE *cf = fopen("/system/config/desktop.cfg", "rb");
    if (cf) {
        char *ln;
        while ((ln = ui_read_line_dyn(cf)) != NULL) {
            if (strncmp(ln, "LOCALE=", 7) == 0) {
                char *v = ln + 7;
                size_t l = strlen(v);
                while (l > 0u && (v[l - 1u] == '\n' || v[l - 1u] == '\r' || v[l - 1u] == ' ')) v[--l] = '\0';
                if (v[0]) (void)ui_str_set(&code, v);
                free(ln);
                break;
            }
            free(ln);
        }
        fclose(cf);
    }
    const char *use_code = (code && code[0]) ? code : "en";
    size_t plen = 16u + strlen(use_code) + 8u;
    char *path = (char *)malloc(plen);
    FILE *lf = NULL;
    if (path) {
        snprintf(path, plen, "/system/locale/%s.lng", use_code);
        lf = fopen(path, "rb");
        free(path);
    }
    free(code);
    if (!lf) return;
    char *line;
    while ((line = ui_read_line_dyn(lf)) != NULL) {
        size_t l = strlen(line);
        while (l > 0u && (line[l - 1u] == '\n' || line[l - 1u] == '\r')) line[--l] = '\0';
        if (l >= 3u && line[0] != '#') {
            char *eq = strchr(line, '=');
            if (eq && eq != line) {
                *eq = '\0';
                if (s_ui_loc_n >= s_ui_loc_cap) {
                    int nc = s_ui_loc_cap > 0 ? s_ui_loc_cap * 2 : 64;
                    ui_loc_kv_t *nv = (ui_loc_kv_t *)realloc(s_ui_loc, (size_t)nc * sizeof(ui_loc_kv_t));
                    if (!nv) { free(line); break; }
                    s_ui_loc = nv; s_ui_loc_cap = nc;
                }
                char *ks = ui_strdup(line), *vs = ui_strdup(eq + 1);
                if (!ks || !vs) { free(ks); free(vs); free(line); break; }
                s_ui_loc[s_ui_loc_n].k = ks;
                s_ui_loc[s_ui_loc_n].v = vs;
                s_ui_loc_n++;
            }
        }
        free(line);
    }
    fclose(lf);
    if (s_ui_loc_n > 1) qsort(s_ui_loc, (size_t)s_ui_loc_n, sizeof(ui_loc_kv_t), cmp_ui_loc);
}

const char *ui_tr(const char *key, const char *en_fallback) {
    if (!key || !s_ui_loc || s_ui_loc_n <= 0) return en_fallback ? en_fallback : "";
    int lo = 0, hi = s_ui_loc_n - 1;
    while (lo <= hi) {
        int m = lo + (hi - lo) / 2;
        int c = strcmp(s_ui_loc[m].k, key);
        if (c == 0) return s_ui_loc[m].v;
        if (c < 0) lo = m + 1; else hi = m - 1;
    }
    return en_fallback ? en_fallback : "";
}

void ui_strlcpy(char *dst, const char *src, size_t cap) {
    if (!dst || cap == 0u) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1u;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

char *ui_strdup(const char *src) {
    size_t n = strlen(src ? src : "");
    char *p = (char *)malloc(n + 1u);
    if (p) memcpy(p, src ? src : "", n + 1u);
    return p;
}

bool ui_str_set(char **dst, const char *src) {
    if (!dst) return false;
    const char *s = src ? src : "";
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1u);
    if (!p) return false;
    memcpy(p, s, n + 1u);
    free(*dst);
    *dst = p;
    return true;
}

char *ui_path_join(const char *dir, const char *name) {
    const char *d = (dir && dir[0]) ? dir : "/";
    const char *nm = name ? name : "";
    if (nm[0] == '/') return ui_strdup(nm);
    size_t dl = strlen(d), nl = strlen(nm);
    bool slash_end = (dl > 0u && d[dl - 1u] == '/');
    char *out = (char *)malloc(dl + nl + 3u);
    if (!out) return NULL;
    memcpy(out, d, dl);
    size_t pos = dl;
    if (!slash_end && nl > 0u) out[pos++] = '/';
    memcpy(out + pos, nm, nl);
    out[pos + nl] = '\0';
    return out;
}

const char *ui_path_basename(const char *path) {
    if (!path || !path[0]) return "";
    const char *sl = strrchr(path, '/');
    return (sl && sl[1]) ? (sl + 1) : path;
}

uint32_t ui_millis(void) { return timer_millis(); }
void ui_yield(void) { (void)ipo_syscall(IPO_SYSCALL_PROCESS_YIELD, 0u, NULL); }

static bool ensure_fb_size(ipo_app_win_t *a, int nw, int nh) {
    if (nw < 160) nw = 160;
    if (nh < 120) nh = 120;
    if (a->fb && a->w == nw && a->h == nh) return true;
    size_t px = (size_t)nw * (size_t)nh;
    uint32_t *nf = (uint32_t *)realloc(a->fb, px * sizeof(uint32_t));
    if (!nf) return false;
    a->fb = nf;
    uint32_t *np = (uint32_t *)realloc(a->prev_fb, px * sizeof(uint32_t));
    if (np) {
        a->prev_fb = np;
        memset(a->prev_fb, 0, px * sizeof(uint32_t));
    }
    a->w = nw;
    a->h = nh;
    a->force_full_blit = true;
    return true;
}

ipo_app_win_t *ui_win_create(const char *title, int pref_w, int pref_h) {
    (void)ipo_gfx_ensure_hd_mode(1280u, 720u);
    int sw = 1280, sh = 720;
    wm_get_screen_bounds(&sw, &sh);
    if (sw < 320 || sh < 200) {
        ipo_gfx_caps_t caps;
        memset(&caps, 0, sizeof(caps));
        caps.struct_size = (uint32_t)sizeof(caps);
        if (ipo_gfx_get_caps(&caps) == 0 && caps.active_width >= 320u) {
            sw = (int)caps.active_width;
            sh = (int)caps.active_height;
        }
    }

    int ww = pref_w, wh = pref_h;
    if (ww > sw - 40) ww = sw - 40;
    if (wh > sh - 80) wh = sh - 80;
    if (ww < 300) ww = 300;
    if (wh < 200) wh = 200;

    wm_window_options_t opt = WM_WINDOW_OPTIONS_DEFAULT;
    opt.title = title ? title : "IPO_OS App";
    opt.w = (uint16_t)ww;
    opt.h = (uint16_t)wh;
    opt.x = (int16_t)((sw - ww) / 2);
    opt.y = (int16_t)(36 + (sh - 76 - wh) / 2);
    if (opt.y < 30) opt.y = 30;
    opt.decor_style = WM_DECOR_DEFAULT;
    opt.fullscreen = false;
    opt.bg_color = 0;

    ipo_app_win_t *a = (ipo_app_win_t *)calloc(1, sizeof(ipo_app_win_t));
    if (!a) return NULL;

    a->win = wm_create_window(&opt);
    if (!a->win) {
        a->direct_gfx = true;
        ww = sw; wh = sh;
        keyboard_set_app_input_mode(true);
        keyboard_flush_app_queue();
    } else {
        ww = (int)a->win->w;
        wh = (int)a->win->h;
    }

    if (!ensure_fb_size(a, ww, wh)) {
        ui_win_destroy(a);
        return NULL;
    }
    ui_loc_load();
    a->running = true;
    a->fps_window_ms = ui_millis();
    return a;
}

void ui_win_destroy(ipo_app_win_t *a) {
    if (!a) return;
    ui_loc_free();
    free(a->fb);
    free(a->prev_fb);
    if (a->win && wm_is_window_valid(a->win)) {
        wm_destroy_window(a->win);
    } else if (a->direct_gfx) {
        keyboard_set_app_input_mode(false);
        vga_set_mode_text();
    }
    free(a);
}

void ui_win_toggle_fullscreen(ipo_app_win_t *a) {
    if (!a || !a->win || !wm_is_window_valid(a->win)) return;
    wm_set_fullscreen(a->win, !a->win->fullscreen);
    ensure_fb_size(a, (int)a->win->w, (int)a->win->h);
    a->force_full_blit = true;
}

static char scancode_ascii(uint8_t sc, bool e0, bool shift) {
    if (e0) {
        if (sc == 0x35u) return '/';
        return 0;
    }
    static const char norm[64] = {
        0, 27, '1','2','3','4','5','6','7','8','9','0','-','=', '\b', '\t',
        'q','w','e','r','t','y','u','i','o','p','[',']', '\n', 0, 'a','s',
        'd','f','g','h','j','k','l',';','\'','`', 0, '\\','z','x','c','v',
        'b','n','m',',','.','/', 0, '*', 0, ' ', 0, 0, 0, 0, 0, 0
    };
    static const char sh[64] = {
        0, 27, '!','@','#','$','%','^','&','*','(',')','_','+', '\b', '\t',
        'Q','W','E','R','T','Y','U','I','O','P','{','}', '\n', 0, 'A','S',
        'D','F','G','H','J','K','L',':','"','~', 0, '|','Z','X','C','V',
        'B','N','M','<','>','?', 0, '*', 0, ' ', 0, 0, 0, 0, 0, 0
    };
    return (sc < 64u) ? (shift ? sh[sc] : norm[sc]) : 0;
}

static int decode_uik(uint8_t sc, bool e0) {
    if (sc == 0x01u && !e0) return UIK_ESC;
    if (sc == 0x1Cu) return UIK_ENTER;
    if (sc == 0x0Fu && !e0) return UIK_TAB;
    if (sc == 0x0Eu && !e0) return UIK_BKSP;
    if (sc == 0x39u && !e0) return UIK_SPACE;
    if (sc == 0x53u) return UIK_DEL;
    if (sc == 0x4Bu) return UIK_LEFT;
    if (sc == 0x4Du) return UIK_RIGHT;
    if (sc == 0x48u) return UIK_UP;
    if (sc == 0x50u) return UIK_DOWN;
    if (sc == 0x47u) return UIK_HOME;
    if (sc == 0x4Fu) return UIK_END;
    if (sc == 0x49u) return UIK_PGUP;
    if (sc == 0x51u) return UIK_PGDN;
    if (sc == 0x3Bu && !e0) return UIK_F1;
    if (sc == 0x3Cu && !e0) return UIK_F2;
    if (sc == 0x3Fu && !e0) return UIK_F5;
    if (sc == 0x57u && !e0) return UIK_F11;
    return UIK_NONE;
}

static int push_key(ipo_app_win_t *a, ui_event_t *out, int cnt, int max_ev,
                    uint8_t sc, bool e0, bool pressed) {
    if (sc == 0x2Au || sc == 0x36u) { a->shift = pressed; return cnt; }
    if (sc == 0x1Du) { a->ctrl = pressed; return cnt; }
    if (sc == 0x38u) { a->alt = pressed; return cnt; }
    if (cnt >= max_ev) return cnt;
    ui_event_t *e = &out[cnt++];
    memset(e, 0, sizeof(*e));
    e->type = pressed ? UIEV_KEY_DOWN : UIEV_KEY_UP;
    e->key = decode_uik(sc, e0);
    e->ch = scancode_ascii(sc, e0, a->shift);
    e->ctrl = a->ctrl; e->shift = a->shift; e->alt = a->alt;
    e->x = a->mx; e->y = a->my;
    if (pressed && e->key == UIK_F11) ui_win_toggle_fullscreen(a);
    return cnt;
}

static void clamp_pt(const ipo_app_win_t *a, int lx, int ly, int *ox, int *oy) {
    if (lx < 0) lx = 0;
    if (ly < 0) ly = 0;
    if (lx >= a->w) lx = a->w - 1;
    if (ly >= a->h) ly = a->h - 1;
    *ox = lx; *oy = ly;
}

int ui_win_poll(ipo_app_win_t *a, ui_event_t *out, int max_ev) {
    if (!a || !out || max_ev <= 0) return 0;
    int cnt = 0;

    if (a->win) {
        if (!wm_is_window_valid(a->win) || !wm_session_active() || system_is_interrupted()) {
            a->running = false;
            out[0].type = UIEV_QUIT;
            return 1;
        }
        if ((int)a->win->w != a->w || (int)a->win->h != a->h) {
            if (ensure_fb_size(a, (int)a->win->w, (int)a->win->h) && cnt < max_ev) {
                memset(&out[cnt], 0, sizeof(ui_event_t));
                out[cnt].type = UIEV_RESIZE;
                out[cnt].x = a->w;
                out[cnt].y = a->h;
                cnt++;
            }
        }
        wm_event_t we;
        while (cnt < max_ev && wm_poll_event(a->win, &we)) {
            if (we.type == WM_EVENT_CLOSE) {
                a->running = false;
                memset(&out[cnt], 0, sizeof(ui_event_t));
                out[cnt++].type = UIEV_QUIT;
                return cnt;
            } else if (we.type == WM_EVENT_KEY_EXT) {
                a->saw_ext_key = true;
                bool rel = (we.data & 0x80000000u) != 0u;
                uint32_t kc = we.data & 0x7FFFFFFFu;
                bool e0 = ((kc & 0xFF00u) == 0xE000u);
                cnt = push_key(a, out, cnt, max_ev, (uint8_t)(kc & 0x7Fu), e0, !rel);
            } else if (we.type == WM_EVENT_KEY_DOWN || we.type == WM_EVENT_KEY_UP) {
                if (!a->saw_ext_key) {
                    uint8_t raw = (uint8_t)(we.data & 0xFFu);
                    if (raw == 0xE0u) { a->e0_latch = true; continue; }
                    bool rel = (we.type == WM_EVENT_KEY_UP) || ((raw & 0x80u) != 0u);
                    cnt = push_key(a, out, cnt, max_ev, raw & 0x7Fu, a->e0_latch, !rel);
                    a->e0_latch = false;
                }
            } else if (we.type == WM_EVENT_MOUSE_MOVE || we.type == WM_EVENT_CLICK ||
                       we.type == WM_EVENT_MOUSE_UP || we.type == WM_EVENT_MOUSE_RIGHT_DOWN ||
                       we.type == WM_EVENT_MOUSE_RIGHT_UP || we.type == WM_EVENT_MOUSE_MIDDLE_DOWN ||
                       we.type == WM_EVENT_MOUSE_MIDDLE_UP) {
                int lx = (int)(int16_t)((we.data >> 16) & 0xFFFFu);
                int ly = (int)(int16_t)(we.data & 0xFFFFu);
                clamp_pt(a, lx, ly, &a->mx, &a->my);
                ui_event_t *e = &out[cnt++];
                memset(e, 0, sizeof(*e));
                e->x = a->mx; e->y = a->my;
                e->ctrl = a->ctrl; e->shift = a->shift; e->alt = a->alt;
                if (we.type == WM_EVENT_MOUSE_MOVE) e->type = UIEV_MOUSE_MOVE;
                else if (we.type == WM_EVENT_CLICK) { e->type = UIEV_MOUSE_DOWN; e->button = 1; a->mbtns |= 1u; }
                else if (we.type == WM_EVENT_MOUSE_UP) { e->type = UIEV_MOUSE_UP; e->button = 1; a->mbtns &= ~1u; }
                else if (we.type == WM_EVENT_MOUSE_RIGHT_DOWN) { e->type = UIEV_MOUSE_DOWN; e->button = 2; a->mbtns |= 2u; }
                else if (we.type == WM_EVENT_MOUSE_RIGHT_UP) { e->type = UIEV_MOUSE_UP; e->button = 2; a->mbtns &= ~2u; }
                else if (we.type == WM_EVENT_MOUSE_MIDDLE_DOWN) { e->type = UIEV_MOUSE_DOWN; e->button = 3; a->mbtns |= 4u; }
                else { e->type = UIEV_MOUSE_UP; e->button = 3; a->mbtns &= ~4u; }
            } else if (we.type == WM_EVENT_MOUSE_WHEEL) {
                ui_event_t *e = &out[cnt++];
                memset(e, 0, sizeof(*e));
                e->type = UIEV_MOUSE_WHEEL;
                e->dz = (int)(int32_t)we.data;
                e->x = a->mx; e->y = a->my;
            }
        }
        /* Keep floating drag cursor synced continuously */
        mouse_state_t ms; memset(&ms, 0, sizeof(ms)); mouse_get_state(&ms);
        int cur_lx = (int)ms.x - (int)a->win->x;
        int cur_ly = (int)ms.y - (int)a->win->y;
        clamp_pt(a, cur_lx, cur_ly, &a->mx, &a->my);
    } else if (a->direct_gfx) {
        if (system_is_interrupted()) { a->running = false; out[0].type = UIEV_QUIT; return 1; }
        keyboard_poll();
        uint8_t raw;
        while (cnt < max_ev && (raw = keyboard_get_scancode()) != 0u) {
            if (raw == 0xE0u) { a->e0_latch = true; continue; }
            bool rel = (raw & 0x80u) != 0u;
            cnt = push_key(a, out, cnt, max_ev, raw & 0x7Fu, a->e0_latch, !rel);
            a->e0_latch = false;
        }
        mouse_state_t ms; memset(&ms, 0, sizeof(ms)); mouse_get_state(&ms);
        int nx = (int)ms.x, ny = (int)ms.y;
        clamp_pt(a, nx, ny, &nx, &ny);
        if ((nx != a->mx || ny != a->my) && cnt < max_ev) {
            ui_event_t *e = &out[cnt++]; memset(e, 0, sizeof(*e));
            e->type = UIEV_MOUSE_MOVE; e->x = nx; e->y = ny;
        }
        a->mx = nx; a->my = ny;
        uint32_t nb = (ms.left_button ? 1u : 0u) | (ms.right_button ? 2u : 0u);
        for (int b = 0; b < 2 && cnt < max_ev; b++) {
            uint32_t bit = (1u << b);
            if ((nb & bit) != (a->mbtns & bit)) {
                ui_event_t *e = &out[cnt++]; memset(e, 0, sizeof(*e));
                e->type = (nb & bit) ? UIEV_MOUSE_DOWN : UIEV_MOUSE_UP;
                e->button = b + 1; e->x = a->mx; e->y = a->my;
            }
        }
        a->mbtns = nb;
    }
    return cnt;
}

void ui_win_present(ipo_app_win_t *a) {
    if (!a || !a->fb) return;
    int x0 = 0, y0 = 0, x1 = a->w - 1, y1 = a->h - 1;
    if (!a->force_full_blit && a->prev_fb) {
        x0 = a->w; y0 = a->h; x1 = -1; y1 = -1;
        for (int y = 0; y < a->h; y++) {
            const uint32_t *src = a->fb + (size_t)y * (size_t)a->w;
            uint32_t *dst = a->prev_fb + (size_t)y * (size_t)a->w;
            int rmin = -1, rmax = -1;
            for (int x = 0; x < a->w; x++) {
                uint32_t c = src[x] | 0xFF000000u;
                if (dst[x] != c) {
                    dst[x] = c;
                    if (rmin < 0) rmin = x;
                    rmax = x;
                }
            }
            if (rmin >= 0) {
                if (rmin < x0) x0 = rmin;
                if (rmax > x1) x1 = rmax;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
            }
        }
        if (y1 < y0) {
            if (a->win && wm_is_window_valid(a->win)) wm_compositor_tick();
            goto track_fps;
        }
    } else if (a->prev_fb) {
        size_t total = (size_t)a->w * (size_t)a->h;
        for (size_t i = 0; i < total; i++) a->prev_fb[i] = a->fb[i] | 0xFF000000u;
    }
    a->force_full_blit = false;

    ipo_gfx_surface_desc_t surf;
    memset(&surf, 0, sizeof(surf));
    surf.struct_size = (uint32_t)sizeof(surf);
    surf.width = (uint32_t)a->w;
    surf.height = (uint32_t)a->h;
    surf.stride_bytes = (uint32_t)a->w * 4u;
    surf.format_id = IPO_COLOR_FMT_XRGB8888;
    surf.exposure = 1.0;
    surf.pixels = a->prev_fb ? a->prev_fb : a->fb;
    surf.dst_x = (uint32_t)x0;
    surf.dst_y = (uint32_t)y0;
    surf.dst_w = (uint32_t)(x1 - x0 + 1);
    surf.dst_h = (uint32_t)(y1 - y0 + 1);

    if (a->win && wm_is_window_valid(a->win)) (void)ipo_gfx_present_window(a->win, &surf);
    else if (a->direct_gfx) (void)ipo_gfx_present_screen(&surf);

track_fps:
    a->fps_frames++;
    uint32_t now = ui_millis();
    uint32_t el = now - a->fps_window_ms;
    if (el >= 500u) {
        a->fps_val = (a->fps_frames * 1000u) / el;
        a->fps_frames = 0u;
        a->fps_window_ms = now;
    }
}

bool ui_is_double_click(ipo_app_win_t *a, int x, int y) {
    uint32_t now = ui_millis();
    int dx = x - a->last_click_x, dy = y - a->last_click_y;
    bool dbl = ((now - a->last_click_ms) < 400u && dx >= -6 && dx <= 6 && dy >= -6 && dy <= 6);
    a->last_click_ms = now;
    a->last_click_x = x;
    a->last_click_y = y;
    return dbl;
}

void ui_rect_clip(uint32_t *fb, int fw, int fh, int x, int y, int w, int h, uint32_t col,
                  int cx0, int cy0, int cx1, int cy1) {
    if (!fb || w <= 0 || h <= 0) return;
    if (x < cx0) { w -= (cx0 - x); x = cx0; }
    if (y < cy0) { h -= (cy0 - y); y = cy0; }
    if (x + w > cx1) w = cx1 - x;
    if (y + h > cy1) h = cy1 - y;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > fw) w = fw - x;
    if (y + h > fh) h = fh - y;
    if (w <= 0 || h <= 0) return;
    col |= 0xFF000000u;
    for (int ry = y; ry < y + h; ry++) {
        uint32_t *row = fb + (size_t)ry * (size_t)fw;
        for (int rx = x; rx < x + w; rx++) row[rx] = col;
    }
}

void ui_rect(ipo_app_win_t *a, int x, int y, int w, int h, uint32_t col) {
    if (a) ui_rect_clip(a->fb, a->w, a->h, x, y, w, h, col, 0, 0, a->w, a->h);
}

void ui_frame(ipo_app_win_t *a, int x, int y, int w, int h, uint32_t fill, uint32_t border) {
    if (!a || w < 2 || h < 2) return;
    ui_rect(a, x + 1, y + 1, w - 2, h - 2, fill);
    ui_rect(a, x + 1, y, w - 2, 1, border);
    ui_rect(a, x + 1, y + h - 1, w - 2, 1, border);
    ui_rect(a, x, y + 1, 1, h - 2, border);
    ui_rect(a, x + w - 1, y + 1, 1, h - 2, border);
}

static const uint8_t *lookup_glyph(uint32_t cp) {
    if (cp >= 0x20u && cp <= 0x7Eu) return vga_default_font_get_glyph((uint8_t)cp);
    if (cp >= 0x0410u && cp <= 0x044Fu) return s_ui_cyr[cp - 0x0410u];
    if (cp == 0x0401u) return s_ui_cyr[64];
    if (cp == 0x0451u) return s_ui_cyr[65];
    if (cp == 0x00ABu) return s_ui_cyr[66];
    if (cp == 0x00BBu) return s_ui_cyr[67];
    if (cp == 0x2014u || cp == 0x2013u) return s_ui_cyr[68];
    if (cp == 0x2116u) return s_ui_cyr[69];
    return vga_default_font_get_glyph((uint8_t)'?');
}

static uint32_t utf8_next(const char **pp) {
    const unsigned char *s = (const unsigned char *)*pp;
    uint32_t b0 = s[0];
    if (b0 == 0u) return 0u;
    if (b0 < 0x80u) { (*pp)++; return b0; }
    if ((b0 & 0xE0u) == 0xC0u && (s[1] & 0xC0u) == 0x80u) {
        (*pp) += 2; return ((b0 & 0x1Fu) << 6) | (s[1] & 0x3Fu);
    }
    if ((b0 & 0xF0u) == 0xE0u && (s[1] & 0xC0u) == 0x80u && (s[2] & 0xC0u) == 0x80u) {
        (*pp) += 3; return ((b0 & 0x0Fu) << 12) | ((s[1] & 0x3Fu) << 6) | (s[2] & 0x3Fu);
    }
    (*pp)++;
    return '?';
}

void ui_text_clip(uint32_t *fb, int fw, int fh, int x, int y, const char *utf8,
                  uint32_t col, int scale, int cx0, int cy0, int cx1, int cy1) {
    if (!fb || !utf8) return;
    if (scale < 1) scale = 1;
    col |= 0xFF000000u;
    const char *p = utf8;
    int px = x;
    while (*p) {
        uint32_t cp = utf8_next(&p);
        if (cp == 0u) break;
        const uint8_t *g = lookup_glyph(cp);
        if (g) {
            for (int r = 0; r < 16; r++) {
                uint8_t bits = g[r];
                if (!bits) continue;
                for (int c = 0; c < 8; c++) {
                    if (bits & (0x80u >> c)) {
                        ui_rect_clip(fb, fw, fh, px + c * scale, y + r * scale,
                                     scale, scale, col, cx0, cy0, cx1, cy1);
                    }
                }
            }
        }
        px += 8 * scale;
    }
}

void ui_text(ipo_app_win_t *a, int x, int y, const char *utf8, uint32_t col) {
    if (a) ui_text_clip(a->fb, a->w, a->h, x, y, utf8, col, 1, 0, 0, a->w, a->h);
}

int ui_text_cols(const char *utf8) {
    if (!utf8) return 0;
    const char *p = utf8;
    int n = 0;
    while (*p) { if (utf8_next(&p)) n++; }
    return n;
}

void ui_text_maxw(ipo_app_win_t *a, int x, int y, int max_w, const char *utf8, uint32_t col) {
    if (!a || !utf8 || max_w < 8) return;
    int max_ch = max_w / 8;
    if (ui_text_cols(utf8) <= max_ch) {
        ui_text(a, x, y, utf8, col);
        return;
    }
    size_t cap = (size_t)max_ch * 4u + 8u;
    char *tmp = (char *)malloc(cap);
    if (!tmp) return;
    const char *p = utf8;
    size_t out = 0u;
    int cols = 0;
    while (*p && cols < max_ch - 2 && out + 8u < cap) {
        const char *prev = p;
        (void)utf8_next(&p);
        size_t adv = (size_t)(p - prev);
        if (out + adv + 4u >= cap) break;
        memcpy(tmp + out, prev, adv);
        out += adv;
        cols++;
    }
    tmp[out++] = '.';
    tmp[out++] = '.';
    tmp[out] = '\0';
    ui_text(a, x, y, tmp, col);
    free(tmp);
}

bool ui_in_rect(int px, int py, int x, int y, int w, int h) {
    return px >= x && py >= y && px < x + w && py < y + h;
}

bool ui_draw_btn(ipo_app_win_t *a, int x, int y, int w, int h, const char *label,
                 bool active, bool accent_style) {
    bool hov = ui_in_rect(a->mx, a->my, x, y, w, h);
    uint32_t bg = accent_style ? (hov ? UIC_ACCENT_HI : UIC_ACCENT)
                : (active ? UIC_ACCENT : (hov ? UIC_BTN_HOV : UIC_BTN));
    uint32_t br = (active || accent_style) ? UIC_ACCENT_HI : (hov ? UIC_TEXT_DIM : UIC_BORDER);
    ui_frame(a, x, y, w, h, bg, br);
    int tx = x + 6;
    int cols = ui_text_cols(label);
    if (cols * 8 < w - 8) tx = x + (w - cols * 8) / 2;
    ui_text_maxw(a, tx, y + (h - 16) / 2, w - 8, label,
                 (active || accent_style) ? 0xFFFFFFFFu : UIC_TEXT);
    return hov;
}

void ui_draw_slider(ipo_app_win_t *a, int x, int y, int w, int h,
                    float frac, uint32_t fill_col, const char *label) {
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    ui_frame(a, x, y, w, h, UIC_CANVAS_BG, UIC_BORDER);
    int fw = (int)((float)(w - 4) * frac);
    if (fw > 0) ui_rect(a, x + 2, y + 2, fw, h - 4, fill_col);
    if (label && label[0]) ui_text_maxw(a, x + 6, y + (h - 16) / 2, w - 12, label, UIC_TEXT);
}

void ui_draw_checker(ipo_app_win_t *a, int x, int y, int w, int h, int cell_px) {
    if (!a || w <= 0 || h <= 0 || cell_px < 2) return;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = (x + w > a->w) ? a->w : (x + w);
    int y1 = (y + h > a->h) ? a->h : (y + h);
    for (int py = y0; py < y1; py++) {
        int cy = (py - y) / cell_px;
        uint32_t *row = a->fb + (size_t)py * (size_t)a->w;
        for (int px = x0; px < x1; px++) {
            int cx = (px - x) / cell_px;
            row[px] = ((cx + cy) & 1) ? 0xFF282E38u : 0xFF3A4250u;
        }
    }
}

/* ============================================================================
 * Dynamic IPO_FS File Open / Save Modal
 * ============================================================================ */

static int cmp_fent(const void *pa, const void *pb) {
    const ui_fent_t *a = (const ui_fent_t *)pa;
    const ui_fent_t *b = (const ui_fent_t *)pb;
    if (a->is_dir != b->is_dir) return a->is_dir ? -1 : 1;
    return strcasecmp(a->name ? a->name : "", b->name ? b->name : "");
}

static bool match_exts(const char *name, const char *exts) {
    if (!exts || !exts[0]) return true;
    if (!name) return false;
    const char *dot = strrchr(name, '.');
    if (!dot) return false;
    size_t elen = strlen(dot);
    char *low = (char *)malloc(elen + 1u);
    if (!low) return false;
    for (size_t i = 0u; i < elen; i++) {
        char c = dot[i];
        if (c >= 'A' && c <= 'Z') c += 32;
        low[i] = c;
    }
    low[elen] = '\0';
    bool hit = (strstr(exts, low) != NULL);
    free(low);
    return hit;
}

static void fdlg_clear_items(ui_file_dlg_t *d) {
    if (!d) return;
    for (int i = 0; i < d->count; i++) {
        free(d->items[i].name);
        d->items[i].name = NULL;
    }
    d->count = 0;
    d->sel = -1;
    d->scroll = 0;
}

static void fdlg_set_fname(ui_file_dlg_t *d, const char *s) {
    const char *src = s ? s : "";
    size_t l = strlen(src);
    if ((int)l + 1 > d->fname_cap) {
        int ncap = (int)l + 64;
        char *nf = (char *)realloc(d->fname, (size_t)ncap);
        if (!nf) return;
        d->fname = nf; d->fname_cap = ncap;
    }
    memcpy(d->fname, src, l + 1u);
    d->fname_len = (int)l;
}

static void fdlg_reload(ui_file_dlg_t *d) {
    fdlg_clear_items(d);
    const char *cwd = (d->cwd && d->cwd[0]) ? d->cwd : "/";
    struct stat dst;
    memset(&dst, 0, sizeof(dst));
    size_t cap = 8192u;
    if (stat(cwd, &dst) == 0 && (size_t)dst.st_size + 4096u > cap) {
        cap = (size_t)dst.st_size + 4096u;
    }
    char *raw = (char *)malloc(cap);
    if (!raw) return;
    int rlen = ipo_list_dir(cwd, raw, (int)cap);
    if (rlen <= 0) { free(raw); return; }
    raw[(rlen < (int)cap) ? rlen : ((int)cap - 1)] = '\0';

    const char *p = raw;
    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t el = eol ? (size_t)(eol - p) : strlen(p);
        if (el > 0u) {
            bool is_d = (p[el - 1u] == '/');
            size_t nlen = is_d ? (el - 1u) : el;
            char *nm = (char *)malloc(nlen + 1u);
            if (nm) {
                memcpy(nm, p, nlen);
                nm[nlen] = '\0';
                if (strcmp(nm, ".") != 0 && strcmp(nm, "..") != 0) {
                    char *full = ui_path_join(cwd, nm);
                    struct stat st;
                    memset(&st, 0, sizeof(st));
                    if (full) {
                        (void)stat(full, &st);
                        free(full);
                    }
                    if (!is_d && S_ISDIR(st.st_mode)) is_d = true;
                    if (is_d || d->save_mode || match_exts(nm, d->exts)) {
                        if (d->count >= d->cap) {
                            int ncap = d->cap > 0 ? d->cap * 2 : 32;
                            ui_fent_t *ni = (ui_fent_t *)realloc(d->items, (size_t)ncap * sizeof(ui_fent_t));
                            if (ni) { d->items = ni; d->cap = ncap; }
                        }
                        if (d->count < d->cap) {
                            ui_fent_t *f = &d->items[d->count++];
                            f->name = nm;
                            f->is_dir = is_d;
                            f->size = (st.st_size > 0) ? (uint32_t)st.st_size : 0u;
                            nm = NULL;
                        }
                    }
                }
                free(nm);
            }
        }
        p = eol ? (eol + 1) : (p + strlen(p));
    }
    free(raw);
    if (d->count > 1) qsort(d->items, (size_t)d->count, sizeof(ui_fent_t), cmp_fent);
}

void ui_fdlg_open(ui_file_dlg_t *d, bool save_mode, const char *start_dir,
                  const char *default_name, const char *ext_filter) {
    if (!d) return;
    d->open = true;
    d->save_mode = save_mode;
    d->accepted = false;
    (void)ui_str_set(&d->result_path, "");
    (void)ui_str_set(&d->cwd, (start_dir && start_dir[0]) ? start_dir : "/home/user");
    (void)ui_str_set(&d->exts, ext_filter ? ext_filter : "");
    fdlg_set_fname(d, default_name ? default_name : "");
    d->fname_focus = save_mode;
    fdlg_reload(d);
}

void ui_fdlg_free(ui_file_dlg_t *d) {
    if (!d) return;
    fdlg_clear_items(d);
    free(d->items); d->items = NULL; d->cap = 0;
    free(d->cwd); d->cwd = NULL;
    free(d->exts); d->exts = NULL;
    free(d->fname); d->fname = NULL; d->fname_len = d->fname_cap = 0;
    free(d->result_path); d->result_path = NULL;
}

static void fdlg_rect(const ipo_app_win_t *a, int *ox, int *oy, int *ow, int *oh) {
    int mw = a->w - 80; if (mw > 560) mw = 560; if (mw < 320) mw = 320;
    int mh = a->h - 70; if (mh > 400) mh = 400; if (mh < 240) mh = 240;
    *ox = (a->w - mw) / 2; *oy = (a->h - mh) / 2; *ow = mw; *oh = mh;
}

static const char *const s_bmk_lbl[6] = { "Home", "Pict", "Video", "Music", "Data", "Root" };
static const char *const s_bmk_dir[6] = {
    "/home/user", "/home/user/Pictures", "/home/user/Videos", "/home/user/Music", "/data", "/"
};

void ui_fdlg_draw(ipo_app_win_t *a, const ui_file_dlg_t *d) {
    if (!d || !d->open) return;
    int mx, my, mw, mh;
    fdlg_rect(a, &mx, &my, &mw, &mh);
    ui_frame(a, mx, my, mw, mh, UIC_PANEL, UIC_ACCENT);
    ui_rect(a, mx + 1, my + 1, mw - 2, 28, UIC_TOOLBAR);
    ui_text(a, mx + 10, my + 7,
            d->save_mode ? UI_TR("fdlg.save_title", "Save File to IPO_FS")
                         : UI_TR("fdlg.open_title", "Open File from IPO_FS"),
            UIC_TEXT);
    ui_draw_btn(a, mx + mw - 58, my + 4, 50, 20, "Up ^", false, false);

    ui_rect(a, mx + 8, my + 34, mw - 16, 22, UIC_CANVAS_BG);
    ui_text_maxw(a, mx + 14, my + 37, mw - 28, d->cwd ? d->cwd : "/", UIC_ACCENT_HI);

    for (int i = 0; i < 6; i++) {
        ui_draw_btn(a, mx + 8 + i * 56, my + 60, 52, 22, s_bmk_lbl[i],
                    d->cwd && strcmp(d->cwd, s_bmk_dir[i]) == 0, false);
    }

    int ly = my + 88, lh = mh - 156;
    ui_frame(a, mx + 8, ly, mw - 16, lh, UIC_BG, UIC_BORDER);
    int rows = lh / 22;
    for (int i = 0; i < rows && i + d->scroll < d->count; i++) {
        int idx = i + d->scroll;
        const ui_fent_t *f = &d->items[idx];
        const char *nm = f->name ? f->name : "";
        int ry = ly + 2 + i * 22;
        if (idx == d->sel) ui_rect(a, mx + 10, ry, mw - 20, 20, UIC_ACCENT);
        size_t lcap = strlen(nm) + 40u;
        char *line = (char *)malloc(lcap);
        if (line) {
            if (f->is_dir) snprintf(line, lcap, "[DIR] %s", nm);
            else snprintf(line, lcap, "      %s (%u B)", nm, (unsigned)f->size);
            ui_text_maxw(a, mx + 14, ry + 2, mw - 28, line,
                         f->is_dir ? UIC_AMBER : (idx == d->sel ? 0xFFFFFFFFu : UIC_TEXT));
            free(line);
        }
    }

    int fy = my + mh - 62;
    ui_frame(a, mx + 8, fy, mw - 16, 24, UIC_CANVAS_BG, d->fname_focus ? UIC_ACCENT_HI : UIC_BORDER);
    const char *fn = d->fname ? d->fname : "";
    int max_vis = (mw - 36) / 8;
    const char *fview = fn;
    int fl = (int)strlen(fn);
    if (fl > max_vis - 1 && max_vis > 4) fview = fn + (fl - (max_vis - 1));
    size_t dcap = strlen(fview) + 4u;
    char *fdisp = (char *)malloc(dcap);
    if (fdisp) {
        snprintf(fdisp, dcap, "%s%s", fview, d->fname_focus ? "_" : "");
        ui_text_maxw(a, mx + 14, fy + 4, mw - 28, fdisp, UIC_TEXT);
        free(fdisp);
    }

    ui_draw_btn(a, mx + mw - 180, my + mh - 32, 82, 24,
                d->save_mode ? UI_TR("dlg.save", "Save") : UI_TR("dlg.open", "Open"), false, true);
    ui_draw_btn(a, mx + mw - 90, my + mh - 32, 82, 24, UI_TR("dlg.cancel", "Cancel"), false, false);
}

static void fdlg_commit(ui_file_dlg_t *d) {
    if (!d->fname || !d->fname[0]) return;
    char *rp = ui_path_join(d->cwd, d->fname);
    if (!rp) return;
    free(d->result_path);
    d->result_path = rp;
    d->open = false;
    d->accepted = true;
}

bool ui_fdlg_event(ipo_app_win_t *a, ui_file_dlg_t *d, const ui_event_t *ev) {
    if (!d || !d->open) return false;
    int mx, my, mw, mh;
    fdlg_rect(a, &mx, &my, &mw, &mh);
    if (ev->type == UIEV_KEY_DOWN) {
        if (ev->key == UIK_ESC) { d->open = false; return true; }
        if (ev->key == UIK_ENTER) { fdlg_commit(d); return true; }
        if (ev->key == UIK_BKSP && d->fname && d->fname_len > 0) {
            d->fname[--d->fname_len] = '\0'; return true;
        }
        if (ev->ch >= 32 && ev->ch < 127) {
            if (d->fname_len + 2 >= d->fname_cap) {
                int ncap = d->fname_cap > 0 ? d->fname_cap * 2 : 128;
                char *nf = (char *)realloc(d->fname, (size_t)ncap);
                if (!nf) return true;
                d->fname = nf; d->fname_cap = ncap;
            }
            d->fname[d->fname_len++] = ev->ch;
            d->fname[d->fname_len] = '\0';
            return true;
        }
        return true;
    }
    if (ev->type == UIEV_MOUSE_WHEEL && ui_in_rect(ev->x, ev->y, mx, my, mw, mh)) {
        d->scroll -= ev->dz * 2;
        if (d->scroll < 0) d->scroll = 0;
        if (d->scroll >= d->count) d->scroll = d->count > 0 ? d->count - 1 : 0;
        return true;
    }
    if (ev->type == UIEV_MOUSE_DOWN && ev->button == 1) {
        if (ui_in_rect(ev->x, ev->y, mx + mw - 58, my + 4, 50, 20)) {
            if (d->cwd) {
                char *sl = strrchr(d->cwd, '/');
                if (sl && sl != d->cwd) *sl = '\0';
                else (void)ui_str_set(&d->cwd, "/");
            }
            fdlg_reload(d);
            return true;
        }
        for (int i = 0; i < 6; i++) {
            if (ui_in_rect(ev->x, ev->y, mx + 8 + i * 56, my + 60, 52, 22)) {
                (void)ui_str_set(&d->cwd, s_bmk_dir[i]);
                fdlg_reload(d);
                return true;
            }
        }
        int ly = my + 88, lh = mh - 156;
        if (ui_in_rect(ev->x, ev->y, mx + 8, ly, mw - 16, lh)) {
            int idx = d->scroll + (ev->y - ly - 2) / 22;
            if (idx >= 0 && idx < d->count) {
                d->sel = idx;
                uint32_t now = ui_millis();
                bool dbl = (idx == d->last_clk_idx && (now - d->last_clk_ms) < 420u);
                d->last_clk_idx = idx; d->last_clk_ms = now;
                if (d->items[idx].is_dir) {
                    if (dbl || !d->save_mode) {
                        char *nxt = ui_path_join(d->cwd, d->items[idx].name);
                        if (nxt) { free(d->cwd); d->cwd = nxt; }
                        fdlg_reload(d);
                    }
                } else {
                    fdlg_set_fname(d, d->items[idx].name);
                    if (dbl) fdlg_commit(d);
                }
            }
            return true;
        }
        int fy = my + mh - 62;
        if (ui_in_rect(ev->x, ev->y, mx + 8, fy, mw - 16, 24)) {
            d->fname_focus = true; return true;
        }
        if (ui_in_rect(ev->x, ev->y, mx + mw - 180, my + mh - 32, 82, 24)) {
            fdlg_commit(d); return true;
        }
        if (ui_in_rect(ev->x, ev->y, mx + mw - 90, my + mh - 32, 82, 24)) {
            d->open = false; return true;
        }
        return true;
    }
    return true;
}
