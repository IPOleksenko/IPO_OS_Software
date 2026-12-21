#include <kernel/driver.h>
#include <ipo/midi.h>
#include <ipc.h>
#include <syscall.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t midi_millis(void) {
    return (uint32_t)ipo_syscall(IPO_SYSCALL_MILLIS, 0u, NULL);
}

typedef struct {
    uint8_t running_status;
    uint8_t msg[3];
    uint8_t expected;
    uint8_t pos;
} midi_parser_t;

static int             s_shm_handle = -1;
static ipo_midi_shm_t *s_shm = NULL;

static uint8_t         s_mpu_present = 0u;
static uint16_t        s_mpu_port = 0u;
static uint8_t         s_com2_present = 0u;
static uint16_t        s_com2_port = 0u;
static uint8_t         s_opl_present = 0u;
static uint16_t        s_opl_port = 0u;

static midi_parser_t   s_mpu_parser;
static midi_parser_t   s_com2_parser;
static char            s_dev_name[64];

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

static void midi_push_event(uint8_t status, uint8_t d1, uint8_t d2, uint8_t source) {
    if (!s_shm || (status & 0x80u) == 0u) return;
    d1 &= 0x7Fu;
    d2 &= 0x7Fu;

    uint32_t seq = __atomic_fetch_add(&s_shm->head_seq, 1u, __ATOMIC_ACQ_REL);
    ipo_midi_event_t *ev = &s_shm->ring[seq & IPO_MIDI_RING_MASK];
    ev->timestamp_ms = midi_millis();
    ev->status       = status;
    ev->data1        = d1;
    ev->data2        = d2;
    ev->source       = source;
    ev->reserved     = 0u;
    __atomic_store_n(&ev->seq, seq + 1u, __ATOMIC_RELEASE);

    __atomic_fetch_add(&s_shm->rx_events, 1u, __ATOMIC_RELAXED);
    __atomic_store_n(&s_shm->last_status, status, __ATOMIC_RELAXED);
    __atomic_store_n(&s_shm->last_data1, d1, __ATOMIC_RELAXED);
    __atomic_store_n(&s_shm->last_data2, d2, __ATOMIC_RELAXED);
    __atomic_store_n(&s_shm->last_source, source, __ATOMIC_RELAXED);

    uint8_t hi = status & 0xF0u;
    if (hi == 0x90u && d2 > 0u) {
        __atomic_store_n(&s_shm->note_vel[d1], d2, __ATOMIC_RELAXED);
        __atomic_fetch_or(&s_shm->active_notes_mask_lo, (uint16_t)(1u << (d1 % 12u)), __ATOMIC_RELAXED);
    } else if (hi == 0x80u || (hi == 0x90u && d2 == 0u)) {
        __atomic_store_n(&s_shm->note_vel[d1], 0u, __ATOMIC_RELAXED);
        uint16_t mask = 0u;
        for (int n = 0; n < 128; n++) {
            if (__atomic_load_n(&s_shm->note_vel[n], __ATOMIC_RELAXED)) {
                mask |= (uint16_t)(1u << (n % 12));
            }
        }
        __atomic_store_n(&s_shm->active_notes_mask_lo, mask, __ATOMIC_RELAXED);
    } else if (hi == 0xB0u && (d1 == 120u || d1 == 123u)) {
        memset((void *)s_shm->note_vel, 0, sizeof(s_shm->note_vel));
        __atomic_store_n(&s_shm->active_notes_mask_lo, 0u, __ATOMIC_RELAXED);
    }
}

static void midi_feed_byte(midi_parser_t *p, uint8_t b, uint8_t source) {
    if (b >= 0xF8u) return;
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
            midi_push_event(b, 0u, 0u, source);
            p->pos = 0u;
            p->expected = 0u;
        } else {
            p->msg[0] = b;
            p->pos = 1u;
            p->expected = (uint8_t)exp;
        }
        return;
    }

    if (p->pos == 0u) {
        if (p->running_status == 0u) return;
        p->msg[0] = p->running_status;
        p->expected = (uint8_t)midi_expected_len(p->running_status);
        p->pos = 1u;
    }
    if (p->pos < 3u) p->msg[p->pos++] = b;
    if (p->pos >= p->expected && p->expected >= 2u) {
        uint8_t d2 = (p->expected >= 3u) ? p->msg[2] : 0u;
        midi_push_event(p->msg[0], p->msg[1], d2, source);
        p->pos = 0u;
    }
}

static bool probe_mpu401_port(uint16_t base) {
    uint8_t st = ipo_port_in8((uint16_t)(base + 1u));
    if (st == 0xFFu) return false;

    for (int i = 0; i < 400; i++) {
        if ((ipo_port_in8((uint16_t)(base + 1u)) & 0x40u) == 0u) break;
    }
    ipo_port_out8((uint16_t)(base + 1u), 0xFFu);

    bool ack = false;
    for (int i = 0; i < 1500; i++) {
        uint8_t s = ipo_port_in8((uint16_t)(base + 1u));
        if ((s & 0x80u) == 0u) {
            if (ipo_port_in8(base) == 0xFEu) { ack = true; break; }
        }
    }
    if (!ack) return false;

    for (int i = 0; i < 400; i++) {
        if ((ipo_port_in8((uint16_t)(base + 1u)) & 0x40u) == 0u) break;
    }
    ipo_port_out8((uint16_t)(base + 1u), 0x3Fu);
    return true;
}

static bool probe_com2_uart(uint16_t base) {
    uint8_t lsr = ipo_port_in8((uint16_t)(base + 5u));
    if (lsr == 0xFFu) return false;
    ipo_port_out8((uint16_t)(base + 7u), 0xA5u);
    if (ipo_port_in8((uint16_t)(base + 7u)) != 0xA5u) return false;
    ipo_port_out8((uint16_t)(base + 7u), 0x5Au);
    if (ipo_port_in8((uint16_t)(base + 7u)) != 0x5Au) return false;

    ipo_port_out8((uint16_t)(base + 1u), 0x00u);
    ipo_port_out8((uint16_t)(base + 3u), 0x80u);
    ipo_port_out8((uint16_t)(base + 0u), 0x03u); /* 38400 baud */
    ipo_port_out8((uint16_t)(base + 1u), 0x00u);
    ipo_port_out8((uint16_t)(base + 3u), 0x03u); /* 8N1 */
    ipo_port_out8((uint16_t)(base + 2u), 0x07u); /* FIFO on + clear */
    return true;
}

static void opl_delay_reads(uint16_t port, int count) {
    for (int i = 0; i < count; i++) (void)ipo_port_in8(port);
}

static bool probe_opl_fm(uint16_t base) {
    if (ipo_port_in8(base) == 0xFFu) return false;
    ipo_port_out8(base, 0x04u); opl_delay_reads(base, 6);
    ipo_port_out8((uint16_t)(base + 1u), 0x60u); opl_delay_reads(base, 24);
    ipo_port_out8(base, 0x04u); opl_delay_reads(base, 6);
    ipo_port_out8((uint16_t)(base + 1u), 0x80u); opl_delay_reads(base, 24);

    if ((ipo_port_in8(base) & 0xE0u) != 0u) return false;

    ipo_port_out8(base, 0x02u); opl_delay_reads(base, 6);
    ipo_port_out8((uint16_t)(base + 1u), 0xFFu); opl_delay_reads(base, 24);
    ipo_port_out8(base, 0x04u); opl_delay_reads(base, 6);
    ipo_port_out8((uint16_t)(base + 1u), 0x21u); opl_delay_reads(base, 250);

    uint8_t st2 = ipo_port_in8(base);
    ipo_port_out8(base, 0x04u); opl_delay_reads(base, 6);
    ipo_port_out8((uint16_t)(base + 1u), 0x60u); opl_delay_reads(base, 24);
    ipo_port_out8(base, 0x04u); opl_delay_reads(base, 6);
    ipo_port_out8((uint16_t)(base + 1u), 0x80u); opl_delay_reads(base, 24);
    return (st2 & 0xE0u) == 0xC0u;
}

static void probe_midi_hardware(void) {
    s_mpu_present = 0u; s_mpu_port = 0u;
    s_com2_present = 0u; s_com2_port = 0u;
    s_opl_present = 0u; s_opl_port = 0u;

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

static void midi_write_hw_byte(uint16_t base, uint8_t b, bool is_mpu) {
    if (is_mpu) {
        for (int i = 0; i < 400; i++) {
            if ((ipo_port_in8((uint16_t)(base + 1u)) & 0x40u) == 0u) {
                ipo_port_out8(base, b);
                return;
            }
        }
    } else {
        for (int i = 0; i < 400; i++) {
            if ((ipo_port_in8((uint16_t)(base + 5u)) & 0x20u) != 0u) {
                ipo_port_out8(base, b);
                return;
            }
        }
    }
}

static void midi_send_hw(uint8_t status, uint8_t d1, uint8_t d2) {
    if ((status & 0x80u) == 0u) return;
    int len = midi_expected_len(status);
    if (s_mpu_present && s_mpu_port) {
        midi_write_hw_byte(s_mpu_port, status, true);
        if (len >= 2) midi_write_hw_byte(s_mpu_port, d1 & 0x7Fu, true);
        if (len >= 3) midi_write_hw_byte(s_mpu_port, d2 & 0x7Fu, true);
    }
    if (s_com2_present && s_com2_port) {
        midi_write_hw_byte(s_com2_port, status, false);
        if (len >= 2) midi_write_hw_byte(s_com2_port, d1 & 0x7Fu, false);
        if (len >= 3) midi_write_hw_byte(s_com2_port, d2 & 0x7Fu, false);
    }
    if (s_shm) {
        __atomic_fetch_add(&s_shm->tx_events, 1u, __ATOMIC_RELAXED);
    }
}

static void midi_drain_tx_ring(void) {
    if (!s_shm) return;
    uint32_t head = __atomic_load_n(&s_shm->tx_head, __ATOMIC_ACQUIRE);
    uint32_t tail = s_shm->tx_tail;
    if (head > tail && (head - tail) > IPO_MIDI_TX_CAP) {
        tail = head - IPO_MIDI_TX_CAP;
    }
    while (tail < head) {
        ipo_midi_tx_slot_t *slot = &s_shm->tx_ring[tail & IPO_MIDI_TX_MASK];
        if (__atomic_load_n(&slot->seq, __ATOMIC_ACQUIRE) != tail + 1u) {
            break;
        }
        midi_send_hw(slot->status, slot->data1, slot->data2);
        tail++;
    }
    s_shm->tx_tail = tail;
}

static void midi_poll_hw(void) {
    if (s_mpu_present && s_mpu_port) {
        for (int n = 0; n < 32; n++) {
            uint8_t st = ipo_port_in8((uint16_t)(s_mpu_port + 1u));
            if ((st & 0x80u) != 0u) break;
            uint8_t b = ipo_port_in8(s_mpu_port);
            midi_feed_byte(&s_mpu_parser, b, IPO_MIDI_SRC_MPU401);
        }
    }
    if (s_com2_present && s_com2_port) {
        for (int n = 0; n < 32; n++) {
            uint8_t lsr = ipo_port_in8((uint16_t)(s_com2_port + 5u));
            if (lsr == 0xFFu || (lsr & 0x01u) == 0u) break;
            uint8_t b = ipo_port_in8(s_com2_port);
            midi_feed_byte(&s_com2_parser, b, IPO_MIDI_SRC_COM2);
        }
    }
    midi_drain_tx_ring();
}

static void midi_clear_state(void) {
    if (!s_shm) return;
    uint32_t head = __atomic_load_n(&s_shm->head_seq, __ATOMIC_ACQUIRE);
    __atomic_store_n(&s_shm->read_floor, head, __ATOMIC_RELEASE);
    __atomic_store_n(&s_shm->rx_events, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&s_shm->tx_events, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&s_shm->dropped_events, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&s_shm->active_notes_mask_lo, 0u, __ATOMIC_RELAXED);
    memset((void *)s_shm->note_vel, 0, sizeof(s_shm->note_vel));
}

static void midi_on_tick(void) {
    midi_poll_hw();
}

static int midi_on_command(const char *cmd, int argc, char **argv) {
    if (!cmd || strcmp(cmd, "midi") != 0) return -1;
    midi_poll_hw();

    if (argc >= 2 && argv[1]) {
        if (strcmp(argv[1], "test") == 0) {
            static const uint8_t notes[4] = { 60u, 64u, 67u, 72u };
            for (int i = 0; i < 4; i++) {
                midi_push_event(0x90u, notes[i], 108u, IPO_MIDI_SRC_LOOPBACK);
            }
            printf("[midi] Injected live C-major chord (60, 64, 67, 72) into MIDI ring.\n");
            return 0;
        }
        if (strcmp(argv[1], "note") == 0 && argc >= 3) {
            uint8_t note = (uint8_t)atoi(argv[2]) & 0x7Fu;
            uint8_t vel = (argc >= 4) ? ((uint8_t)atoi(argv[3]) & 0x7Fu) : 110u;
            midi_push_event((vel > 0u) ? 0x90u : 0x80u, note, vel, IPO_MIDI_SRC_LOOPBACK);
            printf("[midi] Note %u vel %u queued.\n", (unsigned)note, (unsigned)vel);
            return 0;
        }
        if (strcmp(argv[1], "send") == 0 && argc >= 3) {
            uint8_t note = (uint8_t)atoi(argv[2]) & 0x7Fu;
            uint8_t vel = (argc >= 4) ? ((uint8_t)atoi(argv[3]) & 0x7Fu) : 110u;
            midi_send_hw((vel > 0u) ? 0x90u : 0x80u, note, vel);
            printf("[midi] Sent note %u vel %u to output ports.\n", (unsigned)note, (unsigned)vel);
            return 0;
        }
        if (strcmp(argv[1], "clear") == 0) {
            midi_clear_state();
            printf("[midi] Event ring cleared.\n");
            return 0;
        }
    }

    uint32_t rx = s_shm ? __atomic_load_n(&s_shm->rx_events, __ATOMIC_RELAXED) : 0u;
    uint32_t tx = s_shm ? __atomic_load_n(&s_shm->tx_events, __ATOMIC_RELAXED) : 0u;
    uint8_t lst = s_shm ? __atomic_load_n(&s_shm->last_status, __ATOMIC_RELAXED) : 0u;
    uint8_t ld1 = s_shm ? __atomic_load_n(&s_shm->last_data1, __ATOMIC_RELAXED) : 0u;
    uint8_t ld2 = s_shm ? __atomic_load_n(&s_shm->last_data2, __ATOMIC_RELAXED) : 0u;
    uint8_t lsr = s_shm ? __atomic_load_n(&s_shm->last_source, __ATOMIC_RELAXED) : 0u;

    printf("=== MIDI & Hardware Instrument Driver (/drivers/midi) ===\n");
    printf("  Hub:     %s (SHM '%s')\n", s_dev_name, IPO_MIDI_SHM_NAME);
    printf("  Ports:   MPU-401=%s (0x%x) | COM2=%s (0x%x) | OPL=%s (0x%x)\n",
           s_mpu_present ? "YES" : "NO", (unsigned)s_mpu_port,
           s_com2_present ? "YES" : "NO", (unsigned)s_com2_port,
           s_opl_present ? "YES" : "NO", (unsigned)s_opl_port);
    printf("  Stats:   RX=%u events | TX=%u events | Last=0x%02x %u %u (src=%u)\n",
           (unsigned)rx, (unsigned)tx,
           (unsigned)lst, (unsigned)ld1, (unsigned)ld2, (unsigned)lsr);
    return 0;
}

static int midi_cleanup(void) {
    if (s_shm) {
        midi_drain_tx_ring();
        __atomic_store_n(&s_shm->active, 0u, __ATOMIC_RELEASE);
    }
    if (s_shm_handle >= 0) {
        (void)ipo_shm_detach(s_shm_handle);
        (void)ipo_shm_destroy(s_shm_handle);
        s_shm_handle = -1;
    }
    s_shm = NULL;
    printf("[midi] Stopped driver and released SHM '%s'.\n", IPO_MIDI_SHM_NAME);
    return 0;
}

static driver_t s_midi_drv = {
    .name        = "midi",
    .description = "MIDI & Hardware Instrument Hub (MPU-401/COM2/OPL/UDP via SHM)",
    .flags       = DRIVER_FLAG_USER | DRIVER_FLAG_ACTIVE | DRIVER_FLAG_CONTINUOUS_TICK,
    .cleanup     = midi_cleanup,
    .on_tick     = midi_on_tick,
    .on_command  = midi_on_command,
};

int main(int argc, char **argv) {
    (void)argc; (void)argv;

    probe_midi_hardware();

    int handle = ipo_shm_create(IPO_MIDI_SHM_NAME, (uint32_t)sizeof(ipo_midi_shm_t),
                                IPO_SHM_RIGHT_READ | IPO_SHM_RIGHT_WRITE);
    if (handle < 0) {
        printf("[midi] Failed to create SHM '%s' (rc=%d; already running?).\n",
               IPO_MIDI_SHM_NAME, handle);
        return 1;
    }
    void *addr = NULL;
    uint32_t sz = 0u;
    if (ipo_shm_attach(handle, &addr, &sz) < 0 || !addr || sz < sizeof(ipo_midi_shm_t)) {
        (void)ipo_shm_destroy(handle);
        printf("[midi] Failed to attach SHM '%s'.\n", IPO_MIDI_SHM_NAME);
        return 1;
    }

    s_shm_handle = handle;
    s_shm = (ipo_midi_shm_t *)addr;
    memset(s_shm, 0, sizeof(*s_shm));
    s_shm->abi_version    = IPO_MIDI_ABI_VERSION;
    s_shm->mpu401_present = s_mpu_present;
    s_shm->com2_present   = s_com2_present;
    s_shm->opl_present    = s_opl_present;
    s_shm->mpu401_port    = s_mpu_port;
    s_shm->com2_port      = s_com2_port;
    s_shm->opl_port       = s_opl_port;
    midi_strlcpy(s_shm->device_name, s_dev_name, sizeof(s_shm->device_name));
    __atomic_store_n(&s_shm->magic, IPO_MIDI_SHM_MAGIC, __ATOMIC_RELEASE);
    __atomic_store_n(&s_shm->active, 1u, __ATOMIC_RELEASE);

    int rc = ipo_driver_register(&s_midi_drv);
    if (rc != 0) {
        (void)midi_cleanup();
        printf("[midi] Failed to register driver (rc=%d).\n", rc);
        return 1;
    }

    printf("[midi] Running as driver process (%s, SHM '%s', mpu=%d@0x%x, com2=%d@0x%x, opl=%d@0x%x).\n",
           s_dev_name, IPO_MIDI_SHM_NAME,
           (int)s_mpu_present, (unsigned)s_mpu_port,
           (int)s_com2_present, (unsigned)s_com2_port,
           (int)s_opl_present, (unsigned)s_opl_port);
    return 0;
}
