#include "net_proto.h"
#include <string.h>

static uint16_t calc_hdr_payload_crc16(const uint8_t *hdr18, const void *payload, size_t plen) {
    uint32_t c = ashen_crc32_update(0u, hdr18, 18u);
    if (payload && plen > 0u) c = ashen_crc32_update(c, payload, plen);
    return (uint16_t)((c >> 16) ^ (c & 0xFFFFu));
}

void proto_wr_init(proto_wr_t *w, uint8_t *buf, size_t cap) {
    w->buf = buf;
    w->cap = cap;
    w->pos = 0u;
    w->overflow = false;
}

void proto_wr_u8(proto_wr_t *w, uint8_t v) {
    if (w->pos + 1u > w->cap) { w->overflow = true; return; }
    w->buf[w->pos++] = v;
}

void proto_wr_u16(proto_wr_t *w, uint16_t v) {
    if (w->pos + 2u > w->cap) { w->overflow = true; return; }
    ashen_wr_u16(w->buf + w->pos, v);
    w->pos += 2u;
}

void proto_wr_i16(proto_wr_t *w, int16_t v) {
    proto_wr_u16(w, (uint16_t)v);
}

void proto_wr_u32(proto_wr_t *w, uint32_t v) {
    if (w->pos + 4u > w->cap) { w->overflow = true; return; }
    ashen_wr_u32(w->buf + w->pos, v);
    w->pos += 4u;
}

void proto_wr_i32(proto_wr_t *w, int32_t v) {
    proto_wr_u32(w, (uint32_t)v);
}

void proto_wr_u64(proto_wr_t *w, uint64_t v) {
    if (w->pos + 8u > w->cap) { w->overflow = true; return; }
    ashen_wr_u64(w->buf + w->pos, v);
    w->pos += 8u;
}

void proto_wr_f32(proto_wr_t *w, float v) {
    if (w->pos + 4u > w->cap) { w->overflow = true; return; }
    ashen_wr_f32(w->buf + w->pos, v);
    w->pos += 4u;
}

void proto_wr_bytes(proto_wr_t *w, const void *data, size_t len) {
    if (len == 0u) return;
    if (w->pos + len > w->cap) { w->overflow = true; return; }
    memcpy(w->buf + w->pos, data, len);
    w->pos += len;
}

void proto_wr_str(proto_wr_t *w, const char *s, size_t max_len) {
    if (!s) s = "";
    size_t len = strlen(s);
    if (len > max_len) len = max_len;
    if (len > 255u) len = 255u;
    proto_wr_u8(w, (uint8_t)len);
    proto_wr_bytes(w, s, len);
}

void proto_rd_init(proto_rd_t *r, const uint8_t *buf, size_t len) {
    r->buf = buf;
    r->len = len;
    r->pos = 0u;
    r->underflow = false;
}

uint8_t proto_rd_u8(proto_rd_t *r) {
    if (r->pos + 1u > r->len) { r->underflow = true; return 0u; }
    return r->buf[r->pos++];
}

uint16_t proto_rd_u16(proto_rd_t *r) {
    if (r->pos + 2u > r->len) { r->underflow = true; return 0u; }
    uint16_t v = ashen_rd_u16(r->buf + r->pos);
    r->pos += 2u;
    return v;
}

int16_t proto_rd_i16(proto_rd_t *r) {
    return (int16_t)proto_rd_u16(r);
}

uint32_t proto_rd_u32(proto_rd_t *r) {
    if (r->pos + 4u > r->len) { r->underflow = true; return 0u; }
    uint32_t v = ashen_rd_u32(r->buf + r->pos);
    r->pos += 4u;
    return v;
}

int32_t proto_rd_i32(proto_rd_t *r) {
    return (int32_t)proto_rd_u32(r);
}

uint64_t proto_rd_u64(proto_rd_t *r) {
    if (r->pos + 8u > r->len) { r->underflow = true; return 0ULL; }
    uint64_t v = ashen_rd_u64(r->buf + r->pos);
    r->pos += 8u;
    return v;
}

float proto_rd_f32(proto_rd_t *r) {
    if (r->pos + 4u > r->len) { r->underflow = true; return 0.0f; }
    float v = ashen_rd_f32(r->buf + r->pos);
    r->pos += 4u;
    return v;
}

void proto_rd_bytes(proto_rd_t *r, void *out, size_t len) {
    if (len == 0u) return;
    if (r->pos + len > r->len) {
        r->underflow = true;
        if (out) memset(out, 0, len);
        return;
    }
    if (out) memcpy(out, r->buf + r->pos, len);
    r->pos += len;
}

void proto_rd_str(proto_rd_t *r, char *out, size_t cap) {
    uint8_t len = proto_rd_u8(r);
    if (r->underflow) {
        if (out && cap > 0u) out[0] = '\0';
        return;
    }
    if (r->pos + len > r->len) {
        r->underflow = true;
        if (out && cap > 0u) out[0] = '\0';
        return;
    }
    if (out && cap > 0u) {
        size_t cpy = (len < cap - 1u) ? len : (cap - 1u);
        memcpy(out, r->buf + r->pos, cpy);
        out[cpy] = '\0';
    }
    r->pos += len;
}

size_t wire_encode_packet(uint8_t *out, size_t out_cap, const wire_header_t *hdr,
                          const void *payload, size_t payload_len) {
    if (!out || !hdr || out_cap < WIRE_HDR_SIZE + payload_len) return 0u;
    if (payload_len > ASHEN_MAX_PACKET_SZ - WIRE_HDR_SIZE) return 0u;
    ashen_wr_u16(out + 0,  ASHEN_WIRE_MAGIC);
    out[2] = hdr->flags;
    out[3] = hdr->opcode;
    ashen_wr_u16(out + 4,  hdr->seq);
    ashen_wr_u16(out + 6,  hdr->ack);
    ashen_wr_u32(out + 8,  hdr->ack_bits);
    ashen_wr_u32(out + 12, hdr->session_token);
    ashen_wr_u16(out + 16, (uint16_t)payload_len);
    uint16_t crc = calc_hdr_payload_crc16(out, payload, payload_len);
    ashen_wr_u16(out + 18, crc);
    if (payload && payload_len > 0u) memcpy(out + WIRE_HDR_SIZE, payload, payload_len);
    return WIRE_HDR_SIZE + payload_len;
}

bool wire_decode_packet(const uint8_t *raw, size_t raw_len, wire_header_t *out_hdr,
                        const uint8_t **out_payload) {
    if (!raw || raw_len < WIRE_HDR_SIZE || !out_hdr) return false;
    uint16_t magic = ashen_rd_u16(raw + 0);
    if (magic != ASHEN_WIRE_MAGIC) return false;
    uint16_t plen = ashen_rd_u16(raw + 16);
    if ((size_t)WIRE_HDR_SIZE + (size_t)plen != raw_len) return false;
    uint16_t expected = calc_hdr_payload_crc16(raw, raw + WIRE_HDR_SIZE, plen);
    uint16_t got      = ashen_rd_u16(raw + 18);
    if (expected != got) return false;

    out_hdr->magic         = magic;
    out_hdr->flags         = raw[2];
    out_hdr->opcode        = raw[3];
    out_hdr->seq           = ashen_rd_u16(raw + 4);
    out_hdr->ack           = ashen_rd_u16(raw + 6);
    out_hdr->ack_bits      = ashen_rd_u32(raw + 8);
    out_hdr->session_token = ashen_rd_u32(raw + 12);
    out_hdr->payload_len   = plen;
    out_hdr->hdr_crc16     = got;
    if (out_payload) *out_payload = raw + WIRE_HDR_SIZE;
    return true;
}
