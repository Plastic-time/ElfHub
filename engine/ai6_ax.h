#ifndef AI6_AX_H
#define AI6_AX_H

#include <stddef.h>
#include <stdint.h>

#define AI6_AX_BANKS 10
#define AI6_AX_CELLS_PER_BANK 32
#define AI6_AX_CELLS (AI6_AX_BANKS * AI6_AX_CELLS_PER_BANK)
#define AI6_AX_STOPPED 255u

typedef struct {
    int32_t kind; /* source layer / blit mode */
    int32_t sx, sy, sw, sh;
    int32_t dx, dy;
} Ai6AxDesc;

typedef struct {
    uint32_t start;
    uint32_t ip;
    uint32_t delay;
    uint32_t boundary_delay;
    uint32_t loop_ip[2];
    uint32_t loop_rem[2];
    uint32_t loop_total[2];
    uint8_t  state; /* 0=run, 1=stop_at_boundary, 3=pause_at_boundary, 4=paused, 255=stopped */
} Ai6AxCell;

typedef struct {
    char name[128];
    uint8_t *data;
    size_t size;
    Ai6AxCell cells[AI6_AX_CELLS];
    unsigned wait_cell; /* 1-based */
    uint32_t accum_ms;
} Ai6AxPlayer;

typedef void (*Ai6AxDrawFn)(const Ai6AxDesc *desc, unsigned cell_idx, void *ctx);

void ai6_ax_init(Ai6AxPlayer *a);
void ai6_ax_free(Ai6AxPlayer *a);
int  ai6_ax_load(Ai6AxPlayer *a, const char *name, const uint8_t *data, size_t size);
int  ai6_ax_control(Ai6AxPlayer *a, unsigned cmd, unsigned bank, unsigned cell);
int  ai6_ax_waiting(const Ai6AxPlayer *a);
void ai6_ax_tick(Ai6AxPlayer *a, Ai6AxDrawFn draw, void *ctx);
void ai6_ax_first_frame(Ai6AxPlayer *a, unsigned bank, unsigned cell, Ai6AxDrawFn draw, void *ctx);

#endif /* AI6_AX_H */
