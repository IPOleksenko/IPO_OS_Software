#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <syscall.h>

#include "common/ipo_game_os.h"
#include "common/ipo_pixel_ui.h"

#define LIFE_PRESETS_DIR "/data/life"

#define LIFE_COORD_MAX  4611686018427387903LL  /* INT64_MAX / 2, safe for diffs */
#define LIFE_COORD_MIN (-4611686018427387903LL)

static const int k_zoom_levels[] = { 1, 2, 3, 4, 5, 6, 8, 10, 12, 16, 20, 24, 32 };
#define ZOOM_COUNT ((int)(sizeof(k_zoom_levels) / sizeof(k_zoom_levels[0])))

static const uint32_t k_tps_levels[] = { 1, 2, 4, 6, 10, 15, 20, 30, 60 };
#define TPS_COUNT ((int)(sizeof(k_tps_levels) / sizeof(k_tps_levels[0])))

/* Color palette */
#define COL_BG          0xFF0B1017u
#define COL_OUTSIDE_BG  0xFF06090Eu
#define COL_GRID        0xFF182433u
#define COL_GRID_MAJOR  0xFF23354Au
#define COL_AXIS        0xFF335270u
#define COL_FIN_BORDER  0xFF46C8FFu
#define COL_CELL        0xFF52FFADu
#define COL_CELL_HI     0xFFC8FFE6u
#define COL_GHOST       0xFF58B8FFu
#define COL_GHOST_EDGE  0xFFB8E2FFu
#define COL_HOVER       0xFF7090B0u

#define COL_BAR_BG      0xFF141D29u
#define COL_PANEL_BG    0xFF101722u
#define COL_PANEL_LINE  0xFF28384Eu
#define COL_BTN_BG      0xFF1F2D40u
#define COL_BTN_HI      0xFF3C5370u
#define COL_BTN_LO      0xFF0C121Bu
#define COL_BTN_ON      0xFF1E5945u
#define COL_BTN_ON_HI   0xFF4CE8B0u
#define COL_BTN_WARN    0xFF6B4718u
#define COL_BTN_WARN_HI 0xFFFFBA48u
#define COL_BTN_SEL     0xFF1F456Eu
#define COL_BTN_SEL_HI  0xFF62B8FFu
#define COL_BTN_QUIT    0xFF522026u
#define COL_BTN_QUIT_HI 0xFFDF5A64u
#define COL_TEXT        0xFFE4ECF7u
#define COL_TEXT_DIM    0xFF8CA0BAu
#define COL_TEXT_MINT   0xFF64FFBAu
#define COL_TEXT_CYAN   0xFF68D0FFu
#define COL_TEXT_AMBER  0xFFFFCB68u
#define COL_MODAL_BG    0xFF141E2Cu
#define COL_INPUT_BG    0xFF0B111Au

/* ========================================================================= */
/* 64-bit integer helpers (safe without 64-bit printf support in libc)       */
/* ========================================================================= */

static void fmt_u64(uint64_t v, char *buf, size_t cap) {
    if (!buf || cap == 0) return;
    char tmp[32];
    size_t n = 0;
    if (v == 0) {
        tmp[n++] = '0';
    } else {
        while (v > 0 && n < sizeof(tmp)) {
            tmp[n++] = (char)('0' + (v % 10u));
            v /= 10u;
        }
    }
    size_t i = 0;
    while (n > 0 && i + 1 < cap) {
        buf[i++] = tmp[--n];
    }
    buf[i] = '\0';
}

static void fmt_i64(int64_t v, char *buf, size_t cap) {
    if (!buf || cap == 0) return;
    if (v < 0) {
        if (cap < 2) { buf[0] = '\0'; return; }
        buf[0] = '-';
        uint64_t uv = (uint64_t)(-(v + 1)) + 1u;
        fmt_u64(uv, buf + 1, cap - 1);
    } else {
        fmt_u64((uint64_t)v, buf, cap);
    }
}

static int64_t floor_div64(int64_t a, int64_t b) {
    int64_t q = a / b;
    int64_t r = a % b;
    if (r != 0 && ((r < 0) != (b < 0))) q--;
    return q;
}

static int64_t wrap_mod64(int64_t a, int64_t m) {
    if (m <= 0) return 0;
    int64_t r = a % m;
    if (r < 0) r += m;
    return r;
}

static int64_t clamp_coord(int64_t v) {
    if (v < LIFE_COORD_MIN) return LIFE_COORD_MIN;
    if (v > LIFE_COORD_MAX) return LIFE_COORD_MAX;
    return v;
}

static int64_t parse_positive_i64(const char *s, int64_t fallback) {
    if (!s || !s[0]) return fallback;
    uint64_t val = 0;
    bool any = false;
    for (size_t i = 0; s[i]; i++) {
        if (s[i] < '0' || s[i] > '9') break;
        any = true;
        uint64_t d = (uint64_t)(s[i] - '0');
        if (val > ((uint64_t)LIFE_COORD_MAX - d) / 10u) {
            return LIFE_COORD_MAX;
        }
        val = val * 10u + d;
    }
    if (!any || val == 0u) return fallback;
    return (int64_t)val;
}

static uint64_t mix64(uint64_t x) {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

static uint64_t hash_coord(int64_t x, int64_t y) {
    uint64_t ux = (uint64_t)x;
    uint64_t uy = (uint64_t)y;
    return mix64(ux ^ mix64(uy + 0x517CC1B727220A95ULL));
}

static size_t next_pow2(size_t n) {
    size_t p = 64u;
    while (p < n && p < ((size_t)1u << 30)) {
        p <<= 1;
    }
    return p;
}

static char *dup_str(const char *s) {
    if (!s) s = "";
    size_t len = strlen(s);
    char *out = (char *)malloc(len + 1u);
    if (!out) return NULL;
    memcpy(out, s, len + 1u);
    return out;
}

static char *trim_inplace(char *s) {
    while (*s && (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')) s++;
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' ||
                       s[len - 1] == '\r' || s[len - 1] == '\n')) {
        s[--len] = '\0';
    }
    return s;
}

static bool ends_with_ci(const char *s, const char *suffix) {
    if (!s || !suffix) return false;
    size_t sl = strlen(s);
    size_t xl = strlen(suffix);
    if (sl < xl) return false;
    const char *p = s + (sl - xl);
    for (size_t i = 0; i < xl; i++) {
        if (tolower((unsigned char)p[i]) != tolower((unsigned char)suffix[i])) {
            return false;
        }
    }
    return true;
}

static bool starts_with_ci(const char *s, const char *prefix) {
    if (!s || !prefix) return false;
    while (*prefix) {
        if (tolower((unsigned char)*s) != tolower((unsigned char)*prefix)) {
            return false;
        }
        s++;
        prefix++;
    }
    return true;
}

/* ========================================================================= */
/* Sparse dynamic hash set of live cells (infinite 64-bit coordinate space)  */
/* ========================================================================= */

typedef struct {
    int64_t x;
    int64_t y;
    uint8_t state; /* 0 = empty, 1 = occupied, 2 = tombstone */
} CellSlot;

typedef struct {
    CellSlot *slots;
    size_t cap;       /* power of 2 */
    size_t count;     /* occupied */
    size_t tombstones;
} CellSet;

typedef struct {
    int64_t x;
    int64_t y;
    uint8_t count;
    uint8_t alive;
    uint8_t used;
} NbrSlot;

typedef struct {
    NbrSlot *slots;
    size_t cap;       /* power of 2 */
    size_t used_cnt;
} NbrMap;

static bool cellset_init(CellSet *cs, size_t initial_cap) {
    size_t cap = next_pow2(initial_cap < 64u ? 64u : initial_cap);
    cs->slots = (CellSlot *)calloc(cap, sizeof(CellSlot));
    if (!cs->slots) {
        cs->cap = 0;
        cs->count = 0;
        cs->tombstones = 0;
        return false;
    }
    cs->cap = cap;
    cs->count = 0;
    cs->tombstones = 0;
    return true;
}

static void cellset_free(CellSet *cs) {
    free(cs->slots);
    cs->slots = NULL;
    cs->cap = 0;
    cs->count = 0;
    cs->tombstones = 0;
}

static void cellset_clear(CellSet *cs) {
    if (cs->cap > 256u) {
        CellSlot *ns = (CellSlot *)calloc(64u, sizeof(CellSlot));
        if (ns) {
            free(cs->slots);
            cs->slots = ns;
            cs->cap = 64u;
            cs->count = 0;
            cs->tombstones = 0;
            return;
        }
    }
    if (cs->slots && cs->cap > 0) {
        memset(cs->slots, 0, cs->cap * sizeof(CellSlot));
    }
    cs->count = 0;
    cs->tombstones = 0;
}

static bool cellset_rehash(CellSet *cs, size_t new_cap) {
    new_cap = next_pow2(new_cap < 64u ? 64u : new_cap);
    CellSlot *ns = (CellSlot *)calloc(new_cap, sizeof(CellSlot));
    if (!ns) return false;
    size_t mask = new_cap - 1u;
    size_t ncount = 0;
    for (size_t i = 0; i < cs->cap; i++) {
        if (cs->slots[i].state != 1u) continue;
        size_t idx = (size_t)hash_coord(cs->slots[i].x, cs->slots[i].y) & mask;
        while (ns[idx].state == 1u) {
            idx = (idx + 1u) & mask;
        }
        ns[idx].x = cs->slots[i].x;
        ns[idx].y = cs->slots[i].y;
        ns[idx].state = 1u;
        ncount++;
    }
    free(cs->slots);
    cs->slots = ns;
    cs->cap = new_cap;
    cs->count = ncount;
    cs->tombstones = 0;
    return true;
}

static bool cellset_has(const CellSet *cs, int64_t x, int64_t y) {
    if (!cs->slots || cs->cap == 0 || cs->count == 0) return false;
    size_t mask = cs->cap - 1u;
    size_t idx = (size_t)hash_coord(x, y) & mask;
    for (;;) {
        const CellSlot *s = &cs->slots[idx];
        if (s->state == 0u) return false;
        if (s->state == 1u && s->x == x && s->y == y) return true;
        idx = (idx + 1u) & mask;
    }
}

static bool cellset_add(CellSet *cs, int64_t x, int64_t y) {
    if (!cs->slots || cs->cap == 0) {
        if (!cellset_init(cs, 64u)) return false;
    }
    if ((cs->count + cs->tombstones + 1u) * 10u >= cs->cap * 6u) {
        size_t target = ((cs->count + 1u) * 10u >= cs->cap * 5u) ? (cs->cap * 2u) : cs->cap;
        if (!cellset_rehash(cs, target)) return false;
    }
    size_t mask = cs->cap - 1u;
    size_t idx = (size_t)hash_coord(x, y) & mask;
    size_t first_tomb = cs->cap;
    for (;;) {
        CellSlot *s = &cs->slots[idx];
        if (s->state == 1u && s->x == x && s->y == y) {
            return true;
        }
        if (s->state == 2u && first_tomb == cs->cap) {
            first_tomb = idx;
        }
        if (s->state == 0u) {
            size_t dst = (first_tomb < cs->cap) ? first_tomb : idx;
            if (cs->slots[dst].state == 2u && cs->tombstones > 0) {
                cs->tombstones--;
            }
            cs->slots[dst].x = x;
            cs->slots[dst].y = y;
            cs->slots[dst].state = 1u;
            cs->count++;
            return true;
        }
        idx = (idx + 1u) & mask;
    }
}

static void cellset_remove(CellSet *cs, int64_t x, int64_t y) {
    if (!cs->slots || cs->cap == 0 || cs->count == 0) return;
    size_t mask = cs->cap - 1u;
    size_t idx = (size_t)hash_coord(x, y) & mask;
    for (;;) {
        CellSlot *s = &cs->slots[idx];
        if (s->state == 0u) return;
        if (s->state == 1u && s->x == x && s->y == y) {
            s->state = 2u;
            cs->count--;
            cs->tombstones++;
            if (cs->cap > 64u && cs->count * 8u < cs->cap) {
                (void)cellset_rehash(cs, cs->cap / 2u);
            } else if (cs->tombstones * 2u > cs->cap) {
                (void)cellset_rehash(cs, cs->cap);
            }
            return;
        }
        idx = (idx + 1u) & mask;
    }
}

static void nbrmap_free(NbrMap *nm) {
    free(nm->slots);
    nm->slots = NULL;
    nm->cap = 0;
    nm->used_cnt = 0;
}

static bool nbrmap_init(NbrMap *nm, size_t cap) {
    cap = next_pow2(cap < 64u ? 64u : cap);
    nm->slots = (NbrSlot *)calloc(cap, sizeof(NbrSlot));
    if (!nm->slots) {
        nm->cap = 0;
        nm->used_cnt = 0;
        return false;
    }
    nm->cap = cap;
    nm->used_cnt = 0;
    return true;
}

static bool nbrmap_rehash(NbrMap *nm, size_t new_cap) {
    new_cap = next_pow2(new_cap < 64u ? 64u : new_cap);
    NbrSlot *ns = (NbrSlot *)calloc(new_cap, sizeof(NbrSlot));
    if (!ns) return false;
    size_t mask = new_cap - 1u;
    size_t cnt = 0;
    for (size_t i = 0; i < nm->cap; i++) {
        if (!nm->slots[i].used) continue;
        size_t idx = (size_t)hash_coord(nm->slots[i].x, nm->slots[i].y) & mask;
        while (ns[idx].used) idx = (idx + 1u) & mask;
        ns[idx] = nm->slots[i];
        cnt++;
    }
    free(nm->slots);
    nm->slots = ns;
    nm->cap = new_cap;
    nm->used_cnt = cnt;
    return true;
}

static NbrSlot *nbrmap_get_or_add(NbrMap *nm, int64_t x, int64_t y) {
    if ((nm->used_cnt + 1u) * 10u >= nm->cap * 6u) {
        if (!nbrmap_rehash(nm, nm->cap * 2u)) return NULL;
    }
    size_t mask = nm->cap - 1u;
    size_t idx = (size_t)hash_coord(x, y) & mask;
    for (;;) {
        NbrSlot *s = &nm->slots[idx];
        if (!s->used) {
            s->x = x;
            s->y = y;
            s->count = 0;
            s->alive = 0;
            s->used = 1;
            nm->used_cnt++;
            return s;
        }
        if (s->x == x && s->y == y) return s;
        idx = (idx + 1u) & mask;
    }
}

/* ========================================================================= */
/* Dynamic text preset loader (scans /data/life at runtime)                  */
/* ========================================================================= */

typedef struct {
    int64_t dx;
    int64_t dy;
} PresetCell;

typedef struct {
    char *filename;
    char *name;
    char *desc;
    PresetCell *cells;
    size_t cell_count;
    size_t cell_cap;
    int64_t w;
    int64_t h;
} Preset;

static bool preset_add_cell(Preset *p, int64_t dx, int64_t dy) {
    if (p->cell_count >= p->cell_cap) {
        size_t ncap = p->cell_cap > 0 ? p->cell_cap * 2u : 16u;
        PresetCell *nc = (PresetCell *)realloc(p->cells, ncap * sizeof(PresetCell));
        if (!nc) return false;
        p->cells = nc;
        p->cell_cap = ncap;
    }
    p->cells[p->cell_count].dx = dx;
    p->cells[p->cell_count].dy = dy;
    p->cell_count++;
    return true;
}

static void preset_free(Preset *p) {
    free(p->filename);
    free(p->name);
    free(p->desc);
    free(p->cells);
    memset(p, 0, sizeof(*p));
}

static char *read_entire_file_dyn(const char *path, size_t *out_len) {
    if (out_len) *out_len = 0;
    int fd = ipo_open(path);
    if (fd < 0) return NULL;

    size_t cap = 1024u;
    size_t len = 0u;
    char *buf = (char *)malloc(cap + 1u);
    if (!buf) {
        ipo_close(fd);
        return NULL;
    }

    for (;;) {
        if (cap - len < 512u) {
            size_t ncap = cap * 2u;
            char *nb = (char *)realloc(buf, ncap + 1u);
            if (!nb) {
                free(buf);
                ipo_close(fd);
                return NULL;
            }
            buf = nb;
            cap = ncap;
        }
        int n = ipo_read(fd, buf + len, (uint32_t)(cap - len), (uint64_t)len);
        if (n <= 0) break;
        len += (size_t)n;
    }
    ipo_close(fd);
    buf[len] = '\0';
    if (out_len) *out_len = len;
    return buf;
}

static char *list_dir_dyn(const char *path) {
    int cap = 4096;
    for (;;) {
        char *buf = (char *)malloc((size_t)cap);
        if (!buf) return NULL;
        int rlen = ipo_list_dir(path, buf, cap);
        if (rlen < 0) {
            free(buf);
            return NULL;
        }
        if (rlen >= cap - 2 && cap < (1 << 24)) {
            free(buf);
            cap *= 2;
            continue;
        }
        buf[(rlen < cap) ? rlen : (cap - 1)] = '\0';
        return buf;
    }
}

static void preset_normalize_bounds(Preset *p) {
    if (p->cell_count == 0) {
        p->w = 0;
        p->h = 0;
        return;
    }
    int64_t minx = p->cells[0].dx, maxx = p->cells[0].dx;
    int64_t miny = p->cells[0].dy, maxy = p->cells[0].dy;
    for (size_t i = 1; i < p->cell_count; i++) {
        if (p->cells[i].dx < minx) minx = p->cells[i].dx;
        if (p->cells[i].dx > maxx) maxx = p->cells[i].dx;
        if (p->cells[i].dy < miny) miny = p->cells[i].dy;
        if (p->cells[i].dy > maxy) maxy = p->cells[i].dy;
    }
    for (size_t i = 0; i < p->cell_count; i++) {
        p->cells[i].dx -= minx;
        p->cells[i].dy -= miny;
    }
    p->w = (maxx - minx) + 1;
    p->h = (maxy - miny) + 1;
}

static void preset_default_name(Preset *p, const char *filename) {
    if (p->name && p->name[0]) return;
    free(p->name);
    char *nm = dup_str(filename);
    if (!nm) return;
    char *dot = strrchr(nm, '.');
    if (dot && dot != nm) *dot = '\0';
    for (size_t i = 0; nm[i]; i++) {
        if (nm[i] == '_' || nm[i] == '-') nm[i] = ' ';
    }
    if (nm[0] >= 'a' && nm[0] <= 'z') nm[0] = (char)(nm[0] - 32);
    p->name = nm;
}

static bool parse_preset_text(const char *filename, char *text, Preset *out) {
    memset(out, 0, sizeof(*out));
    out->filename = dup_str(filename);
    if (!out->filename) return false;

    bool is_rle = ends_with_ci(filename, ".rle");
    bool rle_header_seen = false;
    bool rle_done = false;
    int64_t rle_x = 0, rle_y = 0;
    uint64_t rle_run = 0;

    int64_t row = 0;
    bool pattern_started = false;

    char *p = text;
    while (*p) {
        char *eol = strchr(p, '\n');
        if (eol) *eol = '\0';
        size_t raw_len = strlen(p);
        while (raw_len > 0 && p[raw_len - 1] == '\r') p[--raw_len] = '\0';

        char *trim = p;
        while (*trim == ' ' || *trim == '\t') trim++;

        if (trim[0] == '\0') {
            if (pattern_started && !is_rle) row++;
        } else if (trim[0] == '#' || trim[0] == '!') {
            char tag = (trim[0] == '#' && trim[1]) ? (char)toupper((unsigned char)trim[1]) : 0;
            if (starts_with_ci(trim, "#name:") || starts_with_ci(trim, "!name:")) {
                char *val = trim_inplace(trim + 6);
                if (val[0]) { free(out->name); out->name = dup_str(val); }
            } else if (starts_with_ci(trim, "#desc:") || starts_with_ci(trim, "!desc:")) {
                char *val = trim_inplace(trim + 6);
                if (val[0]) { free(out->desc); out->desc = dup_str(val); }
            } else if (trim[0] == '#' && tag == 'N' && (trim[2] == ' ' || trim[2] == '\t')) {
                char *val = trim_inplace(trim + 2);
                if (val[0]) { free(out->name); out->name = dup_str(val); }
            } else if (trim[0] == '#' && (tag == 'C' || tag == 'c') &&
                       (trim[2] == ' ' || trim[2] == '\t')) {
                char *val = trim_inplace(trim + 2);
                if (val[0] && !out->desc) out->desc = dup_str(val);
            } else if (trim[0] == '!' && !out->desc && trim[1]) {
                char *val = trim_inplace(trim + 1);
                if (val[0] && !starts_with_ci(val, "name:")) out->desc = dup_str(val);
            } else if (trim[0] == '#' && !starts_with_ci(trim, "#author:") &&
                       !starts_with_ci(trim, "#rule:") && !out->desc && trim[1]) {
                char *val = trim_inplace(trim + 1);
                if (val[0]) out->desc = dup_str(val);
            }
        } else if (!rle_header_seen &&
                   (starts_with_ci(trim, "x =") || starts_with_ci(trim, "x="))) {
            is_rle = true;
            rle_header_seen = true;
        } else if (is_rle) {
            for (size_t i = 0; trim[i] && !rle_done; i++) {
                char ch = trim[i];
                if (ch >= '0' && ch <= '9') {
                    rle_run = rle_run * 10u + (uint64_t)(ch - '0');
                } else if (ch == 'b' || ch == 'B' || ch == '.') {
                    uint64_t cnt = rle_run > 0 ? rle_run : 1u;
                    rle_x += (int64_t)cnt;
                    rle_run = 0;
                } else if (ch == 'o' || ch == 'O') {
                    uint64_t cnt = rle_run > 0 ? rle_run : 1u;
                    for (uint64_t k = 0; k < cnt; k++) {
                        if (!preset_add_cell(out, rle_x++, rle_y)) {
                            preset_free(out);
                            return false;
                        }
                    }
                    rle_run = 0;
                } else if (ch == '$') {
                    uint64_t cnt = rle_run > 0 ? rle_run : 1u;
                    rle_y += (int64_t)cnt;
                    rle_x = 0;
                    rle_run = 0;
                } else if (ch == '!') {
                    rle_done = true;
                }
            }
        } else {
            pattern_started = true;
            int64_t col = 0;
            for (size_t i = 0; p[i]; i++) {
                char ch = p[i];
                if (ch == 'O' || ch == 'o' || ch == '#' || ch == '*' ||
                    ch == 'X' || ch == 'x' || ch == '1') {
                    if (!preset_add_cell(out, col, row)) {
                        preset_free(out);
                        return false;
                    }
                }
                col++;
            }
            row++;
        }

        if (!eol) break;
        p = eol + 1;
    }

    if (out->cell_count == 0) {
        preset_free(out);
        return false;
    }
    preset_normalize_bounds(out);
    preset_default_name(out, filename);
    if (!out->desc) out->desc = dup_str("Text pattern from /data/life");
    return true;
}

static int cmp_preset(const void *a, const void *b) {
    const Preset *pa = (const Preset *)a;
    const Preset *pb = (const Preset *)b;
    const char *na = pa->name ? pa->name : "";
    const char *nb = pb->name ? pb->name : "";
    while (*na && *nb) {
        int ca = tolower((unsigned char)*na);
        int cb = tolower((unsigned char)*nb);
        if (ca != cb) return ca - cb;
        na++;
        nb++;
    }
    return (int)(unsigned char)*na - (int)(unsigned char)*nb;
}

/* ========================================================================= */
/* Application state                                                         */
/* ========================================================================= */

enum {
    BTN_PLAY = 1,
    BTN_STEP,
    BTN_CLEAR,
    BTN_RAND,
    BTN_TPS_DOWN,
    BTN_TPS_UP,
    BTN_GRID,
    BTN_BOARD,
    BTN_QUIT,

    BTN_RELOAD = 20,
    BTN_LIST_UP,
    BTN_LIST_DOWN,
    BTN_TOOL_PLACE,
    BTN_ROT,
    BTN_FLIP,
    BTN_CENTER,

    BTN_PRESET_BASE = 1000,

    /* Board settings modal */
    MOD_INF = 200,
    MOD_FIN,
    MOD_WRAP,
    MOD_CLIP,
    MOD_W_BOX,
    MOD_H_BOX,
    MOD_W_M10, MOD_W_M1, MOD_W_P1, MOD_W_P10,
    MOD_H_M10, MOD_H_M1, MOD_H_P1, MOD_H_P10,
    MOD_DENS_M, MOD_DENS_P,
    MOD_CENTER,
    MOD_APPLY,
    MOD_CANCEL
};

typedef struct {
    int x, y, w, h;
    int id;
} UiBtn;

typedef struct {
    ipo_game_ctx_t *os;
    int scr_w, scr_h;
    uint32_t *fb;

    /* Layout rects */
    int top_h;
    int bot_h;
    int side_w;
    int cv_x, cv_y, cv_w, cv_h;
    int side_x, side_y, side_h;
    int list_y, list_h, row_h;

    /* Board configuration */
    bool infinite;
    bool wrap;
    int64_t fin_w;
    int64_t fin_h;
    int rand_pct;

    /* Simulation state */
    CellSet cells;
    uint64_t gen;
    bool running;
    int tps_idx;
    uint32_t last_step_ms;
    bool show_grid;
    uint32_t rng_state;

    /* Camera */
    int64_t cam_x;
    int64_t cam_y;
    int zoom_idx;

    /* Interaction */
    bool place_mode;
    int selected_preset;
    int preset_scroll;
    int rot;       /* 0..3 clockwise 90 deg steps */
    bool flip_x;

    bool dragging_draw;
    bool draw_val;
    int64_t last_draw_x, last_draw_y;
    bool has_last_draw;

    bool dragging_pan;
    int pan_start_mx, pan_start_my;
    int64_t pan_start_cx, pan_start_cy;

    int mouse_x, mouse_y;
    bool hover_canvas;
    int64_t hover_gx, hover_gy;

    /* Presets loaded dynamically from /data/life */
    Preset *presets;
    size_t preset_count;
    size_t preset_cap;

    /* Modal state */
    bool modal_open;
    bool edit_infinite;
    bool edit_wrap;
    char edit_w_str[24];
    char edit_h_str[24];
    int edit_focus; /* 0 = none, 1 = W, 2 = H */
    int edit_rand_pct;

    /* Dynamic button list rebuilt on render */
    UiBtn *btns;
    size_t btn_count;
    size_t btn_cap;

    bool dirty;
} LifeApp;

static uint32_t rng_next(LifeApp *app) {
    uint32_t x = app->rng_state;
    if (x == 0u) x = 0x6D2B79F5u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    app->rng_state = x;
    return x;
}

static void add_btn(LifeApp *app, int x, int y, int w, int h, int id) {
    if (app->btn_count >= app->btn_cap) {
        size_t ncap = app->btn_cap > 0 ? app->btn_cap * 2u : 32u;
        UiBtn *nb = (UiBtn *)realloc(app->btns, ncap * sizeof(UiBtn));
        if (!nb) return;
        app->btns = nb;
        app->btn_cap = ncap;
    }
    app->btns[app->btn_count].x = x;
    app->btns[app->btn_count].y = y;
    app->btns[app->btn_count].w = w;
    app->btns[app->btn_count].h = h;
    app->btns[app->btn_count].id = id;
    app->btn_count++;
}

static void compute_layout(LifeApp *app) {
    app->top_h = 38;
    app->bot_h = 26;
    app->side_w = (app->scr_w >= 960) ? 228 : 204;
    if (app->side_w > app->scr_w / 3) app->side_w = app->scr_w / 3;
    app->cv_x = 0;
    app->cv_y = app->top_h;
    app->cv_w = app->scr_w - app->side_w;
    app->cv_h = app->scr_h - app->top_h - app->bot_h;
    app->side_x = app->cv_w;
    app->side_y = app->top_h;
    app->side_h = app->cv_h;
    app->row_h = 20;
    app->list_y = app->side_y + 28;
    int bottom_box_h = 166;
    app->list_h = app->side_h - 28 - 22 - bottom_box_h;
    if (app->list_h < 60) app->list_h = 60;
}

static int cell_px(const LifeApp *app) {
    return k_zoom_levels[app->zoom_idx];
}

static int64_t screen_to_grid_x(const LifeApp *app, int sx) {
    int cp = cell_px(app);
    int ox = app->cv_x + app->cv_w / 2;
    return clamp_coord(app->cam_x + floor_div64((int64_t)(sx - ox), (int64_t)cp));
}

static int64_t screen_to_grid_y(const LifeApp *app, int sy) {
    int cp = cell_px(app);
    int oy = app->cv_y + app->cv_h / 2;
    return clamp_coord(app->cam_y + floor_div64((int64_t)(sy - oy), (int64_t)cp));
}

static void preset_transform_cell(const Preset *p, int rot, bool flip_x,
                                  int64_t dx, int64_t dy,
                                  int64_t *ox, int64_t *oy) {
    int64_t x = flip_x ? (p->w - 1 - dx) : dx;
    int64_t y = dy;
    int64_t w = p->w;
    int64_t h = p->h;
    switch (rot & 3) {
        case 0: *ox = x;         *oy = y;         break;
        case 1: *ox = h - 1 - y; *oy = x;         break;
        case 2: *ox = w - 1 - x; *oy = h - 1 - y; break;
        default:*ox = y;         *oy = w - 1 - x; break;
    }
}

static void preset_transformed_dims(const Preset *p, int rot, int64_t *ow, int64_t *oh) {
    if ((rot & 1) != 0) {
        *ow = p->h;
        *oh = p->w;
    } else {
        *ow = p->w;
        *oh = p->h;
    }
}

static void center_view(LifeApp *app) {
    if (app->infinite) {
        app->cam_x = 0;
        app->cam_y = 0;
    } else {
        app->cam_x = app->fin_w / 2;
        app->cam_y = app->fin_h / 2;
    }
    app->dirty = true;
}

static void clear_presets(LifeApp *app) {
    for (size_t i = 0; i < app->preset_count; i++) {
        preset_free(&app->presets[i]);
    }
    free(app->presets);
    app->presets = NULL;
    app->preset_count = 0;
    app->preset_cap = 0;
    app->selected_preset = -1;
    app->preset_scroll = 0;
}

static void reload_presets(LifeApp *app) {
    clear_presets(app);
    char *listing = list_dir_dyn(LIFE_PRESETS_DIR);
    if (!listing) {
        app->dirty = true;
        return;
    }

    char *p = listing;
    while (*p) {
        char *eol = strchr(p, '\n');
        size_t el = eol ? (size_t)(eol - p) : strlen(p);
        if (el > 0 && p[el - 1] != '/') {
            char *fname = (char *)malloc(el + 1u);
            if (fname) {
                memcpy(fname, p, el);
                fname[el] = '\0';
                char *clean = trim_inplace(fname);
                if (clean[0] &&
                    (ends_with_ci(clean, ".txt") ||
                     ends_with_ci(clean, ".cells") ||
                     ends_with_ci(clean, ".rle"))) {
                    size_t plen = strlen(LIFE_PRESETS_DIR) + 1u + strlen(clean) + 1u;
                    char *full = (char *)malloc(plen);
                    if (full) {
                        snprintf(full, plen, "%s/%s", LIFE_PRESETS_DIR, clean);
                        size_t flen = 0;
                        char *content = read_entire_file_dyn(full, &flen);
                        free(full);
                        if (content) {
                            Preset pr;
                            if (parse_preset_text(clean, content, &pr)) {
                                if (app->preset_count >= app->preset_cap) {
                                    size_t ncap = app->preset_cap > 0 ? app->preset_cap * 2u : 16u;
                                    Preset *np = (Preset *)realloc(app->presets, ncap * sizeof(Preset));
                                    if (np) {
                                        app->presets = np;
                                        app->preset_cap = ncap;
                                    }
                                }
                                if (app->preset_count < app->preset_cap) {
                                    app->presets[app->preset_count++] = pr;
                                } else {
                                    preset_free(&pr);
                                }
                            }
                            free(content);
                        }
                    }
                }
                free(fname);
            }
        }
        p = eol ? (eol + 1) : (p + el);
    }
    free(listing);

    if (app->preset_count > 1) {
        qsort(app->presets, app->preset_count, sizeof(Preset), cmp_preset);
    }
    if (app->preset_count > 0) {
        app->selected_preset = 0;
    } else {
        app->place_mode = false;
    }
    app->dirty = true;
}

static bool in_finite_bounds(const LifeApp *app, int64_t x, int64_t y) {
    return x >= 0 && y >= 0 && x < app->fin_w && y < app->fin_h;
}

static void clip_cells_to_finite(LifeApp *app) {
    if (app->infinite) return;
    CellSet next;
    if (!cellset_init(&next, app->cells.count * 2u + 64u)) return;
    for (size_t i = 0; i < app->cells.cap; i++) {
        const CellSlot *s = &app->cells.slots[i];
        if (s->state != 1u) continue;
        if (app->wrap) {
            (void)cellset_add(&next, wrap_mod64(s->x, app->fin_w), wrap_mod64(s->y, app->fin_h));
        } else if (in_finite_bounds(app, s->x, s->y)) {
            (void)cellset_add(&next, s->x, s->y);
        }
    }
    cellset_free(&app->cells);
    app->cells = next;
}

static void step_simulation(LifeApp *app) {
    if (app->cells.count == 0) {
        app->gen++;
        app->dirty = true;
        return;
    }

    NbrMap nm;
    size_t est = app->cells.count * 6u;
    if (est < 64u) est = 64u;
    if (!nbrmap_init(&nm, est)) return;

    for (size_t i = 0; i < app->cells.cap; i++) {
        const CellSlot *s = &app->cells.slots[i];
        if (s->state != 1u) continue;
        int64_t cx = s->x;
        int64_t cy = s->y;

        if (!app->infinite) {
            if (app->wrap) {
                cx = wrap_mod64(cx, app->fin_w);
                cy = wrap_mod64(cy, app->fin_h);
            } else if (!in_finite_bounds(app, cx, cy)) {
                continue;
            }
        }

        NbrSlot *self = nbrmap_get_or_add(&nm, cx, cy);
        if (!self) { nbrmap_free(&nm); return; }
        self->alive = 1u;

        for (int dy = -1; dy <= 1; dy++) {
            for (int dx = -1; dx <= 1; dx++) {
                if (dx == 0 && dy == 0) continue;
                int64_t nx, ny;
                if (app->infinite) {
                    if ((dx < 0 && cx <= LIFE_COORD_MIN) || (dx > 0 && cx >= LIFE_COORD_MAX)) continue;
                    if ((dy < 0 && cy <= LIFE_COORD_MIN) || (dy > 0 && cy >= LIFE_COORD_MAX)) continue;
                    nx = cx + dx;
                    ny = cy + dy;
                } else if (app->wrap) {
                    nx = wrap_mod64(cx + dx, app->fin_w);
                    ny = wrap_mod64(cy + dy, app->fin_h);
                } else {
                    nx = cx + dx;
                    ny = cy + dy;
                    if (!in_finite_bounds(app, nx, ny)) continue;
                }
                NbrSlot *ns = nbrmap_get_or_add(&nm, nx, ny);
                if (!ns) { nbrmap_free(&nm); return; }
                ns->count++;
            }
        }
    }

    CellSet next;
    if (!cellset_init(&next, app->cells.count * 2u + 64u)) {
        nbrmap_free(&nm);
        return;
    }
    for (size_t i = 0; i < nm.cap; i++) {
        const NbrSlot *ns = &nm.slots[i];
        if (!ns->used) continue;
        bool live = (ns->alive && (ns->count == 2u || ns->count == 3u)) ||
                    (!ns->alive && ns->count == 3u);
        if (live) {
            if (!cellset_add(&next, ns->x, ns->y)) {
                cellset_free(&next);
                nbrmap_free(&nm);
                return;
            }
        }
    }

    nbrmap_free(&nm);
    cellset_free(&app->cells);
    app->cells = next;
    app->gen++;
    app->dirty = true;
}

static void stamp_preset(LifeApp *app, int idx, int64_t anchor_x, int64_t anchor_y) {
    if (idx < 0 || (size_t)idx >= app->preset_count) return;
    const Preset *p = &app->presets[idx];
    int64_t tw = 0, th = 0;
    preset_transformed_dims(p, app->rot, &tw, &th);
    int64_t base_x = anchor_x - tw / 2;
    int64_t base_y = anchor_y - th / 2;

    for (size_t i = 0; i < p->cell_count; i++) {
        int64_t rx = 0, ry = 0;
        preset_transform_cell(p, app->rot, app->flip_x, p->cells[i].dx, p->cells[i].dy, &rx, &ry);
        int64_t gx = base_x + rx;
        int64_t gy = base_y + ry;
        if (!app->infinite) {
            if (app->wrap) {
                gx = wrap_mod64(gx, app->fin_w);
                gy = wrap_mod64(gy, app->fin_h);
            } else if (!in_finite_bounds(app, gx, gy)) {
                continue;
            }
        } else {
            gx = clamp_coord(gx);
            gy = clamp_coord(gy);
        }
        (void)cellset_add(&app->cells, gx, gy);
    }
    app->dirty = true;
}

static void randomize_field(LifeApp *app) {
    int cp = cell_px(app);
    int64_t x0, x1, y0, y1;
    if (app->infinite) {
        x0 = screen_to_grid_x(app, app->cv_x + 2);
        x1 = screen_to_grid_x(app, app->cv_x + app->cv_w - 2);
        y0 = screen_to_grid_y(app, app->cv_y + 2);
        y1 = screen_to_grid_y(app, app->cv_y + app->cv_h - 2);
        if (x1 - x0 > 120) { int64_t mid = app->cam_x; x0 = mid - 60; x1 = mid + 60; }
        if (y1 - y0 > 80)  { int64_t mid = app->cam_y; y0 = mid - 40; y1 = mid + 40; }
    } else {
        int64_t vx0 = screen_to_grid_x(app, app->cv_x);
        int64_t vx1 = screen_to_grid_x(app, app->cv_x + app->cv_w);
        int64_t vy0 = screen_to_grid_y(app, app->cv_y);
        int64_t vy1 = screen_to_grid_y(app, app->cv_y + app->cv_h);
        x0 = vx0 > 0 ? vx0 : 0;
        y0 = vy0 > 0 ? vy0 : 0;
        x1 = vx1 < app->fin_w - 1 ? vx1 : app->fin_w - 1;
        y1 = vy1 < app->fin_h - 1 ? vy1 : app->fin_h - 1;
        if (cp < 2) {
            if (x1 - x0 > 200) { x0 = app->cam_x - 100; x1 = app->cam_x + 100; if (x0 < 0) x0 = 0; if (x1 >= app->fin_w) x1 = app->fin_w - 1; }
            if (y1 - y0 > 140) { y0 = app->cam_y - 70;  y1 = app->cam_y + 70;  if (y0 < 0) y0 = 0; if (y1 >= app->fin_h) y1 = app->fin_h - 1; }
        }
    }

    uint32_t pct = (uint32_t)(app->rand_pct < 1 ? 1 : (app->rand_pct > 90 ? 90 : app->rand_pct));
    for (int64_t y = y0; y <= y1; y++) {
        for (int64_t x = x0; x <= x1; x++) {
            if ((rng_next(app) % 100u) < pct) {
                (void)cellset_add(&app->cells, x, y);
            }
        }
    }
    app->dirty = true;
}

static void zoom_at(LifeApp *app, int delta, int mx, int my) {
    int old_idx = app->zoom_idx;
    int new_idx = old_idx + delta;
    if (new_idx < 0) new_idx = 0;
    if (new_idx >= ZOOM_COUNT) new_idx = ZOOM_COUNT - 1;
    if (new_idx == old_idx) return;

    bool inside = ipo_ui_pt_in_rect(mx, my, app->cv_x, app->cv_y, app->cv_w, app->cv_h);
    int64_t before_x = inside ? screen_to_grid_x(app, mx) : app->cam_x;
    int64_t before_y = inside ? screen_to_grid_y(app, my) : app->cam_y;
    app->zoom_idx = new_idx;
    if (inside) {
        int64_t after_x = screen_to_grid_x(app, mx);
        int64_t after_y = screen_to_grid_y(app, my);
        app->cam_x = clamp_coord(app->cam_x + (before_x - after_x));
        app->cam_y = clamp_coord(app->cam_y + (before_y - after_y));
    }
    app->dirty = true;
}

static void open_board_modal(LifeApp *app) {
    app->modal_open = true;
    app->edit_infinite = app->infinite;
    app->edit_wrap = app->wrap;
    app->edit_rand_pct = app->rand_pct;
    app->edit_focus = 0;
    fmt_i64(app->fin_w, app->edit_w_str, sizeof(app->edit_w_str));
    fmt_i64(app->fin_h, app->edit_h_str, sizeof(app->edit_h_str));
    app->dirty = true;
}

static void apply_board_modal(LifeApp *app) {
    app->infinite = app->edit_infinite;
    app->wrap = app->edit_wrap;
    app->fin_w = parse_positive_i64(app->edit_w_str, app->fin_w);
    app->fin_h = parse_positive_i64(app->edit_h_str, app->fin_h);
    if (app->fin_w < 1) app->fin_w = 1;
    if (app->fin_h < 1) app->fin_h = 1;
    app->rand_pct = app->edit_rand_pct;
    if (!app->infinite) {
        clip_cells_to_finite(app);
    }
    center_view(app);
    app->modal_open = false;
    app->dirty = true;
}

/* ========================================================================= */
/* Rendering                                                                 */
/* ========================================================================= */

static void blend_rect(uint32_t *fb, int fw, int fh,
                       int x, int y, int w, int h, uint32_t col, int alpha_pct) {
    if (!fb || w <= 0 || h <= 0) return;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > fw ? fw : x + w;
    int y1 = y + h > fh ? fh : y + h;
    if (x0 >= x1 || y0 >= y1) return;
    uint32_t sr = (col >> 16) & 0xFFu;
    uint32_t sg = (col >> 8) & 0xFFu;
    uint32_t sb = col & 0xFFu;
    uint32_t a = (uint32_t)(alpha_pct < 0 ? 0 : (alpha_pct > 100 ? 100 : alpha_pct));
    uint32_t ia = 100u - a;
    for (int ry = y0; ry < y1; ry++) {
        uint32_t *row = fb + ry * fw;
        for (int rx = x0; rx < x1; rx++) {
            uint32_t dst = row[rx];
            uint32_t dr = (dst >> 16) & 0xFFu;
            uint32_t dg = (dst >> 8) & 0xFFu;
            uint32_t db = dst & 0xFFu;
            uint32_t rr = (sr * a + dr * ia) / 100u;
            uint32_t rg = (sg * a + dg * ia) / 100u;
            uint32_t rb = (sb * a + db * ia) / 100u;
            row[rx] = 0xFF000000u | (rr << 16) | (rg << 8) | rb;
        }
    }
}

static void fill_rect_clip(uint32_t *fb, int fw, int fh,
                           int cx0, int cy0, int cx1, int cy1,
                           int x, int y, int w, int h, uint32_t col) {
    if (w <= 0 || h <= 0) return;
    int x0 = x < cx0 ? cx0 : x;
    int y0 = y < cy0 ? cy0 : y;
    int x1 = x + w > cx1 ? cx1 : x + w;
    int y1 = y + h > cy1 ? cy1 : y + h;
    if (x0 >= x1 || y0 >= y1) return;
    ipo_ui_fill_rect(fb, fw, fh, x0, y0, x1 - x0, y1 - y0, col);
}

static void draw_btn(LifeApp *app, int x, int y, int w, int h, const char *label,
                     uint32_t bg, uint32_t hi, uint32_t fg, int id) {
    uint32_t *fb = app->fb;
    int fw = app->scr_w, fh = app->scr_h;
    bool hover = ipo_ui_pt_in_rect(app->mouse_x, app->mouse_y, x, y, w, h);
    uint32_t fill = bg;
    if (hover && !app->modal_open) {
        uint32_t r = ((bg >> 16) & 0xFFu) + 18u;
        uint32_t g = ((bg >> 8) & 0xFFu) + 18u;
        uint32_t b = (bg & 0xFFu) + 22u;
        if (r > 255u) r = 255u;
        if (g > 255u) g = 255u;
        if (b > 255u) b = 255u;
        fill = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
    ipo_ui_draw_bevel(fb, fw, fh, x, y, w, h, 1, hi, COL_BTN_LO, fill);
    ipo_ui_draw_text_centered(fb, fw, fh, x, y, w, h, label, 1, fg);
    if (id != 0) add_btn(app, x, y, w, h, id);
}

static void draw_modal_btn(LifeApp *app, int x, int y, int w, int h, const char *label,
                           uint32_t bg, uint32_t hi, uint32_t fg, int id) {
    uint32_t *fb = app->fb;
    int fw = app->scr_w, fh = app->scr_h;
    bool hover = ipo_ui_pt_in_rect(app->mouse_x, app->mouse_y, x, y, w, h);
    uint32_t fill = bg;
    if (hover) {
        uint32_t r = ((bg >> 16) & 0xFFu) + 20u;
        uint32_t g = ((bg >> 8) & 0xFFu) + 20u;
        uint32_t b = (bg & 0xFFu) + 24u;
        if (r > 255u) r = 255u;
        if (g > 255u) g = 255u;
        if (b > 255u) b = 255u;
        fill = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
    ipo_ui_draw_bevel(fb, fw, fh, x, y, w, h, 1, hi, COL_BTN_LO, fill);
    ipo_ui_draw_text_centered(fb, fw, fh, x, y, w, h, label, 1, fg);
    if (id != 0) add_btn(app, x, y, w, h, id);
}

static void draw_text_clipped(uint32_t *fb, int fw, int fh,
                              int x, int y, int max_chars, const char *s, uint32_t col) {
    if (!s || max_chars <= 0) return;
    char tmp[128];
    int n = 0;
    while (s[n] && n < max_chars && n < (int)sizeof(tmp) - 1) {
        tmp[n] = s[n];
        n++;
    }
    tmp[n] = '\0';
    ipo_ui_draw_text(fb, fw, fh, x, y, tmp, 1, col);
}

static void render_canvas(LifeApp *app) {
    uint32_t *fb = app->fb;
    int fw = app->scr_w, fh = app->scr_h;
    int cx0 = app->cv_x, cy0 = app->cv_y;
    int cx1 = app->cv_x + app->cv_w;
    int cy1 = app->cv_y + app->cv_h;
    int cp = cell_px(app);
    int ox = app->cv_x + app->cv_w / 2;
    int oy = app->cv_y + app->cv_h / 2;

    if (app->infinite) {
        ipo_ui_fill_rect(fb, fw, fh, cx0, cy0, app->cv_w, app->cv_h, COL_BG);
    } else {
        ipo_ui_fill_rect(fb, fw, fh, cx0, cy0, app->cv_w, app->cv_h, COL_OUTSIDE_BG);
        int64_t lx = (int64_t)ox + (0 - app->cam_x) * (int64_t)cp;
        int64_t ty = (int64_t)oy + (0 - app->cam_y) * (int64_t)cp;
        int64_t rx = (int64_t)ox + (app->fin_w - app->cam_x) * (int64_t)cp;
        int64_t by = (int64_t)oy + (app->fin_h - app->cam_y) * (int64_t)cp;
        int64_t bx0 = lx < cx0 ? cx0 : lx;
        int64_t by0 = ty < cy0 ? cy0 : ty;
        int64_t bx1 = rx > cx1 ? cx1 : rx;
        int64_t by1 = by > cy1 ? cy1 : by;
        if (bx0 < bx1 && by0 < by1) {
            ipo_ui_fill_rect(fb, fw, fh, (int)bx0, (int)by0, (int)(bx1 - bx0), (int)(by1 - by0), COL_BG);
        }
    }

    int64_t vis_x0 = screen_to_grid_x(app, cx0) - 1;
    int64_t vis_x1 = screen_to_grid_x(app, cx1 - 1) + 1;
    int64_t vis_y0 = screen_to_grid_y(app, cy0) - 1;
    int64_t vis_y1 = screen_to_grid_y(app, cy1 - 1) + 1;

    /* Grid lines */
    if (app->show_grid && cp >= 5) {
        int64_t gx_start = vis_x0;
        int64_t gx_end = vis_x1;
        int64_t gy_start = vis_y0;
        int64_t gy_end = vis_y1;
        if (!app->infinite) {
            if (gx_start < 0) gx_start = 0;
            if (gx_end > app->fin_w) gx_end = app->fin_w;
            if (gy_start < 0) gy_start = 0;
            if (gy_end > app->fin_h) gy_end = app->fin_h;
        }
        int gline_y0 = cy0, gline_y1 = cy1;
        int gline_x0 = cx0, gline_x1 = cx1;
        if (!app->infinite) {
            int64_t ty = (int64_t)oy + (0 - app->cam_y) * (int64_t)cp;
            int64_t by = (int64_t)oy + (app->fin_h - app->cam_y) * (int64_t)cp;
            int64_t lx = (int64_t)ox + (0 - app->cam_x) * (int64_t)cp;
            int64_t rx = (int64_t)ox + (app->fin_w - app->cam_x) * (int64_t)cp;
            if (ty > gline_y0) gline_y0 = (int)(ty > cy1 ? cy1 : ty);
            if (by < gline_y1) gline_y1 = (int)(by < cy0 ? cy0 : by);
            if (lx > gline_x0) gline_x0 = (int)(lx > cx1 ? cx1 : lx);
            if (rx < gline_x1) gline_x1 = (int)(rx < cx0 ? cx0 : rx);
        }
        if (gline_y0 < gline_y1 && gline_x0 < gline_x1) {
            for (int64_t gx = gx_start; gx <= gx_end; gx++) {
                int64_t sx = (int64_t)ox + (gx - app->cam_x) * (int64_t)cp;
                if (sx >= cx0 && sx < cx1) {
                    uint32_t col = (app->infinite && gx == 0) ? COL_AXIS :
                                   ((gx % 10 == 0) ? COL_GRID_MAJOR : COL_GRID);
                    ipo_ui_fill_rect(fb, fw, fh, (int)sx, gline_y0, 1, gline_y1 - gline_y0, col);
                }
            }
            for (int64_t gy = gy_start; gy <= gy_end; gy++) {
                int64_t sy = (int64_t)oy + (gy - app->cam_y) * (int64_t)cp;
                if (sy >= cy0 && sy < cy1) {
                    uint32_t col = (app->infinite && gy == 0) ? COL_AXIS :
                                   ((gy % 10 == 0) ? COL_GRID_MAJOR : COL_GRID);
                    ipo_ui_fill_rect(fb, fw, fh, gline_x0, (int)sy, gline_x1 - gline_x0, 1, col);
                }
            }
        }
    } else if (app->infinite) {
        /* Always show subtle origin crosshair in infinite mode */
        int64_t sx0 = (int64_t)ox + (0 - app->cam_x) * (int64_t)cp;
        int64_t sy0 = (int64_t)oy + (0 - app->cam_y) * (int64_t)cp;
        if (sx0 >= cx0 && sx0 < cx1) ipo_ui_fill_rect(fb, fw, fh, (int)sx0, cy0, 1, app->cv_h, COL_GRID_MAJOR);
        if (sy0 >= cy0 && sy0 < cy1) ipo_ui_fill_rect(fb, fw, fh, cx0, (int)sy0, app->cv_w, 1, COL_GRID_MAJOR);
    }

    /* Live cells */
    int pad = (cp >= 5) ? 1 : 0;
    int cell_draw = cp - pad;
    if (cell_draw < 1) cell_draw = 1;
    for (size_t i = 0; i < app->cells.cap; i++) {
        const CellSlot *s = &app->cells.slots[i];
        if (s->state != 1u) continue;
        if (s->x < vis_x0 || s->x > vis_x1 || s->y < vis_y0 || s->y > vis_y1) continue;
        int64_t sx = (int64_t)ox + (s->x - app->cam_x) * (int64_t)cp + pad;
        int64_t sy = (int64_t)oy + (s->y - app->cam_y) * (int64_t)cp + pad;
        if (sx >= cx1 || sy >= cy1 || sx + cell_draw <= cx0 || sy + cell_draw <= cy0) continue;
        fill_rect_clip(fb, fw, fh, cx0, cy0, cx1, cy1, (int)sx, (int)sy, cell_draw, cell_draw, COL_CELL);
        if (cell_draw >= 6) {
            fill_rect_clip(fb, fw, fh, cx0, cy0, cx1, cy1, (int)sx + 1, (int)sy + 1, cell_draw - 2, 1, COL_CELL_HI);
        }
    }

    /* Finite board border */
    if (!app->infinite) {
        int64_t lx = (int64_t)ox + (0 - app->cam_x) * (int64_t)cp;
        int64_t ty = (int64_t)oy + (0 - app->cam_y) * (int64_t)cp;
        int64_t rx = (int64_t)ox + (app->fin_w - app->cam_x) * (int64_t)cp;
        int64_t by = (int64_t)oy + (app->fin_h - app->cam_y) * (int64_t)cp;
        uint32_t bcol = app->wrap ? COL_FIN_BORDER : COL_TEXT_AMBER;
        if (ty >= cy0 - 1 && ty < cy1) {
            int64_t x0 = lx < cx0 ? cx0 : lx;
            int64_t x1 = rx > cx1 ? cx1 : rx;
            if (x0 < x1) ipo_ui_fill_rect(fb, fw, fh, (int)x0, (int)(ty < cy0 ? cy0 : ty), (int)(x1 - x0), 2, bcol);
        }
        if (by >= cy0 && by <= cy1 + 1) {
            int64_t x0 = lx < cx0 ? cx0 : lx;
            int64_t x1 = rx > cx1 ? cx1 : rx;
            int yy = (int)(by - 1);
            if (yy >= cy0 && yy < cy1 && x0 < x1) ipo_ui_fill_rect(fb, fw, fh, (int)x0, yy, (int)(x1 - x0), 2, bcol);
        }
        if (lx >= cx0 - 1 && lx < cx1) {
            int64_t y0 = ty < cy0 ? cy0 : ty;
            int64_t y1 = by > cy1 ? cy1 : by;
            if (y0 < y1) ipo_ui_fill_rect(fb, fw, fh, (int)(lx < cx0 ? cx0 : lx), (int)y0, 2, (int)(y1 - y0), bcol);
        }
        if (rx >= cx0 && rx <= cx1 + 1) {
            int64_t y0 = ty < cy0 ? cy0 : ty;
            int64_t y1 = by > cy1 ? cy1 : by;
            int xx = (int)(rx - 1);
            if (xx >= cx0 && xx < cx1 && y0 < y1) ipo_ui_fill_rect(fb, fw, fh, xx, (int)y0, 2, (int)(y1 - y0), bcol);
        }
    }

    /* Ghost preview or hover cursor */
    if (!app->modal_open && app->hover_canvas) {
        if (app->place_mode && app->selected_preset >= 0 && (size_t)app->selected_preset < app->preset_count) {
            const Preset *p = &app->presets[app->selected_preset];
            int64_t tw = 0, th = 0;
            preset_transformed_dims(p, app->rot, &tw, &th);
            int64_t bx = app->hover_gx - tw / 2;
            int64_t by = app->hover_gy - th / 2;
            for (size_t i = 0; i < p->cell_count; i++) {
                int64_t rx = 0, ry = 0;
                preset_transform_cell(p, app->rot, app->flip_x, p->cells[i].dx, p->cells[i].dy, &rx, &ry);
                int64_t gx = bx + rx;
                int64_t gy = by + ry;
                if (!app->infinite && app->wrap) {
                    gx = wrap_mod64(gx, app->fin_w);
                    gy = wrap_mod64(gy, app->fin_h);
                } else if (!app->infinite && !in_finite_bounds(app, gx, gy)) {
                    continue;
                }
                int64_t sx = (int64_t)ox + (gx - app->cam_x) * (int64_t)cp + pad;
                int64_t sy = (int64_t)oy + (gy - app->cam_y) * (int64_t)cp + pad;
                int x0 = (int)(sx < cx0 ? cx0 : sx);
                int y0 = (int)(sy < cy0 ? cy0 : sy);
                int x1 = (int)(sx + cell_draw > cx1 ? cx1 : sx + cell_draw);
                int y1 = (int)(sy + cell_draw > cy1 ? cy1 : sy + cell_draw);
                if (x0 < x1 && y0 < y1) {
                    blend_rect(fb, fw, fh, x0, y0, x1 - x0, y1 - y0, COL_GHOST, 58);
                    if (cell_draw >= 6 && x1 - x0 >= 4 && y1 - y0 >= 4) {
                        ipo_ui_draw_rect(fb, fw, fh, x0, y0, x1 - x0, y1 - y0, 1, COL_GHOST_EDGE);
                    }
                }
            }
        } else if (cp >= 4) {
            int64_t sx = (int64_t)ox + (app->hover_gx - app->cam_x) * (int64_t)cp;
            int64_t sy = (int64_t)oy + (app->hover_gy - app->cam_y) * (int64_t)cp;
            if (sx >= cx0 && sy >= cy0 && sx + cp <= cx1 && sy + cp <= cy1) {
                ipo_ui_draw_rect(fb, fw, fh, (int)sx, (int)sy, cp + (pad ? 1 : 0), cp + (pad ? 1 : 0), 1, COL_HOVER);
            }
        }
    }
}

static void render_toolbar(LifeApp *app) {
    uint32_t *fb = app->fb;
    int fw = app->scr_w, fh = app->scr_h;
    ipo_ui_fill_rect(fb, fw, fh, 0, 0, fw, app->top_h, COL_BAR_BG);
    ipo_ui_fill_rect(fb, fw, fh, 0, app->top_h - 1, fw, 1, COL_PANEL_LINE);

    int x = 6;
    int y = 6;
    int bh = 26;

    if (app->running) {
        draw_btn(app, x, y, 62, bh, "PAUSE", COL_BTN_WARN, COL_BTN_WARN_HI, COL_TEXT, BTN_PLAY);
    } else {
        draw_btn(app, x, y, 62, bh, "PLAY", COL_BTN_ON, COL_BTN_ON_HI, COL_TEXT, BTN_PLAY);
    }
    x += 66;

    draw_btn(app, x, y, 48, bh, "STEP", COL_BTN_BG, COL_BTN_HI, COL_TEXT, BTN_STEP);
    x += 52;
    draw_btn(app, x, y, 48, bh, "CLR", COL_BTN_BG, COL_BTN_HI, COL_TEXT, BTN_CLEAR);
    x += 52;
    draw_btn(app, x, y, 48, bh, "RAND", COL_BTN_BG, COL_BTN_HI, COL_TEXT, BTN_RAND);
    x += 56;

    /* Speed control */
    draw_btn(app, x, y, 22, bh, "-", COL_BTN_BG, COL_BTN_HI, COL_TEXT, BTN_TPS_DOWN);
    x += 24;
    char tps_buf[24];
    snprintf(tps_buf, sizeof(tps_buf), "%u TPS", k_tps_levels[app->tps_idx]);
    ipo_ui_fill_rect(fb, fw, fh, x, y, 56, bh, COL_INPUT_BG);
    ipo_ui_draw_rect(fb, fw, fh, x, y, 56, bh, 1, COL_PANEL_LINE);
    ipo_ui_draw_text_centered(fb, fw, fh, x, y, 56, bh, tps_buf, 1, COL_TEXT_CYAN);
    x += 58;
    draw_btn(app, x, y, 22, bh, "+", COL_BTN_BG, COL_BTN_HI, COL_TEXT, BTN_TPS_UP);
    x += 30;

    draw_btn(app, x, y, 48, bh, "GRID",
             app->show_grid ? COL_BTN_SEL : COL_BTN_BG,
             app->show_grid ? COL_BTN_SEL_HI : COL_BTN_HI,
             COL_TEXT, BTN_GRID);
    x += 54;

    char mode_lbl[32];
    if (app->infinite) {
        snprintf(mode_lbl, sizeof(mode_lbl), "BOARD: INF");
    } else {
        snprintf(mode_lbl, sizeof(mode_lbl), "BOARD: FIN");
    }
    draw_btn(app, x, y, 88, bh, mode_lbl, COL_BTN_SEL, COL_BTN_SEL_HI, COL_TEXT, BTN_BOARD);
    x += 94;

    draw_btn(app, x, y, 54, bh, "HOME", COL_BTN_BG, COL_BTN_HI, COL_TEXT, BTN_CENTER);

    draw_btn(app, fw - 56, y, 50, bh, "QUIT", COL_BTN_QUIT, COL_BTN_QUIT_HI, COL_TEXT, BTN_QUIT);
}

static void render_preset_preview(LifeApp *app, const Preset *p, int x, int y, int w, int h) {
    uint32_t *fb = app->fb;
    int fw = app->scr_w, fh = app->scr_h;
    ipo_ui_fill_rect(fb, fw, fh, x, y, w, h, COL_INPUT_BG);
    ipo_ui_draw_rect(fb, fw, fh, x, y, w, h, 1, COL_PANEL_LINE);
    if (!p || p->cell_count == 0) return;

    int64_t tw = 0, th = 0;
    preset_transformed_dims(p, app->rot, &tw, &th);
    if (tw <= 0 || th <= 0) return;

    int pad = 6;
    int aw = w - pad * 2;
    int ah = h - pad * 2;
    if (aw <= 0 || ah <= 0) return;

    int64_t sx_scale = (int64_t)aw / tw;
    int64_t sy_scale = (int64_t)ah / th;
    int scale = (int)(sx_scale < sy_scale ? sx_scale : sy_scale);
    if (scale < 1) scale = 1;
    if (scale > 12) scale = 12;

    int draw_w = (int)(tw * scale);
    int draw_h = (int)(th * scale);
    int ox = x + (w - draw_w) / 2;
    int oy = y + (h - draw_h) / 2;
    int gap = (scale >= 4) ? 1 : 0;

    for (size_t i = 0; i < p->cell_count; i++) {
        int64_t rx = 0, ry = 0;
        preset_transform_cell(p, app->rot, app->flip_x, p->cells[i].dx, p->cells[i].dy, &rx, &ry);
        int px = ox + (int)((rx * draw_w) / tw);
        int py = oy + (int)((ry * draw_h) / th);
        int cw = scale - gap;
        if (cw < 1) cw = 1;
        fill_rect_clip(fb, fw, fh, x + 1, y + 1, x + w - 1, y + h - 1, px, py, cw, cw, COL_TEXT_MINT);
    }
}

static void render_sidebar(LifeApp *app) {
    uint32_t *fb = app->fb;
    int fw = app->scr_w, fh = app->scr_h;
    int sx = app->side_x, sy = app->side_y, sw = app->side_w, sh = app->side_h;

    ipo_ui_fill_rect(fb, fw, fh, sx, sy, sw, sh, COL_PANEL_BG);
    ipo_ui_fill_rect(fb, fw, fh, sx, sy, 1, sh, COL_PANEL_LINE);

    /* Header */
    ipo_ui_draw_text(fb, fw, fh, sx + 8, sy + 10, "PRESETS", 1, COL_TEXT_CYAN);
    char cnt_buf[24];
    char nbuf[16];
    fmt_u64((uint64_t)app->preset_count, nbuf, sizeof(nbuf));
    snprintf(cnt_buf, sizeof(cnt_buf), "(%s)", nbuf);
    ipo_ui_draw_text(fb, fw, fh, sx + 56, sy + 10, cnt_buf, 1, COL_TEXT_DIM);
    draw_btn(app, sx + sw - 46, sy + 4, 40, 20, "RLD", COL_BTN_BG, COL_BTN_HI, COL_TEXT, BTN_RELOAD);

    /* Preset list box */
    int lx = sx + 6;
    int ly = app->list_y;
    int lw = sw - 12;
    int lh = app->list_h;
    ipo_ui_fill_rect(fb, fw, fh, lx, ly, lw, lh, COL_INPUT_BG);
    ipo_ui_draw_rect(fb, fw, fh, lx, ly, lw, lh, 1, COL_PANEL_LINE);

    int vis_rows = (lh - 2) / app->row_h;
    if (vis_rows < 1) vis_rows = 1;
    int max_scroll = (int)app->preset_count - vis_rows;
    if (max_scroll < 0) max_scroll = 0;
    if (app->preset_scroll > max_scroll) app->preset_scroll = max_scroll;
    if (app->preset_scroll < 0) app->preset_scroll = 0;

    if (app->preset_count == 0) {
        ipo_ui_draw_text_centered(fb, fw, fh, lx, ly, lw, lh, "No files in", 1, COL_TEXT_DIM);
        ipo_ui_draw_text_centered(fb, fw, fh, lx, ly + 14, lw, lh, "/data/life", 1, COL_TEXT_AMBER);
    } else {
        int max_chars = (lw - 12) / 6;
        for (int r = 0; r < vis_rows; r++) {
            int idx = app->preset_scroll + r;
            if ((size_t)idx >= app->preset_count) break;
            const Preset *p = &app->presets[idx];
            int ry = ly + 1 + r * app->row_h;
            bool sel = (idx == app->selected_preset);
            bool hov = !app->modal_open && ipo_ui_pt_in_rect(app->mouse_x, app->mouse_y, lx + 1, ry, lw - 2, app->row_h);
            uint32_t row_bg = sel ? COL_BTN_SEL : (hov ? 0xFF1A2638u : COL_INPUT_BG);
            ipo_ui_fill_rect(fb, fw, fh, lx + 1, ry, lw - 2, app->row_h, row_bg);
            if (sel) {
                ipo_ui_fill_rect(fb, fw, fh, lx + 1, ry, 3, app->row_h, COL_TEXT_CYAN);
            }
            draw_text_clipped(fb, fw, fh, lx + 8, ry + 6, max_chars, p->name, sel ? COL_TEXT : 0xFFC6D4E6u);
            add_btn(app, lx + 1, ry, lw - 2, app->row_h, BTN_PRESET_BASE + idx);
        }
    }

    /* Scroll buttons */
    int scy = ly + lh + 2;
    draw_btn(app, lx, scy, (lw - 4) / 2, 18, "UP", COL_BTN_BG, COL_BTN_HI, COL_TEXT, BTN_LIST_UP);
    draw_btn(app, lx + (lw - 4) / 2 + 4, scy, (lw - 4) / 2, 18, "DOWN", COL_BTN_BG, COL_BTN_HI, COL_TEXT, BTN_LIST_DOWN);

    /* Selected preset info + mini preview + tool controls */
    int py = scy + 22;
    const Preset *sel_p = (app->selected_preset >= 0 && (size_t)app->selected_preset < app->preset_count)
                          ? &app->presets[app->selected_preset] : NULL;

    int prev_h = 68;
    render_preset_preview(app, sel_p, lx, py, lw, prev_h);
    py += prev_h + 6;

    if (sel_p) {
        char wb[20], hb[20], sz[48];
        fmt_i64(sel_p->w, wb, sizeof(wb));
        fmt_i64(sel_p->h, hb, sizeof(hb));
        snprintf(sz, sizeof(sz), "%sx%s  R%d%s", wb, hb, (app->rot & 3) * 90, app->flip_x ? " FLIP" : "");
        draw_text_clipped(fb, fw, fh, lx, py, lw / 6, sz, COL_TEXT_AMBER);
        py += 11;
        draw_text_clipped(fb, fw, fh, lx, py, lw / 6, sel_p->desc, COL_TEXT_DIM);
        py += 11;
        draw_text_clipped(fb, fw, fh, lx, py, lw / 6, sel_p->filename, 0xFF60748Cu);
    } else {
        ipo_ui_draw_text(fb, fw, fh, lx, py, "Add .txt/.cells/.rle", 1, COL_TEXT_DIM);
        py += 11;
        ipo_ui_draw_text(fb, fw, fh, lx, py, "to /data/life", 1, COL_TEXT_DIM);
        py += 11;
    }

    int by = sy + sh - 52;
    if (app->place_mode && sel_p) {
        draw_btn(app, lx, by, lw, 22, "MODE: PLACE (ESC)", COL_BTN_ON, COL_BTN_ON_HI, COL_TEXT, BTN_TOOL_PLACE);
    } else {
        draw_btn(app, lx, by, lw, 22, "PLACE PRESET", COL_BTN_SEL, COL_BTN_SEL_HI, COL_TEXT, BTN_TOOL_PLACE);
    }
    draw_btn(app, lx, by + 26, (lw - 4) / 2, 22, "ROT (R)", COL_BTN_BG, COL_BTN_HI, COL_TEXT, BTN_ROT);
    draw_btn(app, lx + (lw - 4) / 2 + 4, by + 26, (lw - 4) / 2, 22, "FLIP (F)", COL_BTN_BG, COL_BTN_HI, COL_TEXT, BTN_FLIP);
}

static void render_statusbar(LifeApp *app) {
    uint32_t *fb = app->fb;
    int fw = app->scr_w, fh = app->scr_h;
    int y = fh - app->bot_h;
    ipo_ui_fill_rect(fb, fw, fh, 0, y, fw, app->bot_h, COL_BAR_BG);
    ipo_ui_fill_rect(fb, fw, fh, 0, y, fw, 1, COL_PANEL_LINE);

    char gbuf[24], lbuf[24], xb[24], yb[24], wb[24], hb[24];
    fmt_u64(app->gen, gbuf, sizeof(gbuf));
    fmt_u64((uint64_t)app->cells.count, lbuf, sizeof(lbuf));
    fmt_i64(app->hover_gx, xb, sizeof(xb));
    fmt_i64(app->hover_gy, yb, sizeof(yb));

    char mode_str[64];
    if (app->infinite) {
        snprintf(mode_str, sizeof(mode_str), "INF");
    } else {
        fmt_i64(app->fin_w, wb, sizeof(wb));
        fmt_i64(app->fin_h, hb, sizeof(hb));
        snprintf(mode_str, sizeof(mode_str), "%sx%s %s", wb, hb, app->wrap ? "WRAP" : "CLIP");
    }

    char left[192];
    snprintf(left, sizeof(left), "GEN:%s  LIVE:%s  %s  XY:(%s,%s)  Z:%dpx",
             gbuf, lbuf, mode_str, xb, yb, cell_px(app));
    draw_text_clipped(fb, fw, fh, 8, y + 9, (fw - 230) / 6, left, COL_TEXT);

    const char *hint = app->place_mode ? "LMB:Stamp RMB:Draw R/F:Turn" : "LMB:Draw RMB:Pan Whl:Zoom";
    int tw = ipo_ui_text_width(hint, 1);
    ipo_ui_draw_text(fb, fw, fh, fw - tw - 8, y + 9, hint, 1, COL_TEXT_DIM);
}

static void render_board_modal(LifeApp *app) {
    uint32_t *fb = app->fb;
    int fw = app->scr_w, fh = app->scr_h;
    blend_rect(fb, fw, fh, 0, 0, fw, fh, 0xFF000000u, 55);

    int mw = 396;
    int mh = 296;
    int mx = (fw - mw) / 2;
    int my = (fh - mh) / 2;
    ipo_ui_draw_bevel(fb, fw, fh, mx, my, mw, mh, 2, COL_BTN_SEL_HI, 0xFF203854u, COL_MODAL_BG);
    ipo_ui_fill_rect(fb, fw, fh, mx + 2, my + 2, mw - 4, 28, 0xFF1A2A40u);
    ipo_ui_draw_text(fb, fw, fh, mx + 12, my + 12, "BOARD SETTINGS", 1, COL_TEXT_CYAN);

    int y = my + 44;
    ipo_ui_draw_text(fb, fw, fh, mx + 16, y + 6, "Field Size:", 1, COL_TEXT);
    draw_modal_btn(app, mx + 114, y, 122, 24, "INFINITE",
                   app->edit_infinite ? COL_BTN_ON : COL_BTN_BG,
                   app->edit_infinite ? COL_BTN_ON_HI : COL_BTN_HI,
                   COL_TEXT, MOD_INF);
    draw_modal_btn(app, mx + 244, y, 122, 24, "FINITE WxH",
                   !app->edit_infinite ? COL_BTN_SEL : COL_BTN_BG,
                   !app->edit_infinite ? COL_BTN_SEL_HI : COL_BTN_HI,
                   COL_TEXT, MOD_FIN);

    y += 38;
    ipo_ui_draw_text(fb, fw, fh, mx + 16, y + 6, "Edges:", 1, app->edit_infinite ? COL_TEXT_DIM : COL_TEXT);
    draw_modal_btn(app, mx + 114, y, 122, 24, "WRAP (TOROID)",
                   app->edit_wrap ? COL_BTN_SEL : COL_BTN_BG,
                   app->edit_wrap ? COL_BTN_SEL_HI : COL_BTN_HI,
                   app->edit_infinite ? COL_TEXT_DIM : COL_TEXT, MOD_WRAP);
    draw_modal_btn(app, mx + 244, y, 122, 24, "BOUNDED (CLIP)",
                   !app->edit_wrap ? COL_BTN_WARN : COL_BTN_BG,
                   !app->edit_wrap ? COL_BTN_WARN_HI : COL_BTN_HI,
                   app->edit_infinite ? COL_TEXT_DIM : COL_TEXT, MOD_CLIP);

    y += 40;
    ipo_ui_draw_text(fb, fw, fh, mx + 16, y + 6, "Width (W):", 1, app->edit_infinite ? COL_TEXT_DIM : COL_TEXT);
    ipo_ui_fill_rect(fb, fw, fh, mx + 114, y, 112, 24, COL_INPUT_BG);
    ipo_ui_draw_rect(fb, fw, fh, mx + 114, y, 112, 24, 1, app->edit_focus == 1 ? COL_TEXT_CYAN : COL_PANEL_LINE);
    ipo_ui_draw_text(fb, fw, fh, mx + 122, y + 9, app->edit_w_str, 1, app->edit_infinite ? COL_TEXT_DIM : COL_TEXT);
    add_btn(app, mx + 114, y, 112, 24, MOD_W_BOX);
    draw_modal_btn(app, mx + 232, y, 32, 24, "-10", COL_BTN_BG, COL_BTN_HI, COL_TEXT, MOD_W_M10);
    draw_modal_btn(app, mx + 267, y, 28, 24, "-1", COL_BTN_BG, COL_BTN_HI, COL_TEXT, MOD_W_M1);
    draw_modal_btn(app, mx + 298, y, 28, 24, "+1", COL_BTN_BG, COL_BTN_HI, COL_TEXT, MOD_W_P1);
    draw_modal_btn(app, mx + 329, y, 37, 24, "+10", COL_BTN_BG, COL_BTN_HI, COL_TEXT, MOD_W_P10);

    y += 34;
    ipo_ui_draw_text(fb, fw, fh, mx + 16, y + 6, "Height (H):", 1, app->edit_infinite ? COL_TEXT_DIM : COL_TEXT);
    ipo_ui_fill_rect(fb, fw, fh, mx + 114, y, 112, 24, COL_INPUT_BG);
    ipo_ui_draw_rect(fb, fw, fh, mx + 114, y, 112, 24, 1, app->edit_focus == 2 ? COL_TEXT_CYAN : COL_PANEL_LINE);
    ipo_ui_draw_text(fb, fw, fh, mx + 122, y + 9, app->edit_h_str, 1, app->edit_infinite ? COL_TEXT_DIM : COL_TEXT);
    add_btn(app, mx + 114, y, 112, 24, MOD_H_BOX);
    draw_modal_btn(app, mx + 232, y, 32, 24, "-10", COL_BTN_BG, COL_BTN_HI, COL_TEXT, MOD_H_M10);
    draw_modal_btn(app, mx + 267, y, 28, 24, "-1", COL_BTN_BG, COL_BTN_HI, COL_TEXT, MOD_H_M1);
    draw_modal_btn(app, mx + 298, y, 28, 24, "+1", COL_BTN_BG, COL_BTN_HI, COL_TEXT, MOD_H_P1);
    draw_modal_btn(app, mx + 329, y, 37, 24, "+10", COL_BTN_BG, COL_BTN_HI, COL_TEXT, MOD_H_P10);

    y += 36;
    ipo_ui_draw_text(fb, fw, fh, mx + 16, y + 6, "Random %:", 1, COL_TEXT);
    draw_modal_btn(app, mx + 114, y, 36, 24, "-5", COL_BTN_BG, COL_BTN_HI, COL_TEXT, MOD_DENS_M);
    char dbuf[16];
    snprintf(dbuf, sizeof(dbuf), "%d%%", app->edit_rand_pct);
    ipo_ui_fill_rect(fb, fw, fh, mx + 154, y, 58, 24, COL_INPUT_BG);
    ipo_ui_draw_rect(fb, fw, fh, mx + 154, y, 58, 24, 1, COL_PANEL_LINE);
    ipo_ui_draw_text_centered(fb, fw, fh, mx + 154, y, 58, 24, dbuf, 1, COL_TEXT_MINT);
    draw_modal_btn(app, mx + 216, y, 36, 24, "+5", COL_BTN_BG, COL_BTN_HI, COL_TEXT, MOD_DENS_P);
    draw_modal_btn(app, mx + 268, y, 98, 24, "CENTER VIEW", COL_BTN_BG, COL_BTN_HI, COL_TEXT, MOD_CENTER);

    y += 42;
    ipo_ui_draw_text(fb, fw, fh, mx + 16, y, "Click W/H box to type any positive integer.", 1, COL_TEXT_DIM);

    y = my + mh - 36;
    draw_modal_btn(app, mx + mw - 188, y, 86, 26, "CANCEL", COL_BTN_BG, COL_BTN_HI, COL_TEXT, MOD_CANCEL);
    draw_modal_btn(app, mx + mw - 94, y, 80, 26, "APPLY", COL_BTN_ON, COL_BTN_ON_HI, COL_TEXT, MOD_APPLY);
}

static void render_all(LifeApp *app) {
    app->btn_count = 0;
    render_canvas(app);
    render_toolbar(app);
    render_sidebar(app);
    render_statusbar(app);
    if (app->modal_open) {
        render_board_modal(app);
    }
    ipo_game_present_xrgb32(app->os, app->fb);
    app->dirty = false;
}

/* ========================================================================= */
/* Input handling                                                            */
/* ========================================================================= */

static void adjust_dim_str(char *buf, size_t cap, int64_t delta) {
    int64_t v = parse_positive_i64(buf, 64);
    if (delta < 0 && v <= -delta) v = 1;
    else if (delta > 0 && v > LIFE_COORD_MAX - delta) v = LIFE_COORD_MAX;
    else v += delta;
    if (v < 1) v = 1;
    fmt_i64(v, buf, cap);
}

static void handle_ui_click(LifeApp *app, int id) {
    if (app->modal_open) {
        switch (id) {
            case MOD_INF: app->edit_infinite = true; app->edit_focus = 0; break;
            case MOD_FIN: app->edit_infinite = false; break;
            case MOD_WRAP: app->edit_wrap = true; break;
            case MOD_CLIP: app->edit_wrap = false; break;
            case MOD_W_BOX: app->edit_infinite = false; app->edit_focus = 1; break;
            case MOD_H_BOX: app->edit_infinite = false; app->edit_focus = 2; break;
            case MOD_W_M10: app->edit_infinite = false; adjust_dim_str(app->edit_w_str, sizeof(app->edit_w_str), -10); break;
            case MOD_W_M1:  app->edit_infinite = false; adjust_dim_str(app->edit_w_str, sizeof(app->edit_w_str), -1);  break;
            case MOD_W_P1:  app->edit_infinite = false; adjust_dim_str(app->edit_w_str, sizeof(app->edit_w_str), +1);  break;
            case MOD_W_P10: app->edit_infinite = false; adjust_dim_str(app->edit_w_str, sizeof(app->edit_w_str), +10); break;
            case MOD_H_M10: app->edit_infinite = false; adjust_dim_str(app->edit_h_str, sizeof(app->edit_h_str), -10); break;
            case MOD_H_M1:  app->edit_infinite = false; adjust_dim_str(app->edit_h_str, sizeof(app->edit_h_str), -1);  break;
            case MOD_H_P1:  app->edit_infinite = false; adjust_dim_str(app->edit_h_str, sizeof(app->edit_h_str), +1);  break;
            case MOD_H_P10: app->edit_infinite = false; adjust_dim_str(app->edit_h_str, sizeof(app->edit_h_str), +10); break;
            case MOD_DENS_M: app->edit_rand_pct -= 5; if (app->edit_rand_pct < 5) app->edit_rand_pct = 5; break;
            case MOD_DENS_P: app->edit_rand_pct += 5; if (app->edit_rand_pct > 85) app->edit_rand_pct = 85; break;
            case MOD_CENTER: center_view(app); break;
            case MOD_APPLY: apply_board_modal(app); return;
            case MOD_CANCEL: app->modal_open = false; break;
            default: break;
        }
        app->dirty = true;
        return;
    }

    if (id >= BTN_PRESET_BASE) {
        int idx = id - BTN_PRESET_BASE;
        if (idx >= 0 && (size_t)idx < app->preset_count) {
            app->selected_preset = idx;
            app->place_mode = true;
            app->dirty = true;
        }
        return;
    }

    switch (id) {
        case BTN_PLAY:
            app->running = !app->running;
            app->last_step_ms = ipo_game_millis();
            break;
        case BTN_STEP:
            app->running = false;
            step_simulation(app);
            break;
        case BTN_CLEAR:
            app->running = false;
            cellset_clear(&app->cells);
            app->gen = 0;
            break;
        case BTN_RAND:
            randomize_field(app);
            break;
        case BTN_TPS_DOWN:
            if (app->tps_idx > 0) app->tps_idx--;
            break;
        case BTN_TPS_UP:
            if (app->tps_idx < TPS_COUNT - 1) app->tps_idx++;
            break;
        case BTN_GRID:
            app->show_grid = !app->show_grid;
            break;
        case BTN_BOARD:
            open_board_modal(app);
            break;
        case BTN_CENTER:
            center_view(app);
            break;
        case BTN_QUIT:
            ipo_game_request_quit(app->os);
            return;
        case BTN_RELOAD:
            reload_presets(app);
            break;
        case BTN_LIST_UP:
            if (app->preset_scroll > 0) app->preset_scroll--;
            break;
        case BTN_LIST_DOWN:
            app->preset_scroll++;
            break;
        case BTN_TOOL_PLACE:
            if (app->preset_count > 0 && app->selected_preset >= 0) {
                app->place_mode = !app->place_mode;
            }
            break;
        case BTN_ROT:
            app->rot = (app->rot + 1) & 3;
            break;
        case BTN_FLIP:
            app->flip_x = !app->flip_x;
            break;
        default:
            break;
    }
    app->dirty = true;
}

static void handle_mouse_move(LifeApp *app, int mx, int my) {
    app->mouse_x = mx;
    app->mouse_y = my;
    bool in_cv = ipo_ui_pt_in_rect(mx, my, app->cv_x, app->cv_y, app->cv_w, app->cv_h);
    app->hover_canvas = in_cv;

    if (app->dragging_pan) {
        int cp = cell_px(app);
        int64_t dx = (int64_t)(mx - app->pan_start_mx);
        int64_t dy = (int64_t)(my - app->pan_start_my);
        app->cam_x = clamp_coord(app->pan_start_cx - floor_div64(dx, (int64_t)cp));
        app->cam_y = clamp_coord(app->pan_start_cy - floor_div64(dy, (int64_t)cp));
        app->dirty = true;
    }

    if (in_cv) {
        int64_t gx = screen_to_grid_x(app, mx);
        int64_t gy = screen_to_grid_y(app, my);
        if (gx != app->hover_gx || gy != app->hover_gy) {
            app->hover_gx = gx;
            app->hover_gy = gy;
            app->dirty = true;
        }
        if (app->dragging_draw && !app->place_mode && !app->modal_open) {
            if (!app->has_last_draw || gx != app->last_draw_x || gy != app->last_draw_y) {
                if (app->infinite || in_finite_bounds(app, gx, gy)) {
                    if (app->draw_val) (void)cellset_add(&app->cells, gx, gy);
                    else cellset_remove(&app->cells, gx, gy);
                    app->last_draw_x = gx;
                    app->last_draw_y = gy;
                    app->has_last_draw = true;
                    app->dirty = true;
                }
            }
        }
    } else {
        app->dirty = true;
    }
}

static void handle_mouse_down(LifeApp *app, int mx, int my, int button) {
    app->mouse_x = mx;
    app->mouse_y = my;

    if (button == IPO_MBTN_LEFT) {
        if (app->modal_open) app->edit_focus = 0;
        for (size_t i = app->btn_count; i > 0; i--) {
            const UiBtn *b = &app->btns[i - 1];
            if (ipo_ui_pt_in_rect(mx, my, b->x, b->y, b->w, b->h)) {
                handle_ui_click(app, b->id);
                return;
            }
        }
        if (app->modal_open) return;

        if (ipo_ui_pt_in_rect(mx, my, app->cv_x, app->cv_y, app->cv_w, app->cv_h)) {
            int64_t gx = screen_to_grid_x(app, mx);
            int64_t gy = screen_to_grid_y(app, my);
            if (app->place_mode && app->selected_preset >= 0) {
                stamp_preset(app, app->selected_preset, gx, gy);
            } else if (app->infinite || in_finite_bounds(app, gx, gy)) {
                app->draw_val = !cellset_has(&app->cells, gx, gy);
                if (app->draw_val) (void)cellset_add(&app->cells, gx, gy);
                else cellset_remove(&app->cells, gx, gy);
                app->dragging_draw = true;
                app->last_draw_x = gx;
                app->last_draw_y = gy;
                app->has_last_draw = true;
                app->dirty = true;
            }
        }
    } else if (button == IPO_MBTN_RIGHT) {
        if (app->modal_open) {
            app->modal_open = false;
            app->dirty = true;
            return;
        }
        if (app->place_mode && ipo_ui_pt_in_rect(mx, my, app->cv_x, app->cv_y, app->cv_w, app->cv_h)) {
            app->place_mode = false;
            app->dirty = true;
            return;
        }
        if (ipo_ui_pt_in_rect(mx, my, app->cv_x, app->cv_y, app->cv_w, app->cv_h)) {
            app->dragging_pan = true;
            app->pan_start_mx = mx;
            app->pan_start_my = my;
            app->pan_start_cx = app->cam_x;
            app->pan_start_cy = app->cam_y;
        }
    } else if (button == IPO_MBTN_MIDDLE) {
        if (!app->modal_open && ipo_ui_pt_in_rect(mx, my, app->cv_x, app->cv_y, app->cv_w, app->cv_h)) {
            app->dragging_pan = true;
            app->pan_start_mx = mx;
            app->pan_start_my = my;
            app->pan_start_cx = app->cam_x;
            app->pan_start_cy = app->cam_y;
        }
    }
}

static void handle_mouse_up(LifeApp *app, int button) {
    if (button == IPO_MBTN_LEFT) {
        app->dragging_draw = false;
        app->has_last_draw = false;
    } else if (button == IPO_MBTN_RIGHT || button == IPO_MBTN_MIDDLE) {
        app->dragging_pan = false;
    }
}

static void handle_key_down(LifeApp *app, const ipo_game_event_t *ev) {
    if (app->modal_open) {
        if (ev->scancode == 0x01u) { /* Esc */
            app->modal_open = false;
            app->dirty = true;
            return;
        }
        if (ev->ascii == '\n') {
            apply_board_modal(app);
            return;
        }
        if (app->edit_focus == 1 || app->edit_focus == 2) {
            char *dst = (app->edit_focus == 1) ? app->edit_w_str : app->edit_h_str;
            size_t cap = sizeof(app->edit_w_str);
            size_t len = strlen(dst);
            if (ev->ascii == '\b') {
                if (len > 0) dst[len - 1] = '\0';
                app->dirty = true;
            } else if (ev->ascii >= '0' && ev->ascii <= '9' && len + 1 < cap) {
                if (len == 1 && dst[0] == '0') dst[0] = ev->ascii;
                else { dst[len] = ev->ascii; dst[len + 1] = '\0'; }
                app->dirty = true;
            }
        }
        return;
    }

    int pan_step = (cell_px(app) <= 3) ? 16 : ((cell_px(app) <= 8) ? 8 : 4);
    if (ev->e0) {
        switch (ev->scancode) {
            case 0x48u: app->cam_y = clamp_coord(app->cam_y - pan_step); app->dirty = true; return;
            case 0x50u: app->cam_y = clamp_coord(app->cam_y + pan_step); app->dirty = true; return;
            case 0x4Bu: app->cam_x = clamp_coord(app->cam_x - pan_step); app->dirty = true; return;
            case 0x4Du: app->cam_x = clamp_coord(app->cam_x + pan_step); app->dirty = true; return;
            case 0x47u: center_view(app); return;
            default: break;
        }
    }

    switch (ev->ascii) {
        case ' ':
            app->running = !app->running;
            app->last_step_ms = ipo_game_millis();
            app->dirty = true;
            break;
        case 'n': case 'N':
            app->running = false;
            step_simulation(app);
            break;
        case 's': case 'S':
            app->cam_y = clamp_coord(app->cam_y + pan_step);
            app->dirty = true;
            break;
        case 'c': case 'C':
            app->running = false;
            cellset_clear(&app->cells);
            app->gen = 0;
            app->dirty = true;
            break;
        case 'g': case 'G':
            randomize_field(app);
            break;
        case 'r': case 'R':
            app->rot = (app->rot + 1) & 3;
            app->dirty = true;
            break;
        case 'f': case 'F':
            app->flip_x = !app->flip_x;
            app->dirty = true;
            break;
        case 'b': case 'B':
            open_board_modal(app);
            break;
        case '0':
            center_view(app);
            break;
        case 'w': case 'W':
            app->cam_y = clamp_coord(app->cam_y - pan_step);
            app->dirty = true;
            break;
        case 'a': case 'A':
            app->cam_x = clamp_coord(app->cam_x - pan_step);
            app->dirty = true;
            break;
        case 'd': case 'D':
            app->cam_x = clamp_coord(app->cam_x + pan_step);
            app->dirty = true;
            break;
        case '+': case '=':
            zoom_at(app, +1, app->mouse_x, app->mouse_y);
            break;
        case '-': case '_':
            zoom_at(app, -1, app->mouse_x, app->mouse_y);
            break;
        case '[':
            if (app->tps_idx > 0) { app->tps_idx--; app->dirty = true; }
            break;
        case ']':
            if (app->tps_idx < TPS_COUNT - 1) { app->tps_idx++; app->dirty = true; }
            break;
        case 27: /* Esc */
            if (app->place_mode) {
                app->place_mode = false;
                app->dirty = true;
            } else {
                ipo_game_request_quit(app->os);
            }
            break;
        default:
            break;
    }
}

int main(void) {
    LifeApp *app = (LifeApp *)calloc(1, sizeof(LifeApp));
    if (!app) return 1;

    app->os = ipo_game_init("Game of Life", 800, 600, true, false);
    if (!app->os) {
        free(app);
        return 1;
    }

    ipo_game_get_size(app->os, &app->scr_w, &app->scr_h);
    app->fb = (uint32_t *)malloc((size_t)app->scr_w * (size_t)app->scr_h * sizeof(uint32_t));
    if (!app->fb) {
        ipo_game_shutdown(app->os);
        free(app);
        return 1;
    }

    compute_layout(app);
    app->infinite = true;
    app->wrap = true;
    app->fin_w = 80;
    app->fin_h = 50;
    app->rand_pct = 24;
    app->tps_idx = 4; /* 10 TPS */
    app->zoom_idx = 6; /* 8 px/cell */
    app->show_grid = true;
    app->rng_state = ipo_game_millis() ^ 0xA5A55A5Au;
    app->mouse_x = app->cv_x + app->cv_w / 2;
    app->mouse_y = app->cv_y + app->cv_h / 2;
    app->dirty = true;

    (void)cellset_init(&app->cells, 128u);
    reload_presets(app);
    center_view(app);

    app->last_step_ms = ipo_game_millis();

    ipo_game_event_t evs[32];
    while (!ipo_game_should_quit(app->os)) {
        int n = ipo_game_poll_events(app->os, evs, 32);
        for (int i = 0; i < n; i++) {
            const ipo_game_event_t *ev = &evs[i];
            switch (ev->type) {
                case IPO_GEV_QUIT:
                    ipo_game_request_quit(app->os);
                    break;
                case IPO_GEV_KEY_DOWN:
                    handle_key_down(app, ev);
                    break;
                case IPO_GEV_MOUSE_MOVE:
                    handle_mouse_move(app, ev->x, ev->y);
                    break;
                case IPO_GEV_MOUSE_DOWN:
                    handle_mouse_down(app, ev->x, ev->y, ev->button);
                    break;
                case IPO_GEV_MOUSE_UP:
                    handle_mouse_up(app, ev->button);
                    break;
                case IPO_GEV_MOUSE_WHEEL:
                    if (!app->modal_open &&
                        ipo_ui_pt_in_rect(ev->x, ev->y, app->side_x, app->list_y, app->side_w, app->list_h)) {
                        app->preset_scroll += (ev->dz > 0) ? -1 : 1;
                        app->dirty = true;
                    } else if (!app->modal_open) {
                        zoom_at(app, (ev->dz > 0) ? +1 : -1, ev->x, ev->y);
                    }
                    break;
                default:
                    break;
            }
        }

        if (app->running && !app->modal_open) {
            uint32_t now = ipo_game_millis();
            uint32_t period_ms = 1000u / k_tps_levels[app->tps_idx];
            if (period_ms < 1u) period_ms = 1u;
            if ((uint32_t)(now - app->last_step_ms) >= period_ms) {
                app->last_step_ms = now;
                step_simulation(app);
            }
        }

        if (app->dirty) {
            render_all(app);
        } else {
            ipo_game_yield();
        }
    }

    cellset_free(&app->cells);
    clear_presets(app);
    free(app->btns);
    free(app->fb);
    ipo_game_shutdown(app->os);
    free(app);
    return 0;
}
