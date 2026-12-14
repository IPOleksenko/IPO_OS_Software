#include "ipo_app_ui.h"
#include "ipo_media.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    TRK_V1 = 0, /* Main Video / Photo track */
    TRK_V2 = 1, /* Overlay / PNG RGBA / Title track */
    TRK_A1 = 2  /* Audio track */
};

enum {
    CK_VIDEO = 0,
    CK_IMAGE = 1,
    CK_TITLE = 2,
    CK_AUDIO = 3
};

typedef struct {
    bool              used;
    int               track;      /* Track index 0..track_count-1 */
    int               kind;       /* CK_* */
    char             *path;
    char             *label;
    uint32_t          start_ms;
    uint32_t          dur_ms;
    uint32_t          src_in_ms;
    float             opacity;    /* 0..1 */
    float             fade_in_s;  /* 0..3 */
    float             fade_out_s; /* 0..3 */
    float             bright;     /* -0.4..0.4 */
    float             volume;     /* 0..2 */
    int               ox, oy;     /* Overlay offset / scale */
    float             scale;
    /* Cached source data */
    ipo_img8_t        img;
    ipo_vid_stream_t *vid;
    ipo_vid_info_t    vinfo;
    uint32_t          last_vpos_ms;
    const uint32_t   *last_vframe;
    ipo_aud_buf_t     aud;
} vclip_t;

typedef struct {
    int       proj_w, proj_h, proj_fps;
    uint32_t *comp_argb;

    vclip_t  *clips;
    int       clip_count, clip_cap;
    int       sel_clip;

    bool     *track_is_audio;
    int       track_count, track_cap;
    int       track_scroll;
    int       sel_track;

    uint32_t  playhead_ms;
    uint32_t  timeline_ms;
    bool      playing;
    uint32_t  play_base_ms, play_wall_ms;
    int       bg_mode;

    /* Live Audio output during preview */
    ipo_audio_handle_t ahandle;
    bool               audio_open;
    uint32_t           aud_cursor_ms;

    ui_file_dlg_t fdlg;
    int           dlg_mode; /* 0=none, 1=add_v1, 2=add_v2, 3=add_a1, 4=export */
    int           drag_slider;
    bool          drag_ruler;
    char          status[112];
} vedit_app_t;

static inline float cf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void free_clip(vclip_t *c) {
    if (!c->used) return;
    free(c->path); c->path = NULL;
    free(c->label); c->label = NULL;
    ipo_img8_free(&c->img);
    if (c->vid) ipo_vid_close(c->vid);
    ipo_aud_buf_free(&c->aud);
    memset(c, 0, sizeof(*c));
}

static int add_track(vedit_app_t *ve, bool is_audio) {
    if (ve->track_count >= ve->track_cap) {
        int ncap = ve->track_cap > 0 ? ve->track_cap * 2 : 8;
        bool *na = (bool *)realloc(ve->track_is_audio, (size_t)ncap * sizeof(bool));
        if (!na) return -1;
        ve->track_is_audio = na;
        ve->track_cap = ncap;
    }
    int idx = ve->track_count++;
    ve->track_is_audio[idx] = is_audio;
    return idx;
}

static void recompute_timeline_len(vedit_app_t *ve) {
    uint32_t mx = 10000u;
    for (int i = 0; i < ve->clip_count; i++) {
        if (!ve->clips[i].used) continue;
        uint32_t end = ve->clips[i].start_ms + ve->clips[i].dur_ms;
        if (end > mx) mx = end;
    }
    ve->timeline_ms = mx;
}

static uint32_t track_end_ms(const vedit_app_t *ve, int track) {
    uint32_t end = 0u;
    for (int i = 0; i < ve->clip_count; i++) {
        if (!ve->clips[i].used || ve->clips[i].track != track) continue;
        uint32_t e = ve->clips[i].start_ms + ve->clips[i].dur_ms;
        if (e > end) end = e;
    }
    return end;
}

static int alloc_clip(vedit_app_t *ve) {
    for (int i = 0; i < ve->clip_count; i++) {
        if (!ve->clips[i].used) {
            memset(&ve->clips[i], 0, sizeof(vclip_t));
            ve->clips[i].used = true;
            ve->clips[i].opacity = 1.0f;
            ve->clips[i].volume = 1.0f;
            ve->clips[i].scale = 1.0f;
            return i;
        }
    }
    if (ve->clip_count >= ve->clip_cap) {
        int ncap = ve->clip_cap > 0 ? ve->clip_cap * 2 : 32;
        vclip_t *nc = (vclip_t *)realloc(ve->clips, (size_t)ncap * sizeof(vclip_t));
        if (!nc) return -1;
        ve->clips = nc;
        ve->clip_cap = ncap;
    }
    int idx = ve->clip_count++;
    memset(&ve->clips[idx], 0, sizeof(vclip_t));
    ve->clips[idx].used = true;
    ve->clips[idx].opacity = 1.0f;
    ve->clips[idx].volume = 1.0f;
    ve->clips[idx].scale = 1.0f;
    return idx;
}

static void add_title_clip(vedit_app_t *ve, const char *txt) {
    int idx = alloc_clip(ve);
    if (idx < 0) return;
    int tr = (ve->sel_track >= 0 && ve->sel_track < ve->track_count &&
              !ve->track_is_audio[ve->sel_track]) ? ve->sel_track : TRK_V2;
    vclip_t *c = &ve->clips[idx];
    c->track = tr;
    c->kind = CK_TITLE;
    (void)ui_str_set(&c->label, txt && txt[0] ? txt : "FrameCut Title");
    c->start_ms = ve->playhead_ms;
    c->dur_ms = 4000u;
    c->fade_in_s = 0.4f;
    c->fade_out_s = 0.4f;
    ve->sel_clip = idx;
    recompute_timeline_len(ve);
    snprintf(ve->status, sizeof(ve->status), "Added title \"%s\" on T%d", c->label ? c->label : "", tr + 1);
}

static void add_file_clip(vedit_app_t *ve, int track, const char *path) {
    int idx = alloc_clip(ve);
    if (idx < 0) { ui_strlcpy(ve->status, UI_TR("st_oom", "Out of memory"), sizeof(ve->status)); return; }
    if (track < 0 || track >= ve->track_count) track = TRK_V1;
    vclip_t *c = &ve->clips[idx];
    c->track = track;
    (void)ui_str_set(&c->path, path);
    (void)ui_str_set(&c->label, ui_path_basename(path));

    ipo_media_kind_t mk = ipo_media_sniff(path);
    if (ve->track_is_audio[track] || mk == IPO_MEDIA_AUDIO) {
        if (!ve->track_is_audio[track]) {
            int atr = -1;
            for (int t = 0; t < ve->track_count; t++) {
                if (ve->track_is_audio[t]) { atr = t; break; }
            }
            if (atr < 0) atr = add_track(ve, true);
            if (atr < 0) atr = TRK_A1;
            track = atr;
        }
        c->track = track;
        c->start_ms = track_end_ms(ve, track);
        c->kind = CK_AUDIO;
        if (!ipo_aud_buf_load(path, 0u, &c->aud)) {
            free_clip(c);
            ui_strlcpy(ve->status, UI_TR("ve_err_aud", "Failed to load audio"), sizeof(ve->status));
            return;
        }
        c->dur_ms = (c->aud.sample_rate > 0)
                  ? (uint32_t)((c->aud.frames * 1000ULL) / (uint64_t)c->aud.sample_rate) : 5000u;
    } else if (mk == IPO_MEDIA_VIDEO || mk == IPO_MEDIA_ANIM) {
        c->start_ms = track_end_ms(ve, track);
        c->kind = CK_VIDEO;
        c->vid = ipo_vid_open(path, &c->vinfo);
        if (!c->vid || c->vinfo.unsupported_codec) {
            free_clip(c);
            ui_strlcpy(ve->status, UI_TR("ve_err_vid", "Unsupported video codec"), sizeof(ve->status));
            return;
        }
        c->dur_ms = c->vinfo.duration_ms > 0 ? c->vinfo.duration_ms : 4000u;
        (void)ipo_vid_step_frame(c->vid, &c->last_vpos_ms, &c->last_vframe, NULL, NULL);
    } else {
        c->start_ms = track_end_ms(ve, track);
        c->kind = CK_IMAGE;
        if (!ipo_img_load_file(path, NULL, &c->img, NULL, NULL, 0u) || !c->img.argb) {
            free_clip(c);
            ui_strlcpy(ve->status, UI_TR("ve_err_img", "Failed to load image"), sizeof(ve->status));
            return;
        }
        c->dur_ms = 4000u;
    }
    ve->sel_clip = idx;
    recompute_timeline_len(ve);
    snprintf(ve->status, sizeof(ve->status), "Added clip [%s] (%u ms)", c->label, (unsigned)c->dur_ms);
}

static const uint32_t *sample_clip_frame(vclip_t *c, uint32_t timeline_ms, int *ow, int *oh) {
    if (c->kind == CK_IMAGE) {
        *ow = c->img.w; *oh = c->img.h;
        return c->img.argb;
    }
    if (c->kind == CK_VIDEO && c->vid) {
        uint32_t local_ms = (timeline_ms - c->start_ms) + c->src_in_ms;
        if (local_ms < c->last_vpos_ms || local_ms > c->last_vpos_ms + 300u) {
            ipo_vid_seek_ms(c->vid, local_ms);
            (void)ipo_vid_step_frame(c->vid, &c->last_vpos_ms, &c->last_vframe, NULL, NULL);
        } else {
            int safety = 0;
            while (safety < 8 && c->last_vpos_ms + 25u < local_ms) {
                uint32_t np = 0u; const uint32_t *nf = NULL;
                if (!ipo_vid_step_frame(c->vid, &np, &nf, NULL, NULL)) break;
                c->last_vpos_ms = np; c->last_vframe = nf;
                safety++;
            }
        }
        *ow = c->vinfo.width; *oh = c->vinfo.height;
        return c->last_vframe;
    }
    return NULL;
}

static void render_composition_at(vedit_app_t *ve, uint32_t ms) {
    int pw = ve->proj_w, ph = ve->proj_h;
    size_t npx = (size_t)pw * (size_t)ph;
    for (size_t i = 0; i < npx; i++) ve->comp_argb[i] = 0xFF000000u;

    for (int tr = 0; tr < ve->track_count; tr++) {
        if (ve->track_is_audio && ve->track_is_audio[tr]) continue;
        for (int ci = 0; ci < ve->clip_count; ci++) {
            vclip_t *c = &ve->clips[ci];
            if (!c->used || c->track != tr) continue;
            if (ms < c->start_ms || ms >= c->start_ms + c->dur_ms) continue;

            float op = c->opacity;
            float el_s = (float)(ms - c->start_ms) / 1000.0f;
            float rem_s = (float)(c->start_ms + c->dur_ms - ms) / 1000.0f;
            if (c->fade_in_s > 0.01f && el_s < c->fade_in_s) op *= (el_s / c->fade_in_s);
            if (c->fade_out_s > 0.01f && rem_s < c->fade_out_s) op *= (rem_s / c->fade_out_s);
            op = cf(op, 0.0f, 1.0f);
            if (op <= 0.005f) continue;

            if (c->kind == CK_TITLE) {
                int cols = ui_text_cols(c->label);
                int scale = 2;
                int tx = (pw - cols * 8 * scale) / 2 + c->ox;
                int ty = ph - 72 + c->oy;
                uint8_t a8 = (uint8_t)(op * 255.0f);
                uint32_t col = ((uint32_t)a8 << 24) | 0x00F8FAFCu;
                ui_rect_clip(ve->comp_argb, pw, ph, tx - 14, ty - 8, cols * 8 * scale + 28, 44,
                             0xFF101826u, 0, 0, pw, ph);
                ui_text_clip(ve->comp_argb, pw, ph, tx, ty, c->label, col, scale, 0, 0, pw, ph);
                continue;
            }

            int sw = 0, sh = 0;
            const uint32_t *src = sample_clip_frame(c, ms, &sw, &sh);
            if (!src || sw <= 0 || sh <= 0) continue;

            float sx_f = (float)pw / (float)sw, sy_f = (float)ph / (float)sh;
            float sc = (sx_f < sy_f ? sx_f : sy_f) * c->scale;
            int dw = (int)((float)sw * sc + 0.5f), dh = (int)((float)sh * sc + 0.5f);
            if (dw < 1 || dh < 1) continue;
            int ox = (pw - dw) / 2 + c->ox, oy = (ph - dh) / 2 + c->oy;
            int br = (int)(c->bright * 255.0f);
            int op_256 = (int)(op * 256.0f + 0.5f);
            if (op_256 > 256) op_256 = 256;

            for (int dy = 0; dy < dh; dy++) {
                int py = oy + dy; if (py < 0 || py >= ph) continue;
                int sy = (dy * sh) / dh;
                const uint32_t *srow = src + (size_t)sy * (size_t)sw;
                uint32_t *drow = ve->comp_argb + (size_t)py * (size_t)pw;
                if (br == 0 && op_256 >= 255) {
                    for (int dx = 0; dx < dw; dx++) {
                        int px = ox + dx; if (px < 0 || px >= pw) continue;
                        uint32_t sp = srow[(dx * sw) / dw];
                        uint8_t sa = (uint8_t)(sp >> 24);
                        if (sa == 255u) drow[px] = sp;
                        else if (sa != 0u) drow[px] = ui_blend_over(drow[px], (uint8_t)(sp >> 16), (uint8_t)(sp >> 8), (uint8_t)sp, sa);
                    }
                } else {
                    for (int dx = 0; dx < dw; dx++) {
                        int px = ox + dx; if (px < 0 || px >= pw) continue;
                        uint32_t sp = srow[(dx * sw) / dw];
                        uint8_t sa = (uint8_t)((((sp >> 24) & 255u) * (uint32_t)op_256) >> 8);
                        if (sa == 0u) continue;
                        int r = (int)((sp >> 16) & 255u) + br;
                        int g = (int)((sp >>  8) & 255u) + br;
                        int b = (int)(sp & 255u) + br;
                        if (r < 0) r = 0; else if (r > 255) r = 255;
                        if (g < 0) g = 0; else if (g > 255) g = 255;
                        if (b < 0) b = 0; else if (b > 255) b = 255;
                        drow[px] = ui_blend_over(drow[px], (uint8_t)r, (uint8_t)g, (uint8_t)b, sa);
                    }
                }
            }
        }
    }
}

static void mix_audio_window(vedit_app_t *ve, uint32_t ms0, int rate, int frames, int16_t *out_lr) {
    memset(out_lr, 0, (size_t)frames * 2u * sizeof(int16_t));
    for (int f = 0; f < frames; f++) {
        uint32_t tms = ms0 + (uint32_t)(((uint64_t)f * 1000ULL) / (uint64_t)rate);
        float mix_l = 0.0f, mix_r = 0.0f;
        for (int ci = 0; ci < ve->clip_count; ci++) {
            const vclip_t *c = &ve->clips[ci];
            if (!c->used || c->kind != CK_AUDIO || !c->aud.pcm) continue;
            if (tms < c->start_ms || tms >= c->start_ms + c->dur_ms) continue;
            uint32_t off_ms = (tms - c->start_ms) + c->src_in_ms;
            size_t si = (size_t)(((uint64_t)off_ms * (uint64_t)c->aud.sample_rate) / 1000ULL);
            if (si < c->aud.frames) {
                float vol = c->volume;
                float el_s = (float)(tms - c->start_ms) / 1000.0f;
                float rem_s = (float)(c->start_ms + c->dur_ms - tms) / 1000.0f;
                if (c->fade_in_s > 0.01f && el_s < c->fade_in_s) vol *= (el_s / c->fade_in_s);
                if (c->fade_out_s > 0.01f && rem_s < c->fade_out_s) vol *= (rem_s / c->fade_out_s);
                mix_l += c->aud.pcm[si * 2 + 0] * vol;
                mix_r += c->aud.pcm[si * 2 + 1] * vol;
            }
        }
        if (mix_l > 1.0f) mix_l = 1.0f;
        if (mix_l < -1.0f) mix_l = -1.0f;
        if (mix_r > 1.0f) mix_r = 1.0f;
        if (mix_r < -1.0f) mix_r = -1.0f;
        out_lr[f * 2 + 0] = (int16_t)(mix_l * 32767.0f);
        out_lr[f * 2 + 1] = (int16_t)(mix_r * 32767.0f);
    }
}

static void draw_vedit_ui(ipo_app_win_t *a, vedit_app_t *ve);

static void export_timeline_avi(ipo_app_win_t *a, vedit_app_t *ve, const char *path) {
    uint32_t max_end = 0u;
    bool any_audio = false;
    for (int i = 0; i < ve->clip_count; i++) {
        if (!ve->clips[i].used) continue;
        uint32_t e = ve->clips[i].start_ms + ve->clips[i].dur_ms;
        if (e > max_end) max_end = e;
        if (ve->clips[i].kind == CK_AUDIO) any_audio = true;
    }
    if (max_end == 0u) { ui_strlcpy(ve->status, UI_TR("ve_empty_tl", "Timeline is empty!"), sizeof(ve->status)); return; }

    int fps = ve->proj_fps;
    int arate = any_audio ? 22050 : 0;
    ipo_avi_writer_t *aw = ipo_avi_writer_open(path, ve->proj_w, ve->proj_h, fps,
                                               true, false, arate, any_audio ? 2 : 0);
    if (!aw) { ui_strlcpy(ve->status, UI_TR("ve_err_avi", "Failed to create AVI file"), sizeof(ve->status)); return; }

    uint32_t total_f = (max_end * (uint32_t)fps) / 1000u;
    if (total_f < 1u) total_f = 1u;
    int spf = any_audio ? (arate / fps) : 0;
    int16_t *pcm = any_audio ? (int16_t *)malloc((size_t)spf * 2u * sizeof(int16_t)) : NULL;
    uint32_t saved_ph = ve->playhead_ms;
    bool canceled = false;

    for (uint32_t f = 0; f < total_f && !canceled; f++) {
        uint32_t ms = (f * 1000u) / (uint32_t)fps;
        render_composition_at(ve, ms);
        (void)ipo_avi_writer_add_video(aw, ve->comp_argb);
        if (any_audio && pcm) {
            mix_audio_window(ve, ms, arate, spf, pcm);
            (void)ipo_avi_writer_add_audio(aw, pcm, spf);
        }
        if ((f & 7u) == 0u || f + 1u == total_f) {
            ve->playhead_ms = ms;
            snprintf(ve->status, sizeof(ve->status), "Exporting AVI: %u / %u frames...",
                     (unsigned)(f + 1u), (unsigned)total_f);
            draw_vedit_ui(a, ve);
            ui_win_present(a);
            ui_event_t evs[16];
            int nev = ui_win_poll(a, evs, 16);
            for (int i = 0; i < nev; i++) {
                if (evs[i].type == UIEV_QUIT) { a->running = false; canceled = true; break; }
                if (evs[i].type == UIEV_KEY_DOWN && evs[i].key == UIK_ESC) { canceled = true; break; }
            }
        }
    }
    free(pcm);
    ipo_avi_writer_close(aw);
    ve->playhead_ms = saved_ph;
    if (canceled) snprintf(ve->status, sizeof(ve->status), "Export canceled: %s", ui_path_basename(path));
    else snprintf(ve->status, sizeof(ve->status), "Export ready: %s (%u frames)", path, (unsigned)total_f);
}

static void split_selected_at_playhead(vedit_app_t *ve) {
    if (ve->sel_clip < 0 || ve->sel_clip >= ve->clip_count || !ve->clips[ve->sel_clip].used) return;
    {
        vclip_t *chk = &ve->clips[ve->sel_clip];
        if (ve->playhead_ms <= chk->start_ms + 100u || ve->playhead_ms + 100u >= chk->start_ms + chk->dur_ms) return;
    }
    int ni = alloc_clip(ve);
    if (ni < 0) return;

    /* Refetch c after alloc_clip since realloc may relocate ve->clips */
    vclip_t *c = &ve->clips[ve->sel_clip];
    uint32_t left_dur = ve->playhead_ms - c->start_ms;
    vclip_t *r = &ve->clips[ni];
    r->track = c->track;
    r->kind = c->kind;
    (void)ui_str_set(&r->path, c->path ? c->path : "");
    (void)ui_str_set(&r->label, c->label ? c->label : "");
    r->start_ms = ve->playhead_ms;
    r->dur_ms = c->dur_ms - left_dur;
    r->src_in_ms = c->src_in_ms + left_dur;
    r->opacity = c->opacity; r->volume = c->volume; r->bright = c->bright;
    r->ox = c->ox; r->oy = c->oy; r->scale = c->scale;

    if (c->kind == CK_IMAGE && c->img.argb) {
        size_t bytes = (size_t)c->img.w * (size_t)c->img.h * 4u;
        r->img.w = c->img.w; r->img.h = c->img.h;
        r->img.argb = (uint32_t *)malloc(bytes);
        if (r->img.argb) memcpy(r->img.argb, c->img.argb, bytes);
    } else if (c->kind == CK_VIDEO && c->path && c->path[0]) {
        r->vid = ipo_vid_open(c->path, &r->vinfo);
    } else if (c->kind == CK_AUDIO && c->aud.pcm) {
        size_t bytes = c->aud.frames * 2u * sizeof(float);
        r->aud.sample_rate = c->aud.sample_rate; r->aud.channels = 2; r->aud.frames = c->aud.frames;
        r->aud.pcm = (float *)malloc(bytes);
        if (r->aud.pcm) memcpy(r->aud.pcm, c->aud.pcm, bytes);
    }
    c->dur_ms = left_dur;
    ui_strlcpy(ve->status, UI_TR("ve_split_ok", "Clip split at playhead"), sizeof(ve->status));
}

static void draw_vedit_ui(ipo_app_win_t *a, vedit_app_t *ve) {
    ui_rect(a, 0, 0, a->w, a->h, UIC_BG);

    /* Top Bar */
    ui_rect(a, 0, 0, a->w, 36, UIC_TOOLBAR);
    ui_rect(a, 0, 36, a->w, 1, UIC_BORDER);
    ui_draw_btn(a, 8,   6, 68, 24, UI_TR("ve_btn_v1", "+Vid V"), false, false);
    ui_draw_btn(a, 80,  6, 68, 24, UI_TR("ve_btn_v2", "+Ovl V"), false, false);
    ui_draw_btn(a, 152, 6, 64, 24, UI_TR("ve_btn_tit", "+Title"), false, false);
    ui_draw_btn(a, 220, 6, 68, 24, UI_TR("ve_btn_aud", "+Audio"), false, false);
    ui_draw_btn(a, 294, 6, 68, 24, ve->playing ? UI_TR("btn_pause", "Pause") : UI_TR("btn_play", "Play"), ve->playing, true);
    ui_draw_btn(a, 366, 6, 58, 24, UI_TR("ve_btn_split", "Split"), false, false);
    ui_draw_btn(a, 428, 6, 66, 24, UI_TR("btn_delete", "Delete"), false, false);
    ui_draw_btn(a, 500, 6, 96, 24, UI_TR("ve_btn_exp", "Export .avi"), false, true);
    ui_draw_btn(a, 602, 6, 58, 24, "+TrkV", false, false);
    ui_draw_btn(a, 664, 6, 58, 24, "+TrkA", false, false);
    ui_draw_btn(a, 728, 6, 26, 24, "^", false, false);
    ui_draw_btn(a, 758, 6, 26, 24, "v", false, false);

    char fbuf[48];
    snprintf(fbuf, sizeof(fbuf), "%dT %uFPS", ve->track_count, (unsigned)a->fps_val);
    ui_text_maxw(a, a->w - 110, 10, 102, fbuf, UIC_GREEN);

    /* Monitor Preview + Right Inspector */
    int insp_w = 224;
    int tl_h = 196;
    int mon_w = a->w - insp_w, mon_h = a->h - 38 - tl_h - 24;
    if (mon_h < 140) mon_h = 140;

    render_composition_at(ve, ve->playhead_ms);
    ui_rect(a, 0, 37, mon_w, mon_h, UIC_CANVAS_BG);
    ipo_blit_argb_scaled(a->fb, a->w, a->h, 8, 42, mon_w - 16, mon_h - 10,
                         ve->comp_argb, ve->proj_w, ve->proj_h, false, 1, 12, 0, 0, 0.0f);

    /* Right Clip Inspector */
    int ix = mon_w;
    ui_rect(a, ix, 37, insp_w, mon_h, UIC_PANEL);
    ui_rect(a, ix, 37, 1, mon_h, UIC_BORDER);
    ui_text(a, ix + 10, 44, UI_TR("ve_insp", "CLIP INSPECTOR"), UIC_ACCENT_HI);
    vclip_t *sc = (ve->sel_clip >= 0 && ve->sel_clip < ve->clip_count && ve->clips[ve->sel_clip].used)
                ? &ve->clips[ve->sel_clip] : NULL;
    if (sc) {
        char buf[48];
        ui_text_maxw(a, ix + 10, 66, insp_w - 20, sc->label, UIC_TEXT);
        snprintf(buf, sizeof(buf), "Start: %.1fs | Dur: %.1fs", (float)sc->start_ms / 1000.0f, (float)sc->dur_ms / 1000.0f);
        ui_text_maxw(a, ix + 10, 86, insp_w - 20, buf, UIC_TEXT_DIM);

        ui_draw_btn(a, ix + 10,  110, 46, 22, "[-0.5", false, false);
        ui_draw_btn(a, ix + 60,  110, 46, 22, "+0.5]", false, false);
        ui_draw_btn(a, ix + 112, 110, 48, 22, "<< Nudge", false, false);
        ui_draw_btn(a, ix + 164, 110, 48, 22, "Nudge >>", false, false);

        snprintf(buf, sizeof(buf), "Opacity: %d%%", (int)(sc->opacity * 100.0f));
        ui_draw_slider(a, ix + 10, 142, insp_w - 20, 18, sc->opacity, UIC_ACCENT, buf);
        snprintf(buf, sizeof(buf), "Bright: %+.2f", sc->bright);
        ui_draw_slider(a, ix + 10, 166, insp_w - 20, 18, (sc->bright + 0.4f) / 0.8f, UIC_AMBER, buf);
        snprintf(buf, sizeof(buf), "Fade In: %.1fs", sc->fade_in_s);
        ui_draw_slider(a, ix + 10, 190, insp_w - 20, 18, sc->fade_in_s / 3.0f, UIC_ACCENT, buf);
        snprintf(buf, sizeof(buf), "Fade Out: %.1fs", sc->fade_out_s);
        ui_draw_slider(a, ix + 10, 214, insp_w - 20, 18, sc->fade_out_s / 3.0f, UIC_ACCENT, buf);
        snprintf(buf, sizeof(buf), "Volume: %d%%", (int)(sc->volume * 100.0f));
        ui_draw_slider(a, ix + 10, 238, insp_w - 20, 18, sc->volume * 0.5f, UIC_GREEN, buf);
        snprintf(buf, sizeof(buf), "Scale: %.2fx", sc->scale);
        ui_draw_slider(a, ix + 10, 262, insp_w - 20, 18, (sc->scale - 0.25f) / 1.75f, UIC_ACCENT, buf);
    } else {
        ui_text(a, ix + 10, 74, UI_TR("ve_sel_hint", "Select a clip below"), UIC_TEXT_MUTED);
    }

    /* Timeline Tracks Area */
    int ty = 37 + mon_h;
    ui_rect(a, 0, ty, a->w, tl_h, UIC_PANEL);
    ui_rect(a, 0, ty, a->w, 1, UIC_BORDER);

    /* Time Ruler */
    int hdr_w = 96, tl_w = a->w - hdr_w - 10;
    float pfrac = (ve->timeline_ms > 0) ? ((float)ve->playhead_ms / (float)ve->timeline_ms) : 0.0f;
    char tbuf[32];
    snprintf(tbuf, sizeof(tbuf), "%.2fs / %.1fs", (float)ve->playhead_ms / 1000.0f, (float)ve->timeline_ms / 1000.0f);
    ui_draw_slider(a, hdr_w, ty + 4, tl_w, 20, pfrac, UIC_ACCENT, tbuf);

    for (int row = 0; row < 3; row++) {
        int tr = ve->track_scroll + row;
        if (tr >= ve->track_count) break;
        int ryy = ty + 30 + row * 52;
        bool is_aud = ve->track_is_audio[tr];
        bool trk_sel = (tr == ve->sel_track);
        uint32_t tcol = is_aud ? 0xFF059669u : ((tr % 2 == 0) ? 0xFF2563EBu : 0xFF9333EAu);
        char tname[28];
        if (tr == 0) snprintf(tname, sizeof(tname), "V1 Video");
        else if (tr == 1) snprintf(tname, sizeof(tname), "V2 Overl");
        else if (tr == 2) snprintf(tname, sizeof(tname), "A1 Audio");
        else snprintf(tname, sizeof(tname), "%c%d %s", is_aud ? 'A' : 'V', tr + 1, is_aud ? "Audio" : "Video");

        ui_frame(a, 4, ryy, hdr_w - 8, 46, UIC_TOOLBAR, trk_sel ? UIC_ACCENT : UIC_BORDER);
        ui_text_maxw(a, 10, ryy + 15, hdr_w - 16, tname, trk_sel ? UIC_ACCENT_HI : UIC_TEXT);
        ui_frame(a, hdr_w, ryy, tl_w, 46, UIC_BG, UIC_BORDER);

        for (int ci = 0; ci < ve->clip_count; ci++) {
            const vclip_t *c = &ve->clips[ci];
            if (!c->used || c->track != tr || ve->timeline_ms == 0) continue;
            int cx = hdr_w + (int)(((uint64_t)c->start_ms * (uint64_t)tl_w) / ve->timeline_ms);
            int cw = (int)(((uint64_t)c->dur_ms * (uint64_t)tl_w) / ve->timeline_ms);
            if (cw < 14) cw = 14;
            if (cx + cw > hdr_w + tl_w) cw = hdr_w + tl_w - cx;
            if (cw <= 2) continue;
            bool sel = (ci == ve->sel_clip);
            ui_frame(a, cx, ryy + 4, cw, 38, tcol, sel ? UIC_AMBER : UIC_BORDER);
            ui_text_maxw(a, cx + 4, ryy + 14, cw - 8, c->label, 0xFFFFFFFFu);
        }
    }

    /* Red Playhead Cursor across visible tracks */
    int ph_x = hdr_w + (int)(pfrac * (float)tl_w);
    ui_rect(a, ph_x, ty + 24, 2, 162, UIC_RED);

    /* Status Bar */
    ui_rect(a, 0, a->h - 24, a->w, 24, UIC_TOOLBAR);
    ui_rect(a, 0, a->h - 24, a->w, 1, UIC_BORDER);
    ui_text_maxw(a, 10, a->h - 19, a->w - 20, ve->status, UIC_TEXT_DIM);

    ui_fdlg_draw(a, &ve->fdlg);
}

static void apply_clip_slider(vedit_app_t *ve, int sid, float f) {
    if (ve->sel_clip < 0 || ve->sel_clip >= ve->clip_count || !ve->clips[ve->sel_clip].used) return;
    vclip_t *c = &ve->clips[ve->sel_clip];
    f = cf(f, 0.0f, 1.0f);
    if (sid == 1) c->opacity = f;
    else if (sid == 2) c->bright = f * 0.8f - 0.4f;
    else if (sid == 3) c->fade_in_s = f * 3.0f;
    else if (sid == 4) c->fade_out_s = f * 3.0f;
    else if (sid == 5) c->volume = f * 2.0f;
    else if (sid == 6) c->scale = 0.25f + f * 1.75f;
}

static void toggle_playback(vedit_app_t *ve) {
    ve->playing = !ve->playing;
    ve->play_base_ms = ve->playhead_ms;
    ve->play_wall_ms = ui_millis();
    ve->aud_cursor_ms = ve->playhead_ms;
    if (ve->playing && !ve->audio_open) {
        ipo_audio_open_params_t p;
        memset(&p, 0, sizeof(p));
        p.struct_size = (uint32_t)sizeof(p);
        p.direction = IPO_AUDIO_DIR_PLAYBACK;
        p.format = AUDIO_FORMAT_S16;
        p.channels = 2; p.sample_rate = 22050u; p.buffer_frames = 8192u;
        if (ipo_audio_open(&p, &ve->ahandle) == IPO_AUDIO_OK) ve->audio_open = true;
    } else if (!ve->playing && ve->audio_open) {
        ipo_audio_close(ve->ahandle);
        ve->audio_open = false;
    }
}

int main(int argc, char **argv) {
    ui_loc_load();
    ipo_app_win_t *a = ui_win_create(UI_TR("ve_win", "FrameCut - Video & Timeline Studio"), 1040, 620);
    if (!a) { ui_loc_free(); return 1; }

    vedit_app_t *ve = (vedit_app_t *)calloc(1, sizeof(vedit_app_t));
    if (!ve) { ui_win_destroy(a); ui_loc_free(); return 1; }
    ve->proj_w = 640; ve->proj_h = 360; ve->proj_fps = 24;
    ve->comp_argb = (uint32_t *)calloc((size_t)ve->proj_w * (size_t)ve->proj_h, sizeof(uint32_t));
    ve->sel_clip = -1;
    ve->timeline_ms = 10000u;
    (void)add_track(ve, false); /* T1: Video 1 */
    (void)add_track(ve, false); /* T2: Video Overlay */
    (void)add_track(ve, true);  /* T3: Audio 1 */
    ui_strlcpy(ve->status, UI_TR("ve_status_def", "Add clips to tracks, Split (S), adjust properties, Export AVI (unlimited tracks/clips)"), sizeof(ve->status));

    if (argc >= 2 && argv[1] && argv[1][0]) {
        snprintf(ve->status, sizeof(ve->status), "Loading %s...", ui_path_basename(argv[1]));
        draw_vedit_ui(a, ve);
        ui_win_present(a);
        add_file_clip(ve, TRK_V1, argv[1]);
    }

    ui_event_t evs[32];
    while (a->running) {
        int nev = ui_win_poll(a, evs, 32);
        for (int i = 0; i < nev; i++) {
            ui_event_t *e = &evs[i];
            if (e->type == UIEV_QUIT) { a->running = false; break; }
            if (ui_fdlg_event(a, &ve->fdlg, e)) {
                if (ve->fdlg.accepted) {
                    ve->fdlg.accepted = false;
                    snprintf(ve->status, sizeof(ve->status), ve->dlg_mode == 4 ? "Exporting %s..." : "Loading %s...",
                             ui_path_basename(ve->fdlg.result_path));
                    draw_vedit_ui(a, ve);
                    ui_win_present(a);
                    if (ve->dlg_mode == 4) export_timeline_avi(a, ve, ve->fdlg.result_path);
                    else {
                        int tr = (ve->dlg_mode == 1)
                               ? ((ve->sel_track >= 0 && ve->sel_track < ve->track_count && !ve->track_is_audio[ve->sel_track]) ? ve->sel_track : TRK_V1)
                               : (ve->dlg_mode == 2) ? TRK_V2
                               : ((ve->sel_track >= 0 && ve->sel_track < ve->track_count && ve->track_is_audio[ve->sel_track]) ? ve->sel_track : TRK_A1);
                        add_file_clip(ve, tr, ve->fdlg.result_path);
                    }
                }
                continue;
            }
            if (e->type == UIEV_KEY_DOWN) {
                if (e->key == UIK_SPACE) toggle_playback(ve);
                else if (e->ch == 's' || e->ch == 'S') split_selected_at_playhead(ve);
                else if (e->key == UIK_DEL && ve->sel_clip >= 0 && ve->sel_clip < ve->clip_count) {
                    free_clip(&ve->clips[ve->sel_clip]); ve->sel_clip = -1; recompute_timeline_len(ve);
                }
            } else if (e->type == UIEV_MOUSE_WHEEL) {
                if (e->dz > 0 && ve->track_scroll > 0) ve->track_scroll--;
                else if (e->dz < 0 && ve->track_scroll + 3 < ve->track_count) ve->track_scroll++;
            } else if (e->type == UIEV_MOUSE_DOWN && e->button == 1) {
                int insp_w = 224, tl_h = 196;
                int mon_w = a->w - insp_w, mon_h = a->h - 38 - tl_h - 24;
                if (mon_h < 140) mon_h = 140;
                int ty = 37 + mon_h, ix = mon_w, hdr_w = 96, tl_w = a->w - hdr_w - 10;

                if (e->y < 36) {
                    if (ui_in_rect(e->x, e->y, 8, 6, 68, 24)) { ve->dlg_mode = 1; ui_fdlg_open(&ve->fdlg, false, "/home/user", "", ""); }
                    else if (ui_in_rect(e->x, e->y, 80, 6, 68, 24)) { ve->dlg_mode = 2; ui_fdlg_open(&ve->fdlg, false, "/home/user/Pictures", "", ""); }
                    else if (ui_in_rect(e->x, e->y, 152, 6, 64, 24)) add_title_clip(ve, "FrameCut Title");
                    else if (ui_in_rect(e->x, e->y, 220, 6, 68, 24)) { ve->dlg_mode = 3; ui_fdlg_open(&ve->fdlg, false, "/home/user/Music", "", ".wav|.aiff|.au|.m4a|.aac"); }
                    else if (ui_in_rect(e->x, e->y, 294, 6, 68, 24)) toggle_playback(ve);
                    else if (ui_in_rect(e->x, e->y, 366, 6, 58, 24)) split_selected_at_playhead(ve);
                    else if (ui_in_rect(e->x, e->y, 428, 6, 66, 24) && ve->sel_clip >= 0 && ve->sel_clip < ve->clip_count) {
                        free_clip(&ve->clips[ve->sel_clip]); ve->sel_clip = -1; recompute_timeline_len(ve);
                    } else if (ui_in_rect(e->x, e->y, 500, 6, 96, 24)) {
                        ve->dlg_mode = 4; ui_fdlg_open(&ve->fdlg, true, "/home/user/Videos", "movie.avi", "");
                    } else if (ui_in_rect(e->x, e->y, 602, 6, 58, 24)) {
                        int nt = add_track(ve, false);
                        if (nt >= 0) {
                            ve->sel_track = nt;
                            if (nt >= ve->track_scroll + 3) ve->track_scroll = nt - 2;
                            snprintf(ve->status, sizeof(ve->status), "Added video track V%d (%d total)", nt + 1, ve->track_count);
                        }
                    } else if (ui_in_rect(e->x, e->y, 664, 6, 58, 24)) {
                        int nt = add_track(ve, true);
                        if (nt >= 0) {
                            ve->sel_track = nt;
                            if (nt >= ve->track_scroll + 3) ve->track_scroll = nt - 2;
                            snprintf(ve->status, sizeof(ve->status), "Added audio track A%d (%d total)", nt + 1, ve->track_count);
                        }
                    } else if (ui_in_rect(e->x, e->y, 728, 6, 26, 24)) {
                        if (ve->track_scroll > 0) ve->track_scroll--;
                    } else if (ui_in_rect(e->x, e->y, 758, 6, 26, 24)) {
                        if (ve->track_scroll + 3 < ve->track_count) ve->track_scroll++;
                    }
                } else if (e->x >= ix && e->y < ty && ve->sel_clip >= 0 && ve->sel_clip < ve->clip_count && ve->clips[ve->sel_clip].used) {
                    vclip_t *sc = &ve->clips[ve->sel_clip];
                    if (ui_in_rect(e->x, e->y, ix + 10, 110, 46, 22) && sc->dur_ms > 500u) { sc->dur_ms -= 500u; recompute_timeline_len(ve); }
                    else if (ui_in_rect(e->x, e->y, ix + 60, 110, 46, 22)) { sc->dur_ms += 500u; recompute_timeline_len(ve); }
                    else if (ui_in_rect(e->x, e->y, ix + 112, 110, 48, 22)) { sc->start_ms = sc->start_ms > 500u ? sc->start_ms - 500u : 0u; }
                    else if (ui_in_rect(e->x, e->y, ix + 164, 110, 48, 22)) { sc->start_ms += 500u; recompute_timeline_len(ve); }
                    else if (ui_in_rect(e->x, e->y, ix + 10, 142, insp_w - 20, 18)) { ve->drag_slider = 1; apply_clip_slider(ve, 1, (float)(e->x - ix - 10) / (float)(insp_w - 20)); }
                    else if (ui_in_rect(e->x, e->y, ix + 10, 166, insp_w - 20, 18)) { ve->drag_slider = 2; apply_clip_slider(ve, 2, (float)(e->x - ix - 10) / (float)(insp_w - 20)); }
                    else if (ui_in_rect(e->x, e->y, ix + 10, 190, insp_w - 20, 18)) { ve->drag_slider = 3; apply_clip_slider(ve, 3, (float)(e->x - ix - 10) / (float)(insp_w - 20)); }
                    else if (ui_in_rect(e->x, e->y, ix + 10, 214, insp_w - 20, 18)) { ve->drag_slider = 4; apply_clip_slider(ve, 4, (float)(e->x - ix - 10) / (float)(insp_w - 20)); }
                    else if (ui_in_rect(e->x, e->y, ix + 10, 238, insp_w - 20, 18)) { ve->drag_slider = 5; apply_clip_slider(ve, 5, (float)(e->x - ix - 10) / (float)(insp_w - 20)); }
                    else if (ui_in_rect(e->x, e->y, ix + 10, 262, insp_w - 20, 18)) { ve->drag_slider = 6; apply_clip_slider(ve, 6, (float)(e->x - ix - 10) / (float)(insp_w - 20)); }
                } else if (e->y >= ty && e->y < a->h - 24) {
                    if (e->y < ty + 26 && e->x >= hdr_w) {
                        ve->drag_ruler = true;
                        float f = cf((float)(e->x - hdr_w) / (float)tl_w, 0.0f, 1.0f);
                        ve->playhead_ms = (uint32_t)(f * (float)ve->timeline_ms);
                        ve->play_base_ms = ve->playhead_ms; ve->play_wall_ms = ui_millis();
                    } else if (e->x < hdr_w && e->y >= ty + 30) {
                        int tr = ve->track_scroll + (e->y - (ty + 30)) / 52;
                        if (tr >= 0 && tr < ve->track_count) {
                            ve->sel_track = tr;
                            snprintf(ve->status, sizeof(ve->status), "Selected track T%d (%s)",
                                     tr + 1, ve->track_is_audio[tr] ? "Audio" : "Video");
                        }
                    } else if (e->x >= hdr_w && e->y >= ty + 30) {
                        int tr = ve->track_scroll + (e->y - (ty + 30)) / 52;
                        float f = cf((float)(e->x - hdr_w) / (float)tl_w, 0.0f, 1.0f);
                        uint32_t click_ms = (uint32_t)(f * (float)ve->timeline_ms);
                        for (int ci = 0; ci < ve->clip_count; ci++) {
                            if (ve->clips[ci].used && ve->clips[ci].track == tr &&
                                click_ms >= ve->clips[ci].start_ms &&
                                click_ms <= ve->clips[ci].start_ms + ve->clips[ci].dur_ms) {
                                ve->sel_clip = ci;
                                break;
                            }
                        }
                    }
                }
            } else if (e->type == UIEV_MOUSE_MOVE) {
                int insp_w = 224, hdr_w = 96, tl_w = a->w - hdr_w - 10;
                if (ve->drag_ruler && tl_w > 0) {
                    float f = cf((float)(e->x - hdr_w) / (float)tl_w, 0.0f, 1.0f);
                    ve->playhead_ms = (uint32_t)(f * (float)ve->timeline_ms);
                } else if (ve->drag_slider > 0) {
                    int ix = a->w - insp_w;
                    apply_clip_slider(ve, ve->drag_slider, (float)(e->x - ix - 10) / (float)(insp_w - 20));
                }
            } else if (e->type == UIEV_MOUSE_UP) {
                ve->drag_ruler = false;
                ve->drag_slider = 0;
            }
        }

        if (ve->playing) {
            uint32_t now = ui_millis();
            ve->playhead_ms = ve->play_base_ms + (now - ve->play_wall_ms);
            if (ve->playhead_ms >= ve->timeline_ms) {
                ve->playhead_ms = 0u;
                ve->play_base_ms = 0u;
                ve->play_wall_ms = now;
                ve->aud_cursor_ms = 0u;
            }
            if (ve->audio_open) {
                ipo_audio_clock_t clk; memset(&clk, 0, sizeof(clk)); clk.struct_size = (uint32_t)sizeof(clk);
                uint32_t q = 0u;
                if (ipo_audio_get_clock(ve->ahandle, &clk) == IPO_AUDIO_OK) q = clk.queued_frames;
                if (q < 2048u) {
                    int16_t pcm[1024 * 2];
                    mix_audio_window(ve, ve->aud_cursor_ms, 22050, 1024, pcm);
                    (void)ipo_audio_write(ve->ahandle, pcm, sizeof(pcm));
                    ve->aud_cursor_ms += (1024u * 1000u) / 22050u;
                }
            }
        }

        draw_vedit_ui(a, ve);
        ui_win_present(a);
        ui_yield();
    }

    if (ve->audio_open) ipo_audio_close(ve->ahandle);
    for (int i = 0; i < ve->clip_count; i++) free_clip(&ve->clips[i]);
    free(ve->clips);
    free(ve->track_is_audio);
    free(ve->comp_argb);
    ui_fdlg_free(&ve->fdlg);
    free(ve);
    ui_loc_free();
    ui_win_destroy(a);
    return 0;
}
