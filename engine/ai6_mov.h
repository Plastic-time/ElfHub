#ifndef AI6_MOV_H
#define AI6_MOV_H

#include <stddef.h>
#include <stdint.h>

#define AI6_MOV_MAX_ENTRIES 32

typedef struct {
    int valid;
    char vsd_name[128];
    char wav_name[128];
    int start_frame;
    int end_frame;
    int loop;
    int wait_end;
} Ai6MovEntry;

typedef struct {
    int count;
    Ai6MovEntry entries[AI6_MOV_MAX_ENTRIES];
} Ai6MovTable;

struct plm_t;

typedef int (*Ai6MovieFileReader)(void *ctx, const char *name, uint8_t **out_data, size_t *out_size);

typedef struct {
    Ai6MovTable table;
    int active;
    int cur_entry;
    int pending_entry;
    int frame_index;
    int paused;
    char loaded_vsd[128];
    uint8_t *vsd_mpg;
    size_t vsd_mpg_size;
    struct plm_t *plm;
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
/* Load a .mov table and open the VSD file from game_dir. */
int  ai6_movie_load_mov(Ai6MoviePlayer *mp, const uint8_t *mov_data, size_t mov_size);
int  ai6_movie_play_entry(Ai6MoviePlayer *mp, const char *game_dir, int entry_idx);
int  ai6_movie_play_vsd_direct(Ai6MoviePlayer *mp, const char *game_dir, const char *vsd_name,
                               int start_frame, int end_frame, int loop);
/* Advance video by dt_sec. Returns 1 if new frame decoded, 0 if unchanged, 2 if finished (non-loop). */
int  ai6_movie_update(Ai6MoviePlayer *mp, double dt_sec);

#endif /* AI6_MOV_H */
