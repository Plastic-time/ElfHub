/* Self-contained zlib-based PNG decoder & encoder replacing libai5/src/cg/png.c.
 * Eliminates the libpng external dependency on Android.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "nulib.h"
#include "ai5/cg.h"

static const uint8_t PNG_SIG[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };

static uint32_t be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16)
	     | ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static void put_be32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)(v);
}

static int parse_ihdr(const uint8_t *data, size_t size,
		uint32_t *w, uint32_t *h, uint8_t *bit_depth, uint8_t *color_type, uint8_t *interlace)
{
	if (!data || size < 33)
		return 0;
	if (memcmp(data, PNG_SIG, 8) != 0)
		return 0;
	uint32_t clen = be32(data + 8);
	if (clen != 13 || memcmp(data + 12, "IHDR", 4) != 0)
		return 0;
	*w = be32(data + 16);
	*h = be32(data + 20);
	*bit_depth = data[24];
	*color_type = data[25];
	*interlace = data[28];
	return (*w > 0 && *h > 0 && *w <= 16384 && *h <= 16384);
}

bool png_cg_get_metrics(const uint8_t *data, size_t size, struct cg_metrics *dst)
{
	uint32_t w, h;
	uint8_t bit_depth, color_type, interlace;
	if (!parse_ihdr(data, size, &w, &h, &bit_depth, &color_type, &interlace))
		return false;

	dst->w = w;
	dst->h = h;
	dst->x = 0;
	dst->y = 0;
	dst->bpp = 24;
	dst->has_alpha = (color_type == 4 || color_type == 6);
	return true;
}

static uint8_t paeth_pred(uint8_t a, uint8_t b, uint8_t c)
{
	int p = (int)a + (int)b - (int)c;
	int pa = p > a ? p - a : a - p;
	int pb = p > b ? p - b : b - p;
	int pc = p > c ? p - c : c - p;
	if (pa <= pb && pa <= pc) return a;
	if (pb <= pc) return b;
	return c;
}

struct cg *png_decode(uint8_t *data, size_t size)
{
	uint32_t w, h;
	uint8_t bit_depth, color_type, interlace;
	if (!parse_ihdr(data, size, &w, &h, &bit_depth, &color_type, &interlace)) {
		WARNING("Invalid PNG header");
		return NULL;
	}
	if (bit_depth != 8 || interlace != 0) {
		WARNING("Unsupported PNG format (depth=%u interlace=%u)", bit_depth, interlace);
		return NULL;
	}

	int bpp = 0;
	switch (color_type) {
	case 0: bpp = 1; break; /* Grayscale */
	case 2: bpp = 3; break; /* RGB */
	case 3: bpp = 1; break; /* Indexed */
	case 4: bpp = 2; break; /* Gray+Alpha */
	case 6: bpp = 4; break; /* RGBA */
	default:
		WARNING("Unsupported PNG color type: %u", color_type);
		return NULL;
	}

	uint8_t plte[256 * 3];
	uint8_t trns[256];
	memset(plte, 0, sizeof(plte));
	memset(trns, 0xFF, sizeof(trns));
	int has_trns = 0;

	/* Collect all IDAT payloads */
	const size_t max_png_bytes = 64U * 1024U * 1024U;
	uint8_t *idat = NULL;
	size_t idat_size = 0;
	size_t idat_cap = 0;

	size_t pos = 8;
	while (pos + 12 <= size) {
		uint32_t clen = be32(data + pos);
		const uint8_t *ctype = data + pos + 4;
		if ((size_t)clen > size - pos - 12)
			break;
		const uint8_t *cdata = data + pos + 8;

		if (memcmp(ctype, "PLTE", 4) == 0) {
			size_t copy = clen <= sizeof(plte) ? clen : sizeof(plte);
			memcpy(plte, cdata, copy);
		} else if (memcmp(ctype, "tRNS", 4) == 0) {
			size_t copy = clen <= sizeof(trns) ? clen : sizeof(trns);
			memcpy(trns, cdata, copy);
			has_trns = 1;
		} else if (memcmp(ctype, "IDAT", 4) == 0) {
			if ((size_t)clen > max_png_bytes - idat_size) {
				WARNING("PNG IDAT exceeds safety limit");
				free(idat);
				return NULL;
			}
			size_t need = idat_size + (size_t)clen;
			if (need > idat_cap) {
				size_t ncap = idat_cap ? idat_cap : 65536;
				while (ncap < need) {
					if (ncap > max_png_bytes / 2) {
						ncap = need;
						break;
					}
					ncap *= 2;
				}
				uint8_t *nb = (uint8_t *)realloc(idat, ncap);
				if (!nb) { free(idat); return NULL; }
				idat = nb;
				idat_cap = ncap;
			}
			memcpy(idat + idat_size, cdata, clen);
			idat_size += clen;
		} else if (memcmp(ctype, "IEND", 4) == 0) {
			break;
		}
		pos += 12 + (size_t)clen;
	}

	if (!idat || idat_size == 0) {
		free(idat);
		return NULL;
	}

	uint64_t pixels_count = (uint64_t)w * (uint64_t)h;
	uint64_t stride64 = (uint64_t)w * (uint64_t)bpp;
	uint64_t raw_size64 = (stride64 + 1ULL) * (uint64_t)h;
	if (pixels_count > (max_png_bytes / 4) || raw_size64 > max_png_bytes) {
		WARNING("PNG dimensions too large: %ux%u", w, h);
		free(idat);
		return NULL;
	}
	size_t stride = (size_t)stride64;
	size_t raw_size = (size_t)raw_size64;
	uint8_t *raw = (uint8_t *)malloc(raw_size);
	if (!raw) {
		free(idat);
		return NULL;
	}

	uLongf dest_len = (uLongf)raw_size;
	int zret = uncompress(raw, &dest_len, idat, (uLong)idat_size);
	free(idat);
	if (zret != Z_OK || dest_len < raw_size) {
		WARNING("PNG inflate failed (%d)", zret);
		free(raw);
		return NULL;
	}

	/* Unfilter scanlines in place */
	uint8_t *prev_row = NULL;
	for (uint32_t y = 0; y < h; y++) {
		uint8_t *row_start = raw + (size_t)y * (stride + 1);
		uint8_t filter = row_start[0];
		uint8_t *cur = row_start + 1;
		switch (filter) {
		case 0: break;
		case 1:
			for (size_t i = (size_t)bpp; i < stride; i++)
				cur[i] = (uint8_t)(cur[i] + cur[i - bpp]);
			break;
		case 2:
			if (prev_row) {
				for (size_t i = 0; i < stride; i++)
					cur[i] = (uint8_t)(cur[i] + prev_row[i]);
			}
			break;
		case 3:
			for (size_t i = 0; i < stride; i++) {
				uint8_t a = (i >= (size_t)bpp) ? cur[i - bpp] : 0;
				uint8_t b = prev_row ? prev_row[i] : 0;
				cur[i] = (uint8_t)(cur[i] + (((int)a + (int)b) >> 1));
			}
			break;
		case 4:
			for (size_t i = 0; i < stride; i++) {
				uint8_t a = (i >= (size_t)bpp) ? cur[i - bpp] : 0;
				uint8_t b = prev_row ? prev_row[i] : 0;
				uint8_t c = (prev_row && i >= (size_t)bpp) ? prev_row[i - bpp] : 0;
				cur[i] = (uint8_t)(cur[i] + paeth_pred(a, b, c));
			}
			break;
		default:
			WARNING("Unsupported PNG filter %u", filter);
			free(raw);
			return NULL;
		}
		prev_row = cur;
	}

	struct cg *cg = xcalloc(1, sizeof(struct cg));
	cg->metrics.w = w;
	cg->metrics.h = h;
	cg->metrics.x = 0;
	cg->metrics.y = 0;
	cg->metrics.bpp = 24;
	cg->metrics.has_alpha = (color_type == 4 || color_type == 6 || (color_type == 3 && has_trns));
	cg->pixels = xmalloc((size_t)w * (size_t)h * 4);

	for (uint32_t y = 0; y < h; y++) {
		const uint8_t *src = raw + (size_t)y * (stride + 1) + 1;
		uint8_t *dst = cg->pixels + (size_t)y * (size_t)w * 4;
		if (color_type == 6) {
			memcpy(dst, src, (size_t)w * 4);
		} else if (color_type == 2) {
			for (uint32_t x = 0; x < w; x++) {
				dst[x*4 + 0] = src[x*3 + 0];
				dst[x*4 + 1] = src[x*3 + 1];
				dst[x*4 + 2] = src[x*3 + 2];
				dst[x*4 + 3] = 0xFF;
			}
		} else if (color_type == 0) {
			for (uint32_t x = 0; x < w; x++) {
				uint8_t g = src[x];
				dst[x*4 + 0] = g; dst[x*4 + 1] = g; dst[x*4 + 2] = g; dst[x*4 + 3] = 0xFF;
			}
		} else if (color_type == 4) {
			for (uint32_t x = 0; x < w; x++) {
				uint8_t g = src[x*2 + 0];
				dst[x*4 + 0] = g; dst[x*4 + 1] = g; dst[x*4 + 2] = g; dst[x*4 + 3] = src[x*2 + 1];
			}
		} else if (color_type == 3) {
			for (uint32_t x = 0; x < w; x++) {
				uint8_t idx = src[x];
				dst[x*4 + 0] = plte[idx*3 + 0];
				dst[x*4 + 1] = plte[idx*3 + 1];
				dst[x*4 + 2] = plte[idx*3 + 2];
				dst[x*4 + 3] = trns[idx];
			}
		}
	}

	free(raw);
	return cg;
}

static bool write_chunk(FILE *out, const char type[4], const uint8_t *payload, uint32_t len)
{
	uint8_t hdr[8];
	put_be32(hdr, len);
	memcpy(hdr + 4, type, 4);
	if (fwrite(hdr, 1, 8, out) != 8)
		return false;
	if (len > 0 && fwrite(payload, 1, len, out) != len)
		return false;
	uLong c = crc32(0L, Z_NULL, 0);
	c = crc32(c, (const Bytef *)type, 4);
	if (len > 0)
		c = crc32(c, payload, len);
	uint8_t crc_buf[4];
	put_be32(crc_buf, (uint32_t)c);
	return fwrite(crc_buf, 1, 4, out) == 4;
}

bool png_write(struct cg *cg, FILE *out)
{
	if (!cg || !cg->pixels || !out || cg->metrics.w == 0 || cg->metrics.h == 0)
		return false;

	uint32_t w = cg->metrics.w;
	uint32_t h = cg->metrics.h;
	if (w > 16384 || h > 16384 || (uint64_t)w * (uint64_t)h > 16ULL * 1024 * 1024)
		return false;
	size_t stride = (size_t)w * 4;
	size_t raw_size = (stride + 1) * (size_t)h;
	uint8_t *raw = (uint8_t *)malloc(raw_size);
	if (!raw)
		return false;

	for (uint32_t y = 0; y < h; y++) {
		uint8_t *dst = raw + (size_t)y * (stride + 1);
		dst[0] = 0; /* Filter: None */
		memcpy(dst + 1, cg->pixels + (size_t)y * stride, stride);
	}

	uLongf zcap = compressBound((uLong)raw_size);
	uint8_t *zbuf = (uint8_t *)malloc((size_t)zcap);
	if (!zbuf) {
		free(raw);
		return false;
	}
	int zret = compress2(zbuf, &zcap, raw, (uLong)raw_size, Z_DEFAULT_COMPRESSION);
	free(raw);
	if (zret != Z_OK) {
		free(zbuf);
		return false;
	}

	bool ok = true;
	if (fwrite(PNG_SIG, 1, 8, out) != 8)
		ok = false;

	uint8_t ihdr[13];
	put_be32(ihdr + 0, w);
	put_be32(ihdr + 4, h);
	ihdr[8] = 8;  /* bit depth */
	ihdr[9] = 6;  /* RGBA */
	ihdr[10] = 0; /* deflate */
	ihdr[11] = 0; /* filter method 0 */
	ihdr[12] = 0; /* non-interlaced */

	if (ok) ok = write_chunk(out, "IHDR", ihdr, 13);
	if (ok) ok = write_chunk(out, "IDAT", zbuf, (uint32_t)zcap);
	if (ok) ok = write_chunk(out, "IEND", NULL, 0);

	free(zbuf);
	return ok;
}
