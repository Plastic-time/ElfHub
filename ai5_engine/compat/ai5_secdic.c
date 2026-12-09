/*
 * Self-contained native implementation of dwing's `mes_chs.bin` (CSecDic)
 * runtime translation dictionary for AI5WIN games (YU-NO Chinese patch).
 *
 * Zero external crypto dependencies: includes compact FIPS 180-4 SHA-256
 * (emitting little-endian 32-bit state words matching AI5CHS.DLL) and
 * FIPS 197 AES-128 block encryption for CFB-128 decryption.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "nulib.h"
#include "nulib/file.h"
#include "nulib/little_endian.h"
#include "nulib/string.h"

#include "ai5_encoding.h"
#include "ai5_secdic.h"

/* -------------------------------------------------------------------------
 * Compact SHA-256 (FIPS 180-4) with little-endian 32-bit word digest output
 * ------------------------------------------------------------------------- */

static const uint32_t k_sha256_k[64] = {
	0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
	0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
	0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
	0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
	0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
	0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
	0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
	0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
	0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
	0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
	0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
	0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
	0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
	0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
	0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
	0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

static inline uint32_t rotr32(uint32_t x, unsigned n)
{
	return (x >> n) | (x << (32u - n));
}

static void sha256_transform(uint32_t state[8], const uint8_t block[64])
{
	uint32_t w[64];
	for (int i = 0; i < 16; i++) {
		w[i] = ((uint32_t)block[i * 4 + 0] << 24)
			 | ((uint32_t)block[i * 4 + 1] << 16)
			 | ((uint32_t)block[i * 4 + 2] << 8)
			 | ((uint32_t)block[i * 4 + 3]);
	}
	for (int i = 16; i < 64; i++) {
		uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
		uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
		w[i] = w[i - 16] + s0 + w[i - 7] + s1;
	}

	uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
	uint32_t e = state[4], f = state[5], g = state[6], h = state[7];

	for (int i = 0; i < 64; i++) {
		uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
		uint32_t ch = (e & f) ^ ((~e) & g);
		uint32_t t1 = h + S1 + ch + k_sha256_k[i] + w[i];
		uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
		uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
		uint32_t t2 = S0 + maj;

		h = g; g = f; f = e; e = d + t1;
		d = c; c = b; b = a; a = t1 + t2;
	}

	state[0] += a; state[1] += b; state[2] += c; state[3] += d;
	state[4] += e; state[5] += f; state[6] += g; state[7] += h;
}

static void sha256_le32(const uint8_t *data, size_t len, uint8_t out[32])
{
	uint32_t state[8] = {
		0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
		0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u,
	};

	size_t off = 0;
	while (len - off >= 64) {
		sha256_transform(state, data + off);
		off += 64;
	}

	uint8_t tail[64];
	size_t rem = len - off;
	if (rem > 0)
		memcpy(tail, data + off, rem);
	tail[rem++] = 0x80;

	if (rem > 56) {
		memset(tail + rem, 0, 64 - rem);
		sha256_transform(state, tail);
		rem = 0;
	}
	memset(tail + rem, 0, 56 - rem);

	uint64_t bit_len = (uint64_t)len * 8ULL;
	for (int i = 0; i < 8; i++)
		tail[56 + i] = (uint8_t)(bit_len >> (56 - i * 8));
	sha256_transform(state, tail);

	/* AI5CHS.DLL keeps the 8 SHA-256 state words in little-endian byte order. */
	for (int i = 0; i < 8; i++)
		le_put32(out, (size_t)i * 4, state[i]);
}

/* -------------------------------------------------------------------------
 * Compact AES-128 block encryption (FIPS 197)
 * ------------------------------------------------------------------------- */

static const uint8_t k_aes_sbox[256] = {
	0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
	0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
	0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
	0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
	0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
	0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
	0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
	0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
	0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
	0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
	0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
	0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
	0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
	0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
	0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
	0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16,
};

static const uint8_t k_aes_rcon[10] = {
	0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1b, 0x36,
};

static inline uint8_t aes_xtime(uint8_t a)
{
	return (uint8_t)((a << 1) ^ ((a & 0x80u) ? 0x1bu : 0x00u));
}

static void aes128_expand_key(const uint8_t key[16], uint8_t rk[176])
{
	memcpy(rk, key, 16);
	for (int r = 0; r < 10; r++) {
		uint8_t *prev = rk + r * 16;
		uint8_t *next = prev + 16;
		next[0] = prev[0] ^ k_aes_sbox[prev[13]] ^ k_aes_rcon[r];
		next[1] = prev[1] ^ k_aes_sbox[prev[14]];
		next[2] = prev[2] ^ k_aes_sbox[prev[15]];
		next[3] = prev[3] ^ k_aes_sbox[prev[12]];
		for (int i = 4; i < 16; i++)
			next[i] = prev[i] ^ next[i - 4];
	}
}

static void aes128_encrypt_block(const uint8_t in[16], const uint8_t rk[176], uint8_t out[16])
{
	uint8_t s[16];
	for (int i = 0; i < 16; i++)
		s[i] = in[i] ^ rk[i];

	for (int r = 1; r <= 10; r++) {
		uint8_t t[16];
		/* SubBytes + ShiftRows */
		t[0]  = k_aes_sbox[s[0]];  t[1]  = k_aes_sbox[s[5]];
		t[2]  = k_aes_sbox[s[10]]; t[3]  = k_aes_sbox[s[15]];
		t[4]  = k_aes_sbox[s[4]];  t[5]  = k_aes_sbox[s[9]];
		t[6]  = k_aes_sbox[s[14]]; t[7]  = k_aes_sbox[s[3]];
		t[8]  = k_aes_sbox[s[8]];  t[9]  = k_aes_sbox[s[13]];
		t[10] = k_aes_sbox[s[2]];  t[11] = k_aes_sbox[s[7]];
		t[12] = k_aes_sbox[s[12]]; t[13] = k_aes_sbox[s[1]];
		t[14] = k_aes_sbox[s[6]];  t[15] = k_aes_sbox[s[11]];

		if (r < 10) {
			/* MixColumns */
			for (int c = 0; c < 16; c += 4) {
				uint8_t a0 = t[c], a1 = t[c + 1], a2 = t[c + 2], a3 = t[c + 3];
				uint8_t x = a0 ^ a1 ^ a2 ^ a3;
				t[c]     ^= x ^ aes_xtime(a0 ^ a1);
				t[c + 1] ^= x ^ aes_xtime(a1 ^ a2);
				t[c + 2] ^= x ^ aes_xtime(a2 ^ a3);
				t[c + 3] ^= x ^ aes_xtime(a3 ^ a0);
			}
		}

		const uint8_t *k = rk + r * 16;
		for (int i = 0; i < 16; i++)
			s[i] = t[i] ^ k[i];
	}

	memcpy(out, s, 16);
}

/* -------------------------------------------------------------------------
 * CSecDic dictionary state & binary search
 * ------------------------------------------------------------------------- */

#define SECDIC_MAX_ENTRY_PLAIN_LEN 16384u

static uint8_t *g_secdic_blob = NULL;
static size_t g_secdic_blob_size = 0;
static uint32_t *g_secdic_offsets = NULL;
static size_t g_secdic_count = 0;

static inline int compare_key_u32(const uint8_t *entry_ptr, const uint32_t target[4])
{
	for (int i = 0; i < 4; i++) {
		uint32_t a = le_get32(entry_ptr, (size_t)i * 4);
		uint32_t b = target[i];
		if (a < b) return -1;
		if (a > b) return 1;
	}
	return 0;
}

static int compare_entry_offsets(const void *pa, const void *pb)
{
	uint32_t oa = *(const uint32_t *)pa;
	uint32_t ob = *(const uint32_t *)pb;
	const uint8_t *ea = g_secdic_blob + oa;
	const uint8_t *eb = g_secdic_blob + ob;
	for (int i = 0; i < 4; i++) {
		uint32_t va = le_get32(ea, (size_t)i * 4);
		uint32_t vb = le_get32(eb, (size_t)i * 4);
		if (va < vb) return -1;
		if (va > vb) return 1;
	}
	return (oa < ob) ? -1 : (oa > ob) ? 1 : 0;
}

void ai5_secdic_fini(void)
{
	free(g_secdic_offsets);
	g_secdic_offsets = NULL;
	free(g_secdic_blob);
	g_secdic_blob = NULL;
	g_secdic_blob_size = 0;
	g_secdic_count = 0;
}

bool ai5_secdic_is_active(void)
{
	return g_secdic_blob != NULL && g_secdic_offsets != NULL && g_secdic_count > 0;
}

size_t ai5_secdic_entry_count(void)
{
	return g_secdic_count;
}

bool ai5_secdic_load(const char *path)
{
	ai5_secdic_fini();
	if (!path || !path[0])
		return false;

	size_t file_sz = 0;
	uint8_t *blob = file_read(path, &file_sz);
	if (!blob || file_sz < 20 || file_sz > 128u * 1024u * 1024u) {
		free(blob);
		return false;
	}

	/* Pass 1: validate and count entries */
	size_t pos = 0;
	size_t count = 0;
	bool sorted = true;
	uint32_t prev_key[4] = { 0, 0, 0, 0 };

	while (file_sz - pos >= 20) {
		int32_t plain_len = (int32_t)le_get32(blob, pos + 16);
		if (plain_len < 0 || (uint32_t)plain_len > SECDIC_MAX_ENTRY_PLAIN_LEN) {
			WARNING("CSecDic \"%s\" invalid entry length %d at 0x%zx", path, plain_len, pos);
			free(blob);
			return false;
		}
		uint32_t aligned_len = ((uint32_t)plain_len + 3u) & ~3u;
		if (20u + (size_t)aligned_len > file_sz - pos) {
			WARNING("CSecDic \"%s\" truncated entry at 0x%zx", path, pos);
			free(blob);
			return false;
		}
		if (count > 0 && sorted) {
			if (compare_key_u32(blob + pos, prev_key) < 0)
				sorted = false;
		}
		for (int i = 0; i < 4; i++)
			prev_key[i] = le_get32(blob, pos + (size_t)i * 4);
		pos += 20u + (size_t)aligned_len;
		count++;
	}

	if (count == 0) {
		free(blob);
		return false;
	}

	uint32_t *offsets = malloc(count * sizeof(uint32_t));
	if (!offsets) {
		free(blob);
		return false;
	}

	/* Pass 2: record byte offset of every entry */
	pos = 0;
	for (size_t idx = 0; idx < count; idx++) {
		offsets[idx] = (uint32_t)pos;
		uint32_t plain_len = le_get32(blob, pos + 16);
		uint32_t aligned_len = (plain_len + 3u) & ~3u;
		pos += 20u + (size_t)aligned_len;
	}

	g_secdic_blob = blob;
	g_secdic_blob_size = file_sz;
	g_secdic_offsets = offsets;
	g_secdic_count = count;

	if (!sorted)
		qsort(g_secdic_offsets, g_secdic_count, sizeof(uint32_t), compare_entry_offsets);

	NOTICE("Loaded CSecDic \"%s\": %zu entries (%zu bytes)", path, count, file_sz);
	return true;
}

static bool secdic_query_raw(const uint8_t *utf8_key, size_t key_len,
		char *out_buf, size_t out_cap)
{
	if (!ai5_secdic_is_active() || !utf8_key || !out_buf || out_cap == 0)
		return false;

	uint8_t hash[32];
	sha256_le32(utf8_key, key_len, hash);

	uint32_t target[4];
	for (int i = 0; i < 4; i++)
		target[i] = le_get32(hash, (size_t)i * 4) ^ le_get32(hash, 16u + (size_t)i * 4);

	size_t lo = 0;
	size_t hi = g_secdic_count;
	size_t found_off = SIZE_MAX;

	while (lo < hi) {
		size_t mid = lo + ((hi - lo) >> 1);
		uint32_t off = g_secdic_offsets[mid];
		int cmp = compare_key_u32(g_secdic_blob + off, target);
		if (cmp == 0) {
			found_off = off;
			break;
		}
		if (cmp < 0)
			lo = mid + 1;
		else
			hi = mid;
	}

	if (found_off == SIZE_MAX)
		return false;

	const uint8_t *entry = g_secdic_blob + found_off;
	uint32_t plain_len = le_get32(entry, 16);
	uint32_t aligned_len = (plain_len + 3u) & ~3u;
	if (found_off + 20u + (size_t)aligned_len > g_secdic_blob_size)
		return false;

	uint8_t rk[176];
	aes128_expand_key(hash + 16, rk);

	uint8_t state[16];
	memcpy(state, hash, 16);

	const uint8_t *cipher = entry + 20;
	size_t max_copy = out_cap - 1;
	size_t written = 0;

	for (size_t off = 0; off < aligned_len; off += 16) {
		uint8_t ks[16];
		aes128_encrypt_block(state, rk, ks);
		size_t chunk = aligned_len - off;
		if (chunk > 16)
			chunk = 16;
		for (size_t j = 0; j < chunk; j++) {
			uint8_t c = cipher[off + j];
			uint8_t p = c ^ ks[j];
			state[j] = c;
			size_t pos = off + j;
			if (pos < plain_len && pos < max_copy) {
				out_buf[pos] = (char)p;
				written = pos + 1;
			}
		}
	}
	out_buf[written] = '\0';

	/* Mirror AI5CHS.DLL (0x10004591): replace U+30FB (・: E3 83 BB) with U+00B7 (·: C2 B7). */
	uint8_t *src = (uint8_t *)out_buf;
	uint8_t *dst = (uint8_t *)out_buf;
	for (size_t i = 0; i < written; ) {
		if (i + 2 < written && src[i] == 0xE3 && src[i + 1] == 0x83 && src[i + 2] == 0xBB) {
			*dst++ = 0xC2;
			*dst++ = 0xB7;
			i += 3;
		} else {
			*dst++ = src[i++];
		}
	}
	*dst = '\0';
	return true;
}

bool ai5_secdic_translate_sjis(const uint8_t *code_base, size_t code_limit,
		size_t str_off, size_t str_len, char *out_buf, size_t out_cap)
{
	if (!ai5_secdic_is_active() || !code_base || str_len == 0 || !out_buf || out_cap == 0)
		return false;
	if (str_off > code_limit || str_len > code_limit - str_off)
		return false;

	string utf8 = ai5_cstring_to_utf8_enc((const char *)(code_base + str_off), str_len, AI5_ENC_CP932);
	if (!utf8)
		return false;
	size_t utf8_len = string_length(utf8);
	if (utf8_len == 0) {
		string_free(utf8);
		return false;
	}

	/* Build context key: utf8 + "//" + 32 uppercase hex bytes starting at NUL terminator. */
	static const char hex_digits[16] = "0123456789ABCDEF";
	uint8_t stack_key[2048];
	size_t ctx_key_len = utf8_len + 66u;
	uint8_t *key_buf = (ctx_key_len <= sizeof(stack_key))
		? stack_key
		: (uint8_t *)malloc(ctx_key_len);
	if (!key_buf) {
		string_free(utf8);
		return false;
	}

	memcpy(key_buf, utf8, utf8_len);
	key_buf[utf8_len] = '/';
	key_buf[utf8_len + 1] = '/';

	size_t ctx_off = str_off + str_len;
	size_t avail = (ctx_off < code_limit) ? (code_limit - ctx_off) : 0;
	if (avail > 32)
		avail = 32;
	uint8_t *hex_dst = key_buf + utf8_len + 2;
	for (size_t i = 0; i < 32; i++) {
		uint8_t b = (i < avail) ? code_base[ctx_off + i] : 0;
		hex_dst[i * 2 + 0] = (uint8_t)hex_digits[b >> 4];
		hex_dst[i * 2 + 1] = (uint8_t)hex_digits[b & 0x0Fu];
	}

	bool hit = secdic_query_raw(key_buf, ctx_key_len, out_buf, out_cap);
	if (!hit)
		hit = secdic_query_raw(key_buf, utf8_len, out_buf, out_cap);

	if (key_buf != stack_key)
		free(key_buf);
	string_free(utf8);
	return hit;
}
