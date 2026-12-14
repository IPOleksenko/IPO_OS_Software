#ifndef IPO_MIDI_H
#define IPO_MIDI_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define IPO_MIDI_ABI_VERSION 0x00010000u

#ifndef IPO_SYSCALL_MIDI_GET_INFO
#define IPO_SYSCALL_MIDI_GET_INFO    0x2240u
#define IPO_SYSCALL_MIDI_READ        0x2241u
#define IPO_SYSCALL_MIDI_WRITE       0x2242u
#define IPO_SYSCALL_MIDI_INJECT      0x2243u
#define IPO_SYSCALL_MIDI_CLEAR       0x2244u
#endif

enum {
    IPO_MIDI_SRC_NONE        = 0,
    IPO_MIDI_SRC_MPU401      = 1, /* Hardware MPU-401 MIDI UART (0x330/0x300) */
    IPO_MIDI_SRC_COM2        = 2, /* Serial COM2 RS-232 MIDI Interface (0x2F8) */
    IPO_MIDI_SRC_UDP         = 3, /* Network UDP-MIDI Stream (Port 5004) */
    IPO_MIDI_SRC_KBD         = 4, /* Interactive Piano / Keyboard / Gamepad */
    IPO_MIDI_SRC_AUDIO_PITCH = 5, /* Acoustic / Line-In Pitch-to-MIDI Extractor */
    IPO_MIDI_SRC_LOOPBACK    = 6  /* Internal / CLI Test Sequence */
};

enum {
    IPO_MIDI_OP_PING     = 0,
    IPO_MIDI_OP_GET_INFO = 1,
    IPO_MIDI_OP_READ     = 2,
    IPO_MIDI_OP_WRITE    = 3,
    IPO_MIDI_OP_INJECT   = 4,
    IPO_MIDI_OP_CLEAR    = 5
};

typedef struct {
    uint32_t timestamp_ms;
    uint8_t  status;
    uint8_t  data1;
    uint8_t  data2;
    uint8_t  source;
    uint32_t seq;
    uint32_t reserved;
} ipo_midi_event_t;

typedef struct {
    uint32_t struct_size;
    uint32_t abi_version;
    uint8_t  mpu401_present;
    uint8_t  com2_present;
    uint8_t  opl_present;
    uint8_t  reserved;
    uint16_t mpu401_port;
    uint16_t com2_port;
    uint16_t opl_port;
    uint16_t active_notes_mask_lo;
    uint32_t rx_events;
    uint32_t tx_events;
    uint32_t pending_events;
    uint32_t dropped_events;
    uint8_t  last_status;
    uint8_t  last_data1;
    uint8_t  last_data2;
    uint8_t  last_source;
    char     device_name[64];
} ipo_midi_info_t;

int   ipo_midi_get_info(ipo_midi_info_t *out_info);
int   ipo_midi_read(ipo_midi_event_t *out_events, uint32_t max_count, uint32_t *in_out_cursor);
int   ipo_midi_write(uint8_t status, uint8_t data1, uint8_t data2);
int   ipo_midi_inject(uint8_t status, uint8_t data1, uint8_t data2, uint8_t source);
int   ipo_midi_clear(void);
void  ipo_midi_note_name(uint8_t note, char *out_buf, size_t cap);
float ipo_midi_note_freq(uint8_t note);

#ifdef __cplusplus
}
#endif

#endif /* IPO_MIDI_H */
