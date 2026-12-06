/* Copyright (C) 2025 Nunuhara Cabbage <nunuhara@haniwa.technology>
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
#include <string.h>

#include "nulib.h"
#include "nulib/buffer.h"
#include "ai5/cg.h"
#include "ai5/lzss.h"

#define FLAG_NO_ALPHA 0x40000000

struct cg *akb_decode(uint8_t *data, size_t size)
{
	if (!data || size < 32)
		return NULL;
	if (strncmp((char*)data, "AKB ", 4))
		return NULL;

	uint32_t x1 = le_get32(data, 16);
	uint32_t y1 = le_get32(data, 20);
	uint32_t x2 = le_get16(data, 24);
	uint32_t y2 = le_get16(data, 28);
	if (x2 <= x1 || y2 <= y1) {
		WARNING("Invalid AKB coordinates: (%u,%u)-(%u,%u)", x1, y1, x2, y2);
		return NULL;
	}
	uint32_t w = x2 - x1;
	uint32_t h = y2 - y1;
	uint64_t rgba_bytes = (uint64_t)w * (uint64_t)h * 4ULL;
	if (w > 8192 || h > 8192 || rgba_bytes == 0 || rgba_bytes > 64ULL * 1024 * 1024) {
		WARNING("Invalid AKB dimensions: %ux%u", w, h);
		return NULL;
	}

	struct cg *cg = xcalloc(1, sizeof(struct cg));
	cg->metrics.x = x1;
	cg->metrics.y = y1;
	cg->metrics.w = w;
	cg->metrics.h = h;
	uint32_t flags = le_get32(data, 8);
	cg->metrics.bpp = (flags & FLAG_NO_ALPHA) ? 24 : 32;
	cg->metrics.has_alpha = !(flags & FLAG_NO_ALPHA);

	// decompress
	size_t decomp_size;
	uint8_t *decomp = lzss_decompress(data + 32, size - 32, &decomp_size);
	if (!decomp) {
		free(cg);
		return NULL;
	}
	if (flags & FLAG_NO_ALPHA) {
		// RGB
		size_t expected = (size_t)w * (size_t)h * 3;
		if (decomp_size < expected) {
			WARNING("Unexpected decompressed size: %zu (expected %zu)",
					decomp_size, expected);
			free(decomp);
			free(cg);
			return NULL;
		}
		cg->pixels = xmalloc((size_t)rgba_bytes);
		for (int src_row = 0, row = (int)h - 1; row >= 0; src_row++, row--) {
			uint8_t *src = decomp + (size_t)src_row * w * 3;
			uint8_t *dst = cg->pixels + (size_t)row * w * 4;
			for (uint32_t col = 0; col < w; col++, src += 3, dst += 4) {
				dst[0] = src[2];
				dst[1] = src[1];
				dst[2] = src[0];
				dst[3] = 0; // XXX: alpha is corrected in color decode step
			}
		}
	} else {
		// RGBA
		if (decomp_size < (size_t)rgba_bytes) {
			WARNING("Unexpected decoded size: %zu (expected %zu)",
					decomp_size, (size_t)rgba_bytes);
			free(decomp);
			free(cg);
			return NULL;
		}
		cg->pixels = xmalloc((size_t)rgba_bytes);
		for (int src_row = 0, row = (int)h - 1; row >= 0; src_row++, row--) {
			uint8_t *src = decomp + (size_t)src_row * w * 4;
			uint8_t *dst = cg->pixels + (size_t)row * w * 4;
			for (uint32_t col = 0; col < w; col++, src += 4, dst += 4) {
				dst[0] = src[2];
				dst[1] = src[1];
				dst[2] = src[0];
				dst[3] = src[3];
			}
		}
	}
	free(decomp);

	// decode colors
	uint8_t *px = cg->pixels;
	if (flags & FLAG_NO_ALPHA)
		px[3] = 255;
	for (int col = 1; col < cg->metrics.w; col++) {
		int prev = col - 1;
		px[col * 4 + 0] = px[col * 4 + 0] + px[prev * 4 + 0];
		px[col * 4 + 1] = px[col * 4 + 1] + px[prev * 4 + 1];
		px[col * 4 + 2] = px[col * 4 + 2] + px[prev * 4 + 2];
		if (flags & FLAG_NO_ALPHA)
			px[col * 4 + 3] = 255;
		else
			px[col * 4 + 3] = px[col * 4 + 3] + px[prev * 4 + 3];
	}

	for (int row = 1; row < cg->metrics.h; row++) {
		uint8_t *prev = px + (row-1) * cg->metrics.w * 4;
		uint8_t *dst = px + row * cg->metrics.w * 4;
		for (int col = 0; col < cg->metrics.w; col++) {
			dst[col * 4 + 0] = dst[col * 4 + 0] + prev[col * 4 + 0];
			dst[col * 4 + 1] = dst[col * 4 + 1] + prev[col * 4 + 1];
			dst[col * 4 + 2] = dst[col * 4 + 2] + prev[col * 4 + 2];
			dst[col * 4 + 3] = dst[col * 4 + 3] + prev[col * 4 + 3];
		}
	}

	return cg;
}
