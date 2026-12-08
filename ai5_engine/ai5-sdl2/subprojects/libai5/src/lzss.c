/* Copyright (C) 2023 Nunuhara Cabbage <nunuhara@haniwa.technology>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, see <http://gnu.org/licenses/>.
 */

#include <stdlib.h>

#include "nulib.h"
#include "nulib/buffer.h"
#include "ai5/lzss.h"

#define FRAME_SIZE 0x1000
#define FRAME_MASK (FRAME_SIZE - 1)

uint8_t *lzss_decompress_with_limit(uint8_t *input, size_t input_size, size_t *output_size)
{
	const size_t max_output = 64u * 1024u * 1024u;
	uint8_t frame[FRAME_SIZE] = {0};
	unsigned frame_pos = 0xfee;

	struct buffer in;
	buffer_init(&in, input, input_size);

	struct buffer out;
	size_t limit = *output_size;
	if (!limit) {
		buffer_init(&out, NULL, 0);
		limit = max_output;
	} else {
		if (limit > max_output)
			limit = max_output;
		buffer_init(&out, xmalloc(limit), limit);
	}

	while (!buffer_end(&in)) {
		if (unlikely(out.index >= limit))
			break;
		size_t need = min((size_t)(18 * 8), limit - out.index);
		buffer_reserve(&out, need);
		uint8_t ctl = buffer_read_u8_uc(&in);
		for (unsigned bit = 1; bit != 0x100; bit <<= 1) {
			if (unlikely(out.index >= limit))
				break;
			if (ctl & bit) {
				if (unlikely(buffer_remaining(&in) < 1))
					break;
				uint8_t b = buffer_read_u8_uc(&in);
				frame[frame_pos++ & FRAME_MASK] = b;
				buffer_write_u8_uc(&out, b);
			} else {
				if (unlikely(buffer_remaining(&in) < 2))
					break;
				uint8_t lo = buffer_read_u8_uc(&in);
				uint8_t hi = buffer_read_u8_uc(&in);
				uint16_t offset = ((hi & 0xf0) << 4) | lo;
				for (int count = 3 + (hi & 0xf); count != 0; --count) {
					if (unlikely(out.index >= limit))
						break;
					uint8_t v = frame[offset++ & FRAME_MASK];
					frame[frame_pos++ & FRAME_MASK] = v;
					buffer_write_u8_uc(&out, v);
				}
			}
		}
	}
	*output_size = out.index;
	return out.buf;
}

uint8_t *lzss_decompress(uint8_t *input, size_t input_size, size_t *output_size)
{
	*output_size = 0;
	return lzss_decompress_with_limit(input, input_size, output_size);
}

uint8_t *lzss_compress(uint8_t *input, size_t input_size, size_t *output_size)
{
	struct buffer in;
	buffer_init(&in, input, input_size);

	struct buffer out;
	buffer_init(&out, NULL, 0);

	// TODO: write a proper implementation that actually compresses the data
	//       (this implementation inflates the size by 12.5%).
	while (!buffer_end(&in)) {
		// write control byte
		int rem = buffer_remaining(&in);
		if (rem < 8)
			buffer_write_u8(&out, (1 << rem) - 1);
		else
			buffer_write_u8(&out, 0xff);

		// write data
		int count = min(rem, 8);
		for (int i = 0; i < count; i++) {
			buffer_write_u8(&out, buffer_read_u8(&in));
		}
	}

	*output_size = out.index;
	return out.buf;
}

/*
 * "Bitwise" LZSS (data is not byte-aligned).
 * Fast 64-bit MSB-aligned bit reservoir with O(1) remaining-bits check and
 * hoisted output reservation outside the match-copy loop.
 */
uint8_t *lzss_bw_decompress(uint8_t *input, size_t input_size, size_t *output_size)
{
	const size_t max_output = 64u * 1024u * 1024u;
	uint8_t frame[FRAME_SIZE] = {0};
	unsigned frame_pos = 1;

	size_t init_cap = (input_size <= max_output / 2u) ? (input_size * 2u) : max_output;
	if (init_cap < 256u)
		init_cap = 256u;
	struct buffer out;
	buffer_init(&out, xmalloc(init_cap), init_cap);

	const uint8_t *in_p = input;
	const uint8_t *in_end = input ? (input + input_size) : NULL;
	uint64_t bitbuf = 0; /* valid bits live in top `bitcnt` bits of bitbuf */
	unsigned bitcnt = 0;

	while (out.index < max_output) {
		/* Max bits consumed by one token is 1 + 12 + 4 = 17 bits.
		 * Refilling whenever bitcnt < 17 guarantees either bitcnt >= 57
		 * or all remaining input bits are already in bitbuf (exact bitcnt). */
		if (bitcnt < 17u && in_p < in_end) {
			do {
				bitbuf |= (uint64_t)(*in_p++) << (56u - bitcnt);
				bitcnt += 8u;
			} while (bitcnt <= 56u && in_p < in_end);
		}
		if (bitcnt < 1u)
			break;

		unsigned flag = (unsigned)(bitbuf >> 63);
		bitbuf <<= 1;
		bitcnt -= 1u;

		if (flag) {
			if (bitcnt < 8u)
				break;
			uint8_t c = (uint8_t)(bitbuf >> 56);
			bitbuf <<= 8;
			bitcnt -= 8u;
			frame[frame_pos++ & FRAME_MASK] = c;
			buffer_reserve(&out, 1);
			buffer_write_u8_uc(&out, c);
		} else {
			if (bitcnt < 12u)
				break;
			unsigned off = (unsigned)(bitbuf >> 52);
			bitbuf <<= 12;
			bitcnt -= 12u;
			if (!off)
				break;
			if (bitcnt < 4u)
				break;
			unsigned len = (unsigned)(bitbuf >> 60) + 2u;
			bitbuf <<= 4;
			bitcnt -= 4u;

			size_t rem_out = max_output - out.index;
			if (len > rem_out)
				len = (unsigned)rem_out;
			buffer_reserve(&out, len);
			uint8_t *dst = out.buf + out.index;
			for (unsigned i = 0; i < len; i++) {
				uint8_t c = frame[off++ & FRAME_MASK];
				frame[frame_pos++ & FRAME_MASK] = c;
				dst[i] = c;
			}
			out.index += len;
		}
	}
	*output_size = out.index;
	return out.buf;
}

struct bitwriter {
	uint8_t *buf;
	size_t buf_size;
	int index;
	int current;
	int bit;
};

static void bitwriter_init(struct bitwriter *buf)
{
	buf->buf = xmalloc(64);
	buf->buf_size = 64;
	buf->index = 0;
	buf->current = 0;
	buf->bit = 0;
}

static void bitwriter_prewrite(struct bitwriter *b)
{
	if (b->bit == 8) {
		if (b->index + 1 >= b->buf_size) {
			b->buf_size *= 2;
			b->buf = xrealloc(b->buf, b->buf_size);
		}
		b->buf[b->index++] = b->current;
		b->current = 0;
		b->bit = 0;
	}
}

static void bitwriter_end(struct bitwriter *b)
{
	while (b->bit < 8) {
		b->current <<= 1;
		b->bit++;
	}
	bitwriter_prewrite(b);
}

static void bitwriter_write_1(struct bitwriter *b)
{
	bitwriter_prewrite(b);
	b->current = (b->current << 1) + 1;
	b->bit++;
}

static void bitwriter_write_0(struct bitwriter *b)
{
	bitwriter_prewrite(b);
	b->current <<= 1;
	b->bit++;
}

static void bitwriter_write_u8(struct bitwriter *w, uint8_t b)
{
	for (int i = 0; i < 8; i++) {
		if (b & 0x80)
			bitwriter_write_1(w);
		else
			bitwriter_write_0(w);
		b <<= 1;
	}
}

uint8_t *lzss_bw_compress(uint8_t *input, size_t input_size, size_t *output_size)
{
	struct buffer in;
	buffer_init(&in, input, input_size);

	struct bitwriter out;
	bitwriter_init(&out);

	// write data
	while (!buffer_end(&in)) {
		bitwriter_write_1(&out);
		bitwriter_write_u8(&out, buffer_read_u8(&in));
	}

	// write terminator
	for (int i = 0; i < 13; i++) {
		bitwriter_write_0(&out);
	}

	bitwriter_end(&out);
	*output_size = out.index;
	return out.buf;
}
