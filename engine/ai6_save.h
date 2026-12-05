#ifndef AI6_SAVE_H
#define AI6_SAVE_H

#include "ai6_vm.h"
#include "ai6_rmt.h"
#include <stddef.h>
#include <stdint.h>

/* Byte-exact PC-compatible save/FLAG%03u + save/Thm%03u + save/onemes.dat */
int ai6_save_write_flag(const char *save_dir, int slot, const Ai6Vm *vm,
                        const char *script_name, uint32_t ckpt_id);
int ai6_save_read_flag(const char *save_dir, int slot, Ai6Vm *vm,
                       char *out_script_name, size_t script_cap, int load_global_only);
int ai6_save_slot_exists(const char *save_dir, int slot);

/* Global persistent bytes (FLAG000) & ranged restore (SC 14 sub 3/4/6/11) */
int ai6_save_load_global(const char *save_dir, Ai6Vm *vm);
int ai6_save_write_global(const char *save_dir, const Ai6Vm *vm);
int ai6_save_merge_global(const char *save_dir, const Ai6Vm *vm);
int ai6_save_read_range(const char *save_dir, int slot, Ai6Vm *vm, int kind, int start, int count);

/* Save thumbnail (Thm%03u) & read-message bitset (onemes.dat) */
int ai6_save_write_thumb(const char *save_dir, int slot, const Ai6Image *screen);
int ai6_save_read_thumb(const char *save_dir, int slot, Ai6Image *out_img);

int ai6_onemes_load(const char *save_dir, uint8_t *bits, size_t bit_bytes);
int ai6_onemes_save(const char *save_dir, const uint8_t *bits, size_t bit_bytes);

#endif /* AI6_SAVE_H */
