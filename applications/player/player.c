#include "ipo_app_ui.h"
#include "ipo_media.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    ipo_media_kind_t kind;
    char            *path;
    char             fmt[48];

    /* Still Image */
    ipo_imgf_t imgf;
    bool       has_imgf;
    float      exposure;

    /* Video / Anim */
    ipo_vid_stream_t *vid;
    ipo_vid_info_t    vinfo;
    const uint32_t   *cur_vframe;
    uint32_t          cur_vpts_ms;
    bool              have_vframe;

    /* Standalone Audio */
    ipo_aud_stream_t *aud;
    ipo_aud_info_t    ainfo;

    /* Hardware PCM Output */
    ipo_audio_handle_t ahandle;
    bool               audio_open;
    int                aud_rate;
    int                aud_ch;
    int16_t            vis_pcm[256]; /* Live waveform samples for audio visualizer */

    /* Transport & Playback State */
    bool     playing;
    bool     loop;
    bool     muted;
    float    volume;      /* 0.0 .. 1.0 */
    float    speed;       /* 0.5, 1.0, 1.5, 2.0 */
    uint32_t base_ms;     /* Playback start offset */
    uint32_t wall_t0;
    uint32_t play_ms;
    uint32_t duration_ms;

    /* Viewport */
    int   bg_mode;
    float zoom;
    int   pan_x, pan_y;
    bool  panning;
    int   pan_mx0, pan_my0, pan_ox0, pan_oy0;

    ui_file_dlg_t fdlg;
    char          status[112];
} player_app_t;

static void close_media(player_app_t *m) {
    if (m->audio_open) {
        ipo_audio_close(m->ahandle);
        m->audio_open = false;
    }
    if (m->vid) { ipo_vid_close(m->vid); m->vid = NULL; }
    if (m->aud) { ipo_aud_close(m->aud); m->aud = NULL; }
    ipo_imgf_free(&m->imgf);
    m->has_imgf = false;
    m->cur_vframe = NULL;
    m->have_vframe = false;
    m->kind = IPO_MEDIA_NONE;
    m->playing = false;
    m->play_ms = 0u;
    m->duration_ms = 0u;
    m->cur_vpts_ms = 0u;
    memset(m->vis_pcm, 0, sizeof(m->vis_pcm));
}

static void open_audio_device(player_app_t *m, int rate, int ch) {
    if (m->audio_open) { ipo_audio_close(m->ahandle); m->audio_open = false; }
    if (rate <= 0 || ch <= 0) return;
    ipo_audio_open_params_t p;
    memset(&p, 0, sizeof(p));
    p.struct_size = (uint32_t)sizeof(p);
    p.direction = IPO_AUDIO_DIR_PLAYBACK;
    p.format = AUDIO_FORMAT_S16;
    p.channels = (ch >= 2) ? 2 : 1;
    p.sample_rate = (uint32_t)rate;
    p.buffer_frames = 8192u;
    if (ipo_audio_open(&p, &m->ahandle) == IPO_AUDIO_OK) {
        m->audio_open = true;
        m->aud_rate = rate;
        m->aud_ch = p.channels;
        ipo_audio_set_volume(m->ahandle, m->muted ? 0.0f : m->volume);
    }
}

static void pump_audio_output(player_app_t *m) {
    if (!m->playing || !m->audio_open) return;
    if (!m->aud && (!m->vid || !m->vinfo.has_audio)) return;

    ipo_audio_clock_t clk;
    memset(&clk, 0, sizeof(clk));
    clk.struct_size = (uint32_t)sizeof(clk);
    uint32_t queued = 0u;
    if (ipo_audio_get_clock(m->ahandle, &clk) == IPO_AUDIO_OK) queued = clk.queued_frames;

    uint32_t target_q = (uint32_t)(m->aud_rate / 10); /* ~100ms ring ahead */
    if (queued >= target_q) return;

    int want = (int)(target_q - queued);
    if (want > 2048) want = 2048;
    int16_t pcm[2048 * 2];
    int got = 0;
    if (m->aud) got = ipo_aud_read_s16(m->aud, pcm, want);
    else if (m->vid) got = ipo_vid_read_audio_s16(m->vid, pcm, want);

    if (got > 0) {
        size_t bytes = (size_t)got * (size_t)m->aud_ch * sizeof(int16_t);
        (void)ipo_audio_write(m->ahandle, pcm, bytes);
        int vn = got < 128 ? got : 128;
        for (int i = 0; i < vn; i++) m->vis_pcm[i] = pcm[i * m->aud_ch];
    } else if (m->aud) {
        if (m->loop) {
            ipo_aud_seek_ms(m->aud, 0u);
            m->base_ms = 0u; m->wall_t0 = ui_millis();
        } else if (queued == 0u) {
            m->playing = false;
        }
    }
}

static void seek_media_ms(player_app_t *m, uint32_t ms) {
    if (ms > m->duration_ms && m->duration_ms > 0) ms = m->duration_ms;
    m->play_ms = ms;
    m->base_ms = ms;
    m->wall_t0 = ui_millis();
    if (m->aud) {
        ipo_aud_seek_ms(m->aud, ms);
        if (m->audio_open) open_audio_device(m, m->ainfo.sample_rate, m->ainfo.channels);
    } else if (m->vid) {
        ipo_vid_seek_ms(m->vid, ms);
        m->have_vframe = ipo_vid_step_frame(m->vid, &m->cur_vpts_ms, &m->cur_vframe, NULL, NULL);
        if (m->vinfo.has_audio && m->audio_open) open_audio_device(m, m->vinfo.audio_rate, m->vinfo.audio_channels);
    }
}

static void open_media_file(player_app_t *m, const char *path) {
    if (!path || !path[0]) return;
    close_media(m);
    (void)ui_str_set(&m->path, path);
    m->zoom = 0.0f; m->pan_x = m->pan_y = 0;
    m->exposure = 1.0f;

    ipo_media_kind_t k = ipo_media_sniff(path);
    if (k == IPO_MEDIA_VIDEO || k == IPO_MEDIA_ANIM) {
        m->vid = ipo_vid_open(path, &m->vinfo);
        if (m->vid) {
            m->kind = k;
            m->duration_ms = m->vinfo.duration_ms;
            ui_strlcpy(m->fmt, m->vinfo.codec, sizeof(m->fmt));
            if (m->vinfo.unsupported_codec) {
                snprintf(m->status, sizeof(m->status), "Container detected (%s), unsupported codec", m->fmt);
                return;
            }
            if (m->vinfo.has_audio) open_audio_device(m, m->vinfo.audio_rate, m->vinfo.audio_channels);
            m->have_vframe = ipo_vid_step_frame(m->vid, &m->cur_vpts_ms, &m->cur_vframe, NULL, NULL);
            m->playing = true;
            m->base_ms = 0u;
            m->wall_t0 = ui_millis();
            snprintf(m->status, sizeof(m->status), "[%s] %dx%d %.1f FPS%s",
                     m->fmt, m->vinfo.width, m->vinfo.height, m->vinfo.fps,
                     m->vinfo.has_alpha ? " + Alpha" : "");
            return;
        }
    }

    if (k == IPO_MEDIA_AUDIO) {
        m->aud = ipo_aud_open(path, &m->ainfo);
        if (m->aud) {
            m->kind = IPO_MEDIA_AUDIO;
            m->duration_ms = m->ainfo.duration_ms;
            ui_strlcpy(m->fmt, m->ainfo.codec, sizeof(m->fmt));
            open_audio_device(m, m->ainfo.sample_rate, m->ainfo.channels);
            m->playing = true;
            m->base_ms = 0u;
            m->wall_t0 = ui_millis();
            snprintf(m->status, sizeof(m->status), "[%s] %d Hz %d ch (%d-bit)",
                     m->fmt, m->ainfo.sample_rate, m->ainfo.channels, m->ainfo.bits);
            return;
        }
    }

    /* Fall back to Still Image (PNG, JPG, GIF, WebP, BMP, TGA, HDR, PSD, QOI, PNM) */
    ipo_anim_t anim = {0};
    if (ipo_img_load_file(path, &m->imgf, NULL, &anim, m->fmt, sizeof(m->fmt))) {
        if (anim.frame_count > 1) {
            ipo_anim_free(&anim);
            m->vid = ipo_vid_open(path, &m->vinfo);
            if (m->vid) {
                m->kind = IPO_MEDIA_ANIM;
                m->duration_ms = m->vinfo.duration_ms;
                m->have_vframe = ipo_vid_step_frame(m->vid, &m->cur_vpts_ms, &m->cur_vframe, NULL, NULL);
                m->playing = true; m->base_ms = 0u; m->wall_t0 = ui_millis();
                snprintf(m->status, sizeof(m->status), "[%s] %dx%d %u frames",
                         m->fmt, m->vinfo.width, m->vinfo.height, (unsigned)m->vinfo.frame_count);
                return;
            }
        }
        m->kind = IPO_MEDIA_IMAGE;
        m->has_imgf = true;
        snprintf(m->status, sizeof(m->status), "[%s] %dx%d RGBA+", m->fmt, m->imgf.w, m->imgf.h);
        return;
    }
    snprintf(m->status, sizeof(m->status), "Failed to open: %s", path);
}

static void step_playback(player_app_t *m) {
    if (!m->playing) return;
    uint32_t now = ui_millis();
    m->play_ms = m->base_ms + (uint32_t)((float)(now - m->wall_t0) * m->speed);

    if (m->aud) {
        pump_audio_output(m);
        m->play_ms = ipo_aud_tell_ms(m->aud);
        return;
    }

    if (m->vid && !m->vinfo.unsupported_codec) {
        if (m->vinfo.has_audio) pump_audio_output(m);

        /* Advance frames smoothly, drop late decoded frames safely so UI FPS never collapses */
        int steps = 0;
        while (steps < 6 && (!m->have_vframe || m->cur_vpts_ms <= m->play_ms)) {
            uint32_t npts = 0u;
            const uint32_t *nptr = NULL;
            if (!ipo_vid_step_frame(m->vid, &npts, &nptr, NULL, NULL)) {
                if (m->loop) {
                    seek_media_ms(m, 0u);
                } else {
                    m->playing = false;
                }
                break;
            }
            m->cur_vpts_ms = npts;
            m->cur_vframe = nptr;
            m->have_vframe = true;
            steps++;
            if (m->cur_vpts_ms > m->play_ms) break;
        }
    }
}

static void fmt_tc(char *out, size_t cap, uint32_t ms) {
    uint32_t s = ms / 1000u;
    snprintf(out, cap, "%02u:%02u:%02u", (unsigned)(s / 3600u), (unsigned)((s / 60u) % 60u), (unsigned)(s % 60u));
}

static void draw_player_ui(ipo_app_win_t *a, player_app_t *m) {
    ui_rect(a, 0, 0, a->w, a->h, UIC_BG);

    /* Top Bar */
    ui_rect(a, 0, 0, a->w, 36, UIC_TOOLBAR);
    ui_rect(a, 0, 36, a->w, 1, UIC_BORDER);
    ui_draw_btn(a, 8,   6, 82, 24, UI_TR("player.open", "Open"), false, true);
    ui_draw_btn(a, 96,  6, 86, 24, m->bg_mode == 0 ? "BG:Grid" : (m->bg_mode == 1 ? "BG:Black" : "BG:White"),
                false, false);
    ui_draw_btn(a, 188, 6, 48, 24, "Fit", m->zoom <= 0.0f, false);
    ui_draw_btn(a, 240, 6, 42, 24, "1:1", m->zoom == 1.0f, false);
    if (m->kind == IPO_MEDIA_IMAGE) {
        ui_draw_btn(a, 286, 6, 36, 24, "EV-", false, false);
        ui_draw_btn(a, 326, 6, 36, 24, "EV+", false, false);
    }
    char rbuf[64];
    snprintf(rbuf, sizeof(rbuf), "%s | %u FPS", m->fmt[0] ? m->fmt : "Media", (unsigned)a->fps_val);
    ui_text_maxw(a, 374, 10, a->w - 382, rbuf, UIC_GREEN);

    /* Viewport */
    int vx = 0, vy = 37, vw = a->w, vh = a->h - 37 - 60;
    ui_rect(a, vx, vy, vw, vh, UIC_CANVAS_BG);

    if (m->kind == IPO_MEDIA_IMAGE && m->has_imgf) {
        ipo_blit_imgf_scaled(a->fb, a->w, a->h, vx, vy, vw, vh,
                             &m->imgf, m->exposure, m->bg_mode, m->pan_x, m->pan_y, m->zoom);
    } else if ((m->kind == IPO_MEDIA_VIDEO || m->kind == IPO_MEDIA_ANIM) && m->have_vframe && m->cur_vframe) {
        ipo_blit_argb_scaled(a->fb, a->w, a->h, vx, vy, vw, vh,
                             m->cur_vframe, m->vinfo.width, m->vinfo.height,
                             m->vinfo.has_alpha, m->bg_mode, 14, m->pan_x, m->pan_y, m->zoom);
    } else if (m->kind == IPO_MEDIA_AUDIO) {
        /* Crisp Real-Time Audio Waveform & Spectrum Scope */
        ui_text_maxw(a, 28, vy + 24, vw - 56, ui_path_basename(m->path ? m->path : ""), UIC_ACCENT_HI);
        ui_text_maxw(a, 28, vy + 46, vw - 56, m->status, UIC_TEXT_DIM);

        int sx0 = 40, sx1 = a->w - 40, sy_mid = vy + vh / 2;
        ui_frame(a, sx0, vy + 80, sx1 - sx0, vh - 120, 0xFF0A0D12u, UIC_BORDER);
        ui_rect(a, sx0 + 2, sy_mid, sx1 - sx0 - 4, 1, UIC_BORDER);

        int bars = 48;
        int bw = (sx1 - sx0 - 40) / bars;
        if (bw < 4) bw = 4;
        for (int i = 0; i < bars; i++) {
            int s = (int)m->vis_pcm[(i * 2) % 128];
            int amp = (s < 0 ? -s : s) * (vh / 3) / 32768;
            if (amp < 4) amp = 4;
            int bx = sx0 + 20 + i * bw;
            ui_rect(a, bx, sy_mid - amp, bw - 2, amp * 2,
                    (i & 1) ? UIC_ACCENT : UIC_GREEN);
        }
    } else {
        ui_text(a, vw / 2 - 190, vy + vh / 2 - 20,
                "Click [Open] or pass a file: Photo / Video / Audio", UIC_TEXT_DIM);
        ui_text(a, vw / 2 - 190, vy + vh / 2 + 4,
                "PNG RGBA, JPG, GIF, WebP, HDR, TGA, AVI, Y4M, FLC, WAV, AIFF, AAC, MP4", UIC_TEXT_MUTED);
    }

    /* Bottom Transport + Seekbar */
    int by = a->h - 60;
    ui_rect(a, 0, by, a->w, 60, UIC_TOOLBAR);
    ui_rect(a, 0, by, a->w, 1, UIC_BORDER);

    float frac = (m->duration_ms > 0) ? ((float)m->play_ms / (float)m->duration_ms) : 0.0f;
    char tcur[16], tdur[16], tline[40];
    fmt_tc(tcur, sizeof(tcur), m->play_ms);
    fmt_tc(tdur, sizeof(tdur), m->duration_ms);
    snprintf(tline, sizeof(tline), "%s / %s", tcur, tdur);
    ui_draw_slider(a, 10, by + 6, a->w - 20, 18, frac, UIC_ACCENT, tline);

    ui_draw_btn(a, 10,  by + 30, 74, 24, m->playing ? UI_TR("player.pause", "Pause") : UI_TR("player.play", "Play"), m->playing, true);
    ui_draw_btn(a, 88,  by + 30, 56, 24, UI_TR("player.stop", "Stop"), false, false);
    ui_draw_btn(a, 148, by + 30, 58, 24, "Step >", false, false);
    ui_draw_btn(a, 210, by + 30, 62, 24, m->loop ? "Loop+" : "Loop-", m->loop, false);
    char spdb[16]; snprintf(spdb, sizeof(spdb), "%.1fx", m->speed);
    ui_draw_btn(a, 276, by + 30, 52, 24, spdb, false, false);
    ui_draw_btn(a, 332, by + 30, 58, 24, m->muted ? "Mute" : "Audio+", !m->muted, false);
    ui_text_maxw(a, 398, by + 34, a->w - 406, m->status, UIC_TEXT_DIM);

    ui_fdlg_draw(a, &m->fdlg);
}

int main(int argc, char **argv) {
    ui_loc_load();
    ipo_app_win_t *a = ui_win_create(UI_TR("player.win", "PrismPlay - Media Player (Photo / Video / Audio)"), 960, 580);
    if (!a) { ui_loc_free(); return 1; }

    player_app_t *m = (player_app_t *)calloc(1, sizeof(player_app_t));
    if (!m) { ui_win_destroy(a); ui_loc_free(); return 1; }
    m->volume = 0.85f;
    m->speed = 1.0f;
    m->exposure = 1.0f;
    m->loop = true;

    if (argc >= 2 && argv[1] && argv[1][0]) {
        snprintf(m->status, sizeof(m->status), "Loading %s...", ui_path_basename(argv[1]));
        draw_player_ui(a, m);
        ui_win_present(a);
        open_media_file(m, argv[1]);
        draw_player_ui(a, m);
        ui_win_present(a);
    }

    ui_event_t evs[32];
    while (a->running) {
        int nev = ui_win_poll(a, evs, 32);
        for (int i = 0; i < nev; i++) {
            ui_event_t *e = &evs[i];
            if (e->type == UIEV_QUIT) { a->running = false; break; }
            if (ui_fdlg_event(a, &m->fdlg, e)) {
                if (m->fdlg.accepted) {
                    m->fdlg.accepted = false;
                    snprintf(m->status, sizeof(m->status), "Loading %s...", ui_path_basename(m->fdlg.result_path));
                    draw_player_ui(a, m);
                    ui_win_present(a);
                    open_media_file(m, m->fdlg.result_path);
                }
                continue;
            }
            if (e->type == UIEV_KEY_DOWN) {
                if (e->key == UIK_SPACE) {
                    m->playing = !m->playing;
                    m->base_ms = m->play_ms; m->wall_t0 = ui_millis();
                    if (m->audio_open) ipo_audio_pause(m->ahandle, !m->playing);
                } else if (e->ch == 't' || e->ch == 'T') {
                    m->bg_mode = (m->bg_mode + 1) % 3;
                } else if (e->ch == 'm' || e->ch == 'M') {
                    m->muted = !m->muted;
                    if (m->audio_open) ipo_audio_set_volume(m->ahandle, m->muted ? 0.0f : m->volume);
                } else if (e->ch == 'l' || e->ch == 'L') {
                    m->loop = !m->loop;
                } else if (e->key == UIK_LEFT) {
                    uint32_t t = (m->play_ms > 5000u) ? (m->play_ms - 5000u) : 0u;
                    seek_media_ms(m, t);
                } else if (e->key == UIK_RIGHT) {
                    seek_media_ms(m, m->play_ms + 5000u);
                } else if (e->ctrl && (e->ch == 'o' || e->ch == 'O')) {
                    ui_fdlg_open(&m->fdlg, false, "/home/user", "", "");
                }
            } else if (e->type == UIEV_MOUSE_WHEEL) {
                if (m->zoom <= 0.0f) m->zoom = 1.0f;
                m->zoom *= (e->dz > 0) ? 1.15f : 0.87f;
                if (m->zoom < 0.08f) m->zoom = 0.08f;
                if (m->zoom > 10.0f) m->zoom = 10.0f;
            } else if (e->type == UIEV_MOUSE_DOWN && e->button == 1) {
                if (e->y < 36) {
                    if (ui_in_rect(e->x, e->y, 8, 6, 82, 24)) ui_fdlg_open(&m->fdlg, false, "/home/user", "", "");
                    else if (ui_in_rect(e->x, e->y, 96, 6, 86, 24)) m->bg_mode = (m->bg_mode + 1) % 3;
                    else if (ui_in_rect(e->x, e->y, 188, 6, 48, 24)) { m->zoom = 0.0f; m->pan_x = m->pan_y = 0; }
                    else if (ui_in_rect(e->x, e->y, 240, 6, 42, 24)) { m->zoom = 1.0f; m->pan_x = m->pan_y = 0; }
                    else if (m->kind == IPO_MEDIA_IMAGE && ui_in_rect(e->x, e->y, 286, 6, 36, 24)) m->exposure *= 0.7f;
                    else if (m->kind == IPO_MEDIA_IMAGE && ui_in_rect(e->x, e->y, 326, 6, 36, 24)) m->exposure *= 1.4f;
                } else if (e->y >= a->h - 60) {
                    int by = a->h - 60;
                    if (ui_in_rect(e->x, e->y, 10, by + 6, a->w - 20, 18) && m->duration_ms > 0) {
                        float f = (float)(e->x - 10) / (float)(a->w - 20);
                        if (f < 0.0f) f = 0.0f;
                        if (f > 1.0f) f = 1.0f;
                        seek_media_ms(m, (uint32_t)(f * (float)m->duration_ms));
                    } else if (ui_in_rect(e->x, e->y, 10, by + 30, 74, 24)) {
                        m->playing = !m->playing;
                        m->base_ms = m->play_ms; m->wall_t0 = ui_millis();
                        if (m->audio_open) ipo_audio_pause(m->ahandle, !m->playing);
                    } else if (ui_in_rect(e->x, e->y, 88, by + 30, 56, 24)) {
                        m->playing = false; seek_media_ms(m, 0u);
                    } else if (ui_in_rect(e->x, e->y, 148, by + 30, 58, 24) && m->vid) {
                        m->playing = false;
                        m->have_vframe = ipo_vid_step_frame(m->vid, &m->cur_vpts_ms, &m->cur_vframe, NULL, NULL);
                        m->play_ms = m->cur_vpts_ms;
                    } else if (ui_in_rect(e->x, e->y, 210, by + 30, 62, 24)) {
                        m->loop = !m->loop;
                    } else if (ui_in_rect(e->x, e->y, 276, by + 30, 52, 24)) {
                        m->speed = (m->speed < 0.8f) ? 1.0f : (m->speed < 1.3f) ? 1.5f : (m->speed < 1.8f) ? 2.0f : 0.5f;
                        m->base_ms = m->play_ms; m->wall_t0 = ui_millis();
                    } else if (ui_in_rect(e->x, e->y, 332, by + 30, 58, 24)) {
                        m->muted = !m->muted;
                        if (m->audio_open) ipo_audio_set_volume(m->ahandle, m->muted ? 0.0f : m->volume);
                    }
                } else {
                    m->panning = true; m->pan_mx0 = e->x; m->pan_my0 = e->y;
                    m->pan_ox0 = m->pan_x; m->pan_oy0 = m->pan_y;
                }
            } else if (e->type == UIEV_MOUSE_MOVE && m->panning) {
                m->pan_x = m->pan_ox0 + (e->x - m->pan_mx0);
                m->pan_y = m->pan_oy0 + (e->y - m->pan_my0);
            } else if (e->type == UIEV_MOUSE_UP) {
                m->panning = false;
            }
        }

        step_playback(m);
        draw_player_ui(a, m);
        ui_win_present(a);
        ui_yield();
    }

    close_media(m);
    free(m->path);
    ui_fdlg_free(&m->fdlg);
    free(m);
    ui_loc_free();
    ui_win_destroy(a);
    return 0;
}
