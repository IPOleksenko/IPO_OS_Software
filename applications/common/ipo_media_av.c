#include "ipo_media.h"
#include "ipo_app_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <fcntl.h>
#include <unistd.h>
#include <syscall.h>

#include <glib.h>
#include "mp4.h"
#include "audio/aac.h"

/* ============================================================================
 * Endian & Stream I/O Helpers (64-bit offsets via ipo_seek)
 * ============================================================================ */

static inline uint16_t rd_le16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}
static inline uint32_t rd_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint16_t rd_be16(const uint8_t *p) {
    return ((uint16_t)p[0] << 8) | (uint16_t)p[1];
}
static inline uint32_t rd_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
static inline void wr_le16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
}
static inline void wr_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static bool read_exact_at(int fd, int64_t off, void *dst, size_t n) {
    if (off >= 0 && ipo_seek(fd, off, SEEK_SET) < 0) return false;
    uint8_t *p = (uint8_t *)dst;
    size_t got = 0;
    while (got < n) {
        int r = read(fd, p + got, n - got);
        if (r <= 0) return false;
        got += (size_t)r;
    }
    return true;
}

static int read_up_to(int fd, void *dst, size_t n) {
    uint8_t *p = (uint8_t *)dst;
    size_t got = 0;
    while (got < n) {
        int r = read(fd, p + got, n - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    return (int)got;
}

static int16_t ulaw_to_s16(uint8_t u) {
    u = ~u;
    int t = ((u & 0x0Fu) << 3) + 0x84;
    t <<= ((unsigned)(u & 0x70u) >> 4);
    return (u & 0x80u) ? (int16_t)(0x84 - t) : (int16_t)(t - 0x84);
}

static int16_t alaw_to_s16(uint8_t a) {
    a ^= 0x55u;
    int t = (a & 0x0Fu) << 4;
    int seg = (a & 0x70u) >> 4;
    if (seg == 0) t += 8;
    else if (seg == 1) t += 0x108;
    else { t += 0x108; t <<= (seg - 1); }
    return (a & 0x80u) ? (int16_t)t : (int16_t)(-t);
}

static const int s_ima_index_tbl[16] = { -1,-1,-1,-1,2,4,6,8, -1,-1,-1,-1,2,4,6,8 };
static const int s_ima_step_tbl[89] = {
    7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,
    50,55,60,66,73,80,88,97,107,118,130,143,157,173,190,209,230,253,279,307,
    337,371,408,449,494,544,598,658,724,796,876,963,1060,1166,1282,1411,1552,1707,1878,2066,
    2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,
    15289,16818,18500,20350,22385,24623,27086,29794,32767
};

static int decode_ima_block(const uint8_t *blk, int blk_align, int ch, int16_t *out) {
    if (blk_align < 4 * ch) return 0;
    int pred[2] = {0, 0}, idx[2] = {0, 0};
    int pos = 0, out_n = 0;
    for (int c = 0; c < ch; c++) {
        pred[c] = (int16_t)rd_le16(blk + pos);
        idx[c] = blk[pos + 2]; if (idx[c] > 88) idx[c] = 88;
        pos += 4;
        out[out_n++] = (int16_t)pred[c];
    }
    if (ch == 1) {
        while (pos < blk_align) {
            uint8_t b = blk[pos++];
            for (int nib = 0; nib < 2; nib++) {
                int code = (nib == 0) ? (b & 0x0Fu) : ((b >> 4) & 0x0Fu);
                int step = s_ima_step_tbl[idx[0]];
                int diff = step >> 3;
                if (code & 4) diff += step;
                if (code & 2) diff += step >> 1;
                if (code & 1) diff += step >> 2;
                if (code & 8) pred[0] -= diff; else pred[0] += diff;
                if (pred[0] > 32767) pred[0] = 32767;
                if (pred[0] < -32768) pred[0] = -32768;
                idx[0] += s_ima_index_tbl[code];
                if (idx[0] < 0) idx[0] = 0;
                if (idx[0] > 88) idx[0] = 88;
                out[out_n++] = (int16_t)pred[0];
            }
        }
        return out_n;
    }
    /* Stereo 4-byte interleaved chunks per channel */
    while (pos + 8 <= blk_align) {
        int base_out = out_n;
        for (int c = 0; c < 2; c++) {
            for (int bi = 0; bi < 4; bi++) {
                uint8_t b = blk[pos++];
                for (int nib = 0; nib < 2; nib++) {
                    int code = (nib == 0) ? (b & 0x0Fu) : ((b >> 4) & 0x0Fu);
                    int step = s_ima_step_tbl[idx[c]];
                    int diff = step >> 3;
                    if (code & 4) diff += step;
                    if (code & 2) diff += step >> 1;
                    if (code & 1) diff += step >> 2;
                    if (code & 8) pred[c] -= diff; else pred[c] += diff;
                    if (pred[c] > 32767) pred[c] = 32767;
                    if (pred[c] < -32768) pred[c] = -32768;
                    idx[c] += s_ima_index_tbl[code];
                    if (idx[c] < 0) idx[c] = 0;
                    if (idx[c] > 88) idx[c] = 88;
                    int sidx = bi * 2 + nib;
                    out[base_out + sidx * 2 + c] = (int16_t)pred[c];
                }
            }
        }
        out_n += 16;
    }
    return out_n / 2;
}

/* ============================================================================
 * 1. Arbitrary-Length Streaming Audio Reader (WAV / AIFF / AU / MP4+AAC / RAW)
 * ============================================================================ */

enum {
    AUD_KIND_PCM_WAV = 1,
    AUD_KIND_IMA_WAV = 2,
    AUD_KIND_AIFF    = 3,
    AUD_KIND_AU      = 4,
    AUD_KIND_MP4_AAC = 5,
    AUD_KIND_ADTS_AAC= 6,
    AUD_KIND_RAW     = 7
};

struct ipo_aud_stream {
    int            fd;
    int            kind;
    int            fmt_tag; /* WAV tag */
    int            src_channels;
    int            out_channels;
    int            sample_rate;
    int            bits;
    int            block_align;
    bool           big_endian;
    bool           is_float;
    bool           is_ulaw;
    bool           is_alaw;
    int64_t        data_off;
    int64_t        data_size;
    int64_t        cur_off;
    uint64_t       total_frames;
    uint64_t       pos_frames;
    uint8_t       *io_buf;
    size_t         io_cap;
    int16_t       *dec_ring;
    int            dec_len;
    int            dec_pos;
    ns_mp4_demuxer *mp4;
    ns_aac_decoder *aac;
    uint32_t       aac_track_id;
    uint64_t       mp4_feed_off;
    uint64_t       mp4_total_sz;
};

static void mp4_drain_ready(ns_mp4_demuxer *mp4) {
    ns_mp4_sample tmp;
    while (mp4 && ns_mp4_demuxer_pop_sample(mp4, &tmp)) ns_mp4_sample_free(&tmp);
}

static bool mp4_next_sample(int fd, ns_mp4_demuxer *mp4, uint64_t fsz,
                            uint64_t *feed_off, uint8_t *io_buf, size_t io_cap,
                            ns_mp4_sample *out_samp) {
    if (!mp4 || !io_buf || io_cap == 0u || !out_samp) return false;
    while (!ns_mp4_demuxer_pop_sample(mp4, out_samp)) {
        if (*feed_off >= fsz || *feed_off == NS_MP4_INDEX_END) return false;
        size_t n = (size_t)((fsz - *feed_off > io_cap) ? io_cap : (fsz - *feed_off));
        if (n == 0u || !read_exact_at(fd, (int64_t)*feed_off, io_buf, n)) return false;
        if (ns_mp4_demuxer_has_sample_index(mp4)) {
            guint64 next_off = ns_mp4_demuxer_index_extract(mp4, *feed_off, io_buf, n);
            if (next_off == *feed_off) return false;
            *feed_off = next_off;
        } else {
            *feed_off += n;
            if (!ns_mp4_demuxer_append(mp4, io_buf, n)) return false;
        }
    }
    return true;
}

static int adts_frame_size(const uint8_t *h, int avail) {
    if (avail < 7 || h[0] != 0xFFu || (h[1] & 0xF0u) != 0xF0u) return -1;
    int flen = ((h[3] & 0x03u) << 11) | (h[4] << 3) | ((h[5] >> 5) & 0x07u);
    return (flen >= 7 && flen <= avail) ? flen : -1;
}

ipo_aud_stream_t *ipo_aud_open(const char *path, ipo_aud_info_t *out_info) {
    if (!path) return NULL;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    int64_t fsz = ipo_seek(fd, 0, SEEK_END);
    (void)ipo_seek(fd, 0, SEEK_SET);
    if (fsz <= 12) { close(fd); return NULL; }

    uint8_t hdr[64];
    int hgot = read_up_to(fd, hdr, sizeof(hdr));
    if (hgot < 12) { close(fd); return NULL; }

    ipo_aud_stream_t *st = (ipo_aud_stream_t *)calloc(1, sizeof(ipo_aud_stream_t));
    if (!st) { close(fd); return NULL; }
    st->fd = fd;
    st->io_cap = 65536u;
    st->io_buf = (uint8_t *)malloc(st->io_cap);
    st->dec_ring = (int16_t *)malloc(16384u * sizeof(int16_t));

    if (memcmp(hdr, "RIFF", 4) == 0 && memcmp(hdr + 8, "WAVE", 4) == 0) {
        int64_t pos = 12;
        bool got_fmt = false, got_data = false;
        while (pos + 8 <= fsz) {
            uint8_t ch[8];
            if (!read_exact_at(fd, pos, ch, 8)) break;
            uint32_t csz = rd_le32(ch + 4);
            if (memcmp(ch, "fmt ", 4) == 0 && csz >= 16) {
                uint8_t fb[64];
                size_t rn = csz > sizeof(fb) ? sizeof(fb) : csz;
                if (!read_exact_at(fd, pos + 8, fb, rn)) break;
                st->fmt_tag = rd_le16(fb);
                st->src_channels = rd_le16(fb + 2);
                st->sample_rate = (int)rd_le32(fb + 4);
                st->block_align = rd_le16(fb + 12);
                st->bits = rd_le16(fb + 14);
                if (st->fmt_tag == 0xFFFE && rn >= 40) st->fmt_tag = rd_le16(fb + 24);
                st->is_float = (st->fmt_tag == 3);
                st->is_alaw = (st->fmt_tag == 6);
                st->is_ulaw = (st->fmt_tag == 7);
                st->kind = (st->fmt_tag == 17) ? AUD_KIND_IMA_WAV : AUD_KIND_PCM_WAV;
                got_fmt = true;
            } else if (memcmp(ch, "data", 4) == 0) {
                st->data_off = pos + 8;
                st->data_size = (int64_t)csz;
                if (st->data_off + st->data_size > fsz) st->data_size = fsz - st->data_off;
                got_data = true;
                break;
            }
            pos += 8 + (int64_t)csz + (csz & 1u);
        }
        if (!got_fmt || !got_data || st->sample_rate <= 0 || st->src_channels <= 0) {
            ipo_aud_close(st); return NULL;
        }
        st->out_channels = (st->src_channels >= 2) ? 2 : 1;
        st->cur_off = st->data_off;
        if (st->kind == AUD_KIND_IMA_WAV && st->block_align > 0) {
            int spb = ((st->block_align - 4 * st->src_channels) * 2) / st->src_channels + 1;
            st->total_frames = (uint64_t)(st->data_size / st->block_align) * (uint64_t)spb;
        } else {
            int bpf = st->src_channels * (st->bits / 8);
            st->total_frames = (bpf > 0) ? (uint64_t)(st->data_size / bpf) : 0ULL;
        }
    } else if (memcmp(hdr, "FORM", 4) == 0 && (memcmp(hdr + 8, "AIFF", 4) == 0 || memcmp(hdr + 8, "AIFC", 4) == 0)) {
        st->kind = AUD_KIND_AIFF;
        st->big_endian = true;
        int64_t pos = 12;
        bool got_comm = false, got_ssnd = false;
        while (pos + 8 <= fsz) {
            uint8_t ch[8];
            if (!read_exact_at(fd, pos, ch, 8)) break;
            uint32_t csz = rd_be32(ch + 4);
            if (memcmp(ch, "COMM", 4) == 0 && csz >= 18) {
                uint8_t cb[24];
                if (!read_exact_at(fd, pos + 8, cb, 18)) break;
                st->src_channels = rd_be16(cb);
                st->total_frames = rd_be32(cb + 2);
                st->bits = rd_be16(cb + 6);
                /* 80-bit IEEE 754 extended sample rate decode */
                uint16_t exp = ((cb[8] & 0x7Fu) << 8) | cb[9];
                uint32_t mant = rd_be32(cb + 10);
                int sh = (int)exp - 16383 - 31;
                st->sample_rate = (sh >= 0) ? (int)(mant << sh) : (int)(mant >> (-sh));
                got_comm = true;
            } else if (memcmp(ch, "SSND", 4) == 0 && csz >= 8) {
                uint8_t sb[8];
                if (!read_exact_at(fd, pos + 8, sb, 8)) break;
                st->data_off = pos + 16 + (int64_t)rd_be32(sb);
                st->data_size = (int64_t)csz - 8;
                got_ssnd = true;
                break;
            }
            pos += 8 + (int64_t)csz + (csz & 1u);
        }
        if (!got_comm || !got_ssnd || st->sample_rate <= 0) { ipo_aud_close(st); return NULL; }
        st->out_channels = (st->src_channels >= 2) ? 2 : 1;
        st->cur_off = st->data_off;
    } else if (memcmp(hdr, ".snd", 4) == 0) {
        st->kind = AUD_KIND_AU;
        st->big_endian = true;
        uint32_t doff = rd_be32(hdr + 4);
        uint32_t dsz = rd_be32(hdr + 8);
        uint32_t enc = rd_be32(hdr + 12);
        st->sample_rate = (int)rd_be32(hdr + 16);
        st->src_channels = (int)rd_be32(hdr + 20);
        st->out_channels = (st->src_channels >= 2) ? 2 : 1;
        st->is_ulaw = (enc == 1u);
        st->bits = (enc == 1u || enc == 2u || enc == 27u) ? 8 : (enc == 3u) ? 16 : (enc == 4u) ? 24 : 32;
        st->is_float = (enc == 6u);
        st->is_alaw = (enc == 27u);
        st->data_off = (int64_t)doff;
        st->data_size = (dsz == 0xFFFFFFFFu) ? (fsz - st->data_off) : (int64_t)dsz;
        st->cur_off = st->data_off;
        int bpf = st->src_channels * (st->bits / 8);
        st->total_frames = (bpf > 0) ? (uint64_t)(st->data_size / bpf) : 0ULL;
    } else if (hgot >= 8 && memcmp(hdr + 4, "ftyp", 4) == 0) {
        st->kind = AUD_KIND_MP4_AAC;
        st->mp4 = ns_mp4_demuxer_new();
        st->mp4_total_sz = (uint64_t)fsz;
        /* Stream metadata header blocks until init moov tracks discovered */
        uint64_t off = 0;
        while (off < (uint64_t)fsz && st->mp4) {
            if (!read_exact_at(fd, (int64_t)off, st->io_buf, (size_t)((fsz - (int64_t)off > 65536) ? 65536 : (fsz - (int64_t)off)))) break;
            size_t chunk = (size_t)((fsz - (int64_t)off > 65536) ? 65536 : (fsz - (int64_t)off));
            if (!ns_mp4_demuxer_append(st->mp4, st->io_buf, chunk)) break;
            off += chunk;
            if (ns_mp4_demuxer_has_init(st->mp4)) { st->mp4_feed_off = off; break; }
            if (off > 4u * 1024u * 1024u) break;
        }
        if (st->mp4 && ns_mp4_demuxer_has_init(st->mp4)) {
            guint ntr = ns_mp4_demuxer_n_tracks(st->mp4);
            for (guint i = 0; i < ntr; i++) {
                const ns_mp4_track *tr = ns_mp4_demuxer_track(st->mp4, i);
                if (tr && strcmp(tr->handler, "soun") == 0 && strcmp(tr->codec, "mp4a") == 0 && tr->codec_config) {
                    gsize clen = 0;
                    const guint8 *cdat = (const guint8 *)g_bytes_get_data(tr->codec_config, &clen);
                    st->aac = ns_aac_decoder_new(cdat, clen);
                    if (st->aac) {
                        st->aac_track_id = tr->id;
                        st->sample_rate = ns_aac_decoder_sample_rate(st->aac);
                        st->src_channels = ns_aac_decoder_channels(st->aac);
                        st->out_channels = (st->src_channels >= 2) ? 2 : 1;
                        st->bits = 16;
                        if (ns_mp4_demuxer_has_sample_index(st->mp4)) {
                            double dur = ns_mp4_demuxer_index_duration(st->mp4);
                            st->total_frames = (uint64_t)(dur * (double)st->sample_rate);
                            mp4_drain_ready(st->mp4);
                            st->mp4_feed_off = ns_mp4_demuxer_index_seek(st->mp4, 0.0);
                        }
                        break;
                    }
                }
            }
        }
        if (!st->aac) { ipo_aud_close(st); return NULL; }
    } else if (hdr[0] == 0xFFu && (hdr[1] & 0xF6u) == 0xF0u) {
        static const int adts_rates[13] = {96000,88200,64000,48000,44100,32000,24000,22050,16000,12000,11025,8000,7350};
        int sr_i = (hdr[2] >> 2) & 0x0Fu;
        int ch_cfg = ((hdr[2] & 0x01u) << 2) | ((hdr[3] >> 6) & 0x03u);
        uint8_t asc[2] = {
            (uint8_t)((2u << 3) | ((unsigned)sr_i >> 1)),
            (uint8_t)((((unsigned)sr_i & 1u) << 7) | (((unsigned)(ch_cfg ? ch_cfg : 2)) << 3))
        };
        st->kind = AUD_KIND_ADTS_AAC;
        st->aac = ns_aac_decoder_new(asc, 2);
        st->sample_rate = (sr_i < 13) ? adts_rates[sr_i] : 44100;
        st->src_channels = (ch_cfg >= 2) ? 2 : 1;
        st->out_channels = st->src_channels;
        st->bits = 16;
        st->data_off = 0; st->data_size = fsz; st->cur_off = 0;
        if (!st->aac) { ipo_aud_close(st); return NULL; }
    } else {
        /* Raw PCM fallback for .pcm / .raw */
        const char *dot = strrchr(path, '.');
        if (!dot || (strcasecmp(dot, ".pcm") != 0 && strcasecmp(dot, ".raw") != 0)) {
            ipo_aud_close(st);
            return NULL;
        }
        st->kind = AUD_KIND_RAW;
        st->sample_rate = 44100;
        st->src_channels = 2;
        st->out_channels = 2;
        st->bits = 16;
        st->data_off = 0; st->data_size = fsz; st->cur_off = 0;
        st->total_frames = (uint64_t)(fsz / 4);
    }

    if (out_info) {
        memset(out_info, 0, sizeof(*out_info));
        out_info->sample_rate = st->sample_rate;
        out_info->channels = st->out_channels;
        out_info->bits = st->bits;
        out_info->total_frames = st->total_frames;
        out_info->duration_ms = (st->sample_rate > 0)
                              ? (uint32_t)((st->total_frames * 1000ULL) / (uint64_t)st->sample_rate) : 0u;
        const char *cn = (st->kind == AUD_KIND_MP4_AAC) ? "MP4/AAC"
                       : (st->kind == AUD_KIND_ADTS_AAC) ? "AAC-ADTS"
                       : (st->kind == AUD_KIND_IMA_WAV) ? "WAV/IMA-ADPCM"
                       : (st->kind == AUD_KIND_AIFF) ? "AIFF"
                       : (st->kind == AUD_KIND_AU) ? "AU/SND"
                       : (st->is_float ? "WAV Float" : "WAV PCM");
        ui_strlcpy(out_info->codec, cn, sizeof(out_info->codec));
    }
    return st;
}

void ipo_aud_close(ipo_aud_stream_t *st) {
    if (!st) return;
    if (st->fd >= 0) close(st->fd);
    if (st->aac) ns_aac_decoder_free(st->aac);
    if (st->mp4) ns_mp4_demuxer_free(st->mp4);
    free(st->io_buf);
    free(st->dec_ring);
    free(st);
}

static int16_t decode_sample_val(const uint8_t *p, const ipo_aud_stream_t *st) {
    if (st->is_ulaw) return ulaw_to_s16(p[0]);
    if (st->is_alaw) return alaw_to_s16(p[0]);
    if (st->bits == 8) return (st->kind == AUD_KIND_PCM_WAV) ? (int16_t)(((int)p[0] - 128) << 8) : (int16_t)((int8_t)p[0] << 8);
    if (st->bits == 16) return st->big_endian ? (int16_t)rd_be16(p) : (int16_t)rd_le16(p);
    if (st->bits == 24) {
        int32_t v = st->big_endian ? ((p[0] << 24) | (p[1] << 16) | (p[2] << 8))
                                   : ((p[2] << 24) | (p[1] << 16) | (p[0] << 8));
        return (int16_t)(v >> 16);
    }
    if (st->bits == 32 && st->is_float) {
        uint32_t bits = st->big_endian ? rd_be32(p) : rd_le32(p);
        float f; memcpy(&f, &bits, 4);
        if (f > 1.0f) f = 1.0f;
        if (f < -1.0f) f = -1.0f;
        return (int16_t)(f * 32767.0f);
    }
    if (st->bits == 32) {
        int32_t v = (int32_t)(st->big_endian ? rd_be32(p) : rd_le32(p));
        return (int16_t)(v >> 16);
    }
    if (st->bits == 64 && st->is_float) {
        uint64_t u = (uint64_t)rd_le32(p) | ((uint64_t)rd_le32(p + 4) << 32);
        double d; memcpy(&d, &u, 8);
        if (d > 1.0) d = 1.0;
        if (d < -1.0) d = -1.0;
        return (int16_t)(d * 32767.0);
    }
    return 0;
}

int ipo_aud_read_s16(ipo_aud_stream_t *st, int16_t *out_interleaved, int max_frames) {
    if (!st || !out_interleaved || max_frames <= 0) return 0;

    if (st->kind == AUD_KIND_IMA_WAV || st->kind == AUD_KIND_MP4_AAC || st->kind == AUD_KIND_ADTS_AAC) {
        int done = 0;
        while (done < max_frames) {
            if (st->dec_pos < st->dec_len) {
                int avail = (st->dec_len - st->dec_pos) / st->out_channels;
                int take = (avail > max_frames - done) ? (max_frames - done) : avail;
                memcpy(out_interleaved + (size_t)done * (size_t)st->out_channels,
                       st->dec_ring + st->dec_pos,
                       (size_t)take * (size_t)st->out_channels * sizeof(int16_t));
                st->dec_pos += take * st->out_channels;
                done += take;
                st->pos_frames += (uint64_t)take;
                continue;
            }
            st->dec_pos = 0; st->dec_len = 0;

            if (st->kind == AUD_KIND_IMA_WAV) {
                int64_t rem = (st->data_off + st->data_size) - st->cur_off;
                if (rem < st->block_align) break;
                if (!read_exact_at(st->fd, st->cur_off, st->io_buf, (size_t)st->block_align)) break;
                st->cur_off += st->block_align;
                int nf = decode_ima_block(st->io_buf, st->block_align, st->src_channels, st->dec_ring);
                if (nf <= 0) break;
                st->dec_len = nf * st->out_channels;
            } else if (st->kind == AUD_KIND_MP4_AAC) {
                ns_mp4_sample samp;
                if (!mp4_next_sample(st->fd, st->mp4, st->mp4_total_sz,
                                     &st->mp4_feed_off, st->io_buf, st->io_cap, &samp)) {
                    goto done_mp4;
                }
                if (samp.track_id == st->aac_track_id && samp.data) {
                    gsize sl = 0; const guint8 *sd = (const guint8 *)g_bytes_get_data(samp.data, &sl);
                    float fpcm[4096];
                    int nf = ns_aac_decode_frame(st->aac, sd, sl, fpcm, 2048);
                    if (nf > 0) {
                        for (int i = 0; i < nf * st->out_channels; i++) {
                            float v = fpcm[i];
                            if (v > 1.0f) v = 1.0f;
                            if (v < -1.0f) v = -1.0f;
                            st->dec_ring[i] = (int16_t)(v * 32767.0f);
                        }
                        st->dec_len = nf * st->out_channels;
                    }
                }
                ns_mp4_sample_free(&samp);
            } else { /* ADTS */
                int64_t rem = st->data_size - st->cur_off;
                if (rem < 7) break;
                int want = (rem > 4096) ? 4096 : (int)rem;
                if (!read_exact_at(st->fd, st->cur_off, st->io_buf, (size_t)want)) break;
                int flen = adts_frame_size(st->io_buf, want);
                if (flen < 7) break;
                st->cur_off += flen;
                float fpcm[4096];
                int nf = ns_aac_decode_frame(st->aac, st->io_buf + 7, (size_t)(flen - 7), fpcm, 2048);
                if (nf > 0) {
                    for (int i = 0; i < nf * st->out_channels; i++) {
                        float v = fpcm[i];
                        if (v > 1.0f) v = 1.0f;
                        if (v < -1.0f) v = -1.0f;
                        st->dec_ring[i] = (int16_t)(v * 32767.0f);
                    }
                    st->dec_len = nf * st->out_channels;
                }
            }
        }
done_mp4:
        return done;
    }

    int bps = st->bits / 8; if (bps < 1) bps = 1;
    int bpf = st->src_channels * bps;
    int64_t rem_bytes = (st->data_off + st->data_size) - st->cur_off;
    int rem_frames = (int)(rem_bytes / bpf);
    int todo = (rem_frames < max_frames) ? rem_frames : max_frames;
    if (todo <= 0) return 0;

    int done = 0;
    while (done < todo) {
        int chunk = todo - done;
        int max_c = (int)(st->io_cap / (size_t)bpf);
        if (chunk > max_c) chunk = max_c;
        size_t bytes = (size_t)chunk * (size_t)bpf;
        if (!read_exact_at(st->fd, st->cur_off, st->io_buf, bytes)) break;
        st->cur_off += (int64_t)bytes;
        for (int i = 0; i < chunk; i++) {
            const uint8_t *fp = st->io_buf + (size_t)i * (size_t)bpf;
            out_interleaved[(done + i) * st->out_channels + 0] = decode_sample_val(fp, st);
            if (st->out_channels == 2) {
                out_interleaved[(done + i) * 2 + 1] = decode_sample_val(fp + bps, st);
            }
        }
        done += chunk;
        st->pos_frames += (uint64_t)chunk;
    }
    return done;
}

bool ipo_aud_seek_ms(ipo_aud_stream_t *st, uint32_t ms) {
    if (!st || st->sample_rate <= 0) return false;
    uint64_t target_f = ((uint64_t)ms * (uint64_t)st->sample_rate) / 1000ULL;
    if (st->total_frames > 0 && target_f > st->total_frames) target_f = st->total_frames;

    if (st->kind == AUD_KIND_IMA_WAV && st->block_align > 0) {
        int spb = ((st->block_align - 4 * st->src_channels) * 2) / st->src_channels + 1;
        uint64_t blk = (spb > 0) ? (target_f / (uint64_t)spb) : 0ULL;
        st->cur_off = st->data_off + (int64_t)(blk * (uint64_t)st->block_align);
        st->pos_frames = blk * (uint64_t)spb;
        st->dec_pos = st->dec_len = 0;
        return true;
    }
    if (st->kind == AUD_KIND_MP4_AAC) {
        if (ns_mp4_demuxer_has_sample_index(st->mp4)) {
            mp4_drain_ready(st->mp4);
            st->mp4_feed_off = ns_mp4_demuxer_index_seek(st->mp4, (double)ms / 1000.0);
            if (st->aac) ns_aac_decoder_reset(st->aac);
            st->dec_pos = st->dec_len = 0;
            st->pos_frames = target_f;
            return true;
        }
        return false;
    }
    if (st->kind == AUD_KIND_ADTS_AAC) {
        st->cur_off = st->data_off;
        st->pos_frames = 0;
        st->dec_pos = st->dec_len = 0;
        return true;
    }
    int bpf = st->src_channels * (st->bits / 8);
    if (bpf <= 0) return false;
    int64_t boff = (int64_t)(target_f * (uint64_t)bpf);
    if (boff > st->data_size) boff = st->data_size;
    st->cur_off = st->data_off + boff;
    st->pos_frames = (uint64_t)(boff / bpf);
    st->dec_pos = st->dec_len = 0;
    return true;
}

uint32_t ipo_aud_tell_ms(const ipo_aud_stream_t *st) {
    if (!st || st->sample_rate <= 0) return 0u;
    return (uint32_t)((st->pos_frames * 1000ULL) / (uint64_t)st->sample_rate);
}

/* ============================================================================
 * 2. Float32 Stereo Audio Buffer (Audio Studio / Video Mixer)
 * ============================================================================ */

bool ipo_aud_buf_load(const char *path, size_t max_frames_limit, ipo_aud_buf_t *out) {
    if (!path || !out) return false;
    memset(out, 0, sizeof(*out));
    ipo_aud_info_t info;
    ipo_aud_stream_t *st = ipo_aud_open(path, &info);
    if (!st) return false;

    out->sample_rate = info.sample_rate;
    out->channels = 2;
    ui_strlcpy(out->src_codec, info.codec, sizeof(out->src_codec));

    size_t limit = (max_frames_limit == 0u) ? ((size_t)-1) : max_frames_limit;
    size_t cap = (info.total_frames > 0 && info.total_frames < limit)
               ? (size_t)info.total_frames : 65536u;
    out->pcm = (float *)malloc(cap * 2u * sizeof(float));
    if (!out->pcm) { ipo_aud_close(st); return false; }
    out->cap = cap;

    int16_t tmp[4096 * 2];
    while (out->frames < limit) {
        int n = ipo_aud_read_s16(st, tmp, 4096);
        if (n <= 0) break;
        if (out->frames + (size_t)n > out->cap) {
            size_t ncap = out->cap * 2u;
            while (ncap < out->frames + (size_t)n) ncap *= 2u;
            if (ncap > limit) ncap = limit;
            float *np = (float *)realloc(out->pcm, ncap * 2u * sizeof(float));
            if (!np) break;
            out->pcm = np; out->cap = ncap;
        }
        size_t can = (out->frames + (size_t)n > limit) ? (limit - out->frames) : (size_t)n;
        for (size_t i = 0; i < can; i++) {
            float l = (float)tmp[i * info.channels] / 32768.0f;
            float r = (info.channels >= 2) ? ((float)tmp[i * 2 + 1] / 32768.0f) : l;
            out->pcm[(out->frames + i) * 2 + 0] = l;
            out->pcm[(out->frames + i) * 2 + 1] = r;
        }
        out->frames += can;
    }
    ipo_aud_close(st);
    return out->frames > 0u;
}

void ipo_aud_buf_free(ipo_aud_buf_t *b) {
    if (!b) return;
    free(b->pcm);
    memset(b, 0, sizeof(*b));
}

bool ipo_aud_buf_save_wav(const char *path, const ipo_aud_buf_t *b, bool ieee_float) {
    if (!path || !b || !b->pcm || b->frames == 0u || b->sample_rate <= 0) return false;
    FILE *fp = fopen(path, "wb");
    if (!fp) return false;

    uint16_t tag = ieee_float ? 3u : 1u;
    uint16_t ch = 2u;
    uint16_t bits = ieee_float ? 32u : 16u;
    uint32_t data_bytes = (uint32_t)(b->frames * ch * (bits / 8u));
    uint8_t h[44];
    memcpy(h + 0, "RIFF", 4);
    wr_le32(h + 4, 36u + data_bytes);
    memcpy(h + 8, "WAVE", 4);
    memcpy(h + 12, "fmt ", 4);
    wr_le32(h + 16, 16u);
    wr_le16(h + 20, tag);
    wr_le16(h + 22, ch);
    wr_le32(h + 24, (uint32_t)b->sample_rate);
    wr_le32(h + 28, (uint32_t)(b->sample_rate * ch * (bits / 8u)));
    wr_le16(h + 32, (uint16_t)(ch * (bits / 8u)));
    wr_le16(h + 34, bits);
    memcpy(h + 36, "data", 4);
    wr_le32(h + 40, data_bytes);
    fwrite(h, 1, 44, fp);

    if (ieee_float) {
        fwrite(b->pcm, sizeof(float), b->frames * 2u, fp);
    } else {
        int16_t chunk[2048];
        size_t pos = 0;
        while (pos < b->frames * 2u) {
            size_t todo = (b->frames * 2u - pos > 2048u) ? 2048u : (b->frames * 2u - pos);
            for (size_t i = 0; i < todo; i++) {
                float v = b->pcm[pos + i];
                if (v > 1.0f) v = 1.0f;
                if (v < -1.0f) v = -1.0f;
                chunk[i] = (int16_t)(v * 32767.0f);
            }
            fwrite(chunk, sizeof(int16_t), todo, fp);
            pos += todo;
        }
    }
    fclose(fp);
    return true;
}

/* ============================================================================
 * 3. Arbitrary-Length Streaming Video Reader (AVI / Y4M / GIF+APNG / FLC / MP4)
 * ============================================================================ */

enum {
    VID_KIND_AVI = 1,
    VID_KIND_Y4M = 2,
    VID_KIND_ANIM = 3,
    VID_KIND_FLC = 4,
    VID_KIND_MP4 = 5
};

typedef struct {
    int64_t  off;
    uint32_t size;
    uint32_t pts_ms;
    bool     is_audio;
} vid_chunk_t;

struct ipo_vid_stream {
    int            fd;
    int            kind;
    ipo_vid_info_t info;
    uint32_t      *frame_argb;
    uint8_t       *raw_buf;
    size_t         raw_cap;
    /* AVI index / chunk table */
    vid_chunk_t   *vchunks;
    int            vcount, vcap, vpos;
    vid_chunk_t   *achunks;
    int            acount, acap, apos;
    uint32_t       a_chunk_off;
    uint32_t       avi_fourcc;
    int            avi_bpp;
    bool           avi_top_down;
    int            aud_tag, aud_bps, aud_blk_align;
    int64_t        avi_movi_start, avi_movi_end;
    int64_t        seq_off;
    /* Y4M */
    int64_t        y4m_start;
    int            y4m_csp; /* 420, 422, 444, 444a */
    int64_t        y4m_frame_bytes;
    uint32_t       cur_frame;
    /* Anim GIF / APNG */
    ipo_anim_t     anim;
    uint32_t       anim_cur_ms;
    /* MP4 */
    ns_mp4_demuxer *mp4;
    ns_aac_decoder *aac;
    uint32_t       v_tid, a_tid;
    uint64_t       mp4_feed_off, mp4_fsz;
    uint32_t       mp4_vts, mp4_ats;
    int16_t       *mp4_pcm;
    int            mp4_pcm_len, mp4_pcm_pos;
    /* FLC */
    uint32_t       flc_pal[256];
    uint16_t       flc_speed;
};

static inline uint32_t make_fcc(char a, char b, char c, char d) {
    return (uint32_t)(uint8_t)a | ((uint32_t)(uint8_t)b << 8) |
           ((uint32_t)(uint8_t)c << 16) | ((uint32_t)(uint8_t)d << 24);
}

ipo_media_kind_t ipo_media_sniff(const char *path) {
    if (!path || !path[0]) return IPO_MEDIA_NONE;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return IPO_MEDIA_NONE;
    uint8_t h[64];
    int n = read_up_to(fd, h, sizeof(h));
    close(fd);
    if (n < 4) return IPO_MEDIA_NONE;

    if (n >= 12 && memcmp(h, "RIFF", 4) == 0 && memcmp(h + 8, "AVI ", 4) == 0) return IPO_MEDIA_VIDEO;
    if (n >= 12 && memcmp(h, "RIFF", 4) == 0 && memcmp(h + 8, "WAVE", 4) == 0) return IPO_MEDIA_AUDIO;
    if (n >= 12 && memcmp(h, "RIFF", 4) == 0 && memcmp(h + 8, "WEBP", 4) == 0) return IPO_MEDIA_IMAGE;
    if (n >= 9 && memcmp(h, "YUV4MPEG2", 9) == 0) return IPO_MEDIA_VIDEO;
    if (n >= 12 && memcmp(h, "FORM", 4) == 0 && (memcmp(h + 8, "AIFF", 4) == 0 || memcmp(h + 8, "AIFC", 4) == 0)) return IPO_MEDIA_AUDIO;
    if (memcmp(h, ".snd", 4) == 0) return IPO_MEDIA_AUDIO;
    if (h[0] == 0xFFu && (h[1] & 0xF6u) == 0xF0u) return IPO_MEDIA_AUDIO;
    if (n >= 6 && memcmp(h, "GIF8", 4) == 0) return IPO_MEDIA_ANIM;
    if (n >= 8 && h[0] == 0x89 && h[1] == 'P' && h[2] == 'N' && h[3] == 'G') return IPO_MEDIA_IMAGE;
    if (h[0] == 0xFF && h[1] == 0xD8 && h[2] == 0xFF) return IPO_MEDIA_IMAGE;
    if (h[0] == 'B' && h[1] == 'M') return IPO_MEDIA_IMAGE;
    if (memcmp(h, "qoif", 4) == 0 || memcmp(h, "8BPS", 4) == 0 || memcmp(h, "#?RADIANCE", 10) == 0) return IPO_MEDIA_IMAGE;
    if (n >= 8 && memcmp(h + 4, "ftyp", 4) == 0) {
        const char *dot = strrchr(path, '.');
        if (dot && strcasecmp(dot, ".m4a") == 0) return IPO_MEDIA_AUDIO;
        return IPO_MEDIA_VIDEO;
    }
    if (n >= 6 && (rd_le16(h + 4) == 0xAF11u || rd_le16(h + 4) == 0xAF12u)) return IPO_MEDIA_VIDEO;
    const char *dot = strrchr(path, '.');
    if (dot) {
        if (strcasecmp(dot, ".wav") == 0 || strcasecmp(dot, ".aiff") == 0 ||
            strcasecmp(dot, ".au") == 0 || strcasecmp(dot, ".aac") == 0 ||
            strcasecmp(dot, ".pcm") == 0 || strcasecmp(dot, ".raw") == 0) return IPO_MEDIA_AUDIO;
        if (strcasecmp(dot, ".tga") == 0 || strcasecmp(dot, ".ppm") == 0 ||
            strcasecmp(dot, ".pgm") == 0 || strcasecmp(dot, ".hdr") == 0) return IPO_MEDIA_IMAGE;
    }
    return IPO_MEDIA_NONE;
}

static bool push_vid_chunk(vid_chunk_t **arr, int *cnt, int *cap, int64_t off, uint32_t sz, uint32_t pts) {
    if (*cnt >= *cap) {
        int ncap = *cap > 0 ? (*cap * 2) : 256;
        vid_chunk_t *na = (vid_chunk_t *)realloc(*arr, (size_t)ncap * sizeof(vid_chunk_t));
        if (!na) return false;
        *arr = na; *cap = ncap;
    }
    (*arr)[(*cnt)++] = (vid_chunk_t){ off, sz, pts, false };
    return true;
}

static inline uint32_t yuv_to_argb(int y, int u, int v, uint8_t a) {
    int c = y - 16, d = u - 128, e = v - 128;
    int r = (298 * c + 409 * e + 128) >> 8;
    int g = (298 * c - 100 * d - 208 * e + 128) >> 8;
    int b = (298 * c + 516 * d + 128) >> 8;
    if (r < 0) r = 0;
    if (r > 255) r = 255;
    if (g < 0) g = 0;
    if (g > 255) g = 255;
    if (b < 0) b = 0;
    if (b > 255) b = 255;
    return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

ipo_vid_stream_t *ipo_vid_open(const char *path, ipo_vid_info_t *out_info) {
    if (!path) return NULL;
    ipo_media_kind_t mk = ipo_media_sniff(path);
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    int64_t fsz = ipo_seek(fd, 0, SEEK_END);
    (void)ipo_seek(fd, 0, SEEK_SET);
    uint8_t h[256];
    int hn = read_up_to(fd, h, sizeof(h));

    ipo_vid_stream_t *vs = (ipo_vid_stream_t *)calloc(1, sizeof(ipo_vid_stream_t));
    if (!vs) { close(fd); return NULL; }
    vs->fd = fd;

    if (hn >= 12 && memcmp(h, "RIFF", 4) == 0 && memcmp(h + 8, "AVI ", 4) == 0) {
        vs->kind = VID_KIND_AVI;
        int64_t pos = 12;
        uint32_t us_per_frame = 33333u;
        uint32_t total_f = 0;
        int cur_stream_type = 0; /* 1=vids, 2=auds */
        while (pos + 8 <= fsz) {
            uint8_t ch[12];
            if (!read_exact_at(fd, pos, ch, 8)) break;
            uint32_t csz = rd_le32(ch + 4);
            if (memcmp(ch, "LIST", 4) == 0) {
                if (!read_exact_at(fd, pos + 8, ch + 8, 4)) break;
                if (memcmp(ch + 8, "movi", 4) == 0) {
                    vs->avi_movi_start = pos + 12;
                    vs->avi_movi_end = pos + 8 + (int64_t)csz;
                    if (vs->avi_movi_end > fsz) vs->avi_movi_end = fsz;
                    pos += 8 + (int64_t)csz + (csz & 1u);
                    continue;
                }
                pos += 12;
                continue;
            } else if (memcmp(ch, "avih", 4) == 0 && csz >= 40) {
                uint8_t b[56];
                if (read_exact_at(fd, pos + 8, b, csz > 56 ? 56 : csz)) {
                    us_per_frame = rd_le32(b);
                    total_f = rd_le32(b + 16);
                    vs->info.width = (int)rd_le32(b + 32);
                    vs->info.height = (int)rd_le32(b + 36);
                }
            } else if (memcmp(ch, "strh", 4) == 0 && csz >= 28) {
                uint8_t b[56];
                if (read_exact_at(fd, pos + 8, b, csz > 56 ? 56 : csz)) {
                    if (memcmp(b, "vids", 4) == 0) {
                        cur_stream_type = 1;
                        vs->avi_fourcc = rd_le32(b + 4);
                        uint32_t scale = rd_le32(b + 20), rate = rd_le32(b + 24);
                        if (scale > 0 && rate > 0) vs->info.fps = (float)rate / (float)scale;
                    } else if (memcmp(b, "auds", 4) == 0) {
                        cur_stream_type = 2;
                    } else {
                        cur_stream_type = 0;
                    }
                }
            } else if (memcmp(ch, "strf", 4) == 0) {
                if (cur_stream_type == 1 && csz >= 40) {
                    uint8_t b[40];
                    if (read_exact_at(fd, pos + 8, b, 40)) {
                        int32_t w = (int32_t)rd_le32(b + 4), ht = (int32_t)rd_le32(b + 8);
                        if (w > 0) vs->info.width = w;
                        vs->avi_top_down = (ht < 0);
                        if (ht != 0) vs->info.height = ht < 0 ? -ht : ht;
                        vs->avi_bpp = rd_le16(b + 14);
                        uint32_t comp = rd_le32(b + 16);
                        if (comp != 0u) vs->avi_fourcc = comp;
                    }
                } else if (cur_stream_type == 2 && csz >= 16) {
                    uint8_t b[20];
                    if (read_exact_at(fd, pos + 8, b, csz >= 16 ? 16 : csz)) {
                        vs->aud_tag = rd_le16(b);
                        vs->info.audio_channels = rd_le16(b + 2);
                        vs->info.audio_rate = (int)rd_le32(b + 4);
                        vs->aud_blk_align = rd_le16(b + 12);
                        vs->aud_bps = rd_le16(b + 14);
                        if (vs->info.audio_rate > 0 && vs->info.audio_channels > 0 && vs->aud_tag == 1) {
                            vs->info.has_audio = true;
                        }
                    }
                }
            } else if (memcmp(ch, "idx1", 4) == 0 && csz >= 16 && vs->avi_movi_start > 0) {
                uint32_t entries = csz / 16u;
                if (entries > 500000u) entries = 500000u;
                int64_t rel_base = vs->avi_movi_start - 4;
                bool rel_mode = false;
                uint8_t *ib = (uint8_t *)malloc(4096u);
                if (ib) {
                    uint32_t done_e = 0;
                    float fps_safe = vs->info.fps > 1.0f ? vs->info.fps
                                   : (us_per_frame > 0 ? 1000000.0f / (float)us_per_frame : 30.0f);
                    while (done_e < entries) {
                        uint32_t batch = (entries - done_e > 256u) ? 256u : (entries - done_e);
                        if (!read_exact_at(fd, pos + 8 + (int64_t)done_e * 16, ib, batch * 16u)) break;
                        for (uint32_t i = 0; i < batch; i++) {
                            const uint8_t *e = ib + i * 16u;
                            uint32_t c_off = rd_le32(e + 8);
                            uint32_t c_sz = rd_le32(e + 12);
                            if (done_e == 0 && i == 0) {
                                rel_mode = (c_off < (uint32_t)vs->avi_movi_start);
                            }
                            int64_t abs_off = (rel_mode ? rel_base : 0) + (int64_t)c_off + 8;
                            if (e[2] == 'd' && (e[3] == 'c' || e[3] == 'b')) {
                                uint32_t pts = (uint32_t)(((uint64_t)vs->vcount * 1000ULL) / (uint64_t)(fps_safe > 1.0f ? fps_safe : 30.0f));
                                push_vid_chunk(&vs->vchunks, &vs->vcount, &vs->vcap, abs_off, c_sz, pts);
                            } else if (e[2] == 'w' && e[3] == 'b') {
                                push_vid_chunk(&vs->achunks, &vs->acount, &vs->acap, abs_off, c_sz, 0u);
                            }
                        }
                        done_e += batch;
                    }
                    free(ib);
                }
            }
            pos += 8 + (int64_t)csz + (csz & 1u);
        }
        if (vs->info.fps <= 0.1f) vs->info.fps = us_per_frame ? (1000000.0f / (float)us_per_frame) : 30.0f;
        if (vs->vcount == 0 && vs->avi_movi_start > 0) {
            /* Sequential movi fallback if idx1 was stripped */
            int64_t mp = vs->avi_movi_start;
            while (mp + 8 <= vs->avi_movi_end && vs->vcount < 500000) {
                uint8_t mh[8];
                if (!read_exact_at(fd, mp, mh, 8)) break;
                uint32_t msz = rd_le32(mh + 4);
                if (memcmp(mh, "LIST", 4) == 0) { mp += 12; continue; }
                if (mh[2] == 'd' && (mh[3] == 'c' || mh[3] == 'b')) {
                    uint32_t pts = (uint32_t)(((uint64_t)vs->vcount * 1000ULL) / (uint64_t)(vs->info.fps > 1.0f ? vs->info.fps : 30.0f));
                    push_vid_chunk(&vs->vchunks, &vs->vcount, &vs->vcap, mp + 8, msz, pts);
                } else if (mh[2] == 'w' && mh[3] == 'b') {
                    push_vid_chunk(&vs->achunks, &vs->acount, &vs->acap, mp + 8, msz, 0u);
                }
                mp += 8 + (int64_t)msz + (msz & 1u);
            }
        }
        vs->info.frame_count = vs->vcount > 0 ? (uint32_t)vs->vcount : total_f;
        vs->info.duration_ms = (vs->info.fps > 0.1f)
                             ? (uint32_t)((float)vs->info.frame_count * 1000.0f / vs->info.fps) : 0u;
        uint32_t fcc = vs->avi_fourcc;
        if (fcc == make_fcc('B','G','R','A') || fcc == make_fcc('R','G','B','A') ||
            fcc == make_fcc('M','P','N','G') || fcc == make_fcc('P','N','G',' ') ||
            (fcc == 0 && vs->avi_bpp == 32)) {
            vs->info.has_alpha = true;
        }
        char fcc_s[5] = { (char)(fcc & 255), (char)((fcc >> 8) & 255), (char)((fcc >> 16) & 255), (char)((fcc >> 24) & 255), 0 };
        snprintf(vs->info.codec, sizeof(vs->info.codec), "AVI/%.4s", fcc ? fcc_s : "RAW");
    } else if (hn >= 9 && memcmp(h, "YUV4MPEG2", 9) == 0) {
        vs->kind = VID_KIND_Y4M;
        char hdr_line[256];
        int nl = 0;
        while (nl < hn - 1 && nl < 254 && h[nl] != '\n') { hdr_line[nl] = (char)h[nl]; nl++; }
        hdr_line[nl] = '\0';
        vs->y4m_start = nl + 1;
        vs->info.fps = 24.0f;
        vs->y4m_csp = 420;
        char *tok = strtok(hdr_line + 9, " ");
        while (tok) {
            if (tok[0] == 'W') vs->info.width = atoi(tok + 1);
            else if (tok[0] == 'H') vs->info.height = atoi(tok + 1);
            else if (tok[0] == 'F') {
                int num = 24, den = 1;
                sscanf(tok + 1, "%d:%d", &num, &den);
                if (den > 0 && num > 0) vs->info.fps = (float)num / (float)den;
            } else if (tok[0] == 'C') {
                if (strstr(tok + 1, "444alpha")) { vs->y4m_csp = 4440; vs->info.has_alpha = true; }
                else if (strncmp(tok + 1, "444", 3) == 0) vs->y4m_csp = 444;
                else if (strncmp(tok + 1, "422", 3) == 0) vs->y4m_csp = 422;
                else vs->y4m_csp = 420;
            }
            tok = strtok(NULL, " ");
        }
        size_t ysz = (size_t)vs->info.width * (size_t)vs->info.height;
        size_t pbytes = (vs->y4m_csp == 4440) ? ysz * 4u
                      : (vs->y4m_csp == 444)  ? ysz * 3u
                      : (vs->y4m_csp == 422)  ? ysz * 2u : (ysz * 3u) / 2u;
        vs->y4m_frame_bytes = 6 + (int64_t)pbytes; /* "FRAME\n" + planes */
        if (vs->info.width > 0 && vs->info.height > 0 && vs->y4m_frame_bytes > 6) {
            vs->info.frame_count = (uint32_t)((fsz - vs->y4m_start) / vs->y4m_frame_bytes);
            vs->info.duration_ms = (uint32_t)((float)vs->info.frame_count * 1000.0f / vs->info.fps);
        }
        snprintf(vs->info.codec, sizeof(vs->info.codec), "Y4M %s", vs->info.has_alpha ? "444A" : "YUV");
    } else if (mk == IPO_MEDIA_ANIM || (hn >= 8 && h[0] == 0x89 && h[1] == 'P')) {
        close(fd);
        vs->fd = -1;
        vs->kind = VID_KIND_ANIM;
        if (!ipo_img_load_file(path, NULL, NULL, &vs->anim, vs->info.codec, sizeof(vs->info.codec)) ||
            vs->anim.frame_count < 2) {
            ipo_vid_close(vs);
            return NULL;
        }
        vs->info.width = vs->anim.w;
        vs->info.height = vs->anim.h;
        vs->info.frame_count = (uint32_t)vs->anim.frame_count;
        vs->info.has_alpha = true;
        uint32_t dur = 0;
        for (int i = 0; i < vs->anim.frame_count; i++) dur += (uint32_t)vs->anim.delays_ms[i];
        vs->info.duration_ms = dur;
        vs->info.fps = dur > 0 ? ((float)vs->anim.frame_count * 1000.0f / (float)dur) : 12.0f;
        if (out_info) *out_info = vs->info;
        return vs;
    } else if (hn >= 8 && memcmp(h + 4, "ftyp", 4) == 0) {
        vs->kind = VID_KIND_MP4;
        vs->mp4_fsz = (uint64_t)fsz;
        vs->mp4 = ns_mp4_demuxer_new();
        uint64_t off = 0;
        uint8_t *buf = (uint8_t *)malloc(65536u);
        while (buf && off < vs->mp4_fsz && vs->mp4) {
            size_t n = (size_t)((vs->mp4_fsz - off > 65536ULL) ? 65536ULL : (vs->mp4_fsz - off));
            if (!read_exact_at(fd, (int64_t)off, buf, n)) break;
            if (!ns_mp4_demuxer_append(vs->mp4, buf, n)) break;
            off += n;
            if (ns_mp4_demuxer_has_init(vs->mp4)) { vs->mp4_feed_off = off; break; }
            if (off > 4u * 1024u * 1024u) break;
        }
        free(buf);
        if (vs->mp4 && ns_mp4_demuxer_has_init(vs->mp4)) {
            guint ntr = ns_mp4_demuxer_n_tracks(vs->mp4);
            for (guint i = 0; i < ntr; i++) {
                const ns_mp4_track *tr = ns_mp4_demuxer_track(vs->mp4, i);
                if (!tr) continue;
                if (strcmp(tr->handler, "vide") == 0 && !vs->v_tid) {
                    vs->v_tid = tr->id;
                    vs->mp4_vts = tr->timescale ? tr->timescale : 1000u;
                    vs->info.width = tr->width > 0 ? tr->width : 640;
                    vs->info.height = tr->height > 0 ? tr->height : 360;
                    vs->info.fps = 24.0f;
                    snprintf(vs->info.codec, sizeof(vs->info.codec), "MP4/%s", tr->codec);
                    if (strcmp(tr->codec, "avc1") == 0 || strcmp(tr->codec, "hvc1") == 0 ||
                        strcmp(tr->codec, "hev1") == 0 || strcmp(tr->codec, "vp09") == 0) {
                        vs->info.unsupported_codec = true;
                        snprintf(vs->info.codec, sizeof(vs->info.codec), "MP4/%.4s (unsupported)", tr->codec);
                    } else if (strcmp(tr->codec, "png ") == 0 || strcmp(tr->codec, "rgba") == 0) {
                        vs->info.has_alpha = true;
                    }
                } else if (strcmp(tr->handler, "soun") == 0 && strcmp(tr->codec, "mp4a") == 0 && tr->codec_config && !vs->aac) {
                    gsize cl = 0; const guint8 *cd = (const guint8 *)g_bytes_get_data(tr->codec_config, &cl);
                    vs->aac = ns_aac_decoder_new(cd, cl);
                    if (vs->aac) {
                        vs->a_tid = tr->id;
                        vs->info.has_audio = true;
                        vs->info.audio_rate = ns_aac_decoder_sample_rate(vs->aac);
                        vs->info.audio_channels = ns_aac_decoder_channels(vs->aac);
                        vs->mp4_pcm = (int16_t *)malloc(8192u * sizeof(int16_t));
                    }
                }
            }
            if (ns_mp4_demuxer_has_sample_index(vs->mp4)) {
                vs->info.duration_ms = (uint32_t)(ns_mp4_demuxer_index_duration(vs->mp4) * 1000.0);
                mp4_drain_ready(vs->mp4);
                vs->mp4_feed_off = ns_mp4_demuxer_index_seek(vs->mp4, 0.0);
            }
        }
    } else if (hn >= 128 && (rd_le16(h + 4) == 0xAF11u || rd_le16(h + 4) == 0xAF12u)) {
        vs->kind = VID_KIND_FLC;
        vs->info.width = rd_le16(h + 8);
        vs->info.height = rd_le16(h + 10);
        vs->info.frame_count = rd_le16(h + 6);
        vs->flc_speed = rd_le32(h + 16);
        if (rd_le16(h + 4) == 0xAF11u) vs->flc_speed = (uint16_t)((vs->flc_speed * 1000u) / 70u);
        if (vs->flc_speed == 0) vs->flc_speed = 40;
        vs->info.fps = 1000.0f / (float)vs->flc_speed;
        vs->info.duration_ms = vs->info.frame_count * (uint32_t)vs->flc_speed;
        vs->seq_off = 128;
        ui_strlcpy(vs->info.codec, "FLI/FLC", sizeof(vs->info.codec));
    } else {
        ipo_vid_close(vs);
        return NULL;
    }

    if (vs->info.width <= 0 || vs->info.height <= 0 || vs->info.width > 8192 || vs->info.height > 8192) {
        if (!vs->info.unsupported_codec) { ipo_vid_close(vs); return NULL; }
    }
    if (vs->info.width > 0 && vs->info.height > 0) {
        vs->frame_argb = (uint32_t *)calloc((size_t)vs->info.width * (size_t)vs->info.height, sizeof(uint32_t));
    }
    if (out_info) *out_info = vs->info;
    return vs;
}

void ipo_vid_close(ipo_vid_stream_t *vs) {
    if (!vs) return;
    if (vs->fd >= 0) close(vs->fd);
    free(vs->frame_argb);
    free(vs->raw_buf);
    free(vs->vchunks);
    free(vs->achunks);
    ipo_anim_free(&vs->anim);
    if (vs->aac) ns_aac_decoder_free(vs->aac);
    if (vs->mp4) ns_mp4_demuxer_free(vs->mp4);
    free(vs->mp4_pcm);
    free(vs);
}

static bool ensure_raw(ipo_vid_stream_t *vs, size_t need) {
    if (vs->raw_cap >= need) return true;
    size_t ncap = need < 65536u ? 65536u : need;
    uint8_t *nb = (uint8_t *)realloc(vs->raw_buf, ncap);
    if (!nb) return false;
    vs->raw_buf = nb; vs->raw_cap = ncap;
    return true;
}

static void decode_avi_payload(ipo_vid_stream_t *vs, const uint8_t *buf, size_t sz) {
    int w = vs->info.width, h = vs->info.height;
    uint32_t fcc = vs->avi_fourcc;
    if (fcc == make_fcc('M','J','P','G') || fcc == make_fcc('m','j','p','g') ||
        fcc == make_fcc('J','P','E','G') || fcc == make_fcc('M','P','N','G') ||
        fcc == make_fcc('P','N','G',' ')) {
        ipo_img8_t tmp = {0, 0, NULL};
        if (ipo_img_load_mem(buf, sz, NULL, &tmp) && tmp.argb) {
            int cw = tmp.w < w ? tmp.w : w, ch = tmp.h < h ? tmp.h : h;
            for (int y = 0; y < ch; y++) {
                memcpy(vs->frame_argb + (size_t)y * (size_t)w, tmp.argb + (size_t)y * (size_t)tmp.w, (size_t)cw * 4u);
            }
            ipo_img8_free(&tmp);
        }
        return;
    }

    if (vs->avi_bpp == 32 && sz >= (size_t)w * (size_t)h * 4u) {
        bool all_zero_a = true;
        for (int y = 0; y < h; y++) {
            int sy = vs->avi_top_down ? y : (h - 1 - y);
            const uint8_t *sr = buf + (size_t)sy * (size_t)w * 4u;
            uint32_t *dr = vs->frame_argb + (size_t)y * (size_t)w;
            if (fcc == make_fcc('R','G','B','A')) {
                for (int x = 0; x < w; x++) {
                    uint8_t a = sr[x*4+3]; if (a) all_zero_a = false;
                    dr[x] = ((uint32_t)a << 24) | ((uint32_t)sr[x*4+0] << 16) | ((uint32_t)sr[x*4+1] << 8) | sr[x*4+2];
                }
            } else {
                for (int x = 0; x < w; x++) {
                    uint8_t a = sr[x*4+3]; if (a) all_zero_a = false;
                    dr[x] = ((uint32_t)a << 24) | ((uint32_t)sr[x*4+2] << 16) | ((uint32_t)sr[x*4+1] << 8) | sr[x*4+0];
                }
            }
        }
        if (all_zero_a && fcc == 0u) vs->info.has_alpha = false;
        return;
    }

    if (vs->avi_bpp == 24) {
        size_t stride = (((size_t)w * 3u) + 3u) & ~3u;
        if (sz >= stride * (size_t)h) {
            for (int y = 0; y < h; y++) {
                int sy = vs->avi_top_down ? y : (h - 1 - y);
                const uint8_t *sr = buf + (size_t)sy * stride;
                uint32_t *dr = vs->frame_argb + (size_t)y * (size_t)w;
                for (int x = 0; x < w; x++) {
                    dr[x] = 0xFF000000u | ((uint32_t)sr[x*3+2] << 16) | ((uint32_t)sr[x*3+1] << 8) | sr[x*3+0];
                }
            }
        }
        return;
    }

    if (fcc == make_fcc('I','4','2','0') || fcc == make_fcc('I','Y','U','V') || fcc == make_fcc('Y','V','1','2')) {
        size_t ysz = (size_t)w * (size_t)h;
        size_t csz = (size_t)(w / 2) * (size_t)(h / 2);
        if (sz >= ysz + csz * 2u) {
            const uint8_t *yp = buf;
            const uint8_t *up = (fcc == make_fcc('Y','V','1','2')) ? (buf + ysz + csz) : (buf + ysz);
            const uint8_t *vp = (fcc == make_fcc('Y','V','1','2')) ? (buf + ysz) : (buf + ysz + csz);
            for (int y = 0; y < h; y++) {
                for (int x = 0; x < w; x++) {
                    int ci = (y >> 1) * (w >> 1) + (x >> 1);
                    vs->frame_argb[(size_t)y * (size_t)w + (size_t)x] = yuv_to_argb(yp[y * w + x], up[ci], vp[ci], 255u);
                }
            }
        }
    } else if (fcc == make_fcc('Y','U','Y','2') && sz >= (size_t)w * (size_t)h * 2u) {
        for (int y = 0; y < h; y++) {
            const uint8_t *sr = buf + (size_t)y * (size_t)w * 2u;
            uint32_t *dr = vs->frame_argb + (size_t)y * (size_t)w;
            for (int x = 0; x + 1 < w; x += 2) {
                int y0 = sr[0], u = sr[1], y1 = sr[2], v = sr[3];
                dr[x] = yuv_to_argb(y0, u, v, 255u);
                dr[x + 1] = yuv_to_argb(y1, u, v, 255u);
                sr += 4;
            }
        }
    }
}

bool ipo_vid_step_frame(ipo_vid_stream_t *vs, uint32_t *out_pts_ms,
                        const uint32_t **out_argb, int *out_w, int *out_h) {
    if (!vs || vs->info.unsupported_codec) return false;
    if (out_w) *out_w = vs->info.width;
    if (out_h) *out_h = vs->info.height;

    if (vs->kind == VID_KIND_AVI) {
        if (vs->vpos >= vs->vcount) return false;
        const vid_chunk_t *vc = &vs->vchunks[vs->vpos++];
        if (vc->size > 0 && ensure_raw(vs, vc->size)) {
            if (read_exact_at(vs->fd, vc->off, vs->raw_buf, vc->size)) {
                decode_avi_payload(vs, vs->raw_buf, vc->size);
            }
        }
        if (out_pts_ms) *out_pts_ms = vc->pts_ms;
        if (out_argb) *out_argb = vs->frame_argb;
        return true;
    }

    if (vs->kind == VID_KIND_Y4M) {
        if (vs->cur_frame >= vs->info.frame_count) return false;
        int64_t off = vs->y4m_start + (int64_t)vs->cur_frame * vs->y4m_frame_bytes;
        if (!ensure_raw(vs, (size_t)vs->y4m_frame_bytes)) return false;
        if (!read_exact_at(vs->fd, off, vs->raw_buf, (size_t)vs->y4m_frame_bytes)) return false;
        const uint8_t *p = vs->raw_buf + 6; /* skip "FRAME\n" */
        int w = vs->info.width, h = vs->info.height;
        size_t ysz = (size_t)w * (size_t)h;
        if (vs->y4m_csp == 4440) {
            const uint8_t *yp = p, *up = p + ysz, *vp = p + ysz * 2u, *ap = p + ysz * 3u;
            for (size_t i = 0; i < ysz; i++) vs->frame_argb[i] = yuv_to_argb(yp[i], up[i], vp[i], ap[i]);
        } else if (vs->y4m_csp == 444) {
            const uint8_t *yp = p, *up = p + ysz, *vp = p + ysz * 2u;
            for (size_t i = 0; i < ysz; i++) vs->frame_argb[i] = yuv_to_argb(yp[i], up[i], vp[i], 255u);
        } else if (vs->y4m_csp == 422) {
            const uint8_t *yp = p, *up = p + ysz, *vp = p + ysz + ysz / 2u;
            for (int y = 0; y < h; y++) {
                for (int x = 0; x < w; x++) {
                    int ci = y * (w >> 1) + (x >> 1);
                    vs->frame_argb[(size_t)y * (size_t)w + (size_t)x] = yuv_to_argb(yp[y * w + x], up[ci], vp[ci], 255u);
                }
            }
        } else {
            const uint8_t *yp = p, *up = p + ysz, *vp = p + ysz + ysz / 4u;
            for (int y = 0; y < h; y++) {
                for (int x = 0; x < w; x++) {
                    int ci = (y >> 1) * (w >> 1) + (x >> 1);
                    vs->frame_argb[(size_t)y * (size_t)w + (size_t)x] = yuv_to_argb(yp[y * w + x], up[ci], vp[ci], 255u);
                }
            }
        }
        if (out_pts_ms) *out_pts_ms = (uint32_t)(((uint64_t)vs->cur_frame * 1000ULL) / (uint64_t)(vs->info.fps > 1.0f ? vs->info.fps : 24.0f));
        vs->cur_frame++;
        if (out_argb) *out_argb = vs->frame_argb;
        return true;
    }

    if (vs->kind == VID_KIND_ANIM) {
        if ((int)vs->cur_frame >= vs->anim.frame_count) return false;
        int fi = (int)vs->cur_frame++;
        if (out_pts_ms) *out_pts_ms = vs->anim_cur_ms;
        vs->anim_cur_ms += (uint32_t)vs->anim.delays_ms[fi];
        if (out_argb) *out_argb = vs->anim.frames[fi];
        return true;
    }

    if (vs->kind == VID_KIND_MP4 && vs->mp4 && vs->v_tid) {
        ns_mp4_sample samp;
        if (!ensure_raw(vs, 65536u)) return false;
        while (mp4_next_sample(vs->fd, vs->mp4, vs->mp4_fsz,
                               &vs->mp4_feed_off, vs->raw_buf, vs->raw_cap, &samp)) {
            if (samp.track_id == vs->v_tid && samp.data) {
                gsize sl = 0; const guint8 *sd = (const guint8 *)g_bytes_get_data(samp.data, &sl);
                ipo_img8_t tmp = {0, 0, NULL};
                if (ipo_img_load_mem(sd, sl, NULL, &tmp) && tmp.argb) {
                    int cw = tmp.w < vs->info.width ? tmp.w : vs->info.width;
                    int ch = tmp.h < vs->info.height ? tmp.h : vs->info.height;
                    for (int y = 0; y < ch; y++) {
                        memcpy(vs->frame_argb + (size_t)y * (size_t)vs->info.width,
                               tmp.argb + (size_t)y * (size_t)tmp.w, (size_t)cw * 4u);
                    }
                    ipo_img8_free(&tmp);
                }
                if (out_pts_ms) *out_pts_ms = (uint32_t)((samp.pts * 1000LL) / (int64_t)vs->mp4_vts);
                ns_mp4_sample_free(&samp);
                if (out_argb) *out_argb = vs->frame_argb;
                return true;
            } else if (samp.track_id == vs->a_tid && vs->aac && vs->mp4_pcm && samp.data) {
                gsize sl = 0; const guint8 *sd = (const guint8 *)g_bytes_get_data(samp.data, &sl);
                float fpcm[4096];
                int nf = ns_aac_decode_frame(vs->aac, sd, sl, fpcm, 2048);
                int chn = vs->info.audio_channels ? vs->info.audio_channels : 2;
                int maxn = (8192 - vs->mp4_pcm_len) / chn;
                int put = (nf > 0) ? (nf < maxn ? nf : maxn) : 0;
                for (int i = 0; i < put * chn; i++) {
                    float v = fpcm[i]; if (v > 1.0f) v = 1.0f; if (v < -1.0f) v = -1.0f;
                    vs->mp4_pcm[vs->mp4_pcm_len++] = (int16_t)(v * 32767.0f);
                }
            }
            ns_mp4_sample_free(&samp);
        }
        return false;
    }

    if (vs->kind == VID_KIND_FLC) {
        if (vs->cur_frame >= vs->info.frame_count) return false;
        uint8_t fh[16];
        if (!read_exact_at(vs->fd, vs->seq_off, fh, 16)) return false;
        uint32_t fsz = rd_le32(fh);
        if (fsz < 16 || !ensure_raw(vs, fsz)) return false;
        if (!read_exact_at(vs->fd, vs->seq_off, vs->raw_buf, fsz)) return false;
        vs->seq_off += (int64_t)fsz;
        uint16_t chunks = rd_le16(vs->raw_buf + 6);
        size_t pos = 16;
        int w = vs->info.width, h = vs->info.height;
        for (uint16_t ci = 0; ci < chunks && pos + 6 <= fsz; ci++) {
            uint32_t csz = rd_le32(vs->raw_buf + pos);
            uint16_t ctp = rd_le16(vs->raw_buf + pos + 4);
            const uint8_t *cp = vs->raw_buf + pos + 6;
            size_t clen = csz > 6 ? csz - 6 : 0;
            if ((ctp == 4u || ctp == 11u) && clen >= 2) {
                uint16_t pkts = rd_le16(cp); size_t pp = 2, pidx = 0;
                int mul = (ctp == 11u) ? 4 : 1;
                for (uint16_t p = 0; p < pkts && pp + 2 <= clen; p++) {
                    pidx += cp[pp++]; int cnt = cp[pp++]; if (cnt == 0) cnt = 256;
                    for (int k = 0; k < cnt && pp + 3 <= clen && pidx < 256u; k++, pp += 3, pidx++) {
                        vs->flc_pal[pidx] = 0xFF000000u | ((uint32_t)(cp[pp]*mul) << 16) |
                                            ((uint32_t)(cp[pp+1]*mul) << 8) | (uint32_t)(cp[pp+2]*mul);
                    }
                }
            } else if (ctp == 16u && clen >= (size_t)w * (size_t)h) {
                for (size_t i = 0; i < (size_t)w * (size_t)h; i++) vs->frame_argb[i] = vs->flc_pal[cp[i]];
            } else if (ctp == 15u) {
                size_t pp = 0;
                for (int y = 0; y < h && pp < clen; y++) {
                    uint8_t pkts = cp[pp++]; int x = 0;
                    for (uint8_t pk = 0; pk < pkts && x < w && pp < clen; pk++) {
                        int8_t cnt = (int8_t)cp[pp++];
                        if (cnt < 0) {
                            int rpt = -cnt;
                            for (int r = 0; r < rpt && x < w && pp < clen; r++) {
                                vs->frame_argb[(size_t)y * (size_t)w + (size_t)(x++)] = vs->flc_pal[cp[pp++]];
                            }
                        } else if (cnt > 0 && pp < clen) {
                            uint32_t c = vs->flc_pal[cp[pp++]];
                            for (int r = 0; r < cnt && x < w; r++) vs->frame_argb[(size_t)y * (size_t)w + (size_t)(x++)] = c;
                        }
                    }
                }
            }
            pos += csz;
        }
        if (out_pts_ms) *out_pts_ms = vs->cur_frame * (uint32_t)vs->flc_speed;
        vs->cur_frame++;
        if (out_argb) *out_argb = vs->frame_argb;
        return true;
    }

    return false;
}

bool ipo_vid_seek_ms(ipo_vid_stream_t *vs, uint32_t ms) {
    if (!vs) return false;
    if (vs->kind == VID_KIND_AVI) {
        if (vs->vcount <= 0) return false;
        uint32_t tgt = (uint32_t)((float)ms * (vs->info.fps > 0.1f ? vs->info.fps : 30.0f) / 1000.0f);
        if ((int)tgt >= vs->vcount) tgt = (uint32_t)(vs->vcount - 1);
        vs->vpos = (int)tgt;
        if (vs->acount > 0 && vs->vcount > 0) {
            vs->apos = (int)(((uint64_t)tgt * (uint64_t)vs->acount) / (uint64_t)vs->vcount);
            vs->a_chunk_off = 0u;
        }
        return true;
    }
    if (vs->kind == VID_KIND_Y4M) {
        uint32_t tgt = (uint32_t)((float)ms * (vs->info.fps > 0.1f ? vs->info.fps : 24.0f) / 1000.0f);
        if (tgt >= vs->info.frame_count) tgt = vs->info.frame_count ? vs->info.frame_count - 1 : 0u;
        vs->cur_frame = tgt;
        return true;
    }
    if (vs->kind == VID_KIND_ANIM) {
        uint32_t acc = 0;
        for (int i = 0; i < vs->anim.frame_count; i++) {
            if (acc + (uint32_t)vs->anim.delays_ms[i] > ms || i == vs->anim.frame_count - 1) {
                vs->cur_frame = (uint32_t)i;
                vs->anim_cur_ms = acc;
                return true;
            }
            acc += (uint32_t)vs->anim.delays_ms[i];
        }
        vs->cur_frame = 0; vs->anim_cur_ms = 0;
        return true;
    }
    if (vs->kind == VID_KIND_FLC) {
        vs->cur_frame = 0; vs->seq_off = 128;
        return true;
    }
    if (vs->kind == VID_KIND_MP4 && vs->mp4 && ns_mp4_demuxer_has_sample_index(vs->mp4)) {
        mp4_drain_ready(vs->mp4);
        vs->mp4_feed_off = ns_mp4_demuxer_index_seek(vs->mp4, (double)ms / 1000.0);
        if (vs->aac) ns_aac_decoder_reset(vs->aac);
        vs->mp4_pcm_len = vs->mp4_pcm_pos = 0;
        return true;
    }
    return false;
}

int ipo_vid_read_audio_s16(ipo_vid_stream_t *vs, int16_t *out_pcm, int max_frames) {
    if (!vs || !vs->info.has_audio || !out_pcm || max_frames <= 0) return 0;
    if (vs->kind == VID_KIND_MP4) {
        int ch = vs->info.audio_channels ? vs->info.audio_channels : 2;
        int avail = (vs->mp4_pcm_len - vs->mp4_pcm_pos) / ch;
        int take = avail < max_frames ? avail : max_frames;
        if (take <= 0) return 0;
        memcpy(out_pcm, vs->mp4_pcm + vs->mp4_pcm_pos, (size_t)take * (size_t)ch * sizeof(int16_t));
        vs->mp4_pcm_pos += take * ch;
        if (vs->mp4_pcm_pos >= vs->mp4_pcm_len) vs->mp4_pcm_pos = vs->mp4_pcm_len = 0;
        return take;
    }
    if (vs->kind == VID_KIND_AVI) {
        int ch = vs->info.audio_channels > 0 ? vs->info.audio_channels : 2;
        int bps = vs->aud_bps > 0 ? (vs->aud_bps / 8) : 2;
        int bpf = ch * bps;
        int done = 0;
        while (done < max_frames && vs->apos < vs->acount) {
            const vid_chunk_t *ac = &vs->achunks[vs->apos];
            uint32_t rem = (ac->size > vs->a_chunk_off) ? (ac->size - vs->a_chunk_off) : 0u;
            int rf = (int)(rem / (uint32_t)bpf);
            if (rf <= 0) { vs->apos++; vs->a_chunk_off = 0u; continue; }
            int take = (rf < (max_frames - done)) ? rf : (max_frames - done);
            size_t nb = (size_t)take * (size_t)bpf;
            if (!ensure_raw(vs, nb) || !read_exact_at(vs->fd, ac->off + (int64_t)vs->a_chunk_off, vs->raw_buf, nb)) break;
            vs->a_chunk_off += (uint32_t)nb;
            if (vs->aud_bps == 16) {
                memcpy(out_pcm + done * ch, vs->raw_buf, nb);
            } else {
                for (int i = 0; i < take * ch; i++) {
                    out_pcm[done * ch + i] = (int16_t)(((int)vs->raw_buf[i] - 128) << 8);
                }
            }
            done += take;
        }
        return done;
    }
    return 0;
}

/* ============================================================================
 * 4. Fast RIFF AVI Exporter (Video Editor)
 * ============================================================================ */

typedef struct {
    uint32_t id, flags, off, sz;
} avi_idx_rec_t;

struct ipo_avi_writer {
    FILE          *fp;
    int            w, h, fps;
    bool           use_mjpeg, with_alpha;
    int            aud_rate, aud_ch;
    uint32_t       frames_written;
    uint32_t       aud_bytes_written;
    long           movi_start_pos;
    long           avih_total_pos;
    long           strh_v_len_pos;
    long           strh_a_len_pos;
    long           riff_sz_pos;
    long           movi_sz_pos;
    avi_idx_rec_t *idx;
    int            idx_cnt, idx_cap;
};

static void wr_fourcc(FILE *fp, const char *cc) { fwrite(cc, 1, 4, fp); }
static void wr_u32f(FILE *fp, uint32_t v) { uint8_t b[4]; wr_le32(b, v); fwrite(b, 1, 4, fp); }
static void wr_u16f(FILE *fp, uint16_t v) { uint8_t b[2]; wr_le16(b, v); fwrite(b, 1, 2, fp); }

static void add_idx(ipo_avi_writer_t *aw, uint32_t id, uint32_t flg, uint32_t off, uint32_t sz) {
    if (aw->idx_cnt >= aw->idx_cap) {
        int nc = aw->idx_cap > 0 ? aw->idx_cap * 2 : 256;
        avi_idx_rec_t *na = (avi_idx_rec_t *)realloc(aw->idx, (size_t)nc * sizeof(avi_idx_rec_t));
        if (!na) return;
        aw->idx = na; aw->idx_cap = nc;
    }
    aw->idx[aw->idx_cnt++] = (avi_idx_rec_t){ id, flg, off, sz };
}

ipo_avi_writer_t *ipo_avi_writer_open(const char *path, int w, int h, int fps,
                                      bool use_mjpeg, bool with_alpha,
                                      int audio_rate, int audio_channels) {
    if (!path || w <= 0 || h <= 0 || fps <= 0) return NULL;
    FILE *fp = fopen(path, "wb");
    if (!fp) return NULL;

    ipo_avi_writer_t *aw = (ipo_avi_writer_t *)calloc(1, sizeof(ipo_avi_writer_t));
    aw->fp = fp; aw->w = w; aw->h = h; aw->fps = fps;
    aw->use_mjpeg = use_mjpeg;
    aw->with_alpha = with_alpha && !use_mjpeg;
    aw->aud_rate = audio_rate;
    aw->aud_ch = audio_channels;

    int has_a = (audio_rate > 0 && audio_channels > 0);
    int bpp = aw->use_mjpeg ? 24 : (aw->with_alpha ? 32 : 24);
    uint32_t v_fourcc = aw->use_mjpeg ? make_fcc('M','J','P','G')
                      : (aw->with_alpha ? make_fcc('B','G','R','A') : 0u);
    uint32_t v_img_sz = (uint32_t)(w * h * (bpp / 8));

    wr_fourcc(fp, "RIFF"); aw->riff_sz_pos = ftell(fp); wr_u32f(fp, 0);
    wr_fourcc(fp, "AVI ");

    wr_fourcc(fp, "LIST"); long hdrl_sz_p = ftell(fp); wr_u32f(fp, 0);
    wr_fourcc(fp, "hdrl");
    /* avih (56 bytes) */
    wr_fourcc(fp, "avih"); wr_u32f(fp, 56u);
    wr_u32f(fp, (uint32_t)(1000000 / fps));
    wr_u32f(fp, v_img_sz * (uint32_t)fps);
    wr_u32f(fp, 0);
    wr_u32f(fp, 0x10u); /* HASINDEX */
    aw->avih_total_pos = ftell(fp); wr_u32f(fp, 0);
    wr_u32f(fp, 0);
    wr_u32f(fp, has_a ? 2u : 1u);
    wr_u32f(fp, v_img_sz);
    wr_u32f(fp, (uint32_t)w);
    wr_u32f(fp, (uint32_t)h);
    wr_u32f(fp, 0); wr_u32f(fp, 0); wr_u32f(fp, 0); wr_u32f(fp, 0);

    /* Video stream list */
    wr_fourcc(fp, "LIST"); long strl_v_p = ftell(fp); wr_u32f(fp, 0);
    wr_fourcc(fp, "strl");
    wr_fourcc(fp, "strh"); wr_u32f(fp, 56u);
    wr_fourcc(fp, "vids"); wr_u32f(fp, v_fourcc ? v_fourcc : make_fcc('D','I','B',' '));
    wr_u32f(fp, 0); wr_u32f(fp, 0); wr_u32f(fp, 0);
    wr_u32f(fp, 1); wr_u32f(fp, (uint32_t)fps); wr_u32f(fp, 0);
    aw->strh_v_len_pos = ftell(fp); wr_u32f(fp, 0);
    wr_u32f(fp, v_img_sz); wr_u32f(fp, 0xFFFFFFFFu); wr_u32f(fp, 0);
    wr_u16f(fp, 0); wr_u16f(fp, 0); wr_u16f(fp, (uint16_t)w); wr_u16f(fp, (uint16_t)h);
    wr_fourcc(fp, "strf"); wr_u32f(fp, 40u);
    wr_u32f(fp, 40u); wr_u32f(fp, (uint32_t)w); wr_u32f(fp, (uint32_t)(-h)); /* top-down */
    wr_u16f(fp, 1u); wr_u16f(fp, (uint16_t)bpp);
    wr_u32f(fp, v_fourcc); wr_u32f(fp, v_img_sz);
    wr_u32f(fp, 0); wr_u32f(fp, 0); wr_u32f(fp, 0); wr_u32f(fp, 0);
    long strl_v_end = ftell(fp);
    fseek(fp, strl_v_p, SEEK_SET); wr_u32f(fp, (uint32_t)(strl_v_end - strl_v_p - 4));
    fseek(fp, strl_v_end, SEEK_SET);

    if (has_a) {
        wr_fourcc(fp, "LIST"); long strl_a_p = ftell(fp); wr_u32f(fp, 0);
        wr_fourcc(fp, "strl");
        wr_fourcc(fp, "strh"); wr_u32f(fp, 56u);
        wr_fourcc(fp, "auds"); wr_u32f(fp, 0);
        wr_u32f(fp, 0); wr_u32f(fp, 0); wr_u32f(fp, 0);
        wr_u32f(fp, (uint32_t)(audio_channels * 2));
        wr_u32f(fp, (uint32_t)(audio_rate * audio_channels * 2));
        wr_u32f(fp, 0);
        aw->strh_a_len_pos = ftell(fp); wr_u32f(fp, 0);
        wr_u32f(fp, (uint32_t)(audio_rate * audio_channels * 2));
        wr_u32f(fp, 0xFFFFFFFFu); wr_u32f(fp, (uint32_t)(audio_channels * 2));
        wr_u16f(fp, 0); wr_u16f(fp, 0); wr_u16f(fp, 0); wr_u16f(fp, 0);
        wr_fourcc(fp, "strf"); wr_u32f(fp, 16u);
        wr_u16f(fp, 1u); wr_u16f(fp, (uint16_t)audio_channels);
        wr_u32f(fp, (uint32_t)audio_rate);
        wr_u32f(fp, (uint32_t)(audio_rate * audio_channels * 2));
        wr_u16f(fp, (uint16_t)(audio_channels * 2));
        wr_u16f(fp, 16u);
        long strl_a_end = ftell(fp);
        fseek(fp, strl_a_p, SEEK_SET); wr_u32f(fp, (uint32_t)(strl_a_end - strl_a_p - 4));
        fseek(fp, strl_a_end, SEEK_SET);
    }

    long hdrl_end = ftell(fp);
    fseek(fp, hdrl_sz_p, SEEK_SET); wr_u32f(fp, (uint32_t)(hdrl_end - hdrl_sz_p - 4));
    fseek(fp, hdrl_end, SEEK_SET);

    wr_fourcc(fp, "LIST"); aw->movi_sz_pos = ftell(fp); wr_u32f(fp, 0);
    wr_fourcc(fp, "movi");
    aw->movi_start_pos = ftell(fp) - 4;
    return aw;
}

bool ipo_avi_writer_add_video(ipo_avi_writer_t *aw, const uint32_t *argb) {
    if (!aw || !aw->fp || !argb) return false;
    long chk_off = ftell(aw->fp) - aw->movi_start_pos;
    uint32_t chunk_id = make_fcc('0','0','d','c');

    if (aw->use_mjpeg) {
        uint8_t *jpg = NULL; size_t jlen = 0;
        if (!ipo_img_encode_jpg_argb(argb, aw->w, aw->h, 88, &jpg, &jlen)) return false;
        wr_fourcc(aw->fp, "00dc"); wr_u32f(aw->fp, (uint32_t)jlen);
        fwrite(jpg, 1, jlen, aw->fp);
        if (jlen & 1u) fputc(0, aw->fp);
        add_idx(aw, chunk_id, 0x10u, (uint32_t)chk_off, (uint32_t)jlen);
        free(jpg);
    } else if (aw->with_alpha) {
        size_t sz = (size_t)aw->w * (size_t)aw->h * 4u;
        wr_fourcc(aw->fp, "00dc"); wr_u32f(aw->fp, (uint32_t)sz);
        fwrite(argb, 1, sz, aw->fp);
        add_idx(aw, chunk_id, 0x10u, (uint32_t)chk_off, (uint32_t)sz);
    } else {
        size_t npx = (size_t)aw->w * (size_t)aw->h;
        uint8_t *bgr = (uint8_t *)malloc(npx * 3u);
        if (!bgr) return false;
        for (size_t i = 0; i < npx; i++) {
            uint32_t p = argb[i];
            bgr[i * 3 + 0] = (uint8_t)p;
            bgr[i * 3 + 1] = (uint8_t)(p >> 8);
            bgr[i * 3 + 2] = (uint8_t)(p >> 16);
        }
        size_t sz = npx * 3u;
        wr_fourcc(aw->fp, "00dc"); wr_u32f(aw->fp, (uint32_t)sz);
        fwrite(bgr, 1, sz, aw->fp);
        if (sz & 1u) fputc(0, aw->fp);
        add_idx(aw, chunk_id, 0x10u, (uint32_t)chk_off, (uint32_t)sz);
        free(bgr);
    }
    aw->frames_written++;
    return true;
}

bool ipo_avi_writer_add_audio(ipo_avi_writer_t *aw, const int16_t *pcm, int frames) {
    if (!aw || !aw->fp || !pcm || frames <= 0 || aw->aud_ch <= 0) return false;
    long chk_off = ftell(aw->fp) - aw->movi_start_pos;
    uint32_t sz = (uint32_t)(frames * aw->aud_ch * 2);
    wr_fourcc(aw->fp, "01wb"); wr_u32f(aw->fp, sz);
    fwrite(pcm, 1, sz, aw->fp);
    if (sz & 1u) fputc(0, aw->fp);
    add_idx(aw, make_fcc('0','1','w','b'), 0x10u, (uint32_t)chk_off, sz);
    aw->aud_bytes_written += sz;
    return true;
}

bool ipo_avi_writer_close(ipo_avi_writer_t *aw) {
    if (!aw) return false;
    FILE *fp = aw->fp;
    if (fp) {
        long movi_end = ftell(fp);
        if (aw->idx && aw->idx_cnt > 0) {
            wr_fourcc(fp, "idx1");
            wr_u32f(fp, (uint32_t)aw->idx_cnt * 16u);
            for (int i = 0; i < aw->idx_cnt; i++) {
                wr_u32f(fp, aw->idx[i].id);
                wr_u32f(fp, aw->idx[i].flags);
                wr_u32f(fp, aw->idx[i].off);
                wr_u32f(fp, aw->idx[i].sz);
            }
        }
        long file_end = ftell(fp);
        fseek(fp, aw->riff_sz_pos, SEEK_SET);   wr_u32f(fp, (uint32_t)(file_end - 8));
        fseek(fp, aw->movi_sz_pos, SEEK_SET);   wr_u32f(fp, (uint32_t)(movi_end - aw->movi_sz_pos - 4));
        fseek(fp, aw->avih_total_pos, SEEK_SET); wr_u32f(fp, aw->frames_written);
        fseek(fp, aw->strh_v_len_pos, SEEK_SET); wr_u32f(fp, aw->frames_written);
        if (aw->strh_a_len_pos > 0 && aw->aud_ch > 0) {
            fseek(fp, aw->strh_a_len_pos, SEEK_SET);
            wr_u32f(fp, aw->aud_bytes_written / (uint32_t)(aw->aud_ch * 2));
        }
        fclose(fp);
    }
    free(aw->idx);
    free(aw);
    return true;
}
