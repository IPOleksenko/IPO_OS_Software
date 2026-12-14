#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common/ipo_game_os.h"
#include "common/ipo_pixel_ui.h"

#define MAZE_MIN_W 5
#define MAZE_MAX_W 55
#define MAZE_MIN_H 5
#define MAZE_MAX_H 37
#define MAZE_MAX_CELLS (MAZE_MAX_W * MAZE_MAX_H)

#define WALL_N 0x01u
#define WALL_E 0x02u
#define WALL_S 0x04u
#define WALL_W 0x08u
#define WALL_ALL (WALL_N | WALL_E | WALL_S | WALL_W)

enum {
    DIR_N = 0,
    DIR_E = 1,
    DIR_S = 2,
    DIR_W = 3
};

enum {
    ALGO_DECEPTIVE    = 0,
    ALGO_WILSON       = 1,
    ALGO_GROWING_TREE = 2,
    ALGO_BACKTRACKER  = 3,
    ALGO_HUNT_KILL    = 4,
    ALGO_PRIM         = 5,
    ALGO_COUNT        = 6
};

enum {
    GOAL_FARTHEST = 0, /* Graph diameter / interior traps - defeats compass & wall-follower */
    GOAL_CORNERS  = 1  /* Classic (0,0) -> (W-1,H-1) */
};

enum {
    PRESET_SMALL = 0,
    PRESET_MED   = 1,
    PRESET_LARGE = 2,
    PRESET_DARK  = 3,
    PRESET_CUSTOM = 4
};

enum {
    VIS_UNSEEN = 0,
    VIS_MEMORY = 1,
    VIS_LIT    = 2
};

enum {
    BTN_SMALL = 1,
    BTN_MED,
    BTN_LARGE,
    BTN_DARK,
    BTN_CUSTOM,
    BTN_RESTART,
    BTN_REGEN,
    BTN_FOG,
    BTN_HINT,
    BTN_SFX,
    BTN_EXIT,

    /* Win modal buttons */
    WIN_REPLAY = 50,
    WIN_NEW_MAZE,
    WIN_CUSTOMIZE,

    /* Custom dialog buttons */
    DLG_W_M5 = 100, DLG_W_M1, DLG_W_P1, DLG_W_P5,
    DLG_H_M5, DLG_H_M1, DLG_H_P1, DLG_H_P5,
    DLG_ALGO_PREV, DLG_ALGO_NEXT,
    DLG_LOOP_M10, DLG_LOOP_M5, DLG_LOOP_P5, DLG_LOOP_P10,
    DLG_FOG_TOGGLE,
    DLG_GOAL_TOGGLE,
    DLG_BOX_W, DLG_BOX_H, DLG_BOX_L,
    DLG_OK, DLG_CANCEL
};

typedef struct {
    int x, y, w, h;
    int id;
} UiBtn;

typedef struct {
    int w;
    int h;
    int algo;
    int loop_pct;
    bool fog;
    int goal_mode;
} MazeConfig;

typedef struct {
    ipo_game_ctx_t *os;
    int scr_w, scr_h;
    uint32_t *fb;

    int preset;
    MazeConfig cfg;
    uint32_t seed;
    uint32_t gen_counter;
    uint32_t rng_state;

    /* Maze state */
    uint8_t walls[MAZE_MAX_CELLS];
    uint8_t trail[MAZE_MAX_CELLS];     /* 0 = unvisited, 1 = visited */
    uint8_t seen[MAZE_MAX_CELLS];      /* VIS_UNSEEN..VIS_LIT */
    uint8_t hint_mark[MAZE_MAX_CELLS]; /* 1 = cell lies on BFS shortest path from player to goal */
    int16_t par_dist;                  /* optimal start -> goal steps */

    /* Generator & BFS scratch arrays (kept off stack) */
    uint8_t gen_vis[MAZE_MAX_CELLS];
    uint8_t in_front[MAZE_MAX_CELLS];
    uint8_t walk_dir[MAZE_MAX_CELLS];
    uint8_t on_main[MAZE_MAX_CELLS];
    uint8_t best_walls[MAZE_MAX_CELLS];
    int16_t stack_x[MAZE_MAX_CELLS];
    int16_t stack_y[MAZE_MAX_CELLS];
    int16_t bfs_q[MAZE_MAX_CELLS];
    int16_t bfs_parent[MAZE_MAX_CELLS];
    int16_t bfs_dist[MAZE_MAX_CELLS];
    int16_t dist_s[MAZE_MAX_CELLS];
    int16_t dist_g[MAZE_MAX_CELLS];

    /* Player & gameplay state */
    int start_x, start_y;
    int goal_x, goal_y;
    int px, py;
    int facing;
    int steps;
    int explored_cnt;
    int clears;
    int same_seed_restarts;
    bool timer_running;
    uint32_t start_ms;
    int elapsed_sec;
    bool won;
    bool show_hint;
    bool sound_on;

    /* Movement key hold repeat state */
    bool held_dir[4];
    uint32_t next_move_ms;
    uint32_t last_tone_ms;

    /* Custom dialog modal state */
    bool custom_open;
    MazeConfig edit_cfg;
    int dlg_focus; /* 0=W, 1=H, 2=Algo, 3=Loops, 4=Fog */
    char dlg_buf[8];
    int dlg_len;

    /* Cached geometry & UI hitboxes */
    int ox, oy, cell_px, wall_px;
    int topbar_h, hud_h, footer_h;
    int mouse_x, mouse_y;
    bool mouse_active;
    UiBtn btns[40];
    int btn_count;
} MazeApp;

static const MazeConfig g_presets[4] = {
    { 15, 11, ALGO_DECEPTIVE,    10, false, GOAL_FARTHEST }, /* SMALL */
    { 25, 17, ALGO_DECEPTIVE,    12, false, GOAL_FARTHEST }, /* MEDIUM */
    { 39, 25, ALGO_WILSON,       15, false, GOAL_FARTHEST }, /* LARGE */
    { 27, 19, ALGO_GROWING_TREE, 15, true,  GOAL_FARTHEST }  /* DARK */
};

static const char *g_algo_names[ALGO_COUNT] = {
    "DECEPTIVE",
    "WILSON LERW",
    "GROWING 75/25",
    "BACKTRACKER",
    "HUNT & KILL",
    "PRIM TREE"
};

static const int g_dx[4] = { 0, 1, 0, -1 };
static const int g_dy[4] = { -1, 0, 1, 0 };
static const uint8_t g_wall_bit[4] = { WALL_N, WALL_E, WALL_S, WALL_W };
static const uint8_t g_opp_bit[4]  = { WALL_S, WALL_W, WALL_N, WALL_E };

/* Palette */
#define COL_BG          0xFF0E131Cu
#define COL_TOOLBAR     0xFF161D2Bu
#define COL_HUD         0xFF121824u
#define COL_BORDER      0xFF2B384Eu
#define COL_BTN_BG      0xFF202A3Du
#define COL_BTN_LIT     0xFF2B3B58u
#define COL_BTN_ACT     0xFF1F5E5Bu
#define COL_BTN_ACT_BDR 0xFF3FD6B5u
#define COL_BTN_WARN    0xFF5A3B18u
#define COL_BTN_WARN_BR 0xFFF0A844u
#define COL_BTN_GEN     0xFF1B4F6Eu
#define COL_BTN_GEN_BR  0xFF4CC3FFu
#define COL_BTN_EXIT    0xFF4F2028u
#define COL_TEXT        0xFFE6EEF9u
#define COL_MUTED       0xFF8C9BB3u
#define COL_GOLD        0xFFFFCA45u
#define COL_EMERALD     0xFF34D399u
#define COL_CYAN        0xFF38BDF8u
#define COL_CORAL       0xFFF87171u

static uint64_t read_tsc_low(void) {
    uint32_t lo = 0, hi = 0;
    __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

static uint32_t mix32(uint32_t x) {
    x += 0x9E3779B9u;
    x = (x ^ (x >> 16)) * 0x85EBCA6Bu;
    x = (x ^ (x >> 13)) * 0xC2B2AE35u;
    return x ^ (x >> 16);
}

static uint32_t rng_next(MazeApp *app) {
    uint32_t x = app->rng_state;
    if (x == 0) x = 0x6D2B79F5u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    app->rng_state = x;
    return x;
}

static int rng_range(MazeApp *app, int n) {
    if (n <= 1) return 0;
    return (int)(rng_next(app) % (uint32_t)n);
}

static void play_sfx(MazeApp *app, int freq_hz, int dur_ms, int vol_pct, bool force) {
    if (!app->sound_on) return;
    uint32_t now = ipo_game_millis();
    if (!force && (now - app->last_tone_ms) < 28u) return;
    app->last_tone_ms = now;
    ipo_game_audio_tone(app->os, freq_hz, dur_ms, vol_pct);
}

static int clampi(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static int cell_idx(const MazeApp *app, int x, int y) {
    return y * app->cfg.w + x;
}

static bool in_bounds(const MazeApp *app, int x, int y) {
    return x >= 0 && y >= 0 && x < app->cfg.w && y < app->cfg.h;
}

static void carve_passage(MazeApp *app, int x, int y, int dir) {
    int nx = x + g_dx[dir];
    int ny = y + g_dy[dir];
    if (!in_bounds(app, nx, ny)) return;
    app->walls[cell_idx(app, x, y)] &= (uint8_t)~g_wall_bit[dir];
    app->walls[cell_idx(app, nx, ny)] &= (uint8_t)~g_opp_bit[dir];
}

static void shuffle_dirs(MazeApp *app, int dirs[4]) {
    for (int i = 0; i < 4; i++) dirs[i] = i;
    for (int i = 3; i > 0; i--) {
        int j = rng_range(app, i + 1);
        int tmp = dirs[i];
        dirs[i] = dirs[j];
        dirs[j] = tmp;
    }
}

static void gen_backtracker(MazeApp *app) {
    int top = 0;
    app->stack_x[0] = 0;
    app->stack_y[0] = 0;
    app->gen_vis[0] = 1;
    top = 1;

    while (top > 0) {
        int cx = app->stack_x[top - 1];
        int cy = app->stack_y[top - 1];
        int dirs[4];
        shuffle_dirs(app, dirs);

        bool moved = false;
        for (int i = 0; i < 4; i++) {
            int d = dirs[i];
            int nx = cx + g_dx[d];
            int ny = cy + g_dy[d];
            if (!in_bounds(app, nx, ny)) continue;
            int nidx = cell_idx(app, nx, ny);
            if (app->gen_vis[nidx]) continue;
            carve_passage(app, cx, cy, d);
            app->gen_vis[nidx] = 1;
            app->stack_x[top] = (int16_t)nx;
            app->stack_y[top] = (int16_t)ny;
            top++;
            moved = true;
            break;
        }
        if (!moved) {
            top--;
        }
    }
}

static void gen_prim(MazeApp *app) {
    int fcount = 0;
    app->gen_vis[0] = 1;

    for (int d = 0; d < 4; d++) {
        int nx = g_dx[d];
        int ny = g_dy[d];
        if (!in_bounds(app, nx, ny)) continue;
        int nidx = cell_idx(app, nx, ny);
        app->in_front[nidx] = 1;
        app->stack_x[fcount] = (int16_t)nx;
        app->stack_y[fcount] = (int16_t)ny;
        fcount++;
    }

    while (fcount > 0) {
        int pick = rng_range(app, fcount);
        int cx = app->stack_x[pick];
        int cy = app->stack_y[pick];
        app->stack_x[pick] = app->stack_x[fcount - 1];
        app->stack_y[pick] = app->stack_y[fcount - 1];
        fcount--;

        int cidx = cell_idx(app, cx, cy);
        app->in_front[cidx] = 0;
        if (app->gen_vis[cidx]) continue;

        int vdirs[4];
        int vcnt = 0;
        for (int d = 0; d < 4; d++) {
            int nx = cx + g_dx[d];
            int ny = cy + g_dy[d];
            if (in_bounds(app, nx, ny) && app->gen_vis[cell_idx(app, nx, ny)]) {
                vdirs[vcnt++] = d;
            }
        }
        if (vcnt > 0) {
            int cd = vdirs[rng_range(app, vcnt)];
            carve_passage(app, cx, cy, cd);
        }
        app->gen_vis[cidx] = 1;

        for (int d = 0; d < 4; d++) {
            int nx = cx + g_dx[d];
            int ny = cy + g_dy[d];
            if (!in_bounds(app, nx, ny)) continue;
            int nidx = cell_idx(app, nx, ny);
            if (!app->gen_vis[nidx] && !app->in_front[nidx]) {
                app->in_front[nidx] = 1;
                app->stack_x[fcount] = (int16_t)nx;
                app->stack_y[fcount] = (int16_t)ny;
                fcount++;
            }
        }
    }
}

static void gen_hunt_kill(MazeApp *app) {
    int cx = 0;
    int cy = 0;
    app->gen_vis[0] = 1;

    for (;;) {
        /* Random walk phase */
        for (;;) {
            int dirs[4];
            shuffle_dirs(app, dirs);
            bool stepped = false;
            for (int i = 0; i < 4; i++) {
                int d = dirs[i];
                int nx = cx + g_dx[d];
                int ny = cy + g_dy[d];
                if (!in_bounds(app, nx, ny)) continue;
                int nidx = cell_idx(app, nx, ny);
                if (app->gen_vis[nidx]) continue;
                carve_passage(app, cx, cy, d);
                app->gen_vis[nidx] = 1;
                cx = nx;
                cy = ny;
                stepped = true;
                break;
            }
            if (!stepped) break;
        }

        /* Hunt phase */
        bool found = false;
        int start_row = rng_range(app, app->cfg.h);
        for (int ry = 0; ry < app->cfg.h && !found; ry++) {
            int y = (start_row + ry) % app->cfg.h;
            bool rev = ((rng_next(app) & 1u) != 0u);
            for (int rx = 0; rx < app->cfg.w && !found; rx++) {
                int x = rev ? (app->cfg.w - 1 - rx) : rx;
                int idx = cell_idx(app, x, y);
                if (app->gen_vis[idx]) continue;

                int vdirs[4];
                int vcnt = 0;
                for (int d = 0; d < 4; d++) {
                    int nx = x + g_dx[d];
                    int ny = y + g_dy[d];
                    if (in_bounds(app, nx, ny) && app->gen_vis[cell_idx(app, nx, ny)]) {
                        vdirs[vcnt++] = d;
                    }
                }
                if (vcnt > 0) {
                    int cd = vdirs[rng_range(app, vcnt)];
                    carve_passage(app, x, y, cd);
                    app->gen_vis[idx] = 1;
                    cx = x;
                    cy = y;
                    found = true;
                }
            }
        }
        if (!found) break;
    }
}

static int run_bfs_dists(MazeApp *app, int sx, int sy, int16_t *out_dist, int16_t *out_parent) {
    int total = app->cfg.w * app->cfg.h;
    for (int i = 0; i < total; i++) {
        out_dist[i] = -1;
        if (out_parent) out_parent[i] = -1;
    }

    int sidx = cell_idx(app, sx, sy);
    int head = 0, tail = 0;
    out_dist[sidx] = 0;
    app->bfs_q[tail++] = (int16_t)sidx;

    while (head < tail) {
        int cur = app->bfs_q[head++];
        int cx = cur % app->cfg.w;
        int cy = cur / app->cfg.w;
        uint8_t w = app->walls[cur];
        for (int d = 0; d < 4; d++) {
            if (w & g_wall_bit[d]) continue;
            int nx = cx + g_dx[d];
            int ny = cy + g_dy[d];
            if (!in_bounds(app, nx, ny)) continue;
            int nidx = cell_idx(app, nx, ny);
            if (out_dist[nidx] >= 0) continue;
            out_dist[nidx] = (int16_t)(out_dist[cur] + 1);
            if (out_parent) out_parent[nidx] = (int16_t)cur;
            app->bfs_q[tail++] = (int16_t)nidx;
        }
    }
    return tail;
}

static void gen_growing_tree(MazeApp *app, int newest_pct) {
    int sx0 = app->cfg.w / 2;
    int sy0 = app->cfg.h / 2;
    app->stack_x[0] = (int16_t)sx0;
    app->stack_y[0] = (int16_t)sy0;
    app->gen_vis[cell_idx(app, sx0, sy0)] = 1;
    int acnt = 1;

    while (acnt > 0) {
        int pick = (rng_range(app, 100) < newest_pct) ? (acnt - 1) : rng_range(app, acnt);
        int cx = app->stack_x[pick];
        int cy = app->stack_y[pick];

        int vd[4], vc = 0;
        for (int d = 0; d < 4; d++) {
            int nx = cx + g_dx[d];
            int ny = cy + g_dy[d];
            if (in_bounds(app, nx, ny) && !app->gen_vis[cell_idx(app, nx, ny)]) {
                vd[vc++] = d;
            }
        }
        if (vc > 0) {
            int d = vd[rng_range(app, vc)];
            int nx = cx + g_dx[d];
            int ny = cy + g_dy[d];
            carve_passage(app, cx, cy, d);
            app->gen_vis[cell_idx(app, nx, ny)] = 1;
            app->stack_x[acnt] = (int16_t)nx;
            app->stack_y[acnt] = (int16_t)ny;
            acnt++;
        } else {
            app->stack_x[pick] = app->stack_x[acnt - 1];
            app->stack_y[pick] = app->stack_y[acnt - 1];
            acnt--;
        }
    }
}

static void gen_wilson(MazeApp *app) {
    int total = app->cfg.w * app->cfg.h;
    int root = cell_idx(app, app->cfg.w / 2, app->cfg.h / 2);
    app->gen_vis[root] = 1;

    for (int i = 0; i < total; i++) app->bfs_q[i] = (int16_t)i;
    for (int i = total - 1; i > 0; i--) {
        int j = rng_range(app, i + 1);
        int16_t tmp = app->bfs_q[i];
        app->bfs_q[i] = app->bfs_q[j];
        app->bfs_q[j] = tmp;
    }

    for (int k = 0; k < total; k++) {
        int start = app->bfs_q[k];
        if (app->gen_vis[start]) continue;

        int cur = start;
        while (!app->gen_vis[cur]) {
            int cx = cur % app->cfg.w;
            int cy = cur / app->cfg.w;
            int vd[4], vc = 0;
            for (int d = 0; d < 4; d++) {
                if (in_bounds(app, cx + g_dx[d], cy + g_dy[d])) vd[vc++] = d;
            }
            int d = vd[rng_range(app, vc)];
            app->walk_dir[cur] = (uint8_t)d;
            cur = cell_idx(app, cx + g_dx[d], cy + g_dy[d]);
        }

        cur = start;
        while (!app->gen_vis[cur]) {
            int d = app->walk_dir[cur];
            int cx = cur % app->cfg.w;
            int cy = cur / app->cfg.w;
            carve_passage(app, cx, cy, d);
            app->gen_vis[cur] = 1;
            cur = cell_idx(app, cx + g_dx[d], cy + g_dy[d]);
        }
    }
}

static void select_endpoints(MazeApp *app) {
    if (app->cfg.goal_mode == GOAL_CORNERS) {
        app->start_x = 0;
        app->start_y = 0;
        app->goal_x = app->cfg.w - 1;
        app->goal_y = app->cfg.h - 1;
        return;
    }

    int total = app->cfg.w * app->cfg.h;
    run_bfs_dists(app, app->cfg.w / 2, app->cfg.h / 2, app->dist_s, NULL);

    int best_a = 0, best_sa = -1;
    for (int i = 0; i < total; i++) {
        int x = i % app->cfg.w;
        int y = i / app->cfg.w;
        int interior = (x > 0 && y > 0 && x < app->cfg.w - 1 && y < app->cfg.h - 1) ? 3 : 0;
        int sc = (int)app->dist_s[i] * 4 + interior;
        if (sc > best_sa) {
            best_sa = sc;
            best_a = i;
        }
    }

    int ax = best_a % app->cfg.w;
    int ay = best_a / app->cfg.w;
    run_bfs_dists(app, ax, ay, app->dist_s, NULL);

    int best_b = (best_a == 0) ? (total - 1) : 0;
    int best_sb = -1;
    for (int i = 0; i < total; i++) {
        if (i == best_a) continue;
        int x = i % app->cfg.w;
        int y = i / app->cfg.w;
        int interior = (x > 0 && y > 0 && x < app->cfg.w - 1 && y < app->cfg.h - 1) ? 3 : 0;
        int sc = (int)app->dist_s[i] * 4 + interior;
        if (sc > best_sb) {
            best_sb = sc;
            best_b = i;
        }
    }

    int bx = best_b % app->cfg.w;
    int by = best_b / app->cfg.w;
    if (ax + ay <= bx + by) {
        app->start_x = ax; app->start_y = ay;
        app->goal_x  = bx; app->goal_y  = by;
    } else {
        app->start_x = bx; app->start_y = by;
        app->goal_x  = ax; app->goal_y  = ay;
    }
}

static void add_smart_loops(MazeApp *app) {
    if (app->cfg.loop_pct <= 0) return;

    int total = app->cfg.w * app->cfg.h;
    run_bfs_dists(app, app->start_x, app->start_y, app->dist_s, app->bfs_parent);
    run_bfs_dists(app, app->goal_x, app->goal_y, app->dist_g, NULL);
    int gidx = cell_idx(app, app->goal_x, app->goal_y);
    int par0 = app->dist_s[gidx];
    if (par0 <= 0) return;

    /* Compute which cells sit on the main optimal path */
    memset(app->on_main, 0, (size_t)total);
    int cur = gidx;
    while (cur >= 0) {
        app->on_main[cur] = 1;
        cur = app->bfs_parent[cur];
    }

    /* Use stack_x as safe shuffled cell order (run_bfs_dists overwrites bfs_q) */
    for (int i = 0; i < total; i++) app->stack_x[i] = (int16_t)i;
    for (int i = total - 1; i > 0; i--) {
        int j = rng_range(app, i + 1);
        int16_t tmp = app->stack_x[i];
        app->stack_x[i] = app->stack_x[j];
        app->stack_x[j] = tmp;
    }

    int braid_chance = clampi(app->cfg.loop_pct * 3, 0, 95);
    int added = 0;

    /* Pass 0 eliminates leaves whose nearest junction is <= 4 steps away (killing tiny easy stubs),
     * Pass 1 braids remaining dead ends up to the target budget without creating shortcuts. */
    for (int pass = 0; pass < 2; pass++) {
        for (int k = 0; k < total; k++) {
            int u = app->stack_x[k];
            uint8_t wu = app->walls[u];
            int open_deg = 0;
            for (int d = 0; d < 4; d++) {
                if (!(wu & g_wall_bit[d])) open_deg++;
            }
            if (open_deg != 1) continue;

            if (pass == 0) {
                int probe = u, prev = -1, steps_to_fork = 0;
                bool is_shallow = false;
                while (steps_to_fork < 4) {
                    int pdeg = 0, next_cell = -1;
                    int px = probe % app->cfg.w, py = probe / app->cfg.w;
                    uint8_t pw = app->walls[probe];
                    for (int dd = 0; dd < 4; dd++) {
                        if (pw & g_wall_bit[dd]) continue;
                        pdeg++;
                        int nx = px + g_dx[dd], ny = py + g_dy[dd];
                        if (in_bounds(app, nx, ny)) {
                            int nidx = cell_idx(app, nx, ny);
                            if (nidx != prev) next_cell = nidx;
                        }
                    }
                    if (app->on_main[probe] || pdeg >= 3) {
                        is_shallow = true;
                        break;
                    }
                    if (next_cell < 0) break;
                    prev = probe;
                    probe = next_cell;
                    steps_to_fork++;
                }
                if (!is_shallow) continue;
            } else {
                if ((int)(rng_next(app) % 100u) >= braid_chance) continue;
            }

            int ux = u % app->cfg.w;
            int uy = u / app->cfg.w;
            int best_dir = -1;
            int best_score = -1;

            for (int d = 0; d < 4; d++) {
                if (!(wu & g_wall_bit[d])) continue;
                int vx = ux + g_dx[d];
                int vy = uy + g_dy[d];
                if (!in_bounds(app, vx, vy)) continue;
                int v = cell_idx(app, vx, vy);

                int via1 = app->dist_s[u] + 1 + app->dist_g[v];
                int via2 = app->dist_s[v] + 1 + app->dist_g[u];
                int min_via = (via1 < via2) ? via1 : via2;
                if (min_via < (par0 * 96) / 100) continue;

                int sep = app->dist_s[u] - app->dist_s[v];
                if (sep < 0) sep = -sep;
                if (sep < 4) continue;

                int cand_sc = sep + (app->on_main[v] ? 0 : 12);
                if (cand_sc > best_score) {
                    best_score = cand_sc;
                    best_dir = d;
                }
            }

            if (best_dir >= 0) {
                carve_passage(app, ux, uy, best_dir);
                added++;
                if ((added & 1) == 0) {
                    run_bfs_dists(app, app->start_x, app->start_y, app->dist_s, NULL);
                    run_bfs_dists(app, app->goal_x, app->goal_y, app->dist_g, NULL);
                }
            }
        }
    }
}

static int eval_deceptive_score(MazeApp *app) {
    int total = app->cfg.w * app->cfg.h;
    int sidx = cell_idx(app, app->start_x, app->start_y);
    int gidx = cell_idx(app, app->goal_x, app->goal_y);

    run_bfs_dists(app, app->start_x, app->start_y, app->dist_s, app->bfs_parent);
    int par = app->dist_s[gidx];
    if (par <= 0) return -100000000;

    memset(app->on_main, 0, (size_t)total);
    memset(app->in_front, 0, (size_t)total);

    int cur = gidx;
    while (cur >= 0) {
        app->on_main[cur] = 1;
        app->in_front[cur] = 1;
        cur = app->bfs_parent[cur];
    }

    int score = par * 4;
    int deep_branches = 0;
    int short_stubs = 0;
    int main_forks = 0;

    for (int i = 0; i < total; i++) {
        if (!app->on_main[i]) continue;
        int ix = i % app->cfg.w;
        int iy = i / app->cfg.w;
        uint8_t wi = app->walls[i];

        int deg = 0;
        for (int d = 0; d < 4; d++) {
            if (!(wi & g_wall_bit[d])) deg++;
        }
        if (deg >= 3) main_forks++;

        bool early = (app->dist_s[i] <= (par * 2) / 3);

        for (int d = 0; d < 4; d++) {
            if (wi & g_wall_bit[d]) continue;
            int vx = ix + g_dx[d];
            int vy = iy + g_dy[d];
            if (!in_bounds(app, vx, vy)) continue;
            int v = cell_idx(app, vx, vy);
            if (app->in_front[v]) continue;

            int head = 0, tail = 0;
            app->in_front[v] = 1;
            app->bfs_dist[v] = 1;
            app->bfs_q[tail++] = (int16_t)v;

            int max_depth = 1;
            int sub_forks = 0;
            int bait_dist = 9999;

            while (head < tail) {
                int u = app->bfs_q[head++];
                int ux = u % app->cfg.w;
                int uy = u / app->cfg.w;
                uint8_t wu = app->walls[u];

                int mh = (ux > app->goal_x ? ux - app->goal_x : app->goal_x - ux) +
                         (uy > app->goal_y ? uy - app->goal_y : app->goal_y - uy);
                if (mh < bait_dist) bait_dist = mh;

                int udeg = 0;
                for (int dd = 0; dd < 4; dd++) {
                    if (!(wu & g_wall_bit[dd])) udeg++;
                }
                if (udeg >= 3) sub_forks++;

                for (int dd = 0; dd < 4; dd++) {
                    if (wu & g_wall_bit[dd]) continue;
                    int nx = ux + g_dx[dd];
                    int ny = uy + g_dy[dd];
                    if (!in_bounds(app, nx, ny)) continue;
                    int nidx = cell_idx(app, nx, ny);
                    if (app->in_front[nidx]) continue;
                    app->in_front[nidx] = 1;
                    app->bfs_dist[nidx] = (int16_t)(app->bfs_dist[u] + 1);
                    if (app->bfs_dist[nidx] > max_depth) max_depth = app->bfs_dist[nidx];
                    app->bfs_q[tail++] = (int16_t)nidx;
                }
            }

            if (max_depth <= 3) {
                short_stubs++;
                score -= 55;
            } else if (max_depth >= 7) {
                deep_branches++;
                int mult = early ? 2 : 1;
                score += mult * (clampi(max_depth, 0, 50) * 8 + clampi(tail, 0, 90) * 3 + sub_forks * 24);
                if (bait_dist <= 3 && max_depth >= 7) {
                    score += 110;
                }
            }
        }
    }

    (void)sidx;
    score += deep_branches * 65 + main_forks * 18 - short_stubs * 20;
    return score;
}

static void gen_deceptive(MazeApp *app) {
    int total = app->cfg.w * app->cfg.h;
    int cand_count = (total <= 600) ? 24 : ((total <= 1200) ? 14 : 9);

    int best_score = -2000000000;
    int best_sx = 0, best_sy = 0, best_gx = app->cfg.w - 1, best_gy = app->cfg.h - 1;

    for (int k = 0; k < cand_count; k++) {
        memset(app->walls, WALL_ALL, (size_t)total);
        memset(app->gen_vis, 0, (size_t)total);
        memset(app->in_front, 0, (size_t)total);

        int kind = k % 5;
        if (kind == 0) {
            gen_growing_tree(app, 91);
        } else if (kind == 1) {
            gen_growing_tree(app, 86);
        } else if (kind == 2) {
            gen_hunt_kill(app);
        } else if (kind == 3) {
            gen_growing_tree(app, 82);
        } else {
            gen_wilson(app);
        }

        select_endpoints(app);
        int sc = eval_deceptive_score(app);
        if (k == 0 || sc > best_score) {
            best_score = sc;
            memcpy(app->best_walls, app->walls, (size_t)total);
            best_sx = app->start_x;
            best_sy = app->start_y;
            best_gx = app->goal_x;
            best_gy = app->goal_y;
        }
    }

    memcpy(app->walls, app->best_walls, (size_t)total);
    app->start_x = best_sx;
    app->start_y = best_sy;
    app->goal_x  = best_gx;
    app->goal_y  = best_gy;
}

static int run_bfs(MazeApp *app, int sx, int sy, int gx, int gy, bool mark_hint) {
    int total = app->cfg.w * app->cfg.h;
    for (int i = 0; i < total; i++) {
        app->bfs_dist[i] = -1;
        app->bfs_parent[i] = -1;
        if (mark_hint) app->hint_mark[i] = 0;
    }

    int sidx = cell_idx(app, sx, sy);
    int gidx = cell_idx(app, gx, gy);
    int head = 0, tail = 0;
    app->bfs_dist[sidx] = 0;
    app->bfs_q[tail++] = (int16_t)sidx;

    while (head < tail) {
        int cur = app->bfs_q[head++];
        if (cur == gidx) break;
        int cx = cur % app->cfg.w;
        int cy = cur / app->cfg.w;
        uint8_t w = app->walls[cur];
        for (int d = 0; d < 4; d++) {
            if (w & g_wall_bit[d]) continue;
            int nx = cx + g_dx[d];
            int ny = cy + g_dy[d];
            if (!in_bounds(app, nx, ny)) continue;
            int nidx = cell_idx(app, nx, ny);
            if (app->bfs_dist[nidx] >= 0) continue;
            app->bfs_dist[nidx] = (int16_t)(app->bfs_dist[cur] + 1);
            app->bfs_parent[nidx] = (int16_t)cur;
            app->bfs_q[tail++] = (int16_t)nidx;
        }
    }

    if (app->bfs_dist[gidx] >= 0 && mark_hint) {
        int cur = gidx;
        while (cur >= 0) {
            app->hint_mark[cur] = 1;
            cur = app->bfs_parent[cur];
        }
    }
    return app->bfs_dist[gidx];
}

static void update_visibility(MazeApp *app) {
    int total = app->cfg.w * app->cfg.h;
    if (!app->cfg.fog) {
        for (int i = 0; i < total; i++) app->seen[i] = VIS_LIT;
        return;
    }

    const int radius_sq = 11; /* ~3.3 tiles lantern radius */
    for (int y = 0; y < app->cfg.h; y++) {
        for (int x = 0; x < app->cfg.w; x++) {
            int idx = cell_idx(app, x, y);
            int dx = x - app->px;
            int dy = y - app->py;
            if (dx * dx + dy * dy <= radius_sq) {
                app->seen[idx] = VIS_LIT;
            } else if (app->seen[idx] == VIS_LIT) {
                app->seen[idx] = VIS_MEMORY;
            }
        }
    }
}

static void mark_visited_cell(MazeApp *app, int x, int y) {
    int idx = cell_idx(app, x, y);
    if (!app->trail[idx]) {
        app->trail[idx] = 1;
        app->explored_cnt++;
    }
}

static void restart_same_maze(MazeApp *app, bool from_user) {
    int total = app->cfg.w * app->cfg.h;
    memset(app->trail, 0, (size_t)total);
    memset(app->seen, VIS_UNSEEN, (size_t)total);
    memset(app->hint_mark, 0, (size_t)total);

    app->px = app->start_x;
    app->py = app->start_y;
    app->facing = DIR_E;
    app->steps = 0;
    app->explored_cnt = 0;
    app->timer_running = false;
    app->elapsed_sec = 0;
    app->won = false;
    if (from_user) {
        app->same_seed_restarts++;
    }
    for (int i = 0; i < 4; i++) app->held_dir[i] = false;

    mark_visited_cell(app, app->px, app->py);
    update_visibility(app);
    if (app->show_hint) {
        run_bfs(app, app->px, app->py, app->goal_x, app->goal_y, true);
    }

    if (from_user) {
        play_sfx(app, 520, 45, 28, true);
    }
}

static void regenerate_maze(MazeApp *app, bool play_sound) {
    app->cfg.w = clampi(app->cfg.w, MAZE_MIN_W, MAZE_MAX_W);
    app->cfg.h = clampi(app->cfg.h, MAZE_MIN_H, MAZE_MAX_H);
    app->cfg.algo = clampi(app->cfg.algo, 0, ALGO_COUNT - 1);
    app->cfg.loop_pct = clampi(app->cfg.loop_pct, 0, 40);

    app->gen_counter++;
    uint32_t raw = ipo_game_millis() ^ (uint32_t)read_tsc_low() ^ (app->gen_counter * 0x9E3779B9u);
    app->seed = mix32(raw);
    if (app->seed == 0) app->seed = 0x13572468u;
    app->rng_state = app->seed;

    int total = app->cfg.w * app->cfg.h;
    memset(app->walls, WALL_ALL, (size_t)total);
    memset(app->gen_vis, 0, (size_t)total);
    memset(app->in_front, 0, (size_t)total);

    if (app->cfg.algo == ALGO_DECEPTIVE) {
        gen_deceptive(app);
    } else {
        if (app->cfg.algo == ALGO_WILSON) {
            gen_wilson(app);
        } else if (app->cfg.algo == ALGO_GROWING_TREE) {
            gen_growing_tree(app, 88);
        } else if (app->cfg.algo == ALGO_PRIM) {
            gen_prim(app);
        } else if (app->cfg.algo == ALGO_HUNT_KILL) {
            gen_hunt_kill(app);
        } else {
            gen_backtracker(app);
        }
        select_endpoints(app);
    }

    add_smart_loops(app);
    app->same_seed_restarts = 0;

    app->par_dist = (int16_t)run_bfs(app, app->start_x, app->start_y, app->goal_x, app->goal_y, false);
    restart_same_maze(app, false);

    if (play_sound) {
        play_sfx(app, 440, 35, 25, true);
        play_sfx(app, 660, 45, 25, true);
    }
}

static void apply_preset(MazeApp *app, int preset_id) {
    if (preset_id < 0 || preset_id >= 4) return;
    app->preset = preset_id;
    app->cfg = g_presets[preset_id];
    app->custom_open = false;
    regenerate_maze(app, true);
}

static bool try_step(MazeApp *app, int dir) {
    if (app->won || app->custom_open) return false;
    app->facing = dir;
    int idx = cell_idx(app, app->px, app->py);
    if (app->walls[idx] & g_wall_bit[dir]) {
        play_sfx(app, 145, 25, 18, false);
        return false;
    }

    int nx = app->px + g_dx[dir];
    int ny = app->py + g_dy[dir];
    if (!in_bounds(app, nx, ny)) return false;

    if (!app->timer_running) {
        app->timer_running = true;
        app->start_ms = ipo_game_millis();
    }

    app->px = nx;
    app->py = ny;
    app->steps++;
    mark_visited_cell(app, nx, ny);
    update_visibility(app);

    if (app->show_hint) {
        run_bfs(app, app->px, app->py, app->goal_x, app->goal_y, true);
    }

    if (app->px == app->goal_x && app->py == app->goal_y) {
        app->won = true;
        app->clears++;
        app->timer_running = false;
        play_sfx(app, 523, 60, 32, true);
        play_sfx(app, 659, 60, 32, true);
        play_sfx(app, 784, 70, 34, true);
        play_sfx(app, 1046, 120, 36, true);
    } else {
        play_sfx(app, 320 + ((app->steps & 3) * 35), 14, 14, false);
    }
    return true;
}

static void compute_board_geometry(MazeApp *app) {
    app->topbar_h = 34;
    app->hud_h = 28;
    app->footer_h = 20;

    int play_top = app->topbar_h + app->hud_h;
    int avail_w = app->scr_w - 28;
    int avail_h = app->scr_h - play_top - app->footer_h - 20;

    int cw = (avail_w - 4) / app->cfg.w;
    int ch = (avail_h - 4) / app->cfg.h;
    int cs = (cw < ch) ? cw : ch;
    if (cs < 8) cs = 8;
    if (cs > 38) cs = 38;

    int wt = (cs >= 22) ? 3 : 2;
    int mw = app->cfg.w * cs + wt;
    int mh = app->cfg.h * cs + wt;

    app->cell_px = cs;
    app->wall_px = wt;
    app->ox = (app->scr_w - mw) / 2;
    app->oy = play_top + (app->scr_h - play_top - app->footer_h - mh) / 2;
}

static void add_btn(MazeApp *app, int x, int y, int w, int h, int id) {
    if (app->btn_count >= (int)(sizeof(app->btns) / sizeof(app->btns[0]))) return;
    app->btns[app->btn_count++] = (UiBtn){ x, y, w, h, id };
}

static void draw_ui_button(MazeApp *app, int x, int y, int w, int h, const char *label,
                           uint32_t bg, uint32_t border, uint32_t fg, int id) {
    bool hov = app->mouse_active && ipo_ui_pt_in_rect(app->mouse_x, app->mouse_y, x, y, w, h);
    uint32_t use_bg = hov ? ((bg == COL_BTN_BG) ? COL_BTN_LIT : (bg | 0x00101418u)) : bg;
    uint32_t use_br = hov ? 0xFFFFFFFFu : border;
    ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, x, y, w, h, use_bg);
    ipo_ui_draw_rect(app->fb, app->scr_w, app->scr_h, x, y, w, h, 1, use_br);
    ipo_ui_draw_text_centered(app->fb, app->scr_w, app->scr_h, x, y, w, h, label, 1, fg);
    if (id != 0) add_btn(app, x, y, w, h, id);
}

static void render_toolbar_and_hud(MazeApp *app) {
    /* Top toolbar */
    ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, 0, 0, app->scr_w, app->topbar_h, COL_TOOLBAR);
    ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, 0, app->topbar_h - 1, app->scr_w, 1, COL_BORDER);

    int cx = 6;
    const int by = 5;
    const int bh = 24;

    struct { int id; int preset; const char *txt; int w; } pbtns[] = {
        { BTN_SMALL,  PRESET_SMALL,  "1:SMALL",  60 },
        { BTN_MED,    PRESET_MED,    "2:MED",    48 },
        { BTN_LARGE,  PRESET_LARGE,  "3:LARGE",  60 },
        { BTN_DARK,   PRESET_DARK,   "4:DARK",   54 },
        { BTN_CUSTOM, PRESET_CUSTOM, "5:CUSTOM", 66 }
    };

    for (int i = 0; i < 5; i++) {
        bool act = (app->preset == pbtns[i].preset) && !app->custom_open;
        if (pbtns[i].id == BTN_CUSTOM && app->custom_open) act = true;
        draw_ui_button(app, cx, by, pbtns[i].w, bh, pbtns[i].txt,
                       act ? COL_BTN_ACT : COL_BTN_BG,
                       act ? COL_BTN_ACT_BDR : COL_BORDER,
                       act ? 0xFFFFFFFFu : COL_TEXT,
                       pbtns[i].id);
        cx += pbtns[i].w + 4;
    }

    /* Divider */
    ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, cx + 1, by + 2, 1, bh - 4, COL_BORDER);
    cx += 6;

    /* Required action buttons: Restart Same Maze & Regenerate New Random Maze */
    draw_ui_button(app, cx, by, 82, bh, "[R] RESTART",
                   COL_BTN_WARN, COL_BTN_WARN_BR, 0xFFFFF3DCu, BTN_RESTART);
    cx += 86;

    draw_ui_button(app, cx, by, 92, bh, "[G] NEW MAZE",
                   COL_BTN_GEN, COL_BTN_GEN_BR, 0xFFE6F8FFu, BTN_REGEN);
    cx += 96;

    /* Divider */
    ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, cx + 1, by + 2, 1, bh - 4, COL_BORDER);
    cx += 6;

    /* Toggles */
    draw_ui_button(app, cx, by, 54, bh, app->cfg.fog ? "F:FOG*" : "F:FOG",
                   app->cfg.fog ? COL_BTN_ACT : COL_BTN_BG,
                   app->cfg.fog ? COL_BTN_ACT_BDR : COL_BORDER,
                   app->cfg.fog ? 0xFFFFFFFFu : COL_MUTED, BTN_FOG);
    cx += 58;

    draw_ui_button(app, cx, by, 60, bh, app->show_hint ? "H:HINT*" : "H:HINT",
                   app->show_hint ? COL_BTN_ACT : COL_BTN_BG,
                   app->show_hint ? COL_GOLD : COL_BORDER,
                   app->show_hint ? COL_GOLD : COL_MUTED, BTN_HINT);
    cx += 64;

    draw_ui_button(app, cx, by, 54, bh, app->sound_on ? "M:SFX" : "M:MUTE",
                   COL_BTN_BG, COL_BORDER,
                   app->sound_on ? COL_EMERALD : COL_MUTED, BTN_SFX);

    /* Exit right-aligned */
    draw_ui_button(app, app->scr_w - 60, by, 54, bh, "ESC",
                   COL_BTN_EXIT, COL_CORAL, 0xFFFFE4E6u, BTN_EXIT);

    /* HUD Bar */
    int hy = app->topbar_h;
    ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, 0, hy, app->scr_w, app->hud_h, COL_HUD);
    ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, 0, hy + app->hud_h - 1, app->scr_w, 1, COL_BORDER);

    char left_info[96];
    snprintf(left_info, sizeof(left_info), "GRID:%dx%d  %s  LOOPS:%d%%  SEED:#%08X",
             app->cfg.w, app->cfg.h, g_algo_names[app->cfg.algo], app->cfg.loop_pct, app->seed);
    ipo_ui_draw_text(app->fb, app->scr_w, app->scr_h, 10, hy + 10, left_info, 1, COL_MUTED);

    int total = app->cfg.w * app->cfg.h;
    int exp_pct = (total > 0) ? (app->explored_cnt * 100) / total : 0;
    int sec = app->elapsed_sec;
    if (app->timer_running) {
        sec = (int)((ipo_game_millis() - app->start_ms) / 1000u);
    }
    int mm = sec / 60;
    int ss = sec % 60;

    char right_info[96];
    snprintf(right_info, sizeof(right_info), "STEPS:%d (PAR:%d)   MAP:%d%%   TIME:%02d:%02d   CLEARS:%d",
             app->steps, app->par_dist, exp_pct, mm, ss, app->clears);
    int rw = ipo_ui_text_width(right_info, 1);
    ipo_ui_draw_text(app->fb, app->scr_w, app->scr_h, app->scr_w - rw - 10, hy + 10, right_info, 1, COL_TEXT);

    /* Footer */
    int fy = app->scr_h - app->footer_h;
    ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, 0, fy, app->scr_w, app->footer_h, COL_TOOLBAR);
    ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, 0, fy, app->scr_w, 1, COL_BORDER);
    const char *foot = "ARROWS/WASD: MOVE  |  R: RESTART SAME MAZE  |  G/N: NEW RANDOM MAZE  |  1-4: PRESETS  5/C: CUSTOM  F: FOG  H: HINT";
    ipo_ui_draw_text_centered(app->fb, app->scr_w, app->scr_h, 0, fy + 1, app->scr_w, app->footer_h - 1,
                              foot, 1, COL_MUTED);
}

static bool wall_visible(const MazeApp *app, int x1, int y1, int x2, int y2, uint8_t *out_vis) {
    uint8_t v1 = app->seen[cell_idx(app, x1, y1)];
    uint8_t v2 = in_bounds(app, x2, y2) ? app->seen[cell_idx(app, x2, y2)] : VIS_UNSEEN;
    uint8_t best = (v1 > v2) ? v1 : v2;
    *out_vis = best;
    return best != VIS_UNSEEN;
}

static void render_maze_board(MazeApp *app) {
    compute_board_geometry(app);
    int cs = app->cell_px;
    int wt = app->wall_px;
    int mw = app->cfg.w * cs + wt;
    int mh = app->cfg.h * cs + wt;

    /* Outer shadow & frame */
    ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, app->ox - 5, app->oy - 5, mw + 10, mh + 10, 0xFF0A0E16u);
    ipo_ui_draw_rect(app->fb, app->scr_w, app->scr_h, app->ox - 3, app->oy - 3, mw + 6, mh + 6, 1, 0xFF334155u);

    /* 1. Draw cell floors & overlays */
    for (int y = 0; y < app->cfg.h; y++) {
        for (int x = 0; x < app->cfg.w; x++) {
            int idx = cell_idx(app, x, y);
            uint8_t v = app->seen[idx];
            int cx = app->ox + x * cs;
            int cy = app->oy + y * cs;

            uint32_t floor_col = 0xFF0C1018u;
            if (v == VIS_LIT) {
                if (x == app->start_x && y == app->start_y) {
                    floor_col = 0xFF143D32u;
                } else if (x == app->goal_x && y == app->goal_y) {
                    floor_col = 0xFF423110u;
                } else if (app->trail[idx]) {
                    floor_col = 0xFF1D334Cu;
                } else {
                    floor_col = ((x + y) & 1) ? 0xFF172030u : 0xFF1A2436u;
                }
            } else if (v == VIS_MEMORY) {
                if (x == app->start_x && y == app->start_y) {
                    floor_col = 0xFF0F2621u;
                } else if (x == app->goal_x && y == app->goal_y) {
                    floor_col = 0xFF281F0Eu;
                } else if (app->trail[idx]) {
                    floor_col = 0xFF132030u;
                } else {
                    floor_col = 0xFF101622u;
                }
            }

            ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, cx, cy, cs + wt, cs + wt, floor_col);

            if (v == VIS_UNSEEN) continue;

            int in_x = cx + wt;
            int in_y = cy + wt;
            int in_sz = cs - wt;
            if (in_sz < 4) in_sz = 4;

            /* Visited breadcrumb */
            if (app->trail[idx] && !(x == app->px && y == app->py) &&
                !(x == app->start_x && y == app->start_y) &&
                !(x == app->goal_x && y == app->goal_y)) {
                int dot = (in_sz >= 14) ? 4 : 2;
                uint32_t dcol = (v == VIS_LIT) ? 0xFF38BDF8u : 0xFF234F6Bu;
                ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h,
                                 in_x + (in_sz - dot) / 2,
                                 in_y + (in_sz - dot) / 2,
                                 dot, dot, dcol);
            }

            /* Shortest path hint marker */
            if (app->show_hint && app->hint_mark[idx] && !(x == app->px && y == app->py)) {
                int hsz = (in_sz >= 14) ? 6 : 3;
                uint32_t hcol = (v == VIS_LIT) ? COL_GOLD : 0xFF9E7B26u;
                ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h,
                                 in_x + (in_sz - hsz) / 2,
                                 in_y + (in_sz - hsz) / 2,
                                 hsz, hsz, hcol);
            }

            /* Start tile marker */
            if (x == app->start_x && y == app->start_y) {
                ipo_ui_draw_rect(app->fb, app->scr_w, app->scr_h, in_x + 1, in_y + 1, in_sz - 2, in_sz - 2, 1, COL_EMERALD);
                if (in_sz >= 9 && !(app->px == x && app->py == y)) {
                    ipo_ui_draw_text_centered(app->fb, app->scr_w, app->scr_h,
                                              in_x, in_y, in_sz, in_sz, "S", 1, COL_EMERALD);
                }
            }

            /* Exit beacon marker */
            if (x == app->goal_x && y == app->goal_y) {
                uint32_t gcol = (v == VIS_LIT) ? COL_GOLD : 0xFFA17D28u;
                ipo_ui_draw_rect(app->fb, app->scr_w, app->scr_h, in_x + 1, in_y + 1, in_sz - 2, in_sz - 2, 2, gcol);
                if (in_sz >= 12) {
                    ipo_ui_draw_text_centered(app->fb, app->scr_w, app->scr_h,
                                              in_x, in_y, in_sz, in_sz, "E", 1, gcol);
                } else {
                    ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h,
                                     in_x + 2, in_y + 2, in_sz - 4, in_sz - 4, gcol);
                }
            }
        }
    }

    /* 2. Draw walls cleanly on cell edges */
    for (int y = 0; y < app->cfg.h; y++) {
        for (int x = 0; x < app->cfg.w; x++) {
            uint8_t w = app->walls[cell_idx(app, x, y)];
            int cx = app->ox + x * cs;
            int cy = app->oy + y * cs;
            uint8_t vis = VIS_UNSEEN;

            if ((w & WALL_N) && wall_visible(app, x, y, x, y - 1, &vis)) {
                uint32_t col = (vis == VIS_LIT) ? 0xFF94A3B8u : 0xFF3E4C63u;
                uint32_t hi  = (vis == VIS_LIT) ? 0xFFCBD5E1u : 0xFF4B5B75u;
                ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, cx, cy, cs + wt, wt, col);
                if (wt >= 2) ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, cx, cy, cs + wt, 1, hi);
            }
            if ((w & WALL_W) && wall_visible(app, x, y, x - 1, y, &vis)) {
                uint32_t col = (vis == VIS_LIT) ? 0xFF94A3B8u : 0xFF3E4C63u;
                uint32_t hi  = (vis == VIS_LIT) ? 0xFFCBD5E1u : 0xFF4B5B75u;
                ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, cx, cy, wt, cs + wt, col);
                if (wt >= 2) ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, cx, cy, 1, cs + wt, hi);
            }
            if (x == app->cfg.w - 1 && (w & WALL_E) && wall_visible(app, x, y, x + 1, y, &vis)) {
                uint32_t col = (vis == VIS_LIT) ? 0xFF94A3B8u : 0xFF3E4C63u;
                ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, cx + cs, cy, wt, cs + wt, col);
            }
            if (y == app->cfg.h - 1 && (w & WALL_S) && wall_visible(app, x, y, x, y + 1, &vis)) {
                uint32_t col = (vis == VIS_LIT) ? 0xFF94A3B8u : 0xFF3E4C63u;
                ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, cx, cy + cs, cs + wt, wt, col);
            }
        }
    }

    /* 3. Draw Player */
    {
        int pcx = app->ox + app->px * cs + wt;
        int pcy = app->oy + app->py * cs + wt;
        int psz = cs - wt;
        int pad = (psz >= 16) ? 3 : ((psz >= 10) ? 2 : 1);
        int bx = pcx + pad;
        int by = pcy + pad;
        int bw = psz - pad * 2;
        if (bw < 5) bw = 5;

        ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, bx, by, bw, bw, 0xFF38BDF8u);
        ipo_ui_draw_rect(app->fb, app->scr_w, app->scr_h, bx, by, bw, bw, 1, 0xFFE0F2FEu);

        /* Inner facing visor dot */
        int voff = bw / 4;
        if (voff < 1) voff = 1;
        int vx = bx + bw / 2 - 1 + g_dx[app->facing] * voff;
        int vy = by + bw / 2 - 1 + g_dy[app->facing] * voff;
        int vsz = (bw >= 12) ? 4 : 2;
        ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, vx - vsz / 2 + 1, vy - vsz / 2 + 1, vsz, vsz, 0xFF0F172Au);
    }
}

static void render_custom_modal(MazeApp *app) {
    if (!app->custom_open) return;

    int dw = 480;
    int dh = 378;
    int dx = (app->scr_w - dw) / 2;
    int dy = (app->scr_h - dh) / 2;

    /* Shadow & panel */
    ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, dx + 6, dy + 6, dw, dh, 0xFF05070Cu);
    ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, dx, dy, dw, dh, 0xFF1B2333u);
    ipo_ui_draw_rect(app->fb, app->scr_w, app->scr_h, dx, dy, dw, dh, 2, COL_BTN_GEN_BR);

    /* Title strip */
    ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, dx + 2, dy + 2, dw - 4, 30, 0xFF14354Du);
    ipo_ui_draw_text_centered(app->fb, app->scr_w, app->scr_h, dx, dy + 2, dw, 30,
                              "CUSTOM MAZE GENERATOR SETTINGS", 2, 0xFFFFFFFFu);

    int ry = dy + 48;
    const int row_h = 42;
    char val_str[32];

    /* Row 0: WIDTH */
    {
        bool foc = (app->dlg_focus == 0);
        ipo_ui_draw_text(app->fb, app->scr_w, app->scr_h, dx + 22, ry + 10, "WIDTH (5..55):", 1,
                         foc ? COL_CYAN : COL_TEXT);
        draw_ui_button(app, dx + 190, ry + 2, 34, 24, "-5", COL_BTN_BG, COL_BORDER, COL_TEXT, DLG_W_M5);
        draw_ui_button(app, dx + 228, ry + 2, 34, 24, "-1", COL_BTN_BG, COL_BORDER, COL_TEXT, DLG_W_M1);

        if (foc && app->dlg_len > 0) {
            snprintf(val_str, sizeof(val_str), "%s_", app->dlg_buf);
        } else {
            snprintf(val_str, sizeof(val_str), "%d", app->edit_cfg.w);
        }
        draw_ui_button(app, dx + 266, ry + 2, 74, 24, val_str,
                       foc ? 0xFF102A42u : 0xFF0F1622u,
                       foc ? COL_CYAN : COL_BORDER, 0xFFFFFFFFu, DLG_BOX_W);

        draw_ui_button(app, dx + 344, ry + 2, 34, 24, "+1", COL_BTN_BG, COL_BORDER, COL_TEXT, DLG_W_P1);
        draw_ui_button(app, dx + 382, ry + 2, 34, 24, "+5", COL_BTN_BG, COL_BORDER, COL_TEXT, DLG_W_P5);
    }
    ry += row_h;

    /* Row 1: HEIGHT */
    {
        bool foc = (app->dlg_focus == 1);
        ipo_ui_draw_text(app->fb, app->scr_w, app->scr_h, dx + 22, ry + 10, "HEIGHT (5..37):", 1,
                         foc ? COL_CYAN : COL_TEXT);
        draw_ui_button(app, dx + 190, ry + 2, 34, 24, "-5", COL_BTN_BG, COL_BORDER, COL_TEXT, DLG_H_M5);
        draw_ui_button(app, dx + 228, ry + 2, 34, 24, "-1", COL_BTN_BG, COL_BORDER, COL_TEXT, DLG_H_M1);

        if (foc && app->dlg_len > 0) {
            snprintf(val_str, sizeof(val_str), "%s_", app->dlg_buf);
        } else {
            snprintf(val_str, sizeof(val_str), "%d", app->edit_cfg.h);
        }
        draw_ui_button(app, dx + 266, ry + 2, 74, 24, val_str,
                       foc ? 0xFF102A42u : 0xFF0F1622u,
                       foc ? COL_CYAN : COL_BORDER, 0xFFFFFFFFu, DLG_BOX_H);

        draw_ui_button(app, dx + 344, ry + 2, 34, 24, "+1", COL_BTN_BG, COL_BORDER, COL_TEXT, DLG_H_P1);
        draw_ui_button(app, dx + 382, ry + 2, 34, 24, "+5", COL_BTN_BG, COL_BORDER, COL_TEXT, DLG_H_P5);
    }
    ry += row_h;

    /* Row 2: ALGORITHM */
    {
        bool foc = (app->dlg_focus == 2);
        ipo_ui_draw_text(app->fb, app->scr_w, app->scr_h, dx + 22, ry + 10, "ALGORITHM:", 1,
                         foc ? COL_CYAN : COL_TEXT);
        draw_ui_button(app, dx + 190, ry + 2, 34, 24, "<", COL_BTN_BG, COL_BORDER, COL_TEXT, DLG_ALGO_PREV);
        draw_ui_button(app, dx + 228, ry + 2, 150, 24, g_algo_names[app->edit_cfg.algo],
                       foc ? 0xFF102A42u : 0xFF0F1622u,
                       foc ? COL_CYAN : COL_BORDER, COL_GOLD, DLG_ALGO_NEXT);
        draw_ui_button(app, dx + 382, ry + 2, 34, 24, ">", COL_BTN_BG, COL_BORDER, COL_TEXT, DLG_ALGO_NEXT);
    }
    ry += row_h;

    /* Row 3: EXTRA LOOPS % */
    {
        bool foc = (app->dlg_focus == 3);
        ipo_ui_draw_text(app->fb, app->scr_w, app->scr_h, dx + 22, ry + 10, "EXTRA LOOPS (0..40%):", 1,
                         foc ? COL_CYAN : COL_TEXT);
        draw_ui_button(app, dx + 190, ry + 2, 34, 24, "-10", COL_BTN_BG, COL_BORDER, COL_TEXT, DLG_LOOP_M10);
        draw_ui_button(app, dx + 228, ry + 2, 34, 24, "-5", COL_BTN_BG, COL_BORDER, COL_TEXT, DLG_LOOP_M5);

        if (foc && app->dlg_len > 0) {
            snprintf(val_str, sizeof(val_str), "%s%%_", app->dlg_buf);
        } else {
            snprintf(val_str, sizeof(val_str), "%d%%", app->edit_cfg.loop_pct);
        }
        draw_ui_button(app, dx + 266, ry + 2, 74, 24, val_str,
                       foc ? 0xFF102A42u : 0xFF0F1622u,
                       foc ? COL_CYAN : COL_BORDER, 0xFFFFFFFFu, DLG_BOX_L);

        draw_ui_button(app, dx + 344, ry + 2, 34, 24, "+5", COL_BTN_BG, COL_BORDER, COL_TEXT, DLG_LOOP_P5);
        draw_ui_button(app, dx + 382, ry + 2, 34, 24, "+10", COL_BTN_BG, COL_BORDER, COL_TEXT, DLG_LOOP_P10);
    }
    ry += row_h;

    /* Row 4: FOG OF WAR */
    {
        bool foc = (app->dlg_focus == 4);
        ipo_ui_draw_text(app->fb, app->scr_w, app->scr_h, dx + 22, ry + 10, "FOG OF WAR:", 1,
                         foc ? COL_CYAN : COL_TEXT);
        draw_ui_button(app, dx + 190, ry + 2, 226, 24,
                       app->edit_cfg.fog ? "ON (LANTERN RADIUS 3)" : "OFF (FULL VISIBILITY)",
                       app->edit_cfg.fog ? COL_BTN_ACT : COL_BTN_BG,
                       foc ? COL_CYAN : (app->edit_cfg.fog ? COL_BTN_ACT_BDR : COL_BORDER),
                       0xFFFFFFFFu, DLG_FOG_TOGGLE);
    }
    ry += row_h;

    /* Row 5: EXIT PLACEMENT MODE */
    {
        bool foc = (app->dlg_focus == 5);
        ipo_ui_draw_text(app->fb, app->scr_w, app->scr_h, dx + 22, ry + 10, "EXIT PLACEMENT:", 1,
                         foc ? COL_CYAN : COL_TEXT);
        draw_ui_button(app, dx + 190, ry + 2, 226, 24,
                       (app->edit_cfg.goal_mode == GOAL_FARTHEST) ? "MAX TRAP (DIAMETER)" : "CORNERS (0,0 -> END)",
                       (app->edit_cfg.goal_mode == GOAL_FARTHEST) ? COL_BTN_ACT : COL_BTN_BG,
                       foc ? COL_CYAN : COL_BORDER,
                       0xFFFFFFFFu, DLG_GOAL_TOGGLE);
    }

    ipo_ui_draw_text_centered(app->fb, app->scr_w, app->scr_h, dx, dy + dh - 68, dw, 14,
                              "UP/DOWN: ROW  |  LEFT/RIGHT: ADJUST  |  0-9: TYPE  |  ENTER: GENERATE",
                              1, COL_MUTED);

    draw_ui_button(app, dx + 74,  dy + dh - 44, 160, 30, "GENERATE MAZE",
                   COL_BTN_GEN, COL_BTN_GEN_BR, 0xFFFFFFFFu, DLG_OK);
    draw_ui_button(app, dx + 250, dy + dh - 44, 156, 30, "CANCEL (ESC)",
                   COL_BTN_BG, COL_BORDER, COL_TEXT, DLG_CANCEL);
}

static void render_win_modal(MazeApp *app) {
    if (!app->won || app->custom_open) return;

    int dw = 450;
    int dh = 236;
    int dx = (app->scr_w - dw) / 2;
    int dy = (app->scr_h - dh) / 2;

    ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, dx + 6, dy + 6, dw, dh, 0xFF05070Cu);
    ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, dx, dy, dw, dh, 0xFF172330u);
    ipo_ui_draw_rect(app->fb, app->scr_w, app->scr_h, dx, dy, dw, dh, 2, COL_GOLD);

    ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, dx + 2, dy + 2, dw - 4, 34, 0xFF3E3012u);
    ipo_ui_draw_text_centered(app->fb, app->scr_w, app->scr_h, dx, dy + 2, dw, 34,
                              "MAZE CLEARED!", 2, COL_GOLD);

    char line1[80], line2[80], line3[80];
    int mm = app->elapsed_sec / 60;
    int ss = app->elapsed_sec % 60;
    snprintf(line1, sizeof(line1), "GRID: %dx%d   ALGO: %s   SEED: #%08X",
             app->cfg.w, app->cfg.h, g_algo_names[app->cfg.algo], app->seed);
    snprintf(line2, sizeof(line2), "STEPS: %d   (OPTIMAL PAR: %d)   TIME: %02d:%02d",
             app->steps, app->par_dist, mm, ss);
    snprintf(line3, sizeof(line3), "SAME-MAZE RESTARTS: %d   TOTAL CLEARS: %d",
             app->same_seed_restarts, app->clears);

    ipo_ui_draw_text_centered(app->fb, app->scr_w, app->scr_h, dx, dy + 54, dw, 16, line1, 1, COL_TEXT);
    ipo_ui_draw_text_centered(app->fb, app->scr_w, app->scr_h, dx, dy + 78, dw, 16, line2, 1, COL_EMERALD);
    ipo_ui_draw_text_centered(app->fb, app->scr_w, app->scr_h, dx, dy + 102, dw, 16, line3, 1, COL_MUTED);

    draw_ui_button(app, dx + 24,  dy + dh - 56, 134, 32, "[R] REPLAY SAME",
                   COL_BTN_WARN, COL_BTN_WARN_BR, 0xFFFFFFFFu, WIN_REPLAY);
    draw_ui_button(app, dx + 166, dy + dh - 56, 134, 32, "[G] NEW MAZE",
                   COL_BTN_GEN, COL_BTN_GEN_BR, 0xFFFFFFFFu, WIN_NEW_MAZE);
    draw_ui_button(app, dx + 308, dy + dh - 56, 118, 32, "[C] CUSTOM",
                   COL_BTN_BG, COL_BORDER, COL_TEXT, WIN_CUSTOMIZE);
}

static void draw_sw_cursor(MazeApp *app) {
    if (!app->mouse_active || !ipo_game_needs_sw_cursor(app->os)) return;
    static const uint16_t arrow[13] = {
        0x8000u, 0xC000u, 0xE000u, 0xF000u, 0xF800u, 0xFC00u,
        0xFE00u, 0xFF00u, 0xF800u, 0xD800u, 0x8C00u, 0x0C00u, 0x0600u
    };
    int mx = app->mouse_x;
    int my = app->mouse_y;
    for (int r = 0; r < 13; r++) {
        uint16_t row = arrow[r];
        for (int c = 0; c < 10; c++) {
            if (!(row & (0x8000u >> c))) continue;
            int px = mx + c;
            int py = my + r;
            if (px < 0 || py < 0 || px >= app->scr_w || py >= app->scr_h) continue;
            bool edge = (c == 0) || (r == 0) || (r == 12) ||
                        !(arrow[r] & (0x8000u >> (c + 1))) ||
                        !(arrow[r - 1] & (0x8000u >> c)) ||
                        !(arrow[r + 1] & (0x8000u >> c));
            app->fb[py * app->scr_w + px] = edge ? 0xFF0B0F17u : 0xFFFFFFFFu;
        }
    }
}

static void render_all(MazeApp *app) {
    app->btn_count = 0;
    ipo_ui_fill_rect(app->fb, app->scr_w, app->scr_h, 0, 0, app->scr_w, app->scr_h, COL_BG);

    render_toolbar_and_hud(app);
    render_maze_board(app);
    render_win_modal(app);
    render_custom_modal(app);
    draw_sw_cursor(app);

    ipo_game_present_xrgb32(app->os, app->fb);
}

static void open_custom_dialog(MazeApp *app) {
    app->edit_cfg = app->cfg;
    app->dlg_focus = 0;
    app->dlg_len = 0;
    app->dlg_buf[0] = '\0';
    app->custom_open = true;
}

static void commit_dlg_buf(MazeApp *app) {
    if (app->dlg_len <= 0) return;
    int v = atoi(app->dlg_buf);
    if (app->dlg_focus == 0) app->edit_cfg.w = clampi(v, MAZE_MIN_W, MAZE_MAX_W);
    else if (app->dlg_focus == 1) app->edit_cfg.h = clampi(v, MAZE_MIN_H, MAZE_MAX_H);
    else if (app->dlg_focus == 3) app->edit_cfg.loop_pct = clampi(v, 0, 40);
    app->dlg_len = 0;
    app->dlg_buf[0] = '\0';
}

static void apply_custom_dialog(MazeApp *app) {
    commit_dlg_buf(app);
    app->preset = PRESET_CUSTOM;
    app->cfg = app->edit_cfg;
    app->cfg.w = clampi(app->cfg.w, MAZE_MIN_W, MAZE_MAX_W);
    app->cfg.h = clampi(app->cfg.h, MAZE_MIN_H, MAZE_MAX_H);
    app->cfg.algo = clampi(app->cfg.algo, 0, ALGO_COUNT - 1);
    app->cfg.loop_pct = clampi(app->cfg.loop_pct, 0, 40);
    app->cfg.goal_mode = clampi(app->cfg.goal_mode, 0, 1);
    app->custom_open = false;
    regenerate_maze(app, true);
}

static void adjust_dlg_row(MazeApp *app, int delta) {
    commit_dlg_buf(app);
    if (app->dlg_focus == 0) {
        app->edit_cfg.w = clampi(app->edit_cfg.w + delta, MAZE_MIN_W, MAZE_MAX_W);
    } else if (app->dlg_focus == 1) {
        app->edit_cfg.h = clampi(app->edit_cfg.h + delta, MAZE_MIN_H, MAZE_MAX_H);
    } else if (app->dlg_focus == 2) {
        app->edit_cfg.algo = (app->edit_cfg.algo + delta + ALGO_COUNT) % ALGO_COUNT;
    } else if (app->dlg_focus == 3) {
        app->edit_cfg.loop_pct = clampi(app->edit_cfg.loop_pct + (delta * 5), 0, 40);
    } else if (app->dlg_focus == 4) {
        app->edit_cfg.fog = !app->edit_cfg.fog;
    } else if (app->dlg_focus == 5) {
        app->edit_cfg.goal_mode = (app->edit_cfg.goal_mode == GOAL_FARTHEST) ? GOAL_CORNERS : GOAL_FARTHEST;
    }
    play_sfx(app, 620, 14, 15, false);
}

static void handle_button_click(MazeApp *app, int id) {
    switch (id) {
        case BTN_SMALL:  apply_preset(app, PRESET_SMALL); break;
        case BTN_MED:    apply_preset(app, PRESET_MED); break;
        case BTN_LARGE:  apply_preset(app, PRESET_LARGE); break;
        case BTN_DARK:   apply_preset(app, PRESET_DARK); break;
        case BTN_CUSTOM:
        case WIN_CUSTOMIZE:
            open_custom_dialog(app);
            break;

        case BTN_RESTART:
        case WIN_REPLAY:
            app->custom_open = false;
            restart_same_maze(app, true);
            break;

        case BTN_REGEN:
        case WIN_NEW_MAZE:
            app->custom_open = false;
            regenerate_maze(app, true);
            break;

        case BTN_FOG:
            app->cfg.fog = !app->cfg.fog;
            update_visibility(app);
            play_sfx(app, app->cfg.fog ? 360 : 540, 28, 22, true);
            break;

        case BTN_HINT:
            app->show_hint = !app->show_hint;
            if (app->show_hint) {
                run_bfs(app, app->px, app->py, app->goal_x, app->goal_y, true);
                play_sfx(app, 700, 30, 20, true);
            } else {
                memset(app->hint_mark, 0, (size_t)(app->cfg.w * app->cfg.h));
                play_sfx(app, 420, 24, 18, true);
            }
            break;

        case BTN_SFX:
            app->sound_on = !app->sound_on;
            if (app->sound_on) play_sfx(app, 600, 30, 22, true);
            break;

        case BTN_EXIT:
            ipo_game_request_quit(app->os);
            break;

        /* Custom dialog controls */
        case DLG_W_M5:  commit_dlg_buf(app); app->dlg_focus = 0; app->edit_cfg.w = clampi(app->edit_cfg.w - 5, MAZE_MIN_W, MAZE_MAX_W); break;
        case DLG_W_M1:  commit_dlg_buf(app); app->dlg_focus = 0; app->edit_cfg.w = clampi(app->edit_cfg.w - 1, MAZE_MIN_W, MAZE_MAX_W); break;
        case DLG_W_P1:  commit_dlg_buf(app); app->dlg_focus = 0; app->edit_cfg.w = clampi(app->edit_cfg.w + 1, MAZE_MIN_W, MAZE_MAX_W); break;
        case DLG_W_P5:  commit_dlg_buf(app); app->dlg_focus = 0; app->edit_cfg.w = clampi(app->edit_cfg.w + 5, MAZE_MIN_W, MAZE_MAX_W); break;
        case DLG_BOX_W: commit_dlg_buf(app); app->dlg_focus = 0; break;

        case DLG_H_M5:  commit_dlg_buf(app); app->dlg_focus = 1; app->edit_cfg.h = clampi(app->edit_cfg.h - 5, MAZE_MIN_H, MAZE_MAX_H); break;
        case DLG_H_M1:  commit_dlg_buf(app); app->dlg_focus = 1; app->edit_cfg.h = clampi(app->edit_cfg.h - 1, MAZE_MIN_H, MAZE_MAX_H); break;
        case DLG_H_P1:  commit_dlg_buf(app); app->dlg_focus = 1; app->edit_cfg.h = clampi(app->edit_cfg.h + 1, MAZE_MIN_H, MAZE_MAX_H); break;
        case DLG_H_P5:  commit_dlg_buf(app); app->dlg_focus = 1; app->edit_cfg.h = clampi(app->edit_cfg.h + 5, MAZE_MIN_H, MAZE_MAX_H); break;
        case DLG_BOX_H: commit_dlg_buf(app); app->dlg_focus = 1; break;

        case DLG_ALGO_PREV:
            commit_dlg_buf(app);
            app->dlg_focus = 2;
            app->edit_cfg.algo = (app->edit_cfg.algo + ALGO_COUNT - 1) % ALGO_COUNT;
            break;
        case DLG_ALGO_NEXT:
            commit_dlg_buf(app);
            app->dlg_focus = 2;
            app->edit_cfg.algo = (app->edit_cfg.algo + 1) % ALGO_COUNT;
            break;

        case DLG_LOOP_M10: commit_dlg_buf(app); app->dlg_focus = 3; app->edit_cfg.loop_pct = clampi(app->edit_cfg.loop_pct - 10, 0, 40); break;
        case DLG_LOOP_M5:  commit_dlg_buf(app); app->dlg_focus = 3; app->edit_cfg.loop_pct = clampi(app->edit_cfg.loop_pct - 5,  0, 40); break;
        case DLG_LOOP_P5:  commit_dlg_buf(app); app->dlg_focus = 3; app->edit_cfg.loop_pct = clampi(app->edit_cfg.loop_pct + 5,  0, 40); break;
        case DLG_LOOP_P10: commit_dlg_buf(app); app->dlg_focus = 3; app->edit_cfg.loop_pct = clampi(app->edit_cfg.loop_pct + 10, 0, 40); break;
        case DLG_BOX_L:    commit_dlg_buf(app); app->dlg_focus = 3; break;

        case DLG_FOG_TOGGLE:
            commit_dlg_buf(app);
            app->dlg_focus = 4;
            app->edit_cfg.fog = !app->edit_cfg.fog;
            break;

        case DLG_GOAL_TOGGLE:
            commit_dlg_buf(app);
            app->dlg_focus = 5;
            app->edit_cfg.goal_mode = (app->edit_cfg.goal_mode == GOAL_FARTHEST) ? GOAL_CORNERS : GOAL_FARTHEST;
            break;

        case DLG_OK:
            apply_custom_dialog(app);
            break;

        case DLG_CANCEL:
            app->custom_open = false;
            break;

        default:
            break;
    }
}

static int dir_from_key(uint8_t sc, bool e0) {
    if (e0) {
        if (sc == 0x48u) return DIR_N;
        if (sc == 0x4Du) return DIR_E;
        if (sc == 0x50u) return DIR_S;
        if (sc == 0x4Bu) return DIR_W;
    } else {
        if (sc == 0x11u) return DIR_N; /* W */
        if (sc == 0x20u) return DIR_E; /* D */
        if (sc == 0x1Fu) return DIR_S; /* S */
        if (sc == 0x1Eu) return DIR_W; /* A */
    }
    return -1;
}

static void handle_mouse_board_click(MazeApp *app, int mx, int my) {
    if (app->won || app->custom_open) return;
    int mw = app->cfg.w * app->cell_px + app->wall_px;
    int mh = app->cfg.h * app->cell_px + app->wall_px;
    if (mx < app->ox || my < app->oy || mx >= app->ox + mw || my >= app->oy + mh) return;

    int tx = (mx - app->ox) / app->cell_px;
    int ty = (my - app->oy) / app->cell_px;
    tx = clampi(tx, 0, app->cfg.w - 1);
    ty = clampi(ty, 0, app->cfg.h - 1);

    /* Walk straight along open corridor in the clicked row or column (capped so player enjoys steps) */
    int dir = -1;
    int dist = 0;
    if (tx == app->px && ty != app->py) {
        dir = (ty < app->py) ? DIR_N : DIR_S;
        dist = (ty < app->py) ? (app->py - ty) : (ty - app->py);
    } else if (ty == app->py && tx != app->px) {
        dir = (tx < app->px) ? DIR_W : DIR_E;
        dist = (tx < app->px) ? (app->px - tx) : (tx - app->px);
    }
    if (dir >= 0) {
        for (int i = 0; i < dist; i++) {
            if (!try_step(app, dir)) break;
        }
    }
}

static void handle_dlg_key(MazeApp *app, const ipo_game_event_t *ev) {
    if (!ev->e0 && ev->scancode == 0x01u) { /* ESC */
        app->custom_open = false;
        return;
    }
    if (!ev->e0 && ev->scancode == 0x1Cu) { /* ENTER */
        apply_custom_dialog(app);
        return;
    }
    if (!ev->e0 && ev->scancode == 0x0Fu) { /* TAB */
        commit_dlg_buf(app);
        app->dlg_focus = (app->dlg_focus + 1) % 6;
        return;
    }
    if (ev->e0 && ev->scancode == 0x48u) { /* UP */
        commit_dlg_buf(app);
        app->dlg_focus = (app->dlg_focus + 5) % 6;
        return;
    }
    if (ev->e0 && ev->scancode == 0x50u) { /* DOWN */
        commit_dlg_buf(app);
        app->dlg_focus = (app->dlg_focus + 1) % 6;
        return;
    }
    if (ev->e0 && ev->scancode == 0x4Bu) { /* LEFT */
        adjust_dlg_row(app, -1);
        return;
    }
    if (ev->e0 && ev->scancode == 0x4Du) { /* RIGHT */
        adjust_dlg_row(app, +1);
        return;
    }
    if (!ev->e0 && ev->scancode == 0x0Eu) { /* BACKSPACE */
        if (app->dlg_len > 0) {
            app->dlg_len--;
            app->dlg_buf[app->dlg_len] = '\0';
        }
        return;
    }
    if (!ev->e0 && ev->ascii >= '0' && ev->ascii <= '9') {
        if (app->dlg_focus == 0 || app->dlg_focus == 1 || app->dlg_focus == 3) {
            if (app->dlg_len < 3) {
                app->dlg_buf[app->dlg_len++] = ev->ascii;
                app->dlg_buf[app->dlg_len] = '\0';
            }
        }
    }
}

static void handle_key_down(MazeApp *app, const ipo_game_event_t *ev) {
    if (app->custom_open) {
        handle_dlg_key(app, ev);
        return;
    }

    if (!ev->e0) {
        switch (ev->scancode) {
            case 0x01u: /* ESC */
                ipo_game_request_quit(app->os);
                return;
            case 0x02u: apply_preset(app, PRESET_SMALL); return; /* 1 */
            case 0x03u: apply_preset(app, PRESET_MED);   return; /* 2 */
            case 0x04u: apply_preset(app, PRESET_LARGE); return; /* 3 */
            case 0x05u: apply_preset(app, PRESET_DARK);  return; /* 4 */
            case 0x06u: /* 5 */
            case 0x2Eu: /* C */
                open_custom_dialog(app);
                return;
            case 0x13u: /* R - Restart same maze from beginning */
                restart_same_maze(app, true);
                return;
            case 0x22u: /* G - Regenerate new random maze */
            case 0x31u: /* N */
                regenerate_maze(app, true);
                return;
            case 0x21u: /* F - Fog toggle */
                handle_button_click(app, BTN_FOG);
                return;
            case 0x23u: /* H - Hint toggle */
                handle_button_click(app, BTN_HINT);
                return;
            case 0x32u: /* M - Mute toggle */
                handle_button_click(app, BTN_SFX);
                return;
            case 0x1Cu: /* Enter on win modal = new maze */
                if (app->won) {
                    regenerate_maze(app, true);
                }
                return;
            default:
                break;
        }
    }

    int d = dir_from_key(ev->scancode, ev->e0);
    if (d >= 0) {
        app->held_dir[d] = true;
        try_step(app, d);
        app->next_move_ms = ipo_game_millis() + 190u;
    }
}

static void handle_key_up(MazeApp *app, const ipo_game_event_t *ev) {
    int d = dir_from_key(ev->scancode, ev->e0);
    if (d >= 0) {
        app->held_dir[d] = false;
    }
}

int main(void) {
    MazeApp *app = (MazeApp *)calloc(1, sizeof(MazeApp));
    if (!app) return 1;

    app->os = ipo_game_init("Maze", 800, 600, true, true);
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

    app->sound_on = true;
    app->show_hint = false;
    apply_preset(app, PRESET_SMALL);

    uint32_t last_frame_ms = ipo_game_millis();
    bool dirty = true;

    while (!ipo_game_should_quit(app->os)) {
        ipo_game_event_t evs[32];
        int n = ipo_game_poll_events(app->os, evs, 32);
        for (int i = 0; i < n; i++) {
            const ipo_game_event_t *ev = &evs[i];
            if (ev->type == IPO_GEV_QUIT) {
                ipo_game_request_quit(app->os);
            } else if (ev->type == IPO_GEV_KEY_DOWN) {
                handle_key_down(app, ev);
                dirty = true;
            } else if (ev->type == IPO_GEV_KEY_UP) {
                handle_key_up(app, ev);
            } else if (ev->type == IPO_GEV_MOUSE_MOVE) {
                app->mouse_x = ev->x;
                app->mouse_y = ev->y;
                app->mouse_active = true;
                dirty = true;
            } else if (ev->type == IPO_GEV_MOUSE_DOWN && ev->button == IPO_MBTN_LEFT) {
                app->mouse_x = ev->x;
                app->mouse_y = ev->y;
                app->mouse_active = true;
                int hit = 0;
                for (int b = app->btn_count - 1; b >= 0; b--) {
                    const UiBtn *btn = &app->btns[b];
                    if (ipo_ui_pt_in_rect(ev->x, ev->y, btn->x, btn->y, btn->w, btn->h)) {
                        hit = btn->id;
                        break;
                    }
                }
                if (hit != 0) {
                    handle_button_click(app, hit);
                } else {
                    handle_mouse_board_click(app, ev->x, ev->y);
                }
                dirty = true;
            }
        }

        /* Held-key continuous walking */
        uint32_t now = ipo_game_millis();
        if (!app->custom_open && !app->won && now >= app->next_move_ms) {
            for (int d = 0; d < 4; d++) {
                if (app->held_dir[d]) {
                    try_step(app, d);
                    app->next_move_ms = now + 95u;
                    dirty = true;
                    break;
                }
            }
        }

        if (app->timer_running) {
            int sec = (int)((now - app->start_ms) / 1000u);
            if (sec != app->elapsed_sec) {
                app->elapsed_sec = sec;
                dirty = true;
            }
        }

        if (dirty || (now - last_frame_ms) >= 120u) {
            render_all(app);
            last_frame_ms = now;
            dirty = false;
        }

        ipo_game_audio_pump(app->os);
        ipo_game_yield();
    }

    ipo_game_shutdown(app->os);
    free(app->fb);
    free(app);
    return 0;
}
