#ifndef AI6_ENCODING_H
#define AI6_ENCODING_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    AI6_ENC_AUTO = 0,
    AI6_ENC_CP936 = 1, /* GBK (织空汉化组) */
    AI6_ENC_CP932 = 2, /* Shift-JIS (Japanese original) */
    AI6_ENC_UTF8  = 3
} Ai6Encoding;

/* Decode next character from s[0..len), advance *pos, return Unicode codepoint (0 at NUL/EOF). */
uint32_t ai6_decode_next(const char *s, size_t len, size_t *pos, Ai6Encoding enc);

/* Convert whole string from enc into UTF-8 buffer (always NUL-terminated). Returns bytes written. */
size_t ai6_to_utf8(const char *src, size_t src_len, Ai6Encoding enc, char *dst, size_t dst_cap);

/* Per-string encoding heuristic for mixed CP932/CP936 assets (e.g. untranslated .3dm map labels
 * or untranslated Japanese lines/choices inside a GBK-patched game). */
Ai6Encoding ai6_detect_text_encoding(const char *s, size_t len, Ai6Encoding default_enc);

#endif /* AI6_ENCODING_H */
