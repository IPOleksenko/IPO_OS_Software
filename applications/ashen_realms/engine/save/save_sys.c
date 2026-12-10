#include "save_sys.h"
#include "../pal/pal.h"
#include "../util/types.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SAVE_HDR_SIZE 32u

static void encode_header(uint8_t out[SAVE_HDR_SIZE], const ashen_save_header_t *h) {
    ashen_wr_u32(out + 0,  h->magic);
    ashen_wr_u16(out + 4,  h->format_version);
    ashen_wr_u16(out + 6,  h->kind);
    ashen_wr_u64(out + 8,  h->generation);
    ashen_wr_u32(out + 16, h->timestamp_sec);
    ashen_wr_u32(out + 20, h->payload_len);
    ashen_wr_u32(out + 24, h->payload_crc32);
    uint32_t hcrc = ashen_crc32(out, 28u);
    ashen_wr_u32(out + 28, hcrc);
}

static bool decode_header(const uint8_t in[SAVE_HDR_SIZE], ashen_save_header_t *h) {
    h->magic          = ashen_rd_u32(in + 0);
    h->format_version = ashen_rd_u16(in + 4);
    h->kind           = ashen_rd_u16(in + 6);
    h->generation     = ashen_rd_u64(in + 8);
    h->timestamp_sec  = ashen_rd_u32(in + 16);
    h->payload_len    = ashen_rd_u32(in + 20);
    h->payload_crc32  = ashen_rd_u32(in + 24);
    h->header_crc32   = ashen_rd_u32(in + 28);
    if (h->magic != ASHEN_SAVE_MAGIC) return false;
    if (h->format_version == 0u || h->format_version > ASHEN_SAVE_VERSION) return false;
    if (h->payload_len > ASHEN_SAVE_MAX_PAYLOAD) return false;
    uint32_t expect = ashen_crc32(in, 28u);
    return expect == h->header_crc32;
}

bool save_sys_validate_blob(const uint8_t *blob, size_t len, ashen_save_header_t *out_hdr) {
    if (!blob || len < SAVE_HDR_SIZE) return false;
    ashen_save_header_t hdr;
    if (!decode_header(blob, &hdr)) return false;
    if (len != SAVE_HDR_SIZE + (size_t)hdr.payload_len) return false;
    uint32_t pcrc = ashen_crc32(blob + SAVE_HDR_SIZE, hdr.payload_len);
    if (pcrc != hdr.payload_crc32) return false;
    if (out_hdr) *out_hdr = hdr;
    return true;
}

static void make_slot_paths(const char *prefix, char *a, char *b, char *bak, size_t cap) {
    snprintf(a, cap, "%s.a.sav", prefix);
    snprintf(b, cap, "%s.b.sav", prefix);
    snprintf(bak, cap, "%s.bak.sav", prefix);
}

static void ensure_parent_dir(const char *path) {
    char tmp[512];
    ashen_strlcpy(tmp, path, sizeof(tmp));
    char *slash = strrchr(tmp, '/');
    if (slash && slash > tmp) {
        *slash = '\0';
        pal_fs_mkdir_p(tmp);
    }
}

bool save_sys_read_ab(const char *prefix_no_ext, uint8_t **out_payload,
                      size_t *out_len, ashen_save_meta_t *out_meta) {
    if (!prefix_no_ext || !out_payload || !out_len) return false;
    *out_payload = NULL;
    *out_len = 0u;
    if (out_meta) memset(out_meta, 0, sizeof(*out_meta));

    char paths[3][512];
    make_slot_paths(prefix_no_ext, paths[0], paths[1], paths[2], 512u);

    uint64_t best_gen = 0ULL;
    int best_idx = -1;
    ashen_save_header_t best_hdr;
    uint8_t *best_blob = NULL;
    bool had_corrupt = false;

    memset(&best_hdr, 0, sizeof(best_hdr));
    for (int i = 0; i < 3; i++) {
        uint8_t *blob = NULL;
        size_t blen = 0u;
        if (!pal_fs_read_all(paths[i], &blob, &blen)) continue;
        ashen_save_header_t hdr;
        if (save_sys_validate_blob(blob, blen, &hdr)) {
            if (best_idx < 0 || hdr.generation > best_gen) {
                free(best_blob);
                best_blob = blob;
                best_gen = hdr.generation;
                best_idx = i;
                best_hdr = hdr;
                continue;
            }
        } else {
            had_corrupt = true;
        }
        free(blob);
    }

    if (best_idx < 0 || !best_blob) return false;

    size_t plen = (size_t)best_hdr.payload_len;
    uint8_t *pay = (uint8_t *)malloc(plen ? plen : 1u);
    if (!pay) {
        free(best_blob);
        return false;
    }
    if (plen > 0u) memcpy(pay, best_blob + SAVE_HDR_SIZE, plen);
    free(best_blob);

    *out_payload = pay;
    *out_len = plen;
    if (out_meta) {
        out_meta->loaded = true;
        out_meta->format_version = best_hdr.format_version;
        out_meta->kind = best_hdr.kind;
        out_meta->generation = best_hdr.generation;
        out_meta->timestamp_sec = best_hdr.timestamp_sec;
        out_meta->slot_used = best_idx;
        out_meta->recovered_from_fallback = had_corrupt || (best_idx == 2);
    }
    return true;
}

bool save_sys_write_ab(const char *prefix_no_ext, uint16_t kind, uint32_t timestamp_sec,
                       const void *payload, size_t payload_len, uint64_t *out_gen) {
    if (!prefix_no_ext || (!payload && payload_len > 0u)) return false;
    if (payload_len > ASHEN_SAVE_MAX_PAYLOAD) return false;

    char path_a[512], path_b[512], path_bak[512];
    make_slot_paths(prefix_no_ext, path_a, path_b, path_bak, sizeof(path_a));
    ensure_parent_dir(path_a);

    /* Inspect existing A/B generation numbers so we overwrite the OLDER/INVALID slot */
    bool a_ok = false, b_ok = false;
    ashen_save_header_t ah, bh;
    memset(&ah, 0, sizeof(ah));
    memset(&bh, 0, sizeof(bh));

    uint8_t *tmp = NULL;
    size_t tlen = 0u;
    if (pal_fs_read_all(path_a, &tmp, &tlen)) {
        a_ok = save_sys_validate_blob(tmp, tlen, &ah);
        free(tmp); tmp = NULL;
    }
    if (pal_fs_read_all(path_b, &tmp, &tlen)) {
        b_ok = save_sys_validate_blob(tmp, tlen, &bh);
        free(tmp); tmp = NULL;
    }

    uint64_t max_gen = 0ULL;
    if (a_ok && ah.generation > max_gen) max_gen = ah.generation;
    if (b_ok && bh.generation > max_gen) max_gen = bh.generation;
    uint64_t next_gen = max_gen + 1ULL;

    const char *target;
    if (!a_ok) {
        target = path_a;
    } else if (!b_ok) {
        target = path_b;
    } else {
        target = (ah.generation <= bh.generation) ? path_a : path_b;
    }

    size_t total = SAVE_HDR_SIZE + payload_len;
    uint8_t *blob = (uint8_t *)malloc(total);
    if (!blob) return false;

    ashen_save_header_t nh;
    nh.magic = ASHEN_SAVE_MAGIC;
    nh.format_version = ASHEN_SAVE_VERSION;
    nh.kind = kind;
    nh.generation = next_gen;
    nh.timestamp_sec = timestamp_sec;
    nh.payload_len = (uint32_t)payload_len;
    nh.payload_crc32 = ashen_crc32(payload, payload_len);
    nh.header_crc32 = 0u;
    encode_header(blob, &nh);
    if (payload_len > 0u) memcpy(blob + SAVE_HDR_SIZE, payload, payload_len);

    bool ok = pal_fs_write_all(target, blob, total);
    if (ok) {
        /* Read-back verify target before refreshing backup */
        uint8_t *ver = NULL;
        size_t vlen = 0u;
        ashen_save_header_t vh;
        if (!pal_fs_read_all(target, &ver, &vlen) ||
            !save_sys_validate_blob(ver, vlen, &vh) ||
            vh.generation != next_gen) {
            ok = false;
        }
        free(ver);
    }
    if (ok) {
        /* Keep secondary .bak synchronized after verified write */
        pal_fs_write_all(path_bak, blob, total);
        if (out_gen) *out_gen = next_gen;
    }

    free(blob);
    return ok;
}
