#include "synth_audio.h"
#include "../pal/pal.h"
#include "../util/types.h"
#include <string.h>

#define SYNTH_RATE       22050u
#define SYNTH_VOICES     16
#define SYNTH_CHUNK_FR   368  /* ~16.7ms slice at 22050 Hz */

typedef enum {
    WAVE_SINE = 0,
    WAVE_TRI,
    WAVE_SAW,
    WAVE_SQUARE,
    WAVE_NOISE
} synth_wave_t;

typedef struct {
    bool         active;
    synth_wave_t wave;
    float        freq;
    float        freq_end;
    float        phase;
    float        gain;
    float        age;
    float        dur;
    float        attack;
    uint32_t     noise_state;
} synth_voice_t;

static synth_voice_t s_voices[SYNTH_VOICES];
static bool     s_inited = false;
static bool     s_enabled = true;
static float    s_sfx_vol = 0.70f;
static float    s_amb_vol = 0.28f;
static int      s_region_id = 0;
static bool     s_boss_mood = false;
static float    s_amb_phase1 = 0.0f;
static float    s_amb_phase2 = 0.0f;
static float    s_amb_lfo = 0.0f;
static uint32_t s_last_push_ms = 0u;
static int16_t  s_pcm[SYNTH_CHUNK_FR * 2];

static float fast_sin_unit(float p) {
    /* p in [0, 1) */
    return ashen_sinf(p * 6.2831853f);
}

static void spawn_voice(synth_wave_t wave, float f0, float f1, float dur, float gain, float atk) {
    if (!s_inited || !s_enabled) return;
    int slot = 0;
    float best_rem = 1e9f;
    for (int i = 0; i < SYNTH_VOICES; i++) {
        if (!s_voices[i].active) {
            slot = i;
            break;
        }
        float rem = s_voices[i].dur - s_voices[i].age;
        if (rem < best_rem) {
            best_rem = rem;
            slot = i;
        }
    }
    synth_voice_t *v = &s_voices[slot];
    memset(v, 0, sizeof(*v));
    v->active = true;
    v->wave = wave;
    v->freq = f0;
    v->freq_end = f1;
    v->dur = (dur > 0.01f) ? dur : 0.05f;
    v->gain = gain;
    v->attack = atk;
    v->noise_state = 0x12345679u ^ (uint32_t)(f0 * 97.0f);
}

bool synth_audio_init(void) {
    memset(s_voices, 0, sizeof(s_voices));
    s_inited = pal_audio_init(SYNTH_RATE, 2);
    s_last_push_ms = pal_now_ms();
    return s_inited;
}

void synth_audio_shutdown(void) {
    if (s_inited) {
        pal_audio_shutdown();
        s_inited = false;
    }
}

void synth_audio_set_enabled(bool enabled) {
    s_enabled = enabled;
}

void synth_audio_set_volume(float sfx_vol, float ambient_vol) {
    s_sfx_vol = ASHEN_CLAMP(sfx_vol, 0.0f, 1.0f);
    s_amb_vol = ASHEN_CLAMP(ambient_vol, 0.0f, 1.0f);
}

void synth_audio_set_biome_mood(int region_id, bool in_boss_fight) {
    s_region_id = region_id;
    s_boss_mood = in_boss_fight;
}

void synth_audio_play(ashen_sfx_id_t sfx, float gain) {
    if (!s_inited || !s_enabled || gain <= 0.0f) return;
    switch (sfx) {
        case SFX_UI_CLICK:
            spawn_voice(WAVE_TRI, 520.0f, 380.0f, 0.05f, 0.25f * gain, 0.005f);
            break;
        case SFX_UI_OPEN:
            spawn_voice(WAVE_SINE, 330.0f, 495.0f, 0.12f, 0.25f * gain, 0.01f);
            break;
        case SFX_SWORD_SWING:
            spawn_voice(WAVE_NOISE, 400.0f, 140.0f, 0.13f, 0.38f * gain, 0.005f);
            spawn_voice(WAVE_SAW, 240.0f, 110.0f, 0.11f, 0.22f * gain, 0.005f);
            break;
        case SFX_ARROW_SHOT:
            spawn_voice(WAVE_TRI, 980.0f, 310.0f, 0.11f, 0.34f * gain, 0.003f);
            break;
        case SFX_FIRE_SPELL:
            spawn_voice(WAVE_NOISE, 220.0f, 90.0f, 0.24f, 0.40f * gain, 0.02f);
            spawn_voice(WAVE_SAW, 180.0f, 420.0f, 0.20f, 0.28f * gain, 0.01f);
            break;
        case SFX_ICE_SPELL:
            spawn_voice(WAVE_SINE, 1120.0f, 1680.0f, 0.18f, 0.26f * gain, 0.005f);
            spawn_voice(WAVE_TRI, 740.0f, 520.0f, 0.22f, 0.24f * gain, 0.01f);
            break;
        case SFX_SHADOW_CURSE:
            spawn_voice(WAVE_SAW, 145.0f, 82.0f, 0.32f, 0.34f * gain, 0.03f);
            spawn_voice(WAVE_SINE, 217.0f, 123.0f, 0.32f, 0.24f * gain, 0.03f);
            break;
        case SFX_HOLY_SMITE:
            spawn_voice(WAVE_SINE, 523.0f, 784.0f, 0.24f, 0.30f * gain, 0.01f);
            spawn_voice(WAVE_TRI, 1046.0f, 1046.0f, 0.26f, 0.20f * gain, 0.01f);
            break;
        case SFX_HIT_ENEMY:
            spawn_voice(WAVE_SQUARE, 175.0f, 68.0f, 0.09f, 0.36f * gain, 0.002f);
            break;
        case SFX_PLAYER_HURT:
            spawn_voice(WAVE_SAW, 130.0f, 55.0f, 0.20f, 0.45f * gain, 0.005f);
            break;
        case SFX_DODGE_DASH:
            spawn_voice(WAVE_NOISE, 600.0f, 950.0f, 0.09f, 0.26f * gain, 0.004f);
            break;
        case SFX_PICKUP_LOOT:
            spawn_voice(WAVE_SINE, 660.0f, 880.0f, 0.12f, 0.28f * gain, 0.004f);
            break;
        case SFX_EQUIP:
            spawn_voice(WAVE_TRI, 280.0f, 440.0f, 0.10f, 0.30f * gain, 0.004f);
            break;
        case SFX_POTION_HEAL:
            spawn_voice(WAVE_SINE, 440.0f, 880.0f, 0.22f, 0.30f * gain, 0.02f);
            break;
        case SFX_LEVEL_UP:
            spawn_voice(WAVE_TRI, 392.0f, 523.0f, 0.20f, 0.32f * gain, 0.01f);
            spawn_voice(WAVE_SINE, 587.0f, 784.0f, 0.36f, 0.35f * gain, 0.04f);
            break;
        case SFX_TRAP_TRIGGER:
            spawn_voice(WAVE_SQUARE, 290.0f, 95.0f, 0.16f, 0.40f * gain, 0.002f);
            break;
        case SFX_PORTAL:
            spawn_voice(WAVE_SINE, 196.0f, 392.0f, 0.35f, 0.28f * gain, 0.05f);
            break;
        case SFX_BOSS_ROAR:
            spawn_voice(WAVE_SAW, 92.0f, 46.0f, 0.55f, 0.50f * gain, 0.03f);
            spawn_voice(WAVE_NOISE, 150.0f, 65.0f, 0.50f, 0.40f * gain, 0.02f);
            break;
        case SFX_VICTORY:
            spawn_voice(WAVE_TRI, 440.0f, 880.0f, 0.55f, 0.35f * gain, 0.02f);
            spawn_voice(WAVE_SINE, 659.0f, 1318.0f, 0.65f, 0.32f * gain, 0.05f);
            break;
        default:
            break;
    }
}

void synth_audio_update(uint32_t now_ms) {
    if (!s_inited || !s_enabled) return;
    if (pal_audio_queued_frames() > 1400u) return;
    if (now_ms - s_last_push_ms < 12u) return;
    s_last_push_ms = now_ms;

    const float dt = 1.0f / (float)SYNTH_RATE;
    static const float base_roots[10] = { 55.0f, 58.27f, 49.0f, 51.91f, 61.74f, 46.25f, 65.41f, 69.30f, 73.42f, 43.65f };
    float root = base_roots[s_region_id >= 0 && s_region_id < 10 ? s_region_id : 0];
    if (s_boss_mood) root *= 1.12246f; /* ominous tritone / minor tension shift */

    for (size_t i = 0u; i < SYNTH_CHUNK_FR; i++) {
        float mix = 0.0f;

        /* Subtle dark atmospheric dungeon drone */
        if (s_amb_vol > 0.01f) {
            s_amb_lfo += 0.22f * dt;
            if (s_amb_lfo >= 1.0f) s_amb_lfo -= 1.0f;
            float lfo = 0.5f + 0.5f * fast_sin_unit(s_amb_lfo);
            s_amb_phase1 += root * dt;
            if (s_amb_phase1 >= 1.0f) s_amb_phase1 -= 1.0f;
            s_amb_phase2 += (root * 1.498f) * dt; /* minor fifth */
            if (s_amb_phase2 >= 1.0f) s_amb_phase2 -= 1.0f;
            float d = (fast_sin_unit(s_amb_phase1) * 0.6f + fast_sin_unit(s_amb_phase2) * 0.35f) * (0.4f + 0.6f * lfo);
            mix += d * s_amb_vol * 0.25f;
        }

        /* Polyphonic SFX voices */
        for (int vi = 0; vi < SYNTH_VOICES; vi++) {
            synth_voice_t *v = &s_voices[vi];
            if (!v->active) continue;
            v->age += dt;
            if (v->age >= v->dur) {
                v->active = false;
                continue;
            }
            float t = v->age / v->dur;
            float env = (v->age < v->attack && v->attack > 0.001f) ? (v->age / v->attack) : (1.0f - t);
            float f = v->freq + (v->freq_end - v->freq) * t;
            v->phase += f * dt;
            if (v->phase >= 1.0f) v->phase -= (float)(int)v->phase;

            float s = 0.0f;
            switch (v->wave) {
                case WAVE_SINE:   s = fast_sin_unit(v->phase); break;
                case WAVE_TRI:    s = (v->phase < 0.5f) ? (4.0f * v->phase - 1.0f) : (3.0f - 4.0f * v->phase); break;
                case WAVE_SAW:    s = 2.0f * v->phase - 1.0f; break;
                case WAVE_SQUARE: s = (v->phase < 0.5f) ? 0.7f : -0.7f; break;
                case WAVE_NOISE:
                    v->noise_state = v->noise_state * 1664525u + 1013904223u;
                    s = ((float)(int32_t)(v->noise_state >> 16) / 32768.0f) - 1.0f;
                    break;
            }
            mix += s * env * v->gain * s_sfx_vol;
        }

        int32_t samp = (int32_t)(mix * 22000.0f);
        samp = ASHEN_CLAMP(samp, -32000, 32000);
        s_pcm[i * 2 + 0] = (int16_t)samp;
        s_pcm[i * 2 + 1] = (int16_t)samp;
    }

    pal_audio_write(s_pcm, SYNTH_CHUNK_FR);
}
