#include "ipo_game_os.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <driver/audio_core.h>
#include <ipo/audio.h>
#include <driver/input/keyboard.h>
#include <driver/input/mouse.h>
#include <ipo/gfx.h>
#include <syscall.h>
#include <system/state.h>
#include <system/timer.h>
#include <vga.h>
#include <vga_gfx.h>
#include <wm.h>

#include "ipo_hd_present.h"

#define RING_SAMPLES 8192u
#define TONE_QUEUE_CAP 16384u

typedef struct {
    int freq_hz;
    int samples_left;
    int volume;
    uint32_t phase;
} tone_voice_t;

struct ipo_game_ctx {
    wm_window_t *win;
    bool direct_gfx;
    ipo_hd_view_t hd;
    int scr_w, scr_h;

    bool quit_req;
    bool ctrl_down;
    bool shift_down;
    bool saw_ext_key;
    bool e0_latch;

    int mouse_x, mouse_y;
    uint32_t mouse_btns;

    bool audio_enabled;
    audio_stream_t *astream;
    int16_t audio_ring[RING_SAMPLES];
    uint32_t audio_write_samples;
    uint64_t audio_total_written;
    uint32_t audio_start_ms;

    int16_t pcm_fifo[TONE_QUEUE_CAP];
    uint32_t fifo_r;
    uint32_t fifo_w;
    tone_voice_t voice;
};

static char scancode_to_ascii(uint8_t sc, bool e0, bool shift) {
    if (e0) return 0;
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
    if (sc < 64u) return shift ? sh[sc] : norm[sc];
    return 0;
}

static void map_wm_xy(const ipo_game_ctx_t *ctx, int lx, int ly, int *ox, int *oy) {
    int sw = 320, sh = 200;
    wm_get_screen_bounds(&sw, &sh);
    if (sw <= 0) sw = 320;
    if (sh <= 0) sh = 200;
    int px = (lx * ctx->scr_w) / sw;
    int py = (ly * ctx->scr_h) / sh;
    if (px < 0) px = 0;
    if (px >= ctx->scr_w) px = ctx->scr_w - 1;
    if (py < 0) py = 0;
    if (py >= ctx->scr_h) py = ctx->scr_h - 1;
    *ox = px;
    *oy = py;
}

ipo_game_ctx_t *ipo_game_init(const char *title, int req_w, int req_h,
                              bool show_cursor, bool enable_audio) {
    ipo_game_ctx_t *ctx = (ipo_game_ctx_t *)calloc(1, sizeof(ipo_game_ctx_t));
    if (!ctx) return NULL;

    if (req_w < 320) req_w = 800;
    if (req_h < 200) req_h = 600;

    ipo_gfx_ensure_hd_mode((uint32_t)req_w, (uint32_t)req_h);
    int sw = req_w, sh = req_h;
    ipo_gfx_caps_t caps;
    memset(&caps, 0, sizeof(caps));
    caps.struct_size = (uint32_t)sizeof(caps);
    if (ipo_gfx_get_caps(&caps) == 0 && caps.active_width >= 320u && caps.active_height >= 200u) {
        sw = (int)caps.active_width;
        sh = (int)caps.active_height;
    }

    int wsw = 320, wsh = 200;
    wm_get_screen_bounds(&wsw, &wsh);
    if (wsw <= 0) wsw = 320;
    if (wsh <= 0) wsh = 200;

    wm_window_options_t opt = WM_WINDOW_OPTIONS_DEFAULT;
    opt.title = title ? title : "IPO Game";
    opt.x = 0;
    opt.y = 0;
    opt.w = (uint16_t)wsw;
    opt.h = (uint16_t)wsh;
    opt.fullscreen = true;
    opt.decor_style = WM_DECOR_NONE;
    opt.bg_color = 0;

    ctx->win = wm_create_window(&opt);
    if (ctx->win) {
        wm_set_fullscreen(ctx->win, true);
        wm_set_cursor_visible(ctx->win, show_cursor);
        wm_compositor_tick();
        int px = 0, py = 0, pw = sw, ph = sh;
        ipo_gfx_wm_window_phys_rect(ctx->win, &px, &py, &pw, &ph);
        if (pw >= 320 && ph >= 200) {
            sw = pw;
            sh = ph;
        }
    } else {
        ctx->direct_gfx = true;
        keyboard_set_app_input_mode(true);
        keyboard_flush_app_queue();
    }

    ctx->scr_w = sw;
    ctx->scr_h = sh;
    ctx->mouse_x = sw / 2;
    ctx->mouse_y = sh / 2;

    if (enable_audio && audio_init()) {
        memset(ctx->audio_ring, 0, sizeof(ctx->audio_ring));
        ctx->astream = audio_stream_create_ring(AUDIO_FORMAT_S16, 1, IPO_GAME_AUDIO_FREQ,
                                                ctx->audio_ring, RING_SAMPLES, 0u);
        if (ctx->astream) {
            audio_stream_play(ctx->astream);
            ctx->audio_enabled = true;
            ctx->audio_start_ms = timer_millis();
        }
    }
    return ctx;
}

void ipo_game_shutdown(ipo_game_ctx_t *ctx) {
    if (!ctx) return;
    if (ctx->astream) {
        audio_stream_stop(ctx->astream);
        audio_stream_destroy(ctx->astream);
        ctx->astream = NULL;
    }
    ipo_hd_free(&ctx->hd);
    if (ctx->win && wm_is_window_valid(ctx->win)) {
        wm_set_cursor_visible(ctx->win, true);
        wm_destroy_window(ctx->win);
    } else if (ctx->direct_gfx) {
        keyboard_set_app_input_mode(false);
        vga_set_mode_text();
    }
    free(ctx);
}

void ipo_game_get_size(const ipo_game_ctx_t *ctx, int *out_w, int *out_h) {
    if (!ctx) return;
    if (out_w) *out_w = ctx->scr_w;
    if (out_h) *out_h = ctx->scr_h;
}

void ipo_game_get_mouse(const ipo_game_ctx_t *ctx, int *out_x, int *out_y, uint32_t *out_btns) {
    if (!ctx) return;
    if (out_x) *out_x = ctx->mouse_x;
    if (out_y) *out_y = ctx->mouse_y;
    if (out_btns) *out_btns = ctx->mouse_btns;
}

bool ipo_game_needs_sw_cursor(const ipo_game_ctx_t *ctx) {
    return ctx && ctx->direct_gfx;
}

bool ipo_game_should_quit(const ipo_game_ctx_t *ctx) {
    return !ctx || ctx->quit_req;
}

void ipo_game_request_quit(ipo_game_ctx_t *ctx) {
    if (ctx) ctx->quit_req = true;
}

static int push_key_ev(ipo_game_ctx_t *ctx, ipo_game_event_t *out, int count, int max_ev,
                       uint8_t sc, bool e0, bool down) {
    if (!e0 && sc == 0x1Du) ctx->ctrl_down = down;
    if (!e0 && (sc == 0x2Au || sc == 0x36u)) ctx->shift_down = down;
    if (down && ctx->ctrl_down && !e0 && (sc == 0x2Eu || sc == 0x10u)) {
        ctx->quit_req = true;
        if (count < max_ev) {
            memset(&out[count], 0, sizeof(ipo_game_event_t));
            out[count].type = IPO_GEV_QUIT;
            count++;
        }
        return count;
    }
    if (count < max_ev) {
        ipo_game_event_t *e = &out[count++];
        memset(e, 0, sizeof(*e));
        e->type = down ? IPO_GEV_KEY_DOWN : IPO_GEV_KEY_UP;
        e->scancode = sc;
        e->e0 = e0;
        e->ascii = scancode_to_ascii(sc, e0, ctx->shift_down);
    }
    return count;
}

int ipo_game_poll_events(ipo_game_ctx_t *ctx, ipo_game_event_t *out, int max_ev) {
    if (!ctx || !out || max_ev <= 0) return 0;
    int count = 0;

    if (ctx->win) {
        if (!wm_is_window_valid(ctx->win) || !wm_session_active()) {
            ctx->quit_req = true;
            out[0].type = IPO_GEV_QUIT;
            return 1;
        }
        wm_event_t we;
        while (count < max_ev && wm_poll_event(ctx->win, &we)) {
            if (we.type == WM_EVENT_CLOSE) {
                ctx->quit_req = true;
                memset(&out[count], 0, sizeof(ipo_game_event_t));
                out[count++].type = IPO_GEV_QUIT;
                return count;
            } else if (we.type == WM_EVENT_KEY_EXT) {
                ctx->saw_ext_key = true;
                bool rel = (we.data & 0x80000000u) != 0u;
                uint32_t kc = we.data & 0x7FFFFFFFu;
                bool e0 = ((kc & 0xFF00u) == 0xE000u);
                count = push_key_ev(ctx, out, count, max_ev, (uint8_t)(kc & 0x7Fu), e0, !rel);
            } else if (we.type == WM_EVENT_KEY_DOWN || we.type == WM_EVENT_KEY_UP) {
                if (!ctx->saw_ext_key) {
                    uint8_t raw = (uint8_t)(we.data & 0xFFu);
                    if (raw == 0xE0u) { ctx->e0_latch = true; continue; }
                    bool rel = (we.type == WM_EVENT_KEY_UP) || ((raw & 0x80u) != 0u);
                    count = push_key_ev(ctx, out, count, max_ev, raw & 0x7Fu, ctx->e0_latch, !rel);
                    ctx->e0_latch = false;
                }
            } else if (we.type == WM_EVENT_MOUSE_MOVE ||
                       we.type == WM_EVENT_CLICK || we.type == WM_EVENT_MOUSE_UP ||
                       we.type == WM_EVENT_MOUSE_RIGHT_DOWN || we.type == WM_EVENT_MOUSE_RIGHT_UP ||
                       we.type == WM_EVENT_MOUSE_MIDDLE_DOWN || we.type == WM_EVENT_MOUSE_MIDDLE_UP) {
                int lx = (int)(int16_t)((we.data >> 16) & 0xFFFFu);
                int ly = (int)(int16_t)(we.data & 0xFFFFu);
                map_wm_xy(ctx, lx, ly, &ctx->mouse_x, &ctx->mouse_y);
                ipo_game_event_t *e = &out[count++];
                memset(e, 0, sizeof(*e));
                e->x = ctx->mouse_x;
                e->y = ctx->mouse_y;
                if (we.type == WM_EVENT_MOUSE_MOVE) {
                    e->type = IPO_GEV_MOUSE_MOVE;
                } else if (we.type == WM_EVENT_CLICK) {
                    e->type = IPO_GEV_MOUSE_DOWN;
                    e->button = IPO_MBTN_LEFT;
                    ctx->mouse_btns |= (1u << 0);
                } else if (we.type == WM_EVENT_MOUSE_UP) {
                    e->type = IPO_GEV_MOUSE_UP;
                    e->button = IPO_MBTN_LEFT;
                    ctx->mouse_btns &= ~(1u << 0);
                } else if (we.type == WM_EVENT_MOUSE_RIGHT_DOWN) {
                    e->type = IPO_GEV_MOUSE_DOWN;
                    e->button = IPO_MBTN_RIGHT;
                    ctx->mouse_btns |= (1u << 1);
                } else if (we.type == WM_EVENT_MOUSE_RIGHT_UP) {
                    e->type = IPO_GEV_MOUSE_UP;
                    e->button = IPO_MBTN_RIGHT;
                    ctx->mouse_btns &= ~(1u << 1);
                } else if (we.type == WM_EVENT_MOUSE_MIDDLE_DOWN) {
                    e->type = IPO_GEV_MOUSE_DOWN;
                    e->button = IPO_MBTN_MIDDLE;
                    ctx->mouse_btns |= (1u << 2);
                } else {
                    e->type = IPO_GEV_MOUSE_UP;
                    e->button = IPO_MBTN_MIDDLE;
                    ctx->mouse_btns &= ~(1u << 2);
                }
            } else if (we.type == WM_EVENT_MOUSE_WHEEL) {
                ipo_game_event_t *e = &out[count++];
                memset(e, 0, sizeof(*e));
                e->type = IPO_GEV_MOUSE_WHEEL;
                e->dz = (int)(int32_t)we.data;
                e->x = ctx->mouse_x;
                e->y = ctx->mouse_y;
            }
        }
        mouse_state_t ms;
        memset(&ms, 0, sizeof(ms));
        mouse_get_state(&ms);
        map_wm_xy(ctx, (int)ms.x, (int)ms.y, &ctx->mouse_x, &ctx->mouse_y);
    } else if (ctx->direct_gfx) {
        if (system_is_interrupted()) {
            system_clear_interrupt();
            ctx->quit_req = true;
            out[0].type = IPO_GEV_QUIT;
            return 1;
        }
        keyboard_poll();
        uint8_t raw;
        while (count < max_ev && (raw = keyboard_get_scancode()) != 0u) {
            if (raw == 0xE0u) { ctx->e0_latch = true; continue; }
            bool rel = (raw & 0x80u) != 0u;
            count = push_key_ev(ctx, out, count, max_ev, raw & 0x7Fu, ctx->e0_latch, !rel);
            ctx->e0_latch = false;
        }
        mouse_state_t ms;
        memset(&ms, 0, sizeof(ms));
        mouse_get_state(&ms);
        int mx = (int)ms.x;
        int my = (int)ms.y;
        if (ms.max_x > 0 && ms.max_x != ctx->scr_w) mx = (mx * ctx->scr_w) / ms.max_x;
        if (ms.max_y > 0 && ms.max_y != ctx->scr_h) my = (my * ctx->scr_h) / ms.max_y;
        if (mx < 0) mx = 0;
        if (mx >= ctx->scr_w) mx = ctx->scr_w - 1;
        if (my < 0) my = 0;
        if (my >= ctx->scr_h) my = ctx->scr_h - 1;
        if (mx != ctx->mouse_x || my != ctx->mouse_y) {
            ctx->mouse_x = mx;
            ctx->mouse_y = my;
            if (count < max_ev) {
                ipo_game_event_t *e = &out[count++];
                memset(e, 0, sizeof(*e));
                e->type = IPO_GEV_MOUSE_MOVE;
                e->x = mx;
                e->y = my;
            }
        }
        uint32_t nb = ms.buttons & 0x07u;
        if (nb != ctx->mouse_btns) {
            for (int b = 0; b < 3 && count < max_ev; b++) {
                uint32_t bit = 1u << b;
                if ((nb & bit) != (ctx->mouse_btns & bit)) {
                    ipo_game_event_t *e = &out[count++];
                    memset(e, 0, sizeof(*e));
                    e->type = (nb & bit) ? IPO_GEV_MOUSE_DOWN : IPO_GEV_MOUSE_UP;
                    e->button = b + 1;
                    e->x = mx;
                    e->y = my;
                }
            }
            ctx->mouse_btns = nb;
        }
    }
    return count;
}

void ipo_game_present_xrgb32(ipo_game_ctx_t *ctx, const uint32_t *fb) {
    if (!ctx || !fb) return;
    ipo_hd_present_xrgb32(&ctx->hd, ctx->win, ctx->direct_gfx, fb, ctx->scr_w, ctx->scr_h, ctx->scr_w);
}

uint32_t ipo_game_millis(void) {
    return timer_millis();
}

void ipo_game_yield(void) {
    ipo_syscall(IPO_SYSCALL_PROCESS_YIELD, 0u, NULL);
}

void ipo_game_audio_submit_pcm(ipo_game_ctx_t *ctx, const int16_t *pcm, int count) {
    if (!ctx || !ctx->audio_enabled || !pcm || count <= 0) return;
    for (int i = 0; i < count; i++) {
        uint32_t next_w = (ctx->fifo_w + 1u) % TONE_QUEUE_CAP;
        if (next_w == ctx->fifo_r) break;
        ctx->pcm_fifo[ctx->fifo_w] = pcm[i];
        ctx->fifo_w = next_w;
    }
}

void ipo_game_audio_tone(ipo_game_ctx_t *ctx, int freq_hz, int duration_ms, int volume_pct) {
    if (!ctx || !ctx->audio_enabled || freq_hz <= 0 || duration_ms <= 0) return;
    ctx->voice.freq_hz = freq_hz;
    ctx->voice.samples_left = (int)((IPO_GAME_AUDIO_FREQ * (uint32_t)duration_ms) / 1000u);
    ctx->voice.volume = (volume_pct * 160);
    ctx->voice.phase = 0;
}

void ipo_game_audio_pump(ipo_game_ctx_t *ctx) {
    if (!ctx || !ctx->astream) return;
    ipo_audio_clock_t clk;
    memset(&clk, 0, sizeof(clk));
    clk.struct_size = (uint32_t)sizeof(clk);
    uint64_t played = 0ULL;
    if (ipo_audio_get_stream_clock(ctx->astream, &clk) == IPO_AUDIO_OK) {
        played = clk.played_frames;
    } else {
        uint32_t now = timer_millis();
        played = ((uint64_t)(now - ctx->audio_start_ms) * IPO_GAME_AUDIO_FREQ) / 1000ULL;
    }
    uint64_t target = played + (IPO_GAME_AUDIO_FREQ / 15u);
    if (target <= ctx->audio_total_written) {
        audio_tick();
        return;
    }
    uint64_t todo = target - ctx->audio_total_written;
    uint64_t ahead = (ctx->audio_total_written > played) ? (ctx->audio_total_written - played) : 0ULL;
    uint64_t max_safe = (RING_SAMPLES > ahead + 128u) ? (RING_SAMPLES - ahead - 128u) : 0ULL;
    if (todo > max_safe) todo = max_safe;
    if (todo > 2048u) todo = 2048u;

    for (uint64_t i = 0; i < todo; i++) {
        int32_t s = 0;
        if (ctx->fifo_r != ctx->fifo_w) {
            s += ctx->pcm_fifo[ctx->fifo_r];
            ctx->fifo_r = (ctx->fifo_r + 1u) % TONE_QUEUE_CAP;
        }
        if (ctx->voice.samples_left > 0 && ctx->voice.freq_hz > 0) {
            uint32_t half_period = IPO_GAME_AUDIO_FREQ / (uint32_t)(ctx->voice.freq_hz * 2);
            if (half_period < 1u) half_period = 1u;
            int32_t sq = ((ctx->voice.phase / half_period) & 1u) ? ctx->voice.volume : -ctx->voice.volume;
            s += sq;
            ctx->voice.phase++;
            ctx->voice.samples_left--;
        }
        if (s > 32767) s = 32767;
        if (s < -32768) s = -32768;
        ctx->audio_ring[ctx->audio_write_samples % RING_SAMPLES] = (int16_t)s;
        ctx->audio_write_samples++;
        ctx->audio_total_written++;
    }
    if (todo > 0u) {
        audio_stream_update_buffered(ctx->astream, ctx->audio_write_samples, false);
    }
    audio_tick();
}
