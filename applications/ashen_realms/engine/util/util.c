#include "types.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

void ashen_vec_init(ashen_vec_t *v, size_t elem_size) {
    if (!v) return;
    v->data = NULL;
    v->count = 0u;
    v->cap = 0u;
    v->elem_size = elem_size ? elem_size : 1u;
}

void ashen_vec_free(ashen_vec_t *v) {
    if (!v) return;
    free(v->data);
    v->data = NULL;
    v->count = 0u;
    v->cap = 0u;
}

void ashen_vec_clear(ashen_vec_t *v) {
    if (v) v->count = 0u;
}

bool ashen_vec_reserve(ashen_vec_t *v, size_t need_cap) {
    if (!v || v->elem_size == 0u) return false;
    if (need_cap <= v->cap) return true;
    size_t new_cap = v->cap ? v->cap : 8u;
    while (new_cap < need_cap) {
        if (new_cap > ((size_t)-1) / (2u * v->elem_size)) return false;
        new_cap *= 2u;
    }
    void *nb = realloc(v->data, new_cap * v->elem_size);
    if (!nb) return false;
    v->data = nb;
    v->cap = new_cap;
    return true;
}

void *ashen_vec_emplace(ashen_vec_t *v) {
    if (!v || !ashen_vec_reserve(v, v->count + 1u)) return NULL;
    uint8_t *slot = (uint8_t *)v->data + v->count * v->elem_size;
    memset(slot, 0, v->elem_size);
    v->count++;
    return slot;
}

void *ashen_vec_push(ashen_vec_t *v, const void *elem) {
    void *slot = ashen_vec_emplace(v);
    if (!slot) return NULL;
    if (elem) memcpy(slot, elem, v->elem_size);
    return slot;
}

void ashen_vec_swap_remove(ashen_vec_t *v, size_t idx) {
    if (!v || idx >= v->count) return;
    if (idx + 1u < v->count) {
        uint8_t *dst = (uint8_t *)v->data + idx * v->elem_size;
        uint8_t *src = (uint8_t *)v->data + (v->count - 1u) * v->elem_size;
        memcpy(dst, src, v->elem_size);
    }
    v->count--;
}

size_t ashen_strlcpy(char *dst, const char *src, size_t cap) {
    if (!src) src = "";
    size_t slen = strlen(src);
    if (dst && cap > 0u) {
        size_t cpy = (slen < cap - 1u) ? slen : (cap - 1u);
        memcpy(dst, src, cpy);
        dst[cpy] = '\0';
    }
    return slen;
}

static char to_lower_ascii(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

int ashen_strcasecmp(const char *a, const char *b) {
    if (!a) a = "";
    if (!b) b = "";
    while (*a && *b) {
        int diff = (unsigned char)to_lower_ascii(*a) - (unsigned char)to_lower_ascii(*b);
        if (diff != 0) return diff;
        a++;
        b++;
    }
    return (unsigned char)to_lower_ascii(*a) - (unsigned char)to_lower_ascii(*b);
}

bool ashen_parse_u64(const char *s, uint64_t *out) {
    if (!s || !out) return false;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '\0') return false;

    uint64_t base = 10ULL;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16ULL;
        s += 2;
        if (*s == '\0') return false;
    }

    uint64_t val = 0ULL;
    bool any = false;
    while (*s) {
        uint64_t d;
        if (*s >= '0' && *s <= '9') d = (uint64_t)(*s - '0');
        else if (base == 16ULL && *s >= 'a' && *s <= 'f') d = 10ULL + (uint64_t)(*s - 'a');
        else if (base == 16ULL && *s >= 'A' && *s <= 'F') d = 10ULL + (uint64_t)(*s - 'A');
        else break;
        if (val > (UINT64_MAX - d) / base) return false;
        val = val * base + d;
        any = true;
        s++;
    }
    if (!any) return false;
    *out = val;
    return true;
}

bool ashen_parse_u32(const char *s, uint32_t *out) {
    uint64_t v = 0ULL;
    if (!ashen_parse_u64(s, &v) || v > UINT32_MAX) return false;
    *out = (uint32_t)v;
    return true;
}

bool ashen_parse_i32(const char *s, int32_t *out) {
    if (!s || !out) return false;
    while (*s == ' ' || *s == '\t') s++;
    bool neg = false;
    if (*s == '-') { neg = true; s++; }
    else if (*s == '+') { s++; }
    uint64_t v = 0ULL;
    if (!ashen_parse_u64(s, &v)) return false;
    if (neg) {
        if (v > (uint64_t)INT32_MAX + 1ULL) return false;
        *out = (v == (uint64_t)INT32_MAX + 1ULL) ? INT32_MIN : -(int32_t)v;
    } else {
        if (v > (uint64_t)INT32_MAX) return false;
        *out = (int32_t)v;
    }
    return true;
}

uint64_t ashen_hash_u64(uint64_t x) {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

void ashen_rng_seed(ashen_rng_t *rng, uint64_t seed) {
    if (!rng) return;
    uint64_t s = ashen_hash_u64(seed);
    rng->state = s ? s : 0xCAFEBABE12345678ULL;
}

uint64_t ashen_rng_next_u64(ashen_rng_t *rng) {
    if (!rng) return 0ULL;
    uint64_t x = rng->state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng->state = x ? x : 0xCAFEBABE12345678ULL;
    return x * 0x2545F4914F6CDD1DULL;
}

uint32_t ashen_rng_next_u32(ashen_rng_t *rng) {
    return (uint32_t)(ashen_rng_next_u64(rng) >> 32);
}

int32_t ashen_rng_range_i32(ashen_rng_t *rng, int32_t lo, int32_t hi) {
    if (hi <= lo) return lo;
    uint32_t span = (uint32_t)(hi - lo) + 1u;
    return lo + (int32_t)(ashen_rng_next_u32(rng) % span);
}

float ashen_rng_float01(ashen_rng_t *rng) {
    return (float)(ashen_rng_next_u32(rng) >> 8) * (1.0f / 16777216.0f);
}

uint32_t ashen_crc32_update(uint32_t crc, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    crc = ~crc;
    for (size_t i = 0u; i < len; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++) {
            uint32_t mask = (uint32_t)-(int32_t)(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

uint32_t ashen_crc32(const void *data, size_t len) {
    return ashen_crc32_update(0u, data, len);
}

int32_t ashen_isqrt32(uint32_t x) {
    uint32_t res = 0u;
    uint32_t bit = 1u << 30;
    while (bit > x) bit >>= 2;
    while (bit != 0u) {
        if (x >= res + bit) {
            x -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return (int32_t)res;
}

float ashen_sqrtf_approx(float x) {
    if (x <= 0.0f) return 0.0f;
    return sqrtf(x);
}

float ashen_sinf(float x) {
    return sinf(x);
}

float ashen_cosf(float x) {
    return cosf(x);
}

float ashen_atan2f(float y, float x) {
    return atan2f(y, x);
}
