#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <setjmp.h>

#include "common/ipo_game_os.h"
#include "common/ipo_pixel_ui.h"
#include "bsd_compat/curses.h"

/* Linked from third_party/bsd_worm/worm.c */
int bsd_worm_main(int argc, char **argv);
struct body {
    int x, y;
    struct body *prev;
    struct body *next;
};
extern struct body *head, *tail;
extern WINDOW *tv, *stw;
extern int growing, running, slow, score, start_len, visible_len, lastch;

enum {
    MODE_CLASSIC = 0,  /* Original classic grid Snake */
    MODE_BSD_WORM = 1, /* 1980 UC Berkeley worm.c */
    MODE_BLOCKADE = 2  /* 1976 Gremlin Blockade (1P vs AI / 2P) */
};

typedef enum {
    DIR_UP = 0,
    DIR_RIGHT,
    DIR_DOWN,
    DIR_LEFT
} dir_t;

typedef struct {
    int x, y;
} pt_t;

#define SNAKE_W 26
#define SNAKE_H 18
#define SNAKE_MAX (SNAKE_W * SNAKE_H)

#define BLK_W 32
#define BLK_H 20

typedef struct {
    ipo_game_ctx_t *os;
    int scr_w, scr_h;
    uint32_t *fb;

    int mode;
    int pending_mode;
    bool mode_switch_req;
    bool sound_on;
    bool paused;
    int mouse_x, mouse_y;

    /* Classic Snake state */
    pt_t body[SNAKE_MAX];
    int len;
    dir_t dir;
    dir_t dir_q[2];
    int dir_q_cnt;
    pt_t food;
    int classic_score;
    int classic_best;
    bool classic_dead;
    bool wrap_walls;
    uint32_t next_tick_ms;

    /* Blockade 1976 state */
    uint8_t blk_grid[BLK_W * BLK_H]; /* 0=empty, 1=p1, 2=p2 */
    int blk_x[2], blk_y[2];
    dir_t blk_dir[2];
    dir_t blk_next[2];
    int blk_pts[2];
    bool blk_two_p;
    bool blk_round_over;
    int blk_winner; /* 0=draw, 1=p1, 2=p2 */
    uint32_t blk_next_ms;

    /* 1980 BSD Worm virtual terminal state */
    char term_grid[LINES][COLS];
    WINDOW win_stdscr;
    WINDOW win_pool[4];
    int win_used;
    bool worm_dead;
    bool worm_started;
    int worm_best;
    uint32_t worm_next_ms;
    jmp_buf worm_jmp;
    char worm_msg[128];

    uint32_t rng;
} SnakeApp;

static SnakeApp *g_app = NULL;
WINDOW *stdscr = NULL;

static uint32_t next_rng(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x ? x : 0xCAFEBABEu;
    return *s;
}

static void sfx(SnakeApp *a, int freq, int ms, int vol) {
    if (a->sound_on) ipo_game_audio_tone(a->os, freq, ms, vol);
}

/* =========================================================================
 * UI Button Hit Regions
 * ========================================================================= */
typedef struct {
    int x, y, w, h;
    int id;
} BtnRect;

enum {
    BTN_CLASSIC = 1,
    BTN_WORM,
    BTN_BLOCKADE,
    BTN_OPT,     /* Solid/Wrap in Classic OR 1P/2P in Blockade */
    BTN_RESTART,
    BTN_SOUND,
    BTN_EXIT
};

static int compute_buttons(const SnakeApp *a, BtnRect *btns, int max_btns) {
    int hud_h = 44;
    int x = 10;
    int y = 8;
    int bh = hud_h - 16;
    int n = 0;

    if (n < max_btns) { btns[n++] = (BtnRect){x, y, 124, bh, BTN_CLASSIC}; x += 130; }
    if (n < max_btns) { btns[n++] = (BtnRect){x, y, 118, bh, BTN_WORM};    x += 124; }
    if (n < max_btns) { btns[n++] = (BtnRect){x, y, 122, bh, BTN_BLOCKADE};x += 128; }
    if (a->mode != MODE_BSD_WORM && n < max_btns) {
        btns[n++] = (BtnRect){x, y, 108, bh, BTN_OPT}; x += 114;
    }
    if (n < max_btns) { btns[n++] = (BtnRect){x, y, 88, bh, BTN_RESTART};  x += 94; }
    if (n < max_btns) { btns[n++] = (BtnRect){x, y, 78, bh, BTN_SOUND};    x += 84; }
    if (n < max_btns) { btns[n++] = (BtnRect){a->scr_w - 82, y, 72, bh, BTN_EXIT}; }
    return n;
}

/* =========================================================================
 * Mode 1: Original Classic Snake
 * ========================================================================= */
static void classic_spawn_food(SnakeApp *a) {
    pt_t free_cells[SNAKE_MAX];
    int nf = 0;
    for (int y = 0; y < SNAKE_H; y++) {
        for (int x = 0; x < SNAKE_W; x++) {
            bool occ = false;
            for (int i = 0; i < a->len; i++) {
                if (a->body[i].x == x && a->body[i].y == y) { occ = true; break; }
            }
            if (!occ) free_cells[nf++] = (pt_t){x, y};
        }
    }
    if (nf > 0) {
        a->food = free_cells[next_rng(&a->rng) % (uint32_t)nf];
    }
}

static void classic_reset(SnakeApp *a) {
    a->len = 4;
    int sx = SNAKE_W / 2;
    int sy = SNAKE_H / 2;
    for (int i = 0; i < a->len; i++) {
        a->body[i] = (pt_t){sx - i, sy};
    }
    a->dir = DIR_RIGHT;
    a->dir_q_cnt = 0;
    a->classic_score = 0;
    a->classic_dead = false;
    a->paused = false;
    classic_spawn_food(a);
    a->next_tick_ms = ipo_game_millis() + 130u;
    sfx(a, 520, 60, 45);
}

static void classic_enqueue_dir(SnakeApp *a, dir_t d) {
    dir_t last = (a->dir_q_cnt > 0) ? a->dir_q[a->dir_q_cnt - 1] : a->dir;
    if (d == last) return;
    if ((d == DIR_UP && last == DIR_DOWN) || (d == DIR_DOWN && last == DIR_UP) ||
        (d == DIR_LEFT && last == DIR_RIGHT) || (d == DIR_RIGHT && last == DIR_LEFT)) {
        return;
    }
    if (a->dir_q_cnt < 2) a->dir_q[a->dir_q_cnt++] = d;
}

static void classic_step(SnakeApp *a) {
    if (a->classic_dead || a->paused) return;
    if (a->dir_q_cnt > 0) {
        a->dir = a->dir_q[0];
        a->dir_q[0] = a->dir_q[1];
        a->dir_q_cnt--;
    }

    int nx = a->body[0].x + (a->dir == DIR_RIGHT ? 1 : (a->dir == DIR_LEFT ? -1 : 0));
    int ny = a->body[0].y + (a->dir == DIR_DOWN  ? 1 : (a->dir == DIR_UP   ? -1 : 0));

    if (a->wrap_walls) {
        if (nx < 0) nx = SNAKE_W - 1;
        else if (nx >= SNAKE_W) nx = 0;
        if (ny < 0) ny = SNAKE_H - 1;
        else if (ny >= SNAKE_H) ny = 0;
    } else {
        if (nx < 0 || nx >= SNAKE_W || ny < 0 || ny >= SNAKE_H) {
            a->classic_dead = true;
            sfx(a, 140, 220, 65);
            return;
        }
    }

    bool eat = (nx == a->food.x && ny == a->food.y);
    int check_len = eat ? a->len : (a->len - 1);
    for (int i = 0; i < check_len; i++) {
        if (a->body[i].x == nx && a->body[i].y == ny) {
            a->classic_dead = true;
            sfx(a, 140, 220, 65);
            return;
        }
    }

    int new_len = (eat && a->len < SNAKE_MAX) ? (a->len + 1) : a->len;
    for (int i = new_len - 1; i > 0; i--) {
        a->body[i] = a->body[i - 1];
    }
    a->body[0] = (pt_t){nx, ny};
    a->len = new_len;

    if (eat) {
        a->classic_score += 10;
        if (a->classic_score > a->classic_best) a->classic_best = a->classic_score;
        classic_spawn_food(a);
        sfx(a, 780, 55, 50);
    }
}

/* =========================================================================
 * Mode 3: 1976 Gremlin Blockade (1P vs AI / 2P Local)
 * ========================================================================= */
static void blockade_reset(SnakeApp *a, bool reset_scores) {
    memset(a->blk_grid, 0, sizeof(a->blk_grid));
    if (reset_scores) {
        a->blk_pts[0] = 0;
        a->blk_pts[1] = 0;
    }
    a->blk_x[0] = 6;
    a->blk_y[0] = BLK_H / 2;
    a->blk_dir[0] = DIR_RIGHT;
    a->blk_next[0] = DIR_RIGHT;

    a->blk_x[1] = BLK_W - 7;
    a->blk_y[1] = BLK_H / 2;
    a->blk_dir[1] = DIR_LEFT;
    a->blk_next[1] = DIR_LEFT;

    a->blk_grid[a->blk_y[0] * BLK_W + a->blk_x[0]] = 1;
    a->blk_grid[a->blk_y[1] * BLK_W + a->blk_x[1]] = 2;
    a->blk_round_over = false;
    a->blk_winner = 0;
    a->paused = false;
    a->blk_next_ms = ipo_game_millis() + 140u;
    sfx(a, 600, 65, 45);
}

static bool blk_cell_free(const SnakeApp *a, int x, int y) {
    if (x < 0 || x >= BLK_W || y < 0 || y >= BLK_H) return false;
    return a->blk_grid[y * BLK_W + x] == 0;
}

static int blk_flood_score(const SnakeApp *a, int sx, int sy) {
    if (!blk_cell_free(a, sx, sy)) return 0;
    uint8_t vis[BLK_W * BLK_H];
    memset(vis, 0, sizeof(vis));
    int qx[BLK_W * BLK_H], qy[BLK_W * BLK_H];
    int head_q = 0, tail_q = 0;
    qx[tail_q] = sx; qy[tail_q] = sy; tail_q++;
    vis[sy * BLK_W + sx] = 1;
    while (head_q < tail_q && tail_q < 90) {
        int x = qx[head_q], y = qy[head_q]; head_q++;
        static const int dx[4] = {0, 1, 0, -1};
        static const int dy[4] = {-1, 0, 1, 0};
        for (int d = 0; d < 4; d++) {
            int nx = x + dx[d], ny = y + dy[d];
            if (nx >= 0 && nx < BLK_W && ny >= 0 && ny < BLK_H &&
                !vis[ny * BLK_W + nx] && a->blk_grid[ny * BLK_W + nx] == 0) {
                vis[ny * BLK_W + nx] = 1;
                qx[tail_q] = nx; qy[tail_q] = ny; tail_q++;
            }
        }
    }
    return tail_q;
}

static dir_t blk_ai_choose(const SnakeApp *a) {
    static const int dx[4] = {0, 1, 0, -1};
    static const int dy[4] = {-1, 0, 1, 0};
    dir_t cur = a->blk_dir[1];
    dir_t best_d = cur;
    int best_val = -1;
    for (int d = 0; d < 4; d++) {
        if ((d ^ 2) == (int)cur) continue;
        int nx = a->blk_x[1] + dx[d];
        int ny = a->blk_y[1] + dy[d];
        int sc = blk_flood_score(a, nx, ny);
        if (sc > 0 && d == (int)cur) sc += 2;
        if (sc > best_val) { best_val = sc; best_d = (dir_t)d; }
    }
    return best_d;
}

static void blockade_step(SnakeApp *a) {
    if (a->blk_round_over || a->paused) return;
    static const int dx[4] = {0, 1, 0, -1};
    static const int dy[4] = {-1, 0, 1, 0};

    a->blk_dir[0] = a->blk_next[0];
    if (!a->blk_two_p) a->blk_next[1] = blk_ai_choose(a);
    a->blk_dir[1] = a->blk_next[1];

    int nx0 = a->blk_x[0] + dx[a->blk_dir[0]];
    int ny0 = a->blk_y[0] + dy[a->blk_dir[0]];
    int nx1 = a->blk_x[1] + dx[a->blk_dir[1]];
    int ny1 = a->blk_y[1] + dy[a->blk_dir[1]];

    bool crash0 = !blk_cell_free(a, nx0, ny0);
    bool crash1 = !blk_cell_free(a, nx1, ny1);
    if (nx0 == nx1 && ny0 == ny1) { crash0 = true; crash1 = true; }

    if (crash0 || crash1) {
        a->blk_round_over = true;
        if (crash0 && crash1) {
            a->blk_winner = 0;
        } else if (crash0) {
            a->blk_winner = 2;
            a->blk_pts[1]++;
        } else {
            a->blk_winner = 1;
            a->blk_pts[0]++;
        }
        sfx(a, 150, 240, 65);
        return;
    }

    a->blk_x[0] = nx0; a->blk_y[0] = ny0;
    a->blk_x[1] = nx1; a->blk_y[1] = ny1;
    a->blk_grid[ny0 * BLK_W + nx0] = 1;
    a->blk_grid[ny1 * BLK_W + nx1] = 2;
    sfx(a, 240, 12, 20);
}

/* =========================================================================
 * Shared Input Handling & Rendering
 * ========================================================================= */
static void switch_mode(SnakeApp *a, int new_mode) {
    if (a->mode == new_mode) return;
    if (a->mode == MODE_BSD_WORM) {
        a->pending_mode = new_mode;
        a->mode_switch_req = true;
        return;
    }
    a->mode = new_mode;
    a->paused = false;
    if (new_mode == MODE_CLASSIC) classic_reset(a);
    else if (new_mode == MODE_BLOCKADE) blockade_reset(a, true);
}

static void handle_button_click(SnakeApp *a, int id) {
    switch (id) {
        case BTN_CLASSIC: switch_mode(a, MODE_CLASSIC); break;
        case BTN_WORM:    switch_mode(a, MODE_BSD_WORM); break;
        case BTN_BLOCKADE:switch_mode(a, MODE_BLOCKADE); break;
        case BTN_OPT:
            if (a->mode == MODE_CLASSIC) {
                a->wrap_walls = !a->wrap_walls;
            } else if (a->mode == MODE_BLOCKADE) {
                a->blk_two_p = !a->blk_two_p;
                blockade_reset(a, true);
            }
            break;
        case BTN_RESTART:
            if (a->mode == MODE_CLASSIC) classic_reset(a);
            else if (a->mode == MODE_BLOCKADE) {
                bool full_reset = (a->blk_pts[0] >= 5 || a->blk_pts[1] >= 5);
                blockade_reset(a, full_reset);
            } else if (a->mode == MODE_BSD_WORM) {
                a->pending_mode = MODE_BSD_WORM;
                a->mode_switch_req = true;
            }
            break;
        case BTN_SOUND:
            a->sound_on = !a->sound_on;
            break;
        case BTN_EXIT:
            ipo_game_request_quit(a->os);
            if (a->mode == MODE_BSD_WORM) {
                a->mode_switch_req = true;
            }
            break;
        default:
            break;
    }
}

static void draw_hud(SnakeApp *a) {
    int fw = a->scr_w, fh = a->scr_h;
    uint32_t *fb = a->fb;
    int hud_h = 44;

    ipo_ui_fill_rect(fb, fw, fh, 0, 0, fw, hud_h, 0xFF131A16u);
    ipo_ui_fill_rect(fb, fw, fh, 0, hud_h - 2, fw, 2, 0xFF2B4232u);

    BtnRect btns[8];
    int nb = compute_buttons(a, btns, 8);
    for (int i = 0; i < nb; i++) {
        bool active = false;
        const char *lbl = "";
        switch (btns[i].id) {
            case BTN_CLASSIC:
                active = (a->mode == MODE_CLASSIC);
                lbl = "[1] CLASSIC SNAKE";
                break;
            case BTN_WORM:
                active = (a->mode == MODE_BSD_WORM);
                lbl = "[2] 1980 BSD WORM";
                break;
            case BTN_BLOCKADE:
                active = (a->mode == MODE_BLOCKADE);
                lbl = "[3] 1976 BLOCKADE";
                break;
            case BTN_OPT:
                if (a->mode == MODE_CLASSIC) {
                    lbl = a->wrap_walls ? "[W] WALL:WRAP" : "[W] WALL:SOLID";
                    active = a->wrap_walls;
                } else {
                    lbl = a->blk_two_p ? "[T] 2P LOCAL" : "[T] 1P VS AI";
                    active = a->blk_two_p;
                }
                break;
            case BTN_RESTART:
                lbl = "[R] RESTART";
                break;
            case BTN_SOUND:
                lbl = a->sound_on ? "[M] SFX:ON" : "[M] SFX:OFF";
                active = a->sound_on;
                break;
            case BTN_EXIT:
                lbl = "[ESC] EXIT";
                break;
        }
        bool hover = ipo_ui_pt_in_rect(a->mouse_x, a->mouse_y,
                                       btns[i].x, btns[i].y, btns[i].w, btns[i].h);
        uint32_t bg = (btns[i].id == BTN_EXIT) ? (hover ? 0xFFB91C1Cu : 0xFF7F1D1Du) :
                      active ? (hover ? 0xFF16A34Au : 0xFF15803Du) :
                               (hover ? 0xFF28382Eu : 0xFF1C2721u);
        uint32_t bd = active ? 0xFF86EFACu : 0xFF3E5647u;
        ipo_ui_fill_rect(fb, fw, fh, btns[i].x, btns[i].y, btns[i].w, btns[i].h, bg);
        ipo_ui_draw_rect(fb, fw, fh, btns[i].x, btns[i].y, btns[i].w, btns[i].h, 1, bd);
        ipo_ui_draw_text_centered(fb, fw, fh, btns[i].x, btns[i].y, btns[i].w, btns[i].h,
                                  lbl, 1, 0xFFF0FDF4u);
    }
}

static void render_classic(SnakeApp *a) {
    int fw = a->scr_w, fh = a->scr_h;
    uint32_t *fb = a->fb;
    /* Classic Nokia LCD dark olive + phosphor green frame */
    ipo_ui_fill_rect(fb, fw, fh, 0, 0, fw, fh, 0xFF0C120Eu);
    draw_hud(a);

    int top_y = 54;
    int bot_h = 26;
    char stat[128];
    snprintf(stat, sizeof(stat), "ORIGINAL SNAKE   SCORE: %d   LENGTH: %d   BEST: %d   WALLS: %s",
             a->classic_score, a->len, a->classic_best, a->wrap_walls ? "WRAP" : "SOLID");
    ipo_ui_draw_text_centered(fb, fw, fh, 0, top_y, fw, 22, stat, 1, 0xFF9AE6B4u);

    int avail_w = fw - 48;
    int avail_h = fh - top_y - 28 - bot_h - 12;
    int cell = avail_w / SNAKE_W;
    if (avail_h / SNAKE_H < cell) cell = avail_h / SNAKE_H;
    if (cell < 12) cell = 12;

    int gw = SNAKE_W * cell;
    int gh = SNAKE_H * cell;
    int gx = (fw - gw) / 2;
    int gy = top_y + 26 + (avail_h - gh) / 2;

    /* Iconic retro LCD sage-green / CRT dark matrix background */
    ipo_ui_draw_rect(fb, fw, fh, gx - 5, gy - 5, gw + 10, gh + 10, 3,
                     a->wrap_walls ? 0xFF2E6F40u : 0xFF68D391u);
    ipo_ui_fill_rect(fb, fw, fh, gx, gy, gw, gh, 0xFF102418u);

    /* Subtle LCD dot-matrix grid */
    for (int y = 0; y < SNAKE_H; y++) {
        for (int x = 0; x < SNAKE_W; x++) {
            ipo_ui_draw_rect(fb, fw, fh, gx + x * cell, gy + y * cell, cell, cell, 1, 0xFF142B1Du);
        }
    }

    /* Food pellet (classic Nokia cross-apple pixel shape) */
    int fx = gx + a->food.x * cell;
    int fy = gy + a->food.y * cell;
    int pad = cell / 5;
    ipo_ui_fill_rect(fb, fw, fh, fx + pad, fy + 2, cell - 2 * pad, cell - 4, 0xFFF59E0Bu);
    ipo_ui_fill_rect(fb, fw, fh, fx + 2, fy + pad, cell - 4, cell - 2 * pad, 0xFFF59E0Bu);
    ipo_ui_fill_rect(fb, fw, fh, fx + cell / 3, fy + cell / 3, cell / 3, cell / 3, 0xFFFEF08Au);

    /* Snake segments */
    for (int i = a->len - 1; i >= 0; i--) {
        int sx = gx + a->body[i].x * cell;
        int sy = gy + a->body[i].y * cell;
        uint32_t col = (i == 0) ? 0xFF86EFACu : ((i & 1) ? 0xFF4ADE80u : 0xFF22C55Eu);
        ipo_ui_fill_rect(fb, fw, fh, sx + 2, sy + 2, cell - 4, cell - 4, col);
        if (i == 0) {
            /* Head eyes facing current direction */
            int ex1 = sx + cell / 4, ey1 = sy + cell / 4;
            int ex2 = sx + cell - cell / 3, ey2 = sy + cell / 4;
            if (a->dir == DIR_DOWN) { ey1 = ey2 = sy + cell - cell / 3; }
            else if (a->dir == DIR_LEFT) { ex1 = ex2 = sx + cell / 4; ey2 = sy + cell - cell / 3; }
            else if (a->dir == DIR_RIGHT) { ex1 = ex2 = sx + cell - cell / 3; ey2 = sy + cell - cell / 3; }
            ipo_ui_fill_rect(fb, fw, fh, ex1, ey1, 3, 3, 0xFF052E16u);
            ipo_ui_fill_rect(fb, fw, fh, ex2, ey2, 3, 3, 0xFF052E16u);
        }
    }

    if (a->classic_dead || a->paused) {
        int bx = gx + (gw - 290) / 2;
        int by = gy + (gh - 82) / 2;
        ipo_ui_fill_rect(fb, fw, fh, bx, by, 290, 82, 0xFF09140Du);
        ipo_ui_draw_rect(fb, fw, fh, bx, by, 290, 82, 2, 0xFF86EFACu);
        ipo_ui_draw_text_centered(fb, fw, fh, bx, by + 10, 290, 26,
                                  a->paused ? "PAUSED" : "GAME OVER!", 2, 0xFFFEF08Au);
        ipo_ui_draw_text_centered(fb, fw, fh, bx, by + 44, 290, 24,
                                  a->paused ? "PRESS [P] TO RESUME" : "PRESS [SPACE] OR [R] TO RETRY",
                                  1, 0xFFBBF7D0u);
    }

    int bot_y = fh - bot_h;
    ipo_ui_fill_rect(fb, fw, fh, 0, bot_y, fw, bot_h, 0xFF101813u);
    ipo_ui_draw_text_centered(fb, fw, fh, 0, bot_y, fw, bot_h,
                              "MOVE: ARROWS / WASD / HJKL  |  [W] TOGGLE WALLS  |  [P] PAUSE  |  [R] RESTART",
                              1, 0xFF94A3B8u);
    ipo_game_present_xrgb32(a->os, fb);
}

static void render_blockade(SnakeApp *a) {
    int fw = a->scr_w, fh = a->scr_h;
    uint32_t *fb = a->fb;
    ipo_ui_fill_rect(fb, fw, fh, 0, 0, fw, fh, 0xFF0B0F17u);
    draw_hud(a);

    int top_y = 54;
    int bot_h = 26;
    char stat[128];
    snprintf(stat, sizeof(stat), "GREMLIN BLOCKADE (1976)   P1 (WASD): %d   %s: %d   [FIRST TO 5]",
             a->blk_pts[0], a->blk_two_p ? "P2 (ARROWS)" : "CPU", a->blk_pts[1]);
    ipo_ui_draw_text_centered(fb, fw, fh, 0, top_y, fw, 22, stat, 1, 0xFFE2E8F0u);

    int avail_w = fw - 48;
    int avail_h = fh - top_y - 28 - bot_h - 12;
    int cell = avail_w / BLK_W;
    if (avail_h / BLK_H < cell) cell = avail_h / BLK_H;
    if (cell < 10) cell = 10;

    int gw = BLK_W * cell;
    int gh = BLK_H * cell;
    int gx = (fw - gw) / 2;
    int gy = top_y + 26 + (avail_h - gh) / 2;

    ipo_ui_draw_rect(fb, fw, fh, gx - 4, gy - 4, gw + 8, gh + 8, 3, 0xFF94A3B8u);
    ipo_ui_fill_rect(fb, fw, fh, gx, gy, gw, gh, 0xFF05080Du);

    for (int y = 0; y < BLK_H; y++) {
        for (int x = 0; x < BLK_W; x++) {
            uint8_t v = a->blk_grid[y * BLK_W + x];
            if (v == 1) {
                bool is_head = (x == a->blk_x[0] && y == a->blk_y[0]);
                ipo_ui_fill_rect(fb, fw, fh, gx + x * cell + 1, gy + y * cell + 1,
                                 cell - 2, cell - 2, is_head ? 0xFF67E8F9u : 0xFF06B6D4u);
            } else if (v == 2) {
                bool is_head = (x == a->blk_x[1] && y == a->blk_y[1]);
                ipo_ui_fill_rect(fb, fw, fh, gx + x * cell + 1, gy + y * cell + 1,
                                 cell - 2, cell - 2, is_head ? 0xFFFDE047u : 0xFFF59E0Bu);
            } else {
                ipo_ui_fill_rect(fb, fw, fh, gx + x * cell + cell / 2, gy + y * cell + cell / 2,
                                 1, 1, 0xFF1E293Bu);
            }
        }
    }

    if (a->blk_round_over || a->paused) {
        int bx = gx + (gw - 310) / 2;
        int by = gy + (gh - 82) / 2;
        const char *title = a->paused ? "PAUSED" :
            (a->blk_winner == 0 ? "DOUBLE CRASH!" :
             (a->blk_winner == 1 ? "PLAYER 1 SCORES!" :
              (a->blk_two_p ? "PLAYER 2 SCORES!" : "CPU SCORES!")));
        ipo_ui_fill_rect(fb, fw, fh, bx, by, 310, 82, 0xFF0F172Au);
        ipo_ui_draw_rect(fb, fw, fh, bx, by, 310, 82, 2, 0xFFE2E8F0u);
        ipo_ui_draw_text_centered(fb, fw, fh, bx, by + 10, 310, 26, title, 2, 0xFFFFFFFFu);
        ipo_ui_draw_text_centered(fb, fw, fh, bx, by + 44, 310, 24,
                                  a->paused ? "PRESS [P] TO RESUME" : "PRESS [SPACE] FOR NEXT ROUND",
                                  1, 0xFFCBD5E1u);
    }

    int bot_y = fh - bot_h;
    ipo_ui_fill_rect(fb, fw, fh, 0, bot_y, fw, bot_h, 0xFF101520u);
    ipo_ui_draw_text_centered(fb, fw, fh, 0, bot_y, fw, bot_h,
                              "P1: W/A/S/D  |  P2: ARROWS (2P)  |  [T] 1P/2P  |  [SPACE] NEXT ROUND  |  [R] RESET",
                              1, 0xFF94A3B8u);
    ipo_game_present_xrgb32(a->os, fb);
}

static void render_bsd_worm(SnakeApp *a) {
    int fw = a->scr_w, fh = a->scr_h;
    uint32_t *fb = a->fb;
    ipo_ui_fill_rect(fb, fw, fh, 0, 0, fw, fh, 0xFF050A06u);
    draw_hud(a);

    int top_y = 54;
    int bot_h = 26;
    char stat[128];
    snprintf(stat, sizeof(stat), "1980 UC BERKELEY BSD WORM (worm.c)   BEST SCORE: %d", a->worm_best);
    ipo_ui_draw_text_centered(fb, fw, fh, 0, top_y, fw, 22, stat, 1, 0xFF86EFACu);

    /* Render 46x21 virtual monochrome CRT terminal centered cleanly */
    int cw = 14;
    int ch = 20;
    int gw = COLS * cw;
    int gh = LINES * ch;
    int gx = (fw - gw) / 2;
    int gy = top_y + 26 + ((fh - top_y - 28 - bot_h - 12) - gh) / 2;

    ipo_ui_draw_rect(fb, fw, fh, gx - 6, gy - 6, gw + 12, gh + 12, 2, 0xFF22C55Eu);
    ipo_ui_fill_rect(fb, fw, fh, gx, gy, gw, gh, 0xFF031207u);

    for (int r = 0; r < LINES; r++) {
        for (int c = 0; c < COLS; c++) {
            char ch_v = a->term_grid[r][c];
            if (ch_v && ch_v != ' ') {
                uint32_t col = 0xFF4ADE80u;
                if (ch_v == '@') col = 0xFFECFDF5u;
                else if (ch_v >= '1' && ch_v <= '9') col = 0xFFFDE047u;
                else if (ch_v == '*') col = 0xFF16A34Au;
                ipo_ui_draw_char(fb, fw, fh, gx + c * cw + 2, gy + r * ch + 3, ch_v, 2, col);
            }
        }
    }

    if (!a->worm_started && !a->worm_dead) {
        int bx = gx + (gw - 330) / 2;
        int by = gy + gh - 42;
        ipo_ui_fill_rect(fb, fw, fh, bx, by, 330, 32, 0xFF052E16u);
        ipo_ui_draw_rect(fb, fw, fh, bx, by, 330, 32, 1, 0xFF86EFACu);
        ipo_ui_draw_text_centered(fb, fw, fh, bx, by, 330, 32,
                                  "PRESS ARROW / WASD / HJKL TO START CRAWLING", 1, 0xFFECFDF5u);
    }

    if (a->worm_dead) {
        int bx = gx + (gw - 360) / 2;
        int by = gy + (gh - 88) / 2;
        ipo_ui_fill_rect(fb, fw, fh, bx, by, 360, 88, 0xFF041C0Cu);
        ipo_ui_draw_rect(fb, fw, fh, bx, by, 360, 88, 2, 0xFF86EFACu);
        ipo_ui_draw_text_centered(fb, fw, fh, bx, by + 10, 360, 24,
                                  a->worm_msg[0] ? a->worm_msg : "WELL, YOU RAN INTO SOMETHING!",
                                  1, 0xFFFEF08Au);
        char sbuf[48];
        snprintf(sbuf, sizeof(sbuf), "FINAL SCORE: %d", score);
        ipo_ui_draw_text_centered(fb, fw, fh, bx, by + 34, 360, 20, sbuf, 1, 0xFF86EFACu);
        ipo_ui_draw_text_centered(fb, fw, fh, bx, by + 56, 360, 20,
                                  "PRESS [SPACE] OR [R] TO PLAY AGAIN", 1, 0xFFECFDF5u);
    }

    int bot_y = fh - bot_h;
    ipo_ui_fill_rect(fb, fw, fh, 0, bot_y, fw, bot_h, 0xFF09140Cu);
    ipo_ui_draw_text_centered(fb, fw, fh, 0, bot_y, fw, bot_h,
                              "EAT DIGITS 1-9 TO GROW  |  ARROWS / WASD / HJKL  |  [P] PAUSE  |  [R] NEW GAME",
                              1, 0xFF86EFACu);
    ipo_game_present_xrgb32(a->os, fb);
}

static void pump_events_nonworm(SnakeApp *a) {
    ipo_game_event_t evs[32];
    int n = ipo_game_poll_events(a->os, evs, 32);
    for (int i = 0; i < n; i++) {
        const ipo_game_event_t *e = &evs[i];
        if (e->type == IPO_GEV_QUIT) {
            ipo_game_request_quit(a->os);
            return;
        }
        if (e->type == IPO_GEV_KEY_DOWN) {
            if (!e->e0 && e->scancode == 0x01u) {
                ipo_game_request_quit(a->os);
                return;
            }
            if (!e->e0) {
                if (e->scancode == 0x02u) { handle_button_click(a, BTN_CLASSIC); continue; }
                if (e->scancode == 0x03u) { handle_button_click(a, BTN_WORM); continue; }
                if (e->scancode == 0x04u) { handle_button_click(a, BTN_BLOCKADE); continue; }
                if (e->scancode == 0x32u) { handle_button_click(a, BTN_SOUND); continue; }
                if (e->scancode == 0x19u) { a->paused = !a->paused; continue; }
                if (e->scancode == 0x13u) { handle_button_click(a, BTN_RESTART); continue; }
                if (e->scancode == 0x39u) { /* Space */
                    if (a->mode == MODE_CLASSIC) {
                        if (a->classic_dead) classic_reset(a);
                        else a->paused = !a->paused;
                    } else if (a->mode == MODE_BLOCKADE) {
                        if (a->blk_round_over) {
                            bool full = (a->blk_pts[0] >= 5 || a->blk_pts[1] >= 5);
                            blockade_reset(a, full);
                        } else {
                            a->paused = !a->paused;
                        }
                    }
                    continue;
                }
            }

            if (a->mode == MODE_CLASSIC) {
                if (e->e0) {
                    if (e->scancode == 0x48u) classic_enqueue_dir(a, DIR_UP);
                    else if (e->scancode == 0x50u) classic_enqueue_dir(a, DIR_DOWN);
                    else if (e->scancode == 0x4Bu) classic_enqueue_dir(a, DIR_LEFT);
                    else if (e->scancode == 0x4Du) classic_enqueue_dir(a, DIR_RIGHT);
                } else {
                    if (e->scancode == 0x11u) { classic_enqueue_dir(a, DIR_UP); } /* W -> also check toggle? Wait: Arrows/WASD move, let [V] or click toggle walls? Look: user might press W to move UP! */
                    else if (e->scancode == 0x1Fu) classic_enqueue_dir(a, DIR_DOWN);
                    else if (e->scancode == 0x1Eu) classic_enqueue_dir(a, DIR_LEFT);
                    else if (e->scancode == 0x20u) classic_enqueue_dir(a, DIR_RIGHT);
                    else if (e->scancode == 0x23u) classic_enqueue_dir(a, DIR_LEFT);  /* H */
                    else if (e->scancode == 0x24u) classic_enqueue_dir(a, DIR_DOWN);  /* J */
                    else if (e->scancode == 0x25u) classic_enqueue_dir(a, DIR_UP);    /* K */
                    else if (e->scancode == 0x26u) classic_enqueue_dir(a, DIR_RIGHT); /* L */
                    else if (e->scancode == 0x2Fu) { a->wrap_walls = !a->wrap_walls; } /* V toggle walls */
                }
            } else if (a->mode == MODE_BLOCKADE) {
                if (e->e0) {
                    dir_t d = a->blk_dir[1];
                    dir_t nd = d;
                    if (e->scancode == 0x48u) nd = DIR_UP;
                    else if (e->scancode == 0x50u) nd = DIR_DOWN;
                    else if (e->scancode == 0x4Bu) nd = DIR_LEFT;
                    else if (e->scancode == 0x4Du) nd = DIR_RIGHT;
                    if ((nd ^ 2) != d) a->blk_next[1] = nd;
                } else {
                    dir_t d = a->blk_dir[0];
                    dir_t nd = d;
                    if (e->scancode == 0x11u) nd = DIR_UP;
                    else if (e->scancode == 0x1Fu) nd = DIR_DOWN;
                    else if (e->scancode == 0x1Eu) nd = DIR_LEFT;
                    else if (e->scancode == 0x20u) nd = DIR_RIGHT;
                    else if (e->scancode == 0x14u) { handle_button_click(a, BTN_OPT); continue; } /* T */
                    if ((nd ^ 2) != d) a->blk_next[0] = nd;
                }
            }
        } else if (e->type == IPO_GEV_MOUSE_MOVE || e->type == IPO_GEV_MOUSE_DOWN) {
            a->mouse_x = e->x;
            a->mouse_y = e->y;
            if (e->type == IPO_GEV_MOUSE_DOWN && e->button == IPO_MBTN_LEFT) {
                BtnRect btns[8];
                int nb = compute_buttons(a, btns, 8);
                for (int b = 0; b < nb; b++) {
                    if (ipo_ui_pt_in_rect(e->x, e->y, btns[b].x, btns[b].y, btns[b].w, btns[b].h)) {
                        handle_button_click(a, btns[b].id);
                        break;
                    }
                }
            }
        }
    }
    ipo_game_get_mouse(a->os, &a->mouse_x, &a->mouse_y, NULL);
}

/* =========================================================================
 * Curses Virtual Terminal Shim for Authentic 1980 BSD worm.c
 * ========================================================================= */
WINDOW *initscr(void) {
    SnakeApp *a = g_app;
    memset(a->term_grid, ' ', sizeof(a->term_grid));
    a->win_used = 0;
    a->win_stdscr.w = COLS;
    a->win_stdscr.h = LINES;
    a->win_stdscr.off_x = 0;
    a->win_stdscr.off_y = 0;
    a->win_stdscr.cur_x = 0;
    a->win_stdscr.cur_y = 0;
    a->win_stdscr.cells = &a->term_grid[0][0];
    stdscr = &a->win_stdscr;
    return stdscr;
}

void endwin(void) {}
int cbreak(void) { return 0; }
int noecho(void) { return 0; }
int keypad(WINDOW *w, int bf) { (void)w; (void)bf; return 0; }
int baudrate(void) { return 9600; }
int scrollok(WINDOW *w, int bf) { (void)w; (void)bf; return 0; }
int touchwin(WINDOW *w) { (void)w; return 0; }

int clear(void) {
    memset(g_app->term_grid, ' ', sizeof(g_app->term_grid));
    return 0;
}

int refresh(void) { return 0; }
int wrefresh(WINDOW *w) { (void)w; return 0; }

WINDOW *newwin(int nlines, int ncols, int begin_y, int begin_x) {
    SnakeApp *a = g_app;
    if (a->win_used >= 4) return stdscr;
    WINDOW *w = &a->win_pool[a->win_used++];
    w->w = ncols;
    w->h = nlines;
    w->off_x = begin_x;
    w->off_y = begin_y;
    w->cur_x = 0;
    w->cur_y = 0;
    w->cells = &a->term_grid[0][0];
    return w;
}

int box(WINDOW *win, int verch, int horch) {
    if (!win) return ERR;
    for (int x = 0; x < win->w; x++) {
        if (win->off_y >= 0 && win->off_y < LINES && win->off_x + x < COLS)
            g_app->term_grid[win->off_y][win->off_x + x] = (char)horch;
        if (win->off_y + win->h - 1 >= 0 && win->off_y + win->h - 1 < LINES && win->off_x + x < COLS)
            g_app->term_grid[win->off_y + win->h - 1][win->off_x + x] = (char)horch;
    }
    for (int y = 0; y < win->h; y++) {
        if (win->off_y + y >= 0 && win->off_y + y < LINES) {
            if (win->off_x < COLS) g_app->term_grid[win->off_y + y][win->off_x] = (char)verch;
            if (win->off_x + win->w - 1 < COLS) g_app->term_grid[win->off_y + y][win->off_x + win->w - 1] = (char)verch;
        }
    }
    return 0;
}

int wmove(WINDOW *win, int y, int x) {
    if (!win) return ERR;
    win->cur_y = y;
    win->cur_x = x;
    return 0;
}

int waddch(WINDOW *win, int ch) {
    if (!win) return ERR;
    int gy = win->off_y + win->cur_y;
    int gx = win->off_x + win->cur_x;
    if (gy >= 0 && gy < LINES && gx >= 0 && gx < COLS) {
        g_app->term_grid[gy][gx] = (char)(ch & 0x7F);
    }
    if (win->cur_x + 1 < win->w) win->cur_x++;
    return 0;
}

int winch(WINDOW *win) {
    if (!win) return ' ';
    int gy = win->off_y + win->cur_y;
    int gx = win->off_x + win->cur_x;
    if (gy >= 0 && gy < LINES && gx >= 0 && gx < COLS) {
        return (unsigned char)g_app->term_grid[gy][gx];
    }
    return ' ';
}

int wprintw(WINDOW *win, const char *fmt, ...) {
    if (!win || !fmt) return ERR;
    char buf[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    for (int i = 0; buf[i]; i++) {
        waddch(win, (unsigned char)buf[i]);
    }
    return 0;
}

int ipo_worm_printf(const char *fmt, ...) {
    if (!g_app || !fmt) return 0;
    char buf[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    /* Store the first headline status message when game ends */
    for (int i = 0; buf[i]; i++) {
        if (buf[i] == '\n') buf[i] = ' ';
    }
    char *s = buf;
    while (*s == ' ') s++;
    if (*s && g_app->worm_msg[0] == '\0') {
        snprintf(g_app->worm_msg, sizeof(g_app->worm_msg), "%s", s);
    }
    return 0;
}

void ipo_worm_exit(int code) {
    (void)code;
    longjmp(g_app->worm_jmp, 1);
    for (;;) {}
}

static void worm_free_nodes(void) {
    /* Free allocated worm linked list before restarting/leaving */
    struct body *cur = tail;
    while (cur) {
        struct body *nxt = cur->next;
        free(cur);
        cur = nxt;
    }
    head = NULL;
    tail = NULL;
    growing = 0;
    running = 0;
    score = 0;
    visible_len = 0;
    lastch = 0;
}

int getch(void) {
    SnakeApp *a = g_app;
    if (score > a->worm_best) a->worm_best = score;
    int prev_score = score;
    uint32_t next_tick = ipo_game_millis() + 125u;

    for (;;) {
        if (score > prev_score) {
            prev_score = score;
            if (score > a->worm_best) a->worm_best = score;
            sfx(a, 760, 55, 50);
        }
        render_bsd_worm(a);
        ipo_game_audio_pump(a->os);

        ipo_game_event_t evs[16];
        int n = ipo_game_poll_events(a->os, evs, 16);
        for (int i = 0; i < n; i++) {
            const ipo_game_event_t *e = &evs[i];
            if (e->type == IPO_GEV_QUIT) {
                ipo_game_request_quit(a->os);
                longjmp(a->worm_jmp, 2);
            }
            if (e->type == IPO_GEV_KEY_DOWN) {
                if (!e->e0) {
                    if (e->scancode == 0x01u) { ipo_game_request_quit(a->os); longjmp(a->worm_jmp, 2); }
                    if (e->scancode == 0x02u) { a->pending_mode = MODE_CLASSIC; longjmp(a->worm_jmp, 2); }
                    if (e->scancode == 0x03u) { continue; }
                    if (e->scancode == 0x04u) { a->pending_mode = MODE_BLOCKADE; longjmp(a->worm_jmp, 2); }
                    if (e->scancode == 0x32u) { a->sound_on = !a->sound_on; continue; }
                    if (e->scancode == 0x19u) { a->paused = !a->paused; continue; }
                    if (e->scancode == 0x13u) { a->pending_mode = MODE_BSD_WORM; longjmp(a->worm_jmp, 2); }
                    if (e->scancode == 0x11u || e->scancode == 0x25u) { a->worm_started = true; a->paused = false; return KEY_UP; }
                    if (e->scancode == 0x1Fu || e->scancode == 0x24u) { a->worm_started = true; a->paused = false; return KEY_DOWN; }
                    if (e->scancode == 0x1Eu || e->scancode == 0x23u) { a->worm_started = true; a->paused = false; return KEY_LEFT; }
                    if (e->scancode == 0x20u || e->scancode == 0x26u) { a->worm_started = true; a->paused = false; return KEY_RIGHT; }
                } else {
                    if (e->scancode == 0x48u) { a->worm_started = true; a->paused = false; return KEY_UP; }
                    if (e->scancode == 0x50u) { a->worm_started = true; a->paused = false; return KEY_DOWN; }
                    if (e->scancode == 0x4Bu) { a->worm_started = true; a->paused = false; return KEY_LEFT; }
                    if (e->scancode == 0x4Du) { a->worm_started = true; a->paused = false; return KEY_RIGHT; }
                }
            } else if (e->type == IPO_GEV_MOUSE_MOVE || e->type == IPO_GEV_MOUSE_DOWN) {
                a->mouse_x = e->x;
                a->mouse_y = e->y;
                if (e->type == IPO_GEV_MOUSE_DOWN && e->button == IPO_MBTN_LEFT) {
                    BtnRect btns[8];
                    int nb = compute_buttons(a, btns, 8);
                    for (int b = 0; b < nb; b++) {
                        if (ipo_ui_pt_in_rect(e->x, e->y, btns[b].x, btns[b].y, btns[b].w, btns[b].h)) {
                            handle_button_click(a, btns[b].id);
                            if (a->mode_switch_req || ipo_game_should_quit(a->os)) {
                                longjmp(a->worm_jmp, 2);
                            }
                            break;
                        }
                    }
                }
            }
        }
        ipo_game_get_mouse(a->os, &a->mouse_x, &a->mouse_y, NULL);

        uint32_t now = ipo_game_millis();
        if (a->worm_started && !a->paused && (int32_t)(now - next_tick) >= 0) {
            if (lastch) return lastch;
            next_tick = now + 125u;
        }
        (void)prev_score;
        ipo_game_yield();
    }
}

static void run_bsd_worm_session(SnakeApp *a) {
    a->worm_dead = false;
    a->worm_started = false;
    a->paused = false;
    a->mode_switch_req = false;
    a->worm_msg[0] = '\0';
    worm_free_nodes();

    int rc = setjmp(a->worm_jmp);
    if (rc == 0) {
        char arg0[] = "worm";
        char *argv[] = { arg0, NULL };
        bsd_worm_main(1, argv);
    } else if (rc == 1) {
        /* Worm crashed or won: show game over & wait for Space/R or mode switch */
        if (score > a->worm_best) a->worm_best = score;
        a->worm_dead = true;
        sfx(a, 140, 220, 65);
        while (!ipo_game_should_quit(a->os)) {
            render_bsd_worm(a);
            ipo_game_audio_pump(a->os);
            ipo_game_event_t evs[16];
            int n = ipo_game_poll_events(a->os, evs, 16);
            for (int i = 0; i < n; i++) {
                const ipo_game_event_t *e = &evs[i];
                if (e->type == IPO_GEV_QUIT) {
                    ipo_game_request_quit(a->os);
                    worm_free_nodes();
                    return;
                }
                if (e->type == IPO_GEV_KEY_DOWN && !e->e0) {
                    if (e->scancode == 0x01u) { ipo_game_request_quit(a->os); worm_free_nodes(); return; }
                    if (e->scancode == 0x02u) { a->mode = MODE_CLASSIC; classic_reset(a); worm_free_nodes(); return; }
                    if (e->scancode == 0x04u) { a->mode = MODE_BLOCKADE; blockade_reset(a, true); worm_free_nodes(); return; }
                    if (e->scancode == 0x39u || e->scancode == 0x13u) {
                        worm_free_nodes();
                        a->pending_mode = MODE_BSD_WORM;
                        a->mode = MODE_BSD_WORM;
                        return; /* caller re-enters BSD worm if still MODE_BSD_WORM */
                    }
                } else if (e->type == IPO_GEV_MOUSE_DOWN && e->button == IPO_MBTN_LEFT) {
                    BtnRect btns[8];
                    int nb = compute_buttons(a, btns, 8);
                    for (int b = 0; b < nb; b++) {
                        if (ipo_ui_pt_in_rect(e->x, e->y, btns[b].x, btns[b].y, btns[b].w, btns[b].h)) {
                            handle_button_click(a, btns[b].id);
                            if (ipo_game_should_quit(a->os)) { worm_free_nodes(); return; }
                            if (a->mode_switch_req) {
                                worm_free_nodes();
                                a->mode = a->pending_mode;
                                if (a->mode == MODE_CLASSIC) classic_reset(a);
                                else if (a->mode == MODE_BLOCKADE) blockade_reset(a, true);
                                return;
                            }
                            break;
                        }
                    }
                }
            }
            ipo_game_get_mouse(a->os, &a->mouse_x, &a->mouse_y, NULL);
            ipo_game_yield();
        }
    } else {
        /* Explicit exit / mode change from inside getch() */
        worm_free_nodes();
        if (!ipo_game_should_quit(a->os)) {
            a->mode = a->pending_mode;
            if (a->mode == MODE_CLASSIC) classic_reset(a);
            else if (a->mode == MODE_BLOCKADE) blockade_reset(a, true);
        }
    }
}

int main(void) {
    SnakeApp *a = (SnakeApp *)calloc(1, sizeof(SnakeApp));
    if (!a) return 1;
    g_app = a;
    a->rng = ipo_game_millis() ^ 0x51A4E197u;
    a->sound_on = true;
    a->wrap_walls = false;

    a->os = ipo_game_init("Original Snake / BSD Worm / Blockade", 800, 600, true, true);
    if (!a->os) { free(a); return 1; }

    ipo_game_get_size(a->os, &a->scr_w, &a->scr_h);
    a->fb = (uint32_t *)calloc((size_t)a->scr_w * (size_t)a->scr_h, sizeof(uint32_t));
    if (!a->fb) { ipo_game_shutdown(a->os); free(a); return 1; }

    a->mode = MODE_CLASSIC;
    classic_reset(a);

    while (!ipo_game_should_quit(a->os)) {
        if (a->mode == MODE_BSD_WORM) {
            run_bsd_worm_session(a);
            continue;
        }

        pump_events_nonworm(a);
        if (ipo_game_should_quit(a->os)) break;
        if (a->mode == MODE_BSD_WORM) continue;

        uint32_t now = ipo_game_millis();
        if (a->mode == MODE_CLASSIC) {
            uint32_t period = 135u;
            uint32_t reduce = (uint32_t)(a->classic_score / 20) * 5u;
            if (reduce > 67u) reduce = 67u;
            period -= reduce;
            if ((int32_t)(now - a->next_tick_ms) >= 0) {
                a->next_tick_ms = now + period;
                classic_step(a);
            }
            render_classic(a);
        } else {
            if ((int32_t)(now - a->blk_next_ms) >= 0) {
                a->blk_next_ms = now + 135u;
                blockade_step(a);
            }
            render_blockade(a);
        }

        ipo_game_audio_pump(a->os);
        ipo_game_yield();
    }

    free(a->fb);
    ipo_game_shutdown(a->os);
    free(a);
    return 0;
}
