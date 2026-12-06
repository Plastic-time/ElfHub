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
    if (b0 >= 0xC2 && b0 <= 0xDF && *pos + 1 < len && (s[*pos + 1] & 0xC0) == 0x80) {
        uint32_t cp = ((uint32_t)(b0 & 0x1F) << 6) | (uint32_t)(s[*pos + 1] & 0x3F);
        *pos += 2;
        return cp;
    }
    if (b0 >= 0xE0 && b0 <= 0xEF && *pos + 2 < len &&
        (s[*pos + 1] & 0xC0) == 0x80 && (s[*pos + 2] & 0xC0) == 0x80) {
        uint32_t cp = ((uint32_t)(b0 & 0x0F) << 12) |
                      ((uint32_t)(s[*pos + 1] & 0x3F) << 6) |
                      (uint32_t)(s[*pos + 2] & 0x3F);
        if (cp >= 0x800u && !(cp >= 0xD800u && cp <= 0xDFFFu)) {
            *pos += 3;
            return cp;
        }
    }
    if (b0 >= 0xF0 && b0 <= 0xF4 && *pos + 3 < len &&
        (s[*pos + 1] & 0xC0) == 0x80 && (s[*pos + 2] & 0xC0) == 0x80 &&
        (s[*pos + 3] & 0xC0) == 0x80) {
        uint32_t cp = ((uint32_t)(b0 & 0x07) << 18) |
                      ((uint32_t)(s[*pos + 1] & 0x3F) << 12) |
                      ((uint32_t)(s[*pos + 2] & 0x3F) << 6) |
                      (uint32_t)(s[*pos + 3] & 0x3F);
        if (cp >= 0x10000u && cp <= 0x10FFFFu) {
            *pos += 4;
            return cp;
        }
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

static int is_strict_multibyte_utf8(const uint8_t *u, size_t len) {
    size_t i = 0;
    int mb_count = 0;
    while (i < len && u[i] != 0) {
        uint8_t b0 = u[i];
        if (b0 < 0x80) {
            i++;
        } else if (b0 >= 0xC2 && b0 <= 0xDF) {
            if (i + 1 >= len || (u[i + 1] & 0xC0) != 0x80) return 0;
            mb_count++;
            i += 2;
        } else if (b0 >= 0xE0 && b0 <= 0xEF) {
            if (i + 2 >= len || (u[i + 1] & 0xC0) != 0x80 || (u[i + 2] & 0xC0) != 0x80) return 0;
            uint32_t cp = ((uint32_t)(b0 & 0x0F) << 12) | ((uint32_t)(u[i + 1] & 0x3F) << 6) | (uint32_t)(u[i + 2] & 0x3F);
            if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) return 0;
            mb_count++;
            i += 3;
        } else if (b0 >= 0xF0 && b0 <= 0xF4) {
            if (i + 3 >= len || (u[i + 1] & 0xC0) != 0x80 || (u[i + 2] & 0xC0) != 0x80 || (u[i + 3] & 0xC0) != 0x80) return 0;
            uint32_t cp = ((uint32_t)(b0 & 0x07) << 18) | ((uint32_t)(u[i + 1] & 0x3F) << 12) |
                          ((uint32_t)(u[i + 2] & 0x3F) << 6) | (uint32_t)(u[i + 3] & 0x3F);
            if (cp < 0x10000 || cp > 0x10FFFF) return 0;
            mb_count++;
            i += 4;
        } else {
            return 0;
        }
    }
    return mb_count > 0;
}

Ai6Encoding ai6_detect_text_encoding(const char *s, size_t len, Ai6Encoding default_enc) {
    if (!s || len == 0 || default_enc == AI6_ENC_UTF8) return default_enc;
    const uint8_t *u = (const uint8_t *)s;

    /* Clamp len at first NUL */
    size_t n = 0;
    while (n < len && u[n] != 0) n++;
    if (n == 0) return default_enc;

    /* Pass 1: inspect GBK (CP936) structure */
    int gb2312_pairs = 0;
    int gbk_ext_pairs = 0;
    int invalid_936 = 0;
    int non_ascii = 0;
    for (size_t i = 0; i < n; ) {
        uint8_t b0 = u[i];
        if (b0 < 0x80) {
            i++;
        } else if (b0 >= 0x81 && b0 <= 0xFE && i + 1 < n && u[i + 1] >= 0x40 && u[i + 1] <= 0xFE) {
            non_ascii++;
            uint8_t b1 = u[i + 1];
            uint16_t cp = k_cp936_double[b0 - 0x81][b1 - 0x40];
            if (!cp) invalid_936++;
            else if (b0 >= 0xA1 && b0 <= 0xF7 && b1 >= 0xA1 && b1 <= 0xFE) gb2312_pairs++;
            else gbk_ext_pairs++;
            i += 2;
        } else {
            non_ascii++;
            invalid_936++;
            i++;
        }
    }

    /* Pass 2: inspect Shift-JIS (CP932) structure */
    int sj_kana = 0;
    int sj_mb = 0;
    int sj_hw_kana = 0;
    int invalid_932 = 0;
    for (size_t i = 0; i < n; ) {
        uint8_t b0 = u[i];
        if (b0 < 0x80) {
            i++;
        } else if (b0 >= 0xA1 && b0 <= 0xDF) {
            sj_hw_kana++;
            i++;
        } else if (((b0 >= 0x81 && b0 <= 0x9F) || (b0 >= 0xE0 && b0 <= 0xFC)) &&
                   i + 1 < n && u[i + 1] >= 0x40 && u[i + 1] <= 0xFC && u[i + 1] != 0x7F) {
            uint8_t b1 = u[i + 1];
            int row = (b0 <= 0x9F) ? (b0 - 0x81) : (31 + (b0 - 0xE0));
            uint16_t cp = k_cp932_double[row][b1 - 0x40];
            if (!cp) {
                invalid_932++;
            } else {
                sj_mb++;
                if ((b0 == 0x82 && b1 >= 0x9F && b1 <= 0xF1) ||
                    (b0 == 0x83 && b1 >= 0x40 && b1 <= 0x96)) {
                    sj_kana++;
                }
            }
            i += 2;
        } else {
            invalid_932++;
            i++;
        }
    }

    if (default_enc == AI6_ENC_CP936) {
        /* Rescue untranslated Japanese Shift-JIS lines/choices inside GBK-patched scripts */
        if (gb2312_pairs == 0 && invalid_932 == 0 && sj_hw_kana == 0 &&
            (sj_kana >= 2 || (sj_kana >= 1 && sj_mb >= 2))) {
            return AI6_ENC_CP932;
        }
        return AI6_ENC_CP936;
    }

    if (default_enc == AI6_ENC_CP932) {
        /* Keep CP932 by default (including pure-kanji .3dm labels like 玄関 / 書斎 / 風呂場);
         * only switch to UTF-8 or CP936 when bytes clearly belong to a translated .3dm asset. */
        if (invalid_932 > 0) {
            if (is_strict_multibyte_utf8(u, n)) return AI6_ENC_UTF8;
            if (invalid_936 == 0 && gb2312_pairs > 0) return AI6_ENC_CP936;
        } else if (gb2312_pairs > 0 && sj_kana == 0 && sj_hw_kana > 0 && invalid_936 == 0) {
            return AI6_ENC_CP936;
        }
        return AI6_ENC_CP932;
    }

    if (default_enc == AI6_ENC_AUTO) {
        if (non_ascii == 0) return AI6_ENC_UTF8;

        int score_utf8 = -10000;
        if (is_strict_multibyte_utf8(u, n)) {
            int utf8_cjk = 0, utf8_mb = 0;
            size_t p = 0;
            while (p < n) {
                uint32_t cp = decode_utf8(u, n, &p);
                if (cp >= 0x80u) {
                    utf8_mb++;
                    if ((cp >= 0x3000u && cp <= 0x9FFFu) ||
                        (cp >= 0xFF00u && cp <= 0xFFEFu) ||
                        (cp >= 0x2000u && cp <= 0x206Fu)) {
                        utf8_cjk++;
                    }
                }
            }
            score_utf8 = utf8_cjk * 6 + utf8_mb * 2;
        }

        int score_936 = gb2312_pairs * 4 + gbk_ext_pairs * 1 - invalid_936 * 10;
        int score_932 = sj_kana * 6 + sj_mb * 2 - invalid_932 * 10;
        if (sj_hw_kana > 0 && gb2312_pairs == 0 && invalid_932 == 0) {
            score_932 += sj_hw_kana;
        }

        if (score_utf8 >= score_936 && score_utf8 >= score_932) return AI6_ENC_UTF8;
        if (score_932 > score_936) return AI6_ENC_CP932;
        return AI6_ENC_CP936;
    }

    return default_enc;
}
