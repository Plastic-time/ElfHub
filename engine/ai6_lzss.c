#include "ai6_lzss.h"
#include <string.h>

int ai6_lzss_decompress_ex(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_cap,
                           size_t *out_written) {
    if (out_written) *out_written = 0;
    if (!src || !dst) return -1;
    if (dst_cap == 0 || src_len == 0) return 0;

    uint8_t ring[4096];
    memset(ring, 0, sizeof(ring));
    unsigned r = 0x0FEE;
    size_t si = 0, di = 0;
    unsigned flags = 0;

    /* Match AI6WIN.exe (0x459bf0): stop cleanly when input stream ends or dst_cap is reached */
    while (di < dst_cap && si < src_len) {
        flags >>= 1;
        if ((flags & 0x100u) == 0) {
            if (si >= src_len) break;
            flags = (unsigned)src[si++] | 0xFF00u;
        }
        if (flags & 1u) {
            if (si >= src_len) break;
            uint8_t c = src[si++];
            dst[di++] = c;
            ring[r] = c;
            r = (r + 1u) & 0xFFFu;
        } else {
            if (si + 1 >= src_len) break;
            unsigned lo = src[si++];
            unsigned hi = src[si++];
            unsigned pos = lo | ((hi & 0xF0u) << 4);
            unsigned count = (hi & 0x0Fu) + 3u;
            for (unsigned k = 0; k < count && di < dst_cap; k++) {
                uint8_t c = ring[(pos + k) & 0xFFFu];
                dst[di++] = c;
                ring[r] = c;
                r = (r + 1u) & 0xFFFu;
            }
        }
    }
    if (out_written) *out_written = di;
    return (di > 0) ? 0 : -1;
}

int ai6_lzss_decompress(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len) {
    if (!src || !dst) return -1;
    if (dst_len == 0) return 0;
    size_t written = 0;
    if (ai6_lzss_decompress_ex(src, src_len, dst, dst_len, &written) != 0) return -1;
    return (written == dst_len) ? 0 : -1;
}
