#ifndef AI6_MOV_H
#define AI6_MOV_H

#include <stddef.h>
#include <stdint.h>

#define AI6_MOV_MAX_ENTRIES 32
#define AI6_MOV_MAX_SEGS    8

typedef struct {
    char vsd_name[128];
    char wav_name[128];
    int  start_frame;
    int  end_frame;
    int  loop;
} Ai6MovSeg;

typedef struct {
    int valid;
    char vsd_name[128]; /* primary segment (segs[0]) VSD filename */
    char wav_name[128]; /* primary segment (segs[0]) WAV filename */
    int start_frame;    /* primary segment start frame */
    int end_frame;      /* primary segment end frame */
    int loop;           /* primary segment loop flag */
    int wait_end;       /* 1 if Format A entry contains "wait" token */
    char pic_name[128]; /* optional Format A "pic <stem>" -> "<stem>.rmt" */
    int seg_count;
    Ai6MovSeg segs[AI6_MOV_MAX_SEGS];
} Ai6MovEntry;

typedef struct {
    int count;
    Ai6MovEntry entries[AI6_MOV_MAX_ENTRIES];
} Ai6MovTable;

struct plm_t;
struct Ai6MovieCheckpoint;

typedef int (*Ai6MovieFileReader)(void *ctx, const char *name, uint8_t **out_data, size_t *out_size);

typedef struct {
    Ai6MovTable table;
    int active;
    int cur_entry;
    int cur_seg_idx;
    int pending_entry;
    int frame_index;
    int paused;
    /* Active playback range & seamless queued next segment (matches AI6WIN CMediaStream) */
    int  cur_start;
    int  cur_end;
    int  cur_loop;
    char cur_wav[128];
    int  has_next_seg;
    int  next_start;
    int  next_end;
    int  next_loop;
    char next_wav[128];
    /* Pending audio re-trigger emitted on segment transition / loop wrap */
    int  wav_trigger_pending;
    char wav_trigger_name[128];
    char loaded_vsd[128];
    uint8_t *vsd_mpg;
    size_t vsd_mpg_size;
    struct plm_t *plm;
    struct Ai6MovieCheckpoint *ckpt; /* bit-exact decoder snapshot at loop start_frame */
    int width;
    int height;
    uint8_t *bgra; /* current decoded BGRA frame */
    double frame_accum_sec;
    double fps;
    Ai6MovieFileReader reader;
    void *reader_ctx;
} Ai6MoviePlayer;

int  ai6_mov_parse(const uint8_t *data, size_t size, Ai6MovTable *out);

void ai6_movie_init(Ai6MoviePlayer *mp);
void ai6_movie_set_reader(Ai6MoviePlayer *mp, Ai6MovieFileReader reader, void *ctx);
void ai6_movie_stop(Ai6MoviePlayer *mp);
void ai6_movie_free(Ai6MoviePlayer *mp);
/* Load a .mov table from memory. */
int  ai6_movie_load_mov(Ai6MoviePlayer *mp, const uint8_t *mov_data, size_t mov_size);
int  ai6_movie_play_entry(Ai6MoviePlayer *mp, const char *game_dir, int entry_idx);
/* Seamlessly switch to another entry of the currently playing VSD at the next cycle boundary
 * (matches Biniku SC 24 sub 10 and Ningen Debris SC 24 sub 6). */
int  ai6_movie_change_entry(Ai6MoviePlayer *mp, int entry_idx);
/* Queue next frame range (+ optional WAV & loop flag) at next cycle boundary (SC 24 sub 4/5). */
void ai6_movie_set_next_range(Ai6MoviePlayer *mp, const char *wav_name,
                              int start_frame, int end_frame, int loop_flag);
/* Update active loop flag (SC 24 sub 6). */
void ai6_movie_set_loop(Ai6MoviePlayer *mp, int loop_flag);
int  ai6_movie_play_vsd_direct(Ai6MoviePlayer *mp, const char *game_dir, const char *vsd_name,
                               int start_frame, int end_frame, int loop);
/* Consume pending WAV filename triggered on segment transition / loop wrap. Returns 1 if triggered. */
int  ai6_movie_take_wav_trigger(Ai6MoviePlayer *mp, char *out_wav, size_t out_cap);
/* Advance video by dt_sec. Returns 1 if new frame decoded, 0 if unchanged, 2 if finished (non-loop). */
int  ai6_movie_update(Ai6MoviePlayer *mp, double dt_sec);

#endif /* AI6_MOV_H */
