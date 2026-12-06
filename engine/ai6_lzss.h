#ifndef AI6_LZSS_H
#define AI6_LZSS_H

#include <stddef.h>
#include <stdint.h>

/* Decompress AI6WIN standard 4KB-ring LZSS (ring init 0x00, write pos 0x0FEE).
 * ai6_lzss_decompress_ex stops cleanly when src is exhausted (matching AI6WIN.exe)
 * or dst_cap is reached, writing produced byte count to *out_written.
 * Returns 0 on success, -1 on invalid arguments or empty decode on non-empty input. */
int ai6_lzss_decompress_ex(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_cap,
                           size_t *out_written);

/* Strict variant requiring exact dst_len output bytes (for RMT/AX/fixed buffers).
 * Returns 0 on success, -1 on bounds/truncation error. */
int ai6_lzss_decompress(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len);

#endif /* AI6_LZSS_H */
