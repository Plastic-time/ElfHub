#ifndef AI6_VM_H
#define AI6_VM_H

#include <stddef.h>
#include <stdint.h>

#define AI6_VM_MAX_MODULES 1024
#define AI6_VM_STACK_CAP   4096
#define AI6_VM_MAX_FUNCS   2048
#define AI6_VM_MAX_FRAMES  64
#define AI6_VM_MAX_SCRIPTS 64
#define AI6_VM_MAX_LISTS   64
#define AI6_VM_MAX_LIST_ITEMS 128
#define AI6_VM_BYTES_CAP   16384
#define AI6_VM_WORDS_CAP   4096
#define AI6_VM_GBYTES_CAP  16384
#define AI6_VM_GLOBALS_CAP 1024

typedef enum {
    AI6_VM_READY = 0,
    AI6_VM_TEXT,
    AI6_VM_SYSCALL,
    AI6_VM_YIELD,
    AI6_VM_BUDGET,
    AI6_VM_DONE,
    AI6_VM_ERROR
} Ai6VmStatus;

typedef struct {
    int32_t number;
    char *str; /* NULL if integer; heap-owned copy if string */
} Ai6Value;

typedef struct {
    char name[261];
    uint8_t *owned_buf; /* full .mes/.lib file buffer */
    size_t owned_size;
    const uint8_t *checkpoints;
    uint32_t checkpoint_count;
    const uint8_t *code;
    size_t code_size;
    uint8_t *boundaries;
} Ai6Module;

typedef struct {
    int module;
    size_t ip;
    unsigned argc;
    int valid;
} Ai6LibFunc;

typedef struct {
    int module;
    size_t ip;
    unsigned argc;
    Ai6Value args[64];
} Ai6CallFrame;

typedef struct {
    int module;
    size_t ip;
    unsigned depth;
} Ai6ScriptFrame;

typedef struct {
    int module;
    size_t ip;
    int32_t value;
} Ai6ListItem;

typedef struct {
    int32_t id;
    unsigned count;
    Ai6ListItem items[AI6_VM_MAX_LIST_ITEMS];
} Ai6ListGroup;

typedef struct {
    Ai6Module modules[AI6_VM_MAX_MODULES];
    unsigned module_count;

    int module;
    size_t ip;
    size_t instruction_ip;
    unsigned opcode;
    uint64_t instructions;

    Ai6Value stack[AI6_VM_STACK_CAP];
    unsigned sp;

    Ai6LibFunc functions[AI6_VM_MAX_FUNCS];
    Ai6CallFrame frames[AI6_VM_MAX_FRAMES];
    unsigned depth;
    Ai6ScriptFrame scripts[AI6_VM_MAX_SCRIPTS];
    unsigned script_depth;

    Ai6ListGroup lists[AI6_VM_MAX_LISTS];
    unsigned list_count;
    int current_list;

    /* Game flags & globals */
    uint8_t  bytes[AI6_VM_BYTES_CAP];
    unsigned byte_count;
    uint16_t words[AI6_VM_WORDS_CAP];
    unsigned word_count;
    uint8_t  gbytes[AI6_VM_GBYTES_CAP]; /* persistent global flags (CG/BGM/Movie/Scene/etc.) */
    unsigned gbyte_count;
    uint16_t gwords[AI6_VM_WORDS_CAP];  /* op 0x08/0x12 global words */
    unsigned gword_count;
    uint32_t gdwords[AI6_VM_WORDS_CAP]; /* op 0x09/0x13 global dwords */
    unsigned gdword_count;
    Ai6Value globals[2][AI6_VM_GLOBALS_CAP]; /* g0 (51+) and g1 (100+) */
    unsigned global_count[2];

    uint32_t rng_state;

    Ai6VmStatus status;
    int32_t syscall_id;
    const char *text_ptr;
    size_t text_len;
    char error[256];
} Ai6Vm;

Ai6Vm *ai6_vm_create(void);
void   ai6_vm_destroy(Ai6Vm *v);

void   ai6_val_free(Ai6Value *val);
Ai6Value ai6_val_int(int32_t n);
Ai6Value ai6_val_str(const char *s);
Ai6Value ai6_val_dup(const Ai6Value *src);

int    ai6_vm_find_module(const Ai6Vm *v, const char *name);
/* Transfers ownership of buf (or copies if copy!=0). Returns module id or -1. */
int    ai6_vm_add_module(Ai6Vm *v, const char *name, const uint8_t *buf, size_t size);
int    ai6_vm_checkpoint_offset(const Ai6Vm *v, int module_id, uint32_t ckpt, size_t *out_ip);

int    ai6_vm_start(Ai6Vm *v, int module_id);
int    ai6_vm_switch(Ai6Vm *v, int module_id);
int    ai6_vm_call_module(Ai6Vm *v, int module_id);
int    ai6_vm_resume(Ai6Vm *v);
int    ai6_vm_jump(Ai6Vm *v, uint32_t target);

int    ai6_vm_push(Ai6Vm *v, Ai6Value val);
int    ai6_vm_push_int(Ai6Vm *v, int32_t n);
int    ai6_vm_push_str(Ai6Vm *v, const char *s);
int    ai6_vm_pop(Ai6Vm *v, Ai6Value *out);
int    ai6_vm_pop_int(Ai6Vm *v, int32_t *out);

int    ai6_vm_list_clear(Ai6Vm *v, int32_t group_id);
Ai6ListGroup *ai6_vm_list_find(Ai6Vm *v, int32_t group_id);

Ai6VmStatus ai6_vm_run(Ai6Vm *v, unsigned budget);

#endif /* AI6_VM_H */
