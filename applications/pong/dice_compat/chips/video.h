#pragma once
#include <cstdint>
#include <vector>
#include "chip_desc.h"
#include "video_desc.h"
#include "settings.h"

class Video {
public:
    static constexpr int RASTER_W = 454;
    static constexpr int RASTER_H = 262;

    uint64_t scanline_time = 0;
    uint64_t current_time = 0;
    uint64_t initial_time = 0;
    uint32_t v_size = 0;
    uint32_t v_pos = 0;
    uint32_t frame_count = 0;

    const VideoDesc *desc = &VideoDesc::DEFAULT;
    std::vector<float> color;

    uint8_t front_luma[RASTER_W * RASTER_H];
    uint8_t back_luma[RASTER_W * RASTER_H];

    /* Real-time optical ball detector for 1P AI mode */
    int ball_x = RASTER_W / 2;
    int ball_y = RASTER_H / 2;
    bool ball_seen_frame = false;
    int ball_x_acc = 0;
    int ball_y_acc = 0;
    int ball_px_count = 0;

    enum VideoPins { HBLANK_PIN = 9, VBLANK_PIN = 10 };

    Video();
    virtual ~Video() {}
    virtual void video_init(int width, int height, const Settings::Video& settings);
    virtual void swap_buffers();
    virtual void show_cursor(bool show);
    static CUSTOM_LOGIC( video );
};

extern CHIP_DESC( VIDEO );
