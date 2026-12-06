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
#include <string.h>

#include "nulib.h"
#include "nulib/little_endian.h"
#include "ai5/cg.h"
#include "ai5/lzss.h"

struct cg *gp8_decode(uint8_t *data, size_t size)
{
	if (!data || size < 8 + 256 * 4) {
		WARNING("GP8 file too small: %zu bytes", size);
		return NULL;
	}
	uint16_t x = le_get16(data, 0);
	uint16_t y = le_get16(data, 2);
	uint16_t w = le_get16(data, 4);
	uint16_t h = le_get16(data, 6);
	if (w == 0 || h == 0 || w > 4096 || h > 4096) {
		WARNING("Invalid GP8 dimensions: %ux%u", (unsigned)w, (unsigned)h);
		return NULL;
	}

	struct cg *cg = xcalloc(1, sizeof(struct cg));
	cg->metrics.x = x;
	cg->metrics.y = y;
	cg->metrics.w = w;
	cg->metrics.h = h;
	cg->metrics.bpp = 8;

	uint32_t stride = ((uint32_t)w + 3u) & ~3u;
	size_t expected = (size_t)stride * (size_t)h;

	cg->palette = xmalloc(256 * 4);
	memcpy(cg->palette, data + 8, 256 * 4);

	size_t pos = 8 + 256 * 4;
	size_t px_size;
	uint8_t *px = lzss_decompress(data + pos, size - pos, &px_size);
	if (!px || px_size != expected) {
		WARNING("Unexpected size for GP8 pixel data (expected %zu; got %zu)",
				expected, px ? px_size : 0);
		if (!px || px_size < expected) {
			free(px);
			free(cg->palette);
			free(cg->pixels);
			free(cg);
			return NULL;
		}
	}

	cg->pixels = xmalloc((size_t)w * (size_t)h);
	for (uint32_t i = 0; i < h; i++) {
		uint8_t *dst = cg->pixels + (size_t)w * i;
		uint8_t *src = px + (size_t)stride * (h - (i + 1));
		memcpy(dst, src, w);
	}
	free(px);

	return cg;
}
