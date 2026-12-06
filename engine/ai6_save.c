#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "ai6_save.h"
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int w_u32(FILE *fp, uint32_t v) {
    uint8_t b[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
    return (fwrite(b, 1, 4, fp) == 4) ? 0 : -1;
}

static int r_u32(FILE *fp, uint32_t *out) {
    uint8_t b[4];
    if (fread(b, 1, 4, fp) != 4) return -1;
    *out = (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
    return 0;
}

static void ensure_dir(const char *path) {
    if (!path || !path[0]) return;
    char tmp[768];
    size_t len = strlen(path);
    if (len >= sizeof(tmp)) len = sizeof(tmp) - 1;
    memcpy(tmp, path, len);
    tmp[len] = 0;
    while (len > 1 && (tmp[len - 1] == '/' || tmp[len - 1] == '\\')) tmp[--len] = 0;
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/' || *p == '\\') {
            char saved = *p;
            *p = 0;
            mkdir(tmp, 0755);
            *p = saved;
        }
    }
    mkdir(tmp, 0755);
}

static int write_globals(FILE *fp, const Ai6Value *arr, uint32_t count, int override_idx, int32_t override_num) {
    if (w_u32(fp, count) != 0) return -1;
    for (uint32_t i = 0; i < count; i++) {
        if (override_idx >= 0 && i == (uint32_t)override_idx) {
            if (w_u32(fp, 0) != 0 || w_u32(fp, (uint32_t)override_num) != 0 || w_u32(fp, 0) != 0) return -1;
        } else if (arr[i].str) {
            uint32_t sl = (uint32_t)strlen(arr[i].str);
            if (w_u32(fp, 1) != 0 || w_u32(fp, 0) != 0 || w_u32(fp, sl) != 0) return -1;
            if (sl > 0 && fwrite(arr[i].str, 1, sl, fp) != sl) return -1;
        } else {
            if (w_u32(fp, 0) != 0 || w_u32(fp, (uint32_t)arr[i].number) != 0 || w_u32(fp, 0) != 0) return -1;
        }
    }
    return 0;
}

static int read_globals(FILE *fp, Ai6Value *arr, unsigned max_cap, int apply, uint32_t *out_count) {
    uint32_t count = 0;
    if (r_u32(fp, &count) != 0 || count > 4096u) return -1;
    if (out_count) *out_count = count;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t type = 0, num = 0, sl = 0;
        if (r_u32(fp, &type) != 0 || r_u32(fp, &num) != 0 || r_u32(fp, &sl) != 0) return -1;
        if (sl > 65536u) return -1;
        char *s = NULL;
        if (sl > 0) {
            s = (char *)malloc((size_t)sl + 1u);
            if (!s || fread(s, 1, sl, fp) != sl) { free(s); return -1; }
            s[sl] = 0;
        }
        if (apply && i < max_cap) {
            ai6_val_free(&arr[i]);
            if (type == 1) {
                arr[i].str = s ? s : strdup("");
                arr[i].number = 0;
                s = NULL;
            } else {
                arr[i].number = (int32_t)num;
                arr[i].str = NULL;
            }
        }
        free(s);
    }
    return 0;
}

int ai6_save_slot_exists(const char *save_dir, int slot) {
    if (!save_dir || !save_dir[0] || slot < 0) return 0;
    char p[768];
    snprintf(p, sizeof(p), "%s/FLAG%03d", save_dir, slot);
    struct stat st;
    return (stat(p, &st) == 0 && S_ISREG(st.st_mode)) ? 1 : 0;
}

int ai6_save_write_flag(const char *save_dir, int slot, const Ai6Vm *vm,
                        const char *script_name, uint32_t ckpt_id) {
    if (!save_dir || !save_dir[0] || slot < 0 || !vm) return -1;
    ensure_dir(save_dir);
    char p[768], tmp_p[800];
    snprintf(p, sizeof(p), "%s/FLAG%03d", save_dir, slot);
    snprintf(tmp_p, sizeof(tmp_p), "%s.tmp", p);
    FILE *fp = fopen(tmp_p, "wb");
    if (!fp) return -1;

    int ok = 1;
    char name_buf[260];
    memset(name_buf, 0, sizeof(name_buf));
    snprintf(name_buf, sizeof(name_buf), "%s", script_name ? script_name : "");
    if (fwrite(name_buf, 1, 260, fp) != 260) ok = 0;

    /* Preserve g0[48] = ckpt_id during write; clamp g0 count to [51, AI6_VM_GLOBALS_CAP] */
    uint32_t g0_cnt = vm->global_count[0];
    if (g0_cnt < 51u) g0_cnt = 51u;
    if (g0_cnt > AI6_VM_GLOBALS_CAP) g0_cnt = AI6_VM_GLOBALS_CAP;
    if (ok && write_globals(fp, vm->globals[0], g0_cnt, 48, (int32_t)ckpt_id) != 0) ok = 0;

    uint32_t bc = vm->byte_count ? vm->byte_count : 4096u;
    if (bc > AI6_VM_BYTES_CAP) bc = AI6_VM_BYTES_CAP;
    if (ok && (w_u32(fp, bc) != 0 || fwrite(vm->bytes, 1, bc, fp) != bc)) ok = 0;

    uint32_t wc = vm->word_count ? vm->word_count : 300u;
    if (wc > AI6_VM_WORDS_CAP) wc = AI6_VM_WORDS_CAP;
    if (ok && (w_u32(fp, wc) != 0 || fwrite(vm->words, 2, wc, fp) != wc)) ok = 0;

    uint32_t g1_cnt = vm->global_count[1] ? vm->global_count[1] : 100u;
    if (g1_cnt > AI6_VM_GLOBALS_CAP) g1_cnt = AI6_VM_GLOBALS_CAP;
    if (ok && write_globals(fp, vm->globals[1], g1_cnt, -1, 0) != 0) ok = 0;

    uint32_t gbc = vm->gbyte_count ? vm->gbyte_count : 6000u;
    if (gbc > AI6_VM_GBYTES_CAP) gbc = AI6_VM_GBYTES_CAP;
    if (ok && (w_u32(fp, gbc) != 0 || fwrite(vm->gbytes, 1, gbc, fp) != gbc)) ok = 0;

    if (ok && (fflush(fp) != 0 || ferror(fp))) ok = 0;
    if (fclose(fp) != 0) ok = 0;
    if (!ok) {
        remove(tmp_p);
        return -1;
    }
    if (rename(tmp_p, p) != 0) {
        remove(tmp_p);
        return -1;
    }
    return 0;
}

int ai6_save_read_flag(const char *save_dir, int slot, Ai6Vm *vm,
                       char *out_script_name, size_t script_cap, int load_global_only) {
    if (!save_dir || !save_dir[0] || slot < 0 || !vm) return -1;
    char p[768];
    snprintf(p, sizeof(p), "%s/FLAG%03d", save_dir, slot);
    FILE *fp = fopen(p, "rb");
    if (!fp) return -1;

    Ai6Vm *tmp = ai6_vm_create();
    if (!tmp) { fclose(fp); return -1; }

    char name_buf[260];
    if (fread(name_buf, 1, 260, fp) != 260) goto fail;
    name_buf[259] = 0;

    uint32_t g0_cnt = 0;
    if (read_globals(fp, tmp->globals[0], AI6_VM_GLOBALS_CAP, !load_global_only, &g0_cnt) != 0) goto fail;

    uint32_t bc = 0;
    if (r_u32(fp, &bc) != 0 || bc > AI6_VM_BYTES_CAP) goto fail;
    if (!load_global_only) {
        if (bc > 0 && fread(tmp->bytes, 1, bc, fp) != bc) goto fail;
        tmp->byte_count = bc;
    } else {
        if (fseek(fp, (long)bc, SEEK_CUR) != 0) goto fail;
    }

    uint32_t wc = 0;
    if (r_u32(fp, &wc) != 0 || wc > AI6_VM_WORDS_CAP) goto fail;
    if (!load_global_only) {
        if (wc > 0 && fread(tmp->words, 2, wc, fp) != wc) goto fail;
        tmp->word_count = wc;
    } else {
        if (fseek(fp, (long)(wc * 2u), SEEK_CUR) != 0) goto fail;
    }

    uint32_t g1_cnt = 0;
    if (read_globals(fp, tmp->globals[1], AI6_VM_GLOBALS_CAP, !load_global_only, &g1_cnt) != 0) goto fail;

    int has_gbytes = 0;
    uint32_t gbc = 0;
    if (r_u32(fp, &gbc) == 0) {
        if (gbc > AI6_VM_GBYTES_CAP) goto fail;
        if (gbc > 0 && fread(tmp->gbytes, 1, gbc, fp) != gbc) goto fail;
        tmp->gbyte_count = gbc;
        has_gbytes = 1;
    }

    fclose(fp);

    /* Commit validated data into live VM */
    if (out_script_name && script_cap > 0) snprintf(out_script_name, script_cap, "%s", name_buf);
    if (!load_global_only) {
        uint32_t n0 = g0_cnt < AI6_VM_GLOBALS_CAP ? g0_cnt : AI6_VM_GLOBALS_CAP;
        for (uint32_t i = 0; i < n0; i++) {
            ai6_val_free(&vm->globals[0][i]);
            vm->globals[0][i] = tmp->globals[0][i];
            tmp->globals[0][i].str = NULL;
            tmp->globals[0][i].number = 0;
        }
        if (n0 > vm->global_count[0]) vm->global_count[0] = n0;

        if (tmp->byte_count > 0) memcpy(vm->bytes, tmp->bytes, tmp->byte_count);
        vm->byte_count = tmp->byte_count;

        if (tmp->word_count > 0) memcpy(vm->words, tmp->words, (size_t)tmp->word_count * 2u);
        vm->word_count = tmp->word_count;

        uint32_t n1 = g1_cnt < AI6_VM_GLOBALS_CAP ? g1_cnt : AI6_VM_GLOBALS_CAP;
        for (uint32_t i = 0; i < n1; i++) {
            ai6_val_free(&vm->globals[1][i]);
            vm->globals[1][i] = tmp->globals[1][i];
            tmp->globals[1][i].str = NULL;
            tmp->globals[1][i].number = 0;
        }
        if (n1 > vm->global_count[1]) vm->global_count[1] = n1;
    }
    if (has_gbytes) {
        if (tmp->gbyte_count > 0) memcpy(vm->gbytes, tmp->gbytes, tmp->gbyte_count);
        vm->gbyte_count = tmp->gbyte_count;
    }

    ai6_vm_destroy(tmp);
    return 0;

fail:
    fclose(fp);
    ai6_vm_destroy(tmp);
    return -1;
}

int ai6_save_load_global(const char *save_dir, Ai6Vm *vm) {
    return ai6_save_read_flag(save_dir, 0, vm, NULL, 0, 1);
}

int ai6_save_write_global(const char *save_dir, const Ai6Vm *vm) {
    return ai6_save_write_flag(save_dir, 0, vm, "flagini.mes", 0);
}

int ai6_save_merge_global(const char *save_dir, const Ai6Vm *vm) {
    if (!save_dir || !save_dir[0] || !vm) return -1;
    Ai6Vm *tmp = ai6_vm_create();
    if (!tmp) return -1;
    tmp->byte_count = vm->byte_count;
    tmp->word_count = vm->word_count;
    tmp->gbyte_count = vm->gbyte_count;
    tmp->global_count[0] = vm->global_count[0];
    tmp->global_count[1] = vm->global_count[1];
    if (ai6_save_read_flag(save_dir, 0, tmp, NULL, 0, 0) == 0) {
        unsigned bc = vm->byte_count < AI6_VM_BYTES_CAP ? vm->byte_count : AI6_VM_BYTES_CAP;
        for (unsigned i = 0; i < bc; i++) {
            if (vm->bytes[i] > tmp->bytes[i]) tmp->bytes[i] = vm->bytes[i];
        }
        unsigned gbc = vm->gbyte_count < AI6_VM_GBYTES_CAP ? vm->gbyte_count : AI6_VM_GBYTES_CAP;
        for (unsigned i = 0; i < gbc; i++) {
            if (vm->gbytes[i] > tmp->gbytes[i]) tmp->gbytes[i] = vm->gbytes[i];
        }
    } else {
        memcpy(tmp->bytes, vm->bytes, sizeof(tmp->bytes));
        memcpy(tmp->words, vm->words, sizeof(tmp->words));
        memcpy(tmp->gbytes, vm->gbytes, sizeof(tmp->gbytes));
        for (int g = 0; g < 2; g++) {
            for (unsigned i = 0; i < AI6_VM_GLOBALS_CAP; i++) {
                ai6_val_free(&tmp->globals[g][i]);
                tmp->globals[g][i] = ai6_val_dup(&vm->globals[g][i]);
            }
        }
    }
    int rc = ai6_save_write_flag(save_dir, 0, tmp, "flagini.mes", 0);
    ai6_vm_destroy(tmp);
    return rc;
}

int ai6_save_read_range(const char *save_dir, int slot, Ai6Vm *vm, int kind, int start, int count) {
    if (!save_dir || !vm || slot < 0 || start < 0 || count <= 0) return -1;
    Ai6Vm *tmp = ai6_vm_create();
    if (!tmp) return -1;
    int ok = (ai6_save_read_flag(save_dir, slot, tmp, NULL, 0, 0) == 0);
    if (kind == 3) {
        for (int i = 0; i < count && start + i < AI6_VM_BYTES_CAP; i++) {
            vm->bytes[start + i] = ok ? tmp->bytes[start + i] : 0;
        }
    } else if (kind == 4) {
        for (int i = 0; i < count && start + i < AI6_VM_WORDS_CAP; i++) {
            vm->words[start + i] = ok ? tmp->words[start + i] : 0;
        }
    } else if (kind == 6) {
        for (int i = 0; i < count && start + i < AI6_VM_GLOBALS_CAP; i++) {
            ai6_val_free(&vm->globals[1][start + i]);
            vm->globals[1][start + i] = ok ? ai6_val_dup(&tmp->globals[1][start + i]) : ai6_val_int(0);
        }
    }
    ai6_vm_destroy(tmp);
    return ok ? 0 : -1;
}

/* Thumbnail: 200x150 BGRA stored atomically as raw 12-byte header + BGRA */
int ai6_save_write_thumb(const char *save_dir, int slot, const Ai6Image *screen) {
    if (!save_dir || !save_dir[0] || slot < 0 || !screen || !screen->bgra ||
        screen->w <= 0 || screen->h <= 0) return -1;
    ensure_dir(save_dir);
    char p[768], tmp_p[800];
    snprintf(p, sizeof(p), "%s/Thm%03d", save_dir, slot);
    snprintf(tmp_p, sizeof(tmp_p), "%s.tmp", p);
    FILE *fp = fopen(tmp_p, "wb");
    if (!fp) return -1;

    int ok = 1;
    int tw = 200, th = 150;
    if (fwrite("THM2", 1, 4, fp) != 4 || w_u32(fp, (uint32_t)tw) != 0 || w_u32(fp, (uint32_t)th) != 0) {
        ok = 0;
    }
    uint8_t row[200 * 4];
    for (int y = 0; ok && y < th; y++) {
        int sy = (y * screen->h) / th;
        if (sy >= screen->h) sy = screen->h - 1;
        for (int x = 0; x < tw; x++) {
            int sx = (x * screen->w) / tw;
            if (sx >= screen->w) sx = screen->w - 1;
            const uint8_t *sp = screen->bgra + ((size_t)sy * (size_t)screen->w + (size_t)sx) * 4u;
            row[x * 4 + 0] = sp[0];
            row[x * 4 + 1] = sp[1];
            row[x * 4 + 2] = sp[2];
            row[x * 4 + 3] = 255;
        }
        if (fwrite(row, 1, sizeof(row), fp) != sizeof(row)) ok = 0;
    }
    if (ok && (fflush(fp) != 0 || ferror(fp))) ok = 0;
    if (fclose(fp) != 0) ok = 0;
    if (!ok) {
        remove(tmp_p);
        return -1;
    }
    if (rename(tmp_p, p) != 0) {
        remove(tmp_p);
        return -1;
    }
    return 0;
}

int ai6_save_read_thumb(const char *save_dir, int slot, Ai6Image *out_img) {
    if (!save_dir || !save_dir[0] || slot < 0 || !out_img) return -1;
    char p[768];
    snprintf(p, sizeof(p), "%s/Thm%03d", save_dir, slot);
    FILE *fp = fopen(p, "rb");
    if (!fp) return -1;
    char magic[4];
    if (fread(magic, 1, 4, fp) != 4) { fclose(fp); return -1; }
    if (memcmp(magic, "THM2", 4) == 0) {
        uint32_t tw = 0, th = 0;
        if (r_u32(fp, &tw) != 0 || r_u32(fp, &th) != 0 || tw == 0 || th == 0 || tw > 800 || th > 600) {
            fclose(fp);
            return -1;
        }
        if (ai6_image_alloc(out_img, (int)tw, (int)th) != 0) { fclose(fp); return -1; }
        size_t n = (size_t)tw * (size_t)th * 4u;
        if (fread(out_img->bgra, 1, n, fp) != n) { ai6_image_free(out_img); fclose(fp); return -1; }
        fclose(fp);
        return 0;
    }
    /* PC original Thm%03d is 338688 bytes = 24/32-bit BMP; handle gracefully */
    if (fseek(fp, 0, SEEK_END) == 0) {
        long sz = ftell(fp);
        if (sz == 338688) {
            fseek(fp, 0, SEEK_SET);
            uint8_t bh[54];
            if (fread(bh, 1, 54, fp) == 54 && bh[0] == 'B' && bh[1] == 'M') {
                int bw = (int)((uint32_t)bh[18] | ((uint32_t)bh[19] << 8));
                int bh_h = (int)((uint32_t)bh[22] | ((uint32_t)bh[23] << 8));
                int bpp = (int)((uint32_t)bh[28] | ((uint32_t)bh[29] << 8));
                if (bw > 0 && bw <= 800 && bh_h > 0 && bh_h <= 600 && (bpp == 24 || bpp == 32)) {
                    if (ai6_image_alloc(out_img, bw, bh_h) == 0) {
                        size_t stride = (size_t)((bw * (bpp / 8) + 3) & ~3);
                        uint8_t *line = (uint8_t *)malloc(stride);
                        if (!line) {
                            ai6_image_free(out_img);
                            fclose(fp);
                            return -1;
                        }
                        for (int y = 0; y < bh_h; y++) {
                            if (fread(line, 1, stride, fp) != stride) {
                                free(line);
                                ai6_image_free(out_img);
                                fclose(fp);
                                return -1;
                            }
                            uint8_t *dp = out_img->bgra + (size_t)(bh_h - 1 - y) * (size_t)bw * 4u;
                            for (int x = 0; x < bw; x++) {
                                dp[x * 4 + 0] = line[x * (bpp / 8) + 0];
                                dp[x * 4 + 1] = line[x * (bpp / 8) + 1];
                                dp[x * 4 + 2] = line[x * (bpp / 8) + 2];
                                dp[x * 4 + 3] = 255;
                            }
                        }
                        free(line);
                        fclose(fp);
                        return 0;
                    }
                }
            }
        }
    }
    fclose(fp);
    return -1;
}

int ai6_onemes_load(const char *save_dir, uint8_t *bits, size_t bit_bytes) {
    if (!save_dir || !save_dir[0] || !bits || bit_bytes == 0) return -1;
    char p[768];
    snprintf(p, sizeof(p), "%s/onemes.dat", save_dir);
    FILE *fp = fopen(p, "rb");
    if (!fp) return -1;
    size_t n = fread(bits, 1, bit_bytes, fp);
    fclose(fp);
    return (n > 0) ? 0 : -1;
}

int ai6_onemes_save(const char *save_dir, const uint8_t *bits, size_t bit_bytes) {
    if (!save_dir || !save_dir[0] || !bits || bit_bytes == 0) return -1;
    ensure_dir(save_dir);
    char p[768], tmp_p[800];
    snprintf(p, sizeof(p), "%s/onemes.dat", save_dir);
    snprintf(tmp_p, sizeof(tmp_p), "%s.tmp", p);
    FILE *fp = fopen(tmp_p, "wb");
    if (!fp) return -1;
    int ok = (fwrite(bits, 1, bit_bytes, fp) == bit_bytes);
    if (ok && (fflush(fp) != 0 || ferror(fp))) ok = 0;
    if (fclose(fp) != 0) ok = 0;
    if (!ok) {
        remove(tmp_p);
        return -1;
    }
    if (rename(tmp_p, p) != 0) {
        remove(tmp_p);
        return -1;
    }
    return 0;
}
