#include <ipo/midi.h>
#include <ipc.h>
#include <syscall.h>
#include <string.h>

static int             s_midi_shm_handle = -1;
static ipo_midi_shm_t *s_midi_shm = NULL;

static ipo_midi_shm_t *midi_get_shm(void) {
    if (s_midi_shm != NULL) {
        if (__atomic_load_n(&s_midi_shm->magic, __ATOMIC_ACQUIRE) == IPO_MIDI_SHM_MAGIC &&
            __atomic_load_n(&s_midi_shm->active, __ATOMIC_ACQUIRE) != 0u) {
            return s_midi_shm;
        }
        (void)ipo_shm_detach(s_midi_shm_handle);
        s_midi_shm_handle = -1;
        s_midi_shm = NULL;
    }

    int h = ipo_shm_open(IPO_MIDI_SHM_NAME, IPO_SHM_RIGHT_READ | IPO_SHM_RIGHT_WRITE);
    if (h < 0) {
        return NULL;
    }
    void *addr = NULL;
    uint32_t sz = 0u;
    if (ipo_shm_attach(h, &addr, &sz) < 0 || !addr || sz < sizeof(ipo_midi_shm_t)) {
        (void)ipo_shm_detach(h);
        return NULL;
    }
    ipo_midi_shm_t *shm = (ipo_midi_shm_t *)addr;
    if (__atomic_load_n(&shm->magic, __ATOMIC_ACQUIRE) != IPO_MIDI_SHM_MAGIC ||
        __atomic_load_n(&shm->abi_version, __ATOMIC_ACQUIRE) != IPO_MIDI_ABI_VERSION ||
        __atomic_load_n(&shm->active, __ATOMIC_ACQUIRE) == 0u) {
        (void)ipo_shm_detach(h);
        return NULL;
    }
    s_midi_shm_handle = h;
    s_midi_shm = shm;
    return shm;
}

static void midi_strlcpy_local(char *dst, const char *src, size_t cap) {
    if (!dst || cap == 0u) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t i = 0u;
    while (i + 1u < cap && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

int ipo_midi_get_info(ipo_midi_info_t *out_info) {
    if (!out_info) return -1;
    memset(out_info, 0, sizeof(*out_info));
    out_info->struct_size = (uint32_t)sizeof(*out_info);

    ipo_midi_shm_t *shm = midi_get_shm();
    if (!shm) return -1;

    uint32_t head  = __atomic_load_n(&shm->head_seq, __ATOMIC_ACQUIRE);
    uint32_t floor = __atomic_load_n(&shm->read_floor, __ATOMIC_ACQUIRE);
    uint32_t avail = (head >= floor) ? (head - floor) : 0u;
    if (avail > IPO_MIDI_RING_CAP) avail = IPO_MIDI_RING_CAP;

    out_info->abi_version          = shm->abi_version;
    out_info->mpu401_present       = shm->mpu401_present;
    out_info->com2_present         = shm->com2_present;
    out_info->opl_present          = shm->opl_present;
    out_info->mpu401_port          = shm->mpu401_port;
    out_info->com2_port            = shm->com2_port;
    out_info->opl_port             = shm->opl_port;
    out_info->active_notes_mask_lo = __atomic_load_n(&shm->active_notes_mask_lo, __ATOMIC_RELAXED);
    out_info->rx_events            = __atomic_load_n(&shm->rx_events, __ATOMIC_RELAXED);
    out_info->tx_events            = __atomic_load_n(&shm->tx_events, __ATOMIC_RELAXED);
    out_info->pending_events       = avail;
    out_info->dropped_events       = __atomic_load_n(&shm->dropped_events, __ATOMIC_RELAXED);
    out_info->last_status          = __atomic_load_n(&shm->last_status, __ATOMIC_RELAXED);
    out_info->last_data1           = __atomic_load_n(&shm->last_data1, __ATOMIC_RELAXED);
    out_info->last_data2           = __atomic_load_n(&shm->last_data2, __ATOMIC_RELAXED);
    out_info->last_source          = __atomic_load_n(&shm->last_source, __ATOMIC_RELAXED);
    midi_strlcpy_local(out_info->device_name, shm->device_name, sizeof(out_info->device_name));
    return 0;
}

int ipo_midi_read(ipo_midi_event_t *out_events, uint32_t max_count, uint32_t *in_out_cursor) {
    if (!out_events || max_count == 0u || !in_out_cursor) return 0;
    ipo_midi_shm_t *shm = midi_get_shm();
    if (!shm) return 0;

    uint32_t head   = __atomic_load_n(&shm->head_seq, __ATOMIC_ACQUIRE);
    uint32_t floor  = __atomic_load_n(&shm->read_floor, __ATOMIC_ACQUIRE);
    uint32_t oldest = (head > IPO_MIDI_RING_CAP) ? (head - IPO_MIDI_RING_CAP) : 0u;
    if (oldest < floor) oldest = floor;

    uint32_t cur = *in_out_cursor;
    if (cur < oldest) {
        __atomic_fetch_add(&shm->dropped_events, oldest - cur, __ATOMIC_RELAXED);
        cur = oldest;
    }
    if (cur > head) cur = head;

    uint32_t avail = head - cur;
    if (avail > max_count) avail = max_count;

    uint32_t got = 0u;
    for (uint32_t i = 0u; i < avail; i++) {
        uint32_t expected_seq = cur + i + 1u;
        ipo_midi_event_t *slot = &shm->ring[(cur + i) & IPO_MIDI_RING_MASK];
        if (__atomic_load_n(&slot->seq, __ATOMIC_ACQUIRE) != expected_seq) {
            break;
        }
        out_events[got++] = *slot;
    }
    *in_out_cursor = cur + got;
    return (int)got;
}

int ipo_midi_write(uint8_t status, uint8_t data1, uint8_t data2) {
    if ((status & 0x80u) == 0u) return -1;
    ipo_midi_shm_t *shm = midi_get_shm();
    if (!shm) return -1;

    uint32_t idx = __atomic_fetch_add(&shm->tx_head, 1u, __ATOMIC_ACQ_REL);
    ipo_midi_tx_slot_t *slot = &shm->tx_ring[idx & IPO_MIDI_TX_MASK];
    slot->status   = status;
    slot->data1    = data1 & 0x7Fu;
    slot->data2    = data2 & 0x7Fu;
    slot->reserved = 0u;
    __atomic_store_n(&slot->seq, idx + 1u, __ATOMIC_RELEASE);
    return 0;
}

int ipo_midi_inject(uint8_t status, uint8_t data1, uint8_t data2, uint8_t source) {
    if ((status & 0x80u) == 0u) return -1;
    ipo_midi_shm_t *shm = midi_get_shm();
    if (!shm) return -1;

    uint8_t d1 = data1 & 0x7Fu;
    uint8_t d2 = data2 & 0x7Fu;
    uint32_t seq = __atomic_fetch_add(&shm->head_seq, 1u, __ATOMIC_ACQ_REL);
    ipo_midi_event_t *ev = &shm->ring[seq & IPO_MIDI_RING_MASK];
    ev->timestamp_ms = (uint32_t)ipo_syscall(IPO_SYSCALL_MILLIS, 0u, NULL);
    ev->status       = status;
    ev->data1        = d1;
    ev->data2        = d2;
    ev->source       = source;
    ev->reserved     = 0u;
    __atomic_store_n(&ev->seq, seq + 1u, __ATOMIC_RELEASE);

    __atomic_fetch_add(&shm->rx_events, 1u, __ATOMIC_RELAXED);
    __atomic_store_n(&shm->last_status, status, __ATOMIC_RELAXED);
    __atomic_store_n(&shm->last_data1, d1, __ATOMIC_RELAXED);
    __atomic_store_n(&shm->last_data2, d2, __ATOMIC_RELAXED);
    __atomic_store_n(&shm->last_source, source, __ATOMIC_RELAXED);

    uint8_t hi = status & 0xF0u;
    if (hi == 0x90u && d2 > 0u) {
        __atomic_store_n(&shm->note_vel[d1], d2, __ATOMIC_RELAXED);
        __atomic_fetch_or(&shm->active_notes_mask_lo, (uint16_t)(1u << (d1 % 12u)), __ATOMIC_RELAXED);
    } else if (hi == 0x80u || (hi == 0x90u && d2 == 0u)) {
        __atomic_store_n(&shm->note_vel[d1], 0u, __ATOMIC_RELAXED);
        uint16_t mask = 0u;
        for (int n = 0; n < 128; n++) {
            if (__atomic_load_n(&shm->note_vel[n], __ATOMIC_RELAXED)) {
                mask |= (uint16_t)(1u << (n % 12));
            }
        }
        __atomic_store_n(&shm->active_notes_mask_lo, mask, __ATOMIC_RELAXED);
    } else if (hi == 0xB0u && (d1 == 120u || d1 == 123u)) {
        memset((void *)shm->note_vel, 0, sizeof(shm->note_vel));
        __atomic_store_n(&shm->active_notes_mask_lo, 0u, __ATOMIC_RELAXED);
    }
    return 0;
}

int ipo_midi_clear(void) {
    ipo_midi_shm_t *shm = midi_get_shm();
    if (!shm) return -1;

    uint32_t head = __atomic_load_n(&shm->head_seq, __ATOMIC_ACQUIRE);
    __atomic_store_n(&shm->read_floor, head, __ATOMIC_RELEASE);
    __atomic_store_n(&shm->rx_events, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&shm->tx_events, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&shm->dropped_events, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&shm->active_notes_mask_lo, 0u, __ATOMIC_RELAXED);
    memset((void *)shm->note_vel, 0, sizeof(shm->note_vel));
    return 0;
}

void ipo_midi_note_name(uint8_t note, char *out_buf, size_t cap) {
    if (!out_buf || cap < 4u) {
        if (out_buf && cap > 0u) out_buf[0] = '\0';
        return;
    }
    static const char *const k_names[12] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };
    uint8_t n = note & 0x7Fu;
    int oct = ((int)n / 12) - 1;
    const char *nm = k_names[n % 12u];
    size_t p = 0u;
    while (nm[p] && p + 2u < cap) {
        out_buf[p] = nm[p];
        p++;
    }
    if (oct < 0 && p + 1u < cap) {
        out_buf[p++] = '-';
        oct = -oct;
    }
    if (oct >= 10 && p + 1u < cap) {
        out_buf[p++] = (char)('0' + (oct / 10));
    }
    if (p + 1u < cap) {
        out_buf[p++] = (char)('0' + (oct % 10));
    }
    out_buf[p] = '\0';
}

float ipo_midi_note_freq(uint8_t note) {
    /* Pure 12-TET lookup over base C0..B0 (octave multipliers avoids libm dependency in libapp) */
    static const float k_c0_b0[12] = {
        16.351598f, 17.323914f, 18.354048f, 19.445436f,
        20.601722f, 21.826764f, 23.124651f, 24.499715f,
        25.956544f, 27.500000f, 29.135235f, 30.867706f
    };
    uint8_t n = note & 0x7Fu;
    int oct = (int)(n / 12u);
    float f = k_c0_b0[n % 12u];
    while (oct-- > 0) f *= 2.0f;
    return f;
}
