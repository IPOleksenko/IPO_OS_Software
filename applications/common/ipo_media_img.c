#include "ipo_media.h"
#include "ipo_app_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <fcntl.h>
#include <unistd.h>
#include <syscall.h>

#define STBI_NO_SIMD
#define STBI_ASSERT(x) ((void)0)
#define STB_IMAGE_IMPLEMENTATION
#include "plutovg-stb-image.h"

#define STBIW_ASSERT(x) ((void)0)
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "plutovg-stb-image-write.h"

#include <glib.h>
#include "image.h"

/* Provided by third_party/northstar_media/image_wuffs.c */
extern guint8 *ns_image_wuffs_decode_to_bgra(const guchar *data, gsize len,
                                             int *out_w, int *out_h,
                                             gsize *out_stride, gsize *out_buf_len);
extern GArray *ns_image_decode_wuffs_anim_to_pixels(const guchar *data, gsize len,
                                                    int *out_w, int *out_h);

ns_texture *ns_texture_new(int width, int height, ns_texture_format format, GBytes *bytes, gsize stride) {
    (void)width; (void)height; (void)format; (void)bytes; (void)stride;
    return NULL;
}

void ipo_imgf_free(ipo_imgf_t *img) {
    if (!img) return;
    free(img->rgba);
    img->rgba = NULL;
    img->w = 0; img->h = 0;
}

ipo_imgf_t ipo_imgf_create(int w, int h) {
    ipo_imgf_t out = { w, h, NULL };
    if (w > 0 && h > 0) {
        out.rgba = (float *)calloc((size_t)w * (size_t)h * 4u, sizeof(float));
        if (!out.rgba) { out.w = 0; out.h = 0; }
    }
    return out;
}

ipo_imgf_t ipo_imgf_clone(const ipo_imgf_t *src) {
    ipo_imgf_t out = { 0, 0, NULL };
    if (!src || !src->rgba || src->w <= 0 || src->h <= 0) return out;
    out = ipo_imgf_create(src->w, src->h);
    if (out.rgba) {
        memcpy(out.rgba, src->rgba, (size_t)src->w * (size_t)src->h * 4u * sizeof(float));
    }
    return out;
}

void ipo_img8_free(ipo_img8_t *img) {
    if (!img) return;
    free(img->argb);
    img->argb = NULL;
    img->w = 0; img->h = 0;
}

void ipo_anim_free(ipo_anim_t *anim) {
    if (!anim) return;
    if (anim->frames) {
        for (int i = 0; i < anim->frame_count; i++) free(anim->frames[i]);
        free(anim->frames);
    }
    free(anim->delays_ms);
    memset(anim, 0, sizeof(*anim));
}

static inline float clampf(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static inline uint8_t f_to_u8(float v) {
    int x = (int)(clampf(v, 0.0f, 1.0f) * 255.0f + 0.5f);
    return (uint8_t)x;
}

void ipo_imgf_to_argb8(const ipo_imgf_t *src, uint32_t *dst_argb, float exposure) {
    if (!src || !src->rgba || !dst_argb || src->w <= 0 || src->h <= 0) return;
    size_t n = (size_t)src->w * (size_t)src->h;
    float sc = (exposure > 0.0f) ? exposure : 1.0f;
    for (size_t i = 0; i < n; i++) {
        const float *p = &src->rgba[i * 4u];
        float r = p[0] * sc, g = p[1] * sc, b = p[2] * sc;
        /* Soft filmic rolloff above 1.0 so HDR > 1.0 values preserve highlights */
        if (r > 1.0f || g > 1.0f || b > 1.0f) {
            if (r > 1.0f) r = 1.0f;
            if (g > 1.0f) g = 1.0f;
            if (b > 1.0f) b = 1.0f;
        }
        dst_argb[i] = ((uint32_t)f_to_u8(p[3]) << 24) |
                      ((uint32_t)f_to_u8(r)    << 16) |
                      ((uint32_t)f_to_u8(g)    <<  8) |
                       (uint32_t)f_to_u8(b);
    }
}

/* ============================================================================
 * Fast QOI (Quite OK Image) Lossless RGBA Codec
 * ============================================================================ */

static bool qoi_decode_rgba8(const uint8_t *buf, size_t len, int *ow, int *oh, uint32_t **oargb) {
    if (!buf || len < 22 || memcmp(buf, "qoif", 4) != 0) return false;
    uint32_t w = ((uint32_t)buf[4] << 24) | ((uint32_t)buf[5] << 16) | ((uint32_t)buf[6] << 8) | buf[7];
    uint32_t h = ((uint32_t)buf[8] << 24) | ((uint32_t)buf[9] << 16) | ((uint32_t)buf[10] << 8) | buf[11];
    if (w == 0 || h == 0 || w > 16384u || h > 16384u || (uint64_t)w * h > 32u * 1024u * 1024u) return false;

    size_t px_len = (size_t)w * (size_t)h;
    uint32_t *out = (uint32_t *)malloc(px_len * sizeof(uint32_t));
    if (!out) return false;

    uint8_t idx[64 * 4];
    memset(idx, 0, sizeof(idx));
    uint8_t r = 0, g = 0, b = 0, a = 255;
    size_t p = 14, end = len - 8, i = 0;
    int run = 0;

    while (i < px_len) {
        if (run > 0) {
            run--;
        } else if (p < end) {
            uint8_t b1 = buf[p++];
            if (b1 == 0xFEu && p + 3 <= end) {
                r = buf[p++]; g = buf[p++]; b = buf[p++];
            } else if (b1 == 0xFFu && p + 4 <= end) {
                r = buf[p++]; g = buf[p++]; b = buf[p++]; a = buf[p++];
            } else if ((b1 & 0xC0u) == 0x00u) {
                int k = (b1 & 0x3Fu) * 4;
                r = idx[k]; g = idx[k + 1]; b = idx[k + 2]; a = idx[k + 3];
            } else if ((b1 & 0xC0u) == 0x40u) {
                r += (uint8_t)(((b1 >> 4) & 3) - 2);
                g += (uint8_t)(((b1 >> 2) & 3) - 2);
                b += (uint8_t)((b1 & 3) - 2);
            } else if ((b1 & 0xC0u) == 0x80u && p < end) {
                int vg = (int)(b1 & 0x3Fu) - 32;
                uint8_t b2 = buf[p++];
                r += (uint8_t)(vg - 8 + ((b2 >> 4) & 0x0Fu));
                g += (uint8_t)vg;
                b += (uint8_t)(vg - 8 + (b2 & 0x0Fu));
            } else if ((b1 & 0xC0u) == 0xC0u) {
                run = b1 & 0x3Fu;
            }
            int hidx = ((r * 3u + g * 5u + b * 7u + a * 11u) & 63u) * 4u;
            idx[hidx] = r; idx[hidx + 1] = g; idx[hidx + 2] = b; idx[hidx + 3] = a;
        } else {
            break;
        }
        out[i++] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
    }
    *ow = (int)w; *oh = (int)h; *oargb = out;
    return true;
}

static bool qoi_save_rgba8(const char *path, int w, int h, const uint8_t *rgba) {
    size_t px_len = (size_t)w * (size_t)h;
    size_t max_sz = 14 + px_len * 5u + 8u;
    uint8_t *out = (uint8_t *)malloc(max_sz);
    if (!out) return false;

    memcpy(out, "qoif", 4);
    out[4] = (uint8_t)(w >> 24); out[5] = (uint8_t)(w >> 16); out[6] = (uint8_t)(w >> 8); out[7] = (uint8_t)w;
    out[8] = (uint8_t)(h >> 24); out[9] = (uint8_t)(h >> 16); out[10] = (uint8_t)(h >> 8); out[11] = (uint8_t)h;
    out[12] = 4; out[13] = 0;

    uint8_t idx[64 * 4]; memset(idx, 0, sizeof(idx));
    uint8_t pr = 0, pg = 0, pb = 0, pa = 255;
    size_t p = 14; int run = 0;

    for (size_t i = 0; i < px_len; i++) {
        uint8_t r = rgba[i * 4], g = rgba[i * 4 + 1], b = rgba[i * 4 + 2], a = rgba[i * 4 + 3];
        if (r == pr && g == pg && b == pb && a == pa) {
            run++;
            if (run == 62 || i + 1 == px_len) { out[p++] = (uint8_t)(0xC0u | (run - 1)); run = 0; }
        } else {
            if (run > 0) { out[p++] = (uint8_t)(0xC0u | (run - 1)); run = 0; }
            int hp = ((r * 3u + g * 5u + b * 7u + a * 11u) & 63u) * 4u;
            if (idx[hp] == r && idx[hp + 1] == g && idx[hp + 2] == b && idx[hp + 3] == a) {
                out[p++] = (uint8_t)(hp / 4);
            } else {
                idx[hp] = r; idx[hp + 1] = g; idx[hp + 2] = b; idx[hp + 3] = a;
                if (a == pa) {
                    int dr = (int8_t)(r - pr), dg = (int8_t)(g - pg), db = (int8_t)(b - pb);
                    int vgr = dr - dg, vgb = db - dg;
                    if (dr > -3 && dr < 2 && dg > -3 && dg < 2 && db > -3 && db < 2) {
                        out[p++] = (uint8_t)(0x40u | ((dr + 2) << 4) | ((dg + 2) << 2) | (db + 2));
                    } else if (vgr > -9 && vgr < 8 && dg > -33 && dg < 32 && vgb > -9 && vgb < 8) {
                        out[p++] = (uint8_t)(0x80u | (dg + 32));
                        out[p++] = (uint8_t)(((vgr + 8) << 4) | (vgb + 8));
                    } else {
                        out[p++] = 0xFEu; out[p++] = r; out[p++] = g; out[p++] = b;
                    }
                } else {
                    out[p++] = 0xFFu; out[p++] = r; out[p++] = g; out[p++] = b; out[p++] = a;
                }
            }
            pr = r; pg = g; pb = b; pa = a;
        }
    }
    static const uint8_t eof[8] = {0,0,0,0,0,0,0,1};
    memcpy(out + p, eof, 8); p += 8;

    FILE *fp = fopen(path, "wb");
    bool ok = false;
    if (fp) {
        ok = (fwrite(out, 1, p, fp) == p);
        fclose(fp);
    }
    free(out);
    return ok;
}

static uint8_t *read_entire_small(const char *path, size_t max_cap, size_t *out_len) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    int64_t sz = ipo_seek(fd, 0, SEEK_END);
    if (sz <= 0 || (uint64_t)sz > max_cap) { close(fd); return NULL; }
    (void)ipo_seek(fd, 0, SEEK_SET);
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { close(fd); return NULL; }
    size_t got = 0;
    while (got < (size_t)sz) {
        int r = read(fd, buf + got, (size_t)sz - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    close(fd);
    if (got != (size_t)sz) { free(buf); return NULL; }
    *out_len = got;
    return buf;
}

static const char *sniff_img_fmt_name(const uint8_t *d, size_t n) {
    if (n >= 4 && d[0] == 0x89 && d[1] == 'P' && d[2] == 'N' && d[3] == 'G') return "PNG";
    if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF) return "JPEG";
    if (n >= 6 && memcmp(d, "GIF8", 4) == 0) return "GIF";
    if (n >= 2 && d[0] == 'B' && d[1] == 'M') return "BMP";
    if (n >= 12 && memcmp(d, "RIFF", 4) == 0 && memcmp(d + 8, "WEBP", 4) == 0) return "WebP";
    if (n >= 4 && memcmp(d, "qoif", 4) == 0) return "QOI";
    if (n >= 4 && memcmp(d, "8BPS", 4) == 0) return "PSD";
    if (n >= 10 && memcmp(d, "#?RADIANCE", 10) == 0) return "HDR";
    if (n >= 2 && d[0] == 'P' && (d[1] == '5' || d[1] == '6')) return "PNM";
    return "TGA/RAW";
}

bool ipo_img_load_mem(const uint8_t *buf, size_t len, ipo_imgf_t *out_f, ipo_img8_t *out_8) {
    if (!buf || len < 4) return false;
    int w = 0, h = 0, comp = 0;

    /* 1. QOI fast lossless RGBA */
    if (len >= 22 && memcmp(buf, "qoif", 4) == 0) {
        uint32_t *argb = NULL;
        if (!qoi_decode_rgba8(buf, len, &w, &h, &argb)) return false;
        if (out_f) {
            *out_f = ipo_imgf_create(w, h);
            if (out_f->rgba) {
                size_t n = (size_t)w * (size_t)h;
                for (size_t i = 0; i < n; i++) {
                    uint32_t p = argb[i];
                    out_f->rgba[i * 4 + 0] = (float)((p >> 16) & 0xFFu) / 255.0f;
                    out_f->rgba[i * 4 + 1] = (float)((p >>  8) & 0xFFu) / 255.0f;
                    out_f->rgba[i * 4 + 2] = (float)(p & 0xFFu) / 255.0f;
                    out_f->rgba[i * 4 + 3] = (float)((p >> 24) & 0xFFu) / 255.0f;
                }
            }
        }
        if (out_8) { out_8->w = w; out_8->h = h; out_8->argb = argb; }
        else free(argb);
        return true;
    }

    /* 2. WebP (VP8 / VP8L + ALPH alpha via Wuffs) */
    if (len >= 12 && memcmp(buf, "RIFF", 4) == 0 && memcmp(buf + 8, "WEBP", 4) == 0) {
        gsize stride = 0, blen = 0;
        guint8 *bgra = ns_image_wuffs_decode_to_bgra(buf, len, &w, &h, &stride, &blen);
        if (!bgra) return false;
        if (out_8) {
            out_8->w = w; out_8->h = h;
            out_8->argb = (uint32_t *)malloc((size_t)w * (size_t)h * sizeof(uint32_t));
            if (out_8->argb) {
                for (int y = 0; y < h; y++) {
                    memcpy(out_8->argb + (size_t)y * (size_t)w, bgra + (size_t)y * stride, (size_t)w * 4u);
                }
            }
        }
        if (out_f) {
            *out_f = ipo_imgf_create(w, h);
            if (out_f->rgba) {
                for (int y = 0; y < h; y++) {
                    const uint8_t *row = bgra + (size_t)y * stride;
                    float *dst = out_f->rgba + (size_t)y * (size_t)w * 4u;
                    for (int x = 0; x < w; x++) {
                        uint8_t b = row[x * 4 + 0], g = row[x * 4 + 1], r = row[x * 4 + 2], a = row[x * 4 + 3];
                        float fa = (float)a / 255.0f;
                        if (a > 0u && a < 255u) {
                            float inv = 1.0f / (float)a;
                            dst[x * 4 + 0] = (float)r * inv;
                            dst[x * 4 + 1] = (float)g * inv;
                            dst[x * 4 + 2] = (float)b * inv;
                        } else {
                            dst[x * 4 + 0] = (float)r / 255.0f;
                            dst[x * 4 + 1] = (float)g / 255.0f;
                            dst[x * 4 + 2] = (float)b / 255.0f;
                        }
                        dst[x * 4 + 3] = fa;
                    }
                }
            }
        }
        free(bgra);
        return true;
    }

    /* 3. Radiance HDR float RGBE -> native RGBA+ floats */
    if (stbi_is_hdr_from_memory(buf, (int)len)) {
        float *fp = stbi_loadf_from_memory(buf, (int)len, &w, &h, &comp, 4);
        if (!fp) return false;
        if (out_8) {
            out_8->w = w; out_8->h = h;
            out_8->argb = (uint32_t *)malloc((size_t)w * (size_t)h * sizeof(uint32_t));
            if (out_8->argb) {
                ipo_imgf_t tmp = { w, h, fp };
                ipo_imgf_to_argb8(&tmp, out_8->argb, 1.0f);
            }
        }
        if (out_f) { out_f->w = w; out_f->h = h; out_f->rgba = fp; }
        else stbi_image_free(fp);
        return true;
    }

    /* 4. 16-bit PNG/PSD when requesting high-precision float */
    if (out_f && stbi_is_16_bit_from_memory(buf, (int)len)) {
        stbi_us *p16 = stbi_load_16_from_memory(buf, (int)len, &w, &h, &comp, 4);
        if (p16) {
            *out_f = ipo_imgf_create(w, h);
            size_t n = (size_t)w * (size_t)h;
            if (out_f->rgba) {
                for (size_t i = 0; i < n * 4u; i++) out_f->rgba[i] = (float)p16[i] / 65535.0f;
            }
            if (out_8) {
                out_8->w = w; out_8->h = h;
                out_8->argb = (uint32_t *)malloc(n * sizeof(uint32_t));
                if (out_8->argb) {
                    for (size_t i = 0; i < n; i++) {
                        uint8_t r = (uint8_t)(p16[i * 4 + 0] >> 8);
                        uint8_t g = (uint8_t)(p16[i * 4 + 1] >> 8);
                        uint8_t b = (uint8_t)(p16[i * 4 + 2] >> 8);
                        uint8_t a = (uint8_t)(p16[i * 4 + 3] >> 8);
                        out_8->argb[i] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
                    }
                }
            }
            stbi_image_free(p16);
            return true;
        }
    }

    /* 5. Standard PNG / JPEG / BMP / TGA / GIF / PSD / PIC / PNM -> straight RGBA8 */
    stbi_uc *pix = stbi_load_from_memory(buf, (int)len, &w, &h, &comp, 4);
    if (!pix) return false;
    size_t n = (size_t)w * (size_t)h;
    if (out_f) {
        *out_f = ipo_imgf_create(w, h);
        if (out_f->rgba) {
            for (size_t i = 0; i < n * 4u; i++) out_f->rgba[i] = (float)pix[i] / 255.0f;
        }
    }
    if (out_8) {
        out_8->w = w; out_8->h = h;
        out_8->argb = (uint32_t *)malloc(n * sizeof(uint32_t));
        if (out_8->argb) {
            for (size_t i = 0; i < n; i++) {
                out_8->argb[i] = ((uint32_t)pix[i * 4 + 3] << 24) |
                                 ((uint32_t)pix[i * 4 + 0] << 16) |
                                 ((uint32_t)pix[i * 4 + 1] <<  8) |
                                  (uint32_t)pix[i * 4 + 2];
            }
        }
    }
    stbi_image_free(pix);
    return true;
}

bool ipo_img_load_file(const char *path, ipo_imgf_t *out_f, ipo_img8_t *out_8,
                       ipo_anim_t *out_anim, char *out_fmt_name, size_t fmt_cap) {
    if (!path || !path[0]) return false;
    size_t len = 0;
    uint8_t *buf = read_entire_small(path, 64u * 1024u * 1024u, &len);
    if (!buf) return false;

    if (out_fmt_name && fmt_cap > 0u) ui_strlcpy(out_fmt_name, sniff_img_fmt_name(buf, len), fmt_cap);

    if (out_anim) {
        memset(out_anim, 0, sizeof(*out_anim));
        if (len >= 6 && memcmp(buf, "GIF8", 4) == 0) {
            int *delays = NULL, x = 0, y = 0, z = 0, comp = 0;
            stbi_uc *gf = stbi_load_gif_from_memory(buf, (int)len, &delays, &x, &y, &z, &comp, 4);
            if (gf && z > 1) {
                out_anim->w = x; out_anim->h = y; out_anim->frame_count = z;
                out_anim->frames = (uint32_t **)calloc((size_t)z, sizeof(uint32_t *));
                out_anim->delays_ms = (int *)calloc((size_t)z, sizeof(int));
                size_t fpx = (size_t)x * (size_t)y;
                if (out_anim->frames && out_anim->delays_ms) {
                    for (int f = 0; f < z; f++) {
                        out_anim->delays_ms[f] = (delays && delays[f] > 0) ? delays[f] : 100;
                        out_anim->frames[f] = (uint32_t *)malloc(fpx * sizeof(uint32_t));
                        const uint8_t *sp = gf + (size_t)f * fpx * 4u;
                        for (size_t i = 0; i < fpx; i++) {
                            out_anim->frames[f][i] = ((uint32_t)sp[i * 4 + 3] << 24) |
                                                     ((uint32_t)sp[i * 4 + 0] << 16) |
                                                     ((uint32_t)sp[i * 4 + 1] <<  8) |
                                                      (uint32_t)sp[i * 4 + 2];
                        }
                    }
                    stbi_image_free(gf);
                    free(delays);
                    free(buf);
                    if (out_fmt_name && fmt_cap > 0u) ui_strlcpy(out_fmt_name, "GIF Anim", fmt_cap);
                    return true;
                }
                stbi_image_free(gf);
                free(delays);
                ipo_anim_free(out_anim);
            } else {
                if (gf) stbi_image_free(gf);
                free(delays);
            }
        } else if (len >= 8 && buf[0] == 0x89 && buf[1] == 'P' && buf[2] == 'N' && buf[3] == 'G') {
            int aw = 0, ah = 0;
            GArray *arr = ns_image_decode_wuffs_anim_to_pixels(buf, len, &aw, &ah);
            if (arr && arr->len > 1) {
                int fc = (int)arr->len;
                out_anim->w = aw; out_anim->h = ah; out_anim->frame_count = fc;
                out_anim->frames = (uint32_t **)calloc((size_t)fc, sizeof(uint32_t *));
                out_anim->delays_ms = (int *)calloc((size_t)fc, sizeof(int));
                for (int f = 0; f < fc; f++) {
                    ns_image_pixel_frame *pf = &g_array_index(arr, ns_image_pixel_frame, f);
                    out_anim->delays_ms[f] = pf->delay_ms > 0 ? pf->delay_ms : 100;
                    out_anim->frames[f] = (uint32_t *)malloc((size_t)aw * (size_t)ah * sizeof(uint32_t));
                    for (int yy = 0; yy < ah; yy++) {
                        memcpy(out_anim->frames[f] + (size_t)yy * (size_t)aw,
                               pf->pixels + (size_t)yy * pf->stride, (size_t)aw * 4u);
                    }
                }
                g_array_free(arr, TRUE);
                free(buf);
                if (out_fmt_name && fmt_cap > 0u) ui_strlcpy(out_fmt_name, "APNG", fmt_cap);
                return true;
            }
            if (arr) g_array_free(arr, TRUE);
        }
    }

    bool ok = ipo_img_load_mem(buf, len, out_f, out_8);
    free(buf);
    return ok;
}

typedef struct {
    uint8_t *buf;
    size_t   len;
    size_t   cap;
    bool     failed;
} jpg_mem_ctx_t;

static void jpg_mem_cb(void *ctx_ptr, void *data, int size) {
    jpg_mem_ctx_t *c = (jpg_mem_ctx_t *)ctx_ptr;
    if (!c || c->failed || !data || size <= 0) return;
    size_t need = c->len + (size_t)size;
    if (need > c->cap) {
        size_t ncap = c->cap > 0 ? c->cap * 2u : 16384u;
        while (ncap < need) ncap *= 2u;
        uint8_t *nb = (uint8_t *)realloc(c->buf, ncap);
        if (!nb) {
            c->failed = true;
            return;
        }
        c->buf = nb; c->cap = ncap;
    }
    memcpy(c->buf + c->len, data, (size_t)size);
    c->len += (size_t)size;
}

static bool write_buf_to_file(const char *path, const void *buf, size_t len) {
    if (!path || !buf || len == 0u) return false;
    FILE *fp = fopen(path, "wb");
    if (!fp) return false;
    const uint8_t *p = (const uint8_t *)buf;
    size_t off = 0u;
    while (off < len) {
        size_t chunk = len - off;
        if (chunk > 65536u) chunk = 65536u;
        size_t w = fwrite(p + off, 1u, chunk, fp);
        if (w == 0u) {
            fclose(fp);
            return false;
        }
        off += w;
    }
    return fclose(fp) == 0;
}

bool ipo_img_encode_jpg_argb(const uint32_t *argb, int w, int h, int quality,
                             uint8_t **out_data, size_t *out_len) {
    if (!argb || w <= 0 || h <= 0 || !out_data || !out_len) return false;
    size_t npx = (size_t)w * (size_t)h;
    uint8_t *rgb = (uint8_t *)malloc(npx * 3u);
    if (!rgb) return false;
    for (size_t i = 0; i < npx; i++) {
        uint32_t p = argb[i];
        rgb[i * 3 + 0] = (uint8_t)(p >> 16);
        rgb[i * 3 + 1] = (uint8_t)(p >> 8);
        rgb[i * 3 + 2] = (uint8_t)p;
    }
    jpg_mem_ctx_t ctx = { NULL, 0u, 0u, false };
    int rc = stbi_write_jpg_to_func(jpg_mem_cb, &ctx, w, h, 3, rgb, quality);
    free(rgb);
    if (rc == 0 || ctx.failed || !ctx.buf || ctx.len == 0u) {
        free(ctx.buf);
        return false;
    }
    *out_data = ctx.buf;
    *out_len = ctx.len;
    return true;
}

bool ipo_imgf_save_file(const char *path, const ipo_imgf_t *img, float exposure) {
    if (!path || !img || !img->rgba || img->w <= 0 || img->h <= 0) return false;
    const char *dot = strrchr(path, '.');
    if (dot && strcasecmp(dot, ".hdr") == 0) {
        size_t n = (size_t)img->w * (size_t)img->h * 4u;
        float *tmp = (float *)malloc(n * sizeof(float));
        if (!tmp) return false;
        float sc = (exposure > 0.0f) ? exposure : 1.0f;
        for (size_t i = 0; i < n; i += 4u) {
            tmp[i + 0] = img->rgba[i + 0] * sc;
            tmp[i + 1] = img->rgba[i + 1] * sc;
            tmp[i + 2] = img->rgba[i + 2] * sc;
            tmp[i + 3] = img->rgba[i + 3];
        }
        jpg_mem_ctx_t ctx = { NULL, 0u, 0u, false };
        int rc = stbi_write_hdr_to_func(jpg_mem_cb, &ctx, img->w, img->h, 4, tmp);
        free(tmp);
        bool ok = (rc != 0 && !ctx.failed && ctx.buf && ctx.len > 0u)
                      ? write_buf_to_file(path, ctx.buf, ctx.len)
                      : false;
        free(ctx.buf);
        return ok;
    }

    size_t npx = (size_t)img->w * (size_t)img->h;
    uint8_t *rgba = (uint8_t *)malloc(npx * 4u);
    if (!rgba) return false;
    float sc = (exposure > 0.0f) ? exposure : 1.0f;
    for (size_t i = 0; i < npx; i++) {
        rgba[i * 4 + 0] = f_to_u8(img->rgba[i * 4 + 0] * sc);
        rgba[i * 4 + 1] = f_to_u8(img->rgba[i * 4 + 1] * sc);
        rgba[i * 4 + 2] = f_to_u8(img->rgba[i * 4 + 2] * sc);
        rgba[i * 4 + 3] = f_to_u8(img->rgba[i * 4 + 3]);
    }

    bool ok = false;
    if (dot && strcasecmp(dot, ".qoi") == 0) {
        ok = qoi_save_rgba8(path, img->w, img->h, rgba);
    } else {
        jpg_mem_ctx_t ctx = { NULL, 0u, 0u, false };
        int rc = 0;
        if (dot && strcasecmp(dot, ".tga") == 0)
            rc = stbi_write_tga_to_func(jpg_mem_cb, &ctx, img->w, img->h, 4, rgba);
        else if (dot && strcasecmp(dot, ".bmp") == 0)
            rc = stbi_write_bmp_to_func(jpg_mem_cb, &ctx, img->w, img->h, 4, rgba);
        else if (dot && (strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".jpeg") == 0))
            rc = stbi_write_jpg_to_func(jpg_mem_cb, &ctx, img->w, img->h, 4, rgba, 92);
        else
            rc = stbi_write_png_to_func(jpg_mem_cb, &ctx, img->w, img->h, 4, rgba, img->w * 4);
        if (rc != 0 && !ctx.failed && ctx.buf && ctx.len > 0u) {
            ok = write_buf_to_file(path, ctx.buf, ctx.len);
        }
        free(ctx.buf);
    }

    free(rgba);
    return ok;
}

/* ============================================================================
 * Fast Zero-Divide LUT Viewport Scaler & Alpha Compositor
 * ============================================================================ */

void ipo_blit_argb_scaled(uint32_t *dst_fb, int dst_w, int dst_h,
                          int vx, int vy, int vw, int vh,
                          const uint32_t *src_argb, int sw, int sh,
                          bool has_alpha, int bg_mode, int checker_sz,
                          int pan_x, int pan_y, float zoom) {
    if (!dst_fb || !src_argb || sw <= 0 || sh <= 0 || vw <= 0 || vh <= 0) return;
    if (zoom <= 0.0f) {
        float zx = (float)vw / (float)sw, zy = (float)vh / (float)sh;
        zoom = (zx < zy) ? zx : zy;
        if (zoom < 0.02f) zoom = 0.02f;
    }

    int dw = (int)((float)sw * zoom + 0.5f);
    int dh = (int)((float)sh * zoom + 0.5f);
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    int ox = vx + (vw - dw) / 2 + pan_x;
    int oy = vy + (vh - dh) / 2 + pan_y;

    int x0 = (ox > vx) ? ox : vx; if (x0 < 0) x0 = 0;
    int y0 = (oy > vy) ? oy : vy; if (y0 < 0) y0 = 0;
    int x1 = (ox + dw < vx + vw) ? (ox + dw) : (vx + vw); if (x1 > dst_w) x1 = dst_w;
    int y1 = (oy + dh < vy + vh) ? (oy + dh) : (vy + vh); if (y1 > dst_h) y1 = dst_h;
    if (x0 >= x1 || y0 >= y1) return;

    int span_w = x1 - x0;
    int stack_lut[1024];
    int *xlut = (span_w <= 1024) ? stack_lut : (int *)malloc((size_t)span_w * sizeof(int));
    if (!xlut) return;

    uint32_t step_x = (uint32_t)(((uint64_t)sw << 16) / (uint32_t)dw);
    uint32_t cur_x = (uint32_t)(x0 - ox) * step_x;
    for (int i = 0; i < span_w; i++) {
        int sx = (int)(cur_x >> 16);
        if (sx >= sw) sx = sw - 1;
        xlut[i] = sx;
        cur_x += step_x;
    }

    if (checker_sz < 4) checker_sz = 12;
    uint32_t step_y = (uint32_t)(((uint64_t)sh << 16) / (uint32_t)dh);
    uint32_t cur_y = (uint32_t)(y0 - oy) * step_y;

    for (int py = y0; py < y1; py++) {
        int sy = (int)(cur_y >> 16);
        if (sy >= sh) sy = sh - 1;
        cur_y += step_y;

        const uint32_t *srow = src_argb + (size_t)sy * (size_t)sw;
        uint32_t *drow = dst_fb + (size_t)py * (size_t)dst_w + (size_t)x0;

        if (!has_alpha) {
            for (int i = 0; i < span_w; i++) drow[i] = srow[xlut[i]] | 0xFF000000u;
        } else {
            int cy = (py - vy) / checker_sz;
            for (int i = 0; i < span_w; i++) {
                uint32_t sp = srow[xlut[i]];
                uint8_t sa = (uint8_t)(sp >> 24);
                uint32_t bg = (bg_mode == IPO_BG_BLACK) ? 0xFF080A0Fu
                            : (bg_mode == IPO_BG_WHITE) ? 0xFFF8FAFCu
                            : (((((x0 + i - vx) / checker_sz) + cy) & 1) ? 0xFF282E38u : 0xFF3E4654u);
                if (sa == 0u) drow[i] = bg;
                else if (sa == 255u) drow[i] = sp | 0xFF000000u;
                else drow[i] = ui_blend_over(bg, (uint8_t)(sp >> 16), (uint8_t)(sp >> 8), (uint8_t)sp, sa);
            }
        }
    }

    if (xlut != stack_lut) free(xlut);
}

void ipo_blit_imgf_scaled(uint32_t *dst_fb, int dst_w, int dst_h,
                          int vx, int vy, int vw, int vh,
                          const ipo_imgf_t *src, float exposure, int bg_mode,
                          int pan_x, int pan_y, float zoom) {
    if (!dst_fb || !src || !src->rgba || src->w <= 0 || src->h <= 0 || vw <= 0 || vh <= 0) return;
    if (zoom <= 0.0f) {
        float zx = (float)vw / (float)src->w, zy = (float)vh / (float)src->h;
        zoom = (zx < zy) ? zx : zy;
        if (zoom < 0.02f) zoom = 0.02f;
    }

    int dw = (int)((float)src->w * zoom + 0.5f);
    int dh = (int)((float)src->h * zoom + 0.5f);
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    int ox = vx + (vw - dw) / 2 + pan_x;
    int oy = vy + (vh - dh) / 2 + pan_y;

    int x0 = (ox > vx) ? ox : vx; if (x0 < 0) x0 = 0;
    int y0 = (oy > vy) ? oy : vy; if (y0 < 0) y0 = 0;
    int x1 = (ox + dw < vx + vw) ? (ox + dw) : (vx + vw); if (x1 > dst_w) x1 = dst_w;
    int y1 = (oy + dh < vy + vh) ? (oy + dh) : (vy + vh); if (y1 > dst_h) y1 = dst_h;
    if (x0 >= x1 || y0 >= y1) return;

    float sc = (exposure > 0.0f) ? exposure : 1.0f;
    int span_w = x1 - x0;
    int stack_lut[1024];
    int *xlut = (span_w <= 1024) ? stack_lut : (int *)malloc((size_t)span_w * sizeof(int));
    if (!xlut) return;
    uint32_t step_x = (uint32_t)(((uint64_t)src->w << 16) / (uint32_t)dw);
    uint32_t cur_x = (uint32_t)(x0 - ox) * step_x;
    for (int i = 0; i < span_w; i++) {
        int sx = (int)(cur_x >> 16);
        if (sx >= src->w) sx = src->w - 1;
        xlut[i] = sx;
        cur_x += step_x;
    }

    uint32_t step_y = (uint32_t)(((uint64_t)src->h << 16) / (uint32_t)dh);
    uint32_t cur_y = (uint32_t)(y0 - oy) * step_y;
    for (int py = y0; py < y1; py++) {
        int sy = (int)(cur_y >> 16);
        if (sy >= src->h) sy = src->h - 1;
        cur_y += step_y;
        const float *srow = src->rgba + (size_t)sy * (size_t)src->w * 4u;
        uint32_t *drow = dst_fb + (size_t)py * (size_t)dst_w + (size_t)x0;
        int cy = (py - vy) / 12;
        for (int i = 0; i < span_w; i++) {
            const float *p = srow + (size_t)xlut[i] * 4u;
            uint32_t bg = (bg_mode == IPO_BG_BLACK) ? 0xFF080A0Fu
                        : (bg_mode == IPO_BG_WHITE) ? 0xFFF8FAFCu
                        : (((((x0 + i - vx) / 12) + cy) & 1) ? 0xFF282E38u : 0xFF3E4654u);
            drow[i] = ui_blend_over(bg, f_to_u8(p[0] * sc), f_to_u8(p[1] * sc), f_to_u8(p[2] * sc), f_to_u8(p[3]));
        }
    }
    if (xlut != stack_lut) free(xlut);
}
