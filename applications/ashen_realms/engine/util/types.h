#ifndef ASHEN_UTIL_TYPES_H
#define ASHEN_UTIL_TYPES_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ASHEN_MIN(a, b) ((a) < (b) ? (a) : (b))
#define ASHEN_MAX(a, b) ((a) > (b) ? (a) : (b))
#define ASHEN_CLAMP(v, lo, hi) (((v) < (lo)) ? (lo) : (((v) > (hi)) ? (hi) : (v)))
#define ASHEN_ARRAY_LEN(arr) (sizeof(arr) / sizeof((arr)[0]))

/* Dynamic growable array without fixed entity caps */
typedef struct {
    void  *data;
    size_t count;
    size_t cap;
    size_t elem_size;
} ashen_vec_t;

void   ashen_vec_init(ashen_vec_t *v, size_t elem_size);
void   ashen_vec_free(ashen_vec_t *v);
void   ashen_vec_clear(ashen_vec_t *v);
bool   ashen_vec_reserve(ashen_vec_t *v, size_t need_cap);
void  *ashen_vec_push(ashen_vec_t *v, const void *elem);
void  *ashen_vec_emplace(ashen_vec_t *v);
void   ashen_vec_swap_remove(ashen_vec_t *v, size_t idx);

/* Safe string utilities */
size_t ashen_strlcpy(char *dst, const char *src, size_t cap);
int    ashen_strcasecmp(const char *a, const char *b);
bool   ashen_parse_u32(const char *s, uint32_t *out);
bool   ashen_parse_u64(const char *s, uint64_t *out);
bool   ashen_parse_i32(const char *s, int32_t *out);

/* Fast deterministic PRNG (SplitMix64 + xorshift64*) */
typedef struct {
    uint64_t state;
} ashen_rng_t;

void     ashen_rng_seed(ashen_rng_t *rng, uint64_t seed);
uint64_t ashen_rng_next_u64(ashen_rng_t *rng);
uint32_t ashen_rng_next_u32(ashen_rng_t *rng);
int32_t  ashen_rng_range_i32(ashen_rng_t *rng, int32_t lo, int32_t hi);
float    ashen_rng_float01(ashen_rng_t *rng);
uint64_t ashen_hash_u64(uint64_t x);

/* CRC-32 (IEEE 802.3) */
uint32_t ashen_crc32(const void *data, size_t len);
uint32_t ashen_crc32_update(uint32_t crc, const void *data, size_t len);

/* Fixed-point trig / integer sqrt / dist helpers (deterministic across hosts) */
int32_t  ashen_isqrt32(uint32_t x);
float    ashen_sqrtf_approx(float x);
float    ashen_sinf(float x);
float    ashen_cosf(float x);
float    ashen_atan2f(float y, float x);

/* Explicit endian-safe buffer read/write helpers */
static inline void ashen_wr_u16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}
static inline void ashen_wr_u32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}
static inline void ashen_wr_u64(uint8_t *p, uint64_t v) {
    ashen_wr_u32(p, (uint32_t)(v & 0xFFFFFFFFu));
    ashen_wr_u32(p + 4, (uint32_t)(v >> 32));
}
static inline void ashen_wr_f32(uint8_t *p, float f) {
    union { float f; uint32_t u; } conv;
    conv.f = f;
    ashen_wr_u32(p, conv.u);
}

static inline uint16_t ashen_rd_u16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}
static inline uint32_t ashen_rd_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint64_t ashen_rd_u64(const uint8_t *p) {
    return (uint64_t)ashen_rd_u32(p) | ((uint64_t)ashen_rd_u32(p + 4) << 32);
}
static inline float ashen_rd_f32(const uint8_t *p) {
    union { float f; uint32_t u; } conv;
    conv.u = ashen_rd_u32(p);
    return conv.f;
}

#ifdef __cplusplus
}
#endif

#endif /* ASHEN_UTIL_TYPES_H */
