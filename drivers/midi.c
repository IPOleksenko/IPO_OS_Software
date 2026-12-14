#include "kmd_api.h"
#include "../include/kernel/ext.h"
#include "../include/ipo/midi.h"

extern uint32_t ipo_ext_register(const ipo_ext_desc_t *desc, uint32_t owner_pid);
extern int  ipo_ext_unregister(uint32_t ext_id, uint32_t caller_pid);
extern void ipo_register_syscall(uint32_t num, void *handler);
extern void ipo_unregister_syscall(uint32_t num);
extern bool ipo_syscall_user_buf_ok(const void *ptr, size_t length);
extern int  printf(const char *fmt, ...);
extern int  atoi(const char *s);

#define MIDI_RING_CAP 512u
#define MIDI_RING_MASK (MIDI_RING_CAP - 1u)

typedef struct {
    uint8_t running_status;
    uint8_t msg[3];
    uint8_t expected;
    uint8_t pos;
} midi_parser_t;

static volatile int     s_lock = 0;
static uint32_t         s_ext_id = 0u;

static uint8_t          s_mpu_present = 0u;
static uint16_t         s_mpu_port = 0u;
static uint8_t          s_com2_present = 0u;
static uint16_t         s_com2_port = 0u;
static uint8_t          s_opl_present = 0u;
static uint16_t         s_opl_port = 0u;

static midi_parser_t    s_mpu_parser;
static midi_parser_t    s_com2_parser;

static ipo_midi_event_t s_ring[MIDI_RING_CAP];
static uint32_t         s_head_seq = 0u;
static uint32_t         s_rx_events = 0u;
static uint32_t         s_tx_events = 0u;
static uint32_t         s_dropped_events = 0u;
static uint8_t          s_last_status = 0u;
static uint8_t          s_last_d1 = 0u;
static uint8_t          s_last_d2 = 0u;
static uint8_t          s_last_src = 0u;
static uint16_t         s_active_mask_lo = 0u;
static uint8_t          s_note_vel[128];
static char             s_dev_name[64] = "IPO_OS MIDI Hub (Virtual/UDP/KBD)";

static inline void midi_lock(void) {
    while (__atomic_test_and_set(&s_lock, __ATOMIC_ACQUIRE)) {
        __asm__ volatile("pause");
    }
}

static inline void midi_unlock(void) {
    __atomic_clear(&s_lock, __ATOMIC_RELEASE);
}

static void midi_strlcpy(char *dst, const char *src, size_t cap) {
    if (!dst || cap == 0u) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t i = 0u;
    while (i + 1u < cap && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static int midi_expected_len(uint8_t status) {
    uint8_t hi = status & 0xF0u;
    if (hi == 0xC0u || hi == 0xD0u) return 2;
    if (hi >= 0x80u && hi <= 0xE0u) return 3;
    if (status == 0xF1u || status == 0xF3u) return 2;
    if (status == 0xF2u) return 3;
    return 1;
}

static void midi_push_locked(uint8_t status, uint8_t d1, uint8_t d2, uint8_t source) {
    if ((status & 0x80u) == 0u) return;
    d1 &= 0x7Fu;
    d2 &= 0x7Fu;

    uint32_t seq = s_head_seq++;
    ipo_midi_event_t *ev = &s_ring[seq & MIDI_RING_MASK];
    ev->timestamp_ms = timer_millis();
    ev->status = status;
    ev->data1 = d1;
    ev->data2 = d2;
    ev->source = source;
    ev->seq = seq + 1u;
    ev->reserved = 0u;

    s_rx_events++;
    s_last_status = status;
    s_last_d1 = d1;
    s_last_d2 = d2;
    s_last_src = source;

    uint8_t hi = status & 0xF0u;
    if (hi == 0x90u && d2 > 0u) {
        s_note_vel[d1] = d2;
        if (d1 < 16u) s_active_mask_lo |= (uint16_t)(1u << d1);
        else s_active_mask_lo |= (uint16_t)(1u << (d1 % 12u));
    } else if (hi == 0x80u || (hi == 0x90u && d2 == 0u)) {
        s_note_vel[d1] = 0u;
        uint16_t mask = 0u;
        for (int n = 0; n < 128; n++) {
            if (s_note_vel[n]) mask |= (uint16_t)(1u << (n % 12));
        }
        s_active_mask_lo = mask;
    } else if (hi == 0xB0u && (d1 == 120u || d1 == 123u)) {
        memset(s_note_vel, 0, sizeof(s_note_vel));
        s_active_mask_lo = 0u;
    }
}

static void midi_feed_byte_locked(midi_parser_t *p, uint8_t b, uint8_t source) {
    if (b >= 0xF8u) return; /* Real-time clock/active sensing ignored for clean note stream */
    if (b & 0x80u) {
        if (b == 0xF0u || b == 0xF7u) {
            p->running_status = 0u;
            p->expected = 0u;
            p->pos = 0u;
            return;
        }
        if (b < 0xF0u) p->running_status = b;
        int exp = midi_expected_len(b);
        if (exp <= 1) {
            midi_push_locked(b, 0u, 0u, source);
            p->pos = 0u;
            p->expected = 0u;
        } else {
            p->msg[0] = b;
            p->pos = 1u;
            p->expected = (uint8_t)exp;
        }
        return;
    }

    /* Data byte (bit 7 clear) */
    if (p->pos == 0u) {
        if (p->running_status == 0u) return;
        p->msg[0] = p->running_status;
        p->expected = (uint8_t)midi_expected_len(p->running_status);
        p->pos = 1u;
    }
    if (p->pos < 3u) p->msg[p->pos++] = b;
    if (p->pos >= p->expected && p->expected >= 2u) {
        uint8_t d2 = (p->expected >= 3u) ? p->msg[2] : 0u;
        midi_push_locked(p->msg[0], p->msg[1], d2, source);
        p->pos = 0u;
    }
}

static bool probe_mpu401_port(uint16_t base) {
    uint8_t st = inb((uint16_t)(base + 1u));
    if (st == 0xFFu) return false;

    for (int i = 0; i < 400; i++) {
        if ((inb((uint16_t)(base + 1u)) & 0x40u) == 0u) break;
    }
    outb((uint16_t)(base + 1u), 0xFFu); /* Reset MPU-401 */

    bool ack = false;
    for (int i = 0; i < 1500; i++) {
        uint8_t s = inb((uint16_t)(base + 1u));
        if ((s & 0x80u) == 0u) {
            if (inb(base) == 0xFEu) { ack = true; break; }
        }
    }
    if (!ack) return false;

    for (int i = 0; i < 400; i++) {
        if ((inb((uint16_t)(base + 1u)) & 0x40u) == 0u) break;
    }
    outb((uint16_t)(base + 1u), 0x3Fu); /* Enter intelligent/UART MIDI mode */
    return true;
}

static bool probe_com2_uart(uint16_t base) {
    uint8_t lsr = inb((uint16_t)(base + 5u));
    if (lsr == 0xFFu) return false;
    outb((uint16_t)(base + 7u), 0xA5u);
    if (inb((uint16_t)(base + 7u)) != 0xA5u) return false;
    outb((uint16_t)(base + 7u), 0x5Au);
    if (inb((uint16_t)(base + 7u)) != 0x5Au) return false;

    /* Configure COM2 at 38400 baud 8N1, FIFO enabled, polling mode */
    outb((uint16_t)(base + 1u), 0x00u);
    outb((uint16_t)(base + 3u), 0x80u);
    outb((uint16_t)(base + 0u), 0x03u); /* 115200 / 3 = 38400 */
    outb((uint16_t)(base + 1u), 0x00u);
    outb((uint16_t)(base + 3u), 0x03u); /* 8N1 */
    outb((uint16_t)(base + 2u), 0x07u); /* FIFO on + clear */
    return true;
}

static void opl_delay_reads(uint16_t port, int count) {
    for (int i = 0; i < count; i++) (void)inb(port);
}

static bool probe_opl_fm(uint16_t base) {
    if (inb(base) == 0xFFu) return false;
    outb(base, 0x04u); opl_delay_reads(base, 6);
    outb((uint16_t)(base + 1u), 0x60u); opl_delay_reads(base, 24);
    outb(base, 0x04u); opl_delay_reads(base, 6);
    outb((uint16_t)(base + 1u), 0x80u); opl_delay_reads(base, 24);

    uint8_t st1 = inb(base);
    if ((st1 & 0xE0u) != 0u) return false;

    outb(base, 0x02u); opl_delay_reads(base, 6);
    outb((uint16_t)(base + 1u), 0xFFu); opl_delay_reads(base, 24);
    outb(base, 0x04u); opl_delay_reads(base, 6);
    outb((uint16_t)(base + 1u), 0x21u); opl_delay_reads(base, 250);

    uint8_t st2 = inb(base);
    outb(base, 0x04u); opl_delay_reads(base, 6);
    outb((uint16_t)(base + 1u), 0x60u); opl_delay_reads(base, 24);
    outb(base, 0x04u); opl_delay_reads(base, 6);
    outb((uint16_t)(base + 1u), 0x80u); opl_delay_reads(base, 24);
    return (st2 & 0xE0u) == 0xC0u;
}

static void probe_midi_hardware(void) {
    if (probe_mpu401_port(0x330u)) {
        s_mpu_present = 1u;
        s_mpu_port = 0x330u;
    } else if (probe_mpu401_port(0x300u)) {
        s_mpu_present = 1u;
        s_mpu_port = 0x300u;
    }
    if (probe_com2_uart(0x2F8u)) {
        s_com2_present = 1u;
        s_com2_port = 0x2F8u;
    }
    if (probe_opl_fm(0x388u)) {
        s_opl_present = 1u;
        s_opl_port = 0x388u;
    }

    if (s_mpu_present && s_com2_present) {
        midi_strlcpy(s_dev_name, "MPU-401 + COM2 Serial + OPL3/UDP MIDI", sizeof(s_dev_name));
    } else if (s_mpu_present) {
        midi_strlcpy(s_dev_name, "MPU-401 UART + UDP/KBD MIDI", sizeof(s_dev_name));
    } else if (s_com2_present) {
        midi_strlcpy(s_dev_name, "Serial COM2 + UDP/KBD MIDI", sizeof(s_dev_name));
    } else if (s_opl_present) {
        midi_strlcpy(s_dev_name, "SB16 OPL3 + UDP/KBD Virtual MIDI", sizeof(s_dev_name));
    } else {
        midi_strlcpy(s_dev_name, "IPO_OS UDP:5004 & Virtual MIDI Hub", sizeof(s_dev_name));
    }
}

static void midi_poll_hw(void) {
    if (!s_mpu_present && !s_com2_present) return;
    midi_lock();
    if (s_mpu_present && s_mpu_port) {
        for (int n = 0; n < 32; n++) {
            uint8_t st = inb((uint16_t)(s_mpu_port + 1u));
            if ((st & 0x80u) != 0u) break;
            uint8_t b = inb(s_mpu_port);
            midi_feed_byte_locked(&s_mpu_parser, b, IPO_MIDI_SRC_MPU401);
        }
    }
    if (s_com2_present && s_com2_port) {
        for (int n = 0; n < 32; n++) {
            uint8_t lsr = inb((uint16_t)(s_com2_port + 5u));
            if (lsr == 0xFFu || (lsr & 0x01u) == 0u) break;
            uint8_t b = inb(s_com2_port);
            midi_feed_byte_locked(&s_com2_parser, b, IPO_MIDI_SRC_COM2);
        }
    }
    midi_unlock();
}

static int midi_write_hw_byte(uint16_t base, uint8_t b, bool is_mpu) {
    if (is_mpu) {
        for (int i = 0; i < 400; i++) {
            if ((inb((uint16_t)(base + 1u)) & 0x40u) == 0u) {
                outb(base, b);
                return 0;
            }
        }
        return -1;
    } else {
        for (int i = 0; i < 400; i++) {
            if ((inb((uint16_t)(base + 5u)) & 0x20u) != 0u) {
                outb(base, b);
                return 0;
            }
        }
        return -1;
    }
}

static int midi_write_out(uint8_t status, uint8_t d1, uint8_t d2) {
    if ((status & 0x80u) == 0u) return -1;
    int len = midi_expected_len(status);
    midi_lock();
    if (s_mpu_present && s_mpu_port) {
        (void)midi_write_hw_byte(s_mpu_port, status, true);
        if (len >= 2) (void)midi_write_hw_byte(s_mpu_port, d1 & 0x7Fu, true);
        if (len >= 3) (void)midi_write_hw_byte(s_mpu_port, d2 & 0x7Fu, true);
    }
    if (s_com2_present && s_com2_port) {
        (void)midi_write_hw_byte(s_com2_port, status, false);
        if (len >= 2) (void)midi_write_hw_byte(s_com2_port, d1 & 0x7Fu, false);
        if (len >= 3) (void)midi_write_hw_byte(s_com2_port, d2 & 0x7Fu, false);
    }
    s_tx_events++;
    midi_unlock();
    return 0;
}

static void fill_midi_info(ipo_midi_info_t *out) {
    if (!out) return;
    midi_poll_hw();
    midi_lock();
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(*out);
    out->abi_version = IPO_MIDI_ABI_VERSION;
    out->mpu401_present = s_mpu_present;
    out->com2_present = s_com2_present;
    out->opl_present = s_opl_present;
    out->mpu401_port = s_mpu_port;
    out->com2_port = s_com2_port;
    out->opl_port = s_opl_port;
    out->active_notes_mask_lo = s_active_mask_lo;
    out->rx_events = s_rx_events;
    out->tx_events = s_tx_events;
    out->pending_events = (s_head_seq > MIDI_RING_CAP) ? MIDI_RING_CAP : s_head_seq;
    out->dropped_events = s_dropped_events;
    out->last_status = s_last_status;
    out->last_data1 = s_last_d1;
    out->last_data2 = s_last_d2;
    out->last_source = s_last_src;
    midi_strlcpy(out->device_name, s_dev_name, sizeof(out->device_name));
    midi_unlock();
}

static int midi_read_internal(ipo_midi_event_t *dst, uint32_t max_cnt, uint32_t *in_out_cur) {
    if (!dst || max_cnt == 0u || !in_out_cur) return 0;
    midi_poll_hw();
    midi_lock();
    uint32_t cur = *in_out_cur;
    uint32_t oldest = (s_head_seq > MIDI_RING_CAP) ? (s_head_seq - MIDI_RING_CAP) : 0u;
    if (cur < oldest) {
        s_dropped_events += (oldest - cur);
        cur = oldest;
    }
    if (cur > s_head_seq) cur = s_head_seq;

    uint32_t avail = s_head_seq - cur;
    if (avail > max_cnt) avail = max_cnt;
    for (uint32_t i = 0u; i < avail; i++) {
        dst[i] = s_ring[(cur + i) & MIDI_RING_MASK];
    }
    *in_out_cur = cur + avail;
    midi_unlock();
    return (int)avail;
}

/* ============================================================================
 * Syscall Entry Points (0x2240 .. 0x2244)
 * ============================================================================ */

static uint32_t kmd_sys_midi_get_info(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 1u || !argv || !argv[0]) return (uint32_t)-1;
    ipo_midi_info_t *uinfo = (ipo_midi_info_t *)(uintptr_t)argv[0];
    if (!ipo_syscall_user_buf_ok(uinfo, sizeof(*uinfo))) return (uint32_t)-1;
    ipo_midi_info_t tmp;
    fill_midi_info(&tmp);
    memcpy(uinfo, &tmp, sizeof(tmp));
    return 0u;
}

static uint32_t kmd_sys_midi_read(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 3u || !argv || !argv[0] || !argv[2]) return (uint32_t)-1;
    ipo_midi_event_t *uev = (ipo_midi_event_t *)(uintptr_t)argv[0];
    uint32_t max_cnt = argv[1];
    uint32_t *ucur = (uint32_t *)(uintptr_t)argv[2];
    if (max_cnt == 0u || max_cnt > MIDI_RING_CAP) return 0u;
    if (!ipo_syscall_user_buf_ok(uev, (size_t)max_cnt * sizeof(ipo_midi_event_t)) ||
        !ipo_syscall_user_buf_ok(ucur, sizeof(uint32_t))) {
        return (uint32_t)-1;
    }
    uint32_t cur = *ucur;
    ipo_midi_event_t kbuf[64];
    uint32_t req = (max_cnt > 64u) ? 64u : max_cnt;
    int got = midi_read_internal(kbuf, req, &cur);
    if (got > 0) memcpy(uev, kbuf, (size_t)got * sizeof(ipo_midi_event_t));
    *ucur = cur;
    return (uint32_t)got;
}

static uint32_t kmd_sys_midi_write(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 3u || !argv) return (uint32_t)-1;
    return (uint32_t)midi_write_out((uint8_t)argv[0], (uint8_t)argv[1], (uint8_t)argv[2]);
}

static uint32_t kmd_sys_midi_inject(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 4u || !argv) return (uint32_t)-1;
    midi_lock();
    midi_push_locked((uint8_t)argv[0], (uint8_t)argv[1], (uint8_t)argv[2], (uint8_t)argv[3]);
    midi_unlock();
    return 0u;
}

static uint32_t kmd_sys_midi_clear(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num; (void)argc; (void)argv;
    midi_lock();
    s_rx_events = 0u;
    s_tx_events = 0u;
    s_dropped_events = 0u;
    s_head_seq = 0u;
    s_active_mask_lo = 0u;
    memset(s_note_vel, 0, sizeof(s_note_vel));
    midi_unlock();
    return 0u;
}

static int midi_ext_invoke(uint32_t op, uintptr_t a0, uintptr_t a1, uintptr_t a2, uintptr_t a3, void *priv) {
    (void)priv;
    switch (op) {
    case IPO_MIDI_OP_PING:
        return (int)IPO_MIDI_ABI_VERSION;
    case IPO_MIDI_OP_GET_INFO:
        if (!a0) return -1;
        fill_midi_info((ipo_midi_info_t *)a0);
        return 0;
    case IPO_MIDI_OP_READ:
        return midi_read_internal((ipo_midi_event_t *)a0, (uint32_t)a1, (uint32_t *)a2);
    case IPO_MIDI_OP_WRITE:
        return midi_write_out((uint8_t)a0, (uint8_t)a1, (uint8_t)a2);
    case IPO_MIDI_OP_INJECT:
        midi_lock();
        midi_push_locked((uint8_t)a0, (uint8_t)a1, (uint8_t)a2, (uint8_t)a3);
        midi_unlock();
        return 0;
    case IPO_MIDI_OP_CLEAR:
        (void)kmd_sys_midi_clear(0u, 0u, NULL);
        return 0;
    default:
        return -1;
    }
}

static void midi_on_tick(void) {
    midi_poll_hw();
}

static int midi_on_command(const char *cmd, int argc, char **argv) {
    if (!cmd || strcmp(cmd, "midi") != 0) return -1;
    if (argc >= 2 && argv[1]) {
        if (strcmp(argv[1], "test") == 0) {
            static const uint8_t notes[4] = { 60u, 64u, 67u, 72u }; /* C4 E4 G4 C5 */
            midi_lock();
            for (int i = 0; i < 4; i++) {
                midi_push_locked(0x90u, notes[i], 108u, IPO_MIDI_SRC_LOOPBACK);
            }
            midi_unlock();
            printf("[midi] Injected live C-major chord (60, 64, 67, 72) into MIDI ring.\n");
            return 0;
        }
        if (strcmp(argv[1], "note") == 0 && argc >= 3) {
            uint8_t note = (uint8_t)atoi(argv[2]) & 0x7Fu;
            uint8_t vel = (argc >= 4) ? ((uint8_t)atoi(argv[3]) & 0x7Fu) : 110u;
            midi_lock();
            midi_push_locked((vel > 0u) ? 0x90u : 0x80u, note, vel, IPO_MIDI_SRC_LOOPBACK);
            midi_unlock();
            printf("[midi] Note %u vel %u queued.\n", (unsigned)note, (unsigned)vel);
            return 0;
        }
        if (strcmp(argv[1], "clear") == 0) {
            (void)kmd_sys_midi_clear(0u, 0u, NULL);
            printf("[midi] Event ring cleared.\n");
            return 0;
        }
    }
    ipo_midi_info_t info;
    fill_midi_info(&info);
    printf("=== MIDI & Hardware Instrument Driver (midi.kmd) ===\n");
    printf("  Hub:     %s\n", info.device_name);
    printf("  Ports:   MPU-401=%s (0x%x) | COM2=%s (0x%x) | OPL=%s (0x%x)\n",
           info.mpu401_present ? "YES" : "NO", (unsigned)info.mpu401_port,
           info.com2_present ? "YES" : "NO", (unsigned)info.com2_port,
           info.opl_present ? "YES" : "NO", (unsigned)info.opl_port);
    printf("  Stats:   RX=%u events | TX=%u events | Last=0x%02x %u %u (src=%u)\n",
           (unsigned)info.rx_events, (unsigned)info.tx_events,
           (unsigned)info.last_status, (unsigned)info.last_data1,
           (unsigned)info.last_data2, (unsigned)info.last_source);
    return 0;
}

static driver_t s_midi_drv = {
    .name        = "midi",
    .description = "IPO_OS MIDI & Hardware Instrument Input Driver",
    .flags       = DRIVER_FLAG_KERNEL | DRIVER_FLAG_ACTIVE | DRIVER_FLAG_CONTINUOUS_TICK,
    .on_tick     = midi_on_tick,
    .on_command  = midi_on_command
};

int kmd_main_init(void) {
    probe_midi_hardware();

    ipo_register_syscall(IPO_SYSCALL_MIDI_GET_INFO, kmd_sys_midi_get_info);
    ipo_register_syscall(IPO_SYSCALL_MIDI_READ,     kmd_sys_midi_read);
    ipo_register_syscall(IPO_SYSCALL_MIDI_WRITE,    kmd_sys_midi_write);
    ipo_register_syscall(IPO_SYSCALL_MIDI_INJECT,   kmd_sys_midi_inject);
    ipo_register_syscall(IPO_SYSCALL_MIDI_CLEAR,    kmd_sys_midi_clear);

    ipo_ext_desc_t edesc;
    memset(&edesc, 0, sizeof(edesc));
    edesc.name        = "input.midi";
    edesc.category    = "input";
    edesc.description = "Hardware MPU-401, Serial COM2, OPL3 & Live Instrument MIDI Hub";
    edesc.flags       = IPO_EXT_FLAG_KERNEL | IPO_EXT_FLAG_ACTIVE | IPO_EXT_FLAG_UPDATABLE;
    edesc.invoke      = midi_ext_invoke;
    s_ext_id = ipo_ext_register(&edesc, 0u);

    driver_register(&s_midi_drv);
    serial_printf("[midi] Loaded (%s, mpu=%d@0x%x, com2=%d@0x%x, opl=%d@0x%x).\n",
                  s_dev_name,
                  (int)s_mpu_present, (unsigned)s_mpu_port,
                  (int)s_com2_present, (unsigned)s_com2_port,
                  (int)s_opl_present, (unsigned)s_opl_port);
    return 0;
}

int kmd_main_cleanup(void) {
    ipo_unregister_syscall(IPO_SYSCALL_MIDI_CLEAR);
    ipo_unregister_syscall(IPO_SYSCALL_MIDI_INJECT);
    ipo_unregister_syscall(IPO_SYSCALL_MIDI_WRITE);
    ipo_unregister_syscall(IPO_SYSCALL_MIDI_READ);
    ipo_unregister_syscall(IPO_SYSCALL_MIDI_GET_INFO);
    if (s_ext_id != 0u) {
        ipo_ext_unregister(s_ext_id, 0u);
        s_ext_id = 0u;
    }
    driver_unregister_force("midi");
    serial_printf("[midi] Unloaded.\n");
    return 0;
}
