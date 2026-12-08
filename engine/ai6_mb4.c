#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif

#include "ai6_mb4.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>

#define AI6_MB4_MAX_ALLOC (64u * 1024u * 1024u)

static uint16_t le16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static const char *mb4_base_name(const char *p) {
    const char *s = p;
    for (const char *c = p; *c; c++) {
        if (*c == '/' || *c == '\\') s = c + 1;
    }
    return s;
}

/* ---- NewDES S-box & Decryption (CBC and ECB) ---- */

static const uint8_t k_mb4_newdes_sbox[256] = {
    0x20,0x89,0xef,0xbc,0x66,0x7d,0xdd,0x48,0xd4,0x44,0x51,0x25,0x56,0xed,0x93,0x95,
    0x46,0xe5,0x11,0x7c,0x73,0xcf,0x21,0x14,0x7a,0x8f,0x19,0xd7,0x33,0xb7,0x8a,0x8e,
    0x92,0xd3,0x6e,0xad,0x01,0xe4,0xbd,0x0e,0x67,0x4e,0xa2,0x24,0xfd,0xa7,0x74,0xff,
    0x9e,0x2d,0xb9,0x32,0x62,0xa8,0xfa,0xeb,0x36,0x8d,0xc3,0xf7,0xf0,0x3f,0x94,0x02,
    0xe0,0xa9,0xd6,0xb4,0x3e,0x16,0x75,0x6c,0x13,0xac,0xa1,0x9f,0xa0,0x2f,0x2b,0xab,
    0xc2,0xaf,0xb2,0x38,0xc4,0x70,0x17,0xdc,0x59,0x15,0xa4,0x82,0x9d,0x08,0x55,0xfb,
    0xd8,0x2c,0x5e,0xb3,0xe2,0x26,0x5a,0x77,0x28,0xca,0x22,0xce,0x23,0x45,0xe7,0xf6,
    0x1d,0x6d,0x4a,0x47,0xb0,0x06,0x3c,0x91,0x41,0x0d,0x4d,0x97,0x0c,0x7f,0x5f,0xc7,
    0x39,0x65,0x05,0xe8,0x96,0xd2,0x81,0x18,0xb5,0x0a,0x79,0xbb,0x30,0xc1,0x8b,0xfc,
    0xdb,0x40,0x58,0xe9,0x60,0x80,0x50,0x35,0xbf,0x90,0xda,0x0b,0x6a,0x84,0x9b,0x68,
    0x5b,0x88,0x1f,0x2a,0xf3,0x42,0x7e,0x87,0x1e,0x1a,0x57,0xba,0xb6,0x9a,0xf2,0x7b,
    0x52,0xa6,0xd0,0x27,0x98,0xbe,0x71,0xcd,0x72,0x69,0xe1,0x54,0x49,0xa3,0x63,0x6f,
    0xcc,0x3d,0xc8,0xd9,0xaa,0x0f,0xc6,0x1c,0xc0,0xfe,0x86,0xea,0xde,0x07,0xec,0xf8,
    0xc9,0x29,0xb1,0x9c,0x5c,0x83,0x43,0xf9,0xf5,0xb8,0xcb,0x09,0xf1,0x00,0x1b,0x2e,
    0x85,0xae,0x4b,0x12,0x5d,0xd1,0x64,0x78,0x4c,0xd5,0x10,0x53,0x04,0x6b,0x8c,0x34,
    0x3a,0x37,0x03,0xf4,0x61,0xc5,0xee,0xe3,0x76,0x31,0x4f,0xe6,0xdf,0xa5,0x99,0x3b
};

static const uint8_t k_debris_dat_key[16] = {
    0xc4,0x12,0x1d,0xfa,0xcc,0xe7,0x89,0xe6,0xb9,0xd5,0x3f,0x2b,0x14,0xc8,0x44,0xb4
};

static void mb4_newdes_schedule(const uint8_t key15[15], uint8_t sk[60]) {
    int pos = 56;
    int out = 0;
    for (int r = 0; r < 8; r++) {
        for (int k = 0; k < 4; k++) sk[out++] = key15[(pos + k) % 15];
        pos -= 3;
        for (int k = 0; k < 3; k++) sk[out++] = key15[(pos + k) % 15];
        pos -= 4;
    }
    for (int k = 0; k < 4; k++) sk[out++] = key15[(pos + k) % 15];
}

static void mb4_newdes_decrypt(uint8_t *buf, size_t len, const uint8_t key15[15],
                               const uint8_t sbox[256], int cbc) {
    uint8_t sk[60];
    mb4_newdes_schedule(key15, sk);
    uint8_t prev[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    size_t nblk = len / 8u;
    for (size_t bi = 0; bi < nblk; bi++) {
        uint8_t *blk = buf + bi * 8u;
        uint8_t ct[8];
        memcpy(ct, blk, 8);
        uint8_t b[8];
        memcpy(b, ct, 8);
        int p = 0;
        for (int r = 0; r < 8; r++) {
            b[7] ^= sbox[b[3] ^ sk[p + 3]];
            b[4] ^= sbox[b[0] ^ sk[p + 0]];
            b[6] ^= sbox[b[2] ^ sk[p + 2]];
            b[5] ^= sbox[b[1] ^ sk[p + 1]];
            p += 4;
            b[1] ^= sbox[b[4] ^ sk[p++]];
            b[2] ^= sbox[b[4] ^ b[5]];
            b[3] ^= sbox[b[6] ^ sk[p++]];
            b[0] ^= sbox[b[7] ^ sk[p++]];
        }
        b[4] ^= sbox[b[0] ^ sk[p + 0]];
        b[5] ^= sbox[b[1] ^ sk[p + 1]];
        b[6] ^= sbox[b[2] ^ sk[p + 2]];
        b[7] ^= sbox[b[3] ^ sk[p + 3]];
        if (cbc) {
            for (int j = 0; j < 8; j++) b[j] ^= prev[j];
            memcpy(prev, ct, 8);
        }
        memcpy(blk, b, 8);
    }
}

/* ---- Minimal Self-Contained RFC 1321 MD5 ---- */

static uint32_t md5_rotl(uint32_t x, uint32_t s) {
    return (x << s) | (x >> (32u - s));
}

static void md5_transform(uint32_t state[4], const uint8_t block[64]) {
    static const uint32_t k[64] = {
        0xd76aa478u,0xe8c7b756u,0x242070dbu,0xc1bdceeeu,0xf57c0fafu,0x4787c62au,0xa8304613u,0xfd469501u,
        0x698098d8u,0x8b44f7afu,0xffff5bb1u,0x895cd7beu,0x6b901122u,0xfd987193u,0xa679438eu,0x49b40821u,
        0xf61e2562u,0xc040b340u,0x265e5a51u,0xe9b6c7aau,0xd62f105du,0x02441453u,0xd8a1e681u,0xe7d3fbc8u,
        0x21e1cde6u,0xc33707d6u,0xf4d50d87u,0x455a14edu,0xa9e3e905u,0xfcefa3f8u,0x676f02d9u,0x8d2a4c8au,
        0xfffa3942u,0x8771f681u,0x6d9d6122u,0xfde5380cu,0xa4beea44u,0x4bdecfa9u,0xf6bb4b60u,0xbebfbc70u,
        0x289b7ec6u,0xeaa127fau,0xd4ef3085u,0x04881d05u,0xd9d4d039u,0xe6db99e5u,0x1fa27cf8u,0xc4ac5665u,
        0xf4292244u,0x432aff97u,0xab9423a7u,0xfc93a039u,0x655b59c3u,0x8f0ccc92u,0xffeff47du,0x85845dd1u,
        0x6fa87e4fu,0xfe2ce6e0u,0xa3014314u,0x4e0811a1u,0xf7537e82u,0xbd3af235u,0x2ad7d2bbu,0xeb86d391u
    };
    static const uint32_t r[64] = {
        7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22,
        5,9,14,20,5,9,14,20,5,9,14,20,5,9,14,20,
        4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23,
        6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21
    };
    uint32_t m[16];
    for (int i = 0; i < 16; i++) m[i] = le32(block + i * 4);
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    for (uint32_t i = 0; i < 64u; i++) {
        uint32_t f, g;
        if (i < 16u)      { f = (b & c) | ((~b) & d); g = i; }
        else if (i < 32u) { f = (d & b) | ((~d) & c); g = (5u * i + 1u) & 15u; }
        else if (i < 48u) { f = b ^ c ^ d;            g = (3u * i + 5u) & 15u; }
        else              { f = c ^ (b | (~d));       g = (7u * i) & 15u; }
        uint32_t tmp = d;
        d = c;
        c = b;
        b = b + md5_rotl(a + f + k[i] + m[g], r[i]);
        a = tmp;
    }
    state[0] += a; state[1] += b; state[2] += c; state[3] += d;
}

static void mb4_md5(const uint8_t *msg, size_t len, uint8_t out[16]) {
    uint32_t state[4] = { 0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u };
    size_t pos = 0;
    while (len - pos >= 64u) {
        md5_transform(state, msg + pos);
        pos += 64u;
    }
    uint8_t tail[128];
    memset(tail, 0, sizeof(tail));
    size_t rem = len - pos;
    if (rem > 0) memcpy(tail, msg + pos, rem);
    tail[rem] = 0x80u;
    size_t total_len = (rem < 56u) ? 64u : 128u;
    uint64_t bit_len = (uint64_t)len * 8ULL;
    for (int i = 0; i < 8; i++) {
        tail[total_len - 8u + (size_t)i] = (uint8_t)((bit_len >> (i * 8)) & 0xFFu);
    }
    md5_transform(state, tail);
    if (total_len == 128u) md5_transform(state, tail + 64);
    for (int i = 0; i < 4; i++) {
        out[i * 4 + 0] = (uint8_t)(state[i] & 0xFFu);
        out[i * 4 + 1] = (uint8_t)((state[i] >> 8) & 0xFFu);
        out[i * 4 + 2] = (uint8_t)((state[i] >> 16) & 0xFFu);
        out[i * 4 + 3] = (uint8_t)((state[i] >> 24) & 0xFFu);
    }
}

static int mb4_zlib_inflate(const uint8_t *src, size_t src_len,
                            uint8_t **out_buf, size_t *out_len, size_t hint_size) {
    *out_buf = NULL;
    *out_len = 0;
    size_t cap = (hint_size > 0) ? hint_size : (src_len * 4u + 4096u);
    if (cap < 4096u) cap = 4096u;
    if (cap > AI6_MB4_MAX_ALLOC) cap = AI6_MB4_MAX_ALLOC;

    uint8_t *dst = (uint8_t *)malloc(cap + 1u);
    if (!dst) return -1;

    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    zs.next_in = (Bytef *)src;
    zs.avail_in = (uInt)src_len;
    if (inflateInit2(&zs, 15) != Z_OK) {
        free(dst);
        return -1;
    }

    int rc = Z_OK;
    for (;;) {
        if (zs.total_out >= cap) {
            if (cap >= AI6_MB4_MAX_ALLOC) { rc = Z_MEM_ERROR; break; }
            size_t ncap = cap * 2u;
            if (ncap > AI6_MB4_MAX_ALLOC) ncap = AI6_MB4_MAX_ALLOC;
            uint8_t *ndst = (uint8_t *)realloc(dst, ncap + 1u);
            if (!ndst) { rc = Z_MEM_ERROR; break; }
            dst = ndst;
            cap = ncap;
        }
        zs.next_out = dst + zs.total_out;
        zs.avail_out = (uInt)(cap - zs.total_out);
        rc = inflate(&zs, Z_NO_FLUSH);
        if (rc == Z_STREAM_END) break;
        if (rc != Z_OK) break;
    }
    size_t produced = (size_t)zs.total_out;
    inflateEnd(&zs);

    if (rc != Z_STREAM_END) {
        free(dst);
        return -1;
    }
    dst[produced] = 0;
    *out_buf = dst;
    *out_len = produced;
    return 0;
}

static int mb4_read_chunks(FILE *fp, uint64_t file_len, uint64_t data_base,
                           const Ai6Mb4Chunk *chunks, uint32_t num_chunks,
                           uint32_t expected_size, const uint8_t key15[15],
                           const uint8_t sbox[256], int cbc,
                           uint8_t **out_data, size_t *out_size) {
    *out_data = NULL;
    *out_size = 0;
    if (!fp || expected_size > AI6_MB4_MAX_ALLOC) return -1;
    uint8_t *out = (uint8_t *)malloc((size_t)expected_size + 1u);
    if (!out) return -1;

    size_t written = 0;
    for (uint32_t c = 0; c < num_chunks; c++) {
        const Ai6Mb4Chunk *ch = &chunks[c];
        uint64_t off = data_base + (uint64_t)ch->rel_off;
        uint32_t csz = ch->comp_sz;
        uint32_t usz = ch->uncomp_sz;
        if (usz == 0 && csz > 0) usz = 65536u;
        if (off > file_len || (uint64_t)csz > file_len - off) {
            free(out);
            return -1;
        }
        uint8_t *raw = (uint8_t *)malloc((size_t)csz + 1u);
        if (!raw) { free(out); return -1; }
        if (fseeko(fp, (off_t)off, SEEK_SET) != 0 ||
            (csz > 0 && fread(raw, 1, csz, fp) != csz)) {
            free(raw);
            free(out);
            return -1;
        }
        if (ch->flags & 4u) {
            mb4_newdes_decrypt(raw, csz, key15, sbox, cbc);
        }
        const uint8_t *piece = raw;
        size_t piece_len = csz;
        uint8_t *inf = NULL;
        size_t inf_len = 0;
        if (ch->flags & 2u) {
            if (mb4_zlib_inflate(raw, csz, &inf, &inf_len, usz) != 0) {
                free(raw);
                free(out);
                return -1;
            }
            piece = inf;
            piece_len = inf_len;
        }
        size_t copy_n = (usz > 0 && usz < piece_len) ? (size_t)usz : piece_len;
        if (written + copy_n > (size_t)expected_size) {
            copy_n = (written < (size_t)expected_size) ? ((size_t)expected_size - written) : 0u;
        }
        if (copy_n > 0) {
            memcpy(out + written, piece, copy_n);
            written += copy_n;
        }
        free(inf);
        free(raw);
    }
    out[written] = 0;
    *out_data = out;
    *out_size = written;
    return 0;
}

/* ========================================================================= */
/* 1. debris_chs.exe (.kyuu string table)                                    */
/* ========================================================================= */

void ai6_mb4_kyuu_close(Ai6Mb4Kyuu *k) {
    if (!k) return;
    free(k->buf);
    memset(k, 0, sizeof(*k));
}

int ai6_mb4_kyuu_open(Ai6Mb4Kyuu *k, const char *exe_path) {
    memset(k, 0, sizeof(*k));
    if (!exe_path || !exe_path[0]) return -1;
    FILE *fp = fopen(exe_path, "rb");
    if (!fp) return -1;
    if (fseeko(fp, 0, SEEK_END) != 0) { fclose(fp); return -1; }
    off_t flen_off = ftello(fp);
    if (flen_off < 0x1000 || fseeko(fp, 0, SEEK_SET) != 0) { fclose(fp); return -1; }
    uint64_t flen = (uint64_t)flen_off;

    uint8_t dos[64];
    if (fread(dos, 1, 64, fp) != 64 || dos[0] != 'M' || dos[1] != 'Z') { fclose(fp); return -1; }
    uint32_t pe_off = le32(dos + 0x3c);
    if ((uint64_t)pe_off + 24ULL > flen) { fclose(fp); return -1; }

    uint8_t pe_hdr[24];
    if (fseeko(fp, (off_t)pe_off, SEEK_SET) != 0 || fread(pe_hdr, 1, 24, fp) != 24) {
        fclose(fp);
        return -1;
    }
    if (memcmp(pe_hdr, "PE\0\0", 4) != 0) { fclose(fp); return -1; }
    uint16_t nsec = le16(pe_hdr + 6);
    uint16_t opt_sz = le16(pe_hdr + 20);
    if (nsec == 0 || nsec > 64) { fclose(fp); return -1; }

    uint64_t sec_off = (uint64_t)pe_off + 24ULL + (uint64_t)opt_sz;
    if (sec_off + (uint64_t)nsec * 40ULL > flen) { fclose(fp); return -1; }

    uint64_t ovl_off = 0;
    for (uint16_t i = 0; i < nsec; i++) {
        uint8_t sh[40];
        if (fseeko(fp, (off_t)(sec_off + (uint64_t)i * 40ULL), SEEK_SET) != 0 ||
            fread(sh, 1, 40, fp) != 40) {
            fclose(fp);
            return -1;
        }
        uint32_t raw_sz = le32(sh + 16);
        uint32_t raw_ptr = le32(sh + 20);
        uint64_t end = (uint64_t)raw_ptr + (uint64_t)raw_sz;
        if (end > ovl_off) ovl_off = end;
    }
    if (ovl_off == 0 || ovl_off + 8ULL + 0x1f0ULL > flen) { fclose(fp); return -1; }

    uint8_t magic_buf[8];
    if (fseeko(fp, (off_t)ovl_off, SEEK_SET) != 0 || fread(magic_buf, 1, 8, fp) != 8) {
        fclose(fp);
        return -1;
    }
    uint32_t dw0 = le32(magic_buf + 0);
    uint32_t dw1 = le32(magic_buf + 4);
    if ((dw1 ^ 0x4A4E414Du ^ dw0) != 0x554A4F58u) { fclose(fp); return -1; }

    uint8_t hdr[0x1f0];
    if (fread(hdr, 1, sizeof(hdr), fp) != sizeof(hdr)) { fclose(fp); return -1; }
    uint8_t mb_key[16];
    memcpy(mb_key, hdr + 0x170, 16);
    mb4_newdes_decrypt(hdr, 0x170, mb_key, k_mb4_newdes_sbox, 1);
    mb4_newdes_decrypt(hdr + 0x180, 0x70, mb_key, k_mb4_newdes_sbox, 1);

    uint32_t base_off = le32(hdr + 0x2c);
    uint32_t dir_sz = le32(hdr + 0x30);
    if (dir_sz < 0x8c + 40u || dir_sz > 65536u || (uint64_t)base_off + (uint64_t)dir_sz > flen) {
        fclose(fp);
        return -1;
    }

    uint8_t *sec_tbl = (uint8_t *)malloc(dir_sz);
    if (!sec_tbl) { fclose(fp); return -1; }
    if (fseeko(fp, (off_t)base_off, SEEK_SET) != 0 || fread(sec_tbl, 1, dir_sz, fp) != dir_sz) {
        free(sec_tbl);
        fclose(fp);
        return -1;
    }
    mb4_newdes_decrypt(sec_tbl, dir_sz, mb_key, k_mb4_newdes_sbox, 1);

    int found = 0;
    uint32_t kyuu_rva = 0, kyuu_rel = 0, kyuu_pk = 0;
    for (uint32_t pos = 0x8c; pos + 40u <= dir_sz; pos += 40u) {
        if (memcmp(sec_tbl + pos, ".kyuu\0", 6) == 0) {
            kyuu_rva = le32(sec_tbl + pos + 0x0c);
            kyuu_rel = le32(sec_tbl + pos + 0x18);
            kyuu_pk  = le32(sec_tbl + pos + 0x1c);
            found = 1;
            break;
        }
    }
    free(sec_tbl);

    if (!found || kyuu_pk == 0 || kyuu_pk > AI6_MB4_MAX_ALLOC ||
        (uint64_t)base_off + (uint64_t)kyuu_rel + (uint64_t)kyuu_pk > flen) {
        fclose(fp);
        return -1;
    }

    uint8_t *packed = (uint8_t *)malloc(kyuu_pk);
    if (!packed) { fclose(fp); return -1; }
    if (fseeko(fp, (off_t)((uint64_t)base_off + (uint64_t)kyuu_rel), SEEK_SET) != 0 ||
        fread(packed, 1, kyuu_pk, fp) != kyuu_pk) {
        free(packed);
        fclose(fp);
        return -1;
    }
    fclose(fp);

    /* Decrypt full 8-byte blocks while leaving trailing kyuu_pk % 8 bytes (zlib Adler32) intact */
    mb4_newdes_decrypt(packed, kyuu_pk, mb_key, k_mb4_newdes_sbox, 1);

    uint8_t *inf = NULL;
    size_t inf_sz = 0;
    if (mb4_zlib_inflate(packed, kyuu_pk, &inf, &inf_sz, 2u * 1024u * 1024u) != 0) {
        free(packed);
        return -1;
    }
    free(packed);

    if (inf_sz < 0x408u) {
        free(inf);
        return -1;
    }
    for (int i = 0; i < 256; i++) k->htab[i] = le32(inf + (size_t)i * 4u);

    uint32_t cnt = 0;
    for (size_t p = 0x400u; p + 8u <= inf_sz; p += 8u) {
        uint32_t h = le32(inf + p);
        if (h == 0xFFFFFFFFu) break;
        cnt++;
    }
    if (cnt == 0) {
        free(inf);
        return -1;
    }

    k->buf = inf;
    k->buf_size = inf_sz;
    k->va_base = 0x400000u + kyuu_rva;
    k->entries = (const Ai6Mb4KyuuEntry *)(inf + 0x400u);
    k->entry_count = cnt;
    k->loaded = 1;
    return 0;
}

const char *ai6_mb4_kyuu_lookup(const Ai6Mb4Kyuu *k, const char *raw_sjis, uint32_t str_ip) {
    if (!k || !k->loaded || !raw_sjis || !raw_sjis[0] || k->entry_count == 0) return NULL;
    uint32_t eax = 0x7fed7fedu;
    uint32_t edx = 0xeeeeeeeeu;
    for (const uint8_t *p = (const uint8_t *)raw_sjis; *p; p++) {
        uint32_t c = *p;
        eax = (eax + edx) ^ k->htab[c];
        edx = (edx << 5) + (edx + c + 3u) + eax;
    }
    uint32_t d = (str_ip <= 0x7fu) ? ((str_ip & ~0xFFu) | 1u) : str_ip;
    uint32_t target = eax ^ d;

    uint32_t lo = 0, hi = k->entry_count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        uint32_t mh = le32((const uint8_t *)&k->entries[mid].hash);
        if (mh < target) lo = mid + 1u;
        else if (mh > target) hi = mid;
        else {
            uint32_t va = le32((const uint8_t *)&k->entries[mid].va);
            if (va < k->va_base) return NULL;
            size_t off = (size_t)(va - k->va_base);
            if (off >= k->buf_size) return NULL;
            return (const char *)(k->buf + off);
        }
    }
    return NULL;
}

/* ========================================================================= */
/* 2. debris_chs.dat VFS overlay (75 .akb files)                             */
/* ========================================================================= */

void ai6_mb4_vfs_close(Ai6Mb4Vfs *v) {
    if (!v) return;
    if (v->fp) fclose(v->fp);
    free(v->entries);
    free(v->chunks);
    memset(v, 0, sizeof(*v));
}

int ai6_mb4_vfs_open(Ai6Mb4Vfs *v, const char *dat_path) {
    memset(v, 0, sizeof(*v));
    if (!dat_path || !dat_path[0]) return -1;
    FILE *fp = fopen(dat_path, "rb");
    if (!fp) return -1;
    if (fseeko(fp, 0, SEEK_END) != 0) { fclose(fp); return -1; }
    off_t flen_off = ftello(fp);
    if (flen_off < 64 || fseeko(fp, 0, SEEK_SET) != 0) { fclose(fp); return -1; }
    uint64_t flen = (uint64_t)flen_off;

    uint8_t off_buf[4];
    if (fread(off_buf, 1, 4, fp) != 4) { fclose(fp); return -1; }
    uint32_t tr_off = le32(off_buf);
    if ((uint64_t)tr_off + 48ULL > flen) { fclose(fp); return -1; }

    uint8_t tr[48];
    if (fseeko(fp, (off_t)tr_off, SEEK_SET) != 0 || fread(tr, 1, 48, fp) != 48) {
        fclose(fp);
        return -1;
    }
    mb4_newdes_decrypt(tr, 48, k_debris_dat_key, k_mb4_newdes_sbox, 1);

    uint32_t dir_off     = le32(tr + 0x00);
    uint32_t dir_enc_sz  = le32(tr + 0x04);
    uint32_t dir_used_sz = le32(tr + 0x08);
    uint32_t data_end    = le32(tr + 0x0c);
    uint32_t dir_crc32   = le32(tr + 0x10);
    uint32_t file_count  = le32(tr + 0x18);
    uint32_t magic       = le32(tr + 0x1c);

    if (magic != 0x0050477Bu || file_count == 0 || file_count > 100000u ||
        dir_enc_sz < 4u || dir_used_sz > dir_enc_sz || dir_enc_sz > AI6_MB4_MAX_ALLOC ||
        data_end > tr_off || (uint64_t)dir_off + (uint64_t)dir_enc_sz > flen) {
        fclose(fp);
        return -1;
    }

    uint8_t *dir = (uint8_t *)malloc(dir_enc_sz);
    if (!dir) { fclose(fp); return -1; }
    if (fseeko(fp, (off_t)dir_off, SEEK_SET) != 0 || fread(dir, 1, dir_enc_sz, fp) != dir_enc_sz) {
        free(dir);
        fclose(fp);
        return -1;
    }
    mb4_newdes_decrypt(dir, dir_enc_sz, k_debris_dat_key, k_mb4_newdes_sbox, 1);

    uint32_t crc_enc  = (uint32_t)crc32(0L, dir, (uInt)dir_enc_sz);
    uint32_t crc_used = (uint32_t)crc32(0L, dir, (uInt)dir_used_sz);
    if ((crc_enc != dir_crc32 && crc_used != dir_crc32) || le32(dir) != 0x075BCD15u) {
        free(dir);
        fclose(fp);
        return -1;
    }

    /* Pass 1: count total chunks and validate bounds */
    uint32_t pos = 4u;
    uint32_t total_chunks = 0;
    for (uint32_t i = 0; i < file_count; i++) {
        if (pos + 52u > dir_used_sz) { free(dir); fclose(fp); return -1; }
        uint32_t nc = le32(dir + pos + 48u);
        pos += 52u;
        if (nc > 65536u || (uint64_t)pos + (uint64_t)nc * 12ULL > (uint64_t)dir_used_sz) {
            free(dir);
            fclose(fp);
            return -1;
        }
        total_chunks += nc;
        pos += nc * 12u;
    }

    Ai6Mb4VfsEntry *entries = (Ai6Mb4VfsEntry *)calloc(file_count, sizeof(Ai6Mb4VfsEntry));
    Ai6Mb4Chunk *chunks = (Ai6Mb4Chunk *)calloc(total_chunks ? total_chunks : 1u, sizeof(Ai6Mb4Chunk));
    if (!entries || !chunks) {
        free(entries);
        free(chunks);
        free(dir);
        fclose(fp);
        return -1;
    }

    pos = 4u;
    uint32_t ci = 0;
    for (uint32_t i = 0; i < file_count; i++) {
        Ai6Mb4VfsEntry *e = &entries[i];
        e->name_crc32 = le32(dir + pos + 16u);
        memcpy(e->name_md5, dir + pos + 20u, 16u);
        e->file_size = le32(dir + pos + 44u);
        e->num_chunks = le32(dir + pos + 48u);
        e->chunk_start = ci;
        pos += 52u;
        for (uint32_t c = 0; c < e->num_chunks; c++) {
            chunks[ci].comp_sz   = le16(dir + pos + 0u);
            chunks[ci].uncomp_sz = le16(dir + pos + 2u);
            chunks[ci].flags     = le16(dir + pos + 4u);
            chunks[ci].crc16     = le16(dir + pos + 6u);
            chunks[ci].rel_off   = le32(dir + pos + 8u);
            ci++;
            pos += 12u;
        }
    }
    free(dir);

    v->fp = fp;
    v->file_len = flen;
    v->data_base = (uint64_t)(tr_off - data_end);
    memcpy(v->key, k_debris_dat_key, 16);
    v->entries = entries;
    v->entry_count = file_count;
    v->chunks = chunks;
    v->chunk_count = total_chunks;
    v->loaded = 1;
    return 0;
}

int ai6_mb4_vfs_read(Ai6Mb4Vfs *v, const char *name, uint8_t **out_data, size_t *out_size) {
    *out_data = NULL;
    *out_size = 0;
    if (!v || !v->loaded || !v->fp || !name || !name[0]) return -1;

    const char *bn = mb4_base_name(name);
    size_t blen = strlen(bn);
    if (blen == 0 || blen > 256u) return -1;

    uint8_t utf16[512];
    for (size_t i = 0; i < blen; i++) {
        unsigned char c = (unsigned char)bn[i];
        if (c >= 'a' && c <= 'z') c = (unsigned char)(c - ('a' - 'A'));
        utf16[i * 2u + 0u] = c;
        utf16[i * 2u + 1u] = 0;
    }
    uint32_t tcrc = (uint32_t)crc32(0L, utf16, (uInt)(blen * 2u));
    uint8_t tmd5[16];
    int md5_ready = 0;

    for (uint32_t i = 0; i < v->entry_count; i++) {
        const Ai6Mb4VfsEntry *e = &v->entries[i];
        if (e->name_crc32 != tcrc) continue;
        if (!md5_ready) {
            mb4_md5(utf16, blen * 2u, tmd5);
            md5_ready = 1;
        }
        if (memcmp(e->name_md5, tmd5, 16) == 0) {
            return mb4_read_chunks(v->fp, v->file_len, v->data_base,
                                   v->chunks + e->chunk_start, e->num_chunks,
                                   e->file_size, v->key, k_mb4_newdes_sbox, 1,
                                   out_data, out_size);
        }
    }
    return -1;
}

/* ========================================================================= */
/* 3. gatenkei SF-Express.exe (STELPACK VFS + strindex/strtable/logprint)    */
/* ========================================================================= */

static int cmp_sf_str_entry(const void *a, const void *b) {
    const Ai6Mb4SfStrEntry *ea = (const Ai6Mb4SfStrEntry *)a;
    const Ai6Mb4SfStrEntry *eb = (const Ai6Mb4SfStrEntry *)b;
    if (ea->hash < eb->hash) return -1;
    if (ea->hash > eb->hash) return 1;
    return 0;
}

void ai6_mb4_sf_close(Ai6Mb4SfExpress *sf) {
    if (!sf) return;
    if (sf->fp) fclose(sf->fp);
    free(sf->files);
    free(sf->chunks);
    free(sf->str_entries);
    free(sf->strtable);
    memset(sf, 0, sizeof(*sf));
}

int ai6_mb4_sf_open(Ai6Mb4SfExpress *sf, const char *exe_path) {
    memset(sf, 0, sizeof(*sf));
    if (!exe_path || !exe_path[0]) return -1;
    FILE *fp = fopen(exe_path, "rb");
    if (!fp) return -1;
    if (fseeko(fp, 0, SEEK_END) != 0) { fclose(fp); return -1; }
    off_t flen_off = ftello(fp);
    if (flen_off < 0xC200 || fseeko(fp, 0, SEEK_SET) != 0) { fclose(fp); return -1; }
    uint64_t flen = (uint64_t)flen_off;

    /* Read S-box directly from SF-Express.exe @ 0xC060..0xC160 */
    if (fseeko(fp, 0xC060, SEEK_SET) != 0 || fread(sf->sbox, 1, 256, fp) != 256) {
        fclose(fp);
        return -1;
    }

    uint8_t off_buf[4];
    if (fseeko(fp, 0x20, SEEK_SET) != 0 || fread(off_buf, 1, 4, fp) != 4) {
        fclose(fp);
        return -1;
    }
    uint32_t footer_off = le32(off_buf);
    if ((uint64_t)footer_off + 8ULL > flen || footer_off < 0x50u) {
        fclose(fp);
        return -1;
    }

    uint8_t foot[8];
    if (fseeko(fp, (off_t)footer_off, SEEK_SET) != 0 || fread(foot, 1, 8, fp) != 8) {
        fclose(fp);
        return -1;
    }
    uint32_t cfg_sz  = le32(foot + 0);
    uint32_t cfg_crc = le32(foot + 4);
    if (cfg_sz < 0x4A || cfg_sz > 4096u || cfg_sz > footer_off) {
        fclose(fp);
        return -1;
    }

    uint8_t *cfg = (uint8_t *)malloc(cfg_sz);
    if (!cfg) { fclose(fp); return -1; }
    if (fseeko(fp, (off_t)(footer_off - cfg_sz), SEEK_SET) != 0 ||
        fread(cfg, 1, cfg_sz, fp) != cfg_sz) {
        free(cfg);
        fclose(fp);
        return -1;
    }

    uint8_t amb_key[16];
    mb4_md5((const uint8_t *)"ambacaramba", 11, amb_key);
    mb4_newdes_decrypt(cfg, cfg_sz, amb_key, sf->sbox, 0);
    if ((uint32_t)crc32(0L, cfg, (uInt)cfg_sz) != cfg_crc) {
        free(cfg);
        fclose(fp);
        return -1;
    }

    uint32_t vfs_hdr_off = le32(cfg + 0x2A);
    memcpy(sf->vfs_key, cfg + 0x3A, 16);
    free(cfg);

    if ((uint64_t)vfs_hdr_off + 0x30ULL > flen) { fclose(fp); return -1; }
    uint8_t vhdr[0x30];
    if (fseeko(fp, (off_t)vfs_hdr_off, SEEK_SET) != 0 || fread(vhdr, 1, 0x30, fp) != 0x30) {
        fclose(fp);
        return -1;
    }
    mb4_newdes_decrypt(vhdr, 0x30, sf->vfs_key, sf->sbox, 0);
    if (memcmp(vhdr + 0x28, "STELPACK", 8) != 0) {
        fclose(fp);
        return -1;
    }

    uint32_t dir_off     = le32(vhdr + 0x00);
    uint32_t dir_enc_sz  = le32(vhdr + 0x04);
    uint32_t dir_used_sz = le32(vhdr + 0x08);
    uint32_t data_end    = le32(vhdr + 0x0c);
    uint32_t dir_crc32   = le32(vhdr + 0x10);
    uint32_t file_count  = le32(vhdr + 0x18);

    if (file_count == 0 || file_count > 4096u ||
        dir_enc_sz == 0 || dir_used_sz > dir_enc_sz || dir_enc_sz > AI6_MB4_MAX_ALLOC ||
        data_end > vfs_hdr_off || (uint64_t)dir_off + (uint64_t)dir_enc_sz > flen) {
        fclose(fp);
        return -1;
    }

    uint8_t *dir = (uint8_t *)malloc(dir_enc_sz);
    if (!dir) { fclose(fp); return -1; }
    if (fseeko(fp, (off_t)dir_off, SEEK_SET) != 0 || fread(dir, 1, dir_enc_sz, fp) != dir_enc_sz) {
        free(dir);
        fclose(fp);
        return -1;
    }
    mb4_newdes_decrypt(dir, dir_enc_sz, sf->vfs_key, sf->sbox, 0);
    if ((uint32_t)crc32(0L, dir, (uInt)dir_enc_sz) != dir_crc32 &&
        (uint32_t)crc32(0L, dir, (uInt)dir_used_sz) != dir_crc32) {
        free(dir);
        fclose(fp);
        return -1;
    }

    /* Pass 1: count chunks and validate UTF-16LE directory records */
    uint32_t pos = 0;
    uint32_t total_chunks = 0;
    for (uint32_t i = 0; i < file_count; i++) {
        uint32_t end = pos;
        while (end + 2u <= dir_used_sz && (dir[end] != 0 || dir[end + 1u] != 0)) end += 2u;
        if (end + 2u > dir_used_sz) { free(dir); fclose(fp); return -1; }
        pos = end + 2u;
        if (pos + 52u > dir_used_sz) { free(dir); fclose(fp); return -1; }
        uint32_t nc = le32(dir + pos + 48u);
        pos += 52u;
        if (nc > 65536u || (uint64_t)pos + (uint64_t)nc * 12ULL > (uint64_t)dir_used_sz) {
            free(dir);
            fclose(fp);
            return -1;
        }
        total_chunks += nc;
        pos += nc * 12u;
    }

    Ai6Mb4SfFileEntry *files = (Ai6Mb4SfFileEntry *)calloc(file_count, sizeof(Ai6Mb4SfFileEntry));
    Ai6Mb4Chunk *chunks = (Ai6Mb4Chunk *)calloc(total_chunks ? total_chunks : 1u, sizeof(Ai6Mb4Chunk));
    if (!files || !chunks) {
        free(files);
        free(chunks);
        free(dir);
        fclose(fp);
        return -1;
    }

    pos = 0;
    uint32_t ci = 0;
    for (uint32_t i = 0; i < file_count; i++) {
        Ai6Mb4SfFileEntry *fe = &files[i];
        uint32_t end = pos;
        size_t nout = 0;
        while (end + 2u <= dir_used_sz && (dir[end] != 0 || dir[end + 1u] != 0)) {
            if (nout + 1u < sizeof(fe->name)) {
                uint16_t ch = le16(dir + end);
                fe->name[nout++] = (ch < 0x80u) ? (char)ch : '_';
            }
            end += 2u;
        }
        fe->name[nout] = 0;
        pos = end + 2u;
        fe->file_size = le32(dir + pos + 44u);
        fe->num_chunks = le32(dir + pos + 48u);
        fe->chunk_start = ci;
        pos += 52u;
        for (uint32_t c = 0; c < fe->num_chunks; c++) {
            chunks[ci].comp_sz   = le16(dir + pos + 0u);
            chunks[ci].uncomp_sz = le16(dir + pos + 2u);
            chunks[ci].flags     = le16(dir + pos + 4u);
            chunks[ci].crc16     = le16(dir + pos + 6u);
            chunks[ci].rel_off   = le32(dir + pos + 8u);
            ci++;
            pos += 12u;
        }
    }
    free(dir);

    sf->fp = fp;
    sf->file_len = flen;
    sf->data_base = (uint64_t)(vfs_hdr_off - data_end);
    sf->files = files;
    sf->file_count = file_count;
    sf->chunks = chunks;
    sf->chunk_count = total_chunks;
    sf->loaded = 1;

    /* Eagerly extract logprint.dll (crypt_tbl @ 0x1400), strindex.dat, and strtable.dat */
    int got_tbl = 0, got_idx = 0, got_tab = 0;
    uint8_t *buf = NULL;
    size_t bsz = 0;
    if (ai6_mb4_sf_vfs_read(sf, "logprint.dll", &buf, &bsz) == 0) {
        if (bsz >= 0x1400u + 1024u) {
            for (int i = 0; i < 256; i++) sf->crypt_tbl[i] = le32(buf + 0x1400u + (size_t)i * 4u);
            got_tbl = 1;
        }
        free(buf);
    }
    if (ai6_mb4_sf_vfs_read(sf, "strtable.dat", &buf, &bsz) == 0) {
        sf->strtable = buf;
        sf->strtable_size = bsz;
        got_tab = 1;
    }
    if (ai6_mb4_sf_vfs_read(sf, "strindex.dat", &buf, &bsz) == 0) {
        uint32_t max_e = (uint32_t)(bsz / 8u);
        uint32_t cnt = 0;
        for (uint32_t i = 0; i < max_e; i++) {
            uint32_t h = le32(buf + (size_t)i * 8u);
            if (h == 0) break;
            cnt++;
        }
        if (cnt > 0) {
            sf->str_entries = (Ai6Mb4SfStrEntry *)malloc((size_t)cnt * sizeof(Ai6Mb4SfStrEntry));
            if (sf->str_entries) {
                for (uint32_t i = 0; i < cnt; i++) {
                    sf->str_entries[i].hash   = le32(buf + (size_t)i * 8u + 0u);
                    sf->str_entries[i].offset = le32(buf + (size_t)i * 8u + 4u);
                }
                qsort(sf->str_entries, cnt, sizeof(Ai6Mb4SfStrEntry), cmp_sf_str_entry);
                sf->str_entry_count = cnt;
                got_idx = 1;
            }
        }
        free(buf);
    }
    sf->has_str_table = (got_tbl && got_idx && got_tab) ? 1 : 0;
    return 0;
}

const char *ai6_mb4_sf_lookup(const Ai6Mb4SfExpress *sf, const char *raw_sjis) {
    if (!sf || !sf->loaded || !sf->has_str_table || !raw_sjis || !raw_sjis[0]) return NULL;
    uint32_t s1 = 0x7FED7FEDu;
    uint32_t s2 = 0xEEEEEEEEu;
    for (const uint8_t *p = (const uint8_t *)raw_sjis; *p; p++) {
        uint32_t c = *p;
        s1 = sf->crypt_tbl[c] ^ (s1 + s2);
        s2 = c + s1 + s2 + (s2 << 5) + 3u;
    }
    uint32_t lo = 0, hi = sf->str_entry_count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        uint32_t mh = sf->str_entries[mid].hash;
        if (mh < s1) lo = mid + 1u;
        else if (mh > s1) hi = mid;
        else {
            uint32_t off = sf->str_entries[mid].offset;
            if (off >= sf->strtable_size) return NULL;
            return (const char *)(sf->strtable + off);
        }
    }
    return NULL;
}

int ai6_mb4_sf_vfs_read(Ai6Mb4SfExpress *sf, const char *name, uint8_t **out_data, size_t *out_size) {
    *out_data = NULL;
    *out_size = 0;
    if (!sf || !sf->loaded || !sf->fp || !name || !name[0]) return -1;
    const char *bn = mb4_base_name(name);
    for (uint32_t i = 0; i < sf->file_count; i++) {
        if (strcasecmp(mb4_base_name(sf->files[i].name), bn) == 0) {
            return mb4_read_chunks(sf->fp, sf->file_len, sf->data_base,
                                   sf->chunks + sf->files[i].chunk_start,
                                   sf->files[i].num_chunks, sf->files[i].file_size,
                                   sf->vfs_key, sf->sbox, 0,
                                   out_data, out_size);
        }
    }
    return -1;
}
