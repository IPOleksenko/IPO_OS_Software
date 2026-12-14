#include <ipo/midi.h>
#include <syscall.h>
#include <string.h>

static int midi_sys(uint32_t num, uint32_t argc, uint32_t *argv) {
    return (int)ipo_syscall(num, argc, argv);
}

int ipo_midi_get_info(ipo_midi_info_t *out_info) {
    if (!out_info) return -1;
    memset(out_info, 0, sizeof(*out_info));
    out_info->struct_size = (uint32_t)sizeof(*out_info);
    uint32_t args[1] = { (uint32_t)(uintptr_t)out_info };
    return midi_sys(IPO_SYSCALL_MIDI_GET_INFO, 1u, args);
}

int ipo_midi_read(ipo_midi_event_t *out_events, uint32_t max_count, uint32_t *in_out_cursor) {
    if (!out_events || max_count == 0u || !in_out_cursor) return 0;
    uint32_t args[3] = {
        (uint32_t)(uintptr_t)out_events,
        max_count,
        (uint32_t)(uintptr_t)in_out_cursor
    };
    return midi_sys(IPO_SYSCALL_MIDI_READ, 3u, args);
}

int ipo_midi_write(uint8_t status, uint8_t data1, uint8_t data2) {
    uint32_t args[3] = { (uint32_t)status, (uint32_t)data1, (uint32_t)data2 };
    return midi_sys(IPO_SYSCALL_MIDI_WRITE, 3u, args);
}

int ipo_midi_inject(uint8_t status, uint8_t data1, uint8_t data2, uint8_t source) {
    uint32_t args[4] = { (uint32_t)status, (uint32_t)data1, (uint32_t)data2, (uint32_t)source };
    return midi_sys(IPO_SYSCALL_MIDI_INJECT, 4u, args);
}

int ipo_midi_clear(void) {
    return midi_sys(IPO_SYSCALL_MIDI_CLEAR, 0u, (uint32_t *)0);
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
