#include "ai6_encoding.h"
#include "ai6_codepages.h"

static uint32_t decode_cp932(const uint8_t *s, size_t len, size_t *pos) {
    uint8_t b0 = s[*pos];
    if (b0 < 0x80) { (*pos)++; return b0; }
    if (b0 >= 0xA1 && b0 <= 0xDF) { (*pos)++; return k_cp932_single[b0]; }
    int row = -1;
    if (b0 >= 0x81 && b0 <= 0x9F) row = b0 - 0x81;
    else if (b0 >= 0xE0 && b0 <= 0xFC) row = 31 + (b0 - 0xE0);
    if (row >= 0 && *pos + 1 < len) {
        uint8_t b1 = s[*pos + 1];
        if (b1 >= 0x40 && b1 <= 0xFC) {
            uint16_t cp = k_cp932_double[row][b1 - 0x40];
            if (cp) { *pos += 2; return cp; }
        }
    }
    (*pos)++;
    return 0xFFFD;
}

static uint32_t decode_cp936(const uint8_t *s, size_t len, size_t *pos) {
    uint8_t b0 = s[*pos];
    if (b0 < 0x80) { (*pos)++; return b0; }
    if (b0 >= 0x81 && b0 <= 0xFE && *pos + 1 < len) {
        uint8_t b1 = s[*pos + 1];
        if (b1 >= 0x40 && b1 <= 0xFE) {
            uint16_t cp = k_cp936_double[b0 - 0x81][b1 - 0x40];
            if (cp) { *pos += 2; return cp; }
        }
    }
    /* Fallback to CP932 halfwidth/double-byte if a Japanese glyph remains in a CN script */
    size_t tmp = *pos;
    uint32_t jp = decode_cp932(s, len, &tmp);
    if (jp != 0xFFFD) { *pos = tmp; return jp; }
    (*pos)++;
    return 0xFFFD;
}

static uint32_t decode_utf8(const uint8_t *s, size_t len, size_t *pos) {
    uint8_t b0 = s[*pos];
    if (b0 < 0x80) { (*pos)++; return b0; }
    if ((b0 & 0xE0) == 0xC0 && *pos + 1 < len) {
        uint32_t cp = ((uint32_t)(b0 & 0x1F) << 6) | (s[*pos + 1] & 0x3F);
        *pos += 2; return cp;
    }
    if ((b0 & 0xF0) == 0xE0 && *pos + 2 < len) {
        uint32_t cp = ((uint32_t)(b0 & 0x0F) << 12) | ((uint32_t)(s[*pos + 1] & 0x3F) << 6) | (s[*pos + 2] & 0x3F);
        *pos += 3; return cp;
    }
    if ((b0 & 0xF8) == 0xF0 && *pos + 3 < len) {
        uint32_t cp = ((uint32_t)(b0 & 0x07) << 18) | ((uint32_t)(s[*pos + 1] & 0x3F) << 12) |
                      ((uint32_t)(s[*pos + 2] & 0x3F) << 6) | (s[*pos + 3] & 0x3F);
        *pos += 4; return cp;
    }
    (*pos)++;
    return 0xFFFD;
}

uint32_t ai6_decode_next(const char *s, size_t len, size_t *pos, Ai6Encoding enc) {
    if (!s || !pos || *pos >= len) return 0;
    const uint8_t *u = (const uint8_t *)s;
    if (u[*pos] == 0) return 0;
    if (enc == AI6_ENC_UTF8) return decode_utf8(u, len, pos);
    if (enc == AI6_ENC_CP932) return decode_cp932(u, len, pos);
    return decode_cp936(u, len, pos);
}

size_t ai6_to_utf8(const char *src, size_t src_len, Ai6Encoding enc, char *dst, size_t dst_cap) {
    if (!dst || dst_cap == 0) return 0;
    size_t pos = 0, out = 0;
    while (pos < src_len) {
        uint32_t cp = ai6_decode_next(src, src_len, &pos, enc);
        if (cp == 0) break;
        if (cp < 0x80) {
            if (out + 1 >= dst_cap) break;
            dst[out++] = (char)cp;
        } else if (cp < 0x800) {
            if (out + 2 >= dst_cap) break;
            dst[out++] = (char)(0xC0 | (cp >> 6));
            dst[out++] = (char)(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            if (out + 3 >= dst_cap) break;
            dst[out++] = (char)(0xE0 | (cp >> 12));
            dst[out++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            dst[out++] = (char)(0x80 | (cp & 0x3F));
        } else {
            if (out + 4 >= dst_cap) break;
            dst[out++] = (char)(0xF0 | (cp >> 18));
            dst[out++] = (char)(0x80 | ((cp >> 12) & 0x3F));
            dst[out++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            dst[out++] = (char)(0x80 | (cp & 0x3F));
        }
    }
    dst[out] = 0;
    return out;
}
