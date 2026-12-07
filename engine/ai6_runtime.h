#ifndef AI6_RUNTIME_H
#define AI6_RUNTIME_H

#include "ai6_arc.h"
#include "ai6_rmt.h"
#include "ai6_area.h"
#include "ai6_ax.h"
#include "ai6_mov.h"
#include "ai6_vm.h"
#include "ai6_encoding.h"
#include "ai6_font.h"
#include "ai6_audio.h"
#include "ai6_save.h"
#include "ai6_3dmap.h"
#include <stdint.h>

#define AI6_SCREEN_W 800
#define AI6_SCREEN_H 600
#define AI6_MAX_LAYERS 32
#define AI6_MAX_PATCH_ARCS 4
#define AI6_MAX_EXTRA_ARCS 32
#define AI6_MAX_SPRITES 32
#define AI6_MAX_INI_KV 128
#define AI6_MAX_BACKLOG 64
#define AI6_MAX_CHOICES 32
#define AI6_ONEMES_BITS 50600
#define AI6_ONEMES_BYTES ((AI6_ONEMES_BITS + 7) / 8)

typedef enum {
    AI6_MODE_RUNNING = 0,
    AI6_MODE_WAIT_CLICK,
    AI6_MODE_WAIT_TIMER,
    AI6_MODE_TRANSITION,
    AI6_MODE_MOVIE_WAIT,
    AI6_MODE_TITLE,
    AI6_MODE_CHOICE,
    AI6_MODE_AREA_SELECT,
    AI6_MODE_3DMAP,
    AI6_MODE_SAVE_LOAD,
    AI6_MODE_BACKLOG,
    AI6_MODE_CONFIG,
    AI6_MODE_CG_GALLERY,
    AI6_MODE_NG_GALLERY,
    AI6_MODE_BGM_MODE,
    AI6_MODE_MOVIE_VIEW,
    AI6_MODE_SCENE_MODE,
    AI6_MODE_DRESSER,
    AI6_MODE_CREDITS,
    AI6_MODE_CONFIRM_EXIT,
    AI6_MODE_QUIT
} Ai6ModalMode;

typedef struct {
    char speaker[64];
    char text[512];
    char voice[64];
} Ai6BacklogItem;

typedef struct {
    char label[256];
    int32_t value;
    int module;
    size_t ip;
} Ai6ChoiceItem;

typedef struct {
    int left, top, right, bottom;
} Ai6Rect;

typedef struct {
    int active;
    int visible;
    char name[128];
    int x, y;
    int sx, sy, sw, sh;
    uint8_t alpha;
    Ai6Image img;
} Ai6Sprite;

typedef struct {
    char section[64];
    char key[64];
    char value[256];
    int is_int;
    int32_t int_val;
} Ai6IniKv;

typedef struct {
    char game_dir[512];
    char save_dir[512];
    char game_id[64];
    char startup_script[64];
    int is_biniku;
    int has_explicit_res;
    int screen_w;
    int screen_h;
    Ai6Encoding encoding;
    int headless;
    int initialized;
    int vm_err_streak;
    int fatal_error;
    int speed_mult; /* 1..4x */
    int unhandled_sc_count;

    /* Archives */
    Ai6Archive mes_arc;
    Ai6Archive data_arc;
    Ai6Archive layer_arc;
    Ai6Archive music_arc;
    Ai6Archive effect_arc;
    Ai6Archive voice_arc;
    Ai6Archive patch_arcs[AI6_MAX_PATCH_ARCS];
    int        patch_arc_count;
    Ai6Archive extra_arcs[AI6_MAX_EXTRA_ARCS];
    int        extra_arc_count;
    Ai6ZipOverlay zip_overlay; /* xermaoarchive.bin */
    int has_zip_overlay;

    /* Persistent SC 26 INI key-value store */
    Ai6IniKv ini_store[AI6_MAX_INI_KV];
    int      ini_store_count;

    /* Subsystems */
    Ai6Vm *vm;
    Ai6Font *font;
    Ai6Audio *audio;
    Ai6MoviePlayer movie;
    Ai6AxPlayer ax;
    Ai63dMap map3d;
    int      map3d_visible; /* 1 when 3D scene is currently displayed on front layer, 0 when 2D BG is displayed */

    /* 2D Layers, Sprites & Screen Compositor (screen_w x screen_h BGRA) */
    Ai6Image  layers[AI6_MAX_LAYERS];
    uint8_t   layer_loaded[AI6_MAX_LAYERS];
    Ai6Sprite sprites[AI6_MAX_SPRITES];
    Ai6Image  screen;      /* final presented BGRA */
    Ai6Image  trans_from;  /* transition source snapshot */
    Ai6Image  trans_to;    /* transition destination snapshot */

    /* Character standing portrait overlay (CScriptAnime: SYSCALL 31, sub 13) */
    Ai6Image char_base;       /* Base portrait .rmt loaded by acmd 8 (e.g. rituko.rmt) */
    Ai6Image char_anim;       /* Expression/blink sheet .rmt loaded by acmd 5 (e.g. ritukoan.rmt) */
    Ai6Image char_composed;   /* Composed RGBA portrait (base + bank0 expr + bank1 blink) */
    int      char_visible;    /* 1 when standing portrait is visible over background */
    int      char_dirty;      /* 1 when char_composed needs rebuild */
    int      char_expr_valid; /* 1 when bank0 facial expression patch is active */
    Ai6AxDesc char_expr_desc;
    int      char_blink_valid;/* 1 when bank1 eye-blink patch is active */
    Ai6AxDesc char_blink_desc;
    uint8_t *trans_mask;  /* 800x600 grayscale wipe mask from data.arc XX.bin */
    int      trans_mode;  /* 0=crossfade, 1=black fade, 2=white fade, 3=mask wipe */
    float    trans_prog;  /* 0..1 */
    float    trans_dur;   /* seconds */
    float    fade_alpha;  /* 0=clear, 1=black/white overlay */
    int      fade_visible;/* SC 21 sub 4 overlay state */
    uint8_t  fade_r, fade_g, fade_b;
    int      shake_x, shake_y;
    int      shake_frames;

    /* Areas */
    Ai6Area areas[4];
    char    area_names[4][64];
    Ai6Area title_area[2];
    Ai6Area map_area;

    /* Message window & text */
    int msg_visible;
    int msg_hide_ui;
    int msg_box_alpha; /* 0..255 */
    int msg_speed;     /* 0..100 */
    int bgm_vol_pct;   /* 0..100 */
    int se_vol_pct;    /* 0..100 */
    int voice_vol_pct; /* 0..100 */
    int bgm_on;
    int se_on;
    int voice_on;
    int auto_mode;
    int skip_mode;
    int skip_unread;
    int inline_value_appended;
    char cur_speaker[64];
    char cur_text[2048];
    size_t cur_text_len;
    float text_reveal_chars;
    float auto_timer;
    char cur_voice[64];
    char last_bg_rmt[128];
    char last_bgm[64];

    /* Read-message bitset */
    uint8_t onemes[AI6_ONEMES_BYTES];
    uint32_t last_ckpt_id;
    int      last_ckpt_valid;
    char     last_ckpt_script[128];

    /* Backlog (circular) */
    Ai6BacklogItem backlog[AI6_MAX_BACKLOG];
    int backlog_count;
    int backlog_head;
    int backlog_scroll;

    /* Modal state */
    Ai6ModalMode mode;
    Ai6ModalMode prev_mode; /* for overlays like Save/Load/Backlog/Config */
    float wait_timer_sec;

    /* Title */
    int title_page;      /* 0=main, 1=extra */
    int title_hover;
    int title_has_extra;
    int title_arg0;
    Ai6Image title_btn1; /* title_p1.rmt */
    Ai6Image title_btn2; /* title_p2.rmt */

    /* Choices */
    Ai6ChoiceItem choices[AI6_MAX_CHOICES];
    int choice_count;
    int choice_hover;

    /* Area select */
    int area_slot;
    int area_hover;

    /* Save / Load / Galleries */
    int sl_is_save;
    int sl_page;
    int sl_hover;
    int sl_from_title;
    uint8_t sl_slot_exists[101];
    char    sl_slot_label[101][48];
    int sl_cache_valid;
    int gallery_page;
    int gallery_view_group;
    int gallery_view_var;
    Ai6Image gallery_img;
    float gallery_scroll_y;
    Ai6Area cg_area;
    Ai6Image cg_parts;
    Ai6Image cg_thumbs;
    int cg_thumbs_page;
    Ai6Area sc_area[2];
    Ai6Image sc_parts;
    Ai6Image sc_thumbs;
    int sc_thumbs_page;
    int sc_hover;
    Ai6Image ng_thumbs;
    int ng_view_idx;
    int ng_view_layer;
    int bgm_playing_idx;
    int dresser_char;
    int dresser_outfit;
    int dresser_push_ret;
    float credits_scroll;
    int credits_img_idx;

    /* Input state */
    int mouse_x, mouse_y;
    int mouse_moved;
    int mouse_down;
    int mouse_clicked;
    int mouse_rclicked;
    int wheel_delta;
    int key_enter, key_cancel, key_ctrl;
    int key_up, key_down, key_left, key_right;
    uint32_t tick_ms;

    /* Diagnostics / Stats */
    char status_msg[256];
    float status_timer;
    int frame_dirty;
} Ai6Runtime;

Ai6Runtime *ai6_runtime_create(const char *game_dir, const char *save_dir,
                               const char *font_path, Ai6Encoding enc, int headless);
Ai6Runtime *ai6_runtime_create_ex(const char *game_dir, const char *save_dir,
                                  const char *font_path, Ai6Encoding enc, int headless,
                                  const char *game_id, int init_w, int init_h);
void        ai6_runtime_destroy(Ai6Runtime *rt);
int         ai6_runtime_resize_screen(Ai6Runtime *rt, int w, int h);
void        ai6_write_crash_log(const char *msg);

/* Advance simulation & render 800x600 screen. Returns 0 while running, 1 on quit, -1 on error. */
int         ai6_runtime_tick(Ai6Runtime *rt, uint32_t dt_ms);

/* Input feed (logical 800x600 coordinates) */
void        ai6_runtime_mouse_move(Ai6Runtime *rt, int x, int y);
void        ai6_runtime_mouse_button(Ai6Runtime *rt, int button, int down, int x, int y);
void        ai6_runtime_mouse_wheel(Ai6Runtime *rt, int delta_y);
void        ai6_runtime_key(Ai6Runtime *rt, int sdl_keycode, int down);

/* High-level actions exposed to Android in-game menu / virtual buttons */
void        ai6_runtime_toggle_skip(Ai6Runtime *rt);
void        ai6_runtime_toggle_auto(Ai6Runtime *rt);
void        ai6_runtime_set_skip(Ai6Runtime *rt, int enable);
void        ai6_runtime_set_auto(Ai6Runtime *rt, int enable);
void        ai6_runtime_save_config(const Ai6Runtime *rt);
void        ai6_runtime_load_config(Ai6Runtime *rt);
void        ai6_runtime_open_backlog(Ai6Runtime *rt);
void        ai6_runtime_open_save(Ai6Runtime *rt, int is_save);
void        ai6_runtime_open_config(Ai6Runtime *rt);
void        ai6_runtime_quick_save(Ai6Runtime *rt);
void        ai6_runtime_quick_load(Ai6Runtime *rt);
void        ai6_runtime_set_speed(Ai6Runtime *rt, int mult);
void        ai6_runtime_return_title(Ai6Runtime *rt);
int         ai6_runtime_save_bmp(const Ai6Runtime *rt, const char *path);

/* Internal UI mode renderers/handlers (in ai6_ui_modes.c) */
void        ai6_ui_draw_rect(Ai6Image *dst, int x, int y, int w, int h,
                             uint8_t r, uint8_t g, uint8_t b, uint8_t a);
void        ai6_ui_draw_border(Ai6Image *dst, int x, int y, int w, int h,
                               uint8_t r, uint8_t g, uint8_t b, uint8_t a);
void        ai6_ui_composite_scene(Ai6Runtime *rt, Ai6Image *dst, int for_thumbnail);
void        ai6_ui_update_and_draw(Ai6Runtime *rt, float dt_sec);
int         ai6_runtime_load_slot(Ai6Runtime *rt, int slot);
int         ai6_runtime_save_slot(Ai6Runtime *rt, int slot);
int         ai6_runtime_load_script(Ai6Runtime *rt, const char *name);
int         ai6_runtime_load_image(Ai6Runtime *rt, const char *name, Ai6Image *out);
int         ai6_runtime_read_data(Ai6Runtime *rt, const char *name, uint8_t **out_data, size_t *out_size);
int         ai6_runtime_load_rmt_to_layer(Ai6Runtime *rt, int layer, const char *name);
void        ai6_runtime_composite_char(Ai6Runtime *rt, Ai6Image *dst, int off_x, int off_y);

#endif /* AI6_RUNTIME_H */
