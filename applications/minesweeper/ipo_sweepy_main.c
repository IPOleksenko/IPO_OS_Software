#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common/ipo_game_os.h"
#include "common/ipo_pixel_ui.h"
#include "images.h"

#define FIELD_MIN_W 5
#define FIELD_MAX_W 42
#define FIELD_MIN_H 5
#define FIELD_MAX_H 26
#define MAX_CELLS   (FIELD_MAX_W * FIELD_MAX_H)

enum {
    TILE_EMPTY = 0,
    /* 1..8 are neighbor counts */
    TILE_UNCLICKED = 9,
    TILE_FLAG = 10,
    TILE_MAYBE = 11,
    TILE_MAYBEPRESS = 12,
    TILE_MINE = 13,
    TILE_REDMINE = 14,
    TILE_WRONG = 15
};

enum {
    FACE_SMILE = 0,
    FACE_CLICK,
    FACE_OPEN,
    FACE_DEAD,
    FACE_WIN
};

enum {
    PRESET_BEG = 0,
    PRESET_INT,
    PRESET_EXP,
    PRESET_CUSTOM
};

typedef struct {
    int x, y, w, h;
    int id;
} BtnRect;

enum {
    BTN_BEG = 1,
    BTN_INT,
    BTN_EXP,
    BTN_CUSTOM,
    BTN_MAYBE,
    BTN_SFX,
    BTN_EXIT,
    BTN_FACE
};

enum {
    DLG_W_M5 = 100, DLG_W_M1, DLG_W_P1, DLG_W_P5,
    DLG_H_M5, DLG_H_M1, DLG_H_P1, DLG_H_P5,
    DLG_N_M10, DLG_N_M1, DLG_N_P1, DLG_N_P10,
    DLG_DEN_12, DLG_DEN_16, DLG_DEN_22,
    DLG_BOX_W, DLG_BOX_H, DLG_BOX_M,
    DLG_OK, DLG_CANCEL
};

typedef struct {
    ipo_game_ctx_t *os;
    int scr_w, scr_h;
    uint32_t *fb;

    int preset;
    int width;
    int height;
    int total_mines;
    int mines_left;

    uint8_t field[MAX_CELLS];
    uint8_t tiles[MAX_CELLS];

    bool started;
    bool dead;
    bool win;
    bool maybe_enabled;
    bool sound_on;

    uint32_t start_ms;
    int elapsed_sec;

    int face_state;
    bool face_pressed;

    /* Input & interaction state */
    int mouse_x, mouse_y;
    bool left_down;
    bool right_down;
    bool middle_down;
    bool shift_down;
    bool multiselect;
    int sel_x, sel_y;

    /* Keyboard navigation cursor (-1 if inactive) */
    int kb_x, kb_y;
    bool kb_active;

    /* Custom modal dialog state */
    bool custom_open;
    int dlg_w, dlg_h, dlg_mines;
    int dlg_focus; /* 0=width, 1=height, 2=mines */
    bool dlg_typing_fresh;

    /* Cached layout geometry of current board */
    int board_x, board_y, board_w, board_h;
    int field_x, field_y, tile_px;
    int face_x, face_y, face_sz;

    uint32_t rng;
} MineApp;

static uint32_t next_rng(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x ? x : 0xA341316Cu;
    return *s;
}

static void sfx(MineApp *a, int freq, int ms, int vol) {
    if (a->sound_on) ipo_game_audio_tone(a->os, freq, ms, vol);
}

static const Image *face_images[5] = {
    &face_smile, &face_click, &face_open, &face_dead, &face_win
};

static const Image *tile_images[16] = {
    &tile_empty, &tile_1, &tile_2, &tile_3, &tile_4, &tile_5, &tile_6, &tile_7,
    &tile_8, &tile_unclicked, &tile_flag, &tile_maybe, &tile_maybepress,
    &tile_mine, &tile_redmine, &tile_wrong
};

static const Image *timer_images[11] = {
    &timer_0, &timer_1, &timer_2, &timer_3, &timer_4, &timer_5,
    &timer_6, &timer_7, &timer_8, &timer_9, &timer_minus
};

static void blit_rgb_sprite_scaled(uint32_t *fb, int fw, int fh,
                                   int dx, int dy, int dw, int dh, const Image *img) {
    if (!fb || !img || !img->pixels || dw <= 0 || dh <= 0) return;
    int sw = (int)img->width;
    int sh = (int)img->height;
    const uint8_t *px = img->pixels;
    for (int ry = 0; ry < dh; ry++) {
        int py = dy + ry;
        if (py < 0 || py >= fh) continue;
        int sy = (ry * sh) / dh;
        uint32_t *drow = fb + py * fw;
        const uint8_t *srow = px + sy * sw * 3;
        for (int rx = 0; rx < dw; rx++) {
            int pxx = dx + rx;
            if (pxx < 0 || pxx >= fw) continue;
            int sx = (rx * sw) / dw;
            const uint8_t *p = srow + sx * 3;
            drow[pxx] = 0xFF000000u | ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | (uint32_t)p[2];
        }
    }
}

static int clamp_int(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void compute_layout(MineApp *a) {
    int top_bar = 44;
    int bot_bar = 26;
    int avail_w = a->scr_w - 40;
    int avail_h = a->scr_h - top_bar - bot_bar - 84; /* space for LCD header + borders */

    static const int tile_sizes[] = { 32, 28, 24, 20, 18, 16, 14, 12 };
    int tp = 12;
    for (int i = 0; i < (int)(sizeof(tile_sizes) / sizeof(tile_sizes[0])); i++) {
        int cand = tile_sizes[i];
        if (a->width * cand <= avail_w && a->height * cand <= avail_h) {
            tp = cand;
            break;
        }
    }
    a->tile_px = tp;

    int fw_px = a->width * tp;
    int fh_px = a->height * tp;
    int min_panel_w = 240;
    int inner_w = (fw_px > min_panel_w) ? fw_px : min_panel_w;
    int pad_x = 14;
    int pad_top = 12;
    int lcd_h = 42;
    int gap = 10;
    int pad_bot = 14;

    a->board_w = inner_w + pad_x * 2;
    a->board_h = pad_top + lcd_h + gap + fh_px + pad_bot;
    a->board_x = (a->scr_w - a->board_w) / 2;
    a->board_y = top_bar + ((a->scr_h - top_bar - bot_bar) - a->board_h) / 2;

    a->field_x = a->board_x + (a->board_w - fw_px) / 2;
    a->field_y = a->board_y + pad_top + lcd_h + gap;

    a->face_sz = 30;
    a->face_x = a->board_x + (a->board_w - a->face_sz) / 2;
    a->face_y = a->board_y + pad_top + (lcd_h - a->face_sz) / 2;
}

static void reset_game(MineApp *a, int new_w, int new_h, int new_mines, int preset_id) {
    a->width = clamp_int(new_w, FIELD_MIN_W, FIELD_MAX_W);
    a->height = clamp_int(new_h, FIELD_MIN_H, FIELD_MAX_H);
    int max_m = a->width * a->height - 1;
    if (max_m < 1) max_m = 1;
    a->total_mines = clamp_int(new_mines, 1, max_m);
    a->mines_left = a->total_mines;
    a->preset = preset_id;

    memset(a->field, 0, sizeof(a->field));
    for (int i = 0; i < a->width * a->height; i++) {
        a->tiles[i] = TILE_UNCLICKED;
    }

    a->started = false;
    a->dead = false;
    a->win = false;
    a->elapsed_sec = 0;
    a->face_state = FACE_SMILE;
    a->face_pressed = false;
    a->multiselect = false;
    a->sel_x = -1;
    a->sel_y = -1;
    a->kb_x = a->width / 2;
    a->kb_y = a->height / 2;
    a->kb_active = false;

    compute_layout(a);
    sfx(a, 580, 50, 40);
}

static void place_mines(MineApp *a, int first_x, int first_y) {
    int total_cells = a->width * a->height;
    int safe_radius = (total_cells - a->total_mines >= 9) ? 1 : 0;

    int candidates[MAX_CELLS];
    int nc = 0;
    for (int y = 0; y < a->height; y++) {
        for (int x = 0; x < a->width; x++) {
            int dx = x - first_x;
            int dy = y - first_y;
            if (dx < 0) dx = -dx;
            if (dy < 0) dy = -dy;
            if (safe_radius > 0 && dx <= 1 && dy <= 1) continue;
            if (safe_radius == 0 && x == first_x && y == first_y) continue;
            candidates[nc++] = y * a->width + x;
        }
    }

    /* Fisher-Yates shuffle guarantees exact uniform mine placement without spin */
    for (int i = nc - 1; i > 0; i--) {
        int j = (int)(next_rng(&a->rng) % (uint32_t)(i + 1));
        int tmp = candidates[i];
        candidates[i] = candidates[j];
        candidates[j] = tmp;
    }

    int to_place = (a->total_mines < nc) ? a->total_mines : nc;
    for (int i = 0; i < to_place; i++) {
        a->field[candidates[i]] = TILE_MINE;
    }

    for (int y = 0; y < a->height; y++) {
        for (int x = 0; x < a->width; x++) {
            int idx = y * a->width + x;
            if (a->field[idx] == TILE_MINE) continue;
            int cnt = 0;
            for (int dy = -1; dy <= 1; dy++) {
                for (int dx = -1; dx <= 1; dx++) {
                    if (dx == 0 && dy == 0) continue;
                    int nx = x + dx, ny = y + dy;
                    if (nx >= 0 && nx < a->width && ny >= 0 && ny < a->height) {
                        if (a->field[ny * a->width + nx] == TILE_MINE) cnt++;
                    }
                }
            }
            a->field[idx] = (uint8_t)cnt;
        }
    }

    a->started = true;
    a->start_ms = ipo_game_millis();
    a->elapsed_sec = 1;
}

static void flood_reveal(MineApp *a, int sx, int sy) {
    int qx[MAX_CELLS], qy[MAX_CELLS];
    int qh = 0, qt = 0;
    qx[qt] = sx;
    qy[qt] = sy;
    qt++;

    while (qh < qt) {
        int x = qx[qh], y = qy[qh];
        qh++;
        int idx = y * a->width + x;
        if (a->tiles[idx] == TILE_FLAG) continue;
        if (a->tiles[idx] <= 8) continue;

        a->tiles[idx] = a->field[idx];
        if (a->field[idx] != TILE_EMPTY) continue;

        for (int dy = -1; dy <= 1; dy++) {
            for (int dx = -1; dx <= 1; dx++) {
                if (dx == 0 && dy == 0) continue;
                int nx = x + dx, ny = y + dy;
                if (nx >= 0 && nx < a->width && ny >= 0 && ny < a->height) {
                    int nidx = ny * a->width + nx;
                    if (a->field[nidx] < 9 &&
                        (a->tiles[nidx] == TILE_UNCLICKED || a->tiles[nidx] == TILE_MAYBE)) {
                        qx[qt] = nx;
                        qy[qt] = ny;
                        qt++;
                    }
                }
            }
        }
    }
}

static void trigger_game_over(MineApp *a) {
    a->dead = true;
    a->face_state = FACE_DEAD;
    for (int i = 0; i < a->width * a->height; i++) {
        if (a->tiles[i] == TILE_FLAG && a->field[i] != TILE_MINE) {
            a->tiles[i] = TILE_WRONG;
        } else if (a->field[i] == TILE_MINE && a->tiles[i] == TILE_UNCLICKED) {
            a->tiles[i] = TILE_MINE;
        }
    }
    sfx(a, 110, 260, 70);
}

static void check_win(MineApp *a) {
    int total = a->width * a->height;
    int uncovered = 0;
    for (int i = 0; i < total; i++) {
        if (a->tiles[i] <= 8) uncovered++;
    }
    if (uncovered == total - a->total_mines) {
        a->win = true;
        a->face_state = FACE_WIN;
        a->mines_left = 0;
        for (int i = 0; i < total; i++) {
            if (a->field[i] == TILE_MINE) a->tiles[i] = TILE_FLAG;
        }
        sfx(a, 880, 120, 60);
    }
}

static void toggle_flag(MineApp *a, int tx, int ty) {
    if (a->dead || a->win || tx < 0 || ty < 0 || tx >= a->width || ty >= a->height) return;
    int idx = ty * a->width + tx;
    if (a->tiles[idx] == TILE_UNCLICKED) {
        a->tiles[idx] = TILE_FLAG;
        a->mines_left--;
        sfx(a, 520, 28, 40);
    } else if (a->tiles[idx] == TILE_FLAG) {
        a->tiles[idx] = a->maybe_enabled ? TILE_MAYBE : TILE_UNCLICKED;
        a->mines_left++;
        sfx(a, 420, 28, 35);
    } else if (a->tiles[idx] == TILE_MAYBE) {
        a->tiles[idx] = TILE_UNCLICKED;
        sfx(a, 360, 25, 30);
    }
}

static void reveal_at(MineApp *a, int tx, int ty, bool chord) {
    if (a->dead || a->win || tx < 0 || ty < 0 || tx >= a->width || ty >= a->height) return;
    if (!a->started) {
        place_mines(a, tx, ty);
        chord = false;
    }

    int idx = ty * a->width + tx;
    if (chord) {
        if (a->tiles[idx] == 0 || a->tiles[idx] > 8) return;
        int flags = 0;
        for (int dy = -1; dy <= 1; dy++) {
            for (int dx = -1; dx <= 1; dx++) {
                if (dx == 0 && dy == 0) continue;
                int nx = tx + dx, ny = ty + dy;
                if (nx >= 0 && nx < a->width && ny >= 0 && ny < a->height) {
                    if (a->tiles[ny * a->width + nx] == TILE_FLAG) flags++;
                }
            }
        }
        if (flags != a->tiles[idx]) return;

        bool hit_mine = false;
        for (int dy = -1; dy <= 1; dy++) {
            for (int dx = -1; dx <= 1; dx++) {
                if (dx == 0 && dy == 0) continue;
                int nx = tx + dx, ny = ty + dy;
                if (nx >= 0 && nx < a->width && ny >= 0 && ny < a->height) {
                    int nidx = ny * a->width + nx;
                    if (a->tiles[nidx] != TILE_UNCLICKED && a->tiles[nidx] != TILE_MAYBE) continue;
                    if (a->field[nidx] == TILE_MINE) {
                        a->tiles[nidx] = TILE_REDMINE;
                        hit_mine = true;
                    } else if (a->field[nidx] == TILE_EMPTY) {
                        flood_reveal(a, nx, ny);
                    } else {
                        a->tiles[nidx] = a->field[nidx];
                    }
                }
            }
        }
        if (hit_mine) trigger_game_over(a);
        else { sfx(a, 660, 30, 35); check_win(a); }
        return;
    }

    if (a->tiles[idx] != TILE_UNCLICKED && a->tiles[idx] != TILE_MAYBE) return;
    if (a->field[idx] == TILE_MINE) {
        a->tiles[idx] = TILE_REDMINE;
        trigger_game_over(a);
    } else {
        if (a->field[idx] == TILE_EMPTY) flood_reveal(a, tx, ty);
        else a->tiles[idx] = a->field[idx];
        sfx(a, 660, 30, 35);
        check_win(a);
    }
}

/* =========================================================================
 * Top Bar & Custom Dialog Geometry + Event Handling
 * ========================================================================= */
static int compute_toolbar(const MineApp *a, BtnRect *btns, int max_btns) {
    int hud_h = 44;
    int y = 8, bh = hud_h - 16, x = 10, n = 0;
    if (n < max_btns) { btns[n++] = (BtnRect){x, y, 108, bh, BTN_BEG};    x += 114; }
    if (n < max_btns) { btns[n++] = (BtnRect){x, y, 114, bh, BTN_INT};    x += 120; }
    if (n < max_btns) { btns[n++] = (BtnRect){x, y, 112, bh, BTN_EXP};    x += 118; }
    if (n < max_btns) { btns[n++] = (BtnRect){x, y, 108, bh, BTN_CUSTOM}; x += 114; }
    if (n < max_btns) { btns[n++] = (BtnRect){x, y, 78, bh, BTN_MAYBE};   x += 84; }
    if (n < max_btns) { btns[n++] = (BtnRect){x, y, 74, bh, BTN_SFX};     x += 80; }
    if (n < max_btns) { btns[n++] = (BtnRect){a->scr_w - 84, y, 74, bh, BTN_EXIT}; }
    return n;
}

static void open_custom_dialog(MineApp *a) {
    a->custom_open = true;
    a->dlg_w = a->width;
    a->dlg_h = a->height;
    a->dlg_mines = a->total_mines;
    a->dlg_focus = 0;
    a->dlg_typing_fresh = true;
    a->left_down = a->right_down = a->middle_down = false;
}

static void clamp_dialog(MineApp *a) {
    a->dlg_w = clamp_int(a->dlg_w, FIELD_MIN_W, FIELD_MAX_W);
    a->dlg_h = clamp_int(a->dlg_h, FIELD_MIN_H, FIELD_MAX_H);
    int max_m = a->dlg_w * a->dlg_h - 1;
    if (max_m < 1) max_m = 1;
    a->dlg_mines = clamp_int(a->dlg_mines, 1, max_m);
}

static int compute_dialog_buttons(const MineApp *a, BtnRect *btns, int max_btns,
                                  int *out_dx, int *out_dy, int *out_dw, int *out_dh) {
    int dw = 420, dh = 316;
    int dx = (a->scr_w - dw) / 2;
    int dy = (a->scr_h - dh) / 2;
    if (out_dx) *out_dx = dx;
    if (out_dy) *out_dy = dy;
    if (out_dw) *out_dw = dw;
    if (out_dh) *out_dh = dh;

    int n = 0;
    int row_y0 = dy + 56;
    int row_step = 50;

    /* Row 0: Width (Cols) */
    btns[n++] = (BtnRect){dx + 168, row_y0,       34, 28, DLG_W_M5};
    btns[n++] = (BtnRect){dx + 206, row_y0,       30, 28, DLG_W_M1};
    btns[n++] = (BtnRect){dx + 240, row_y0,       62, 28, DLG_BOX_W};
    btns[n++] = (BtnRect){dx + 306, row_y0,       30, 28, DLG_W_P1};
    btns[n++] = (BtnRect){dx + 340, row_y0,       34, 28, DLG_W_P5};

    /* Row 1: Height (Rows) */
    int r1 = row_y0 + row_step;
    btns[n++] = (BtnRect){dx + 168, r1,           34, 28, DLG_H_M5};
    btns[n++] = (BtnRect){dx + 206, r1,           30, 28, DLG_H_M1};
    btns[n++] = (BtnRect){dx + 240, r1,           62, 28, DLG_BOX_H};
    btns[n++] = (BtnRect){dx + 306, r1,           30, 28, DLG_H_P1};
    btns[n++] = (BtnRect){dx + 340, r1,           34, 28, DLG_H_P5};

    /* Row 2: Mines */
    int r2 = row_y0 + row_step * 2;
    btns[n++] = (BtnRect){dx + 168, r2,           34, 28, DLG_N_M10};
    btns[n++] = (BtnRect){dx + 206, r2,           30, 28, DLG_N_M1};
    btns[n++] = (BtnRect){dx + 240, r2,           62, 28, DLG_BOX_M};
    btns[n++] = (BtnRect){dx + 306, r2,           30, 28, DLG_N_P1};
    btns[n++] = (BtnRect){dx + 340, r2,           34, 28, DLG_N_P10};

    /* Quick density helper buttons */
    int rd = r2 + 44;
    btns[n++] = (BtnRect){dx + 24,  rd, 114, 26, DLG_DEN_12};
    btns[n++] = (BtnRect){dx + 150, rd, 118, 26, DLG_DEN_16};
    btns[n++] = (BtnRect){dx + 280, rd, 116, 26, DLG_DEN_22};

    /* OK / Cancel */
    int rb = dy + dh - 44;
    if (n + 1 < max_btns) {
        btns[n++] = (BtnRect){dx + 84,  rb, 120, 30, DLG_OK};
        btns[n++] = (BtnRect){dx + 220, rb, 116, 30, DLG_CANCEL};
    }
    return n;
}

static void apply_toolbar_click(MineApp *a, int id) {
    switch (id) {
        case BTN_BEG:    a->custom_open = false; reset_game(a, 9, 9, 10, PRESET_BEG); break;
        case BTN_INT:    a->custom_open = false; reset_game(a, 16, 16, 40, PRESET_INT); break;
        case BTN_EXP:    a->custom_open = false; reset_game(a, 30, 16, 99, PRESET_EXP); break;
        case BTN_CUSTOM: open_custom_dialog(a); break;
        case BTN_MAYBE:  a->maybe_enabled = !a->maybe_enabled; break;
        case BTN_SFX:    a->sound_on = !a->sound_on; break;
        case BTN_EXIT:   ipo_game_request_quit(a->os); break;
        default: break;
    }
}

static void handle_dialog_click(MineApp *a, int id) {
    switch (id) {
        case DLG_W_M5: a->dlg_w -= 5; a->dlg_focus = 0; break;
        case DLG_W_M1: a->dlg_w -= 1; a->dlg_focus = 0; break;
        case DLG_W_P1: a->dlg_w += 1; a->dlg_focus = 0; break;
        case DLG_W_P5: a->dlg_w += 5; a->dlg_focus = 0; break;
        case DLG_H_M5: a->dlg_h -= 5; a->dlg_focus = 1; break;
        case DLG_H_M1: a->dlg_h -= 1; a->dlg_focus = 1; break;
        case DLG_H_P1: a->dlg_h += 1; a->dlg_focus = 1; break;
        case DLG_H_P5: a->dlg_h += 5; a->dlg_focus = 1; break;
        case DLG_N_M10: a->dlg_mines -= 10; a->dlg_focus = 2; break;
        case DLG_N_M1:  a->dlg_mines -= 1;  a->dlg_focus = 2; break;
        case DLG_N_P1:  a->dlg_mines += 1;  a->dlg_focus = 2; break;
        case DLG_N_P10: a->dlg_mines += 10; a->dlg_focus = 2; break;
        case DLG_DEN_12: a->dlg_mines = (a->dlg_w * a->dlg_h * 12) / 100; break;
        case DLG_DEN_16: a->dlg_mines = (a->dlg_w * a->dlg_h * 16) / 100; break;
        case DLG_DEN_22: a->dlg_mines = (a->dlg_w * a->dlg_h * 22) / 100; break;
        case DLG_BOX_W: a->dlg_focus = 0; a->dlg_typing_fresh = true; return;
        case DLG_BOX_H: a->dlg_focus = 1; a->dlg_typing_fresh = true; return;
        case DLG_BOX_M: a->dlg_focus = 2; a->dlg_typing_fresh = true; return;
        case DLG_OK:
            clamp_dialog(a);
            a->custom_open = false;
            reset_game(a, a->dlg_w, a->dlg_h, a->dlg_mines, PRESET_CUSTOM);
            return;
        case DLG_CANCEL:
            a->custom_open = false;
            return;
        default: break;
    }
    clamp_dialog(a);
    a->dlg_typing_fresh = false;
}

static void handle_dialog_key(MineApp *a, const ipo_game_event_t *e) {
    if (!e->e0 && e->scancode == 0x01u) { /* ESC */
        a->custom_open = false;
        return;
    }
    if (!e->e0 && e->scancode == 0x1Cu) { /* Enter -> apply */
        handle_dialog_click(a, DLG_OK);
        return;
    }
    if (!e->e0 && e->scancode == 0x0Fu) { /* Tab */
        a->dlg_focus = (a->dlg_focus + 1) % 3;
        a->dlg_typing_fresh = true;
        return;
    }
    if (e->e0 && e->scancode == 0x48u) { /* Up */
        a->dlg_focus = (a->dlg_focus + 2) % 3;
        a->dlg_typing_fresh = true;
        return;
    }
    if (e->e0 && e->scancode == 0x50u) { /* Down */
        a->dlg_focus = (a->dlg_focus + 1) % 3;
        a->dlg_typing_fresh = true;
        return;
    }
    if (e->e0 && (e->scancode == 0x4Bu || e->scancode == 0x4Du)) { /* Left/Right adjust */
        int delta = (e->scancode == 0x4Du) ? 1 : -1;
        if (a->dlg_focus == 0) a->dlg_w += delta;
        else if (a->dlg_focus == 1) a->dlg_h += delta;
        else a->dlg_mines += delta;
        clamp_dialog(a);
        a->dlg_typing_fresh = false;
        return;
    }
    if (!e->e0 && e->scancode == 0x0Eu) { /* Backspace */
        int *target = (a->dlg_focus == 0) ? &a->dlg_w : (a->dlg_focus == 1 ? &a->dlg_h : &a->dlg_mines);
        *target /= 10;
        a->dlg_typing_fresh = false;
        return;
    }
    if (e->ascii >= '0' && e->ascii <= '9') {
        int d = e->ascii - '0';
        int *target = (a->dlg_focus == 0) ? &a->dlg_w : (a->dlg_focus == 1 ? &a->dlg_h : &a->dlg_mines);
        if (a->dlg_typing_fresh) {
            *target = d;
            a->dlg_typing_fresh = false;
        } else {
            int nv = (*target) * 10 + d;
            if (nv <= 9999) *target = nv;
        }
        return;
    }
}

static bool point_to_tile(const MineApp *a, int mx, int my, int *otx, int *oty) {
    int fw = a->width * a->tile_px;
    int fh = a->height * a->tile_px;
    if (mx < a->field_x || mx >= a->field_x + fw || my < a->field_y || my >= a->field_y + fh) {
        return false;
    }
    *otx = (mx - a->field_x) / a->tile_px;
    *oty = (my - a->field_y) / a->tile_px;
    return true;
}

static void process_events(MineApp *a) {
    ipo_game_event_t evs[32];
    int n = ipo_game_poll_events(a->os, evs, 32);
    for (int i = 0; i < n; i++) {
        const ipo_game_event_t *e = &evs[i];
        if (e->type == IPO_GEV_QUIT) {
            ipo_game_request_quit(a->os);
            return;
        }

        if (e->type == IPO_GEV_KEY_DOWN || e->type == IPO_GEV_KEY_UP) {
            bool down = (e->type == IPO_GEV_KEY_DOWN);
            if (!e->e0 && (e->scancode == 0x2Au || e->scancode == 0x36u)) {
                a->shift_down = down;
                continue;
            }
            if (!down) continue;

            if (a->custom_open) {
                handle_dialog_key(a, e);
                continue;
            }

            if (!e->e0 && e->scancode == 0x01u) { /* ESC */
                ipo_game_request_quit(a->os);
                return;
            }
            if (!e->e0) {
                if (e->scancode == 0x02u || e->scancode == 0x30u) { apply_toolbar_click(a, BTN_BEG); continue; } /* 1 / B */
                if (e->scancode == 0x03u || e->scancode == 0x17u) { apply_toolbar_click(a, BTN_INT); continue; } /* 2 / I */
                if (e->scancode == 0x04u || e->scancode == 0x12u) { apply_toolbar_click(a, BTN_EXP); continue; } /* 3 / E */
                if (e->scancode == 0x05u || e->scancode == 0x2Eu) { apply_toolbar_click(a, BTN_CUSTOM); continue; } /* 4 / C */
                if (e->scancode == 0x13u) { reset_game(a, a->width, a->height, a->total_mines, a->preset); continue; } /* R */
                if (e->scancode == 0x32u) { a->sound_on = !a->sound_on; continue; } /* M */
                if (e->scancode == 0x35u && a->shift_down) { a->maybe_enabled = !a->maybe_enabled; continue; } /* ? */

                /* Keyboard Minesweeper navigation (WASD + Space/Enter + F) */
                if (e->scancode == 0x11u) { a->kb_active = true; if (a->kb_y > 0) a->kb_y--; continue; }
                if (e->scancode == 0x1Fu) { a->kb_active = true; if (a->kb_y + 1 < a->height) a->kb_y++; continue; }
                if (e->scancode == 0x1Eu) { a->kb_active = true; if (a->kb_x > 0) a->kb_x--; continue; }
                if (e->scancode == 0x20u) { a->kb_active = true; if (a->kb_x + 1 < a->width) a->kb_x++; continue; }
                if (e->scancode == 0x21u) { a->kb_active = true; toggle_flag(a, a->kb_x, a->kb_y); continue; } /* F */
                if (e->scancode == 0x39u || e->scancode == 0x1Cu) { /* Space/Enter */
                    a->kb_active = true;
                    int idx = a->kb_y * a->width + a->kb_x;
                    bool is_num = (a->tiles[idx] >= 1 && a->tiles[idx] <= 8);
                    reveal_at(a, a->kb_x, a->kb_y, is_num);
                    continue;
                }
            } else {
                a->kb_active = true;
                if (e->scancode == 0x48u && a->kb_y > 0) a->kb_y--;
                else if (e->scancode == 0x50u && a->kb_y + 1 < a->height) a->kb_y++;
                else if (e->scancode == 0x4Bu && a->kb_x > 0) a->kb_x--;
                else if (e->scancode == 0x4Du && a->kb_x + 1 < a->width) a->kb_x++;
            }
            continue;
        }

        if (e->type == IPO_GEV_MOUSE_MOVE) {
            a->mouse_x = e->x;
            a->mouse_y = e->y;
            if (!a->custom_open && (a->left_down || a->middle_down)) {
                if (a->face_pressed) {
                    bool on_face = ipo_ui_pt_in_rect(e->x, e->y, a->face_x, a->face_y, a->face_sz, a->face_sz);
                    a->face_state = on_face ? FACE_CLICK : (a->win ? FACE_WIN : (a->dead ? FACE_DEAD : FACE_SMILE));
                } else if (!a->dead && !a->win) {
                    int tx, ty;
                    if (point_to_tile(a, e->x, e->y, &tx, &ty)) {
                        a->sel_x = tx;
                        a->sel_y = ty;
                    } else {
                        a->sel_x = a->sel_y = -1;
                    }
                }
            }
        } else if (e->type == IPO_GEV_MOUSE_DOWN) {
            a->mouse_x = e->x;
            a->mouse_y = e->y;
            if (e->button == IPO_MBTN_LEFT) a->left_down = true;
            else if (e->button == IPO_MBTN_RIGHT) a->right_down = true;
            else if (e->button == IPO_MBTN_MIDDLE) a->middle_down = true;

            if (a->custom_open) {
                if (e->button == IPO_MBTN_LEFT) {
                    BtnRect dbtns[24];
                    int nd = compute_dialog_buttons(a, dbtns, 24, NULL, NULL, NULL, NULL);
                    for (int b = 0; b < nd; b++) {
                        if (ipo_ui_pt_in_rect(e->x, e->y, dbtns[b].x, dbtns[b].y, dbtns[b].w, dbtns[b].h)) {
                            handle_dialog_click(a, dbtns[b].id);
                            break;
                        }
                    }
                }
                continue;
            }

            if (e->button == IPO_MBTN_LEFT && e->y < 44) {
                BtnRect btns[10];
                int nb = compute_toolbar(a, btns, 10);
                for (int b = 0; b < nb; b++) {
                    if (ipo_ui_pt_in_rect(e->x, e->y, btns[b].x, btns[b].y, btns[b].w, btns[b].h)) {
                        apply_toolbar_click(a, btns[b].id);
                        break;
                    }
                }
                continue;
            }

            if ((a->shift_down && a->left_down) || (a->left_down && a->right_down) || a->middle_down) {
                a->multiselect = true;
            }

            if (e->button == IPO_MBTN_LEFT && !a->right_down &&
                ipo_ui_pt_in_rect(e->x, e->y, a->face_x, a->face_y, a->face_sz, a->face_sz)) {
                a->face_pressed = true;
                a->face_state = FACE_CLICK;
                continue;
            }

            int tx, ty;
            if (!a->dead && !a->win && point_to_tile(a, e->x, e->y, &tx, &ty)) {
                a->kb_active = false;
                if (a->right_down && !a->left_down && !a->middle_down) {
                    toggle_flag(a, tx, ty);
                } else {
                    a->face_state = FACE_OPEN;
                    a->sel_x = tx;
                    a->sel_y = ty;
                }
            }
        } else if (e->type == IPO_GEV_MOUSE_UP) {
            a->mouse_x = e->x;
            a->mouse_y = e->y;

            if (!a->custom_open) {
                bool right_only = (a->right_down && !a->left_down && !a->middle_down && e->button == IPO_MBTN_RIGHT);
                if (a->face_pressed && e->button == IPO_MBTN_LEFT &&
                    ipo_ui_pt_in_rect(e->x, e->y, a->face_x, a->face_y, a->face_sz, a->face_sz)) {
                    a->left_down = a->right_down = a->middle_down = false;
                    a->face_pressed = false;
                    reset_game(a, a->width, a->height, a->total_mines, a->preset);
                    continue;
                }

                int tx, ty;
                if (!right_only && !a->face_pressed && !a->dead && !a->win &&
                    point_to_tile(a, e->x, e->y, &tx, &ty)) {
                    reveal_at(a, tx, ty, a->multiselect);
                }

                a->face_pressed = false;
                a->sel_x = a->sel_y = -1;
                if (a->win) a->face_state = FACE_WIN;
                else if (a->dead) a->face_state = FACE_DEAD;
                else a->face_state = FACE_SMILE;
            }

            if (e->button == IPO_MBTN_LEFT) a->left_down = false;
            else if (e->button == IPO_MBTN_RIGHT) a->right_down = false;
            else if (e->button == IPO_MBTN_MIDDLE) a->middle_down = false;
            if (!a->left_down && !a->middle_down) a->multiselect = false;
        }
    }

    int mx, my;
    ipo_game_get_mouse(a->os, &mx, &my, NULL);
    a->mouse_x = mx;
    a->mouse_y = my;
}

static void draw_led_3(uint32_t *fb, int fw, int fh, int x, int y, int value) {
    if (value < -99) value = -99;
    if (value > 999) value = 999;
    int av = (value < 0) ? -value : value;
    int d[3];
    d[0] = (value < 0) ? 10 : ((av / 100) % 10);
    d[1] = (av / 10) % 10;
    d[2] = av % 10;
    ipo_ui_draw_bevel(fb, fw, fh, x - 2, y - 2, 16 * 3 + 4, 28 + 4, 1, 0xFF808080u, 0xFFFFFFFFu, 0xFF000000u);
    for (int i = 0; i < 3; i++) {
        blit_rgb_sprite_scaled(fb, fw, fh, x + i * 16, y, 16, 28, timer_images[d[i]]);
    }
}

static void render_frame(MineApp *a) {
    int fw = a->scr_w, fh = a->scr_h;
    uint32_t *fb = a->fb;

    /* Classic desktop teal backdrop + clean dark toolbar */
    ipo_ui_fill_rect(fb, fw, fh, 0, 0, fw, fh, 0xFF1F4E5Bu);

    int hud_h = 44;
    ipo_ui_fill_rect(fb, fw, fh, 0, 0, fw, hud_h, 0xFF2B313Au);
    ipo_ui_fill_rect(fb, fw, fh, 0, hud_h - 2, fw, 2, 0xFF1B2028u);

    BtnRect tbtns[10];
    int nb = compute_toolbar(a, tbtns, 10);
    for (int i = 0; i < nb; i++) {
        bool active = false;
        const char *lbl = "";
        switch (tbtns[i].id) {
            case BTN_BEG:    active = (a->preset == PRESET_BEG);    lbl = "[1] BEG 9x9"; break;
            case BTN_INT:    active = (a->preset == PRESET_INT);    lbl = "[2] INT 16x16"; break;
            case BTN_EXP:    active = (a->preset == PRESET_EXP);    lbl = "[3] EXP 30x16"; break;
            case BTN_CUSTOM: active = (a->preset == PRESET_CUSTOM || a->custom_open); lbl = "[4] CUSTOM..."; break;
            case BTN_MAYBE:  active = a->maybe_enabled;             lbl = a->maybe_enabled ? "[?] ON" : "[?] OFF"; break;
            case BTN_SFX:    active = a->sound_on;                  lbl = a->sound_on ? "[M] SFX" : "[M] MUTE"; break;
            case BTN_EXIT:   lbl = "[ESC] EXIT"; break;
        }
        bool hover = ipo_ui_pt_in_rect(a->mouse_x, a->mouse_y, tbtns[i].x, tbtns[i].y, tbtns[i].w, tbtns[i].h);
        uint32_t bg = (tbtns[i].id == BTN_EXIT) ? (hover ? 0xFFB91C1Cu : 0xFF7F1D1Du) :
                      active ? (hover ? 0xFF2563EBu : 0xFF1D4ED8u) :
                               (hover ? 0xFF475569u : 0xFF334155u);
        ipo_ui_fill_rect(fb, fw, fh, tbtns[i].x, tbtns[i].y, tbtns[i].w, tbtns[i].h, bg);
        ipo_ui_draw_rect(fb, fw, fh, tbtns[i].x, tbtns[i].y, tbtns[i].w, tbtns[i].h, 1,
                         active ? 0xFF93C5FDu : 0xFF64748Bu);
        ipo_ui_draw_text_centered(fb, fw, fh, tbtns[i].x, tbtns[i].y, tbtns[i].w, tbtns[i].h,
                                  lbl, 1, 0xFFF8FAFCu);
    }

    /* Classic Windows 95 Silver Beveled Minesweeper Frame */
    ipo_ui_draw_bevel(fb, fw, fh, a->board_x, a->board_y, a->board_w, a->board_h, 3,
                      0xFFFFFFFFu, 0xFF808080u, 0xFFC0C0C0u);

    /* Top LCD Counter Header Panel */
    int hdr_x = a->board_x + 11;
    int hdr_y = a->board_y + 10;
    int hdr_w = a->board_w - 22;
    int hdr_h = 44;
    ipo_ui_draw_bevel(fb, fw, fh, hdr_x, hdr_y, hdr_w, hdr_h, 2,
                      0xFF808080u, 0xFFFFFFFFu, 0xFFC0C0C0u);

    draw_led_3(fb, fw, fh, hdr_x + 8, hdr_y + 8, a->mines_left);
    draw_led_3(fb, fw, fh, hdr_x + hdr_w - 8 - 48, hdr_y + 8, a->elapsed_sec);
    blit_rgb_sprite_scaled(fb, fw, fh, a->face_x, a->face_y, a->face_sz, a->face_sz,
                           face_images[a->face_state]);

    /* Sunken Bevel Around Mine Grid */
    int gw = a->width * a->tile_px;
    int gh = a->height * a->tile_px;
    ipo_ui_draw_bevel(fb, fw, fh, a->field_x - 3, a->field_y - 3, gw + 6, gh + 6, 3,
                      0xFF808080u, 0xFFFFFFFFu, 0xFFC0C0C0u);

    /* Render Tiles */
    for (int y = 0; y < a->height; y++) {
        for (int x = 0; x < a->width; x++) {
            int idx = y * a->width + x;
            uint8_t tile_id = a->tiles[idx];

            bool pressed = false;
            if (a->sel_x >= 0 && a->sel_y >= 0 && !a->dead && !a->win) {
                if (a->multiselect) {
                    int dx = x - a->sel_x, dy = y - a->sel_y;
                    if (dx >= -1 && dx <= 1 && dy >= -1 && dy <= 1) pressed = true;
                } else if (x == a->sel_x && y == a->sel_y) {
                    pressed = true;
                }
            }
            if (pressed) {
                if (tile_id == TILE_UNCLICKED) tile_id = TILE_EMPTY;
                else if (tile_id == TILE_MAYBE) tile_id = TILE_MAYBEPRESS;
            }
            if (tile_id > TILE_WRONG) tile_id = TILE_UNCLICKED;

            int px = a->field_x + x * a->tile_px;
            int py = a->field_y + y * a->tile_px;
            blit_rgb_sprite_scaled(fb, fw, fh, px, py, a->tile_px, a->tile_px, tile_images[tile_id]);

            if (a->kb_active && x == a->kb_x && y == a->kb_y && !a->custom_open) {
                ipo_ui_draw_rect(fb, fw, fh, px, py, a->tile_px, a->tile_px, 2, 0xFF0055FFu);
            }
        }
    }

    /* Custom Field Configuration Modal Dialog */
    if (a->custom_open) {
        BtnRect dbtns[24];
        int dx, dy, dw, dh;
        int nd = compute_dialog_buttons(a, dbtns, 24, &dx, &dy, &dw, &dh);

        ipo_ui_draw_bevel(fb, fw, fh, dx - 2, dy - 2, dw + 4, dh + 4, 2,
                          0xFFFFFFFFu, 0xFF404040u, 0xFFC0C0C0u);
        ipo_ui_fill_rect(fb, fw, fh, dx + 3, dy + 3, dw - 6, 26, 0xFF000080u);
        ipo_ui_draw_text(fb, fw, fh, dx + 12, dy + 12, "CUSTOM FIELD & MINES SETUP", 1, 0xFFFFFFFFu);

        char info[64];
        int max_m = a->dlg_w * a->dlg_h - 1;
        if (max_m < 1) max_m = 1;
        snprintf(info, sizeof(info), "TOTAL CELLS: %d (%dx%d)   MINES RANGE: 1..%d",
                 a->dlg_w * a->dlg_h, a->dlg_w, a->dlg_h, max_m);
        ipo_ui_draw_text_centered(fb, fw, fh, dx, dy + 32, dw, 16, info, 1, 0xFF000000u);

        ipo_ui_draw_text(fb, fw, fh, dx + 22, dy + 66, "WIDTH (5..42):", 1,
                         a->dlg_focus == 0 ? 0xFF000080u : 0xFF000000u);
        ipo_ui_draw_text(fb, fw, fh, dx + 22, dy + 116, "HEIGHT (5..26):", 1,
                         a->dlg_focus == 1 ? 0xFF000080u : 0xFF000000u);
        ipo_ui_draw_text(fb, fw, fh, dx + 22, dy + 166, "MINES:", 1,
                         a->dlg_focus == 2 ? 0xFF000080u : 0xFF000000u);

        for (int i = 0; i < nd; i++) {
            char buf[24];
            const char *lbl = "";
            bool is_box = false;
            bool box_active = false;
            switch (dbtns[i].id) {
                case DLG_W_M5:  case DLG_H_M5:  lbl = "-5"; break;
                case DLG_W_M1:  case DLG_H_M1:  case DLG_N_M1: lbl = "-"; break;
                case DLG_W_P1:  case DLG_H_P1:  case DLG_N_P1: lbl = "+"; break;
                case DLG_W_P5:  case DLG_H_P5:  lbl = "+5"; break;
                case DLG_N_M10: lbl = "-10"; break;
                case DLG_N_P10: lbl = "+10"; break;
                case DLG_DEN_12: lbl = "12% EASY"; break;
                case DLG_DEN_16: lbl = "16% CLASSIC"; break;
                case DLG_DEN_22: lbl = "22% HARD"; break;
                case DLG_OK:     lbl = "OK / START"; break;
                case DLG_CANCEL: lbl = "CANCEL"; break;
                case DLG_BOX_W:
                    is_box = true; box_active = (a->dlg_focus == 0);
                    snprintf(buf, sizeof(buf), "%d", a->dlg_w); lbl = buf; break;
                case DLG_BOX_H:
                    is_box = true; box_active = (a->dlg_focus == 1);
                    snprintf(buf, sizeof(buf), "%d", a->dlg_h); lbl = buf; break;
                case DLG_BOX_M:
                    is_box = true; box_active = (a->dlg_focus == 2);
                    snprintf(buf, sizeof(buf), "%d", a->dlg_mines); lbl = buf; break;
            }
            bool hover = ipo_ui_pt_in_rect(a->mouse_x, a->mouse_y,
                                           dbtns[i].x, dbtns[i].y, dbtns[i].w, dbtns[i].h);
            if (is_box) {
                ipo_ui_draw_bevel(fb, fw, fh, dbtns[i].x, dbtns[i].y, dbtns[i].w, dbtns[i].h, 2,
                                  0xFF808080u, 0xFFFFFFFFu, box_active ? 0xFFFFFFFFu : 0xFFEFEFEFu);
                if (box_active) {
                    ipo_ui_draw_rect(fb, fw, fh, dbtns[i].x + 2, dbtns[i].y + 2,
                                     dbtns[i].w - 4, dbtns[i].h - 4, 1, 0xFF000080u);
                }
                ipo_ui_draw_text_centered(fb, fw, fh, dbtns[i].x, dbtns[i].y, dbtns[i].w, dbtns[i].h,
                                          lbl, 1, 0xFF000000u);
            } else {
                uint32_t bg = (dbtns[i].id == DLG_OK) ? (hover ? 0xFFD0E4FFu : 0xFFC0D4EEu) :
                              (hover ? 0xFFDADADAu : 0xFFC0C0C0u);
                ipo_ui_draw_bevel(fb, fw, fh, dbtns[i].x, dbtns[i].y, dbtns[i].w, dbtns[i].h, 2,
                                  0xFFFFFFFFu, 0xFF404040u, bg);
                ipo_ui_draw_text_centered(fb, fw, fh, dbtns[i].x, dbtns[i].y, dbtns[i].w, dbtns[i].h,
                                          lbl, 1, 0xFF000000u);
            }
        }
    }

    int bot_y = fh - 26;
    char stat[160];
    snprintf(stat, sizeof(stat),
             "FIELD: %dx%d (%d CELLS, %d MINES) | L-CLICK: REVEAL  R-CLICK/F: FLAG  MID/SHIFT+L: CHORD | [1-4] SIZE [R] RESET",
             a->width, a->height, a->width * a->height, a->total_mines);
    ipo_ui_fill_rect(fb, fw, fh, 0, bot_y, fw, 26, 0xFF1F242Du);
    ipo_ui_draw_text_centered(fb, fw, fh, 0, bot_y, fw, 26, stat, 1, 0xFFE2E8F0u);

    ipo_game_present_xrgb32(a->os, fb);
}

int main(void) {
    MineApp *a = (MineApp *)calloc(1, sizeof(MineApp));
    if (!a) return 1;
    a->rng = ipo_game_millis() ^ 0x5EEDBEEFu;
    a->maybe_enabled = true;
    a->sound_on = true;

    a->os = ipo_game_init("Minesweeper (Sweepy)", 800, 600, true, true);
    if (!a->os) { free(a); return 1; }

    ipo_game_get_size(a->os, &a->scr_w, &a->scr_h);
    a->fb = (uint32_t *)calloc((size_t)a->scr_w * (size_t)a->scr_h, sizeof(uint32_t));
    if (!a->fb) { ipo_game_shutdown(a->os); free(a); return 1; }

    reset_game(a, 9, 9, 10, PRESET_BEG);

    while (!ipo_game_should_quit(a->os)) {
        process_events(a);

        if (a->started && !a->dead && !a->win) {
            uint32_t sec = 1u + (ipo_game_millis() - a->start_ms) / 1000u;
            if (sec > 999u) sec = 999u;
            if ((int)sec > a->elapsed_sec) a->elapsed_sec = (int)sec;
        }

        render_frame(a);
        ipo_game_audio_pump(a->os);
        ipo_game_yield();
    }

    free(a->fb);
    ipo_game_shutdown(a->os);
    free(a);
    return 0;
}
