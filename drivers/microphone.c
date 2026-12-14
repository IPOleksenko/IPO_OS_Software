#include "kmd_api.h"
#include "../include/kernel/ext.h"
#include "../include/driver/audio_fp.h"
#include "../include/ipo/mic.h"

/* Hardware Microphone & Audio Capture Driver (.kmd) for IPO_OS
 * - Drives PCI Intel HDA (hda-micro / hda-duplex), AC'97 (fixing REC_SEL=Mic & +20dB),
 *   and VirtIO-Sound capture paths through the kernel audio subsystem.
 * - Provides integer Q15 gain, +20dB boost, DC-offset blocker, noise gate,
 *   and real-time Peak/RMS VU metering with zero FPU instructions inside kernel space.
 */

extern int printf(const char *fmt, ...);
extern int snprintf(char *str, size_t size, const char *fmt, ...);
extern int atoi(const char *s);

extern void ipo_register_syscall(uint32_t num, void *handler);
extern void ipo_unregister_syscall(uint32_t num);
extern bool ipo_syscall_user_buf_ok(const void *ptr, size_t length);

extern bool process_in_process_context(void);
extern void *process_get_current(void);

extern int audio_get_active_backend(void);
extern const char *audio_get_backend_name(void);
extern void ac97_nam_wr16(uint16_t reg, uint16_t val);
extern uint16_t ac97_nam_rd16(uint16_t reg);

#define MIC_AUDIO_FORMAT_S16         2
#define MIC_AUDIO_DIR_CAPTURE        2u
#define MIC_BACKEND_NONE             0
#define MIC_BACKEND_PCSPK            1
#define MIC_BACKEND_SB16             2
#define MIC_BACKEND_AC97             3
#define MIC_BACKEND_HDA              4
#define MIC_BACKEND_VIRTIO_SND       5

#define AC97_NAM_MIC_VOL             0x0Eu
#define AC97_NAM_REC_SEL             0x1Au
#define AC97_NAM_REC_GAIN            0x1Cu

#define HDA_REG_STATESTS             0x0Eu
#define HDA_REG_IC                   0x60u
#define HDA_REG_IR                   0x64u
#define HDA_REG_IRS                  0x68u

typedef uint32_t k_audio_handle_t;

typedef struct {
    uint32_t struct_size;
    uint32_t device_id;
    char    *name;
    uint32_t name_cap;
    uint32_t name_len;
    uint32_t backend;
    uint32_t caps_flags;
    uint32_t pcm_formats_mask;
    uint32_t native_sample_rate;
    uint32_t min_sample_rate;
    uint32_t max_sample_rate;
    uint16_t max_channels;
    uint8_t  fp_arbitrary_supported;
    uint8_t  capture_supported;
    uint32_t ring_frames;
    uint32_t period_frames;
} k_audio_dev_info_t;

typedef struct {
    uint32_t struct_size;
    uint32_t device_id;
    uint32_t direction;
    int32_t  format;
    int32_t  channels;
    uint32_t sample_rate;
    uint32_t buffer_frames;
    uint8_t  use_fp_config;
    uint8_t  reserved0;
    uint16_t reserved1;
    audio_fp_config_t fp_config;
} k_audio_open_params_t;

typedef struct {
    uint32_t struct_size;
    uint32_t sample_rate;
    uint64_t played_frames;
    uint32_t played_ms;
    uint32_t queued_frames;
    uint32_t latency_us;
    uint32_t underruns;
    uint32_t overruns;
    uint32_t irq_count;
    uint8_t  running;
    uint8_t  paused;
    uint16_t reserved;
} k_audio_clock_t;

extern int ipo_audio_get_device_count(void);
extern int ipo_audio_get_device_info(uint32_t device_id, k_audio_dev_info_t *out_info);
extern int ipo_audio_open(const k_audio_open_params_t *params, k_audio_handle_t *out_handle);
extern int ipo_audio_close(k_audio_handle_t handle);
extern int ipo_audio_read(k_audio_handle_t handle, void *out_buf, size_t max_bytes);
extern int ipo_audio_get_clock(k_audio_handle_t handle, k_audio_clock_t *out_clock);

typedef struct {
    bool             used;
    k_audio_handle_t audio_h;
    void            *owner;
    uint32_t         sample_rate;
    int32_t          channels;
    int32_t          hp_px[2];
    int32_t          hp_py[2];
} mic_stream_slot_t;

static volatile int s_mic_lock = 0;
static uint32_t s_mic_ext_id = 0u;
static int s_backend_id = MIC_BACKEND_NONE;
static bool s_capture_supported = false;
static uint32_t s_native_rate = 44100u;
static char s_backend_name[48];
static char s_device_name[48];

static volatile uint8_t  s_source = IPO_MIC_SRC_MIC;
static volatile uint16_t s_gain_pct = 100u;
static volatile uint16_t s_gate_pct = 2u;
static volatile uint8_t  s_boost_20db = 1u;
static volatile uint8_t  s_muted = 0u;
static volatile uint8_t  s_dc_filter = 1u;

static volatile uint32_t s_peak_l = 0u, s_peak_r = 0u;
static volatile uint32_t s_rms_l = 0u, s_rms_r = 0u;
static volatile uint32_t s_last_sample_ms = 0u;
static volatile uint32_t s_last_decay_ms = 0u;
static volatile uint64_t s_total_frames = 0ULL;
static volatile uint32_t s_overruns = 0u;

/* Optional HDA MMIO + ADC node cache for direct codec input gain/mute */
static volatile uint8_t *s_hda_mmio = NULL;
static uint8_t s_hda_cad = 0u;
static uint8_t s_hda_adc_nid = 0u;
static uint8_t s_hda_pin_nids[8];
static int s_hda_pin_cnt = 0;

/* Dynamically growable capture stream slots */
static mic_stream_slot_t *s_slots = NULL;
static int s_slots_cap = 0;
static int16_t s_scratch[1024 * 2];

static void mic_lock(void) {
    while (__sync_lock_test_and_set(&s_mic_lock, 1)) {
        __asm__ volatile("pause");
    }
}

static void mic_unlock(void) {
    __sync_lock_release(&s_mic_lock);
}

static void mic_strlcpy(char *dst, const char *src, size_t cap) {
    if (!dst || cap == 0u) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1u;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static uint32_t int_sqrt32(uint32_t v) {
    uint32_t op = v, res = 0u, one = 1u << 30;
    while (one > op) one >>= 2;
    while (one != 0u) {
        if (op >= res + one) {
            op -= res + one;
            res = (res >> 1) + one;
        } else {
            res >>= 1;
        }
        one >>= 2;
    }
    return res;
}

static bool hda_ic_verb(uint8_t cad, uint8_t nid, uint32_t payload, uint32_t *out_resp) {
    if (!s_hda_mmio) return false;
    uint32_t cmd = ((uint32_t)(cad & 0xFu) << 28) | ((uint32_t)nid << 20) | (payload & 0xFFFFFu);
    volatile uint16_t *irs_p = (volatile uint16_t *)(s_hda_mmio + HDA_REG_IRS);
    volatile uint32_t *ic_p  = (volatile uint32_t *)(s_hda_mmio + HDA_REG_IC);
    volatile uint32_t *ir_p  = (volatile uint32_t *)(s_hda_mmio + HDA_REG_IR);

    for (int i = 0; i < 4000; i++) {
        if ((*irs_p & 0x01u) == 0u) break;
        __asm__ volatile("pause");
    }
    if (*irs_p & 0x01u) return false;
    *irs_p = 0x02u; /* Clear IRV */
    *ic_p = cmd;
    *irs_p = 0x01u; /* Trigger ICB */
    for (int i = 0; i < 8000; i++) {
        uint16_t st = *irs_p;
        if ((st & 0x01u) == 0u && (st & 0x02u) != 0u) {
            uint32_t resp = *ir_p;
            *irs_p = 0x02u;
            if (out_resp) *out_resp = resp;
            return true;
        }
        __asm__ volatile("pause");
    }
    return false;
}

static void hda_discover_codec(void) {
    uint32_t cnt = pci_get_count();
    const kmd_pci_device_t *found = NULL;
    for (uint32_t i = 0u; i < cnt; i++) {
        const kmd_pci_device_t *d = pci_get_device(i);
        if (d && d->class_code == 0x04u && d->subclass == 0x03u && !pci_bar_is_io(d, 0u)) {
            found = d;
            break;
        }
    }
    if (!found) return;
    uint64_t bar0 = pci_get_bar_addr(found, 0u);
    if (!bar0) return;
    s_hda_mmio = (volatile uint8_t *)pci_map_bar(bar0, 0x4000u);
    if (!s_hda_mmio) return;

    uint16_t st = *(volatile uint16_t *)(s_hda_mmio + HDA_REG_STATESTS);
    s_hda_cad = 0u;
    for (uint8_t c = 0u; c < 15u; c++) {
        if (st & (1u << c)) { s_hda_cad = c; break; }
    }

    uint32_t root = 0u;
    if (!hda_ic_verb(s_hda_cad, 0u, 0xF0004u, &root)) return;
    uint8_t fg0 = (uint8_t)((root >> 16) & 0xFFu);
    uint8_t fgn = (uint8_t)(root & 0xFFu);
    uint8_t afg = 0u;
    for (uint8_t f = 0u; f < fgn; f++) {
        uint32_t ft = 0u;
        if (hda_ic_verb(s_hda_cad, (uint8_t)(fg0 + f), 0xF0005u, &ft) && (ft & 0xFFu) == 0x01u) {
            afg = (uint8_t)(fg0 + f);
            break;
        }
    }
    if (!afg) return;

    uint32_t wn = 0u;
    if (!hda_ic_verb(s_hda_cad, afg, 0xF0004u, &wn)) return;
    uint8_t w0 = (uint8_t)((wn >> 16) & 0xFFu);
    uint8_t wcnt = (uint8_t)(wn & 0xFFu);
    s_hda_pin_cnt = 0;
    for (uint8_t w = 0u; w < wcnt; w++) {
        uint8_t nid = (uint8_t)(w0 + w);
        uint32_t wcap = 0u;
        if (!hda_ic_verb(s_hda_cad, nid, 0xF0009u, &wcap)) continue;
        uint8_t wtype = (uint8_t)((wcap >> 20) & 0x0Fu);
        if (wtype == 0x1u && s_hda_adc_nid == 0u) {
            s_hda_adc_nid = nid;
        } else if (wtype == 0x4u) {
            uint32_t pcap = 0u;
            if (hda_ic_verb(s_hda_cad, nid, 0xF000Cu, &pcap) && (pcap & (1u << 5))) {
                if (s_hda_pin_cnt < 8) s_hda_pin_nids[s_hda_pin_cnt++] = nid;
            }
        }
    }
}

static void apply_hardware_codec_settings(void) {
    if (!s_capture_supported) return;

    if (s_backend_id == MIC_BACKEND_AC97) {
        uint16_t rec_sel = 0x0000u; /* Mic */
        if (s_source == IPO_MIC_SRC_LINE_IN) rec_sel = 0x0404u;
        else if (s_source == IPO_MIC_SRC_MIXER) rec_sel = 0x0505u;
        ac97_nam_wr16(AC97_NAM_REC_SEL, rec_sel);

        /* AC97 Mic Volume register 0x0E: bit 15 mute, bit 6 = +20dB boost */
        uint16_t mic_reg = s_muted ? 0x8008u : (s_boost_20db ? 0x0040u : 0x0000u);
        ac97_nam_wr16(AC97_NAM_MIC_VOL, mic_reg);

        if (s_muted) {
            ac97_nam_wr16(AC97_NAM_REC_GAIN, 0x8000u);
        } else {
            uint32_t step = ((uint32_t)s_gain_pct * 15u) / 200u;
            if (step > 15u) step = 15u;
            ac97_nam_wr16(AC97_NAM_REC_GAIN, (uint16_t)((step << 8) | step));
        }
    } else if (s_backend_id == MIC_BACKEND_HDA && s_hda_mmio && s_hda_adc_nid) {
        uint32_t cap = 0u;
        (void)hda_ic_verb(s_hda_cad, s_hda_adc_nid, 0xF000Du, &cap);
        uint32_t steps = (cap >> 8) & 0x7Fu;
        if (steps == 0u) steps = 0x7Fu;
        uint32_t eff = (uint32_t)s_gain_pct + (s_boost_20db ? 50u : 0u);
        if (eff > 200u) eff = 200u;
        uint32_t g = (eff * steps) / 200u;
        if (g > steps) g = steps;
        uint32_t verb = s_muted ? 0x37080u : (0x37000u | g);
        (void)hda_ic_verb(s_hda_cad, s_hda_adc_nid, verb, NULL);
        for (int i = 0; i < s_hda_pin_cnt; i++) {
            (void)hda_ic_verb(s_hda_cad, s_hda_pin_nids[i], 0x70720u, NULL); /* Ensure PIN_IN_EN */
        }
    }
}

static void probe_audio_hardware(void) {
    s_backend_id = audio_get_active_backend();
    const char *bname = audio_get_backend_name();
    mic_strlcpy(s_backend_name, bname ? bname : "None", sizeof(s_backend_name));
    mic_strlcpy(s_device_name, "No Microphone Detected", sizeof(s_device_name));
    s_capture_supported = false;
    s_native_rate = 44100u;

    if (s_backend_id == MIC_BACKEND_NONE) return;

    char dbuf[64];
    memset(dbuf, 0, sizeof(dbuf));
    k_audio_dev_info_t info;
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    info.name = dbuf;
    info.name_cap = (uint32_t)sizeof(dbuf);
    if (ipo_audio_get_device_count() > 0 && ipo_audio_get_device_info(0u, &info) == 0) {
        s_capture_supported = (info.capture_supported != 0u);
        s_native_rate = info.native_sample_rate ? info.native_sample_rate : 44100u;
        if (dbuf[0]) mic_strlcpy(s_device_name, dbuf, sizeof(s_device_name));
    }

    if (s_backend_id == MIC_BACKEND_HDA) {
        hda_discover_codec();
        if (s_capture_supported) {
            mic_strlcpy(s_device_name, "Intel HDA Microphone (DMA)", sizeof(s_device_name));
        }
    } else if (s_backend_id == MIC_BACKEND_AC97 && s_capture_supported) {
        mic_strlcpy(s_device_name, "AC'97 Microphone Input (DMA)", sizeof(s_device_name));
    } else if (s_backend_id == MIC_BACKEND_VIRTIO_SND && s_capture_supported) {
        mic_strlcpy(s_device_name, "VirtIO-Sound Microphone", sizeof(s_device_name));
    }

    apply_hardware_codec_settings();
}

static void fill_mic_info(ipo_mic_info_t *out) {
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(*out);
    out->abi_version = IPO_MIC_ABI_VERSION;
    out->backend_id = (uint32_t)s_backend_id;
    out->capture_supported = s_capture_supported ? 1u : 0u;
    out->muted = s_muted;
    out->boost_20db = s_boost_20db;
    out->dc_filter = s_dc_filter;
    out->source = s_source;
    out->gain_pct = s_gain_pct;
    out->noise_gate_pct = s_gate_pct;
    out->sample_rate = s_native_rate;

    uint32_t active_cnt = 0u;
    k_audio_clock_t clk;
    for (int i = 0; i < s_slots_cap; i++) {
        if (!s_slots[i].used) continue;
        memset(&clk, 0, sizeof(clk));
        clk.struct_size = (uint32_t)sizeof(clk);
        if (ipo_audio_get_clock(s_slots[i].audio_h, &clk) != 0) {
            s_slots[i].used = false;
            continue;
        }
        active_cnt++;
    }
    out->active_streams = active_cnt;
    out->active = (active_cnt > 0u) ? 1u : 0u;
    out->peak_l = s_peak_l;
    out->peak_r = s_peak_r;
    out->rms_l = s_rms_l;
    out->rms_r = s_rms_r;
    out->overruns = s_overruns;
    out->frames_captured = s_total_frames;
    mic_strlcpy(out->backend_name, s_backend_name, sizeof(out->backend_name));
    mic_strlcpy(out->device_name, s_device_name, sizeof(out->device_name));
}

static int apply_mic_config(const ipo_mic_config_t *cfg) {
    if (!cfg || cfg->struct_size < sizeof(ipo_mic_config_t)) return -1;
    uint32_t f = cfg->flags ? cfg->flags : IPO_MIC_CFG_ALL;
    if (f & IPO_MIC_CFG_GAIN) {
        uint16_t g = cfg->gain_pct;
        if (g > 200u) g = 200u;
        s_gain_pct = g;
    }
    if (f & IPO_MIC_CFG_BOOST) s_boost_20db = cfg->boost_20db ? 1u : 0u;
    if (f & IPO_MIC_CFG_MUTE)  s_muted = cfg->muted ? 1u : 0u;
    if (f & IPO_MIC_CFG_SOURCE) {
        s_source = (cfg->source <= IPO_MIC_SRC_MIXER) ? cfg->source : IPO_MIC_SRC_MIC;
    }
    if (f & IPO_MIC_CFG_GATE) {
        uint16_t ng = cfg->noise_gate_pct;
        if (ng > 50u) ng = 50u;
        s_gate_pct = ng;
    }
    if (f & IPO_MIC_CFG_DC_FILTER) s_dc_filter = cfg->dc_filter ? 1u : 0u;

    apply_hardware_codec_settings();
    if (s_muted) {
        s_peak_l = s_peak_r = s_rms_l = s_rms_r = 0u;
    }
    return 0;
}

static int mic_open_internal(const ipo_mic_open_params_t *p, ipo_mic_handle_t *out_h) {
    if (!p || !out_h || !s_capture_supported) return -3;
    int32_t ch = (p->channels == 1) ? 1 : 2;
    uint32_t rate = p->sample_rate ? p->sample_rate : s_native_rate;
    uint32_t buf_frames = p->buffer_frames ? p->buffer_frames : 16384u;

    k_audio_open_params_t ap;
    memset(&ap, 0, sizeof(ap));
    ap.struct_size = (uint32_t)sizeof(ap);
    ap.device_id = 0u;
    ap.direction = MIC_AUDIO_DIR_CAPTURE;
    ap.format = MIC_AUDIO_FORMAT_S16;
    ap.channels = ch;
    ap.sample_rate = rate;
    ap.buffer_frames = buf_frames;

    k_audio_handle_t ah = 0u;
    int rc = ipo_audio_open(&ap, &ah);
    if (rc != 0 || ah == 0u) return rc ? rc : -3;

    mic_lock();
    void *cur_owner = process_in_process_context() ? process_get_current() : NULL;
    int free_idx = -1;
    for (int i = 0; i < s_slots_cap; i++) {
        if (!s_slots[i].used) { free_idx = i; break; }
    }
    if (free_idx < 0) {
        int ncap = (s_slots_cap > 0) ? (s_slots_cap * 2) : 8;
        mic_stream_slot_t *ns = (mic_stream_slot_t *)krealloc(s_slots, (size_t)ncap * sizeof(mic_stream_slot_t));
        if (!ns) {
            mic_unlock();
            (void)ipo_audio_close(ah);
            return -4;
        }
        memset(ns + s_slots_cap, 0, (size_t)(ncap - s_slots_cap) * sizeof(mic_stream_slot_t));
        free_idx = s_slots_cap;
        s_slots = ns;
        s_slots_cap = ncap;
    }
    memset(&s_slots[free_idx], 0, sizeof(mic_stream_slot_t));
    s_slots[free_idx].used = true;
    s_slots[free_idx].audio_h = ah;
    s_slots[free_idx].owner = cur_owner;
    s_slots[free_idx].sample_rate = rate;
    s_slots[free_idx].channels = ch;
    *out_h = (ipo_mic_handle_t)(free_idx + 1);
    mic_unlock();
    return 0;
}

static int mic_read_internal(ipo_mic_handle_t h, int16_t *dst_s16, size_t max_frames, bool dst_is_user) {
    if (!dst_s16 || max_frames == 0u) return 0;

    mic_lock();
    int idx = (int)h - 1;
    if (idx < 0 || idx >= s_slots_cap || !s_slots[idx].used) {
        mic_unlock();
        return -1;
    }
    if (process_in_process_context()) {
        void *cur = process_get_current();
        if (s_slots[idx].owner && s_slots[idx].owner != cur) {
            mic_unlock();
            return -1;
        }
    }
    k_audio_handle_t ah = s_slots[idx].audio_h;
    int32_t ch = s_slots[idx].channels;
    int32_t px[2] = { s_slots[idx].hp_px[0], s_slots[idx].hp_px[1] };
    int32_t py[2] = { s_slots[idx].hp_py[0], s_slots[idx].hp_py[1] };
    mic_unlock();

    size_t frame_bytes = (size_t)ch * sizeof(int16_t);
    size_t total_got_frames = 0u;
    uint32_t pk_l = 0u, pk_r = 0u;
    uint64_t sum_sq_l = 0ULL, sum_sq_r = 0ULL;

    /* Fixed-point gain scale (Q8): software boost on backends without hardware pre-amp */
    uint32_t boost_mul = (s_boost_20db && s_backend_id != MIC_BACKEND_AC97) ? 2u : 1u;
    int32_t gain_q8 = (int32_t)(((uint32_t)s_gain_pct * 256u * boost_mul) / 100u);
    int32_t gate_thresh = (int32_t)(((uint32_t)s_gate_pct * 32767u) / 100u);
    bool muted = (s_muted != 0u);
    bool use_hp = (s_dc_filter != 0u);

    while (total_got_frames < max_frames) {
        size_t chunk_f = max_frames - total_got_frames;
        if (chunk_f > 1024u) chunk_f = 1024u;
        int rb = ipo_audio_read(ah, s_scratch, chunk_f * frame_bytes);
        if (rb <= 0) break;
        size_t got_f = (size_t)rb / frame_bytes;
        if (got_f == 0u) break;

        for (size_t f = 0u; f < got_f; f++) {
            for (int c = 0; c < ch; c++) {
                size_t si = f * (size_t)ch + (size_t)c;
                int32_t s = (int32_t)s_scratch[si];
                if (muted) {
                    s_scratch[si] = 0;
                    continue;
                }
                if (use_hp) {
                    /* First-order DC blocker: y[n] = x[n] - x[n-1] + 0.995 * y[n-1] */
                    int32_t y = (s - px[c]) + ((32604 * py[c]) >> 15);
                    if (y > 65535) y = 65535;
                    else if (y < -65535) y = -65535;
                    px[c] = s;
                    py[c] = y;
                    s = y;
                }
                s = (s * gain_q8) >> 8;
                int32_t av = (s < 0) ? -s : s;
                if (gate_thresh > 0 && av < gate_thresh) {
                    s >>= 3;
                    av >>= 3;
                }
                if (s > 32767) { s = 32767; av = 32767; }
                else if (s < -32768) { s = -32768; av = 32768; }
                s_scratch[si] = (int16_t)s;

                uint32_t uav = (uint32_t)av;
                if (c == 0) {
                    if (uav > pk_l) pk_l = uav;
                    sum_sq_l += (uint64_t)uav * (uint64_t)uav;
                    if (ch == 1) {
                        if (uav > pk_r) pk_r = uav;
                        sum_sq_r += (uint64_t)uav * (uint64_t)uav;
                    }
                } else {
                    if (uav > pk_r) pk_r = uav;
                    sum_sq_r += (uint64_t)uav * (uint64_t)uav;
                }
            }
        }

        if (dst_is_user && !ipo_syscall_user_buf_ok(dst_s16 + total_got_frames * (size_t)ch, got_f * frame_bytes)) {
            return -1;
        }
        memcpy(dst_s16 + total_got_frames * (size_t)ch, s_scratch, got_f * frame_bytes);
        total_got_frames += got_f;
        if (got_f < chunk_f) break;
    }

    k_audio_clock_t clk;
    memset(&clk, 0, sizeof(clk));
    clk.struct_size = (uint32_t)sizeof(clk);
    uint32_t cur_ovr = 0u;
    if (ipo_audio_get_clock(ah, &clk) == 0) cur_ovr = clk.overruns;

    mic_lock();
    if (idx < s_slots_cap && s_slots[idx].used && s_slots[idx].audio_h == ah) {
        s_slots[idx].hp_px[0] = px[0]; s_slots[idx].hp_px[1] = px[1];
        s_slots[idx].hp_py[0] = py[0]; s_slots[idx].hp_py[1] = py[1];
    }
    if (total_got_frames > 0u) {
        s_total_frames += (uint64_t)total_got_frames;
        s_last_sample_ms = timer_millis();
        uint32_t npl = (pk_l * 1000u) / 32767u;
        uint32_t npr = (pk_r * 1000u) / 32767u;
        uint32_t rl = int_sqrt32((uint32_t)(sum_sq_l / total_got_frames));
        uint32_t rr = int_sqrt32((uint32_t)(sum_sq_r / total_got_frames));
        uint32_t nrl = (rl * 1000u) / 32767u;
        uint32_t nrr = (rr * 1000u) / 32767u;
        if (npl > 1000u) npl = 1000u;
        if (npr > 1000u) npr = 1000u;
        if (nrl > 1000u) nrl = 1000u;
        if (nrr > 1000u) nrr = 1000u;
        s_peak_l = (npl >= s_peak_l) ? npl : ((s_peak_l * 3u + npl) / 4u);
        s_peak_r = (npr >= s_peak_r) ? npr : ((s_peak_r * 3u + npr) / 4u);
        s_rms_l = (s_rms_l * 2u + nrl) / 3u;
        s_rms_r = (s_rms_r * 2u + nrr) / 3u;
    }
    s_overruns = cur_ovr;
    mic_unlock();

    return (int)total_got_frames;
}

static int mic_close_internal(ipo_mic_handle_t h) {
    mic_lock();
    int idx = (int)h - 1;
    if (idx < 0 || idx >= s_slots_cap || !s_slots[idx].used) {
        mic_unlock();
        return -1;
    }
    if (process_in_process_context()) {
        void *cur = process_get_current();
        if (s_slots[idx].owner && s_slots[idx].owner != cur) {
            mic_unlock();
            return -1;
        }
    }
    k_audio_handle_t ah = s_slots[idx].audio_h;
    s_slots[idx].used = false;
    s_slots[idx].audio_h = 0u;
    mic_unlock();
    return ipo_audio_close(ah);
}

/* ============================================================================
 * Userspace Syscall Entry Points (0x2230 .. 0x2234)
 * ============================================================================ */

static uint32_t kmd_sys_mic_get_info(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 1u || !argv || !argv[0]) return (uint32_t)-1;
    ipo_mic_info_t *uinfo = (ipo_mic_info_t *)(uintptr_t)argv[0];
    if (!ipo_syscall_user_buf_ok(uinfo, sizeof(*uinfo))) return (uint32_t)-1;
    ipo_mic_info_t tmp;
    fill_mic_info(&tmp);
    memcpy(uinfo, &tmp, sizeof(tmp));
    return 0u;
}

static uint32_t kmd_sys_mic_set_config(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 1u || !argv || !argv[0]) return (uint32_t)-1;
    const ipo_mic_config_t *ucfg = (const ipo_mic_config_t *)(uintptr_t)argv[0];
    if (!ipo_syscall_user_buf_ok(ucfg, sizeof(*ucfg))) return (uint32_t)-1;
    ipo_mic_config_t kcfg = *ucfg;
    return (uint32_t)apply_mic_config(&kcfg);
}

static uint32_t kmd_sys_mic_open(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 2u || !argv || !argv[0] || !argv[1]) return (uint32_t)-1;
    const ipo_mic_open_params_t *up = (const ipo_mic_open_params_t *)(uintptr_t)argv[0];
    ipo_mic_handle_t *uh = (ipo_mic_handle_t *)(uintptr_t)argv[1];
    if (!ipo_syscall_user_buf_ok(up, sizeof(*up)) || !ipo_syscall_user_buf_ok(uh, sizeof(*uh))) {
        return (uint32_t)-1;
    }
    ipo_mic_open_params_t kp = *up;
    ipo_mic_handle_t kh = 0u;
    int rc = mic_open_internal(&kp, &kh);
    if (rc == 0) *uh = kh;
    return (uint32_t)rc;
}

static uint32_t kmd_sys_mic_read(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 3u || !argv || !argv[1]) return (uint32_t)-1;
    return (uint32_t)mic_read_internal((ipo_mic_handle_t)argv[0],
                                       (int16_t *)(uintptr_t)argv[1],
                                       (size_t)argv[2], true);
}

static uint32_t kmd_sys_mic_close(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 1u || !argv) return (uint32_t)-1;
    return (uint32_t)mic_close_internal((ipo_mic_handle_t)argv[0]);
}

/* ============================================================================
 * Kernel Extension Interface ("audio.microphone") for Slate Settings & Drivers
 * ============================================================================ */

static int mic_ext_invoke(uint32_t op, uintptr_t a0, uintptr_t a1, uintptr_t a2, uintptr_t a3, void *priv) {
    (void)a3; (void)priv;
    switch (op) {
    case IPO_MIC_OP_PING:
        return (int)IPO_MIC_ABI_VERSION;
    case IPO_MIC_OP_GET_INFO:
        if (!a0) return -1;
        fill_mic_info((ipo_mic_info_t *)a0);
        return 0;
    case IPO_MIC_OP_SET_CONFIG:
        return apply_mic_config((const ipo_mic_config_t *)a0);
    case IPO_MIC_OP_OPEN:
        return mic_open_internal((const ipo_mic_open_params_t *)a0, (ipo_mic_handle_t *)a1);
    case IPO_MIC_OP_READ_S16:
        return mic_read_internal((ipo_mic_handle_t)a0, (int16_t *)a1, (size_t)a2, false);
    case IPO_MIC_OP_CLOSE:
        return mic_close_internal((ipo_mic_handle_t)a0);
    default:
        return -1;
    }
}

static void mic_on_tick(void) {
    uint32_t now = timer_millis();
    if (now - s_last_sample_ms > 180u && now - s_last_decay_ms >= 35u) {
        s_last_decay_ms = now;
        s_peak_l = (s_peak_l * 7u) / 10u;
        s_peak_r = (s_peak_r * 7u) / 10u;
        s_rms_l = (s_rms_l * 7u) / 10u;
        s_rms_r = (s_rms_r * 7u) / 10u;
    }
}

static int mic_on_command(const char *cmd, int argc, char **argv) {
    if (!cmd || strcmp(cmd, "mic") != 0) return -1;

    if (argc >= 3 && argv[1] && argv[2]) {
        ipo_mic_config_t c;
        memset(&c, 0, sizeof(c));
        c.struct_size = (uint32_t)sizeof(c);
        if (strcmp(argv[1], "gain") == 0) {
            c.flags = IPO_MIC_CFG_GAIN;
            int v = atoi(argv[2]);
            if (v < 0) v = 0;
            if (v > 200) v = 200;
            c.gain_pct = (uint16_t)v;
            apply_mic_config(&c);
        } else if (strcmp(argv[1], "mute") == 0) {
            c.flags = IPO_MIC_CFG_MUTE;
            c.muted = (atoi(argv[2]) != 0) ? 1u : 0u;
            apply_mic_config(&c);
        } else if (strcmp(argv[1], "boost") == 0) {
            c.flags = IPO_MIC_CFG_BOOST;
            c.boost_20db = (atoi(argv[2]) != 0) ? 1u : 0u;
            apply_mic_config(&c);
        } else if (strcmp(argv[1], "src") == 0) {
            c.flags = IPO_MIC_CFG_SOURCE;
            if (strcmp(argv[2], "line") == 0) c.source = IPO_MIC_SRC_LINE_IN;
            else if (strcmp(argv[2], "mix") == 0) c.source = IPO_MIC_SRC_MIXER;
            else c.source = IPO_MIC_SRC_MIC;
            apply_mic_config(&c);
        }
    }

    ipo_mic_info_t info;
    fill_mic_info(&info);
    const char *src_n = (info.source == IPO_MIC_SRC_LINE_IN) ? "Line-In"
                      : (info.source == IPO_MIC_SRC_MIXER) ? "Stereo Mix" : "Microphone";
    printf("=== Microphone Driver Status (microphone.kmd) ===\n");
    printf("  Device:   %s\n", info.device_name);
    printf("  Backend:  %s (id=%u, capture=%s)\n",
           info.backend_name, (unsigned)info.backend_id, info.capture_supported ? "YES" : "NO");
    printf("  Source:   %s | Gain: %u%% | +20dB Boost: %s | Muted: %s\n",
           src_n, (unsigned)info.gain_pct, info.boost_20db ? "ON" : "OFF", info.muted ? "YES" : "NO");
    printf("  Streams:  %u active | Rate: %u Hz | Captured: %llu frames | Overruns: %u\n",
           (unsigned)info.active_streams, (unsigned)info.sample_rate,
           (unsigned long long)info.frames_captured, (unsigned)info.overruns);
    return 0;
}

static driver_t s_mic_drv = {
    .name        = "microphone",
    .description = "IPO_OS Hardware Microphone & Audio Capture Driver",
    .flags       = DRIVER_FLAG_KERNEL | DRIVER_FLAG_ACTIVE | DRIVER_FLAG_CONTINUOUS_TICK,
    .on_tick     = mic_on_tick,
    .on_command  = mic_on_command,
};

int kmd_main_init(void) {
    probe_audio_hardware();

    ipo_register_syscall(IPO_SYSCALL_MIC_GET_INFO,   kmd_sys_mic_get_info);
    ipo_register_syscall(IPO_SYSCALL_MIC_SET_CONFIG, kmd_sys_mic_set_config);
    ipo_register_syscall(IPO_SYSCALL_MIC_OPEN,       kmd_sys_mic_open);
    ipo_register_syscall(IPO_SYSCALL_MIC_READ,       kmd_sys_mic_read);
    ipo_register_syscall(IPO_SYSCALL_MIC_CLOSE,      kmd_sys_mic_close);

    ipo_ext_desc_t edesc;
    memset(&edesc, 0, sizeof(edesc));
    edesc.name        = "audio.microphone";
    edesc.category    = "audio";
    edesc.description = "Hardware Microphone Input, Codec Mixer & Conditioning Driver";
    edesc.flags       = IPO_EXT_FLAG_KERNEL | IPO_EXT_FLAG_ACTIVE | IPO_EXT_FLAG_UPDATABLE;
    edesc.invoke      = mic_ext_invoke;
    s_mic_ext_id = ipo_ext_register(&edesc, 0u);

    driver_register(&s_mic_drv);
    printf("[microphone] Loaded (%s, backend=%s, capture=%s, rate=%uHz).\n",
           s_device_name, s_backend_name, s_capture_supported ? "yes" : "no", (unsigned)s_native_rate);
    return 0;
}

int kmd_main_cleanup(void) {
    ipo_unregister_syscall(IPO_SYSCALL_MIC_CLOSE);
    ipo_unregister_syscall(IPO_SYSCALL_MIC_READ);
    ipo_unregister_syscall(IPO_SYSCALL_MIC_OPEN);
    ipo_unregister_syscall(IPO_SYSCALL_MIC_SET_CONFIG);
    ipo_unregister_syscall(IPO_SYSCALL_MIC_GET_INFO);

    mic_lock();
    for (int i = 0; i < s_slots_cap; i++) {
        if (s_slots[i].used) {
            (void)ipo_audio_close(s_slots[i].audio_h);
            s_slots[i].used = false;
        }
    }
    if (s_slots) { kfree(s_slots); s_slots = NULL; }
    s_slots_cap = 0;
    mic_unlock();

    if (s_mic_ext_id != 0u) {
        ipo_ext_unregister(s_mic_ext_id, 0u);
        s_mic_ext_id = 0u;
    }
    driver_unregister_force("microphone");
    printf("[microphone] Unloaded cleanly.\n");
    return 0;
}
