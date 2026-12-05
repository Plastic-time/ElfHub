#include "ai6_rmt.h"
#include "ai6_lzss.h"
#include <stdlib.h>
#include <string.h>

static int32_t le32s(const uint8_t *p) {
    return (int32_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                     ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24));
}

void ai6_image_free(Ai6Image *img) {
    if (!img) return;
    free(img->bgra);
    memset(img, 0, sizeof(*img));
}

int ai6_image_alloc(Ai6Image *img, int w, int h) {
    ai6_image_free(img);
    if (w <= 0 || h <= 0 || w > 8192 || h > 8192) return -1;
    img->bgra = (uint8_t *)calloc((size_t)w * (size_t)h, 4);
    if (!img->bgra) return -1;
    img->w = w;
    img->h = h;
    return 0;
}

void ai6_image_fill(Ai6Image *img, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (!img || !img->bgra) return;
    size_t n = (size_t)img->w * (size_t)img->h;
    uint8_t *p = img->bgra;
    for (size_t i = 0; i < n; i++) {
        p[0] = b; p[1] = g; p[2] = r; p[3] = a;
        p += 4;
    }
}

static uint16_t le16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t le32u(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int decode_akb(const uint8_t *data, size_t size, Ai6Image *out, int is_plus) {
    size_t hdr_size = is_plus ? 64u : 32u;
    if (size < hdr_size) return -1;
    int w = (int)le16(data + 4);
    int h = (int)le16(data + 6);
    uint32_t flags = le32u(data + 8);
    uint8_t fill_b = data[12], fill_g = data[13], fill_r = data[14], fill_a = data[15];
    int32_t left   = le32s(data + 16);
    int32_t top    = le32s(data + 20);
    int32_t right  = le32s(data + 24);
    int32_t bottom = le32s(data + 28);
    if (w <= 0 || h <= 0 || w > 8192 || h > 8192) return -1;

    int bpp = (flags & 0x40000000u) ? 3 : 4;
    if (ai6_image_alloc(out, w, h) != 0) return -1;
    uint8_t bg_a = is_plus ? 0 : ((bpp == 3) ? 255 : fill_a);
    ai6_image_fill(out, fill_r, fill_g, fill_b, bg_a);
    out->x = 0;
    out->y = 0;

    /* Validate bounds before subtracting to avoid signed overflow */
    if (left < 0 || top < 0 || right > w || bottom > h || left >= right || top >= bottom) {
        return 0; /* solid-fill or empty-rect AKB */
    }
    int iw = (int)(right - left);
    int ih = (int)(bottom - top);
    size_t istride = (size_t)iw * (size_t)bpp;
    size_t raw_size = istride * (size_t)ih;
    uint8_t *raw = (uint8_t *)malloc(raw_size);
    if (!raw) { ai6_image_free(out); return -1; }
    if (ai6_lzss_decompress(data + hdr_size, size - hdr_size, raw, raw_size) != 0) {
        free(raw);
        ai6_image_free(out);
        return -1;
    }
    for (size_t i = (size_t)bpp; i < istride; i++) raw[i] = (uint8_t)(raw[i] + raw[i - (size_t)bpp]);
    for (int row = 1; row < ih; row++) {
        uint8_t *cur = raw + (size_t)row * istride;
        const uint8_t *prev = cur - istride;
        for (size_t i = 0; i < istride; i++) cur[i] = (uint8_t)(cur[i] + prev[i]);
    }
    for (int row = 0; row < ih; row++) {
        const uint8_t *sp = raw + (size_t)(ih - 1 - row) * istride;
        uint8_t *dp = out->bgra + ((size_t)(top + row) * (size_t)w + (size_t)left) * 4u;
        for (int col = 0; col < iw; col++, dp += 4, sp += bpp) {
            dp[0] = sp[0];
            dp[1] = sp[1];
            dp[2] = sp[2];
            if (bpp == 4) {
                dp[3] = sp[3];
            } else if (is_plus && sp[0] == 0x00 && sp[1] == 0xFF && sp[2] == 0x00) {
                dp[3] = 0; /* AKB+ delta chroma-key unchanged pixel */
            } else {
                dp[3] = 255;
            }
        }
    }
    free(raw);
    return 0;
}

int ai6_rmt_decode(const uint8_t *data, size_t size, Ai6Image *out) {
    memset(out, 0, sizeof(*out));
    if (!data || size < 20) return -1;
    if (memcmp(data, "AKB ", 4) == 0) return decode_akb(data, size, out, 0);
    if (memcmp(data, "AKB+", 4) == 0) return decode_akb(data, size, out, 1);
    if (memcmp(data, "RMT", 3) != 0 || (data[3] != ' ' && data[3] != '\0')) return -1;
    int32_t x = le32s(data + 4);
    int32_t y = le32s(data + 8);
    int32_t w = le32s(data + 12);
    int32_t h = le32s(data + 16);
    if (w <= 0 || h <= 0 || w > 8192 || h > 8192) return -1;

    size_t stride = (size_t)w * 4u;
    size_t raw_size = stride * (size_t)h;
    uint8_t *raw = (uint8_t *)malloc(raw_size);
    if (!raw) return -1;

    if (ai6_lzss_decompress(data + 20, size - 20, raw, raw_size) != 0) {
        free(raw);
        return -1;
    }

    /* First row: horizontal delta from previous pixel. Remaining rows: vertical delta from previous row. */
    for (size_t i = 4; i < stride; i++) {
        raw[i] = (uint8_t)(raw[i] + raw[i - 4]);
    }
    for (int32_t row = 1; row < h; row++) {
        uint8_t *cur = raw + (size_t)row * stride;
        const uint8_t *prev = cur - stride;
        for (size_t i = 0; i < stride; i++) {
            cur[i] = (uint8_t)(cur[i] + prev[i]);
        }
    }

    /* Vertically flip into top-down BGRA in-place with a single row buffer */
    if (h > 1) {
        uint8_t *tmp_row = (uint8_t *)malloc(stride);
        if (!tmp_row) { free(raw); return -1; }
        for (int32_t row = 0; row < h / 2; row++) {
            uint8_t *top_p = raw + (size_t)row * stride;
            uint8_t *bot_p = raw + (size_t)(h - 1 - row) * stride;
            memcpy(tmp_row, top_p, stride);
            memcpy(top_p, bot_p, stride);
            memcpy(bot_p, tmp_row, stride);
        }
        free(tmp_row);
    }

    out->x = x;
    out->y = y;
    out->w = w;
    out->h = h;
    out->bgra = raw;
    return 0;
}

void ai6_image_blit(Ai6Image *dst, int dx, int dy, const Ai6Image *src,
                    int sx, int sy, int sw, int sh, int use_alpha, uint8_t opacity) {
    if (!dst || !dst->bgra || !src || !src->bgra || opacity == 0) return;
    if (sw <= 0) sw = src->w;
    if (sh <= 0) sh = src->h;

    if (sx < 0) { dx -= sx; sw += sx; sx = 0; }
    if (sy < 0) { dy -= sy; sh += sy; sy = 0; }
    if (dx < 0) { sx -= dx; sw += dx; dx = 0; }
    if (dy < 0) { sy -= dy; sh += dy; dy = 0; }
    if (sx + sw > src->w) sw = src->w - sx;
    if (sy + sh > src->h) sh = src->h - sy;
    if (dx + sw > dst->w) sw = dst->w - dx;
    if (dy + sh > dst->h) sh = dst->h - dy;
    if (sw <= 0 || sh <= 0) return;

    int rev_rows = (src == dst && dy > sy);
    int rev_cols = (src == dst && dy == sy && dx > sx);
    int r_start  = rev_rows ? (sh - 1) : 0;
    int r_end    = rev_rows ? -1 : sh;
    int r_step   = rev_rows ? -1 : 1;

    for (int row = r_start; row != r_end; row += r_step) {
        uint8_t *dp = dst->bgra + ((size_t)(dy + row) * (size_t)dst->w + (size_t)dx) * 4u;
        const uint8_t *sp = src->bgra + ((size_t)(sy + row) * (size_t)src->w + (size_t)sx) * 4u;
        if (!use_alpha && opacity == 255) {
            memmove(dp, sp, (size_t)sw * 4u);
        } else if (rev_cols) {
            for (int col = sw - 1; col >= 0; col--) {
                uint8_t *d = dp + (size_t)col * 4u;
                const uint8_t *s = sp + (size_t)col * 4u;
                unsigned a = use_alpha ? ((unsigned)s[3] * opacity + 127u) / 255u : opacity;
                if (a == 0) continue;
                if (a == 255) {
                    d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = 255;
                } else {
                    unsigned inv = 255u - a;
                    d[0] = (uint8_t)((s[0] * a + d[0] * inv + 127u) / 255u);
                    d[1] = (uint8_t)((s[1] * a + d[1] * inv + 127u) / 255u);
                    d[2] = (uint8_t)((s[2] * a + d[2] * inv + 127u) / 255u);
                    d[3] = 255;
                }
            }
        } else {
            for (int col = 0; col < sw; col++, dp += 4, sp += 4) {
                unsigned a = use_alpha ? ((unsigned)sp[3] * opacity + 127u) / 255u : opacity;
                if (a == 0) continue;
                if (a == 255) {
                    dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2]; dp[3] = 255;
                } else {
                    unsigned inv = 255u - a;
                    dp[0] = (uint8_t)((sp[0] * a + dp[0] * inv + 127u) / 255u);
                    dp[1] = (uint8_t)((sp[1] * a + dp[1] * inv + 127u) / 255u);
                    dp[2] = (uint8_t)((sp[2] * a + dp[2] * inv + 127u) / 255u);
                    dp[3] = 255;
                }
            }
        }
    }
}
