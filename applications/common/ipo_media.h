#ifndef IPO_MEDIA_H
#define IPO_MEDIA_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * 1. RGBA+ High-Precision Image & Layered Project Core
 * ============================================================================ */

typedef struct {
    int    w, h;
    float *rgba; /* Interleaved R, G, B, A float32 (4 floats/px; supports HDR > 1.0) */
} ipo_imgf_t;

typedef struct {
    int       w, h;
    uint32_t *argb; /* Packed 0xAARRGGBB (little-endian BGRA in memory) */
} ipo_img8_t;

typedef struct {
    int         w, h;
    int         frame_count;
    int         loop_count;
    uint32_t  **frames;   /* frame_count pointers to ARGB8888 (w * h) */
    int        *delays_ms;
} ipo_anim_t;

void       ipo_imgf_free(ipo_imgf_t *img);
ipo_imgf_t ipo_imgf_create(int w, int h);
ipo_imgf_t ipo_imgf_clone(const ipo_imgf_t *src);
void       ipo_img8_free(ipo_img8_t *img);
void       ipo_anim_free(ipo_anim_t *anim);

bool ipo_img_load_file(const char *path, ipo_imgf_t *out_f, ipo_img8_t *out_8,
                       ipo_anim_t *out_anim, char *out_fmt_name, size_t fmt_cap);
bool ipo_img_load_mem(const uint8_t *buf, size_t len, ipo_imgf_t *out_f, ipo_img8_t *out_8);
bool ipo_img_encode_jpg_argb(const uint32_t *argb, int w, int h, int quality,
                             uint8_t **out_data, size_t *out_len);
bool ipo_imgf_save_file(const char *path, const ipo_imgf_t *img, float exposure);
void ipo_imgf_to_argb8(const ipo_imgf_t *src, uint32_t *dst_argb, float exposure);

/* ============================================================================
 * 2. Fast Viewport Scaler & Alpha Transparency Blitter
 * ============================================================================ */

enum {
    IPO_BG_CHECKER = 0,
    IPO_BG_BLACK   = 1,
    IPO_BG_WHITE   = 2
};

void ipo_blit_argb_scaled(uint32_t *dst_fb, int dst_w, int dst_h,
                          int vx, int vy, int vw, int vh,
                          const uint32_t *src_argb, int sw, int sh,
                          bool has_alpha, int bg_mode, int checker_sz,
                          int pan_x, int pan_y, float zoom);

void ipo_blit_imgf_scaled(uint32_t *dst_fb, int dst_w, int dst_h,
                          int vx, int vy, int vw, int vh,
                          const ipo_imgf_t *src, float exposure, int bg_mode,
                          int pan_x, int pan_y, float zoom);

/* ============================================================================
 * 3. Arbitrary-Length Streaming Audio Reader & WAV Writer
 * ============================================================================ */

typedef struct ipo_aud_stream ipo_aud_stream_t;

typedef struct {
    int      sample_rate;
    int      channels;      /* 1 or 2 */
    int      bits;          /* Source bit depth */
    uint64_t total_frames;  /* 0 if unknown/streaming */
    uint32_t duration_ms;
    char     codec[32];
} ipo_aud_info_t;

ipo_aud_stream_t *ipo_aud_open(const char *path, ipo_aud_info_t *out_info);
void              ipo_aud_close(ipo_aud_stream_t *st);
int               ipo_aud_read_s16(ipo_aud_stream_t *st, int16_t *out_interleaved, int max_frames);
bool              ipo_aud_seek_ms(ipo_aud_stream_t *st, uint32_t ms);
uint32_t          ipo_aud_tell_ms(const ipo_aud_stream_t *st);

/* In-memory Float32 Stereo Audio Buffer for Audio Studio & Video Editor mixing */
typedef struct {
    int      sample_rate;
    int      channels;   /* Normalized 2 (stereo) for easy mixing */
    size_t   frames;
    size_t   cap;
    float   *pcm;        /* Interleaved L, R float32 [-1.0 .. +1.0+] */
    char     src_codec[32];
} ipo_aud_buf_t;

bool ipo_aud_buf_load(const char *path, size_t max_frames_limit, ipo_aud_buf_t *out);
void ipo_aud_buf_free(ipo_aud_buf_t *b);
bool ipo_aud_buf_save_wav(const char *path, const ipo_aud_buf_t *b, bool ieee_float);

/* ============================================================================
 * 4. Arbitrary-Length Streaming Video Reader & AVI Exporter
 * ============================================================================ */

typedef enum {
    IPO_MEDIA_NONE = 0,
    IPO_MEDIA_IMAGE,
    IPO_MEDIA_ANIM,
    IPO_MEDIA_VIDEO,
    IPO_MEDIA_AUDIO
} ipo_media_kind_t;

typedef struct ipo_vid_stream ipo_vid_stream_t;

typedef struct {
    int      width, height;
    float    fps;
    uint32_t frame_count;
    uint32_t duration_ms;
    bool     has_alpha;
    bool     has_audio;
    bool     unsupported_codec;
    int      audio_rate;
    int      audio_channels;
    char     codec[40];
} ipo_vid_info_t;

ipo_media_kind_t ipo_media_sniff(const char *path);

ipo_vid_stream_t *ipo_vid_open(const char *path, ipo_vid_info_t *out_info);
void              ipo_vid_close(ipo_vid_stream_t *vs);
bool              ipo_vid_step_frame(ipo_vid_stream_t *vs, uint32_t *out_pts_ms,
                                     const uint32_t **out_argb, int *out_w, int *out_h);
bool              ipo_vid_seek_ms(ipo_vid_stream_t *vs, uint32_t ms);
int               ipo_vid_read_audio_s16(ipo_vid_stream_t *vs, int16_t *out_pcm, int max_frames);

/* Fast RIFF AVI Writer (MJPG/BGRA32 RGBA + S16 PCM Audio + idx1 Index) */
typedef struct ipo_avi_writer ipo_avi_writer_t;

ipo_avi_writer_t *ipo_avi_writer_open(const char *path, int w, int h, int fps,
                                      bool use_mjpeg, bool with_alpha,
                                      int audio_rate, int audio_channels);
bool              ipo_avi_writer_add_video(ipo_avi_writer_t *aw, const uint32_t *argb);
bool              ipo_avi_writer_add_audio(ipo_avi_writer_t *aw, const int16_t *pcm, int frames);
bool              ipo_avi_writer_close(ipo_avi_writer_t *aw);

#ifdef __cplusplus
}
#endif

#endif /* IPO_MEDIA_H */
