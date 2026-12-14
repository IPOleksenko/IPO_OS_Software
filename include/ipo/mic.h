#ifndef IPO_PUBLIC_MIC_H
#define IPO_PUBLIC_MIC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define IPO_MIC_ABI_VERSION    0x00010000u
#define IPO_MIC_CFG_PATH       "/system/config/mic.cfg"

#ifndef IPO_SYSCALL_MIC_GET_INFO
#define IPO_SYSCALL_MIC_GET_INFO    0x2230u
#define IPO_SYSCALL_MIC_SET_CONFIG  0x2231u
#define IPO_SYSCALL_MIC_OPEN        0x2232u
#define IPO_SYSCALL_MIC_READ        0x2233u
#define IPO_SYSCALL_MIC_CLOSE       0x2234u
#endif

enum {
    IPO_MIC_SRC_MIC     = 0,
    IPO_MIC_SRC_LINE_IN = 1,
    IPO_MIC_SRC_MIXER   = 2
};

/* Kernel extension operations ("audio.microphone") */
enum {
    IPO_MIC_OP_PING       = 0u,
    IPO_MIC_OP_GET_INFO   = 1u,
    IPO_MIC_OP_SET_CONFIG = 2u,
    IPO_MIC_OP_OPEN       = 3u,
    IPO_MIC_OP_READ_S16   = 4u,
    IPO_MIC_OP_CLOSE      = 5u
};

#define IPO_MIC_CFG_GAIN       (1u << 0)
#define IPO_MIC_CFG_BOOST      (1u << 1)
#define IPO_MIC_CFG_MUTE       (1u << 2)
#define IPO_MIC_CFG_SOURCE     (1u << 3)
#define IPO_MIC_CFG_GATE       (1u << 4)
#define IPO_MIC_CFG_DC_FILTER  (1u << 5)
#define IPO_MIC_CFG_ALL        0x3Fu

typedef uint32_t ipo_mic_handle_t;

typedef struct {
    uint32_t struct_size;
    uint32_t abi_version;
    uint32_t backend_id;
    uint8_t  capture_supported;
    uint8_t  active;
    uint8_t  muted;
    uint8_t  boost_20db;
    uint8_t  dc_filter;
    uint8_t  source;
    uint16_t gain_pct;       /* 0 .. 200 (100 = 0 dB unity) */
    uint16_t noise_gate_pct; /* 0 .. 50 */
    uint16_t reserved0;
    uint32_t sample_rate;
    uint32_t peak_l;         /* 0 .. 1000 */
    uint32_t peak_r;         /* 0 .. 1000 */
    uint32_t rms_l;          /* 0 .. 1000 */
    uint32_t rms_r;          /* 0 .. 1000 */
    uint32_t active_streams;
    uint32_t overruns;
    uint64_t frames_captured;
    char     backend_name[48];
    char     device_name[48];
} ipo_mic_info_t;

typedef struct {
    uint32_t struct_size;
    uint32_t flags;
    uint16_t gain_pct;
    uint16_t noise_gate_pct;
    uint8_t  source;
    uint8_t  boost_20db;
    uint8_t  muted;
    uint8_t  dc_filter;
} ipo_mic_config_t;

typedef struct {
    uint32_t struct_size;
    uint32_t sample_rate;    /* e.g. 44100 or 22050 */
    int32_t  channels;       /* 1 or 2 */
    uint32_t buffer_frames;  /* 0 = driver default */
} ipo_mic_open_params_t;

/* Userspace C API (implemented in libapp.a -> lib/mic.c) */
bool ipo_mic_is_available(void);
int  ipo_mic_get_info(ipo_mic_info_t *out_info);
int  ipo_mic_set_config(const ipo_mic_config_t *cfg);
int  ipo_mic_open(uint32_t sample_rate, int channels, uint32_t buffer_frames, ipo_mic_handle_t *out_handle);
int  ipo_mic_read_s16(ipo_mic_handle_t handle, int16_t *out_pcm, size_t max_frames);
int  ipo_mic_read_f32(ipo_mic_handle_t handle, float *out_pcm, size_t max_frames);
int  ipo_mic_close(ipo_mic_handle_t handle);
bool ipo_mic_load_config(void);
bool ipo_mic_save_config(const ipo_mic_config_t *cfg);

#ifdef __cplusplus
}
#endif

#endif /* IPO_PUBLIC_MIC_H */
