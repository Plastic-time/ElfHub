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

/* Bit-exact decoder snapshot captured at a looping segment's start_frame.
 * Restoring this ~2.2 MB snapshot on loop wrap takes <0.5 ms with 0 decoded frames,
 * eliminating the 300-900 ms main-thread freeze from decoding 0..start_frame from scratch. */
typedef struct {
    size_t y_off;
    size_t cr_off;
    size_t cb_off;
} Ai6PlmFrameOffsets;

struct Ai6MovieCheckpoint {
    int valid;
    int frame_index;
    int returned_slot; /* 0=frame_current, 1=frame_forward, 2=frame_backward */

    /* plm_t scalar state */
    double plm_time;
    int    plm_has_ended;
    int    plm_loop;
    int    plm_has_decoders;
    int    plm_video_packet_type;

    /* plm_demux_t + demux->buffer (fixed memory pointing at mp->vsd_mpg) */
    size_t       demux_bit_index;
    size_t       demux_length;
    int          demux_has_ended;
    double       demux_scr;
    double       demux_last_pts;
    double       demux_start_time;
    double       demux_duration;
    int          demux_start_code;
    int          demux_has_pack_hdr;
    int          demux_has_sys_hdr;
    int          demux_has_headers;
    int          demux_num_audio;
    int          demux_num_video;
    plm_packet_t demux_cur_pkt;
    plm_packet_t demux_next_pkt;

    /* plm->video_buffer ring state */
    size_t   vb_bit_index;
    size_t   vb_length;
    size_t   vb_total_size;
    int      vb_has_ended;
    int      vb_discard_read;
    uint8_t *vb_bytes;
    size_t   vb_cap;

    /* plm->video_decoder scalar + YUV420 reference frames (3 frames = 9 planes) */
    plm_video_t        video_state;
    Ai6PlmFrameOffsets off_current;
    Ai6PlmFrameOffsets off_forward;
    Ai6PlmFrameOffsets off_backward;
    uint8_t           *frames_data;
    size_t             frames_bytes;
};

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void checkpoint_invalidate(Ai6MoviePlayer *mp) {
    if (mp && mp->ckpt) mp->ckpt->valid = 0;
}

static void checkpoint_free(Ai6MoviePlayer *mp) {
    if (!mp || !mp->ckpt) return;
    free(mp->ckpt->vb_bytes);
    free(mp->ckpt->frames_data);
    free(mp->ckpt);
    mp->ckpt = NULL;
}

static int frame_offsets_valid(const plm_video_t *v, const plm_frame_t *f,
                               size_t total_bytes, Ai6PlmFrameOffsets *out) {
    if (!v || !v->frames_data || !f || !f->y.data || !f->cr.data || !f->cb.data) return 0;
    const uint8_t *base = v->frames_data;
    if (f->y.data < base || f->cr.data < base || f->cb.data < base) return 0;
    size_t yo  = (size_t)(f->y.data  - base);
    size_t cro = (size_t)(f->cr.data - base);
    size_t cbo = (size_t)(f->cb.data - base);
    if (yo >= total_bytes || cro >= total_bytes || cbo >= total_bytes) return 0;
    out->y_off = yo;
    out->cr_off = cro;
    out->cb_off = cbo;
    return 1;
}

static void checkpoint_save(Ai6MoviePlayer *mp, plm_frame_t *ret_frame) {
    if (!mp || !mp->plm || !ret_frame || mp->frame_index < 0) return;
    plm_t *plm = mp->plm;
    if (!plm->demux || !plm->demux->buffer || !plm->video_buffer || !plm->video_decoder) return;
    plm_video_t *v = plm->video_decoder;
    if (!v->has_sequence_header || !v->frames_data) return;

    int slot = -1;
    if (ret_frame == &v->frame_current) slot = 0;
    else if (ret_frame == &v->frame_forward) slot = 1;
    else if (ret_frame == &v->frame_backward) slot = 2;
    else return;

    size_t luma_sz = (size_t)v->luma_width * (size_t)v->luma_height;
    size_t chroma_sz = (size_t)v->chroma_width * (size_t)v->chroma_height;
    size_t total_frames_bytes = (luma_sz + 2u * chroma_sz) * 3u;
    if (total_frames_bytes == 0 || total_frames_bytes > 64u * 1024u * 1024u) return;

    Ai6PlmFrameOffsets oc, of, ob;
    if (!frame_offsets_valid(v, &v->frame_current, total_frames_bytes, &oc) ||
        !frame_offsets_valid(v, &v->frame_forward, total_frames_bytes, &of) ||
        !frame_offsets_valid(v, &v->frame_backward, total_frames_bytes, &ob)) {
        return;
    }

    if (!mp->ckpt) {
        mp->ckpt = (struct Ai6MovieCheckpoint *)calloc(1, sizeof(struct Ai6MovieCheckpoint));
        if (!mp->ckpt) return;
    }
    struct Ai6MovieCheckpoint *c = mp->ckpt;
    c->valid = 0;

    plm_buffer_t *vb = plm->video_buffer;
    if (vb->length > c->vb_cap) {
        size_t ncap = vb->length > 65536u ? vb->length : 65536u;
        uint8_t *nb = (uint8_t *)realloc(c->vb_bytes, ncap);
        if (!nb) return;
        c->vb_bytes = nb;
        c->vb_cap = ncap;
    }
    if (total_frames_bytes != c->frames_bytes || !c->frames_data) {
        uint8_t *nf = (uint8_t *)realloc(c->frames_data, total_frames_bytes);
        if (!nf) return;
        c->frames_data = nf;
        c->frames_bytes = total_frames_bytes;
    }

    c->frame_index = mp->frame_index;
    c->returned_slot = slot;

    c->plm_time              = plm->time;
    c->plm_has_ended         = plm->has_ended;
    c->plm_loop              = plm->loop;
    c->plm_has_decoders      = plm->has_decoders;
    c->plm_video_packet_type = plm->video_packet_type;

    plm_demux_t *d = plm->demux;
    c->demux_bit_index    = d->buffer->bit_index;
    c->demux_length       = d->buffer->length;
    c->demux_has_ended    = d->buffer->has_ended;
    c->demux_scr          = d->system_clock_ref;
    c->demux_last_pts     = d->last_decoded_pts;
    c->demux_start_time   = d->start_time;
    c->demux_duration     = d->duration;
    c->demux_start_code   = d->start_code;
    c->demux_has_pack_hdr = d->has_pack_header;
    c->demux_has_sys_hdr  = d->has_system_header;
    c->demux_has_headers  = d->has_headers;
    c->demux_num_audio    = d->num_audio_streams;
    c->demux_num_video    = d->num_video_streams;
    c->demux_cur_pkt      = d->current_packet;
    c->demux_next_pkt     = d->next_packet;

    c->vb_bit_index    = vb->bit_index;
    c->vb_length       = vb->length;
    c->vb_total_size   = vb->total_size;
    c->vb_has_ended    = vb->has_ended;
    c->vb_discard_read = vb->discard_read_bytes;
    if (vb->length > 0 && vb->bytes) {
        memcpy(c->vb_bytes, vb->bytes, vb->length);
    }

    c->video_state  = *v;
    c->off_current  = oc;
    c->off_forward  = of;
    c->off_backward = ob;
    memcpy(c->frames_data, v->frames_data, total_frames_bytes);
    c->valid = 1;
}

static plm_frame_t *checkpoint_restore(Ai6MoviePlayer *mp, int target_frame) {
    if (!mp || !mp->ckpt || !mp->ckpt->valid || mp->ckpt->frame_index != target_frame) return NULL;
    plm_t *plm = mp->plm;
    if (!plm || !plm->demux || !plm->demux->buffer || !plm->video_buffer || !plm->video_decoder) return NULL;
    plm_video_t *v = plm->video_decoder;
    if (!v->has_sequence_header || !v->frames_data) return NULL;

    const struct Ai6MovieCheckpoint *c = mp->ckpt;
    plm_buffer_t *vb = plm->video_buffer;
    if (c->vb_length > vb->capacity) {
        uint8_t *nb = (uint8_t *)realloc(vb->bytes, c->vb_length);
        if (!nb) return NULL;
        vb->bytes = nb;
        vb->capacity = c->vb_length;
    }

    plm->time              = c->plm_time;
    plm->has_ended         = c->plm_has_ended;
    plm->loop              = c->plm_loop;
    plm->has_decoders      = c->plm_has_decoders;
    plm->video_packet_type = c->plm_video_packet_type;

    plm_demux_t *d = plm->demux;
    d->buffer->bit_index = c->demux_bit_index;
    d->buffer->length    = c->demux_length;
    d->buffer->has_ended = c->demux_has_ended;
    d->system_clock_ref  = c->demux_scr;
    d->last_decoded_pts  = c->demux_last_pts;
    d->start_time        = c->demux_start_time;
    d->duration          = c->demux_duration;
    d->start_code        = c->demux_start_code;
    d->has_pack_header   = c->demux_has_pack_hdr;
    d->has_system_header = c->demux_has_sys_hdr;
    d->has_headers       = c->demux_has_headers;
    d->num_audio_streams = c->demux_num_audio;
    d->num_video_streams = c->demux_num_video;
    d->current_packet    = c->demux_cur_pkt;
    d->next_packet       = c->demux_next_pkt;

    vb->bit_index          = c->vb_bit_index;
    vb->length             = c->vb_length;
    vb->total_size         = c->vb_total_size;
    vb->has_ended          = c->vb_has_ended;
    vb->discard_read_bytes = c->vb_discard_read;
    if (c->vb_length > 0 && vb->bytes && c->vb_bytes) {
        memcpy(vb->bytes, c->vb_bytes, c->vb_length);
    }

    plm_buffer_t *live_vb = v->buffer;
    int live_destroy = v->destroy_buffer_when_done;
    uint8_t *live_frames = v->frames_data;
    *v = c->video_state;
    v->buffer = live_vb;
    v->destroy_buffer_when_done = live_destroy;
    v->frames_data = live_frames;
    memcpy(v->frames_data, c->frames_data, c->frames_bytes);

    v->frame_current.y.data  = v->frames_data + c->off_current.y_off;
    v->frame_current.cr.data = v->frames_data + c->off_current.cr_off;
    v->frame_current.cb.data = v->frames_data + c->off_current.cb_off;
    v->frame_forward.y.data  = v->frames_data + c->off_forward.y_off;
    v->frame_forward.cr.data = v->frames_data + c->off_forward.cr_off;
    v->frame_forward.cb.data = v->frames_data + c->off_forward.cb_off;
    v->frame_backward.y.data  = v->frames_data + c->off_backward.y_off;
    v->frame_backward.cr.data = v->frames_data + c->off_backward.cr_off;
    v->frame_backward.cb.data = v->frames_data + c->off_backward.cb_off;

    mp->frame_index = c->frame_index;
    if (c->returned_slot == 0) return &v->frame_current;
    if (c->returned_slot == 1) return &v->frame_forward;
    return &v->frame_backward;
}

static void sync_entry_primary_fields(Ai6MovEntry *e) {
    if (!e || e->seg_count <= 0) return;
    const Ai6MovSeg *s0 = &e->segs[0];
    e->valid = 1;
    snprintf(e->vsd_name, sizeof(e->vsd_name), "%s", s0->vsd_name);
    snprintf(e->wav_name, sizeof(e->wav_name), "%s", s0->wav_name);
    e->start_frame = s0->start_frame;
    e->end_frame   = s0->end_frame;
    e->loop        = s0->loop;
}

int ai6_mov_parse(const uint8_t *data, size_t size, Ai6MovTable *out) {
    memset(out, 0, sizeof(*out));
    if (!data || size < 4) return -1;

    /* Format B: Kawa2 (ver==1, 12-byte ops) & Ningen Debris / late-AI6WIN (ver==2, 276-byte ops)
     * Header: u32 version, char video[261], char legacy_audio[261], u32 count, u32 offsets[count] */
    uint32_t hdr_ver = le32(data);
    if (size >= 534 && (hdr_ver == 1u || hdr_ver == 2u) &&
        memchr(data + 4, 0, 261) && memchr(data + 265, 0, 261)) {
        uint32_t cnt = le32(data + 526);
        if (cnt > 0 && cnt <= AI6_MOV_MAX_ENTRIES && 530u + (size_t)cnt * 4u <= size) {
            const char *vid = (const char *)(data + 4);
            const char *aud = (const char *)(data + 265);
            out->count = (int)cnt;
            size_t table_end = 530u + (size_t)cnt * 4u;

            if (hdr_ver == 2u) {
                /* Late-AI6WIN (AI6WIN.exe 0x47e3b0): 0x114 (276)-byte command records:
                 * +0x00 op, +0x04 p1, +0x08 p2, +0x0c str_arg[264] */
                for (uint32_t i = 0; i < cnt; i++) {
                    uint32_t ip = le32(data + 530 + (size_t)i * 4u);
                    if (ip < table_end || (size_t)ip > size || size - (size_t)ip < 276u) continue;
                    size_t end_p = size;
                    if (i + 1u < cnt) {
                        uint32_t nip = le32(data + 530 + (size_t)(i + 1u) * 4u);
                        if (nip > ip && (size_t)nip <= size) end_p = (size_t)nip;
                    }
                    Ai6MovEntry *e = &out->entries[i];
                    char cur_wav[128];
                    snprintf(cur_wav, sizeof(cur_wav), "%s", aud);
                    int entry_loop = 0;
                    for (size_t p = (size_t)ip, guard = 0;
                         p + 276u <= end_p && guard < 128; p += 276u, guard++) {
                        uint32_t op = le32(data + p);
                        int32_t a = (int32_t)le32(data + p + 4);
                        int32_t b = (int32_t)le32(data + p + 8);
                        if (op == 5u) {
                            const uint8_t *sp = data + p + 12u;
                            size_t slen = 0;
                            while (slen < 127u && slen < 264u && sp[slen] != 0) slen++;
                            memcpy(cur_wav, sp, slen);
                            cur_wav[slen] = 0;
                        } else if (op == 0u && b >= a) {
                            if (e->seg_count < AI6_MOV_MAX_SEGS) {
                                Ai6MovSeg *seg = &e->segs[e->seg_count++];
                                snprintf(seg->vsd_name, sizeof(seg->vsd_name), "%s", vid);
                                snprintf(seg->wav_name, sizeof(seg->wav_name), "%s", cur_wav);
                                seg->start_frame = a;
                                seg->end_frame   = b;
                                seg->loop        = 0;
                            }
                        } else if (op == 2u || op == 4u) {
                            entry_loop = 1;
                            break;
                        } else if (op == 3u) {
                            break;
                        }
                    }
                    if (e->seg_count == 0 && vid[0]) {
                        Ai6MovSeg *seg = &e->segs[e->seg_count++];
                        snprintf(seg->vsd_name, sizeof(seg->vsd_name), "%s", vid);
                        snprintf(seg->wav_name, sizeof(seg->wav_name), "%s", cur_wav);
                        seg->start_frame = 0;
                        seg->end_frame   = 0;
                        seg->loop        = entry_loop;
                    }
                    if (entry_loop) {
                        for (int s = 0; s < e->seg_count; s++) e->segs[s].loop = 1;
                    }
                    sync_entry_primary_fields(e);
                }
                return 0;
            }

            /* Format B ver==1: 12-byte command records */
            for (uint32_t i = 0; i < cnt; i++) {
                uint32_t ip = le32(data + 530 + (size_t)i * 4u);
                if (ip < table_end || (size_t)ip > size || size - (size_t)ip < 12u) continue;
                Ai6MovEntry *e = &out->entries[i];
                int start_f = 0, end_f = 0, loop_f = 0;
                for (size_t p = (size_t)ip, guard = 0;
                     p <= size && size - p >= 12u && guard < 128; p += 12u, guard++) {
                    uint32_t op = le32(data + p);
                    int32_t a = (int32_t)le32(data + p + 4);
                    int32_t b = (int32_t)le32(data + p + 8);
                    if (op == 0u && b > a) {
                        if (end_f == 0) { start_f = a; end_f = b; }
                        else if (b > end_f) { end_f = b; }
                    } else if (op == 2u || op == 4u) {
                        loop_f = 1;
                        break;
                    } else if (op == 3u || op == 5u) {
                        break;
                    }
                }
                Ai6MovSeg *seg = &e->segs[e->seg_count++];
                snprintf(seg->vsd_name, sizeof(seg->vsd_name), "%s", vid);
                snprintf(seg->wav_name, sizeof(seg->wav_name), "%s", aud);
                seg->start_frame = start_f;
                seg->end_frame   = end_f;
                seg->loop        = loop_f;
                sync_entry_primary_fields(e);
            }
            return 0;
        }
    }

    /* Format A: Biniku / Biniku Gaiden text-token .mov (u32 count, u32 offsets[], null-separated tokens).
     * Exact AI6WIN.exe (0x44cb20 / 0x44cf20) supports multiple sequential "movie" segments per entry
     * plus optional "pic <stem>", "wait", and "non" tokens. */
    uint32_t n = le32(data);
    if (n == 0 || n > AI6_MOV_MAX_ENTRIES || 4u + (size_t)n * 4u > size) return -1;
    out->count = (int)n;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t off = le32(data + 4 + (size_t)i * 4u);
        uint32_t end = (i + 1u < n) ? le32(data + 4 + (size_t)(i + 1u) * 4u) : (uint32_t)size;
        if (off >= size || end > size || end <= off) continue;

        char toks[64][128];
        int ntok = 0;
        size_t p = (size_t)off;
        size_t end_sz = (size_t)end;
        while (p < end_sz && ntok < 64) {
            if (data[p] == 0) { p++; continue; }
            size_t start = p;
            while (p < end_sz && data[p] != 0) p++;
            size_t tlen = p - start;
            if (tlen >= sizeof(toks[ntok])) tlen = sizeof(toks[ntok]) - 1u;
            memcpy(toks[ntok], data + start, tlen);
            toks[ntok][tlen] = 0;
            ntok++;
        }

        Ai6MovEntry *e = &out->entries[i];
        int t = 0;
        while (t < ntok) {
            if (strcasecmp(toks[t], "movie") == 0 && t + 5 < ntok) {
                if (e->seg_count < AI6_MOV_MAX_SEGS) {
                    Ai6MovSeg *seg = &e->segs[e->seg_count++];
                    snprintf(seg->vsd_name, sizeof(seg->vsd_name), "%s", toks[t + 1]);
                    snprintf(seg->wav_name, sizeof(seg->wav_name), "%s", toks[t + 2]);
                    seg->start_frame = atoi(toks[t + 3]);
                    seg->end_frame   = atoi(toks[t + 4]);
                    seg->loop        = atoi(toks[t + 5]) ? 1 : 0;
                }
                t += 6;
            } else if (strcasecmp(toks[t], "pic") == 0 && t + 1 < ntok) {
                snprintf(e->pic_name, sizeof(e->pic_name), "%.120s.rmt", toks[t + 1]);
                t += 2;
            } else if (strcasecmp(toks[t], "wait") == 0) {
                e->wait_end = 1;
                t += 1;
            } else {
                /* "non" or unknown token */
                t += 1;
            }
        }
        sync_entry_primary_fields(e);
    }
    return 0;
}

void ai6_movie_init(Ai6MoviePlayer *mp) {
    memset(mp, 0, sizeof(*mp));
    mp->cur_entry = -1;
    mp->cur_seg_idx = -1;
    mp->pending_entry = -1;
    mp->fps = 30000.0 / 1001.0;
}

void ai6_movie_set_reader(Ai6MoviePlayer *mp, Ai6MovieFileReader reader, void *ctx) {
    if (!mp) return;
    mp->reader = reader;
    mp->reader_ctx = ctx;
}

void ai6_movie_stop(Ai6MoviePlayer *mp) {
    if (!mp) return;
    checkpoint_free(mp);
    if (mp->plm) { plm_destroy(mp->plm); mp->plm = NULL; }
    free(mp->vsd_mpg);
    mp->vsd_mpg = NULL;
    mp->vsd_mpg_size = 0;
    mp->loaded_vsd[0] = 0;
    mp->active = 0;
    mp->cur_entry = -1;
    mp->cur_seg_idx = -1;
    mp->pending_entry = -1;
    mp->frame_index = 0;
    mp->cur_start = 0;
    mp->cur_end = 0;
    mp->cur_loop = 0;
    mp->cur_wav[0] = 0;
    mp->has_next_seg = 0;
    mp->next_start = 0;
    mp->next_end = 0;
    mp->next_loop = 0;
    mp->next_wav[0] = 0;
    mp->wav_trigger_pending = 0;
    mp->wav_trigger_name[0] = 0;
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

static int alloc_movie_bgra(Ai6MoviePlayer *mp, int w, int h) {
    if (w == mp->width && h == mp->height && mp->bgra) return 1;
    size_t npix = (size_t)w * (size_t)h;
    uint8_t *nb = (uint8_t *)calloc(npix, 4u);
    if (!nb) return 0;
    /* plm_frame_to_bgra never modifies byte 3 (alpha), so initialize alpha=255 once on allocation */
    for (size_t i = 0; i < npix; i++) {
        nb[i * 4u + 3u] = 255;
    }
    free(mp->bgra);
    mp->bgra = nb;
    mp->width = w;
    mp->height = h;
    return 1;
}

static int open_vsd_file(Ai6MoviePlayer *mp, const char *game_dir, const char *vsd_name) {
    if (mp->plm && strcasecmp(mp->loaded_vsd, vsd_name) == 0) {
        return 0; /* already loaded */
    }
    checkpoint_free(mp);
    if (mp->plm) { plm_destroy(mp->plm); mp->plm = NULL; }
    free(mp->vsd_mpg);
    mp->vsd_mpg = NULL;
    mp->vsd_mpg_size = 0;
    mp->loaded_vsd[0] = 0;
    mp->active = 0;
    mp->cur_entry = -1;
    mp->cur_seg_idx = -1;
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

    if (!alloc_movie_bgra(mp, w, h)) {
        plm_destroy(plm);
        free(buf);
        return -1;
    }
    mp->vsd_mpg = buf;
    mp->vsd_mpg_size = mpg_len;
    mp->plm = plm;
    mp->fps = plm_get_framerate(plm);
    if (mp->fps < 1.0 || mp->fps > 120.0) mp->fps = 30000.0 / 1001.0;
    snprintf(mp->loaded_vsd, sizeof(mp->loaded_vsd), "%.127s", vsd_name);
    mp->frame_index = -1;
    return 0;
}

static int convert_frame_to_bgra(Ai6MoviePlayer *mp, plm_frame_t *frame) {
    if (!mp || !frame) return 0;
    int fw = (int)frame->width;
    int fh = (int)frame->height;
    if (fw <= 0 || fh <= 0 || fw > AI6_MOV_MAX_DIM || fh > AI6_MOV_MAX_DIM) return 0;
    if (!alloc_movie_bgra(mp, fw, fh)) return 0;
    plm_frame_to_bgra(frame, mp->bgra, mp->width * 4);
    return 1;
}

static plm_frame_t *seek_to_frame_raw(Ai6MoviePlayer *mp, int target_frame, int want_checkpoint) {
    if (!mp || !mp->plm) return NULL;
    if (target_frame < 0) target_frame = 0;

    /* Fast path: bit-exact O(1) checkpoint restore (<0.5 ms, 0 frames decoded!) */
    plm_frame_t *restored = checkpoint_restore(mp, target_frame);
    if (restored) {
        return restored;
    }

    /* Decode forward without rewinding whenever target_frame > mp->frame_index! */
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
    if (want_checkpoint && last_frame && mp->frame_index == target_frame) {
        checkpoint_save(mp, last_frame);
    }
    return last_frame;
}

static void emit_wav_trigger(Ai6MoviePlayer *mp, const char *wav) {
    if (!mp || !wav || !wav[0]) return;
    snprintf(mp->wav_trigger_name, sizeof(mp->wav_trigger_name), "%.127s", wav);
    mp->wav_trigger_pending = 1;
}

int ai6_movie_take_wav_trigger(Ai6MoviePlayer *mp, char *out_wav, size_t out_cap) {
    if (!mp || !mp->wav_trigger_pending || !mp->wav_trigger_name[0]) return 0;
    mp->wav_trigger_pending = 0;
    if (out_wav && out_cap > 0) {
        snprintf(out_wav, out_cap, "%s", mp->wav_trigger_name);
    }
    return 1;
}

int ai6_movie_play_entry(Ai6MoviePlayer *mp, const char *game_dir, int entry_idx) {
    if (!mp || entry_idx < 0 || entry_idx >= mp->table.count) return -1;
    const Ai6MovEntry *e = &mp->table.entries[entry_idx];
    if (!e->valid) return -1;
    const Ai6MovSeg *s0 = (e->seg_count > 0) ? &e->segs[0] : NULL;
    const char *vsd = s0 ? s0->vsd_name : e->vsd_name;
    const char *wav = s0 ? s0->wav_name : e->wav_name;
    int sf = s0 ? s0->start_frame : e->start_frame;
    int ef = s0 ? s0->end_frame   : e->end_frame;
    int lf = (e->loop || (s0 && s0->loop)) ? 1 : 0;

    if (open_vsd_file(mp, game_dir, vsd) != 0) return -1;
    mp->cur_entry = entry_idx;
    mp->cur_seg_idx = 0;
    mp->pending_entry = -1;
    mp->active = 1;
    mp->paused = 0;
    mp->frame_accum_sec = 0.0;
    mp->cur_start = sf;
    mp->cur_end   = ef;
    mp->cur_loop  = lf;
    snprintf(mp->cur_wav, sizeof(mp->cur_wav), "%.127s", wav ? wav : "");

    /* Exact AI6WIN.exe 0x44cb20: when an entry has multiple sequential "movie" segments
     * (e.g. ev104a.mov[0]: 0..8 intro -> 9..68 loop), play segment 0 once and queue segment 1
     * into next_start/next_end/next_loop/next_wav for seamless EC_COMPLETE handoff. */
    mp->has_next_seg = 0;
    mp->next_start = 0;
    mp->next_end = 0;
    mp->next_loop = 0;
    mp->next_wav[0] = 0;
    if (e->seg_count >= 2) {
        const Ai6MovSeg *sn = &e->segs[1];
        if (!sn->vsd_name[0] || strcasecmp(mp->loaded_vsd, sn->vsd_name) == 0) {
            mp->has_next_seg = 1;
            mp->next_start = sn->start_frame;
            mp->next_end   = sn->end_frame;
            mp->next_loop  = sn->loop ? 1 : 0;
            snprintf(mp->next_wav, sizeof(mp->next_wav), "%.127s", sn->wav_name);
        }
    }

    mp->wav_trigger_pending = 0;
    mp->wav_trigger_name[0] = 0;

    int want_ckpt = (mp->cur_loop && !mp->has_next_seg) ? 1 : 0;
    plm_frame_t *f = seek_to_frame_raw(mp, mp->cur_start, want_ckpt);
    if (f) convert_frame_to_bgra(mp, f);
    return 0;
}

int ai6_movie_change_entry(Ai6MoviePlayer *mp, int entry_idx) {
    if (!mp || !mp->active || !mp->plm) return -1;
    if (entry_idx < 0 || entry_idx >= mp->table.count) return -1;
    const Ai6MovEntry *e = &mp->table.entries[entry_idx];
    if (!e->valid) return -1;
    /* Exact AI6WIN.exe 0x44cf20 (Biniku sub 10) & 0x480640 (Debris sub 6):
     * Queue target entry seamlessly at next EC_COMPLETE without reopening VSD.
     * If the target entry uses a different VSD, fail cleanly without mutating mp so
     * callers fall back to ai6_movie_play_entry() to open the new VSD. */
    const Ai6MovSeg *st = (e->seg_count > 0) ? &e->segs[0] : NULL;
    const char *vsd = (st && st->vsd_name[0]) ? st->vsd_name : e->vsd_name;
    if (vsd && vsd[0] && strcasecmp(mp->loaded_vsd, vsd) != 0) return -1;

    int sf = st ? st->start_frame : e->start_frame;
    int ef = st ? st->end_frame   : e->end_frame;
    int lf = st ? st->loop        : e->loop;
    const char *wav = st ? st->wav_name : e->wav_name;

    mp->cur_entry    = entry_idx;
    mp->cur_seg_idx  = -1; /* promoted to 0 on cycle complete, advancing sequentially */
    mp->has_next_seg = 1;
    mp->next_start   = sf;
    mp->next_end     = ef;
    mp->next_loop    = lf ? 1 : 0;
    snprintf(mp->next_wav, sizeof(mp->next_wav), "%.127s", wav ? wav : "");
    return 0;
}

void ai6_movie_set_next_range(Ai6MoviePlayer *mp, const char *wav_name,
                              int start_frame, int end_frame, int loop_flag) {
    if (!mp) return;
    mp->cur_entry = -1;
    mp->cur_seg_idx = -1;
    mp->next_start = start_frame;
    mp->next_end   = end_frame;
    mp->next_loop  = (loop_flag >= 0) ? (loop_flag ? 1 : 0) : mp->cur_loop;
    if (wav_name && wav_name[0]) {
        snprintf(mp->next_wav, sizeof(mp->next_wav), "%.127s", wav_name);
    } else {
        snprintf(mp->next_wav, sizeof(mp->next_wav), "%.127s", mp->cur_wav);
    }
    mp->has_next_seg = 1;
}

void ai6_movie_set_loop(Ai6MoviePlayer *mp, int loop_flag) {
    if (!mp) return;
    mp->cur_loop = loop_flag ? 1 : 0;
    if (mp->has_next_seg) mp->next_loop = mp->cur_loop;
}

int ai6_movie_play_vsd_direct(Ai6MoviePlayer *mp, const char *game_dir, const char *vsd_name,
                              int start_frame, int end_frame, int loop) {
    if (!mp || !vsd_name) return -1;
    memset(&mp->table, 0, sizeof(mp->table));
    mp->table.count = 1;
    Ai6MovEntry *e = &mp->table.entries[0];
    e->seg_count = 1;
    snprintf(e->segs[0].vsd_name, sizeof(e->segs[0].vsd_name), "%.127s", vsd_name);
    e->segs[0].wav_name[0] = 0;
    e->segs[0].start_frame = start_frame;
    e->segs[0].end_frame   = end_frame;
    e->segs[0].loop        = loop ? 1 : 0;
    sync_entry_primary_fields(e);
    return ai6_movie_play_entry(mp, game_dir, 0);
}

static int handle_cycle_complete(Ai6MoviePlayer *mp, plm_frame_t **out_frame) {
    *out_frame = NULL;
    if (mp->has_next_seg) {
        /* Promote queued next segment (intro -> loop, or sub 10 / sub 6 seamless switch) */
        mp->cur_start = mp->next_start;
        mp->cur_end   = mp->next_end;
        mp->cur_loop  = mp->next_loop;
        snprintf(mp->cur_wav, sizeof(mp->cur_wav), "%.127s", mp->next_wav);
        mp->has_next_seg = 0;
        mp->next_loop = 0;
        if (mp->cur_entry >= 0 && mp->cur_entry < mp->table.count) {
            const Ai6MovEntry *e = &mp->table.entries[mp->cur_entry];
            mp->cur_seg_idx++;
            if (e->valid && mp->cur_seg_idx >= 0 && mp->cur_seg_idx + 1 < e->seg_count) {
                const Ai6MovSeg *sn = &e->segs[mp->cur_seg_idx + 1];
                if (!sn->vsd_name[0] || strcasecmp(mp->loaded_vsd, sn->vsd_name) == 0) {
                    mp->has_next_seg = 1;
                    mp->next_start   = sn->start_frame;
                    mp->next_end     = sn->end_frame;
                    mp->next_loop    = sn->loop ? 1 : 0;
                    snprintf(mp->next_wav, sizeof(mp->next_wav), "%.127s", sn->wav_name);
                }
            }
        }
        if (mp->ckpt && mp->ckpt->valid && mp->ckpt->frame_index != mp->cur_start) {
            checkpoint_invalidate(mp);
        }
        int want_ckpt = (mp->cur_loop && !mp->has_next_seg) ? 1 : 0;
        plm_frame_t *nf = seek_to_frame_raw(mp, mp->cur_start, want_ckpt);
        if (!nf) {
            mp->active = 0;
            return 2;
        }
        emit_wav_trigger(mp, mp->cur_wav);
        *out_frame = nf;
        return 1;
    }
    if (mp->cur_loop) {
        /* Loop current segment using O(1) bit-exact checkpoint restore */
        plm_frame_t *rf = seek_to_frame_raw(mp, mp->cur_start, 1);
        if (!rf) {
            mp->active = 0;
            return 2;
        }
        emit_wav_trigger(mp, mp->cur_wav);
        *out_frame = rf;
        return 1;
    }
    mp->active = 0;
    return 2;
}

int ai6_movie_update(Ai6MoviePlayer *mp, double dt_sec) {
    if (!mp || !mp->active || !mp->plm || mp->paused) return 0;
    if (dt_sec < 0.0) dt_sec = 0.0;
    if (dt_sec > 0.1) dt_sec = 0.1;

    double frame_dur = 1.0 / (mp->fps > 1.0 ? mp->fps : (30000.0 / 1001.0));
    mp->frame_accum_sec += dt_sec;
    plm_frame_t *last_frame = NULL;
    int steps = 0;
    while (mp->frame_accum_sec >= frame_dur && steps < 3) {
        mp->frame_accum_sec -= frame_dur;
        steps++;
        if (mp->cur_end > 0 && mp->frame_index >= mp->cur_end) {
            plm_frame_t *cf = NULL;
            int crc = handle_cycle_complete(mp, &cf);
            if (crc == 2) return 2;
            if (cf) last_frame = cf;
        } else {
            plm_frame_t *f = plm_decode_video(mp->plm);
            if (!f) {
                plm_frame_t *cf = NULL;
                int crc = handle_cycle_complete(mp, &cf);
                if (crc == 2) return 2;
                if (cf) last_frame = cf;
            } else {
                mp->frame_index++;
                last_frame = f;
            }
        }
    }
    /* Prevent rapid catch-up burst after OS pause/hiccup */
    if (mp->frame_accum_sec > frame_dur * 1.5) {
        mp->frame_accum_sec = frame_dur * 0.5;
    }
    if (last_frame) {
        return convert_frame_to_bgra(mp, last_frame);
    }
    return 0;
}
