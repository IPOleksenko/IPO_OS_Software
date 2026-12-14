#include "aedit_midi.h"

#include <sys/socket.h>
#include <netinet/in.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

const char *aedit_patch_name(uint8_t patch) {
    static const char *const k_names[AEDIT_PATCH_COUNT] = {
        "Piano", "Organ", "Guitar", "Synth", "Bass", "Strings", "Drums", "Pluck"
    };
    return (patch < AEDIT_PATCH_COUNT) ? k_names[patch] : "Piano";
}

const char *aedit_src_name(int src) {
    switch (src) {
    case AEDIT_SRC_MIC:      return "Mic";
    case AEDIT_SRC_LINE_IN:  return "Line-In";
    case AEDIT_SRC_MIX:      return "Mix";
    case AEDIT_SRC_MIDI:     return "MIDI";
    case AEDIT_SRC_MIC_MIDI: return "Mic+MIDI";
    default:                 return "Mic";
    }
}

void aedit_synth_init(aedit_synth_t *s, uint32_t sample_rate) {
    memset(s, 0, sizeof(*s));
    s->sample_rate = sample_rate ? sample_rate : 44100u;
    s->default_patch = 0u;
}

static inline uint32_t voice_rng_step(uint32_t *st) {
    uint32_t x = *st ? *st : 0x12345678u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *st = x;
    return x;
}

void aedit_synth_note_on(aedit_synth_t *s, uint8_t ch, uint8_t note, uint8_t vel, uint8_t patch) {
    if (!s || vel == 0u) {
        aedit_synth_note_off(s, ch, note);
        return;
    }
    note &= 0x7Fu;
    s->held_key[note] = vel;

    int slot = -1;
    float best_score = 1e9f;
    for (int i = 0; i < AEDIT_MAX_VOICES; i++) {
        if (!s->voices[i].active) { slot = i; break; }
        /* Re-trigger same note/channel cleanly first, or steal oldest released/quietest */
        if (s->voices[i].note == note && s->voices[i].ch == ch) { slot = i; break; }
        float sc = (s->voices[i].held ? 100.0f : 0.0f) + s->voices[i].env * 10.0f - s->voices[i].age_sec;
        if (sc < best_score) { best_score = sc; slot = i; }
    }
    if (slot < 0) slot = 0;

    aedit_voice_t *v = &s->voices[slot];
    memset(v, 0, sizeof(*v));
    v->active = true;
    v->held = true;
    v->note = note;
    v->ch = ch & 0x0Fu;
    v->patch = (ch == 9u) ? 6u : (patch % AEDIT_PATCH_COUNT);
    v->vel = vel;
    v->freq = ipo_midi_note_freq(note);
    v->rng = (uint32_t)(note * 2654435761u) ^ 0x9E3779B9u;
}

void aedit_synth_note_off(aedit_synth_t *s, uint8_t ch, uint8_t note) {
    if (!s) return;
    note &= 0x7Fu;
    s->held_key[note] = 0u;
    for (int i = 0; i < AEDIT_MAX_VOICES; i++) {
        if (s->voices[i].active && s->voices[i].note == note && s->voices[i].ch == (ch & 0x0Fu)) {
            s->voices[i].held = false;
        }
    }
}

void aedit_synth_all_notes_off(aedit_synth_t *s) {
    if (!s) return;
    memset(s->held_key, 0, sizeof(s->held_key));
    for (int i = 0; i < AEDIT_MAX_VOICES; i++) {
        s->voices[i].held = false;
    }
}

int aedit_synth_active_voices(const aedit_synth_t *s) {
    if (!s) return 0;
    int cnt = 0;
    for (int i = 0; i < AEDIT_MAX_VOICES; i++) {
        if (s->voices[i].active) cnt++;
    }
    return cnt;
}

static inline float fast_sinf(float x) {
    /* Normalize x in [0, 1) cycles to [-1, 1] accurate polynomial approximation (~0.001 error, ultra-fast) */
    x -= floorf(x);
    float t = x * 2.0f - 1.0f; /* -1..1 */
    float s = 4.0f * t * (1.0f - fabsf(t));
    return 0.775f * s + 0.225f * s * fabsf(s);
}

void aedit_synth_render_stereo(aedit_synth_t *s, float *out_lr, size_t frames) {
    if (!s || !out_lr || frames == 0u) return;
    float sr = (float)(s->sample_rate ? s->sample_rate : 44100u);
    float dt = 1.0f / sr;
    float bend_mul = (s->pitch_bend_semi != 0.0f) ? powf(2.0f, s->pitch_bend_semi / 12.0f) : 1.0f;

    for (size_t f = 0u; f < frames; f++) {
        float acc_l = 0.0f, acc_r = 0.0f;
        for (int vi = 0; vi < AEDIT_MAX_VOICES; vi++) {
            aedit_voice_t *v = &s->voices[vi];
            if (!v->active) continue;

            v->age_sec += dt;
            if (!v->held) v->rel_sec += dt;

            float atk_s = 0.004f, rel_s = 0.24f, decay_rate = 1.2f, sustain = 0.25f;
            switch (v->patch) {
            case 1: atk_s = 0.008f; rel_s = 0.08f; decay_rate = 0.0f; sustain = 1.0f; break; /* Organ */
            case 2: atk_s = 0.003f; rel_s = 0.28f; decay_rate = 2.6f; sustain = 0.08f; break; /* Guitar */
            case 3: atk_s = 0.012f; rel_s = 0.30f; decay_rate = 0.8f; sustain = 0.65f; break; /* Synth */
            case 4: atk_s = 0.005f; rel_s = 0.16f; decay_rate = 2.0f; sustain = 0.45f; break; /* Bass */
            case 5: atk_s = 0.140f; rel_s = 0.45f; decay_rate = 0.2f; sustain = 0.85f; break; /* Strings */
            case 6: atk_s = 0.001f; rel_s = 0.18f; decay_rate = 9.0f; sustain = 0.02f; break; /* Drums */
            case 7: atk_s = 0.002f; rel_s = 0.22f; decay_rate = 4.2f; sustain = 0.04f; break; /* Pluck */
            default: atk_s = 0.004f; rel_s = 0.26f; decay_rate = 1.6f; sustain = 0.18f; break; /* Piano */
            }

            float e = 1.0f;
            if (v->age_sec < atk_s) {
                e = v->age_sec / atk_s;
            } else if (decay_rate > 0.0f) {
                e = sustain + (1.0f - sustain) * expf(-(v->age_sec - atk_s) * decay_rate);
            }
            if (!v->held) {
                float r_fac = 1.0f - (v->rel_sec / rel_s);
                if (r_fac <= 0.0f) { v->active = false; continue; }
                e *= r_fac * r_fac;
            } else if (v->patch == 6 && v->age_sec > 0.45f) {
                v->active = false; continue;
            }
            v->env = e;

            float amp = e * ((float)v->vel / 127.0f) * 0.26f;
            float freq = v->freq * bend_mul;
            float sig = 0.0f;

            if (v->patch == 0) {
                /* Piano: warm fundamental + 2nd + 3rd harmonic hammer shimmer */
                float h2 = expf(-v->age_sec * 4.5f) * 0.35f;
                float h3 = expf(-v->age_sec * 8.0f) * 0.14f;
                sig = fast_sinf(v->phase) + h2 * fast_sinf(v->phase * 2.0f) + h3 * fast_sinf(v->phase * 3.0f);
                v->phase += freq * dt;
            } else if (v->patch == 1) {
                /* Tonewheel Organ: B3 drawbar harmonic blend */
                sig = 0.65f * fast_sinf(v->phase) + 0.35f * fast_sinf(v->phase * 2.0f) +
                      0.22f * fast_sinf(v->phase * 3.0f) + 0.12f * fast_sinf(v->phase * 4.0f);
                v->phase += freq * dt;
            } else if (v->patch == 2) {
                /* Electric / Acoustic Guitar: bright harmonic blend with soft saturation */
                float bright = expf(-v->age_sec * 5.0f);
                float raw = fast_sinf(v->phase) + (0.45f * bright + 0.12f) * fast_sinf(v->phase * 2.0f) +
                            0.25f * bright * fast_sinf(v->phase * 3.0f) + 0.12f * bright * fast_sinf(v->phase * 5.0f);
                sig = raw / (1.0f + 0.35f * fabsf(raw));
                v->phase += freq * dt;
            } else if (v->patch == 3) {
                /* Detuned Dual Saw Synth + sweeping 1-pole lowpass */
                float s1 = 2.0f * (v->phase - floorf(v->phase)) - 1.0f;
                float s2 = 2.0f * (v->phase2 - floorf(v->phase2)) - 1.0f;
                float raw = 0.5f * (s1 + s2);
                float cutoff = 0.12f + 0.35f * expf(-v->age_sec * 3.5f);
                v->lpf += cutoff * (raw - v->lpf);
                sig = v->lpf;
                v->phase += freq * 0.996f * dt;
                v->phase2 += freq * 1.004f * dt;
            } else if (v->patch == 4) {
                /* Sub / Synth Bass */
                float sub = fast_sinf(v->phase) + 0.38f * expf(-v->age_sec * 6.0f) * fast_sinf(v->phase * 2.0f);
                sig = sub;
                v->phase += freq * dt;
            } else if (v->patch == 5) {
                /* Strings Ensemble */
                float a1 = 2.0f * (v->phase - floorf(v->phase)) - 1.0f;
                float a2 = 2.0f * (v->phase2 - floorf(v->phase2)) - 1.0f;
                float raw = 0.4f * (a1 + a2);
                v->lpf += 0.10f * (raw - v->lpf);
                sig = v->lpf + 0.45f * fast_sinf(v->phase);
                v->phase += freq * 0.995f * dt;
                v->phase2 += freq * 1.005f * dt;
            } else if (v->patch == 6) {
                /* Synthesized Drum Kit (Kick=35/36/48, Snare=38/40/50, Hat=42/44/46/54) */
                float n = ((float)(voice_rng_step(&v->rng) & 0xFFFFu) / 32768.0f) - 1.0f;
                if (v->note == 35u || v->note == 36u || v->note == 48u) {
                    float kf = 46.0f + 135.0f * expf(-v->age_sec * 28.0f);
                    sig = 1.45f * fast_sinf(v->phase) * expf(-v->age_sec * 7.5f);
                    v->phase += kf * dt;
                } else if (v->note == 38u || v->note == 40u || v->note == 50u) {
                    float snap = 0.7f * fast_sinf(v->phase) * expf(-v->age_sec * 18.0f);
                    sig = snap + 0.85f * n * expf(-v->age_sec * 14.0f);
                    v->phase += 185.0f * dt;
                } else {
                    float hp = n - v->lpf;
                    v->lpf = n;
                    sig = hp * 0.9f * expf(-v->age_sec * ((v->note == 46u) ? 9.0f : 32.0f));
                }
            } else {
                /* Harp / Crisp Pluck */
                float tri = 2.0f * fabsf(2.0f * (v->phase - floorf(v->phase)) - 1.0f) - 1.0f;
                sig = 0.65f * fast_sinf(v->phase) + 0.45f * expf(-v->age_sec * 7.0f) * tri;
                v->phase += freq * dt;
            }
            if (v->phase > 16.0f) v->phase -= floorf(v->phase);
            if (v->phase2 > 16.0f) v->phase2 -= floorf(v->phase2);

            float pan = 0.5f + ((float)((int)v->note - 60) * 0.008f);
            if (pan < 0.25f) pan = 0.25f; else if (pan > 0.75f) pan = 0.75f;
            acc_l += sig * amp * (1.0f - pan * 0.35f);
            acc_r += sig * amp * (0.65f + pan * 0.35f);
        }
        out_lr[f * 2u + 0u] = out_lr[f * 2u + 0u] + acc_l;
        out_lr[f * 2u + 1u] = out_lr[f * 2u + 1u] + acc_r;
    }
}

int aedit_kbd_char_to_semi(char ch) {
    /* Lower octave C..B: Z S X D C V G B H N J M (0..11)
     * Upper octave C..E: Q 2 W 3 E R 5 T 6 Y 7 U I (12..24) */
    switch (ch) {
    case 'z': case 'Z': return 0;
    case 's': case 'S': return 1;
    case 'x': case 'X': return 2;
    case 'd': case 'D': return 3;
    case 'c': case 'C': return 4;
    case 'v': case 'V': return 5;
    case 'g': case 'G': return 6;
    case 'b': case 'B': return 7;
    case 'h': case 'H': return 8;
    case 'n': case 'N': return 9;
    case 'j': case 'J': return 10;
    case 'm': case 'M': return 11;
    case 'q': case 'Q': return 12;
    case '2':           return 13;
    case 'w': case 'W': return 14;
    case '3':           return 15;
    case 'e': case 'E': return 16;
    case 'r': case 'R': return 17;
    case '5':           return 18;
    case 't': case 'T': return 19;
    case '6':           return 20;
    case 'y': case 'Y': return 21;
    case '7':           return 22;
    case 'u': case 'U': return 23;
    case 'i': case 'I': return 24;
    default: return -1;
    }
}

void aedit_udp_midi_open(aedit_udp_midi_t *u, uint16_t port) {
    if (!u) return;
    memset(u, 0, sizeof(*u));
    u->fd = -1;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;

    int fl = fcntl(fd, F_GETFL, 0);
    if (fl >= 0) (void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);

    struct sockaddr_in sin;
    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_port = htons(port ? port : 5004u);
    sin.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (const struct sockaddr *)&sin, sizeof(sin)) == 0) {
        u->fd = fd;
        u->bound = true;
    } else {
        close(fd);
    }
}

void aedit_udp_midi_close(aedit_udp_midi_t *u) {
    if (!u) return;
    if (u->fd >= 0) close(u->fd);
    u->fd = -1;
    u->bound = false;
}

static int midi_msg_len(uint8_t st) {
    uint8_t hi = st & 0xF0u;
    if (hi == 0xC0u || hi == 0xD0u) return 2;
    if (hi >= 0x80u && hi <= 0xE0u) return 3;
    if (st == 0xF1u || st == 0xF3u) return 2;
    if (st == 0xF2u) return 3;
    return 1;
}

int aedit_udp_midi_poll(aedit_udp_midi_t *u, ipo_midi_event_t *out_ev, int max_ev) {
    if (!u || !u->bound || u->fd < 0 || !out_ev || max_ev <= 0) return 0;
    int cnt = 0;
    uint8_t pkt[256];
    for (int iter = 0; iter < 8 && cnt < max_ev; iter++) {
        struct sockaddr_in from;
        socklen_t flen = sizeof(from);
        ssize_t n = recvfrom(u->fd, pkt, sizeof(pkt), 0, (struct sockaddr *)&from, &flen);
        if (n <= 0) break;
        u->rx_packets++;

        for (ssize_t i = 0; i < n && cnt < max_ev; i++) {
            uint8_t b = pkt[i];
            if (b >= 0xF8u) continue;
            if (b & 0x80u) {
                if (b < 0xF0u) u->running_status = b;
                int exp = midi_msg_len(b);
                if (exp <= 1) {
                    u->pos = 0u; u->expected = 0u;
                } else {
                    u->msg[0] = b; u->pos = 1u; u->expected = (uint8_t)exp;
                }
                continue;
            }
            if (u->pos == 0u) {
                if (u->running_status == 0u) continue;
                u->msg[0] = u->running_status;
                u->expected = (uint8_t)midi_msg_len(u->running_status);
                u->pos = 1u;
            }
            if (u->pos < 3u) u->msg[u->pos++] = b;
            if (u->pos >= u->expected && u->expected >= 2u) {
                ipo_midi_event_t *e = &out_ev[cnt++];
                memset(e, 0, sizeof(*e));
                e->status = u->msg[0];
                e->data1 = u->msg[1] & 0x7Fu;
                e->data2 = (u->expected >= 3u) ? (u->msg[2] & 0x7Fu) : 0u;
                e->source = IPO_MIDI_SRC_UDP;
                (void)ipo_midi_inject(e->status, e->data1, e->data2, IPO_MIDI_SRC_UDP);
                u->pos = 0u;
            }
        }
    }
    return cnt;
}

float aedit_detect_pitch_hz(const float *interleaved_lr, size_t frames, int sample_rate,
                            int *out_midi_note, int *out_cents) {
    if (out_midi_note) *out_midi_note = -1;
    if (out_cents) *out_cents = 0;
    if (!interleaved_lr || frames < 512u || sample_rate <= 0) return 0.0f;

    float mono[512];
    const float *tail = interleaved_lr + (frames - 512u) * 2u;
    double energy = 0.0;
    for (int i = 0; i < 512; i++) {
        float m = 0.5f * (tail[i * 2] + tail[i * 2 + 1]);
        mono[i] = m;
        energy += (double)m * (double)m;
    }
    double rms = sqrt(energy / 512.0);
    if (rms < 0.018) return 0.0f;

    int min_lag = sample_rate / 1100;
    int max_lag = sample_rate / 72;
    if (min_lag < 16) min_lag = 16;
    if (max_lag > 460) max_lag = 460;

    int best_lag = 0;
    double best_corr = 0.0;
    for (int lag = min_lag; lag <= max_lag; lag += 2) {
        double num = 0.0, d1 = 0.0, d2 = 0.0;
        int win = 512 - lag;
        for (int i = 0; i < win; i++) {
            float a = mono[i], b = mono[i + lag];
            num += (double)a * (double)b;
            d1 += (double)a * (double)a;
            d2 += (double)b * (double)b;
        }
        double denom = sqrt(d1 * d2) + 1e-12;
        double c = num / denom;
        if (c > best_corr) { best_corr = c; best_lag = lag; }
    }
    if (best_corr < 0.65 || best_lag <= 0) return 0.0f;

    /* 1-sample local refinement around coarse peak */
    int ref_lag = best_lag;
    for (int lag = best_lag - 1; lag <= best_lag + 1; lag++) {
        if (lag < min_lag || lag > max_lag) continue;
        double num = 0.0, d1 = 0.0, d2 = 0.0;
        int win = 512 - lag;
        for (int i = 0; i < win; i++) {
            float a = mono[i], b = mono[i + lag];
            num += (double)a * (double)b;
            d1 += (double)a * (double)a;
            d2 += (double)b * (double)b;
        }
        double c = num / (sqrt(d1 * d2) + 1e-12);
        if (c > best_corr) { best_corr = c; ref_lag = lag; }
    }

    float hz = (float)sample_rate / (float)ref_lag;
    double exact_midi = 69.0 + 12.0 * (log((double)hz / 440.0) / log(2.0));
    int nearest = (int)floor(exact_midi + 0.5);
    int cents = (int)floor((exact_midi - (double)nearest) * 100.0 + 0.5);
    if (nearest >= 12 && nearest <= 120) {
        if (out_midi_note) *out_midi_note = nearest;
        if (out_cents) *out_cents = cents;
    }
    return hz;
}

/* ============================================================================
 * Standard MIDI File (SMF) Writer & Reader
 * ============================================================================ */

typedef struct {
    uint32_t tick;
    uint8_t  status;
    uint8_t  d1;
    uint8_t  d2;
} smf_raw_ev_t;

static int cmp_smf_ev(const void *pa, const void *pb) {
    const smf_raw_ev_t *a = (const smf_raw_ev_t *)pa;
    const smf_raw_ev_t *b = (const smf_raw_ev_t *)pb;
    if (a->tick != b->tick) return (a->tick < b->tick) ? -1 : 1;
    return ((a->status & 0xF0u) == 0x80u && (b->status & 0xF0u) == 0x90u) ? -1 : 0;
}

static void wr_be16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)(v & 0xFFu); }
static void wr_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu); p[3] = (uint8_t)(v & 0xFFu);
}
static uint16_t rd_be16(const uint8_t *p) { return ((uint16_t)p[0] << 8) | (uint16_t)p[1]; }
static uint32_t rd_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static size_t wr_vlq(uint8_t *dst, uint32_t val) {
    uint8_t buf[5];
    size_t n = 0u;
    buf[n++] = (uint8_t)(val & 0x7Fu);
    while ((val >>= 7u) > 0u && n < 5u) {
        buf[n++] = (uint8_t)((val & 0x7Fu) | 0x80u);
    }
    for (size_t i = 0u; i < n; i++) dst[i] = buf[n - 1u - i];
    return n;
}

bool aedit_mid_save(const char *path, const aedit_midi_note_t *notes, size_t count,
                    int sample_rate, int bpm) {
    if (!path || !path[0]) return false;
    int sr = (sample_rate > 0) ? sample_rate : 44100;
    int tpqn = 480;
    int use_bpm = (bpm >= 40 && bpm <= 240) ? bpm : 120;
    uint32_t us_per_beat = (uint32_t)(60000000u / (uint32_t)use_bpm);
    double ticks_per_frame = ((double)tpqn * ((double)use_bpm / 60.0)) / (double)sr;

    smf_raw_ev_t *evs = NULL;
    size_t ev_cnt = 0u;
    if (notes && count > 0u) {
        evs = (smf_raw_ev_t *)calloc(count * 2u, sizeof(smf_raw_ev_t));
        if (!evs) return false;
        for (size_t i = 0u; i < count; i++) {
            uint32_t t0 = (uint32_t)llround((double)notes[i].start_frame * ticks_per_frame);
            uint32_t t1 = (uint32_t)llround((double)notes[i].end_frame * ticks_per_frame);
            if (t1 <= t0) t1 = t0 + 120u;
            uint8_t ch = notes[i].ch & 0x0Fu;
            evs[ev_cnt++] = (smf_raw_ev_t){ t0, (uint8_t)(0x90u | ch), notes[i].note & 0x7Fu, notes[i].vel ? (notes[i].vel & 0x7Fu) : 100u };
            evs[ev_cnt++] = (smf_raw_ev_t){ t1, (uint8_t)(0x80u | ch), notes[i].note & 0x7Fu, 0u };
        }
        qsort(evs, ev_cnt, sizeof(smf_raw_ev_t), cmp_smf_ev);
    }

    size_t max_trk = 64u + ev_cnt * 8u;
    uint8_t *trk = (uint8_t *)malloc(max_trk);
    if (!trk) { free(evs); return false; }
    size_t tp = 0u;

    /* Delta 0: Tempo meta FF 51 03 tt tt tt */
    trk[tp++] = 0x00u; trk[tp++] = 0xFFu; trk[tp++] = 0x51u; trk[tp++] = 0x03u;
    trk[tp++] = (uint8_t)((us_per_beat >> 16) & 0xFFu);
    trk[tp++] = (uint8_t)((us_per_beat >> 8) & 0xFFu);
    trk[tp++] = (uint8_t)(us_per_beat & 0xFFu);

    uint32_t prev_tick = 0u;
    for (size_t i = 0u; i < ev_cnt; i++) {
        uint32_t dt = (evs[i].tick >= prev_tick) ? (evs[i].tick - prev_tick) : 0u;
        prev_tick = evs[i].tick;
        tp += wr_vlq(trk + tp, dt);
        trk[tp++] = evs[i].status;
        trk[tp++] = evs[i].d1;
        trk[tp++] = evs[i].d2;
    }
    trk[tp++] = 0x00u; trk[tp++] = 0xFFu; trk[tp++] = 0x2Fu; trk[tp++] = 0x00u;

    FILE *fp = fopen(path, "wb");
    if (!fp) { free(trk); free(evs); return false; }

    uint8_t hdr[22];
    memcpy(hdr + 0, "MThd", 4);
    wr_be32(hdr + 4, 6u);
    wr_be16(hdr + 8, 0u);  /* Format 0 */
    wr_be16(hdr + 10, 1u); /* 1 track */
    wr_be16(hdr + 12, (uint16_t)tpqn);
    memcpy(hdr + 14, "MTrk", 4);
    wr_be32(hdr + 18, (uint32_t)tp);

    bool ok = (fwrite(hdr, 1, sizeof(hdr), fp) == sizeof(hdr)) &&
              (fwrite(trk, 1, tp, fp) == tp);
    fclose(fp);
    free(trk);
    free(evs);
    return ok;
}

static uint32_t rd_vlq(const uint8_t *buf, size_t len, size_t *pos) {
    uint32_t val = 0u;
    for (int i = 0; i < 4 && *pos < len; i++) {
        uint8_t b = buf[(*pos)++];
        val = (val << 7u) | (uint32_t)(b & 0x7Fu);
        if ((b & 0x80u) == 0u) break;
    }
    return val;
}

bool aedit_mid_load(const char *path, int target_rate,
                    aedit_midi_note_t **out_notes, size_t *out_count, size_t *out_cap,
                    ipo_aud_buf_t *out_buf) {
    if (!path || !out_notes || !out_count || !out_cap || !out_buf) return false;
    FILE *fp = fopen(path, "rb");
    if (!fp) return false;
    fseek(fp, 0, SEEK_END);
    long fsz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (fsz < 14 || fsz > 16 * 1024 * 1024) { fclose(fp); return false; }

    uint8_t *raw = (uint8_t *)malloc((size_t)fsz);
    if (!raw) { fclose(fp); return false; }
    if (fread(raw, 1, (size_t)fsz, fp) != (size_t)fsz) { free(raw); fclose(fp); return false; }
    fclose(fp);

    if (memcmp(raw, "MThd", 4) != 0) { free(raw); return false; }
    uint32_t hlen = rd_be32(raw + 4);
    if (hlen < 6u || 8u + hlen > (uint32_t)fsz) { free(raw); return false; }
    uint16_t ntrks = rd_be16(raw + 10);
    uint16_t div = rd_be16(raw + 12);
    int tpqn = (div & 0x8000u) ? 480 : (div ? (int)div : 480);

    int sr = (target_rate > 0) ? target_rate : 44100;
    uint32_t us_per_beat = 500000u; /* Default 120 BPM */
    double sec_per_tick = ((double)us_per_beat / 1e6) / (double)tpqn;

    aedit_midi_note_t *notes = NULL;
    size_t ncnt = 0u, ncap = 0u;
    int active_idx[16][128];
    for (int c = 0; c < 16; c++) for (int n = 0; n < 128; n++) active_idx[c][n] = -1;
    uint8_t ch_patch[16];
    memset(ch_patch, 0, sizeof(ch_patch));

    size_t pos = 8u + hlen;
    size_t max_frame = (size_t)sr * 2u;

    for (uint16_t t = 0u; t < ntrks && pos + 8u <= (size_t)fsz; t++) {
        if (memcmp(raw + pos, "MTrk", 4) != 0) break;
        uint32_t trk_len = rd_be32(raw + pos + 4);
        pos += 8u;
        size_t trk_end = pos + trk_len;
        if (trk_end > (size_t)fsz) trk_end = (size_t)fsz;

        uint64_t cur_tick = 0ULL;
        uint8_t running = 0u;
        while (pos < trk_end) {
            cur_tick += (uint64_t)rd_vlq(raw, trk_end, &pos);
            if (pos >= trk_end) break;
            uint8_t st = raw[pos];
            if (st & 0x80u) {
                pos++;
                if (st < 0xF0u) running = st;
            } else {
                st = running;
            }
            if (st == 0xFFu) {
                if (pos >= trk_end) break;
                uint8_t meta = raw[pos++];
                uint32_t mlen = rd_vlq(raw, trk_end, &pos);
                if (meta == 0x51u && mlen == 3u && pos + 3u <= trk_end) {
                    us_per_beat = ((uint32_t)raw[pos] << 16) | ((uint32_t)raw[pos + 1] << 8) | raw[pos + 2];
                    if (us_per_beat == 0u) us_per_beat = 500000u;
                    sec_per_tick = ((double)us_per_beat / 1e6) / (double)tpqn;
                }
                pos += mlen;
                if (meta == 0x2Fu) break;
            } else if (st == 0xF0u || st == 0xF7u) {
                uint32_t slen = rd_vlq(raw, trk_end, &pos);
                pos += slen;
            } else {
                uint8_t hi = st & 0xF0u;
                uint8_t ch = st & 0x0Fu;
                uint8_t d1 = (pos < trk_end) ? (raw[pos++] & 0x7Fu) : 0u;
                uint8_t d2 = (hi != 0xC0u && hi != 0xD0u && pos < trk_end) ? (raw[pos++] & 0x7Fu) : 0u;
                size_t frm = (size_t)llround((double)cur_tick * sec_per_tick * (double)sr);
                if (hi == 0xC0u) {
                    /* Map GM program number smoothly across our 8 patches */
                    ch_patch[ch] = (ch == 9u) ? 6u : (uint8_t)((d1 / 8u) % AEDIT_PATCH_COUNT);
                } else if (hi == 0x90u && d2 > 0u) {
                    if (ncnt >= ncap) {
                        size_t nc = ncap ? ncap * 2u : 256u;
                        aedit_midi_note_t *nn = (aedit_midi_note_t *)realloc(notes, nc * sizeof(aedit_midi_note_t));
                        if (!nn) break;
                        notes = nn; ncap = nc;
                    }
                    int prev = active_idx[ch][d1];
                    if (prev >= 0 && (size_t)prev < ncnt && frm > notes[prev].start_frame) {
                        notes[prev].end_frame = frm;
                    }
                    active_idx[ch][d1] = (int)ncnt;
                    notes[ncnt++] = (aedit_midi_note_t){
                        .start_frame = frm,
                        .end_frame = frm + (size_t)(sr / 2),
                        .note = d1, .vel = d2, .ch = ch,
                        .patch = (ch == 9u) ? 6u : ch_patch[ch]
                    };
                    if (frm + (size_t)sr > max_frame) max_frame = frm + (size_t)sr;
                } else if (hi == 0x80u || (hi == 0x90u && d2 == 0u)) {
                    int idx = active_idx[ch][d1];
                    if (idx >= 0 && (size_t)idx < ncnt) {
                        notes[idx].end_frame = (frm > notes[idx].start_frame) ? frm : (notes[idx].start_frame + 2048u);
                        if (notes[idx].end_frame + (size_t)(sr / 2) > max_frame) {
                            max_frame = notes[idx].end_frame + (size_t)(sr / 2);
                        }
                        active_idx[ch][d1] = -1;
                    }
                }
            }
        }
        pos = trk_end;
    }
    free(raw);

    if (ncnt == 0u) { free(notes); return false; }

    /* Offline render notes into float32 stereo track buffer */
    ipo_aud_buf_free(out_buf);
    out_buf->sample_rate = sr;
    out_buf->channels = 2;
    out_buf->frames = max_frame;
    out_buf->cap = max_frame;
    out_buf->pcm = (float *)calloc(max_frame * 2u, sizeof(float));
    snprintf(out_buf->src_codec, sizeof(out_buf->src_codec), "MIDI");
    if (!out_buf->pcm) { free(notes); return false; }

    aedit_synth_t rs;
    aedit_synth_init(&rs, (uint32_t)sr);
    size_t f = 0u;
    while (f < max_frame) {
        size_t step = (max_frame - f > 256u) ? 256u : (max_frame - f);
        size_t f_end = f + step;
        for (size_t ni = 0u; ni < ncnt; ni++) {
            if (notes[ni].start_frame >= f && notes[ni].start_frame < f_end) {
                aedit_synth_note_on(&rs, notes[ni].ch, notes[ni].note, notes[ni].vel, notes[ni].patch);
            }
            if (notes[ni].end_frame >= f && notes[ni].end_frame < f_end) {
                aedit_synth_note_off(&rs, notes[ni].ch, notes[ni].note);
            }
        }
        aedit_synth_render_stereo(&rs, out_buf->pcm + f * 2u, step);
        f = f_end;
    }

    free(*out_notes);
    *out_notes = notes;
    *out_count = ncnt;
    *out_cap = ncap;
    return true;
}
