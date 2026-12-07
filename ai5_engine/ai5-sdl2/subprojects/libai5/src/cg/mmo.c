/* Copyright (C) 2024 Nunuhara Cabbage <nunuhara@haniwa.technology>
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

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "nulib.h"
#include "nulib/little_endian.h"
#include "ai5/cg.h"
#include "ai5/lzss.h"

/*
 * MMO CG format (elf 2008 AI5WIN rewrite, e.g. Doukyuusei Original 2008):
 *   0x00..0x03: "MMO "
 *   0x04..0x13: rx1, ry1, rx2, ry2 (LE u32) -> RGB rect (rw = rx2-rx1, rh = ry2-ry1)
 *   0x14..0x23: ax1, ay1, ax2, ay2 (LE u32) -> Alpha rect (aw = ax2-ax1, ah = ay2-ay1)
 *   0x24..0x27: aoff (LE u32) -> byte offset from 0x28 to LZSS alpha stream (0 = no alpha)
 *   0x28..    : LZSS-compressed 24-bit packed BGR (bottom-up, no row padding) with 2D delta filter
 *   0x28+aoff : optional LZSS-compressed 8-bit straight alpha (bottom-up, no delta filter)
 */
struct cg *mmo_decode(uint8_t *data, size_t size)
{
	if (!data || size < 0x28) {
		WARNING("MMO data too small: %zu", size);
		return NULL;
	}
	if (memcmp(data, "MMO ", 4) != 0) {
		WARNING("Invalid MMO magic");
		return NULL;
	}

	uint32_t rx1 = le_get32(data, 0x04);
	uint32_t ry1 = le_get32(data, 0x08);
	uint32_t rx2 = le_get32(data, 0x0c);
	uint32_t ry2 = le_get32(data, 0x10);
	uint32_t ax1 = le_get32(data, 0x14);
	uint32_t ay1 = le_get32(data, 0x18);
	uint32_t ax2 = le_get32(data, 0x1c);
	uint32_t ay2 = le_get32(data, 0x20);
	uint32_t aoff = le_get32(data, 0x24);

	if (rx2 < rx1 || ry2 < ry1) {
		WARNING("Invalid MMO RGB rect: (%u,%u)-(%u,%u)", rx1, ry1, rx2, ry2);
		return NULL;
	}
	uint32_t rw = rx2 - rx1;
	uint32_t rh = ry2 - ry1;
	if (rw > 8192 || rh > 8192) {
		WARNING("Unreasonable MMO RGB dimensions: %ux%u", rw, rh);
		return NULL;
	}

	bool has_alpha = (aoff != 0);
	uint32_t aw = 0, ah = 0;
	if (has_alpha) {
		if ((size_t)0x28 + aoff > size) {
			WARNING("MMO alpha offset out of bounds: %u (size %zu)", aoff, size);
			return NULL;
		}
		if (ax2 < ax1 || ay2 < ay1) {
			WARNING("Invalid MMO alpha rect: (%u,%u)-(%u,%u)", ax1, ay1, ax2, ay2);
			return NULL;
		}
		aw = ax2 - ax1;
		ah = ay2 - ay1;
		if (aw > 8192 || ah > 8192) {
			WARNING("Unreasonable MMO alpha dimensions: %ux%u", aw, ah);
			return NULL;
		}
	}

	uint8_t *rgb = NULL;
	size_t rgb_expected = (size_t)rw * rh * 3;
	if (rgb_expected > 0) {
		size_t rgb_in_size = has_alpha ? (size_t)aoff : (size - 0x28);
		size_t rgb_out_size = rgb_expected;
		rgb = lzss_decompress_with_limit(data + 0x28, rgb_in_size, &rgb_out_size);
		if (!rgb || rgb_out_size < rgb_expected) {
			WARNING("MMO RGB LZSS truncated: got %zu, expected %zu", rgb_out_size, rgb_expected);
			free(rgb);
			return NULL;
		}

		// 2D delta undo in bottom-up order BEFORE vertical flip:
		// Row 0: horizontal prefix sum per channel
		size_t stride = (size_t)rw * 3;
		for (uint32_t x = 1; x < rw; x++) {
			size_t idx = (size_t)x * 3;
			rgb[idx + 0] = (uint8_t)(rgb[idx + 0] + rgb[idx - 3]);
			rgb[idx + 1] = (uint8_t)(rgb[idx + 1] + rgb[idx - 2]);
			rgb[idx + 2] = (uint8_t)(rgb[idx + 2] + rgb[idx - 1]);
		}
		// Rows 1..rh-1: vertical prefix sum across stride
		for (uint32_t y = 1; y < rh; y++) {
			uint8_t *cur = rgb + (size_t)y * stride;
			uint8_t *prev = cur - stride;
			for (size_t i = 0; i < stride; i++) {
				cur[i] = (uint8_t)(cur[i] + prev[i]);
			}
		}
	}

	uint8_t *alpha = NULL;
	size_t alpha_expected = (size_t)aw * ah;
	if (has_alpha && alpha_expected > 0) {
		size_t alpha_in_size = size - 0x28 - aoff;
		size_t alpha_out_size = alpha_expected;
		alpha = lzss_decompress_with_limit(data + 0x28 + aoff, alpha_in_size, &alpha_out_size);
		if (!alpha || alpha_out_size < alpha_expected) {
			WARNING("MMO alpha LZSS truncated: got %zu, expected %zu", alpha_out_size, alpha_expected);
			free(rgb);
			free(alpha);
			return NULL;
		}
	}

	uint32_t ox, oy, ex, ey;
	if (!has_alpha || alpha_expected == 0) {
		ox = rx1;
		oy = ry1;
		ex = rx2;
		ey = ry2;
	} else if (rgb_expected == 0) {
		ox = ax1;
		oy = ay1;
		ex = ax2;
		ey = ay2;
	} else {
		ox = rx1 < ax1 ? rx1 : ax1;
		oy = ry1 < ay1 ? ry1 : ay1;
		ex = rx2 > ax2 ? rx2 : ax2;
		ey = ry2 > ay2 ? ry2 : ay2;
	}

	uint32_t ow = ex - ox;
	uint32_t oh = ey - oy;
	if (ow == 0 || oh == 0 || ow > 8192 || oh > 8192) {
		WARNING("Invalid MMO output dimensions: %ux%u", ow, oh);
		free(rgb);
		free(alpha);
		return NULL;
	}

	struct cg *cg = cg_alloc();
	cg->metrics.x = ox;
	cg->metrics.y = oy;
	cg->metrics.w = ow;
	cg->metrics.h = oh;
	cg->metrics.bpp = 32;
	cg->metrics.has_alpha = has_alpha;
	cg->pixels = xcalloc((size_t)ow * 4, oh);

	// Place vertically flipped BGR -> RGBA
	if (rgb) {
		uint32_t dx0 = rx1 - ox;
		uint32_t dy0 = ry1 - oy;
		uint8_t default_a = has_alpha ? 0x00 : 0xff;
		for (uint32_t y = 0; y < rh; y++) {
			const uint8_t *src = rgb + (size_t)(rh - 1 - y) * rw * 3;
			uint8_t *dst = cg->pixels + ((size_t)(dy0 + y) * ow + dx0) * 4;
			for (uint32_t x = 0; x < rw; x++) {
				dst[0] = src[2]; // R
				dst[1] = src[1]; // G
				dst[2] = src[0]; // B
				dst[3] = default_a;
				src += 3;
				dst += 4;
			}
		}
		free(rgb);
	}

	// Place vertically flipped straight alpha
	if (alpha) {
		uint32_t dx0 = ax1 - ox;
		uint32_t dy0 = ay1 - oy;
		for (uint32_t y = 0; y < ah; y++) {
			const uint8_t *src = alpha + (size_t)(ah - 1 - y) * aw;
			uint8_t *dst = cg->pixels + ((size_t)(dy0 + y) * ow + dx0) * 4;
			for (uint32_t x = 0; x < aw; x++) {
				dst[3] = src[x];
				dst += 4;
			}
		}
		free(alpha);
	}

	return cg;
}
