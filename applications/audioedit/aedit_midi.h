#ifndef AEDIT_MIDI_H
#define AEDIT_MIDI_H

#include "ipo_media.h"
#include <ipo/midi.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AEDIT_MAX_VOICES   24
#define AEDIT_PATCH_COUNT  8
#define AEDIT_SRC_COUNT    5

enum {
    AEDIT_SRC_MIC      = 0,
    AEDIT_SRC_LINE_IN  = 1,
    AEDIT_SRC_MIX      = 2,
    AEDIT_SRC_MIDI     = 3,
    AEDIT_SRC_MIC_MIDI = 4
};

typedef struct {
    size_t  start_frame;
    size_t  end_frame;
    uint8_t note;
    uint8_t vel;
    uint8_t ch;
    uint8_t patch;
} aedit_midi_note_t;

typedef struct {
    bool     active;
    bool     held;
    uint8_t  note;
    uint8_t  ch;
    uint8_t  patch;
    uint8_t  vel;
    float    freq;
    float    phase;
    float    phase2;
    float    env;
    float    lpf;
    float    age_sec;
    float    rel_sec;
    uint32_t rng;
} aedit_voice_t;

typedef struct {
    aedit_voice_t voices[AEDIT_MAX_VOICES];
    uint8_t       held_key[128]; /* non-zero if currently pressed */
    float         pitch_bend_semi;
    uint32_t      sample_rate;
    uint8_t       default_patch;
    uint8_t       pad_chord_idx;
} aedit_synth_t;

typedef struct {
    int   fd;
    bool  bound;
    uint8_t running_status;
    uint8_t msg[3];
    uint8_t expected;
    uint8_t pos;
    uint32_t rx_packets;
} aedit_udp_midi_t;

const char *aedit_patch_name(uint8_t patch);
const char *aedit_src_name(int src);

void  aedit_synth_init(aedit_synth_t *s, uint32_t sample_rate);
void  aedit_synth_note_on(aedit_synth_t *s, uint8_t ch, uint8_t note, uint8_t vel, uint8_t patch);
void  aedit_synth_note_off(aedit_synth_t *s, uint8_t ch, uint8_t note);
void  aedit_synth_all_notes_off(aedit_synth_t *s);
void  aedit_synth_render_stereo(aedit_synth_t *s, float *out_lr, size_t frames);
int   aedit_synth_active_voices(const aedit_synth_t *s);

/* Map PC keyboard character/event to chromatic piano key (returns 0..24 relative to base_oct*12, or -1) */
int   aedit_kbd_char_to_semi(char ch);

/* Non-blocking UDP MIDI listener on port 5004 */
void  aedit_udp_midi_open(aedit_udp_midi_t *u, uint16_t port);
void  aedit_udp_midi_close(aedit_udp_midi_t *u);
int   aedit_udp_midi_poll(aedit_udp_midi_t *u, ipo_midi_event_t *out_ev, int max_ev);

/* Chromatic pitch detector (returns Hz or 0.0f if silence/unvoiced; optionally outputs nearest MIDI note & cents) */
float aedit_detect_pitch_hz(const float *interleaved_lr, size_t frames, int sample_rate,
                            int *out_midi_note, int *out_cents);

/* Standard MIDI File (SMF) Format 0 Save and Format 0/1 Load + Synth Offline Render */
bool  aedit_mid_save(const char *path, const aedit_midi_note_t *notes, size_t count,
                     int sample_rate, int bpm);
bool  aedit_mid_load(const char *path, int target_rate,
                     aedit_midi_note_t **out_notes, size_t *out_count, size_t *out_cap,
                     ipo_aud_buf_t *out_buf);

#ifdef __cplusplus
}
#endif

#endif /* AEDIT_MIDI_H */
