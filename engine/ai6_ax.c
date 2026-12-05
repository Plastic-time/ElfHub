#include "ai6_ax.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

void ai6_ax_init(Ai6AxPlayer *a) {
    memset(a, 0, sizeof(*a));
    for (unsigned i = 0; i < AI6_AX_CELLS; i++) a->cells[i].state = AI6_AX_STOPPED;
}

void ai6_ax_free(Ai6AxPlayer *a) {
    if (!a) return;
    free(a->data);
    ai6_ax_init(a);
}

int ai6_ax_load(Ai6AxPlayer *a, const char *name, const uint8_t *data, size_t size) {
    if (!a || !data || size < 0x500 || size > 4u * 1024 * 1024) return -1;
    ai6_ax_free(a);
    a->data = (uint8_t *)malloc(size);
    if (!a->data) return -1;
    memcpy(a->data, data, size);
    a->size = size;
    snprintf(a->name, sizeof(a->name), "%s", name ? name : "");
    for (unsigned i = 0; i < AI6_AX_CELLS; i++) {
        a->cells[i].start = le32(a->data + i * 4u);
        a->cells[i].state = AI6_AX_STOPPED;
    }
    return 0;
}

int ai6_ax_control(Ai6AxPlayer *a, unsigned cmd, unsigned bank, unsigned cell) {
    if (!a || !a->data) return -1;
    cmd &= 0xFFu;
    bank &= 0xFFFFu;
    cell &= 0xFFFFu;
    if (cmd == 7 || cmd == 10 || cmd == 11) {
        for (unsigned i = 0; i < AI6_AX_CELLS; i++) {
            if (cmd != 7 || a->cells[i].state != AI6_AX_STOPPED) {
                a->cells[i].state = (cmd == 7) ? 1 : AI6_AX_STOPPED;
            }
        }
        return 0;
    }
    if (cmd < 1 || cmd > 4) return 0;
    if (cmd == 4 && cell >= AI6_AX_CELLS_PER_BANK) cell = bank;
    if (bank >= AI6_AX_BANKS || cell >= AI6_AX_CELLS_PER_BANK) return -1;
    Ai6AxCell *c = &a->cells[bank * AI6_AX_CELLS_PER_BANK + cell];
    if (c->start < 0x500 || c->start >= a->size) return -1;
    if (cmd == 1 || cmd == 3) {
        c->ip = 0;
        c->delay = 0;
        c->boundary_delay = 0;
        c->loop_ip[0] = c->loop_ip[1] = 0;
        c->loop_rem[0] = c->loop_rem[1] = 0;
        c->loop_total[0] = c->loop_total[1] = 0;
        c->state = 0;
    } else if (cmd == 2) {
        c->state = 1;
    } else if (cmd == 4) {
        c->state = AI6_AX_STOPPED;
    }
    if (cmd == 3) a->wait_cell = bank * AI6_AX_CELLS_PER_BANK + cell + 1;
    return 0;
}

int ai6_ax_waiting(const Ai6AxPlayer *a) {
    if (!a || !a->wait_cell || a->wait_cell > AI6_AX_CELLS) return 0;
    return a->cells[a->wait_cell - 1].state != AI6_AX_STOPPED;
}

static int read_desc(const Ai6AxPlayer *a, uint32_t idx, Ai6AxDesc *out) {
    if (a->size < 0x500u + 28u) return -1;
    if ((uint64_t)idx > ((uint64_t)a->size - 0x500u - 28u) / 28u) return -1;
    size_t off = 0x500u + (size_t)idx * 28u;
    const uint8_t *p = a->data + off;
    out->kind = (int32_t)le32(p + 0);
    out->sx   = (int32_t)le32(p + 4);
    out->sy   = (int32_t)le32(p + 8);
    out->sw   = (int32_t)le32(p + 12);
    out->sh   = (int32_t)le32(p + 16);
    out->dx   = (int32_t)le32(p + 20);
    out->dy   = (int32_t)le32(p + 24);
    return 0;
}

static void step_cell(Ai6AxPlayer *a, Ai6AxCell *c, Ai6AxDrawFn draw, void *ctx) {
    if (c->delay) { c->delay--; return; }
    if (c->boundary_delay) {
        if (c->state == 1) c->state = AI6_AX_STOPPED;
        else if (c->state == 3) c->state = 4;
        c->boundary_delay--;
        return;
    }
    if (c->start < 0x500u || (size_t)c->start >= a->size || (size_t)c->ip >= a->size - (size_t)c->start) {
        c->state = AI6_AX_STOPPED;
        return;
    }
    uint8_t op = a->data[(size_t)c->start + (size_t)c->ip++];
    uint32_t arg = 0;
    if (op == 1 || op == 2 || op == 5 || op == 7 || (op > 8 && op != 255)) {
        if (a->size - (size_t)c->start - (size_t)c->ip < 4u) { c->state = AI6_AX_STOPPED; return; }
        arg = le32(a->data + (size_t)c->start + (size_t)c->ip);
        c->ip += 4u;
    }
    switch (op) {
    case 0: break;
    case 1:
        if (c->state == 1) c->state = AI6_AX_STOPPED;
        else if (c->state == 3) c->state = 4;
        c->boundary_delay = arg;
        break;
    case 2: c->delay = arg; break;
    case 3: c->ip = 0; break;
    case 4: case 255: c->state = AI6_AX_STOPPED; break;
    case 5: case 7: {
        unsigned j = (op == 7) ? 1u : 0u;
        c->loop_ip[j] = c->ip;
        c->loop_rem[j] = c->loop_total[j] = arg;
        break;
    }
    case 6: case 8: {
        unsigned j = (op == 8) ? 1u : 0u;
        if (c->loop_ip[j]) {
            if (c->loop_total[j] == 0) {
                c->ip = c->loop_ip[j];
            } else if (c->loop_rem[j] > 1u) {
                c->loop_rem[j]--;
                c->ip = c->loop_ip[j];
            } else {
                c->loop_rem[j] = 0;
            }
        }
        break;
    }
    default: {
        Ai6AxDesc desc;
        if (read_desc(a, arg, &desc) == 0 && draw) {
            draw(&desc, (unsigned)(c - a->cells), ctx);
        }
        break;
    }
    }
}

void ai6_ax_tick(Ai6AxPlayer *a, Ai6AxDrawFn draw, void *ctx) {
    if (!a || !a->data) return;
    for (unsigned i = 0; i < AI6_AX_CELLS; i++) {
        Ai6AxCell *c = &a->cells[i];
        if (c->state == AI6_AX_STOPPED || c->state == 4) continue;
        step_cell(a, c, draw, ctx);
    }
    if (!ai6_ax_waiting(a)) a->wait_cell = 0;
}

void ai6_ax_first_frame(Ai6AxPlayer *a, unsigned bank, unsigned cell, Ai6AxDrawFn draw, void *ctx) {
    if (!a || !a->data || bank >= AI6_AX_BANKS || cell >= AI6_AX_CELLS_PER_BANK) return;
    Ai6AxCell *c = &a->cells[bank * AI6_AX_CELLS_PER_BANK + cell];
    if (c->start < 0x500 || c->start >= a->size) return;
    uint32_t ip = 0;
    for (unsigned guard = 0; guard < 1024 && c->start + ip < a->size; guard++) {
        uint8_t op = a->data[c->start + ip++];
        if (op == 0 || op == 1 || op == 3 || op == 4 || op == 6 || op == 8 || op == 255) {
            if (op == 1) { if (c->start + ip + 4 <= a->size) ip += 4; }
            else if (op == 4 || op == 255) return;
            continue;
        }
        if (op == 2 || op == 5 || op == 7) {
            if (c->start + ip + 4 <= a->size) ip += 4;
            continue;
        }
        if (c->start + ip + 4 > a->size) return;
        uint32_t idx = le32(a->data + c->start + ip);
        Ai6AxDesc desc;
        if (read_desc(a, idx, &desc) == 0 && draw) {
            draw(&desc, bank * AI6_AX_CELLS_PER_BANK + cell, ctx);
        }
        return;
    }
}
