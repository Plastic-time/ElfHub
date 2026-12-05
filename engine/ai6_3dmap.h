#ifndef AI6_3DMAP_H
#define AI6_3DMAP_H

#include "ai6_arc.h"
#include "ai6_rmt.h"
#include "ai6_xmesh.h"
#include "ai6_font.h"
#include <stdint.h>

#define AI6_3DM_MAX_OBJS    96
#define AI6_3DM_MAX_BGMESH  16
#define AI6_3DM_MAX_EVENTS  64
#define AI6_3DM_MAX_TEX     32

typedef struct {
    char mesh_name[64];
    Ai6XMesh mesh;
    float pos[3];
    float rot_y;
    int visible;
    int is_tone;
} Ai63dObj;

typedef struct {
    uint32_t event_id;
    int x0, z0, x1, z1;
    float y_val;
    uint8_t dir_flag;
    int enabled;
    char label[64];
} Ai63dEvent;

typedef struct {
    char name[64];
    Ai6Image img;
} Ai63dTex;

typedef struct {
    int loaded;
    char map_name[64];
    int version;
    int grid_w; /* full grid = 2*gw */
    int grid_h; /* full grid = 2*gh */
    float y_offset;

    uint8_t *walk_grid; /* grid_w * grid_h bytes: 1=walkable, 0=wall */
    uint8_t *visited;   /* grid_w * grid_h bytes for minimap fog */

    Ai63dObj objs[AI6_3DM_MAX_OBJS];
    int obj_count;
    Ai63dObj bg_meshes[AI6_3DM_MAX_BGMESH];
    int bg_count;

    Ai63dEvent events[AI6_3DM_MAX_EVENTS];
    int event_count;

    Ai63dTex textures[AI6_3DM_MAX_TEX];
    int tex_count;

    /* Camera / player state */
    int tile_x;
    int tile_z;
    int dir;          /* 0=+Z(0deg), 1=-X(-90deg), 2=-Z(180deg), 3=+X(90deg) */
    float cam_x, cam_y, cam_z;
    float cam_yaw;    /* degrees */
    float cam_pitch;
    float target_x, target_z, target_yaw;
    int moving;       /* smooth animation frames left */
    int last_event_id;
    int show_minimap;
    int light_mode;   /* 0=day, 1=evening, 2=night */

    float *zbuf;      /* dynamic depth buffer matching dst->w * dst->h */
    int zbuf_w;
    int zbuf_h;
} Ai63dMap;

void ai6_3dmap_init(Ai63dMap *m);
void ai6_3dmap_unload(Ai63dMap *m);
int  ai6_3dmap_load(Ai63dMap *m, Ai6Archive *data_arc, Ai6Archive *layer_arc,
                    Ai6ZipOverlay *zip_overlay, const char *filename);

void ai6_3dmap_set_pos(Ai63dMap *m, int tx, int tz, int dir);
void ai6_3dmap_set_tile_walkable(Ai63dMap *m, int tx, int tz, int walkable);
int  ai6_3dmap_can_walk(const Ai63dMap *m, int tx, int tz);
/* Returns event_id if standing in a newly-entered event zone, or 0xFFFF otherwise. */
int  ai6_3dmap_check_event(Ai63dMap *m);

/* Movement actions: dir_step: 0=fwd, 1=back, 2=turn_left, 3=turn_right. Returns 1 if moved/turned. */
int  ai6_3dmap_action(Ai63dMap *m, int action);
void ai6_3dmap_step_anim(Ai63dMap *m, float dt_sec);

/* Render 3D mansion scene + optional minimap HUD into 800x600 BGRA image! */
void ai6_3dmap_render(Ai63dMap *m, Ai6Image *dst, Ai6Font *font, Ai6Encoding enc);

#endif /* AI6_3DMAP_H */
