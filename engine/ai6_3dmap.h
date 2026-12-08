#ifndef AI6_3DMAP_H
#define AI6_3DMAP_H

#include "ai6_arc.h"
#include "ai6_rmt.h"
#include "ai6_xmesh.h"
#include "ai6_font.h"
#include <stdint.h>

#define AI6_3DM_MAX_OBJS      96
#define AI6_3DM_MAX_BGMESH    16
#define AI6_3DM_MAX_EVENTS    64
#define AI6_3DM_MAX_TEX       32
#define AI6_3DM_MAX_OVERRIDES 64

typedef struct {
    int16_t tx;
    int16_t tz;
    uint8_t val; /* 0=walkable/unlocked, 1=blocked/locked */
} Ai63dTileOverride;

typedef struct {
    char mesh_name[64];
    Ai6XMesh mesh;
    int mesh_shared; /* 1 when mesh borrows verts/tris/mats from an earlier Ai63dObj in this map */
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

    uint8_t *walk_grid; /* grid_w * grid_h bytes: 0=walkable, !=0=wall/blocked */
    uint8_t *visited;   /* grid_w * grid_h bytes for minimap fog */
    Ai63dTileOverride overrides[AI6_3DM_MAX_OVERRIDES];
    int override_count;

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
    int dir;          /* CW: 0=+Z(0deg N), 1=+X(+90deg E), 2=-Z(180deg S), 3=-X(-90deg W) */
    float cam_x, cam_y, cam_z;
    float cam_yaw;    /* degrees */
    float cam_pitch;
    float target_x, target_y, target_z, target_yaw;
    int moving;       /* smooth animation active */
    int last_event_id;
    int show_minimap;
    int light_mode;   /* g1[65]: 0=day(_d), 1=evening(_e), 2=night(_n), 3=morning(_m), 4=special(_s) */
    int alt_tex;      /* cmd 16 arg: 0=normal tex_0_<tod>, 1=alternate tex_0_<tod>_a */
    float script_floor_y;     /* cmd 9 floor elevation (arg / 10.0f) */
    int   has_script_floor_y;

    float *zbuf;      /* dynamic depth buffer matching dst->w * dst->h */
    int zbuf_w;
    int zbuf_h;

    /* Cached static 3D framebuffer when stationary (!moving) */
    Ai6Image    fb_cache;
    int         fb_cache_valid;
    int         fb_cache_w;
    int         fb_cache_h;
    int         fb_cache_has_font;
    Ai6Encoding fb_cache_enc;
    int         fb_cache_tile_x;
    int         fb_cache_tile_z;
    int         fb_cache_dir;
    int         fb_cache_show_minimap;
    int         fb_cache_light_mode;
    int         fb_cache_alt_tex;
    float       fb_cache_cam_x;
    float       fb_cache_cam_y;
    float       fb_cache_cam_z;
    float       fb_cache_cam_yaw;
    float       fb_cache_cam_pitch;
    uint32_t    state_gen;
    uint32_t    fb_cache_gen;
} Ai63dMap;

void ai6_3dmap_init(Ai63dMap *m);
void ai6_3dmap_unload(Ai63dMap *m);
int  ai6_3dmap_load(Ai63dMap *m, Ai6Archive *data_arc, Ai6Archive *layer_arc,
                    Ai6ZipOverlay *zip_overlay, const char *filename);

void ai6_3dmap_set_pos(Ai63dMap *m, int tx, int tz, int dir);
void ai6_3dmap_set_dir(Ai63dMap *m, int dir);
void ai6_3dmap_set_floor_y(Ai63dMap *m, float floor_y);
void ai6_3dmap_set_pitch(Ai63dMap *m, float pitch_deg);
void ai6_3dmap_set_light_mode(Ai63dMap *m, int light_mode, Ai6Archive *layer_arc,
                              Ai6ZipOverlay *zip_overlay);
void ai6_3dmap_set_tod_and_alt(Ai63dMap *m, int tod_mode, int alt_tex,
                               Ai6Archive *layer_arc, Ai6ZipOverlay *zip_overlay);
void ai6_3dmap_set_tile_walkable(Ai63dMap *m, int tx, int tz, int blocked);
int  ai6_3dmap_can_walk(const Ai63dMap *m, int tx, int tz);
/* Returns event_id if standing in a newly-entered event zone, or 0xFFFF otherwise. */
int  ai6_3dmap_check_event(Ai63dMap *m);
/* Returns event_id for current tile (no last_event_id suppression), or -1 if none. */
int  ai6_3dmap_query_tile_event(const Ai63dMap *m);

/* Movement actions: dir_step: 0=fwd, 1=back, 2=turn_left, 3=turn_right. Returns 1 if moved/turned. */
int  ai6_3dmap_action(Ai63dMap *m, int action);
void ai6_3dmap_step_anim(Ai63dMap *m, float dt_sec);
void ai6_3dmap_snap_anim(Ai63dMap *m);

/* Render 3D mansion scene + optional minimap HUD into 800x600 BGRA image! */
void ai6_3dmap_render(Ai63dMap *m, Ai6Image *dst, Ai6Font *font, Ai6Encoding enc);

#endif /* AI6_3DMAP_H */
