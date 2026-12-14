#pragma once
#include <cstdint>
#include <vector>
#include "chip_desc.h"
#include "audio_desc.h"

class Circuit;

struct PongAudioEdge {
    uint64_t time;
    uint8_t level;
};

class Audio {
public:
    enum AudioPins { OUTPUT_MONO = i9 };
    const AudioDesc *desc = nullptr;
    std::vector<Chip*> audio_nodes;
    double gain = 1.0;
    Circuit *circuit = nullptr;

    uint8_t current_level = 0;
    uint64_t window_start_time = 0;
    uint8_t window_start_level = 0;
    std::vector<PongAudioEdge> edges;

    double sample_time() const { return 1.0 / 22050.0; }
    void audio_init(Circuit *c);
    void begin_frame(uint64_t t);
    void synthesize_pcm(uint64_t end_t, int16_t *out, int count, int volume_0_100);

    static CUSTOM_LOGIC( audio );
    static CUSTOM_LOGIC( audio_input );
    static CUSTOM_LOGIC( audio_output );
};

extern CHIP_DESC( AUDIO );
