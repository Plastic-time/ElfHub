#ifndef AI6_SAVE_H
#define AI6_SAVE_H

#include "ai6_vm.h"
#include "ai6_rmt.h"
#include <stddef.h>
#include <stdint.h>

/* Dedicated Quick Save slot id -> save/QFLAG + save/QThm (never collides with Slot 99) */
#define AI6_SAVE_QUICKSAVE_SLOT (-1)

/* Saved caller script frame for SC 22 sub 1/2 sub-script call stacks (AI6E v2 trailer) */
typedef struct {
    char     name[128];
    uint32_t ip;
} Ai6SavedScriptFrame;

/* Byte-exact PC-compatible save/FLAG%03u (or save/QFLAG) + backward-compatible AI6E trailer */
int ai6_save_write_flag(const char *save_dir, int slot, const Ai6Vm *vm,
                        const char *script_name, uint32_t ckpt_id);
int ai6_save_write_flag_ex(const char *save_dir, int slot, const Ai6Vm *vm,
                           const char *script_name, uint32_t ckpt_id,
                           const char *bg_name, const char *bgm_name);
int ai6_save_read_flag(const char *save_dir, int slot, Ai6Vm *vm,
                       char *out_script_name, size_t script_cap, int load_global_only);
int ai6_save_read_flag_ex(const char *save_dir, int slot, Ai6Vm *vm,
                          char *out_script_name, size_t script_cap,
                          char *out_bg_name, size_t bg_cap,
                          char *out_bgm_name, size_t bgm_cap,
                          int load_global_only);
int ai6_save_read_flag_v2(const char *save_dir, int slot, Ai6Vm *vm,
                          char *out_script_name, size_t script_cap,
                          char *out_bg_name, size_t bg_cap,
                          char *out_bgm_name, size_t bgm_cap,
                          Ai6SavedScriptFrame *out_stack, unsigned max_stack,
                          unsigned *out_stack_count, int load_global_only);
int ai6_save_is_valid_script_name(const char *sname);
int ai6_save_peek_slot(const char *save_dir, int slot,
                       char *out_script, size_t script_cap, uint32_t *out_ckpt);
int ai6_save_slot_exists(const char *save_dir, int slot);

/* Global persistent bytes (FLAG000) & ranged restore (SC 14 sub 3/4/6/11) */
int ai6_save_load_global(const char *save_dir, Ai6Vm *vm);
int ai6_save_write_global(const char *save_dir, const Ai6Vm *vm);
int ai6_save_merge_global(const char *save_dir, const Ai6Vm *vm);
int ai6_save_read_range(const char *save_dir, int slot, Ai6Vm *vm, int kind, int start, int count);

/* Save thumbnail (Thm%03u or QThm) & read-message bitset (onemes.dat) */
int ai6_save_write_thumb(const char *save_dir, int slot, const Ai6Image *screen);
int ai6_save_read_thumb(const char *save_dir, int slot, Ai6Image *out_img);

int ai6_onemes_load(const char *save_dir, uint8_t *bits, size_t bit_bytes);
int ai6_onemes_save(const char *save_dir, const uint8_t *bits, size_t bit_bytes);

#endif /* AI6_SAVE_H */
