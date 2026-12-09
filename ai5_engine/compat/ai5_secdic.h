#ifndef AI5_COMPAT_SECDIC_H
#define AI5_COMPAT_SECDIC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Native loader and runtime translator for dwing's encrypted `mes_chs.bin`
 * (CSecDic) dictionary used by AI5CHS.DLL (e.g. YU-NO Chinese patch).
 *
 * Format: packed sequence of entries (no header), sorted by 16-byte lookup key:
 *   [0..15]  : 4 x uint32_t LE lookup key = SHA256_LE32(utf8_key)[0..15] ^ [16..31]
 *   [16..19] : int32_t LE plain_len (UTF-8 byte length of translated text)
 *   [20..]   : ((plain_len + 3) & ~3) bytes encrypted with AES-128 CFB-128
 *              using key = SHA256_LE32[16..31], IV = SHA256_LE32[0..15].
 *
 * Lookup first tries `utf8(sjis) + "//" + 32 uppercase hex bytes starting at NUL`,
 * then falls back to plain `utf8(sjis)`.
 */

bool ai5_secdic_load(const char *path);
void ai5_secdic_fini(void);
bool ai5_secdic_is_active(void);
size_t ai5_secdic_entry_count(void);

/*
 * Translate a raw CP932 (Shift-JIS) script string located at `code_base + str_off`
 * of length `str_len` bytes within a script buffer of `code_limit` bytes.
 *
 * Writes NUL-terminated UTF-8 text into `out_buf` (up to `out_cap - 1` bytes)
 * and returns true on dictionary hit, or returns false on miss.
 */
bool ai5_secdic_translate_sjis(const uint8_t *code_base, size_t code_limit,
		size_t str_off, size_t str_len, char *out_buf, size_t out_cap);

#endif /* AI5_COMPAT_SECDIC_H */
