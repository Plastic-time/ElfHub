#include "ai6_lzss.h"
#include <string.h>

int ai6_lzss_decompress(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len) {
    if (!src || !dst) return -1;
    uint8_t ring[4096];
    memset(ring, 0, sizeof(ring));
    unsigned r = 0x0FEE;
    size_t si = 0, di = 0;
    unsigned flags = 0;

    while (di < dst_len) {
        flags >>= 1;
        if ((flags & 0x100u) == 0) {
            if (si >= src_len) return -1;
            flags = (unsigned)src[si++] | 0xFF00u;
        }
        if (flags & 1u) {
            if (si >= src_len) return -1;
            uint8_t c = src[si++];
            dst[di++] = c;
            ring[r] = c;
            r = (r + 1u) & 0xFFFu;
        } else {
            if (si + 1 >= src_len) return -1;
            unsigned lo = src[si++];
            unsigned hi = src[si++];
            unsigned pos = lo | ((hi & 0xF0u) << 4);
            unsigned count = (hi & 0x0Fu) + 3u;
            for (unsigned k = 0; k < count && di < dst_len; k++) {
                uint8_t c = ring[(pos + k) & 0xFFFu];
                dst[di++] = c;
                ring[r] = c;
                r = (r + 1u) & 0xFFFu;
            }
        }
    }
    return 0;
}
