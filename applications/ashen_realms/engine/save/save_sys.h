#ifndef ASHEN_SAVE_SYS_H
#define ASHEN_SAVE_SYS_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ASHEN_SAVE_MAGIC   0x56415341u /* "ASAV" */
#define ASHEN_SAVE_VERSION 1u
#define ASHEN_SAVE_MAX_PAYLOAD (4u * 1024u * 1024u)

typedef struct {
    uint32_t magic;
    uint16_t format_version;
    uint16_t kind;          /* 1=character, 2=world */
    uint64_t generation;
    uint32_t timestamp_sec;
    uint32_t payload_len;
    uint32_t payload_crc32;
    uint32_t header_crc32;  /* CRC32 of bytes [0 .. offsetof(header_crc32)] */
} ashen_save_header_t;

typedef struct {
    bool     loaded;
    uint16_t format_version;
    uint16_t kind;
    uint64_t generation;
    uint32_t timestamp_sec;
    int      slot_used;     /* 0=A, 1=B, 2=BAK */
    bool     recovered_from_fallback;
} ashen_save_meta_t;

/*
 * Dual-slot crash-safe A/B save writer (no rename() needed on IPO_FS):
 * Writes to <prefix>.a.sav / <prefix>.b.sav alternating by generation,
 * keeping the valid prior slot untouched until write completes, then updates
 * <prefix>.bak.sav as an extra disaster-recovery copy.
 */
bool save_sys_write_ab(const char *prefix_no_ext, uint16_t kind, uint32_t timestamp_sec,
                       const void *payload, size_t payload_len, uint64_t *out_gen);

/* Reads newest CRC-validated slot across A, B, and BAK */
bool save_sys_read_ab(const char *prefix_no_ext, uint8_t **out_payload,
                      size_t *out_len, ashen_save_meta_t *out_meta);

/* Verifies raw save blob in memory */
bool save_sys_validate_blob(const uint8_t *blob, size_t len, ashen_save_header_t *out_hdr);

#ifdef __cplusplus
}
#endif

#endif /* ASHEN_SAVE_SYS_H */
