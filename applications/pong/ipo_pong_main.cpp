#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" {
#include "common/ipo_game_os.h"
#include "common/ipo_pixel_ui.h"
}

#include "circuit.h"
#include "circuit_desc.h"
#include "chips/dipswitch.h"

extern const CircuitDesc *circuit_pong();

#define AUDIO_SAMPLES_FRAME 368

enum PongMode {
    MODE_1P_AI = 0,
    MODE_2P_LOCAL = 1
};

enum AiLevel {
    AI_EASY = 0,
    AI_NORM = 1,
    AI_PRO  = 2
};

struct PongApp {
    ipo_game_ctx_t *os = nullptr;
    int scr_w = 800;
    int scr_h = 600;
    uint32_t *fb = nullptr;

    Circuit *circuit = nullptr;
    Settings settings{};
    Input input{};
    Video video{};

    PongMode mode = MODE_1P_AI;
    AiLevel ai_level = AI_NORM;
    bool win_15 = false;
    bool sound_on = true;
    int coin_frames = 0;
    uint32_t frame_num = 0;
    bool paused = false;

    bool k_w = false, k_s = false;
    bool k_up = false, k_down = false;
    bool k_i = false, k_k = false;

    int mouse_x = 0, mouse_y = 0;
    int prev_paddle_mouse_y = -1;
    bool mouse_moved_in_court = false;

    double ai_target_y = 0.5;
    double ai_error_bias = 0.0;
    uint32_t ai_rng = 0x13572468u;
    int prev_ball_x = Video::RASTER_W / 2;

    uint8_t phosphor[Video::RASTER_W * Video::RASTER_H];
    int16_t frame_pcm[512];
};

static uint32_t next_rng(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x ? x : 0x9E3779B9u;
    return *s;
}

static void sync_dipswitch(PongApp *app) {
    if (!app->circuit) return;
    for (Chip *ch : app->circuit->chips) {
        if (ch && ch->type == CUSTOM_CHIP && ch->custom_update == &DipswitchDesc::logic && ch->custom_data) {
            DipswitchBase *dip = (DipswitchBase *)ch->custom_data;
            dip->state = app->win_15 ? 1u : 0u;
        }
    }
}

static void insert_coin(PongApp *app) {
    app->coin_frames = 10;
    app->paused = false;
}

struct BtnRect {
    int x, y, w, h;
    int id;
};

enum {
    BTN_1P = 1,
    BTN_2P,
    BTN_AI,
    BTN_SCORE,
    BTN_COIN,
    BTN_SOUND,
    BTN_EXIT
};

static int compute_buttons(PongApp *app, BtnRect *btns, int max_btns) {
    int hud_h = 44;
    int gap = 8;
    int x = 12;
    int y = 8;
    int bh = hud_h - 16;
    int n = 0;

    auto add = [&](int id, int w) {
        if (n < max_btns) {
            btns[n++] = { x, y, w, bh, id };
            x += w + gap;
        }
    };

    add(BTN_1P, 112);
    add(BTN_2P, 112);
    add(BTN_AI, 108);
    add(BTN_SCORE, 96);
    add(BTN_COIN, 114);
    add(BTN_SOUND, 96);
    if (n < max_btns) {
        btns[n++] = { app->scr_w - 86, y, 74, bh, BTN_EXIT };
    }
    return n;
}

static void handle_button_click(PongApp *app, int id) {
    switch (id) {
        case BTN_1P:
            if (app->mode != MODE_1P_AI) {
                app->mode = MODE_1P_AI;
                insert_coin(app);
            }
            break;
        case BTN_2P:
            if (app->mode != MODE_2P_LOCAL) {
                app->mode = MODE_2P_LOCAL;
                insert_coin(app);
            }
            break;
        case BTN_AI:
            app->ai_level = (AiLevel)(((int)app->ai_level + 1) % 3);
            break;
        case BTN_SCORE:
            app->win_15 = !app->win_15;
            sync_dipswitch(app);
            break;
        case BTN_COIN:
            insert_coin(app);
            break;
        case BTN_SOUND:
            app->sound_on = !app->sound_on;
            break;
        case BTN_EXIT:
            ipo_game_request_quit(app->os);
            break;
        default:
            break;
    }
}

static void process_events(PongApp *app) {
    ipo_game_event_t evs[32];
    int n = ipo_game_poll_events(app->os, evs, 32);
    for (int i = 0; i < n; i++) {
        const ipo_game_event_t *e = &evs[i];
        if (e->type == IPO_GEV_QUIT) {
            ipo_game_request_quit(app->os);
            return;
        }
        if (e->type == IPO_GEV_KEY_DOWN || e->type == IPO_GEV_KEY_UP) {
            bool down = (e->type == IPO_GEV_KEY_DOWN);
            if (!e->e0 && e->scancode == 0x01u && down) {
                ipo_game_request_quit(app->os);
                return;
            }
            if (e->e0) {
                if (e->scancode == 0x48u) app->k_up = down;
                else if (e->scancode == 0x50u) app->k_down = down;
                continue;
            }
            switch (e->scancode) {
                case 0x11u: app->k_w = down; break;
                case 0x1Fu: app->k_s = down; break;
                case 0x17u: app->k_i = down; break;
                case 0x25u: app->k_k = down; break;
                case 0x02u: if (down) handle_button_click(app, BTN_1P); break;
                case 0x03u: if (down) handle_button_click(app, BTN_2P); break;
                case 0x1Eu: if (down) handle_button_click(app, BTN_AI); break;
                case 0x26u: if (down) handle_button_click(app, BTN_SCORE); break;
                case 0x39u:
                case 0x1Cu: if (down) insert_coin(app); break;
                case 0x32u: if (down) handle_button_click(app, BTN_SOUND); break;
                case 0x19u: if (down) app->paused = !app->paused; break;
                default: break;
            }
        } else if (e->type == IPO_GEV_MOUSE_MOVE || e->type == IPO_GEV_MOUSE_DOWN) {
            app->mouse_x = e->x;
            app->mouse_y = e->y;
            if (e->y >= 44) {
                if (app->prev_paddle_mouse_y < 0) app->prev_paddle_mouse_y = e->y;
                else if (e->y - app->prev_paddle_mouse_y >= 4 || app->prev_paddle_mouse_y - e->y >= 4) {
                    app->prev_paddle_mouse_y = e->y;
                    app->mouse_moved_in_court = true;
                }
            }
            if (e->type == IPO_GEV_MOUSE_DOWN && e->button == IPO_MBTN_LEFT) {
                BtnRect btns[8];
                int nb = compute_buttons(app, btns, 8);
                for (int b = 0; b < nb; b++) {
                    if (ipo_ui_pt_in_rect(e->x, e->y, btns[b].x, btns[b].y, btns[b].w, btns[b].h)) {
                        handle_button_click(app, btns[b].id);
                        break;
                    }
                }
            }
        }
    }

    uint32_t btns = 0;
    ipo_game_get_mouse(app->os, &app->mouse_x, &app->mouse_y, &btns);
    if (app->mouse_y >= 44) {
        if (app->prev_paddle_mouse_y < 0) app->prev_paddle_mouse_y = app->mouse_y;
        else if (app->mouse_y - app->prev_paddle_mouse_y >= 4 || app->prev_paddle_mouse_y - app->mouse_y >= 4) {
            app->prev_paddle_mouse_y = app->mouse_y;
            app->mouse_moved_in_court = true;
        }
    }
}

static void update_paddles(PongApp *app, double dt) {
    const double key_speed = 1.05;

    double p1 = app->input.paddle_pos[0];
    bool p1_keys = false;
    if (app->k_w) { p1 -= key_speed * dt; p1_keys = true; }
    if (app->k_s) { p1 += key_speed * dt; p1_keys = true; }
    if (app->mode == MODE_1P_AI) {
        if (app->k_up)   { p1 -= key_speed * dt; p1_keys = true; }
        if (app->k_down) { p1 += key_speed * dt; p1_keys = true; }
    }
    if (p1_keys) {
        app->mouse_moved_in_court = false;
    } else if (app->mouse_moved_in_court && app->mode == MODE_1P_AI) {
        int court_top = 48;
        int court_bot = app->scr_h - 32;
        double norm = (double)(app->mouse_y - court_top) / (double)(court_bot - court_top);
        if (norm < 0.0) norm = 0.0;
        if (norm > 1.0) norm = 1.0;
        p1 = norm;
    }
    if (p1 < 0.0) p1 = 0.0;
    if (p1 > 1.0) p1 = 1.0;
    app->input.paddle_pos[0] = p1;

    double p2 = app->input.paddle_pos[1];
    if (app->mode == MODE_2P_LOCAL) {
        if (app->k_up || app->k_i)   p2 -= key_speed * dt;
        if (app->k_down || app->k_k) p2 += key_speed * dt;
    } else {
        if (app->video.ball_seen_frame) {
            double by = (double)(app->video.ball_y - 38) / (double)(244 - 38);
            if (by < 0.0) by = 0.0;
            if (by > 1.0) by = 1.0;

            bool moving_right = (app->video.ball_x > app->prev_ball_x);
            app->prev_ball_x = app->video.ball_x;

            if (moving_right && (next_rng(&app->ai_rng) & 31u) == 0u) {
                int span = (app->ai_level == AI_EASY) ? 22 : (app->ai_level == AI_NORM ? 12 : 4);
                int r = (int)(next_rng(&app->ai_rng) % (uint32_t)(span * 2 + 1)) - span;
                app->ai_error_bias = (double)r / 100.0;
            }
            if (app->video.ball_x > Video::RASTER_W / 2 || moving_right) {
                app->ai_target_y = by + app->ai_error_bias;
            } else {
                app->ai_target_y = 0.5 + (by - 0.5) * 0.35;
            }
            if (app->ai_target_y < 0.0) app->ai_target_y = 0.0;
            if (app->ai_target_y > 1.0) app->ai_target_y = 1.0;
        }
        double ai_spd = (app->ai_level == AI_EASY) ? 0.65 : (app->ai_level == AI_NORM ? 0.96 : 1.38);
        double diff = app->ai_target_y - p2;
        double deadband = (app->ai_level == AI_EASY) ? 0.035 : (app->ai_level == AI_NORM ? 0.020 : 0.008);
        if (diff > deadband) {
            double step = ai_spd * dt;
            p2 += (step < diff) ? step : diff;
        } else if (diff < -deadband) {
            double step = ai_spd * dt;
            p2 -= (step < -diff) ? step : -diff;
        }
    }
    if (p2 < 0.0) p2 = 0.0;
    if (p2 > 1.0) p2 = 1.0;
    app->input.paddle_pos[1] = p2;
}

static void render_frame(PongApp *app) {
    int fw = app->scr_w;
    int fh = app->scr_h;
    uint32_t *fb = app->fb;
    if (!fb) return;

    ipo_ui_fill_rect(fb, fw, fh, 0, 0, fw, fh, 0xFF0E1117u);

    int hud_h = 44;
    ipo_ui_fill_rect(fb, fw, fh, 0, 0, fw, hud_h, 0xFF1A202Cu);
    ipo_ui_fill_rect(fb, fw, fh, 0, hud_h - 2, fw, 2, 0xFF334155u);

    BtnRect btns[8];
    int nb = compute_buttons(app, btns, 8);
    for (int i = 0; i < nb; i++) {
        bool active = false;
        const char *lbl = "";
        char buf[32];
        switch (btns[i].id) {
            case BTN_1P:
                active = (app->mode == MODE_1P_AI);
                lbl = "[1] 1P VS AI";
                break;
            case BTN_2P:
                active = (app->mode == MODE_2P_LOCAL);
                lbl = "[2] 2P LOCAL";
                break;
            case BTN_AI:
                snprintf(buf, sizeof(buf), "[A] AI:%s",
                         app->ai_level == AI_EASY ? "EASY" :
                         (app->ai_level == AI_NORM ? "NORM" : "PRO"));
                lbl = buf;
                active = (app->mode == MODE_1P_AI);
                break;
            case BTN_SCORE:
                snprintf(buf, sizeof(buf), "[L] WIN:%s", app->win_15 ? "15" : "11");
                lbl = buf;
                break;
            case BTN_COIN:
                lbl = "[SPC] START";
                break;
            case BTN_SOUND:
                lbl = app->sound_on ? "[M] SFX:ON" : "[M] SFX:OFF";
                active = app->sound_on;
                break;
            case BTN_EXIT:
                lbl = "[ESC] EXIT";
                break;
            default:
                break;
        }
        bool hover = ipo_ui_pt_in_rect(app->mouse_x, app->mouse_y,
                                       btns[i].x, btns[i].y, btns[i].w, btns[i].h);
        uint32_t bg = (btns[i].id == BTN_EXIT) ? (hover ? 0xFFB91C1Cu : 0xFF7F1D1Du) :
                      active ? (hover ? 0xFF2563EBu : 0xFF1D4ED8u) :
                               (hover ? 0xFF334155u : 0xFF242D3Du);
        uint32_t bd = active ? 0xFF93C5FDu : 0xFF475569u;
        ipo_ui_fill_rect(fb, fw, fh, btns[i].x, btns[i].y, btns[i].w, btns[i].h, bg);
        ipo_ui_draw_rect(fb, fw, fh, btns[i].x, btns[i].y, btns[i].w, btns[i].h, 1, bd);
        ipo_ui_draw_text_centered(fb, fw, fh, btns[i].x, btns[i].y, btns[i].w, btns[i].h,
                                  lbl, 1, 0xFFF8FAFCu);
    }

    int bot_h = 26;
    int bot_y = fh - bot_h;
    ipo_ui_fill_rect(fb, fw, fh, 0, bot_y, fw, bot_h, 0xFF141821u);
    ipo_ui_fill_rect(fb, fw, fh, 0, bot_y, fw, 1, 0xFF283142u);
    const char *hint = (app->mode == MODE_1P_AI)
        ? "ATARI PONG (1972 HARDWARE) | P1: W/S or UP/DN or MOUSE | AI: AUTO | [P] PAUSE | [SPC] NEW"
        : "ATARI PONG (1972 HARDWARE) | P1: W/S  P2: UP/DN or I/K | [P] PAUSE | [SPC] NEW";
    ipo_ui_draw_text_centered(fb, fw, fh, 0, bot_y, fw, bot_h, hint, 1, 0xFFCBD5E1u);

    int avail_w = fw - 32;
    int avail_h = fh - hud_h - bot_h - 16;
    int crt_h = avail_h;
    int crt_w = (crt_h * 4) / 3;
    if (crt_w > avail_w) {
        crt_w = avail_w;
        crt_h = (crt_w * 3) / 4;
    }
    int crt_x = (fw - crt_w) / 2;
    int crt_y = hud_h + (avail_h + 16 - crt_h) / 2;

    ipo_ui_draw_rect(fb, fw, fh, crt_x - 4, crt_y - 4, crt_w + 8, crt_h + 8, 2, 0xFF3B4252u);
    ipo_ui_draw_rect(fb, fw, fh, crt_x - 2, crt_y - 2, crt_w + 4, crt_h + 4, 2, 0xFF000000u);

    const int src_x0 = 28;
    const int src_x1 = 400;
    const int src_y0 = 0;
    const int src_y1 = 246;
    const int crop_w = src_x1 - src_x0;
    const int crop_h = src_y1 - src_y0;

    for (int i = 0; i < Video::RASTER_W * Video::RASTER_H; i++) {
        uint8_t cur = app->video.front_luma[i];
        uint8_t prev = app->phosphor[i];
        uint8_t dec = (uint8_t)((prev * 115u) >> 8);
        app->phosphor[i] = (cur > dec) ? cur : dec;
    }

    for (int dy = 0; dy < crt_h; dy++) {
        int sy = src_y0 + (dy * crop_h) / crt_h;
        uint32_t *drow = fb + (crt_y + dy) * fw + crt_x;
        const uint8_t *srow = app->phosphor + sy * Video::RASTER_W;
        uint32_t scan_mul = ((dy % 3) == 2) ? 215u : 255u;
        for (int dx = 0; dx < crt_w; dx++) {
            int sx = src_x0 + (dx * crop_w) / crt_w;
            uint32_t v = ((uint32_t)srow[sx] * scan_mul) >> 8;
            if (v < 8u) {
                drow[dx] = 0xFF05070Au;
            } else {
                uint32_t r = (v * 238u) >> 8;
                uint32_t g = v;
                uint32_t b = (v * 245u) >> 8;
                drow[dx] = 0xFF000000u | (r << 16) | (g << 8) | b;
            }
        }
    }

    const char *p1_tag = "P1 (W/S)";
    const char *p2_tag = (app->mode == MODE_1P_AI)
        ? (app->ai_level == AI_EASY ? "CPU (EASY)" : (app->ai_level == AI_NORM ? "CPU (NORM)" : "CPU (PRO)"))
        : "P2 (UP/DN)";
    ipo_ui_draw_text(fb, fw, fh, crt_x + 12, crt_y + 10, p1_tag, 1, 0xFF94A3B8u);
    int p2w = ipo_ui_text_width(p2_tag, 1);
    ipo_ui_draw_text(fb, fw, fh, crt_x + crt_w - 12 - p2w, crt_y + 10, p2_tag, 1, 0xFF94A3B8u);

    if (app->paused) {
        int bx = crt_x + (crt_w - 140) / 2;
        int by = crt_y + (crt_h - 44) / 2;
        ipo_ui_fill_rect(fb, fw, fh, bx, by, 140, 44, 0xFF0F172Au);
        ipo_ui_draw_rect(fb, fw, fh, bx, by, 140, 44, 2, 0xFFE2E8F0u);
        ipo_ui_draw_text_centered(fb, fw, fh, bx, by, 140, 44, "PAUSED", 2, 0xFFFFFFFFu);
    }

    ipo_game_present_xrgb32(app->os, fb);
}

int main(void) {
    PongApp *app = new PongApp();
    if (!app) return 1;

    app->os = ipo_game_init("Pong (Atari 1972)", 800, 600, true, true);
    if (!app->os) {
        delete app;
        return 1;
    }

    ipo_game_get_size(app->os, &app->scr_w, &app->scr_h);
    app->fb = (uint32_t *)calloc((size_t)app->scr_w * (size_t)app->scr_h, sizeof(uint32_t));
    if (!app->fb) {
        ipo_game_shutdown(app->os);
        delete app;
        return 1;
    }

    app->circuit = new Circuit(app->settings, app->input, app->video, circuit_pong(), "pong");
    sync_dipswitch(app);

    const double frame_dt = 1.0 / 60.0;
    const int64_t frame_ticks = (int64_t)(frame_dt / Circuit::timescale);

    uint32_t next_ms = ipo_game_millis();
    while (!ipo_game_should_quit(app->os)) {
        process_events(app);

        if (!app->paused) {
            if (app->frame_num == 2u) app->coin_frames = 10;
            app->frame_num++;
            app->input.coin_active = (app->coin_frames > 0);
            if (app->coin_frames > 0) app->coin_frames--;

            update_paddles(app, frame_dt);
            app->circuit->audio.begin_frame(app->circuit->global_time);
            app->circuit->run(frame_ticks);
            if (app->sound_on) {
                app->circuit->audio.synthesize_pcm(app->circuit->global_time,
                                                   app->frame_pcm, AUDIO_SAMPLES_FRAME, 75);
                ipo_game_audio_submit_pcm(app->os, app->frame_pcm, AUDIO_SAMPLES_FRAME);
            }
        }

        render_frame(app);
        ipo_game_audio_pump(app->os);

        next_ms += 16u;
        int32_t rem = (int32_t)(next_ms - ipo_game_millis());
        if (rem < -100) {
            next_ms = ipo_game_millis();
        } else {
            while ((int32_t)(next_ms - ipo_game_millis()) > 0) {
                ipo_game_yield();
            }
        }
    }

    delete app->circuit;
    free(app->fb);
    ipo_game_shutdown(app->os);
    delete app;
    return 0;
}
