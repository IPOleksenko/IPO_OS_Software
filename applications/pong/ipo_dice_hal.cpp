#include "circuit.h"
#include "circuit_desc.h"
#include "chips/555mono.h"
#include <cstring>

const int Settings::Audio::FREQUENCIES[] = { 22050, 44100, 48000, 96000 };
const VideoDesc VideoDesc::DEFAULT;

/* -------------------------------------------------------------------------
 * DICE Video -> Monochrome CRT Raster + Real-time Optical Ball Detector
 * ------------------------------------------------------------------------- */
#define HBLANK_MASK (1 << 8)
#define VBLANK_MASK (1 << 9)
#define VIDEO_MASK  ((1 << 8) - 1)

Video::Video() : color(3 << 8) {
    memset(front_luma, 0, sizeof(front_luma));
    memset(back_luma, 0, sizeof(back_luma));
}

void Video::video_init(int, int, const Settings::Video&) {}
void Video::swap_buffers() {
    memcpy(front_luma, back_luma, sizeof(front_luma));
    memset(back_luma, 0, sizeof(back_luma));
    if (ball_px_count > 0) {
        ball_x = ball_x_acc / ball_px_count;
        ball_y = ball_y_acc / ball_px_count;
        ball_seen_frame = true;
    } else {
        ball_seen_frame = false;
    }
    ball_x_acc = 0;
    ball_y_acc = 0;
    ball_px_count = 0;
}
void Video::show_cursor(bool) {}

static void video_draw_span(Video *v, Chip *chip) {
    uint32_t mask = (uint32_t)(chip->inputs & VIDEO_MASK);
    if (mask == 0u || v->v_pos >= (uint32_t)Video::RASTER_H) return;

    uint64_t denom = v->scanline_time ? v->scanline_time : 63500000ULL;
    uint64_t t0 = (v->current_time >= v->initial_time) ? (v->current_time - v->initial_time) : 0ULL;
    uint64_t t1 = (chip->circuit->global_time >= v->initial_time) ? (chip->circuit->global_time - v->initial_time) : 0ULL;

    int x0 = (int)((t0 * (uint64_t)Video::RASTER_W) / denom);
    int x1 = (int)((t1 * (uint64_t)Video::RASTER_W) / denom);
    if (x1 <= x0) x1 = x0 + 1;
    if (x0 < 0) x0 = 0;
    if (x1 > Video::RASTER_W) x1 = Video::RASTER_W;
    if (x0 >= x1) return;

    /* VIDEO.1 (mask bit 0) = ball/paddles/net bright, VIDEO.2 (mask bit 1) = score */
    uint8_t luma = (mask & 1u) ? 255u : ((mask & 2u) ? 215u : 180u);
    int y = (int)v->v_pos;
    uint8_t *row = v->back_luma + y * Video::RASTER_W;
    for (int x = x0; x < x1; x++) {
        if (luma > row[x]) row[x] = luma;
    }

    /* Optical ball detector: isolated bright short horizontal pulse between paddles & off the center net */
    if ((mask & 1u) && !(mask & 2u)) {
        int span_w = x1 - x0;
        int mid_x = (x0 + x1) / 2;
        if (span_w >= 2 && span_w <= 14 &&
            y >= 46 && y <= 242 &&
            mid_x >= 72 && mid_x <= 355 &&
            (mid_x < 206 || mid_x > 222)) {
            v->ball_x_acc += mid_x;
            v->ball_y_acc += y;
            v->ball_px_count++;
        }
    }
}

CUSTOM_LOGIC( Video::video ) {
    Video *video = (Video*)chip->custom_data;
    uint64_t global_time = chip->circuit->global_time;

    if (mask == VBLANK_MASK && !(chip->inputs & VBLANK_MASK)) {
        if (video->v_pos > 100 && video->v_pos != video->v_size) {
            video->v_size = video->v_pos;
        }
        video->swap_buffers();
        video->frame_count++;
    } else if (mask == HBLANK_MASK && !(chip->inputs & HBLANK_MASK)) {
        if (video->v_pos > 2 && video->v_pos < (video->v_size ? video->v_size : 262u)) {
            uint64_t st = global_time - video->initial_time;
            if (st > 1000000ULL) video->scanline_time = st;
        }
        video_draw_span(video, chip);
        video->v_pos++;
    } else if (mask == VBLANK_MASK && (chip->inputs & VBLANK_MASK)) {
        video->v_pos = 0;
    } else if (mask == HBLANK_MASK && (chip->inputs & HBLANK_MASK)) {
        video->initial_time = global_time;
    } else if (!(chip->inputs & (HBLANK_MASK | VBLANK_MASK))) {
        video_draw_span(video, chip);
    }

    chip->inputs ^= mask;
    video->current_time = global_time;
}

CHIP_DESC( VIDEO ) = {
    CUSTOM_CHIP_START(&Video::video)
        INPUT_PINS(1, 2, 3, 4, 5, 6, 7, 8, 9, 10),
    CHIP_DESC_END
};

/* -------------------------------------------------------------------------
 * DICE Audio -> Cycle-accurate Square-Wave Transition Resampler
 * ------------------------------------------------------------------------- */
void Audio::audio_init(Circuit *c) {
    circuit = c;
    current_level = 0;
    window_start_time = c ? c->global_time : 0ULL;
    window_start_level = 0;
    edges.clear();
}

void Audio::begin_frame(uint64_t t) {
    window_start_time = t;
    window_start_level = current_level;
    edges.clear();
}

void Audio::synthesize_pcm(uint64_t end_t, int16_t *out, int count, int volume_0_100) {
    if (!out || count <= 0) return;
    static double lp = 0.0;
    static double dc = 0.0;

    uint64_t span = (end_t > window_start_time) ? (end_t - window_start_time) : 1ULL;
    size_t eidx = 0;
    uint8_t cur = window_start_level;

    double gain_scale = (double)volume_0_100 * 65.0;
    for (int i = 0; i < count; i++) {
        uint64_t t_next = window_start_time + (uint64_t)(((uint64_t)(i + 1) * span) / (uint64_t)count);
        uint64_t t_prev = window_start_time + (uint64_t)(((uint64_t)i * span) / (uint64_t)count);
        uint64_t dt = (t_next > t_prev) ? (t_next - t_prev) : 1ULL;
        uint64_t hi_time = 0;
        uint64_t cursor = t_prev;

        while (eidx < edges.size() && edges[eidx].time <= t_next) {
            uint64_t et = edges[eidx].time;
            if (et > cursor) {
                if (cur) hi_time += (et - cursor);
                cursor = et;
            }
            cur = edges[eidx].level;
            eidx++;
        }
        if (t_next > cursor && cur) {
            hi_time += (t_next - cursor);
        }

        double duty = (double)hi_time / (double)dt;
        double raw = (duty * 2.0 - 1.0) * gain_scale;
        /* Gentle analog speaker RC smoothing + DC blocker */
        lp += (raw - lp) * 0.42;
        dc += (lp - dc) * 0.015;
        double v = lp - dc;
        if (v > 28000.0) v = 28000.0;
        if (v < -28000.0) v = -28000.0;
        out[i] = (int16_t)v;
    }
    edges.clear();
}

CUSTOM_LOGIC( Audio::audio ) {}

CUSTOM_LOGIC( Audio::audio_input ) {
    chip->inputs ^= mask;
    if (chip->circuit) {
        Audio *a = &chip->circuit->audio;
        uint8_t lvl = (uint8_t)(chip->inputs & 1);
        if (lvl != a->current_level) {
            a->current_level = lvl;
            if (a->edges.size() < 4096) {
                a->edges.push_back(PongAudioEdge{chip->circuit->global_time, lvl});
            }
        }
    }
}

CUSTOM_LOGIC( Audio::audio_output ) {}

CHIP_DESC( AUDIO ) = {
    CUSTOM_CHIP_START(&Audio::audio_input) INPUT_PINS(1) OUTPUT_PIN(i1),
    CUSTOM_CHIP_START(&Audio::audio_output) INPUT_PINS(i1),
    CHIP_DESC_END
};

CHIP_DESC( VCD_LOG ) = { CHIP_DESC_END };

/* -------------------------------------------------------------------------
 * DICE Paddles & Coin Input Drivers
 * ------------------------------------------------------------------------- */
extern CUSTOM_LOGIC( clock );

template <unsigned PADDLE, bool HORIZONTAL>
void AnalogInputDesc<PADDLE, HORIZONTAL>::analog_input(Chip *chip, int mask) {
    AnalogInputDesc *d = (AnalogInputDesc*)chip->custom_data;
    if (!d || !d->desc || !chip->circuit) return;
    double p = chip->circuit->input.paddle_pos[PADDLE & 1u];
    if (p < 0.0) p = 0.0;
    if (p > 1.0) p = 1.0;
    double new_r = d->min_val + (d->max_val - d->min_val) * p;
    chip->state = PASSIVE;
    if (mask == 0 || new_r != d->desc->r) {
        d->desc->r = new_r;
        chip->pending_event = chip->circuit->queue_push(chip, 0);
    }
}

template class AnalogInputDesc<0, false>;
template class AnalogInputDesc<1, false>;

CHIP_DESC( PADDLE1_VERTICAL_INPUT ) = {
    CUSTOM_CHIP_START(&clock)
        OUTPUT_DELAY_S(8.0e-3, 8.0e-3)
        OUTPUT_PIN(i1),
    ChipDesc(&AnalogInputDesc<0, false>::analog_input)
        INPUT_PINS(i1)
        OUTPUT_PIN(i3),
    CHIP_DESC_END
};

CHIP_DESC( PADDLE2_VERTICAL_INPUT ) = {
    CUSTOM_CHIP_START(&clock)
        OUTPUT_DELAY_S(8.0e-3, 8.0e-3)
        OUTPUT_PIN(i1),
    ChipDesc(&AnalogInputDesc<1, false>::analog_input)
        INPUT_PINS(i1)
        OUTPUT_PIN(i3),
    CHIP_DESC_END
};

static CUSTOM_LOGIC( coin1_input_logic ) {
    if (!chip->circuit) return;
    /* Pong SRST_n is active LOW: 0 when coin is inserted, 1 normally */
    int want = chip->circuit->input.coin_active ? 0 : 1;
    chip->state = PASSIVE;
    if (want != chip->output) {
        chip->pending_event = chip->circuit->queue_push(chip, 0);
    }
}

CHIP_DESC( COIN_INPUT ) = {
    CUSTOM_CHIP_START(&clock)
        OUTPUT_DELAY_MS(10.0, 10.0)
        OUTPUT_PIN(i1),
    CUSTOM_CHIP_START(&coin1_input_logic)
        INPUT_PINS(i1)
        OUTPUT_PIN(1),
    CHIP_DESC_END
};
