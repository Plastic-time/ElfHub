#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#define PL_MPEG_IMPLEMENTATION
#include "third_party/pl_mpeg.h"
#include "ai6_mov.h"
#include "ai6_arc.h"

#define AI6_MOV_MAX_DIM 4096
#define AI6_MOV_MAX_VSD_BYTES (256ULL * 1024ULL * 1024ULL)

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int ai6_mov_parse(const uint8_t *data, size_t size, Ai6MovTable *out) {
    memset(out, 0, sizeof(*out));
    if (!data || size < 4) return -1;

    /* Format B: Kawa2/AI6WIN binary .mov (u32 version==1, video[261], audio[261], count, offsets[]) */
    if (size >= 534 && le32(data) == 1 &&
        memchr(data + 4, 0, 261) && memchr(data + 265, 0, 261)) {
        uint32_t cnt = le32(data + 526);
        if (cnt > 0 && cnt <= AI6_MOV_MAX_ENTRIES && 530u + (size_t)cnt * 4u <= size) {
            const char *vid = (const char *)(data + 4);
            const char *aud = (const char *)(data + 265);
            out->count = (int)cnt;
            for (uint32_t i = 0; i < cnt; i++) {
                uint32_t ip = le32(data + 530 + (size_t)i * 4u);
                if (ip < 530u + cnt * 4u || (size_t)ip > size || size - (size_t)ip < 12u) continue;
                Ai6MovEntry *e = &out->entries[i];
                snprintf(e->vsd_name, sizeof(e->vsd_name), "%s", vid);
                snprintf(e->wav_name, sizeof(e->wav_name), "%s", aud);
                e->valid = 1;
                e->start_frame = 0;
                e->end_frame = 0;
                e->loop = 0;
                for (size_t p = (size_t)ip, guard = 0; p <= size && size - p >= 12u && guard < 128; p += 12u, guard++) {
                    uint32_t op = le32(data + p);
                    int32_t a = (int32_t)le32(data + p + 4);
                    int32_t b = (int32_t)le32(data + p + 8);
                    if (op == 0 && b > a) {
                        if (e->end_frame == 0) { e->start_frame = a; e->end_frame = b; }
                        else if (b > e->end_frame) { e->end_frame = b; }
                    } else if (op == 2 || op == 4) {
                        e->loop = 1;
                        break;
                    } else if (op == 3 || op == 5) {
                        break;
                    }
                }
            }
            return 0;
        }
    }

    /* Format A: Biniku text-token .mov (u32 count, u32 offsets[], null-separated tokens) */
    uint32_t n = le32(data);
    if (n == 0 || n > AI6_MOV_MAX_ENTRIES || 4u + (size_t)n * 4u > size) return -1;
    out->count = (int)n;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t off = le32(data + 4 + (size_t)i * 4u);
        uint32_t end = (i + 1u < n) ? le32(data + 4 + (size_t)(i + 1u) * 4u) : (uint32_t)size;
        if (off >= size || end > size || end <= off) continue;

        /* Extract null-separated ASCII tokens safely into bounded NUL-terminated buffers */
        char toks[12][128];
        int ntok = 0;
        size_t p = (size_t)off;
        size_t end_sz = (size_t)end;
        while (p < end_sz && ntok < 12) {
            if (data[p] == 0) { p++; continue; }
            size_t start = p;
            while (p < end_sz && data[p] != 0) p++;
            size_t tlen = p - start;
            if (tlen >= sizeof(toks[ntok])) tlen = sizeof(toks[ntok]) - 1u;
            memcpy(toks[ntok], data + start, tlen);
            toks[ntok][tlen] = 0;
            ntok++;
        }
        if (ntok >= 6 && strcmp(toks[0], "movie") == 0) {
            Ai6MovEntry *e = &out->entries[i];
            e->valid = 1;
            snprintf(e->vsd_name, sizeof(e->vsd_name), "%s", toks[1]);
            snprintf(e->wav_name, sizeof(e->wav_name), "%s", toks[2]);
            e->start_frame = atoi(toks[3]);
            e->end_frame   = atoi(toks[4]);
            e->loop        = atoi(toks[5]);
            e->wait_end    = (ntok >= 7 && strcmp(toks[6], "wait") == 0) ? 1 : 0;
        }
    }
    return 0;
}

void ai6_movie_init(Ai6MoviePlayer *mp) {
    memset(mp, 0, sizeof(*mp));
    mp->cur_entry = -1;
    mp->pending_entry = -1;
    mp->fps = 60000.0 / 1001.0;
}

void ai6_movie_set_reader(Ai6MoviePlayer *mp, Ai6MovieFileReader reader, void *ctx) {
    if (!mp) return;
    mp->reader = reader;
    mp->reader_ctx = ctx;
}

void ai6_movie_stop(Ai6MoviePlayer *mp) {
    if (!mp) return;
    if (mp->plm) { plm_destroy(mp->plm); mp->plm = NULL; }
    free(mp->vsd_mpg);
    mp->vsd_mpg = NULL;
    mp->vsd_mpg_size = 0;
    mp->loaded_vsd[0] = 0;
    mp->active = 0;
    mp->cur_entry = -1;
    mp->pending_entry = -1;
    mp->frame_index = 0;
    mp->frame_accum_sec = 0.0;
}

void ai6_movie_free(Ai6MoviePlayer *mp) {
    if (!mp) return;
    ai6_movie_stop(mp);
    free(mp->bgra);
    mp->bgra = NULL;
    mp->width = mp->height = 0;
}

int ai6_movie_load_mov(Ai6MoviePlayer *mp, const uint8_t *mov_data, size_t mov_size) {
    if (!mp) return -1;
    ai6_movie_stop(mp);
    return ai6_mov_parse(mov_data, mov_size, &mp->table);
}

static int find_vsd_file(const char *game_dir, const char *vsd_name, char *out_path, size_t out_cap) {
    if (!game_dir || !vsd_name || !vsd_name[0]) return -1;
    if (ai6_find_file_ci(game_dir, vsd_name, out_path, out_cap) == 0) return 0;

    static const char *k_subdirs[] = {
        "movie", "mov", "ELFIMAGE", "ELFIMAGE/movie", "ELFIMAGE/mov", "data"
    };
    char sub[320];
    for (size_t i = 0; i < sizeof(k_subdirs) / sizeof(k_subdirs[0]); i++) {
        if ((size_t)snprintf(sub, sizeof(sub), "%s/%s", k_subdirs[i], vsd_name) < sizeof(sub)) {
            if (ai6_find_file_ci(game_dir, sub, out_path, out_cap) == 0) return 0;
        }
    }

    return -1;
}

static int read_vsd_from_file(const char *path, uint8_t **out_buf, size_t *out_len) {
    *out_buf = NULL;
    *out_len = 0;
    FILE *fp = fopen(path, "rb");
    if (!fp) return -1;
    if (fseeko(fp, 0, SEEK_END) != 0) { fclose(fp); return -1; }
    off_t flen_off = ftello(fp);
    if (flen_off < 16 || fseeko(fp, 0, SEEK_SET) != 0) { fclose(fp); return -1; }
    uint64_t flen = (uint64_t)flen_off;

    uint8_t hdr[8];
    if (fread(hdr, 1, 8, fp) != 8) { fclose(fp); return -1; }
    uint64_t data_off = 0;
    if (memcmp(hdr, "VSD1", 4) == 0) {
        uint32_t pre_len = le32(hdr + 4);
        data_off = 8ULL + (uint64_t)pre_len;
        if (data_off >= flen) { fclose(fp); return -1; }
    } else if (hdr[0] == 0x00 && hdr[1] == 0x00 && hdr[2] == 0x01 && (hdr[3] == 0xBA || hdr[3] == 0xB3)) {
        data_off = 0;
    } else {
        fclose(fp);
        return -1;
    }

    uint64_t mpg_u64 = flen - data_off;
    if (mpg_u64 == 0 || mpg_u64 > AI6_MOV_MAX_VSD_BYTES) { fclose(fp); return -1; }
    size_t mpg_len = (size_t)mpg_u64;
    uint8_t *buf = (uint8_t *)malloc(mpg_len);
    if (!buf) { fclose(fp); return -1; }
    if (fseeko(fp, (off_t)data_off, SEEK_SET) != 0 || fread(buf, 1, mpg_len, fp) != mpg_len) {
        free(buf);
        fclose(fp);
        return -1;
    }
    fclose(fp);
    *out_buf = buf;
    *out_len = mpg_len;
    return 0;
}

static int extract_mpeg_from_buffer(uint8_t *raw, size_t raw_size, uint8_t **out_buf, size_t *out_len) {
    *out_buf = NULL;
    *out_len = 0;
    if (!raw || raw_size < 16 || raw_size > AI6_MOV_MAX_VSD_BYTES) {
        free(raw);
        return -1;
    }
    if (memcmp(raw, "VSD1", 4) == 0) {
        uint32_t pre_len = le32(raw + 4);
        uint64_t data_off = 8ULL + (uint64_t)pre_len;
        if (data_off >= (uint64_t)raw_size) { free(raw); return -1; }
        size_t mpg_len = raw_size - (size_t)data_off;
        memmove(raw, raw + (size_t)data_off, mpg_len);
        *out_buf = raw;
        *out_len = mpg_len;
        return 0;
    }
    if (raw[0] == 0x00 && raw[1] == 0x00 && raw[2] == 0x01 && (raw[3] == 0xBA || raw[3] == 0xB3)) {
        *out_buf = raw;
        *out_len = raw_size;
        return 0;
    }
    free(raw);
    return -1;
}

static int open_vsd_file(Ai6MoviePlayer *mp, const char *game_dir, const char *vsd_name) {
    if (mp->plm && strcasecmp(mp->loaded_vsd, vsd_name) == 0) {
        return 0; /* already loaded */
    }
    if (mp->plm) { plm_destroy(mp->plm); mp->plm = NULL; }
    free(mp->vsd_mpg);
    mp->vsd_mpg = NULL;
    mp->vsd_mpg_size = 0;
    mp->loaded_vsd[0] = 0;
    mp->active = 0;
    mp->cur_entry = -1;
    mp->pending_entry = -1;

    uint8_t *buf = NULL;
    size_t mpg_len = 0;
    char path[768];
    if (find_vsd_file(game_dir, vsd_name, path, sizeof(path)) == 0) {
        if (read_vsd_from_file(path, &buf, &mpg_len) != 0) return -1;
    } else if (mp->reader) {
        uint8_t *raw = NULL;
        size_t raw_sz = 0;
        if (mp->reader(mp->reader_ctx, vsd_name, &raw, &raw_sz) != 0) return -1;
        if (extract_mpeg_from_buffer(raw, raw_sz, &buf, &mpg_len) != 0) return -1;
    } else {
        return -1;
    }

    plm_t *plm = plm_create_with_memory(buf, mpg_len, 0);
    if (!plm) { free(buf); return -1; }
    plm_set_audio_enabled(plm, 0);
    plm_set_loop(plm, 0);

    int w = plm_get_width(plm);
    int h = plm_get_height(plm);
    if (w <= 0 || h <= 0 || w > AI6_MOV_MAX_DIM || h > AI6_MOV_MAX_DIM) {
        plm_destroy(plm);
        free(buf);
        return -1;
    }

    if (w != mp->width || h != mp->height || !mp->bgra) {
        uint8_t *nb = (uint8_t *)calloc((size_t)w * (size_t)h, 4u);
        if (!nb) {
            plm_destroy(plm);
            free(buf);
            return -1;
        }
        free(mp->bgra);
        mp->bgra = nb;
        mp->width = w;
        mp->height = h;
    }
    mp->vsd_mpg = buf;
    mp->vsd_mpg_size = mpg_len;
    mp->plm = plm;
    mp->fps = plm_get_framerate(plm);
    if (mp->fps < 1.0 || mp->fps > 120.0) mp->fps = 60000.0 / 1001.0;
    snprintf(mp->loaded_vsd, sizeof(mp->loaded_vsd), "%.127s", vsd_name);
    mp->frame_index = -1;
    return 0;
}

static int convert_frame_to_bgra(Ai6MoviePlayer *mp, plm_frame_t *frame) {
    if (!mp || !frame) return 0;
    int fw = (int)frame->width;
    int fh = (int)frame->height;
    if (fw <= 0 || fh <= 0 || fw > AI6_MOV_MAX_DIM || fh > AI6_MOV_MAX_DIM) return 0;
    if (fw != mp->width || fh != mp->height || !mp->bgra) {
        uint8_t *nb = (uint8_t *)calloc((size_t)fw * (size_t)fh, 4u);
        if (!nb) return 0;
        free(mp->bgra);
        mp->bgra = nb;
        mp->width = fw;
        mp->height = fh;
    }
    plm_frame_to_bgra(frame, mp->bgra, mp->width * 4);
    size_t npix = (size_t)mp->width * (size_t)mp->height;
    for (size_t i = 0; i < npix; i++) {
        mp->bgra[i * 4u + 3u] = 255;
    }
    return 1;
}

static int decode_one_frame(Ai6MoviePlayer *mp) {
    if (!mp->plm) return 0;
    plm_frame_t *frame = plm_decode_video(mp->plm);
    if (!frame) return 0;
    mp->frame_index++;
    return convert_frame_to_bgra(mp, frame);
}

static void rewind_to_frame(Ai6MoviePlayer *mp, int target_frame) {
    if (!mp->plm) return;
    if (target_frame < 0) target_frame = 0;
    if (mp->frame_index < 0 || target_frame <= mp->frame_index) {
        plm_rewind(mp->plm);
        mp->frame_index = -1;
    }
    plm_frame_t *last_frame = NULL;
    while (mp->frame_index < target_frame) {
        plm_frame_t *frame = plm_decode_video(mp->plm);
        if (!frame) break;
        mp->frame_index++;
        last_frame = frame;
    }
    if (last_frame) {
        convert_frame_to_bgra(mp, last_frame);
    }
}

int ai6_movie_play_entry(Ai6MoviePlayer *mp, const char *game_dir, int entry_idx) {
    if (!mp || entry_idx < 0 || entry_idx >= mp->table.count) return -1;
    const Ai6MovEntry *e = &mp->table.entries[entry_idx];
    if (!e->valid) return -1;
    if (open_vsd_file(mp, game_dir, e->vsd_name) != 0) return -1;
    mp->cur_entry = entry_idx;
    mp->pending_entry = -1;
    mp->active = 1;
    mp->paused = 0;
    mp->frame_accum_sec = 0.0;
    rewind_to_frame(mp, e->start_frame);
    return 0;
}

int ai6_movie_play_vsd_direct(Ai6MoviePlayer *mp, const char *game_dir, const char *vsd_name,
                              int start_frame, int end_frame, int loop) {
    if (!mp || !vsd_name) return -1;
    memset(&mp->table, 0, sizeof(mp->table));
    mp->table.count = 1;
    mp->table.entries[0].valid = 1;
    snprintf(mp->table.entries[0].vsd_name, sizeof(mp->table.entries[0].vsd_name), "%.127s", vsd_name);
    mp->table.entries[0].start_frame = start_frame;
    mp->table.entries[0].end_frame = end_frame;
    mp->table.entries[0].loop = loop;
    return ai6_movie_play_entry(mp, game_dir, 0);
}

int ai6_movie_update(Ai6MoviePlayer *mp, double dt_sec) {
    if (!mp || !mp->active || !mp->plm || mp->paused) return 0;
    if (mp->cur_entry < 0 || mp->cur_entry >= mp->table.count) return 0;
    const Ai6MovEntry *e = &mp->table.entries[mp->cur_entry];
    double frame_dur = 1.0 / (mp->fps > 1.0 ? mp->fps : 60.0);
    mp->frame_accum_sec += dt_sec;
    int decoded = 0;
    int steps = 0;
    while (mp->frame_accum_sec >= frame_dur && steps < 4) {
        mp->frame_accum_sec -= frame_dur;
        steps++;
        if (e->end_frame > 0 && mp->frame_index >= e->end_frame) {
            if (e->loop) {
                rewind_to_frame(mp, e->start_frame);
                decoded = 1;
            } else {
                mp->active = 0;
                return 2;
            }
        } else {
            if (!decode_one_frame(mp)) {
                if (e->loop) {
                    rewind_to_frame(mp, e->start_frame);
                    decoded = 1;
                } else {
                    mp->active = 0;
                    return 2;
                }
            } else {
                decoded = 1;
            }
        }
    }
    return decoded;
}
