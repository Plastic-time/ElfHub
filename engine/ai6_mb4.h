#ifndef AI6_MB4_H
#define AI6_MB4_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* ---- MoleBox 4: ningen_debris (.kyuu string table in debris_chs.exe) ---- */

typedef struct {
    uint32_t hash;
    uint32_t va;
} Ai6Mb4KyuuEntry;

typedef struct {
    int loaded;
    uint8_t *buf;
    size_t buf_size;
    uint32_t va_base;
    uint32_t htab[256];
    const Ai6Mb4KyuuEntry *entries;
    uint32_t entry_count;
} Ai6Mb4Kyuu;

/* ---- MoleBox 4: shared chunk descriptor ---- */

typedef struct {
    uint16_t comp_sz;
    uint16_t uncomp_sz;
    uint16_t flags;
    uint16_t crc16;
    uint32_t rel_off;
} Ai6Mb4Chunk;

/* ---- MoleBox 4: ningen_debris VFS overlay (debris_chs.dat) ---- */

typedef struct {
    uint32_t name_crc32;
    uint8_t  name_md5[16];
    uint32_t file_size;
    uint32_t chunk_start;
    uint32_t num_chunks;
} Ai6Mb4VfsEntry;

typedef struct {
    int loaded;
    FILE *fp;
    uint64_t file_len;
    uint64_t data_base;
    uint8_t key[16];
    Ai6Mb4VfsEntry *entries;
    uint32_t entry_count;
    Ai6Mb4Chunk *chunks;
    uint32_t chunk_count;
} Ai6Mb4Vfs;

/* ---- MoleBox 4: gatenkei STELPACK (SF-Express.exe) ---- */

typedef struct {
    uint32_t hash;
    uint32_t offset;
} Ai6Mb4SfStrEntry;

typedef struct {
    char name[128];
    uint32_t file_size;
    uint32_t chunk_start;
    uint32_t num_chunks;
} Ai6Mb4SfFileEntry;

typedef struct {
    int loaded;
    int has_str_table;
    FILE *fp;
    uint64_t file_len;
    uint64_t data_base;
    uint8_t sbox[256];
    uint8_t vfs_key[16];
    Ai6Mb4SfFileEntry *files;
    uint32_t file_count;
    Ai6Mb4Chunk *chunks;
    uint32_t chunk_count;
    uint32_t crypt_tbl[256];
    Ai6Mb4SfStrEntry *str_entries;
    uint32_t str_entry_count;
    uint8_t *strtable;
    size_t strtable_size;
} Ai6Mb4SfExpress;

/* debris_chs.exe (.kyuu) */
int  ai6_mb4_kyuu_open(Ai6Mb4Kyuu *k, const char *exe_path);
void ai6_mb4_kyuu_close(Ai6Mb4Kyuu *k);
const char *ai6_mb4_kyuu_lookup(const Ai6Mb4Kyuu *k, const char *raw_sjis, uint32_t str_ip);

/* debris_chs.dat VFS overlay */
int  ai6_mb4_vfs_open(Ai6Mb4Vfs *v, const char *dat_path);
void ai6_mb4_vfs_close(Ai6Mb4Vfs *v);
int  ai6_mb4_vfs_read(Ai6Mb4Vfs *v, const char *name, uint8_t **out_data, size_t *out_size);

/* gatenkei SF-Express.exe (STELPACK VFS + logprint.dll + strindex.dat + strtable.dat) */
int  ai6_mb4_sf_open(Ai6Mb4SfExpress *sf, const char *exe_path);
void ai6_mb4_sf_close(Ai6Mb4SfExpress *sf);
const char *ai6_mb4_sf_lookup(const Ai6Mb4SfExpress *sf, const char *raw_sjis);
int  ai6_mb4_sf_vfs_read(Ai6Mb4SfExpress *sf, const char *name, uint8_t **out_data, size_t *out_size);

#endif /* AI6_MB4_H */
