#ifndef AI6_LZSS_H
#define AI6_LZSS_H

#include <stddef.h>
#include <stdint.h>

/* Decompress AI6WIN standard 4KB-ring LZSS (ring init 0x00, write pos 0x0FEE).
 * Returns 0 on success, -1 on bounds error. */
int ai6_lzss_decompress(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len);

#endif /* AI6_LZSS_H */
