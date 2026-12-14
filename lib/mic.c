#include <ipo/mic.h>
#include <syscall.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int mic_raw_syscalls_present(void) {
    ipo_mic_info_t info;
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    return ipo_syscall(IPO_SYSCALL_MIC_GET_INFO, 1u, (uint32_t[]){(uint32_t)(uintptr_t)&info}) == 0;
}

bool ipo_mic_is_available(void) {
    ipo_mic_info_t info;
    if (ipo_mic_get_info(&info) == 0) {
        return info.capture_supported != 0u;
    }
    return false;
}

int ipo_mic_get_info(ipo_mic_info_t *out_info) {
    if (!out_info) return -1;
    memset(out_info, 0, sizeof(*out_info));
    out_info->struct_size = (uint32_t)sizeof(*out_info);
    uint32_t args[1] = { (uint32_t)(uintptr_t)out_info };
    return ipo_syscall(IPO_SYSCALL_MIC_GET_INFO, 1u, args);
}

int ipo_mic_set_config(const ipo_mic_config_t *cfg) {
    if (!cfg) return -1;
    uint32_t args[1] = { (uint32_t)(uintptr_t)cfg };
    return ipo_syscall(IPO_SYSCALL_MIC_SET_CONFIG, 1u, args);
}

static int s_open_channels[64];

int ipo_mic_open(uint32_t sample_rate, int channels, uint32_t buffer_frames, ipo_mic_handle_t *out_handle) {
    if (!out_handle) return -1;
    ipo_mic_open_params_t p;
    memset(&p, 0, sizeof(p));
    p.struct_size = (uint32_t)sizeof(p);
    p.sample_rate = sample_rate ? sample_rate : 44100u;
    p.channels = (channels == 1) ? 1 : 2;
    p.buffer_frames = buffer_frames;
    uint32_t args[2] = { (uint32_t)(uintptr_t)&p, (uint32_t)(uintptr_t)out_handle };
    int rc = ipo_syscall(IPO_SYSCALL_MIC_OPEN, 2u, args);
    if (rc == 0 && *out_handle > 0u && *out_handle < 64u) {
        s_open_channels[*out_handle] = p.channels;
    }
    return rc;
}

int ipo_mic_read_s16(ipo_mic_handle_t handle, int16_t *out_pcm, size_t max_frames) {
    if (!out_pcm || max_frames == 0u) return 0;
    uint32_t args[3] = { handle, (uint32_t)(uintptr_t)out_pcm, (uint32_t)max_frames };
    return ipo_syscall(IPO_SYSCALL_MIC_READ, 3u, args);
}

int ipo_mic_read_f32(ipo_mic_handle_t handle, float *out_pcm, size_t max_frames) {
    if (!out_pcm || max_frames == 0u) return 0;
    int ch = (handle > 0u && handle < 64u && s_open_channels[handle] == 1) ? 1 : 2;
    size_t chunk = (max_frames > 2048u) ? 2048u : max_frames;
    int16_t *tmp = (int16_t *)malloc(chunk * (size_t)ch * sizeof(int16_t));
    if (!tmp) return -4;
    int got = ipo_mic_read_s16(handle, tmp, chunk);
    if (got > 0) {
        size_t nsamp = (size_t)got * (size_t)ch;
        for (size_t i = 0u; i < nsamp; i++) {
            out_pcm[i] = (float)tmp[i] / 32768.0f;
        }
    }
    free(tmp);
    return got;
}

int ipo_mic_close(ipo_mic_handle_t handle) {
    uint32_t args[1] = { handle };
    return ipo_syscall(IPO_SYSCALL_MIC_CLOSE, 1u, args);
}

bool ipo_mic_save_config(const ipo_mic_config_t *cfg) {
    if (!cfg) return false;
    FILE *f = fopen(IPO_MIC_CFG_PATH, "wb");
    if (!f) return false;
    fprintf(f, "gain=%u\nboost=%u\nmute=%u\nsource=%u\ngate=%u\ndc_filter=%u\n",
            (unsigned)cfg->gain_pct, (unsigned)cfg->boost_20db, (unsigned)cfg->muted,
            (unsigned)cfg->source, (unsigned)cfg->noise_gate_pct, (unsigned)cfg->dc_filter);
    fclose(f);
    return true;
}

bool ipo_mic_load_config(void) {
    if (!mic_raw_syscalls_present()) return false;
    FILE *f = fopen(IPO_MIC_CFG_PATH, "rb");
    if (!f) return false;
    ipo_mic_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.struct_size = (uint32_t)sizeof(cfg);
    cfg.flags = IPO_MIC_CFG_ALL;
    cfg.gain_pct = 100u;
    cfg.boost_20db = 1u;
    cfg.dc_filter = 1u;
    cfg.noise_gate_pct = 2u;

    char line[128];
    while (fgets(line, sizeof(line), f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq++ = '\0';
        int v = atoi(eq);
        if (strcmp(line, "gain") == 0) cfg.gain_pct = (uint16_t)(v < 0 ? 0 : (v > 200 ? 200 : v));
        else if (strcmp(line, "boost") == 0) cfg.boost_20db = v ? 1u : 0u;
        else if (strcmp(line, "mute") == 0) cfg.muted = v ? 1u : 0u;
        else if (strcmp(line, "source") == 0) cfg.source = (uint8_t)(v < 0 ? 0 : (v > 2 ? 2 : v));
        else if (strcmp(line, "gate") == 0) cfg.noise_gate_pct = (uint16_t)(v < 0 ? 0 : (v > 50 ? 50 : v));
        else if (strcmp(line, "dc_filter") == 0) cfg.dc_filter = v ? 1u : 0u;
    }
    fclose(f);
    return ipo_mic_set_config(&cfg) == 0;
}
