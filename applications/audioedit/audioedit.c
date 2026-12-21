#include "ipo_app_ui.h"
#include "ipo_media.h"
#include "aedit_midi.h"
#include <ipo/mic.h>
#include <ipo/midi.h>
#include <syscall.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

typedef struct {
    ipo_aud_buf_t buf;
    ipo_aud_buf_t clipboard;
    ipo_aud_buf_t *undos;      /* Dynamically growable multi-step Undo stack (no limit) */
    int            undo_count;
    int            undo_cap;

    size_t sel_a, sel_b;
    size_t view_start, view_len;
    size_t play_pos;
    bool   playing;
    bool   loop;

    float  gain_db;      /* -18 .. +18 dB */
    float  speed_mult;   /* 0.5 .. 2.0 */
    float  eq_bass_db;   /* -12 .. +12 dB */
    float  eq_mid_db;
    float  eq_treb_db;
    float  echo_mix;     /* 0 .. 0.8 */

    ipo_audio_handle_t ahandle;
    bool               audio_open;
    uint32_t           audio_open_rate;

    ipo_mic_handle_t   mhandle;
    bool               recording;
    ipo_mic_info_t     minfo;
    uint32_t           last_mic_poll_ms;

    /* Live Instruments, MIDI Driver/UDP & Chromatic Tuner */
    aedit_synth_t      synth;
    aedit_udp_midi_t   udp_midi;
    ipo_midi_info_t    midi_info;
    uint32_t           midi_cursor;
    aedit_midi_note_t *midi_notes;
    size_t             midi_count;
    size_t             midi_cap;
    int                open_note_idx[16][128];

    int                input_src;      /* AEDIT_SRC_MIC .. AEDIT_SRC_MIC_MIDI */
    bool               overdub;        /* Overdub mix vs Overwrite */
    bool               click_on;       /* Metronome click during capture */
    bool               pitch_to_midi;  /* Acoustic / Line-in -> MIDI capture */
    uint8_t            cur_patch;      /* 0..AEDIT_PATCH_COUNT-1 */
    int                base_octave;    /* 1..6 (default 3 -> C3..C5) */
    int                bpm;            /* default 120 */
    size_t             rec_cursor;
    size_t             rec_start_cursor;
    uint32_t           rec_start_ms;
    size_t             click_frame_acc;
    int                click_beep_rem;
    float              click_phase;

    int                kbd_held_note[256];
    int                mouse_piano_note;
    int                pad_chord_notes[3];
    bool               pad_chord_held;
    uint32_t           pad_flash_ms[4];
    uint32_t           last_midi_rx;
    uint8_t            last_rx_note;
    uint8_t            last_rx_src;

    float              tuner_hz;
    int                tuner_note;
    int                tuner_cents;
    int                tuner_active_note;

    bool   dragging_sel;
    size_t drag_anchor;
    int    drag_slider; /* 1=gain, 2=speed, 3=bass, 4=mid, 5=treb, 6=echo */

    ui_file_dlg_t fdlg;
    int           dlg_mode; /* 1=open, 2=save16, 3=save32, 4=save_mid */
    char         *cur_path;
    char          status[128];
} aedit_app_t;

static inline float cf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void free_all_undos(aedit_app_t *ae) {
    for (int i = 0; i < ae->undo_count; i++) ipo_aud_buf_free(&ae->undos[i]);
    free(ae->undos);
    ae->undos = NULL;
    ae->undo_count = ae->undo_cap = 0;
}

static void save_undo(aedit_app_t *ae) {
    if (!ae->buf.pcm || ae->buf.frames == 0u) return;
    if (ae->undo_count >= ae->undo_cap) {
        int ncap = ae->undo_cap > 0 ? ae->undo_cap * 2 : 16;
        ipo_aud_buf_t *nu = (ipo_aud_buf_t *)realloc(ae->undos, (size_t)ncap * sizeof(ipo_aud_buf_t));
        if (!nu) return;
        ae->undos = nu; ae->undo_cap = ncap;
    }
    ipo_aud_buf_t *u = &ae->undos[ae->undo_count];
    memset(u, 0, sizeof(*u));
    u->sample_rate = ae->buf.sample_rate;
    u->channels = ae->buf.channels;
    u->frames = ae->buf.frames;
    u->cap = ae->buf.frames;
    u->pcm = (float *)malloc(ae->buf.frames * 2u * sizeof(float));
    if (u->pcm) {
        memcpy(u->pcm, ae->buf.pcm, ae->buf.frames * 2u * sizeof(float));
        ae->undo_count++;
    }
}

static void do_undo(aedit_app_t *ae) {
    if (ae->undo_count <= 0) return;
    ipo_aud_buf_free(&ae->buf);
    ae->undo_count--;
    ae->buf = ae->undos[ae->undo_count];
    memset(&ae->undos[ae->undo_count], 0, sizeof(ipo_aud_buf_t));
    ae->view_start = 0; ae->view_len = ae->buf.frames;
    ae->sel_a = ae->sel_b = 0;
    ui_strlcpy(ae->status, UI_TR("aedit.st.undo", "Undo restored previous state"), sizeof(ae->status));
}

static void active_range(const aedit_app_t *ae, size_t *oa, size_t *ob) {
    size_t a = ae->sel_a < ae->sel_b ? ae->sel_a : ae->sel_b;
    size_t b = ae->sel_a < ae->sel_b ? ae->sel_b : ae->sel_a;
    if (a == b || b > ae->buf.frames) { a = 0; b = ae->buf.frames; }
    *oa = a; *ob = b;
}

static void generate_test_wave(aedit_app_t *ae, int rate, float secs) {
    save_undo(ae);
    ipo_aud_buf_free(&ae->buf);
    free(ae->midi_notes);
    ae->midi_notes = NULL;
    ae->midi_count = ae->midi_cap = 0u;
    size_t nf = (size_t)((float)rate * secs);
    ae->buf.sample_rate = rate; ae->buf.channels = 2; ae->buf.frames = nf; ae->buf.cap = nf;
    ae->buf.pcm = (float *)calloc(nf * 2u, sizeof(float));
    for (size_t i = 0; i < nf; i++) {
        float t = (float)i / (float)rate;
        float env = (t < 0.02f) ? (t / 0.02f) : ((t > secs - 0.1f) ? (secs - t) / 0.1f : 1.0f);
        float w = (0.45f * sinf(2.0f * (float)M_PI * 440.0f * t) +
                   0.25f * sinf(2.0f * (float)M_PI * 660.0f * t)) * env;
        ae->buf.pcm[i * 2 + 0] = w;
        ae->buf.pcm[i * 2 + 1] = w;
    }
    ae->view_start = 0; ae->view_len = nf; ae->sel_a = ae->sel_b = 0; ae->play_pos = 0;
    ui_strlcpy(ae->status, "Generated 440+660 Hz test wave (2s)", sizeof(ae->status));
}

static void apply_gain_norm(aedit_app_t *ae, bool normalize) {
    if (!ae->buf.pcm || ae->buf.frames == 0u) return;
    size_t a, b; active_range(ae, &a, &b);
    save_undo(ae);
    float mul = powf(10.0f, ae->gain_db / 20.0f);
    if (normalize) {
        float pk = 0.0001f;
        for (size_t i = a * 2u; i < b * 2u; i++) {
            float av = fabsf(ae->buf.pcm[i]); if (av > pk) pk = av;
        }
        mul = 0.94f / pk; /* -0.5 dB peak */
    }
    for (size_t i = a * 2u; i < b * 2u; i++) ae->buf.pcm[i] *= mul;
    snprintf(ae->status, sizeof(ae->status), normalize ? "Normalized to -0.5 dB" : "Gain %+.1f dB applied", ae->gain_db);
}

static void apply_fade(aedit_app_t *ae, bool fade_out) {
    if (!ae->buf.pcm || ae->buf.frames == 0u) return;
    size_t a, b; active_range(ae, &a, &b);
    if (b <= a) return;
    save_undo(ae);
    size_t len = b - a;
    for (size_t i = 0; i < len; i++) {
        float t = (float)i / (float)len;
        float k = fade_out ? (1.0f - t) : t;
        ae->buf.pcm[(a + i) * 2 + 0] *= k;
        ae->buf.pcm[(a + i) * 2 + 1] *= k;
    }
    ui_strlcpy(ae->status, fade_out ? "Fade Out applied" : "Fade In applied", sizeof(ae->status));
}

static void apply_reverse(aedit_app_t *ae) {
    if (!ae->buf.pcm || ae->buf.frames == 0u) return;
    size_t a, b; active_range(ae, &a, &b);
    if (b <= a + 1u) return;
    save_undo(ae);
    size_t lo = a, hi = b - 1u;
    while (lo < hi) {
        float l = ae->buf.pcm[lo * 2 + 0], r = ae->buf.pcm[lo * 2 + 1];
        ae->buf.pcm[lo * 2 + 0] = ae->buf.pcm[hi * 2 + 0]; ae->buf.pcm[lo * 2 + 1] = ae->buf.pcm[hi * 2 + 1];
        ae->buf.pcm[hi * 2 + 0] = l; ae->buf.pcm[hi * 2 + 1] = r;
        lo++; hi--;
    }
    ui_strlcpy(ae->status, "Reverse applied", sizeof(ae->status));
}

static void apply_silence(aedit_app_t *ae) {
    if (!ae->buf.pcm || ae->buf.frames == 0u) return;
    size_t a, b; active_range(ae, &a, &b);
    save_undo(ae);
    memset(&ae->buf.pcm[a * 2u], 0, (b - a) * 2u * sizeof(float));
    ui_strlcpy(ae->status, "Selection silenced", sizeof(ae->status));
}

static void apply_eq_3band(aedit_app_t *ae) {
    if (!ae->buf.pcm || ae->buf.frames == 0u) return;
    size_t a, b; active_range(ae, &a, &b);
    save_undo(ae);
    float gb = powf(10.0f, ae->eq_bass_db / 20.0f);
    float gm = powf(10.0f, ae->eq_mid_db / 20.0f);
    float gt = powf(10.0f, ae->eq_treb_db / 20.0f);
    float rate = (float)(ae->buf.sample_rate > 0 ? ae->buf.sample_rate : 44100);
    float a_lo = 1.0f - expf(-2.0f * (float)M_PI * 220.0f / rate);
    float a_hi = 1.0f - expf(-2.0f * (float)M_PI * 3200.0f / rate);

    for (int ch = 0; ch < 2; ch++) {
        float lp = 0.0f, hp_lp = 0.0f;
        for (size_t i = a; i < b; i++) {
            float x = ae->buf.pcm[i * 2u + (size_t)ch];
            lp += a_lo * (x - lp);
            hp_lp += a_hi * (x - hp_lp);
            float high = x - hp_lp;
            float mid = x - lp - high;
            ae->buf.pcm[i * 2u + (size_t)ch] = lp * gb + mid * gm + high * gt;
        }
    }
    ui_strlcpy(ae->status, "3-Band EQ applied", sizeof(ae->status));
}

static void apply_echo(aedit_app_t *ae) {
    if (!ae->buf.pcm || ae->buf.frames == 0u || ae->echo_mix <= 0.01f) return;
    size_t a, b; active_range(ae, &a, &b);
    save_undo(ae);
    size_t dly = (size_t)(ae->buf.sample_rate / 4); /* 250ms echo */
    for (size_t i = a; i < b; i++) {
        if (i >= dly) {
            ae->buf.pcm[i * 2 + 0] += ae->buf.pcm[(i - dly) * 2 + 0] * ae->echo_mix;
            ae->buf.pcm[i * 2 + 1] += ae->buf.pcm[(i - dly) * 2 + 1] * ae->echo_mix;
        }
    }
    ui_strlcpy(ae->status, "250ms Echo applied", sizeof(ae->status));
}

static void apply_speed_resample(aedit_app_t *ae) {
    if (!ae->buf.pcm || ae->buf.frames < 4u || fabsf(ae->speed_mult - 1.0f) < 0.02f) return;
    save_undo(ae);
    size_t nf = (size_t)((float)ae->buf.frames / ae->speed_mult);
    if (nf < 1u) nf = 1u;
    float *np = (float *)malloc(nf * 2u * sizeof(float));
    if (!np) return;
    for (size_t i = 0; i < nf; i++) {
        float src = (float)i * ae->speed_mult;
        size_t s0 = (size_t)src;
        if (s0 + 1u >= ae->buf.frames) s0 = ae->buf.frames - 2u;
        float t = src - (float)s0;
        for (int c = 0; c < 2; c++) {
            float v0 = ae->buf.pcm[s0 * 2 + (size_t)c];
            float v1 = ae->buf.pcm[(s0 + 1u) * 2 + (size_t)c];
            np[i * 2 + (size_t)c] = v0 + (v1 - v0) * t;
        }
    }
    free(ae->buf.pcm);
    ae->buf.pcm = np; ae->buf.frames = nf; ae->buf.cap = nf;
    ae->view_start = 0; ae->view_len = nf; ae->sel_a = ae->sel_b = 0;
    snprintf(ae->status, sizeof(ae->status), "Resampled speed/pitch %.2fx", ae->speed_mult);
    ae->speed_mult = 1.0f;
}

static void edit_cut_copy_paste(aedit_app_t *ae, int op) { /* 0=copy, 1=cut, 2=paste_insert, 3=paste_mix */
    if (!ae->buf.pcm) return;
    size_t a, b; active_range(ae, &a, &b);
    if (op == 0 || op == 1) {
        if (b <= a) return;
        ipo_aud_buf_free(&ae->clipboard);
        size_t len = b - a;
        ae->clipboard.sample_rate = ae->buf.sample_rate;
        ae->clipboard.channels = 2; ae->clipboard.frames = len; ae->clipboard.cap = len;
        ae->clipboard.pcm = (float *)malloc(len * 2u * sizeof(float));
        if (ae->clipboard.pcm) memcpy(ae->clipboard.pcm, &ae->buf.pcm[a * 2u], len * 2u * sizeof(float));
        if (op == 1) {
            save_undo(ae);
            memmove(&ae->buf.pcm[a * 2u], &ae->buf.pcm[b * 2u], (ae->buf.frames - b) * 2u * sizeof(float));
            ae->buf.frames -= len;
            ae->sel_a = ae->sel_b = a;
            ae->view_start = 0; ae->view_len = ae->buf.frames;
        }
        ui_strlcpy(ae->status, op == 1 ? "Cut to clipboard" : "Copied to clipboard", sizeof(ae->status));
    } else if (ae->clipboard.pcm && ae->clipboard.frames > 0u) {
        save_undo(ae);
        size_t pos = ae->play_pos < ae->buf.frames ? ae->play_pos : ae->buf.frames;
        size_t ins = ae->clipboard.frames;
        if (op == 3) {
            size_t need = pos + ins;
            if (need > ae->buf.frames) {
                float *np = (float *)realloc(ae->buf.pcm, need * 2u * sizeof(float));
                if (!np) return;
                memset(np + ae->buf.frames * 2u, 0, (need - ae->buf.frames) * 2u * sizeof(float));
                ae->buf.pcm = np; ae->buf.frames = need; ae->buf.cap = need;
            }
            for (size_t i = 0; i < ins * 2u; i++) ae->buf.pcm[pos * 2u + i] += ae->clipboard.pcm[i];
            ui_strlcpy(ae->status, "Mixed clipboard at cursor", sizeof(ae->status));
        } else {
            size_t need = ae->buf.frames + ins;
            float *np = (float *)realloc(ae->buf.pcm, need * 2u * sizeof(float));
            if (!np) return;
            ae->buf.pcm = np; ae->buf.cap = need;
            memmove(&ae->buf.pcm[(pos + ins) * 2u], &ae->buf.pcm[pos * 2u],
                    (ae->buf.frames - pos) * 2u * sizeof(float));
            memcpy(&ae->buf.pcm[pos * 2u], ae->clipboard.pcm, ins * 2u * sizeof(float));
            ae->buf.frames = need;
            ui_strlcpy(ae->status, "Inserted clipboard at cursor", sizeof(ae->status));
        }
        ae->view_start = 0; ae->view_len = ae->buf.frames;
    }
}

static bool aedit_ends_ci(const char *s, const char *suf) {
    if (!s || !suf) return false;
    size_t ls = strlen(s), lf = strlen(suf);
    if (ls < lf) return false;
    const char *p = s + (ls - lf);
    for (size_t i = 0u; i < lf; i++) {
        char a = p[i], b = suf[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
        if (a != b) return false;
    }
    return true;
}

static bool aedit_ensure_pcm_cap(ipo_aud_buf_t *b, size_t need) {
    if (need <= b->cap && b->pcm) return true;
    size_t ncap = (b->cap > 0u) ? b->cap : (size_t)((b->sample_rate > 0 ? b->sample_rate : 44100) * 4);
    while (ncap < need) ncap *= 2u;
    float *np = (float *)realloc(b->pcm, ncap * 2u * sizeof(float));
    if (!np) return false;
    if (ncap > b->cap) {
        memset(np + b->cap * 2u, 0, (ncap - b->cap) * 2u * sizeof(float));
    }
    b->pcm = np;
    b->cap = ncap;
    return true;
}

static void aedit_ensure_monitor_open(aedit_app_t *ae, uint32_t rate) {
    if (rate == 0u) rate = 44100u;
    if (ae->audio_open && ae->audio_open_rate == rate) return;
    if (ae->audio_open) { ipo_audio_close(ae->ahandle); ae->audio_open = false; }
    ipo_audio_open_params_t p;
    memset(&p, 0, sizeof(p));
    p.struct_size = (uint32_t)sizeof(p);
    p.direction = IPO_AUDIO_DIR_PLAYBACK;
    p.format = AUDIO_FORMAT_S16;
    p.channels = 2;
    p.sample_rate = rate;
    p.buffer_frames = 8192u;
    if (ipo_audio_open(&p, &ae->ahandle) == IPO_AUDIO_OK) {
        ae->audio_open = true;
        ae->audio_open_rate = rate;
        ae->synth.sample_rate = rate;
    }
}

static void aedit_close_monitor(aedit_app_t *ae) {
    if (ae->audio_open) {
        ipo_audio_close(ae->ahandle);
        ae->audio_open = false;
        ae->audio_open_rate = 0u;
    }
}

static void apply_hw_mic_source(const aedit_app_t *ae) {
    uint8_t hw = IPO_MIC_SRC_MIC;
    if (ae->input_src == AEDIT_SRC_LINE_IN) hw = IPO_MIC_SRC_LINE_IN;
    else if (ae->input_src == AEDIT_SRC_MIX) hw = IPO_MIC_SRC_MIXER;
    ipo_mic_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.struct_size = (uint32_t)sizeof(cfg);
    cfg.flags = IPO_MIC_CFG_SOURCE;
    cfg.source = hw;
    (void)ipo_mic_set_config(&cfg);
}

static void close_open_midi_notes(aedit_app_t *ae, size_t end_frame) {
    for (int ch = 0; ch < 16; ch++) {
        for (int n = 0; n < 128; n++) {
            int idx = ae->open_note_idx[ch][n];
            if (idx >= 0 && (size_t)idx < ae->midi_count) {
                if (end_frame > ae->midi_notes[idx].start_frame) {
                    ae->midi_notes[idx].end_frame = end_frame;
                } else {
                    ae->midi_notes[idx].end_frame = ae->midi_notes[idx].start_frame + 2048u;
                }
            }
            ae->open_note_idx[ch][n] = -1;
        }
    }
}

static void clear_midi_notes(aedit_app_t *ae) {
    close_open_midi_notes(ae, ae->rec_cursor);
    free(ae->midi_notes);
    ae->midi_notes = NULL;
    ae->midi_count = ae->midi_cap = 0u;
}

static void handle_midi_event(aedit_app_t *ae, uint8_t st, uint8_t d1, uint8_t d2, uint8_t src) {
    uint8_t hi = st & 0xF0u;
    uint8_t ch = st & 0x0Fu;
    uint8_t note = d1 & 0x7Fu;
    uint8_t vel = d2 & 0x7Fu;
    uint8_t patch = (ch == 9u) ? 6u : ae->cur_patch;

    if (hi == 0xC0u) {
        ae->cur_patch = (uint8_t)(d1 % AEDIT_PATCH_COUNT);
        ae->synth.default_patch = ae->cur_patch;
        snprintf(ae->status, sizeof(ae->status), "Program change: %s", aedit_patch_name(ae->cur_patch));
        return;
    }

    if (hi == 0x90u && vel > 0u) {
        aedit_synth_note_on(&ae->synth, ch, note, vel, patch);
        ae->last_midi_rx++;
        ae->last_rx_note = note;
        ae->last_rx_src = src;

        bool can_record_midi = ae->recording &&
            (ae->input_src == AEDIT_SRC_MIDI || ae->input_src == AEDIT_SRC_MIC_MIDI ||
             src == IPO_MIDI_SRC_KBD || src == IPO_MIDI_SRC_UDP ||
             src == IPO_MIDI_SRC_MPU401 || src == IPO_MIDI_SRC_COM2 ||
             src == IPO_MIDI_SRC_AUDIO_PITCH || src == IPO_MIDI_SRC_LOOPBACK);
        if (can_record_midi) {
            size_t pos = ae->rec_cursor;
            int prev = ae->open_note_idx[ch][note];
            if (prev >= 0 && (size_t)prev < ae->midi_count && pos > ae->midi_notes[prev].start_frame) {
                ae->midi_notes[prev].end_frame = pos;
            }
            if (ae->midi_count >= ae->midi_cap) {
                size_t ncap = ae->midi_cap ? ae->midi_cap * 2u : 128u;
                aedit_midi_note_t *nn = (aedit_midi_note_t *)realloc(ae->midi_notes, ncap * sizeof(aedit_midi_note_t));
                if (nn) { ae->midi_notes = nn; ae->midi_cap = ncap; }
            }
            if (ae->midi_count < ae->midi_cap) {
                size_t idx = ae->midi_count++;
                ae->midi_notes[idx] = (aedit_midi_note_t){
                    .start_frame = pos,
                    .end_frame = pos + (size_t)(ae->buf.sample_rate > 0 ? ae->buf.sample_rate / 2 : 22050),
                    .note = note,
                    .vel = vel,
                    .ch = ch,
                    .patch = patch
                };
                ae->open_note_idx[ch][note] = (int)idx;
            }
        }
    } else if (hi == 0x80u || (hi == 0x90u && vel == 0u)) {
        aedit_synth_note_off(&ae->synth, ch, note);
        if (ae->recording) {
            int idx = ae->open_note_idx[ch][note];
            if (idx >= 0 && (size_t)idx < ae->midi_count) {
                size_t pos = ae->rec_cursor;
                ae->midi_notes[idx].end_frame = (pos > ae->midi_notes[idx].start_frame)
                    ? pos : (ae->midi_notes[idx].start_frame + 2048u);
                ae->open_note_idx[ch][note] = -1;
            }
        }
    }
}

static void trigger_live_note(aedit_app_t *ae, uint8_t ch, uint8_t note, uint8_t vel, bool down, uint8_t src) {
    uint8_t st = (uint8_t)((down ? 0x90u : 0x80u) | (ch & 0x0Fu));
    uint8_t d2 = down ? (vel ? vel : 108u) : 0u;
    handle_midi_event(ae, st, note, d2, src);
    (void)ipo_midi_write(st, note, d2);
}

static void render_midi_notes_to_buf(aedit_app_t *ae) {
    if (ae->midi_count == 0u) {
        ui_strlcpy(ae->status, "No MIDI notes to render", sizeof(ae->status));
        return;
    }
    int sr = ae->buf.sample_rate > 0 ? ae->buf.sample_rate : 44100;
    size_t max_frame = (size_t)sr;
    for (size_t i = 0u; i < ae->midi_count; i++) {
        size_t tail = ae->midi_notes[i].end_frame + (size_t)(sr / 2);
        if (tail > max_frame) max_frame = tail;
    }
    save_undo(ae);
    ipo_aud_buf_free(&ae->buf);
    ae->buf.sample_rate = sr;
    ae->buf.channels = 2;
    ae->buf.frames = max_frame;
    ae->buf.cap = max_frame;
    ae->buf.pcm = (float *)calloc(max_frame * 2u, sizeof(float));
    ui_strlcpy(ae->buf.src_codec, "MIDI", sizeof(ae->buf.src_codec));
    if (!ae->buf.pcm) return;

    aedit_synth_t rs;
    aedit_synth_init(&rs, (uint32_t)sr);
    size_t f = 0u;
    while (f < max_frame) {
        size_t step = (max_frame - f > 256u) ? 256u : (max_frame - f);
        size_t f_end = f + step;
        for (size_t ni = 0u; ni < ae->midi_count; ni++) {
            if (ae->midi_notes[ni].start_frame >= f && ae->midi_notes[ni].start_frame < f_end) {
                uint8_t p = (ae->midi_notes[ni].ch == 9u) ? 6u : ae->cur_patch;
                aedit_synth_note_on(&rs, ae->midi_notes[ni].ch, ae->midi_notes[ni].note,
                                    ae->midi_notes[ni].vel, p);
            }
            if (ae->midi_notes[ni].end_frame >= f && ae->midi_notes[ni].end_frame < f_end) {
                aedit_synth_note_off(&rs, ae->midi_notes[ni].ch, ae->midi_notes[ni].note);
            }
        }
        aedit_synth_render_stereo(&rs, ae->buf.pcm + f * 2u, step);
        f = f_end;
    }
    ae->view_start = 0u;
    ae->view_len = max_frame;
    ae->play_pos = 0u;
    ae->sel_a = ae->sel_b = 0u;
    snprintf(ae->status, sizeof(ae->status), "Rendered %zu MIDI note(s) [%s]",
             ae->midi_count, aedit_patch_name(ae->cur_patch));
}

static void stop_record(aedit_app_t *ae) {
    if (!ae->recording) return;
    close_open_midi_notes(ae, ae->rec_cursor);
    if (ae->tuner_active_note >= 0) {
        aedit_synth_note_off(&ae->synth, 0u, (uint8_t)ae->tuner_active_note);
        ae->tuner_active_note = -1;
    }
    if (ae->mhandle != 0u) {
        (void)ipo_mic_close(ae->mhandle);
        ae->mhandle = 0u;
    }
    ae->recording = false;
    ae->view_start = 0u;
    ae->view_len = ae->buf.frames;
    float secs = ae->buf.sample_rate > 0 ? ((float)ae->buf.frames / (float)ae->buf.sample_rate) : 0.0f;
    snprintf(ae->status, sizeof(ae->status), "Recorded %.2fs (%zu frames, %zu MIDI notes @ %dHz)",
             secs, ae->buf.frames, ae->midi_count, ae->buf.sample_rate);
}

static void toggle_record(aedit_app_t *ae) {
    if (ae->recording) {
        stop_record(ae);
        return;
    }
    if (ae->playing) {
        ae->playing = false;
        aedit_close_monitor(ae);
    }

    bool need_hw = (ae->input_src != AEDIT_SRC_MIDI);
    uint32_t rate = (ae->buf.sample_rate > 0) ? (uint32_t)ae->buf.sample_rate : 44100u;
    ipo_mic_info_t mi;
    memset(&mi, 0, sizeof(mi));
    ipo_mic_handle_t mh = 0u;

    if (need_hw) {
        apply_hw_mic_source(ae);
        if (ipo_mic_get_info(&mi) != 0 || !mi.capture_supported) {
            if (ae->input_src == AEDIT_SRC_MIC_MIDI) {
                ui_strlcpy(ae->status, "No mic detected; recording MIDI only", sizeof(ae->status));
                need_hw = false;
            } else {
                ui_strlcpy(ae->status, "No audio capture device detected", sizeof(ae->status));
                return;
            }
        } else {
            if (mi.sample_rate > 0u) rate = mi.sample_rate;
            if (ipo_mic_open(rate, 2, 16384u, &mh) != 0 || mh == 0u) {
                ui_strlcpy(ae->status, "Failed to open audio capture stream", sizeof(ae->status));
                return;
            }
        }
    }

    save_undo(ae);
    if (!ae->overdub || !ae->buf.pcm || ae->buf.sample_rate != (int)rate) {
        ipo_aud_buf_free(&ae->buf);
        if (!ae->overdub) clear_midi_notes(ae);
        size_t init_cap = (size_t)rate * 4u;
        ae->buf.sample_rate = (int)rate;
        ae->buf.channels = 2;
        ae->buf.frames = 0u;
        ae->buf.cap = init_cap;
        ae->buf.pcm = (float *)calloc(init_cap * 2u, sizeof(float));
        ae->rec_cursor = 0u;
        ae->play_pos = 0u;
        ae->sel_a = ae->sel_b = 0u;
    } else {
        ae->rec_cursor = (ae->play_pos < ae->buf.frames) ? ae->play_pos : 0u;
    }
    ui_strlcpy(ae->buf.src_codec, (ae->input_src == AEDIT_SRC_MIDI) ? "MIDI" : "REC", sizeof(ae->buf.src_codec));
    ae->synth.sample_rate = rate;
    ae->view_start = 0u;
    ae->view_len = ae->buf.frames;
    ae->rec_start_cursor = ae->rec_cursor;
    ae->rec_start_ms = ui_millis();
    ae->click_frame_acc = 0u;
    ae->click_beep_rem = ae->click_on ? (int)(rate / 40u) : 0;
    ae->click_phase = 0.0f;
    ae->mhandle = mh;
    ae->recording = true;
    snprintf(ae->status, sizeof(ae->status), "%s from %s @ %uHz...",
             ae->overdub ? "Overdub" : "Recording",
             aedit_src_name(ae->input_src), (unsigned)rate);
}

static void toggle_play(aedit_app_t *ae) {
    if (ae->recording) stop_record(ae);
    ae->playing = !ae->playing;
    if (ae->playing && ae->buf.sample_rate > 0) {
        aedit_ensure_monitor_open(ae, (uint32_t)ae->buf.sample_rate);
    } else if (!ae->playing && aedit_synth_active_voices(&ae->synth) == 0) {
        aedit_close_monitor(ae);
    }
}

static void open_audio_file(aedit_app_t *ae, const char *path) {
    ae->playing = false;
    aedit_close_monitor(ae);
    free_all_undos(ae);
    if (aedit_ends_ci(path, ".mid") || aedit_ends_ci(path, ".midi")) {
        int tr = ae->buf.sample_rate > 0 ? ae->buf.sample_rate : 44100;
        if (!aedit_mid_load(path, tr, &ae->midi_notes, &ae->midi_count, &ae->midi_cap, &ae->buf)) {
            snprintf(ae->status, sizeof(ae->status), "MIDI load error: %s", ui_path_basename(path));
            return;
        }
        (void)ui_str_set(&ae->cur_path, path);
        ae->view_start = 0u; ae->view_len = ae->buf.frames;
        ae->sel_a = ae->sel_b = 0u; ae->play_pos = 0u;
        snprintf(ae->status, sizeof(ae->status), "Opened MIDI: %s (%zu notes, %.1fs)",
                 ui_path_basename(path), ae->midi_count,
                 ae->buf.sample_rate > 0 ? ((float)ae->buf.frames / (float)ae->buf.sample_rate) : 0.0f);
        return;
    }
    clear_midi_notes(ae);
    if (!ipo_aud_buf_load(path, 0u, &ae->buf)) {
        snprintf(ae->status, sizeof(ae->status), "Load error: %s", ui_path_basename(path));
        return;
    }
    (void)ui_str_set(&ae->cur_path, path);
    ae->view_start = 0; ae->view_len = ae->buf.frames;
    ae->sel_a = ae->sel_b = 0; ae->play_pos = 0;
    snprintf(ae->status, sizeof(ae->status), "Opened [%s] %d Hz, %.1fs",
             ae->buf.src_codec, ae->buf.sample_rate, (float)ae->buf.frames / (float)ae->buf.sample_rate);
}

/* Piano key geometry for 25 chromatic keys (semitones 0..24 => 15 white + 10 black) */
static void piano_key_rect(int px, int py, int semi,
                           int *ox, int *oy, int *ow, int *oh, bool *is_blk) {
    static const int k_wpos[12] = { 0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6 };
    static const uint8_t k_blk[12] = { 0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0 };
    int oct = semi / 12;
    int pc = semi % 12;
    int wi = oct * 7 + k_wpos[pc];
    int wk_stride = 32;
    *is_blk = (k_blk[pc] != 0u);
    if (*is_blk) {
        *ox = px + (wi + 1) * wk_stride - 10;
        *oy = py + 4;
        *ow = 20;
        *oh = 48;
    } else {
        *ox = px + wi * wk_stride;
        *oy = py + 4;
        *ow = 30;
        *oh = 78;
    }
}

static int piano_hit_test(int mx, int my, int px, int py) {
    for (int pass = 0; pass < 2; pass++) {
        bool want_blk = (pass == 0);
        for (int s = 0; s <= 24; s++) {
            int kx, ky, kw, kh;
            bool blk;
            piano_key_rect(px, py, s, &kx, &ky, &kw, &kh, &blk);
            if (blk != want_blk) continue;
            if (ui_in_rect(mx, my, kx, ky, kw, kh)) return s;
        }
    }
    return -1;
}

static void draw_aedit_ui(ipo_app_win_t *a, aedit_app_t *ae) {
    ui_rect(a, 0, 0, a->w, a->h, UIC_BG);

    /* Top Bar */
    ui_rect(a, 0, 0, a->w, 36, UIC_TOOLBAR);
    ui_rect(a, 0, 36, a->w, 1, UIC_BORDER);
    ui_draw_btn(a, 8,   6, 78, 24, UI_TR("aedit.open", "Open"), false, false);
    ui_draw_btn(a, 90,  6, 84, 24, UI_TR("aedit.save_wav", "Save WAV"), false, true);
    ui_draw_btn(a, 178, 6, 86, 24, UI_TR("aedit.save_f32", "Save F32"), false, false);
    ui_draw_btn(a, 268, 6, 70, 24, "+Tone", false, false);
    ui_draw_btn(a, 342, 6, 72, 24, UI_TR("aedit.undo", "Undo"), false, false);
    ui_draw_btn(a, 420, 6, 74, 24, ae->playing ? UI_TR("player.pause", "Pause") : UI_TR("player.play", "Play"), ae->playing, true);
    ui_draw_btn(a, 498, 6, 56, 24, UI_TR("player.stop", "Stop"), false, false);

    char rec_lbl[24];
    if (ae->recording) ui_strlcpy(rec_lbl, "Stop Rec", sizeof(rec_lbl));
    else if (ae->input_src == AEDIT_SRC_MIC) ui_strlcpy(rec_lbl, "Rec Mic", sizeof(rec_lbl));
    else snprintf(rec_lbl, sizeof(rec_lbl), "Rec %s", aedit_src_name(ae->input_src));
    ui_draw_btn(a, 560, 6, 84, 24, rec_lbl, ae->recording, ae->recording);

    /* Live Capture VU Level Badge */
    ui_frame(a, 650, 6, 72, 24, UIC_CANVAS_BG, ae->recording ? UIC_RED : UIC_BORDER);
    if (ae->minfo.capture_supported) {
        uint32_t pk = (ae->minfo.peak_l > ae->minfo.peak_r) ? ae->minfo.peak_l : ae->minfo.peak_r;
        int vf = (68 * (int)pk) / 1000;
        if (vf > 68) vf = 68;
        uint32_t vc = (pk > 850u) ? UIC_RED : ((pk > 600u) ? UIC_AMBER : UIC_GREEN);
        if (vf > 0) ui_rect(a, 652, 8, vf, 20, vc);
        ui_text_maxw(a, 656, 10, 60, ae->recording ? "REC" : "MIC", 0xFFFFFFFFu);
    } else {
        ui_text_maxw(a, 656, 10, 60, ae->recording ? "REC" : "MIDI", ae->recording ? UIC_RED : UIC_ACCENT_HI);
    }

    char sb[64];
    float sec = ae->buf.sample_rate > 0 ? ((float)ae->buf.frames / (float)ae->buf.sample_rate) : 0.0f;
    snprintf(sb, sizeof(sb), "%dHz %.1fs %uFPS", ae->buf.sample_rate, sec, (unsigned)a->fps_val);
    ui_text_maxw(a, 728, 10, a->w - 734, sb, ae->recording ? UIC_RED : UIC_GREEN);

    /* Waveform & MIDI Piano Roll Viewport */
    int dsp_w = 240;
    int wvx = 10, wvy = 44, wvw = a->w - dsp_w - 20, wvh = a->h - 202;
    if (wvh < 120) wvh = 120;
    ui_frame(a, wvx, wvy, wvw, wvh, UIC_CANVAS_BG, UIC_BORDER);
    int mid_y = wvy + wvh / 2;
    ui_rect(a, wvx + 2, mid_y, wvw - 4, 1, UIC_BORDER);

    int inner_w = wvw - 4;
    if (ae->buf.pcm && ae->view_len > 0) {
        size_t sa, sb_p;
        bool has_sel = (ae->sel_a != ae->sel_b);
        active_range(ae, &sa, &sb_p);
        for (int px = 0; px < inner_w; px++) {
            size_t f0 = ae->view_start + ((uint64_t)px * (uint64_t)ae->view_len) / (uint64_t)inner_w;
            size_t f1 = ae->view_start + ((uint64_t)(px + 1) * (uint64_t)ae->view_len) / (uint64_t)inner_w;
            if (f0 >= ae->buf.frames) break;
            if (f1 <= f0) f1 = f0 + 1;
            if (f1 > ae->buf.frames) f1 = ae->buf.frames;
            size_t step = (f1 - f0 > 32u) ? ((f1 - f0) / 32u) : 1u;
            float mn = 1.0f, mx = -1.0f;
            for (size_t fi = f0; fi < f1; fi += step) {
                float v = 0.5f * (ae->buf.pcm[fi * 2 + 0] + ae->buf.pcm[fi * 2 + 1]);
                if (v < mn) mn = v;
                if (v > mx) mx = v;
            }
            if (has_sel && f0 >= sa && f0 <= sb_p) {
                ui_rect(a, wvx + 2 + px, wvy + 2, 1, wvh - 4, 0xFF1E3A5Fu);
            }
            int y_top = mid_y - (int)(cf(mx, -1.0f, 1.0f) * (float)(wvh / 2 - 6));
            int y_bot = mid_y - (int)(cf(mn, -1.0f, 1.0f) * (float)(wvh / 2 - 6));
            if (y_bot <= y_top) y_bot = y_top + 1;
            ui_rect(a, wvx + 2 + px, y_top, 1, y_bot - y_top, UIC_ACCENT_HI);
        }
    }

    /* Overlay Recorded / Loaded MIDI Piano Roll Bars */
    if (ae->midi_count > 0u && ae->view_len > 0u) {
        size_t v_end = ae->view_start + ae->view_len;
        int roll_h = wvh - 36;
        if (roll_h < 24) roll_h = 24;
        for (size_t ni = 0u; ni < ae->midi_count; ni++) {
            const aedit_midi_note_t *mn = &ae->midi_notes[ni];
            if (mn->end_frame < ae->view_start || mn->start_frame > v_end) continue;
            size_t s0 = (mn->start_frame > ae->view_start) ? mn->start_frame : ae->view_start;
            size_t s1 = (mn->end_frame < v_end) ? mn->end_frame : v_end;
            int x0 = wvx + 2 + (int)(((uint64_t)(s0 - ae->view_start) * (uint64_t)inner_w) / ae->view_len);
            int x1 = wvx + 2 + (int)(((uint64_t)(s1 - ae->view_start) * (uint64_t)inner_w) / ae->view_len);
            int bw = x1 - x0;
            if (bw < 3) bw = 3;
            int nclamp = (mn->note < 24u) ? 24 : ((mn->note > 96u) ? 96 : (int)mn->note);
            int ny = wvy + 18 + ((96 - nclamp) * (roll_h - 6)) / 72;
            uint32_t ncol = (mn->ch == 9u) ? UIC_AMBER : 0xFF22D3EEu;
            ui_rect_clip(a->fb, a->w, a->h, x0, ny, bw, 5, ncol, wvx + 2, wvy + 2, wvx + wvw - 2, wvy + wvh - 2);
        }
        snprintf(sb, sizeof(sb), "MIDI: %zu notes (%s)", ae->midi_count, aedit_patch_name(ae->cur_patch));
        ui_text_maxw(a, wvx + 8, wvy + 6, 260, sb, 0xFF22D3EEu);
    }

    /* Chromatic Tuner & Pitch->MIDI HUD Badge */
    if (ae->tuner_hz > 20.0f || ae->pitch_to_midi) {
        char nbuf[12];
        if (ae->tuner_hz > 20.0f && ae->tuner_note >= 0) {
            ipo_midi_note_name((uint8_t)ae->tuner_note, nbuf, sizeof(nbuf));
            snprintf(sb, sizeof(sb), "Tuner:%s %.1fHz (%+dc)", nbuf, ae->tuner_hz, ae->tuner_cents);
        } else {
            ui_strlcpy(sb, "Pitch->MIDI: Listening...", sizeof(sb));
        }
        ui_text_maxw(a, wvx + wvw - 230, wvy + 6, 222, sb, ae->pitch_to_midi ? UIC_AMBER : UIC_GREEN);
    }

    /* Playhead / Record Cursor */
    size_t head = ae->recording ? ae->rec_cursor : ae->play_pos;
    if (ae->view_len > 0 && head >= ae->view_start && head <= ae->view_start + ae->view_len) {
        int phx = wvx + 2 + (int)(((uint64_t)(head - ae->view_start) * (uint64_t)inner_w) / ae->view_len);
        ui_rect(a, phx, wvy + 2, 2, wvh - 4, ae->recording ? UIC_RED : UIC_AMBER);
    }

    /* Interactive Live Instrument Piano & Drum/Chord Pads Dock */
    int py = wvy + wvh + 6;
    ui_frame(a, 10, py, wvw, 86, UIC_PANEL, UIC_BORDER);

    int pkx0 = 14;
    for (int pass = 0; pass < 2; pass++) {
        bool want_blk = (pass == 1);
        for (int s = 0; s <= 24; s++) {
            int kx, ky, kw, kh;
            bool blk;
            piano_key_rect(pkx0, py, s, &kx, &ky, &kw, &kh, &blk);
            if (blk != want_blk) continue;
            int midi_n = ae->base_octave * 12 + 12 + s;
            bool act = (midi_n >= 0 && midi_n < 128) &&
                       ((ae->synth.held_key[midi_n] > 0u) || (ae->tuner_active_note == midi_n));
            uint32_t col = act ? (blk ? UIC_AMBER : UIC_ACCENT_HI)
                               : (blk ? 0xFF1E293Bu : 0xFFE2E8F0u);
            uint32_t brd = blk ? 0xFF0F172Au : 0xFF475569u;
            ui_frame(a, kx, ky, kw, kh, col, brd);
            if (!blk && (s == 0 || s == 12 || s == 24)) {
                char nl[8];
                ipo_midi_note_name((uint8_t)midi_n, nl, sizeof(nl));
                ui_text_maxw(a, kx + 4, ky + kh - 16, kw - 4, nl, act ? 0xFFFFFFFFu : 0xFF334155u);
            }
        }
    }

    ui_draw_btn(a, 500, py + 6,  30, 22, "O-", false, false);
    ui_draw_btn(a, 532, py + 6,  30, 22, "O+", false, false);
    ui_draw_btn(a, 500, py + 32, 62, 22, "Panic", false, false);
    snprintf(sb, sizeof(sb), "Oct:%d", ae->base_octave);
    ui_text_maxw(a, 502, py + 60, 58, sb, UIC_TEXT_DIM);

    uint32_t now_pad = ui_millis();
    ui_draw_btn(a, 568, py + 6,  66, 35, "Kick",  (now_pad - ae->pad_flash_ms[0]) < 140u, false);
    ui_draw_btn(a, 638, py + 6,  66, 35, "Snare", (now_pad - ae->pad_flash_ms[1]) < 140u, false);
    ui_draw_btn(a, 568, py + 45, 66, 35, "HiHat", (now_pad - ae->pad_flash_ms[2]) < 140u, false);
    ui_draw_btn(a, 638, py + 45, 66, 35, "Chord", ae->pad_chord_held || ((now_pad - ae->pad_flash_ms[3]) < 160u), true);

    /* Bottom Edit Strip */
    int ey = py + 92;
    ui_draw_btn(a, 10,  ey, 78, 24, "Cut", false, false);
    ui_draw_btn(a, 92,  ey, 82, 24, "Copy", false, false);
    ui_draw_btn(a, 178, ey, 78, 24, "Paste", false, false);
    ui_draw_btn(a, 260, ey, 76, 24, "Mix", false, false);
    ui_draw_btn(a, 340, ey, 72, 24, "Silence", false, false);
    ui_draw_btn(a, 416, ey, 68, 24, "Reverse", false, false);
    ui_draw_btn(a, 488, ey, 84, 24, "Select All", false, false);
    ui_draw_btn(a, 578, ey, 56, 24, "Zoom+", false, false);
    ui_draw_btn(a, 638, ey, 56, 24, "Fit", false, false);

    /* Right DSP & Live MIDI Rack */
    int dx = a->w - dsp_w;
    ui_rect(a, dx, 37, dsp_w, a->h - 61, UIC_PANEL);
    ui_rect(a, dx, 37, 1, a->h - 61, UIC_BORDER);
    ui_text(a, dx + 10, 44, "DSP EFFECTS", UIC_ACCENT_HI);

    snprintf(sb, sizeof(sb), "Gain: %+.1f dB", ae->gain_db);
    ui_draw_slider(a, dx + 10, 68, dsp_w - 20, 18, (ae->gain_db + 18.0f) / 36.0f, UIC_ACCENT, sb);
    ui_draw_btn(a, dx + 10, 90, 106, 22, "Apply Gain", false, true);
    ui_draw_btn(a, dx + 122, 90, 108, 22, "Norm 0dB", false, false);

    ui_draw_btn(a, dx + 10,  118, 106, 22, "Fade In", false, false);
    ui_draw_btn(a, dx + 122, 118, 108, 22, "Fade Out", false, false);

    snprintf(sb, sizeof(sb), "Bass: %+.1f dB", ae->eq_bass_db);
    ui_draw_slider(a, dx + 10, 148, dsp_w - 20, 18, (ae->eq_bass_db + 12.0f) / 24.0f, UIC_GREEN, sb);
    snprintf(sb, sizeof(sb), "Mid: %+.1f dB", ae->eq_mid_db);
    ui_draw_slider(a, dx + 10, 170, dsp_w - 20, 18, (ae->eq_mid_db + 12.0f) / 24.0f, UIC_GREEN, sb);
    snprintf(sb, sizeof(sb), "Treb: %+.1f dB", ae->eq_treb_db);
    ui_draw_slider(a, dx + 10, 192, dsp_w - 20, 18, (ae->eq_treb_db + 12.0f) / 24.0f, UIC_GREEN, sb);
    ui_draw_btn(a, dx + 10, 214, dsp_w - 20, 22, "Apply 3-Band EQ", false, true);

    snprintf(sb, sizeof(sb), "Echo: %d%%", (int)(ae->echo_mix * 100.0f));
    ui_draw_slider(a, dx + 10, 244, dsp_w - 20, 18, ae->echo_mix / 0.8f, UIC_AMBER, sb);
    ui_draw_btn(a, dx + 10, 266, dsp_w - 20, 22, "Apply Echo", false, false);

    snprintf(sb, sizeof(sb), "Pitch/Spd: %.2fx", ae->speed_mult);
    ui_draw_slider(a, dx + 10, 296, dsp_w - 20, 18, (ae->speed_mult - 0.5f) / 1.5f, UIC_ACCENT, sb);
    ui_draw_btn(a, dx + 10, 318, dsp_w - 20, 22, "Apply Speed", false, false);

    /* LIVE RECORDING & MIDI SECTION */
    ui_rect(a, dx + 8, 344, dsp_w - 16, 1, UIC_BORDER);
    ui_text(a, dx + 10, 350, "LIVE & MIDI", UIC_ACCENT_HI);

    char b1[32], b2[32];
    snprintf(b1, sizeof(b1), "Src:%s", aedit_src_name(ae->input_src));
    ui_draw_btn(a, dx + 10,  370, 118, 22, b1, false, false);
    ui_draw_btn(a, dx + 132, 370, 98,  22, ae->overdub ? "Overdub" : "Overwrite", ae->overdub, false);

    snprintf(b1, sizeof(b1), "Inst:%s", aedit_patch_name(ae->cur_patch));
    snprintf(b2, sizeof(b2), ae->click_on ? "Click ON" : "Click %d", ae->bpm);
    ui_draw_btn(a, dx + 10,  396, 118, 22, b1, false, false);
    ui_draw_btn(a, dx + 132, 396, 98,  22, b2, ae->click_on, false);

    ui_draw_btn(a, dx + 10,  422, 108, 22, "Pitch->MIDI", ae->pitch_to_midi, false);
    ui_draw_btn(a, dx + 122, 422, 108, 22, "Render MIDI", false, false);

    bool rec_midi_on = ae->recording && (ae->input_src == AEDIT_SRC_MIDI || ae->input_src == AEDIT_SRC_MIC_MIDI);
    ui_draw_btn(a, dx + 10,  448, 108, 22, rec_midi_on ? "Stop MIDI" : "Rec MIDI", rec_midi_on, true);
    ui_draw_btn(a, dx + 122, 448, 108, 22, "Save .mid", false, false);

    ui_draw_btn(a, dx + 10,  474, 108, 22, "Load .mid", false, false);
    ui_draw_btn(a, dx + 122, 474, 108, 22, "Clear MIDI", false, false);

    ui_frame(a, dx + 10, 500, dsp_w - 20, 32, UIC_CANVAS_BG, UIC_BORDER);
    char l1[48], l2[48];
    if (ae->tuner_hz > 20.0f && ae->tuner_note >= 0) {
        char nbuf[12];
        ipo_midi_note_name((uint8_t)ae->tuner_note, nbuf, sizeof(nbuf));
        snprintf(l1, sizeof(l1), "Tune:%s %.0fHz %+dc", nbuf, ae->tuner_hz, ae->tuner_cents);
    } else {
        snprintf(l1, sizeof(l1), "MPU:%s COM2:%s UDP:5004",
                 ae->midi_info.mpu401_present ? "OK" : "--",
                 ae->midi_info.com2_present ? "OK" : "--");
    }
    snprintf(l2, sizeof(l2), "RX:%u N:%zu V:%d",
             (unsigned)ae->last_midi_rx, ae->midi_count, aedit_synth_active_voices(&ae->synth));
    ui_text_maxw(a, dx + 14, 502, dsp_w - 28, l1, (ae->tuner_hz > 20.0f) ? UIC_GREEN : UIC_TEXT_DIM);
    ui_text_maxw(a, dx + 14, 517, dsp_w - 28, l2, UIC_ACCENT_HI);

    /* Status */
    ui_rect(a, 0, a->h - 24, a->w, 24, UIC_TOOLBAR);
    ui_rect(a, 0, a->h - 24, a->w, 1, UIC_BORDER);
    ui_text_maxw(a, 10, a->h - 19, a->w - 20, ae->status, UIC_TEXT_DIM);

    ui_fdlg_draw(a, &ae->fdlg);
}

static void apply_dsp_slider(aedit_app_t *ae, int sid, float f) {
    f = cf(f, 0.0f, 1.0f);
    if (sid == 1) ae->gain_db = f * 36.0f - 18.0f;
    else if (sid == 2) ae->speed_mult = 0.5f + f * 1.5f;
    else if (sid == 3) ae->eq_bass_db = f * 24.0f - 12.0f;
    else if (sid == 4) ae->eq_mid_db = f * 24.0f - 12.0f;
    else if (sid == 5) ae->eq_treb_db = f * 24.0f - 12.0f;
    else if (sid == 6) ae->echo_mix = f * 0.8f;
}

static void trigger_pad_down(aedit_app_t *ae, int pad) {
    ae->pad_flash_ms[pad] = ui_millis();
    if (pad == 0) trigger_live_note(ae, 9u, 36u, 118u, true, IPO_MIDI_SRC_KBD);
    else if (pad == 1) trigger_live_note(ae, 9u, 38u, 114u, true, IPO_MIDI_SRC_KBD);
    else if (pad == 2) trigger_live_note(ae, 9u, 42u, 105u, true, IPO_MIDI_SRC_KBD);
    else if (pad == 3) {
        int root = ae->base_octave * 12 + 12;
        ae->pad_chord_notes[0] = root;
        ae->pad_chord_notes[1] = root + 4;
        ae->pad_chord_notes[2] = root + 7;
        ae->pad_chord_held = true;
        for (int k = 0; k < 3; k++) {
            trigger_live_note(ae, 0u, (uint8_t)ae->pad_chord_notes[k], 102u, true, IPO_MIDI_SRC_KBD);
        }
    }
}

static void release_held_inputs(aedit_app_t *ae) {
    if (ae->mouse_piano_note >= 0) {
        trigger_live_note(ae, 0u, (uint8_t)ae->mouse_piano_note, 0u, false, IPO_MIDI_SRC_KBD);
        ae->mouse_piano_note = -1;
    }
    if (ae->pad_chord_held) {
        for (int k = 0; k < 3; k++) {
            trigger_live_note(ae, 0u, (uint8_t)ae->pad_chord_notes[k], 0u, false, IPO_MIDI_SRC_KBD);
        }
        ae->pad_chord_held = false;
    }
}

static void mix_click_samples(aedit_app_t *ae, int16_t *io_pcm, size_t frames, int sr) {
    if (!ae->click_on || !ae->recording || sr <= 0) return;
    size_t fpb = (size_t)((sr * 60) / (ae->bpm > 0 ? ae->bpm : 120));
    if (fpb == 0u) fpb = (size_t)sr / 2u;
    for (size_t i = 0u; i < frames; i++) {
        if (ae->click_frame_acc >= fpb) {
            ae->click_frame_acc = 0u;
            ae->click_beep_rem = sr / 45;
            ae->click_phase = 0.0f;
        }
        ae->click_frame_acc++;
        if (ae->click_beep_rem > 0) {
            float env = (float)ae->click_beep_rem / (float)(sr / 45 + 1);
            float c = sinf(ae->click_phase) * 0.28f * env;
            ae->click_phase += 2.0f * (float)M_PI * 1000.0f / (float)sr;
            ae->click_beep_rem--;
            int32_t s0 = (int32_t)io_pcm[i * 2u + 0u] + (int32_t)(c * 32767.0f);
            int32_t s1 = (int32_t)io_pcm[i * 2u + 1u] + (int32_t)(c * 32767.0f);
            if (s0 > 32767) s0 = 32767; else if (s0 < -32768) s0 = -32768;
            if (s1 > 32767) s1 = 32767; else if (s1 < -32768) s1 = -32768;
            io_pcm[i * 2u + 0u] = (int16_t)s0;
            io_pcm[i * 2u + 1u] = (int16_t)s1;
        }
    }
}

static void record_pcm_chunk(aedit_app_t *ae, const float *hw_lr, size_t frames) {
    if (!ae->recording || frames == 0u) return;
    float syn[1024 * 2];
    size_t off = 0u;
    while (off < frames) {
        size_t chunk = (frames - off > 1024u) ? 1024u : (frames - off);
        size_t need = ae->rec_cursor + chunk;
        if (!aedit_ensure_pcm_cap(&ae->buf, need)) { stop_record(ae); return; }

        aedit_synth_render_stereo(&ae->synth, syn, chunk);

        /* Acoustic Pitch->MIDI detector when capture signal present */
        if (hw_lr && chunk >= 256u) {
            int pnote = -1, pcents = 0;
            float hz = aedit_detect_pitch_hz(hw_lr + off * 2u, chunk, ae->buf.sample_rate, &pnote, &pcents);
            ae->tuner_hz = hz;
            if (hz > 20.0f && pnote >= 0) {
                ae->tuner_note = pnote;
                ae->tuner_cents = pcents;
                if (ae->pitch_to_midi && pnote != ae->tuner_active_note) {
                    if (ae->tuner_active_note >= 0) {
                        handle_midi_event(ae, 0x80u, (uint8_t)ae->tuner_active_note, 0u, IPO_MIDI_SRC_AUDIO_PITCH);
                    }
                    handle_midi_event(ae, 0x90u, (uint8_t)pnote, 108u, IPO_MIDI_SRC_AUDIO_PITCH);
                    ae->tuner_active_note = pnote;
                }
            } else if (ae->pitch_to_midi && ae->tuner_active_note >= 0) {
                handle_midi_event(ae, 0x80u, (uint8_t)ae->tuner_active_note, 0u, IPO_MIDI_SRC_AUDIO_PITCH);
                ae->tuner_active_note = -1;
            }
        }

        int16_t mon[1024 * 2];
        bool has_mon = (ae->overdub || aedit_synth_active_voices(&ae->synth) > 0 || ae->click_on);
        for (size_t i = 0u; i < chunk * 2u; i++) {
            float cap_s = hw_lr ? hw_lr[off * 2u + i] : 0.0f;
            float s_sample = cap_s + syn[i];
            float out_v = ae->overdub ? (ae->buf.pcm[ae->rec_cursor * 2u + i] + s_sample) : s_sample;
            ae->buf.pcm[ae->rec_cursor * 2u + i] = cf(out_v, -1.0f, 1.0f);
            float mv = ae->overdub ? cf(ae->buf.pcm[ae->rec_cursor * 2u + i], -1.0f, 1.0f) : cf(syn[i], -1.0f, 1.0f);
            mon[i] = (int16_t)(mv * 32767.0f);
        }
        ae->rec_cursor += chunk;
        if (ae->rec_cursor > ae->buf.frames) ae->buf.frames = ae->rec_cursor;
        ae->view_start = 0u;
        ae->view_len = ae->buf.frames;
        ae->play_pos = ae->rec_cursor;

        if (has_mon) {
            aedit_ensure_monitor_open(ae, (uint32_t)(ae->buf.sample_rate > 0 ? ae->buf.sample_rate : 44100));
            if (ae->audio_open) {
                mix_click_samples(ae, mon, chunk, ae->buf.sample_rate);
                (void)ipo_audio_write(ae->ahandle, mon, chunk * 2u * sizeof(int16_t));
            }
        }
        off += chunk;
    }
}

static bool s_started_midi = false;

static void stop_midi_driver(void) {
    if (s_started_midi) {
        (void)ipo_driver_unregister("midi");
        s_started_midi = false;
    }
}

static void ensure_midi_driver(ipo_midi_info_t *out_info) {
    if (ipo_midi_get_info(out_info) == 0) {
        return;
    }
    char *margv[2] = { "/drivers/midi", NULL };
    int pid = ipo_exec("/drivers/midi", 1, margv);
    if (pid >= 0 && ipo_midi_get_info(out_info) == 0) {
        s_started_midi = true;
        atexit(stop_midi_driver);
    }
}

int main(int argc, char **argv) {
    ui_loc_load();
    ipo_app_win_t *a = ui_win_create(UI_TR("aedit.win", "WaveCraft - Audio & EQ Studio"), 960, 560);
    if (!a) { ui_loc_free(); return 1; }

    aedit_app_t *ae = (aedit_app_t *)calloc(1, sizeof(aedit_app_t));
    if (!ae) { ui_win_destroy(a); ui_loc_free(); return 1; }
    ae->speed_mult = 1.0f;
    ae->echo_mix = 0.35f;
    ae->base_octave = 3;
    ae->bpm = 120;
    ae->mouse_piano_note = -1;
    ae->tuner_note = -1;
    ae->tuner_active_note = -1;
    memset(ae->kbd_held_note, -1, sizeof(ae->kbd_held_note));
    for (int ch = 0; ch < 16; ch++) {
        for (int n = 0; n < 128; n++) ae->open_note_idx[ch][n] = -1;
    }
    aedit_synth_init(&ae->synth, 44100u);
    aedit_udp_midi_open(&ae->udp_midi, 5004u);
    ensure_midi_driver(&ae->midi_info);
    ae->midi_cursor = ae->midi_info.rx_events;

    if (argc >= 2 && argv[1] && argv[1][0]) {
        snprintf(ae->status, sizeof(ae->status), "Opening %s...", ui_path_basename(argv[1]));
        draw_aedit_ui(a, ae);
        ui_win_present(a);
        open_audio_file(ae, argv[1]);
    } else {
        generate_test_wave(ae, 22050, 2.0f);
    }
    (void)ipo_mic_get_info(&ae->minfo);

    ui_event_t evs[32];
    while (a->running) {
        int nev = ui_win_poll(a, evs, 32);
        for (int i = 0; i < nev; i++) {
            ui_event_t *e = &evs[i];
            if (e->type == UIEV_QUIT) { a->running = false; break; }
            if (ui_fdlg_event(a, &ae->fdlg, e)) {
                if (ae->fdlg.accepted) {
                    ae->fdlg.accepted = false;
                    snprintf(ae->status, sizeof(ae->status), ae->dlg_mode == 1 ? "Opening %s..." : "Saving %s...",
                             ui_path_basename(ae->fdlg.result_path));
                    draw_aedit_ui(a, ae);
                    ui_win_present(a);
                    if (ae->dlg_mode == 1) open_audio_file(ae, ae->fdlg.result_path);
                    else if (ae->dlg_mode == 4) {
                        if (aedit_mid_save(ae->fdlg.result_path, ae->midi_notes, ae->midi_count,
                                           ae->buf.sample_rate > 0 ? ae->buf.sample_rate : 44100, ae->bpm)) {
                            (void)ui_str_set(&ae->cur_path, ae->fdlg.result_path);
                            snprintf(ae->status, sizeof(ae->status), "Saved MIDI (%zu notes): %s",
                                     ae->midi_count, ui_path_basename(ae->fdlg.result_path));
                        } else {
                            ui_strlcpy(ae->status, "Error saving MIDI (.mid) file", sizeof(ae->status));
                        }
                    } else {
                        bool f32 = (ae->dlg_mode == 3);
                        if (ipo_aud_buf_save_wav(ae->fdlg.result_path, &ae->buf, f32)) {
                            (void)ui_str_set(&ae->cur_path, ae->fdlg.result_path);
                            snprintf(ae->status, sizeof(ae->status), "Saved (%s): %s", f32 ? "Float32" : "PCM16", ui_path_basename(ae->fdlg.result_path));
                        } else {
                            ui_strlcpy(ae->status, "Error saving WAV file", sizeof(ae->status));
                        }
                    }
                }
                continue;
            }
            if (e->type == UIEV_KEY_DOWN) {
                if (e->key == UIK_SPACE) toggle_play(ae);
                else if (e->ctrl && (e->ch == 'z' || e->ch == 'Z')) do_undo(ae);
                else if (e->ctrl && (e->ch == 'c' || e->ch == 'C')) edit_cut_copy_paste(ae, 0);
                else if (e->ctrl && (e->ch == 'x' || e->ch == 'X')) edit_cut_copy_paste(ae, 1);
                else if (e->ctrl && (e->ch == 'v' || e->ch == 'V')) edit_cut_copy_paste(ae, 2);
                else if (e->ctrl && (e->ch == 'a' || e->ch == 'A')) { ae->sel_a = 0; ae->sel_b = ae->buf.frames; }
                else if (!e->ctrl && !e->alt && e->ch == '[') {
                    if (ae->base_octave > 1) ae->base_octave--;
                    snprintf(ae->status, sizeof(ae->status), "Keyboard Piano Octave: %d", ae->base_octave);
                } else if (!e->ctrl && !e->alt && e->ch == ']') {
                    if (ae->base_octave < 6) ae->base_octave++;
                    snprintf(ae->status, sizeof(ae->status), "Keyboard Piano Octave: %d", ae->base_octave);
                } else if (!e->ctrl && !e->alt && e->ch != 0) {
                    int semi = aedit_kbd_char_to_semi(e->ch);
                    if (semi >= 0) {
                        unsigned char kc = (e->ch >= 'a' && e->ch <= 'z') ? (unsigned char)(e->ch - 32) : (unsigned char)e->ch;
                        if (ae->kbd_held_note[kc] < 0) {
                            int mn = ae->base_octave * 12 + 12 + semi;
                            if (mn >= 0 && mn <= 127) {
                                ae->kbd_held_note[kc] = mn;
                                trigger_live_note(ae, 0u, (uint8_t)mn, 110u, true, IPO_MIDI_SRC_KBD);
                            }
                        }
                    }
                }
            } else if (e->type == UIEV_KEY_UP && e->ch != 0) {
                unsigned char kc = (e->ch >= 'a' && e->ch <= 'z') ? (unsigned char)(e->ch - 32) : (unsigned char)e->ch;
                if (ae->kbd_held_note[kc] >= 0) {
                    trigger_live_note(ae, 0u, (uint8_t)ae->kbd_held_note[kc], 0u, false, IPO_MIDI_SRC_KBD);
                    ae->kbd_held_note[kc] = -1;
                }
            } else if (e->type == UIEV_MOUSE_WHEEL && ae->buf.frames > 64u) {
                size_t mid = ae->view_start + ae->view_len / 2u;
                size_t nlen = (e->dz > 0) ? (ae->view_len * 3u) / 4u : (ae->view_len * 4u) / 3u;
                if (nlen < 64u) nlen = 64u;
                if (nlen > ae->buf.frames) nlen = ae->buf.frames;
                ae->view_len = nlen;
                ae->view_start = (mid > nlen / 2u) ? (mid - nlen / 2u) : 0u;
                if (ae->view_start + nlen > ae->buf.frames) ae->view_start = ae->buf.frames - nlen;
            } else if (e->type == UIEV_MOUSE_DOWN && e->button == 1) {
                int dsp_w = 240, wvx = 10, wvy = 44, wvw = a->w - dsp_w - 20, wvh = a->h - 202;
                if (wvh < 120) wvh = 120;
                int py = wvy + wvh + 6, ey = py + 92, dx = a->w - dsp_w;

                if (e->y < 36) {
                    if (ui_in_rect(e->x, e->y, 8, 6, 78, 24)) { ae->dlg_mode = 1; ui_fdlg_open(&ae->fdlg, false, "/home/user/Music", "", ".wav|.aiff|.au|.aac|.m4a|.mid|.midi"); }
                    else if (ui_in_rect(e->x, e->y, 90, 6, 84, 24)) { ae->dlg_mode = 2; ui_fdlg_open(&ae->fdlg, true, "/home/user/Music", "mix.wav", ""); }
                    else if (ui_in_rect(e->x, e->y, 178, 6, 86, 24)) { ae->dlg_mode = 3; ui_fdlg_open(&ae->fdlg, true, "/home/user/Music", "mix_f32.wav", ""); }
                    else if (ui_in_rect(e->x, e->y, 268, 6, 70, 24)) generate_test_wave(ae, 22050, 2.0f);
                    else if (ui_in_rect(e->x, e->y, 342, 6, 72, 24)) do_undo(ae);
                    else if (ui_in_rect(e->x, e->y, 420, 6, 74, 24)) toggle_play(ae);
                    else if (ui_in_rect(e->x, e->y, 498, 6, 56, 24)) {
                        if (ae->recording) stop_record(ae);
                        ae->playing = false; ae->play_pos = 0;
                        aedit_synth_all_notes_off(&ae->synth);
                        aedit_close_monitor(ae);
                    } else if (ui_in_rect(e->x, e->y, 560, 6, 84, 24)) {
                        toggle_record(ae);
                    }
                } else if (ui_in_rect(e->x, e->y, wvx, wvy, wvw, wvh) && ae->view_len > 0) {
                    float f = cf((float)(e->x - wvx - 2) / (float)(wvw - 4), 0.0f, 1.0f);
                    size_t pos = ae->view_start + (size_t)(f * (float)ae->view_len);
                    ae->dragging_sel = true; ae->drag_anchor = pos;
                    ae->sel_a = pos; ae->sel_b = pos; ae->play_pos = pos;
                } else if (ui_in_rect(e->x, e->y, 10, py, wvw, 86)) {
                    int semi = piano_hit_test(e->x, e->y, 14, py);
                    if (semi >= 0) {
                        int mn = ae->base_octave * 12 + 12 + semi;
                        if (mn >= 0 && mn <= 127) {
                            release_held_inputs(ae);
                            ae->mouse_piano_note = mn;
                            trigger_live_note(ae, 0u, (uint8_t)mn, 112u, true, IPO_MIDI_SRC_KBD);
                            char nl[12]; ipo_midi_note_name((uint8_t)mn, nl, sizeof(nl));
                            snprintf(ae->status, sizeof(ae->status), "Played %s (%s)", nl, aedit_patch_name(ae->cur_patch));
                        }
                    } else if (ui_in_rect(e->x, e->y, 500, py + 6, 30, 22)) {
                        if (ae->base_octave > 1) ae->base_octave--;
                    } else if (ui_in_rect(e->x, e->y, 532, py + 6, 30, 22)) {
                        if (ae->base_octave < 6) ae->base_octave++;
                    } else if (ui_in_rect(e->x, e->y, 500, py + 32, 62, 22)) {
                        release_held_inputs(ae);
                        aedit_synth_all_notes_off(&ae->synth);
                        ui_strlcpy(ae->status, "All MIDI notes off", sizeof(ae->status));
                    } else if (ui_in_rect(e->x, e->y, 568, py + 6, 66, 35)) trigger_pad_down(ae, 0);
                    else if (ui_in_rect(e->x, e->y, 638, py + 6, 66, 35)) trigger_pad_down(ae, 1);
                    else if (ui_in_rect(e->x, e->y, 568, py + 45, 66, 35)) trigger_pad_down(ae, 2);
                    else if (ui_in_rect(e->x, e->y, 638, py + 45, 66, 35)) trigger_pad_down(ae, 3);
                } else if (ui_in_rect(e->x, e->y, 10, ey, wvw, 26)) {
                    if (ui_in_rect(e->x, e->y, 10, ey, 78, 24)) edit_cut_copy_paste(ae, 1);
                    else if (ui_in_rect(e->x, e->y, 92, ey, 82, 24)) edit_cut_copy_paste(ae, 0);
                    else if (ui_in_rect(e->x, e->y, 178, ey, 78, 24)) edit_cut_copy_paste(ae, 2);
                    else if (ui_in_rect(e->x, e->y, 260, ey, 76, 24)) edit_cut_copy_paste(ae, 3);
                    else if (ui_in_rect(e->x, e->y, 340, ey, 72, 24)) apply_silence(ae);
                    else if (ui_in_rect(e->x, e->y, 416, ey, 68, 24)) apply_reverse(ae);
                    else if (ui_in_rect(e->x, e->y, 488, ey, 84, 24)) { ae->sel_a = 0; ae->sel_b = ae->buf.frames; }
                    else if (ui_in_rect(e->x, e->y, 578, ey, 56, 24) && ae->view_len > 128u) {
                        size_t mid = ae->view_start + ae->view_len / 2u;
                        ae->view_len /= 2u;
                        ae->view_start = (mid > ae->view_len / 2u) ? (mid - ae->view_len / 2u) : 0u;
                    } else if (ui_in_rect(e->x, e->y, 638, ey, 56, 24)) {
                        ae->view_start = 0; ae->view_len = ae->buf.frames;
                    }
                } else if (e->x >= dx) {
                    if (ui_in_rect(e->x, e->y, dx + 10, 68, dsp_w - 20, 18)) { ae->drag_slider = 1; apply_dsp_slider(ae, 1, (float)(e->x - dx - 10) / (float)(dsp_w - 20)); }
                    else if (ui_in_rect(e->x, e->y, dx + 10, 90, 106, 22)) apply_gain_norm(ae, false);
                    else if (ui_in_rect(e->x, e->y, dx + 122, 90, 108, 22)) apply_gain_norm(ae, true);
                    else if (ui_in_rect(e->x, e->y, dx + 10, 118, 106, 22)) apply_fade(ae, false);
                    else if (ui_in_rect(e->x, e->y, dx + 122, 118, 108, 22)) apply_fade(ae, true);
                    else if (ui_in_rect(e->x, e->y, dx + 10, 148, dsp_w - 20, 18)) { ae->drag_slider = 3; apply_dsp_slider(ae, 3, (float)(e->x - dx - 10) / (float)(dsp_w - 20)); }
                    else if (ui_in_rect(e->x, e->y, dx + 10, 170, dsp_w - 20, 18)) { ae->drag_slider = 4; apply_dsp_slider(ae, 4, (float)(e->x - dx - 10) / (float)(dsp_w - 20)); }
                    else if (ui_in_rect(e->x, e->y, dx + 10, 192, dsp_w - 20, 18)) { ae->drag_slider = 5; apply_dsp_slider(ae, 5, (float)(e->x - dx - 10) / (float)(dsp_w - 20)); }
                    else if (ui_in_rect(e->x, e->y, dx + 10, 214, dsp_w - 20, 22)) apply_eq_3band(ae);
                    else if (ui_in_rect(e->x, e->y, dx + 10, 244, dsp_w - 20, 18)) { ae->drag_slider = 6; apply_dsp_slider(ae, 6, (float)(e->x - dx - 10) / (float)(dsp_w - 20)); }
                    else if (ui_in_rect(e->x, e->y, dx + 10, 266, dsp_w - 20, 22)) apply_echo(ae);
                    else if (ui_in_rect(e->x, e->y, dx + 10, 296, dsp_w - 20, 18)) { ae->drag_slider = 2; apply_dsp_slider(ae, 2, (float)(e->x - dx - 10) / (float)(dsp_w - 20)); }
                    else if (ui_in_rect(e->x, e->y, dx + 10, 318, dsp_w - 20, 22)) apply_speed_resample(ae);
                    else if (ui_in_rect(e->x, e->y, dx + 10, 370, 118, 22)) {
                        ae->input_src = (ae->input_src + 1) % AEDIT_SRC_COUNT;
                        if (ae->input_src != AEDIT_SRC_MIDI) apply_hw_mic_source(ae);
                        snprintf(ae->status, sizeof(ae->status), "Capture input source: %s", aedit_src_name(ae->input_src));
                    } else if (ui_in_rect(e->x, e->y, dx + 132, 370, 98, 22)) {
                        ae->overdub = !ae->overdub;
                        snprintf(ae->status, sizeof(ae->status), "Record mode: %s", ae->overdub ? "Overdub Mix" : "Overwrite");
                    } else if (ui_in_rect(e->x, e->y, dx + 10, 396, 118, 22)) {
                        ae->cur_patch = (uint8_t)((ae->cur_patch + 1u) % AEDIT_PATCH_COUNT);
                        ae->synth.default_patch = ae->cur_patch;
                        snprintf(ae->status, sizeof(ae->status), "Instrument patch: %s", aedit_patch_name(ae->cur_patch));
                    } else if (ui_in_rect(e->x, e->y, dx + 132, 396, 98, 22)) {
                        ae->click_on = !ae->click_on;
                        snprintf(ae->status, sizeof(ae->status), "Metronome click %s (%d BPM)", ae->click_on ? "ON" : "OFF", ae->bpm);
                    } else if (ui_in_rect(e->x, e->y, dx + 10, 422, 108, 22)) {
                        ae->pitch_to_midi = !ae->pitch_to_midi;
                        if (!ae->pitch_to_midi && ae->tuner_active_note >= 0) {
                            handle_midi_event(ae, 0x80u, (uint8_t)ae->tuner_active_note, 0u, IPO_MIDI_SRC_AUDIO_PITCH);
                            ae->tuner_active_note = -1;
                        }
                        snprintf(ae->status, sizeof(ae->status), "Acoustic Pitch->MIDI %s", ae->pitch_to_midi ? "ON" : "OFF");
                    } else if (ui_in_rect(e->x, e->y, dx + 122, 422, 108, 22)) {
                        render_midi_notes_to_buf(ae);
                    } else if (ui_in_rect(e->x, e->y, dx + 10, 448, 108, 22)) {
                        if (ae->recording && (ae->input_src == AEDIT_SRC_MIDI || ae->input_src == AEDIT_SRC_MIC_MIDI)) {
                            stop_record(ae);
                        } else {
                            if (ae->input_src != AEDIT_SRC_MIDI && ae->input_src != AEDIT_SRC_MIC_MIDI) {
                                ae->input_src = AEDIT_SRC_MIDI;
                            }
                            if (!ae->recording) toggle_record(ae);
                        }
                    } else if (ui_in_rect(e->x, e->y, dx + 122, 448, 108, 22)) {
                        ae->dlg_mode = 4;
                        ui_fdlg_open(&ae->fdlg, true, "/home/user/Music", "song.mid", "");
                    } else if (ui_in_rect(e->x, e->y, dx + 10, 474, 108, 22)) {
                        ae->dlg_mode = 1;
                        ui_fdlg_open(&ae->fdlg, false, "/home/user/Music", "", ".mid|.midi|.wav");
                    } else if (ui_in_rect(e->x, e->y, dx + 122, 474, 108, 22)) {
                        clear_midi_notes(ae);
                        ui_strlcpy(ae->status, "Cleared MIDI note track", sizeof(ae->status));
                    }
                }
            } else if (e->type == UIEV_MOUSE_MOVE) {
                int dsp_w = 240, wvx = 10, wvw = a->w - dsp_w - 20, dx = a->w - dsp_w;
                if (ae->dragging_sel && ae->view_len > 0) {
                    float f = cf((float)(e->x - wvx - 2) / (float)(wvw - 4), 0.0f, 1.0f);
                    size_t pos = ae->view_start + (size_t)(f * (float)ae->view_len);
                    ae->sel_a = ae->drag_anchor; ae->sel_b = pos;
                } else if (ae->drag_slider > 0) {
                    apply_dsp_slider(ae, ae->drag_slider, (float)(e->x - dx - 10) / (float)(dsp_w - 20));
                }
            } else if (e->type == UIEV_MOUSE_UP) {
                ae->dragging_sel = false;
                ae->drag_slider = 0;
                release_held_inputs(ae);
            }
        }

        /* Poll Kernel MIDI Driver (MPU-401 / COM2 Serial / Loopback) & UDP MIDI Port 5004 */
        ipo_midi_event_t mevs[16];
        int nm_drv = ipo_midi_read(mevs, 16u, &ae->midi_cursor);
        for (int mi = 0; mi < nm_drv; mi++) {
            handle_midi_event(ae, mevs[mi].status, mevs[mi].data1, mevs[mi].data2, mevs[mi].source);
        }
        int nm_udp = aedit_udp_midi_poll(&ae->udp_midi, mevs, 16);
        for (int mi = 0; mi < nm_udp; mi++) {
            handle_midi_event(ae, mevs[mi].status, mevs[mi].data1, mevs[mi].data2, IPO_MIDI_SRC_UDP);
        }

        /* Capture Processing (Hardware Stream or Pure MIDI Timebase) */
        if (ae->recording) {
            if (ae->mhandle != 0u) {
                float mtmp[1024 * 2];
                for (int iter = 0; iter < 4; iter++) {
                    int got = ipo_mic_read_f32(ae->mhandle, mtmp, 1024u);
                    if (got <= 0) break;
                    record_pcm_chunk(ae, mtmp, (size_t)got);
                    if (!ae->recording) break;
                }
            } else {
                uint32_t now_r = ui_millis();
                size_t sr = (size_t)(ae->buf.sample_rate > 0 ? ae->buf.sample_rate : 44100);
                size_t target = ae->rec_start_cursor + (size_t)(((uint64_t)(now_r - ae->rec_start_ms) * (uint64_t)sr) / 1000u);
                if (target > ae->rec_cursor) {
                    size_t delta = target - ae->rec_cursor;
                    if (delta > sr / 4u) delta = sr / 4u;
                    record_pcm_chunk(ae, NULL, delta);
                }
            }
        } else if (ae->playing && ae->buf.pcm && ae->play_pos + 1024u <= ae->buf.frames) {
            /* Update Chromatic Tuner while previewing recorded/loaded audio */
            int pn = -1, pc = 0;
            float hz = aedit_detect_pitch_hz(ae->buf.pcm + ae->play_pos * 2u, 1024u, ae->buf.sample_rate, &pn, &pc);
            if (hz > 20.0f && pn >= 0) {
                ae->tuner_hz = hz; ae->tuner_note = pn; ae->tuner_cents = pc;
            }
        }

        uint32_t now_mic = ui_millis();
        if (now_mic - ae->last_mic_poll_ms >= 80u) {
            ae->last_mic_poll_ms = now_mic;
            (void)ipo_mic_get_info(&ae->minfo);
            (void)ipo_midi_get_info(&ae->midi_info);
        }

        /* Audio Output Engine: Playback + Live Polyphonic Synth Monitoring */
        int active_v = aedit_synth_active_voices(&ae->synth);
        if (!ae->recording && (ae->playing || active_v > 0)) {
            int sr = (ae->buf.sample_rate > 0) ? ae->buf.sample_rate : 44100;
            aedit_ensure_monitor_open(ae, (uint32_t)sr);
            if (ae->audio_open) {
                ipo_audio_clock_t clk;
                memset(&clk, 0, sizeof(clk));
                clk.struct_size = (uint32_t)sizeof(clk);
                uint32_t q = 0u;
                if (ipo_audio_get_clock(ae->ahandle, &clk) == IPO_AUDIO_OK) q = clk.queued_frames;
                if (q < (uint32_t)(sr / 10)) {
                    size_t chunk = 512u;
                    if (ae->playing && ae->buf.pcm) {
                        size_t rem = (ae->buf.frames > ae->play_pos) ? (ae->buf.frames - ae->play_pos) : 0u;
                        chunk = rem > 1024u ? 1024u : rem;
                    }
                    if (chunk > 0u) {
                        float syn[1024 * 2];
                        if (active_v > 0) aedit_synth_render_stereo(&ae->synth, syn, chunk);
                        else memset(syn, 0, chunk * 2u * sizeof(float));
                        int16_t tmp[1024 * 2];
                        for (size_t k = 0u; k < chunk * 2u; k++) {
                            float bv = (ae->playing && ae->buf.pcm) ? ae->buf.pcm[ae->play_pos * 2u + k] : 0.0f;
                            float v = cf(bv + syn[k], -1.0f, 1.0f);
                            tmp[k] = (int16_t)(v * 32767.0f);
                        }
                        (void)ipo_audio_write(ae->ahandle, tmp, chunk * 2u * sizeof(int16_t));
                        if (ae->playing && ae->buf.pcm) ae->play_pos += chunk;
                    } else if (ae->playing) {
                        ae->playing = false; ae->play_pos = 0u;
                        if (active_v == 0) aedit_close_monitor(ae);
                    }
                }
            }
        }

        draw_aedit_ui(a, ae);
        ui_win_present(a);
        ui_yield();
    }

    if (ae->recording) stop_record(ae);
    aedit_close_monitor(ae);
    aedit_udp_midi_close(&ae->udp_midi);
    stop_midi_driver();
    free(ae->midi_notes);
    free(ae->cur_path);
    ipo_aud_buf_free(&ae->buf);
    ipo_aud_buf_free(&ae->clipboard);
    free_all_undos(ae);
    ui_fdlg_free(&ae->fdlg);
    free(ae);
    ui_loc_free();
    ui_win_destroy(a);
    return 0;
}
