#include "ai6_runtime.h"
#include "ai6_lzss.h"
#include "ai6_tables.h"
#include <SDL.h>
#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#ifdef __ANDROID__
#include <android/log.h>
#endif

static void log_msg(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
#ifdef __ANDROID__
    __android_log_vprint(ANDROID_LOG_INFO, "ElfHub-AI6", fmt, ap);
#else
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
#endif
    va_end(ap);
}

static void log_crash_diag_rt(const char *fmt, ...) {
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    log_msg("%s", msg);

    const char *crash_path = getenv("ELFHUB_CRASH_LOG_PATH");
    if (crash_path && crash_path[0]) {
        FILE *fp = fopen(crash_path, "ab");
        if (fp) {
            fprintf(fp, "[AI6WIN] %s\n", msg);
            fflush(fp);
            fclose(fp);
        }
    }
}

static Ai6ZipOverlay *rt_zip(Ai6Runtime *rt) {
    return (rt && rt->has_zip_overlay) ? &rt->zip_overlay : NULL;
}

static int is_overlay_mode(Ai6ModalMode m) {
    return m == AI6_MODE_SAVE_LOAD || m == AI6_MODE_BACKLOG ||
           m == AI6_MODE_CONFIG || m == AI6_MODE_CONFIRM_EXIT;
}

typedef struct {
    int width, height;
    int codepage;
    int script_encode;
    int data_encode;
    int layer_encode;
    int music_encode;
    int effect_encode;
    int voice_encode;
    char startup[64];
    char mes_arc[64];
    char data_arc[64];
    char layer_arc[64];
    char music_arc[64];
    char effect_arc[64];
    char voice_arc[64];
} Ai6IniCfg;

static void trim_ws(char *s) {
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\r' || s[n - 1] == '\n' || s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = 0;
    char *p = s;
    while (*p == ' ' || *p == '\t') p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
}

static void clean_ini_value(char *v) {
    trim_ws(v);
    if (!v[0]) return;
    /* Strip inline ';' comment when preceded by whitespace and outside quotes */
    int in_quote = 0;
    char qch = 0;
    for (char *p = v; *p; p++) {
        if (!in_quote && (*p == '"' || *p == '\'')) {
            in_quote = 1;
            qch = *p;
        } else if (in_quote && *p == qch) {
            in_quote = 0;
        } else if (!in_quote && *p == ';' && p > v && (p[-1] == ' ' || p[-1] == '\t')) {
            *p = 0;
            break;
        }
    }
    trim_ws(v);
    size_t n = strlen(v);
    if (n >= 2 && ((v[0] == '"' && v[n - 1] == '"') || (v[0] == '\'' && v[n - 1] == '\''))) {
        v[n - 1] = 0;
        memmove(v, v + 1, n - 1);
        trim_ws(v);
    }
}

static void sanitize_ini_filename(const char *src, char *dst, size_t dst_cap) {
    if (!src || !dst || dst_cap == 0) return;
    const char *p = src;
    /* Strip leading .\ or ./ */
    while ((p[0] == '.' && (p[1] == '\\' || p[1] == '/'))) p += 2;
    /* If absolute Windows drive path (e.g. D:\game\mes.arc), keep basename only */
    if (isalpha((unsigned char)p[0]) && p[1] == ':') {
        const char *slash = strrchr(p, '/');
        const char *bslash = strrchr(p, '\\');
        const char *last = (bslash && (!slash || bslash > slash)) ? bslash : slash;
        if (last && last[1]) p = last + 1;
    }
    snprintf(dst, dst_cap, "%s", p);
}

/* Reads an INI file as UTF-8/ANSI text, decoding UTF-16LE if detected. */
static char *read_ini_text(const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    if (fseek(fp, 0, SEEK_END) != 0) { fclose(fp); return NULL; }
    long len = ftell(fp);
    if (len <= 0 || len > 512 * 1024 || fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        return NULL;
    }
    uint8_t *raw = (uint8_t *)malloc((size_t)len + 2u);
    if (!raw) { fclose(fp); return NULL; }
    if (fread(raw, 1, (size_t)len, fp) != (size_t)len) {
        free(raw);
        fclose(fp);
        return NULL;
    }
    fclose(fp);
    raw[len] = 0;
    raw[len + 1] = 0;

    int is_utf16le = 0;
    size_t start = 0;
    if (len >= 2 && raw[0] == 0xFF && raw[1] == 0xFE) {
        is_utf16le = 1;
        start = 2;
    } else if (len >= 16) {
        int odd_nul = 0, sample = len < 64 ? (int)len : 64;
        for (int i = 1; i < sample; i += 2) {
            if (raw[i] == 0) odd_nul++;
        }
        if (odd_nul * 3 >= sample) is_utf16le = 1;
    }

    if (is_utf16le) {
        size_t units = ((size_t)len - start) / 2u;
        char *utf8 = (char *)malloc(units * 3u + 1u);
        if (!utf8) { free(raw); return NULL; }
        size_t o = 0;
        for (size_t i = 0; i < units; i++) {
            uint16_t ch = (uint16_t)raw[start + i * 2u] | ((uint16_t)raw[start + i * 2u + 1u] << 8);
            if (ch == 0) continue;
            if (ch < 0x80u) {
                utf8[o++] = (char)ch;
            } else if (ch < 0x800u) {
                utf8[o++] = (char)(0xC0u | (ch >> 6));
                utf8[o++] = (char)(0x80u | (ch & 0x3Fu));
            } else {
                utf8[o++] = (char)(0xE0u | (ch >> 12));
                utf8[o++] = (char)(0x80u | ((ch >> 6) & 0x3Fu));
                utf8[o++] = (char)(0x80u | (ch & 0x3Fu));
            }
        }
        utf8[o] = 0;
        free(raw);
        return utf8;
    }

    if (len >= 3 && raw[0] == 0xEF && raw[1] == 0xBB && raw[2] == 0xBF) {
        memmove(raw, raw + 3, (size_t)len - 2u);
    }
    return (char *)raw;
}

static int parse_ai6_ini(const char *path, Ai6IniCfg *cfg, int require_script_section) {
    char *text = read_ini_text(path);
    if (!text) return 0;

    if (require_script_section) {
        int found = 0;
        const char *p = text;
        while (*p) {
            while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
            if (strncasecmp(p, "[Script]", 8) == 0 || strncasecmp(p, "[Mes]", 5) == 0) {
                found = 1;
                break;
            }
            while (*p && *p != '\n') p++;
        }
        if (!found) {
            free(text);
            return 0;
        }
    }

    char sec[64] = "";
    char *cur = text;
    while (*cur) {
        char *nl = strchr(cur, '\n');
        if (nl) *nl = 0;
        char line[512];
        snprintf(line, sizeof(line), "%.511s", cur);
        cur = nl ? (nl + 1) : (cur + strlen(cur));

        trim_ws(line);
        if (!line[0] || line[0] == ';' || line[0] == '#') continue;
        if (line[0] == '[') {
            char *r = strchr(line, ']');
            if (r) {
                *r = 0;
                snprintf(sec, sizeof(sec), "%.63s", line + 1);
                trim_ws(sec);
            }
            continue;
        }
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = line, *v = eq + 1;
        trim_ws(k);
        clean_ini_value(v);
        if (!v[0]) continue;
        if (strcasecmp(k, "CodePage") == 0) {
            cfg->codepage = atoi(v);
        }
        if (strcasecmp(sec, "Display") == 0 || strcasecmp(sec, "Screen") == 0 || strcasecmp(sec, "Window") == 0) {
            if (strcasecmp(k, "Width") == 0 || strcasecmp(k, "ScreenWidth") == 0) cfg->width = atoi(v);
            else if (strcasecmp(k, "Height") == 0 || strcasecmp(k, "ScreenHeight") == 0) cfg->height = atoi(v);
        } else if (strcasecmp(sec, "Script") == 0 || strcasecmp(sec, "Mes") == 0) {
            if (strcasecmp(k, "StartUp") == 0 || strcasecmp(k, "Start") == 0) sanitize_ini_filename(v, cfg->startup, sizeof(cfg->startup));
            else if (strcasecmp(k, "File") == 0 || strcasecmp(k, "Archive") == 0) sanitize_ini_filename(v, cfg->mes_arc, sizeof(cfg->mes_arc));
            else if (strcasecmp(k, "Encode") == 0) cfg->script_encode = atoi(v) ? 1 : 0;
        } else if (strcasecmp(sec, "Layer") == 0 || strcasecmp(sec, "Graph") == 0 || strcasecmp(sec, "CG") == 0) {
            if (strcasecmp(k, "File") == 0 || strcasecmp(k, "Archive") == 0) sanitize_ini_filename(v, cfg->layer_arc, sizeof(cfg->layer_arc));
            else if (strcasecmp(k, "Encode") == 0) cfg->layer_encode = atoi(v) ? 1 : 0;
        } else if (strcasecmp(sec, "Data") == 0) {
            if (strcasecmp(k, "File") == 0 || strcasecmp(k, "Archive") == 0) sanitize_ini_filename(v, cfg->data_arc, sizeof(cfg->data_arc));
            else if (strcasecmp(k, "Encode") == 0) cfg->data_encode = atoi(v) ? 1 : 0;
        } else if (strcasecmp(sec, "Music") == 0 || strcasecmp(sec, "BGM") == 0) {
            if (strcasecmp(k, "File") == 0 || strcasecmp(k, "Archive") == 0) sanitize_ini_filename(v, cfg->music_arc, sizeof(cfg->music_arc));
            else if (strcasecmp(k, "Encode") == 0) cfg->music_encode = atoi(v) ? 1 : 0;
        } else if (strcasecmp(sec, "Effect") == 0 || strcasecmp(sec, "SE") == 0) {
            if (strcasecmp(k, "File") == 0 || strcasecmp(k, "Archive") == 0) sanitize_ini_filename(v, cfg->effect_arc, sizeof(cfg->effect_arc));
            else if (strcasecmp(k, "Encode") == 0) cfg->effect_encode = atoi(v) ? 1 : 0;
        } else if (strcasecmp(sec, "Voice") == 0) {
            if (strcasecmp(k, "File") == 0 || strcasecmp(k, "Archive") == 0) sanitize_ini_filename(v, cfg->voice_arc, sizeof(cfg->voice_arc));
            else if (strcasecmp(k, "Encode") == 0) cfg->voice_encode = atoi(v) ? 1 : 0;
        }
    }
    free(text);
    return 1;
}

static int file_has_zip_magic(const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return 0;
    uint8_t sig[4] = {0, 0, 0, 0};
    size_t n = fread(sig, 1, 4, fp);
    fclose(fp);
    return (n == 4 && sig[0] == 'P' && sig[1] == 'K' && sig[2] == 0x03 && sig[3] == 0x04);
}

static void detect_ini_and_encoding(Ai6Runtime *rt, Ai6Encoding req_enc, Ai6IniCfg *cfg) {
    char p[768];
    memset(cfg, 0, sizeof(*cfg));
    cfg->width = AI6_SCREEN_W;
    cfg->height = AI6_SCREEN_H;
    cfg->script_encode = 1;
    cfg->data_encode = 1;
    cfg->layer_encode = -1;
    cfg->music_encode = -1;
    cfg->effect_encode = -1;
    cfg->voice_encode = -1;
    snprintf(cfg->startup, sizeof(cfg->startup), "start.mes");
    snprintf(cfg->mes_arc, sizeof(cfg->mes_arc), "mes.arc");
    snprintf(cfg->data_arc, sizeof(cfg->data_arc), "data.arc");
    snprintf(cfg->layer_arc, sizeof(cfg->layer_arc), "layer.arc");
    snprintf(cfg->music_arc, sizeof(cfg->music_arc), "music.arc");
    snprintf(cfg->effect_arc, sizeof(cfg->effect_arc), "effect.arc");
    snprintf(cfg->voice_arc, sizeof(cfg->voice_arc), "voice.arc");

    /* 1. Scan for custom-named AI6WIN INI files (containing [Script]) as lowest priority */
    DIR *d = opendir(rt->game_dir);
    if (d) {
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            size_t nl = strlen(de->d_name);
            if (nl < 5 || strcasecmp(de->d_name + nl - 4, ".ini") != 0) continue;
            if (strncasecmp(de->d_name, "ai6win", 6) == 0 ||
                strcasecmp(de->d_name, "id.ini") == 0 ||
                strcasecmp(de->d_name, "desktop.ini") == 0) continue;
            if ((size_t)snprintf(p, sizeof(p), "%s/%s", rt->game_dir, de->d_name) < sizeof(p)) {
                if (parse_ai6_ini(p, cfg, 1)) {
                    log_msg("[ai6] Parsed custom INI: %s", de->d_name);
                }
            }
        }
        closedir(d);
    }

    /* 2. Standard AI6Win.ini and Chinese patch override INIs in priority order */
    static const char *k_ini_names[] = {
        "AI6Win.ini", "AI6Win_CN.ini", "AI6Win_CHS.ini", "AI6Win_SC.ini",
        "AI6Win_CHT.ini", "AI6Win_ZH.ini", "AI6Win_GB.ini"
    };
    int has_cn_ini = 0;
    for (size_t i = 0; i < sizeof(k_ini_names) / sizeof(k_ini_names[0]); i++) {
        if (ai6_find_file_ci(rt->game_dir, k_ini_names[i], p, sizeof(p)) == 0) {
            parse_ai6_ini(p, cfg, 0);
            if (i >= 1) has_cn_ini = 1;
        }
    }
    if (cfg->width < 320 || cfg->width > 1920) cfg->width = AI6_SCREEN_W;
    if (cfg->height < 240 || cfg->height > 1200) cfg->height = AI6_SCREEN_H;

    /* Auto-detect xermaoarchive.bin or any ZIP-format patch .bin overlay */
    if (ai6_find_file_ci(rt->game_dir, "xermaoarchive.bin", p, sizeof(p)) == 0) {
        if (ai6_zip_open(&rt->zip_overlay, p) == 0) {
            rt->has_zip_overlay = 1;
            log_msg("[ai6] Loaded Chinese patch overlay: %s (%u files)", p, rt->zip_overlay.count);
        }
    }
    if (!rt->has_zip_overlay) {
        DIR *zd = opendir(rt->game_dir);
        if (zd) {
            struct dirent *de;
            while ((de = readdir(zd)) != NULL) {
                size_t nl = strlen(de->d_name);
                if (nl < 5) continue;
                int is_bin = (strcasecmp(de->d_name + nl - 4, ".bin") == 0);
                int is_zip = (strcasecmp(de->d_name + nl - 4, ".zip") == 0);
                if (!is_bin && !is_zip) continue;
                if ((size_t)snprintf(p, sizeof(p), "%s/%s", rt->game_dir, de->d_name) >= sizeof(p)) continue;
                if (file_has_zip_magic(p) && ai6_zip_open(&rt->zip_overlay, p) == 0) {
                    rt->has_zip_overlay = 1;
                    log_msg("[ai6] Loaded ZIP patch overlay: %s (%u files)", p, rt->zip_overlay.count);
                    break;
                }
            }
            closedir(zd);
        }
    }
    if (req_enc == AI6_ENC_AUTO) {
        if (cfg->codepage == 936) {
            rt->encoding = AI6_ENC_CP936;
        } else if (cfg->codepage == 932) {
            rt->encoding = AI6_ENC_CP932;
        } else if (cfg->codepage == 65001) {
            rt->encoding = AI6_ENC_UTF8;
        } else if (rt->has_zip_overlay || has_cn_ini ||
            ai6_find_file_ci(rt->game_dir, "AI6WIN_CN.exe", p, sizeof(p)) == 0 ||
            ai6_find_file_ci(rt->game_dir, "AI6WIN_CHS.exe", p, sizeof(p)) == 0 ||
            ai6_find_file_ci(rt->game_dir, "AI6WIN_SC.exe", p, sizeof(p)) == 0 ||
            ai6_find_file_ci(rt->game_dir, "AI6WIN_CHT.exe", p, sizeof(p)) == 0 ||
            ai6_find_file_ci(rt->game_dir, "AI6WIN_ZH.exe", p, sizeof(p)) == 0 ||
            ai6_find_file_ci(rt->game_dir, "mes_cn.arc", p, sizeof(p)) == 0 ||
            ai6_find_file_ci(rt->game_dir, "mes_chs.arc", p, sizeof(p)) == 0 ||
            ai6_find_file_ci(rt->game_dir, "mes_sc.arc", p, sizeof(p)) == 0) {
            rt->encoding = AI6_ENC_CP936;
        } else {
            rt->encoding = AI6_ENC_CP932;
        }
    } else {
        rt->encoding = req_enc;
    }
}

int ai6_runtime_load_script(Ai6Runtime *rt, const char *name) {
    if (!rt || !rt->vm || !name || !name[0]) return -1;
    int existing = ai6_vm_find_module(rt->vm, name);
    if (existing >= 0) return existing;
    uint8_t *buf = NULL;
    size_t sz = 0;
    if (ai6_arc_read_name(&rt->mes_arc, rt_zip(rt), name, &buf, &sz) != 0) {
        log_msg("[ai6] Failed to load script: %s", name);
        return -1;
    }
    int id = ai6_vm_add_module(rt->vm, name, buf, sz);

    /* Fallback 1: repacked uncompressed mes.arc whose INI still has Encode=1 */
    if (id < 0 && rt->mes_arc.fp && rt->mes_arc.encode_mode != 0) {
        int aidx = ai6_arc_find(&rt->mes_arc, name);
        if (aidx >= 0) {
            uint8_t *raw = NULL;
            size_t rsz = 0;
            if (ai6_arc_read_index_raw(&rt->mes_arc, (uint32_t)aidx, &raw, &rsz) == 0) {
                id = ai6_vm_add_module(rt->vm, name, raw, rsz);
                free(raw);
                if (id >= 0) {
                    log_msg("[ai6] Auto-detected uncompressed mes archive (switching Encode=0) on %s", name);
                    ai6_arc_set_encode_mode(&rt->mes_arc, 0);
                }
            }
        }
    }

    /* Fallback 2: loose or Encode=0 LZSS-compressed .mes file (never double-decompress!) */
    if (id < 0 && sz > 0) {
        int came_from_encoded_arc = (rt->mes_arc.fp && rt->mes_arc.encode_mode == 1 &&
                                     ai6_arc_find(&rt->mes_arc, name) >= 0);
        if (!came_from_encoded_arc) {
            size_t cap = sz * 8u + 4096u;
            if (cap > 16u * 1024u * 1024u) cap = 16u * 1024u * 1024u;
            uint8_t *dec = (uint8_t *)malloc(cap + 1u);
            if (dec) {
                size_t written = 0;
                if (ai6_lzss_decompress_ex(buf, sz, dec, cap, &written) == 0 && written >= 4u) {
                    dec[written] = 0;
                    id = ai6_vm_add_module(rt->vm, name, dec, written);
                    if (id >= 0) {
                        log_msg("[ai6] Loaded LZSS-decompressed script fallback: %s (%zu -> %zu bytes)",
                                name, sz, written);
                    }
                }
                free(dec);
            }
        }
    }
    free(buf);

    if (id < 0) log_msg("[ai6] Failed to parse script %s: %s", name, rt->vm->error);
    return id;
}

static int load_rmt_decoded(Ai6Runtime *rt, const char *name, Ai6Image *out) {
    if (!rt || !name || !name[0] || !out) return -1;
    uint8_t *raw = NULL;
    size_t sz = 0;
    Ai6ZipOverlay *zip = rt->has_zip_overlay ? &rt->zip_overlay : NULL;
    if (ai6_arc_read_name(&rt->layer_arc, zip, name, &raw, &sz) != 0) {
        if (!strchr(name, '.')) {
            char tmp[160];
            snprintf(tmp, sizeof(tmp), "%s.rmt", name);
            if (ai6_arc_read_name(&rt->layer_arc, zip, tmp, &raw, &sz) != 0) {
                snprintf(tmp, sizeof(tmp), "%s.akb", name);
                if (ai6_arc_read_name(&rt->layer_arc, zip, tmp, &raw, &sz) != 0) return -1;
            }
        } else {
            return -1;
        }
    }
    int rc = ai6_rmt_decode(raw, sz, out);
    free(raw);
    return rc;
}

static void char_clear_all(Ai6Runtime *rt) {
    if (!rt) return;
    ai6_ax_free(&rt->ax);
    ai6_image_free(&rt->char_base);
    ai6_image_free(&rt->char_anim);
    ai6_image_free(&rt->char_composed);
    rt->char_visible = 0;
    rt->char_dirty = 0;
    rt->char_expr_valid = 0;
    rt->char_blink_valid = 0;
}

static void char_rebuild_composed(Ai6Runtime *rt) {
    if (!rt || !rt->char_base.bgra) {
        if (rt) {
            ai6_image_free(&rt->char_composed);
            rt->char_dirty = 0;
        }
        return;
    }
    int cw = rt->char_base.w;
    int ch = rt->char_base.h;
    int bx = rt->char_base.x;
    int by = rt->char_base.y;
    if (bx != 0 || by != 0 || cw < rt->screen_w || ch < rt->screen_h) {
        if (rt->screen_w > cw) cw = rt->screen_w;
        if (rt->screen_h > ch) ch = rt->screen_h;
    }
    if (!rt->char_composed.bgra || rt->char_composed.w != cw || rt->char_composed.h != ch) {
        if (ai6_image_alloc(&rt->char_composed, cw, ch) != 0) {
            rt->char_dirty = 0;
            return;
        }
    } else {
        memset(rt->char_composed.bgra, 0, (size_t)cw * (size_t)ch * 4u);
    }
    ai6_image_blit(&rt->char_composed, bx, by, &rt->char_base, 0, 0,
                   rt->char_base.w, rt->char_base.h, 0, 255);
    if (rt->char_anim.bgra) {
        if (rt->char_expr_valid) {
            const Ai6AxDesc *d = &rt->char_expr_desc;
            ai6_image_blit(&rt->char_composed, d->dx, d->dy, &rt->char_anim,
                           d->sx, d->sy, d->sw, d->sh, 0, 255);
        }
        if (rt->char_blink_valid) {
            const Ai6AxDesc *d = &rt->char_blink_desc;
            ai6_image_blit(&rt->char_composed, d->dx, d->dy, &rt->char_anim,
                           d->sx, d->sy, d->sw, d->sh, 0, 255);
        }
    }
    rt->char_dirty = 0;
}

void ai6_runtime_composite_char(Ai6Runtime *rt, Ai6Image *dst, int off_x, int off_y) {
    if (!rt || !rt->char_visible || !rt->char_base.bgra || !dst || !dst->bgra) return;
    if (rt->char_dirty || !rt->char_composed.bgra) {
        char_rebuild_composed(rt);
    }
    if (rt->char_composed.bgra) {
        ai6_image_blit(dst, off_x, off_y, &rt->char_composed, 0, 0,
                       rt->char_composed.w, rt->char_composed.h, 1, 255);
    }
}

int ai6_runtime_load_rmt_to_layer(Ai6Runtime *rt, int layer, const char *name) {
    if (layer < 0 || layer >= AI6_MAX_LAYERS || !name || !name[0]) return -1;
    Ai6Image decoded;
    if (load_rmt_decoded(rt, name, &decoded) != 0) return -1;

    if (!rt->layers[layer].bgra ||
        (decoded.x == 0 && decoded.y == 0 && decoded.w >= rt->layers[layer].w && decoded.h >= rt->layers[layer].h)) {
        ai6_image_free(&rt->layers[layer]);
        rt->layers[layer] = decoded;
    } else {
        /* Blit at decoded offset if target layer is already allocated canvas, or replace if layer>=2 */
        if (layer >= 2 && decoded.x == 0 && decoded.y == 0) {
            ai6_image_free(&rt->layers[layer]);
            rt->layers[layer] = decoded;
        } else {
            ai6_image_blit(&rt->layers[layer], decoded.x, decoded.y, &decoded, 0, 0, decoded.w, decoded.h, 0, 255);
            ai6_image_free(&decoded);
        }
    }
    if (layer <= 2 && strstr(name, ".rmt")) {
        snprintf(rt->last_bg_rmt, sizeof(rt->last_bg_rmt), "%s", name);
    }
    rt->frame_dirty = 1;
    return 0;
}

static void load_area_file(Ai6Runtime *rt, Ai6Area *dst, const char *name) {
    uint8_t *raw = NULL;
    size_t sz = 0;
    if (ai6_arc_read_name(&rt->data_arc, rt_zip(rt), name, &raw, &sz) == 0) {
        ai6_area_free(dst);
        ai6_area_parse(raw, sz, dst);
        free(raw);
    }
}

static void ax_draw_callback(const Ai6AxDesc *desc, unsigned cell_idx, void *ctx) {
    Ai6Runtime *rt = (Ai6Runtime *)ctx;
    if (!rt || !desc) return;
    if (rt->char_anim.bgra && rt->char_base.bgra) {
        unsigned bank = cell_idx / AI6_AX_CELLS_PER_BANK;
        if (bank == 0u) {
            rt->char_expr_desc = *desc;
            rt->char_expr_valid = 1;
        } else {
            rt->char_blink_desc = *desc;
            rt->char_blink_valid = 1;
        }
        rt->char_dirty = 1;
        rt->frame_dirty = 1;
        return;
    }
    int src_layer = desc->kind;
    if (src_layer >= 0 && src_layer < AI6_MAX_LAYERS && rt->layers[src_layer].bgra && rt->layers[1].bgra) {
        ai6_image_blit(&rt->layers[1], desc->dx, desc->dy, &rt->layers[src_layer],
                       desc->sx, desc->sy, desc->sw, desc->sh, 1, 255);
        rt->frame_dirty = 1;
    }
}

static void char_select_expr(Ai6Runtime *rt, int bank, int cell) {
    if (!rt || !rt->ax.data || bank < 0 || cell < 0) return;
    ai6_ax_control(&rt->ax, 10, 0, 0);
    rt->char_blink_valid = 0;
    ai6_ax_first_frame(&rt->ax, (unsigned)bank, (unsigned)cell, ax_draw_callback, rt);
    ai6_ax_control(&rt->ax, 1, (unsigned)bank, (unsigned)cell);
    if (bank == 0) {
        /* Bank 1 holds the matching eye-blink animation loop for expression `cell` */
        ai6_ax_control(&rt->ax, 1, 1u, (unsigned)cell);
    }
    rt->char_dirty = 1;
    rt->frame_dirty = 1;
}

static void push_backlog(Ai6Runtime *rt, const char *speaker, const char *text, const char *voice) {
    if (!text || !text[0]) return;
    Ai6BacklogItem *it = &rt->backlog[rt->backlog_head];
    snprintf(it->speaker, sizeof(it->speaker), "%s", speaker ? speaker : "");
    snprintf(it->text, sizeof(it->text), "%s", text);
    snprintf(it->voice, sizeof(it->voice), "%s", voice ? voice : "");
    rt->backlog_head = (rt->backlog_head + 1) % AI6_MAX_BACKLOG;
    if (rt->backlog_count < AI6_MAX_BACKLOG) rt->backlog_count++;
}

static void start_transition(Ai6Runtime *rt, int mode, float dur_sec) {
    if (dur_sec <= 0.01f || rt->skip_mode) {
        if (rt->layers[1].bgra) {
            ai6_image_blit(&rt->layers[0], 0, 0, &rt->layers[1], 0, 0, rt->screen_w, rt->screen_h, 0, 255);
        }
        rt->fade_alpha = 0.0f;
        rt->frame_dirty = 1;
        return;
    }
    ai6_image_blit(&rt->trans_from, 0, 0, &rt->screen, 0, 0, rt->screen_w, rt->screen_h, 0, 255);
    if (rt->layers[1].bgra) {
        ai6_image_blit(&rt->trans_to, 0, 0, &rt->layers[1], 0, 0, rt->screen_w, rt->screen_h, 0, 255);
        ai6_image_blit(&rt->layers[0], 0, 0, &rt->layers[1], 0, 0, rt->screen_w, rt->screen_h, 0, 255);
    }
    ai6_runtime_composite_char(rt, &rt->trans_to, 0, 0);
    rt->trans_mode = mode;
    rt->trans_prog = 0.0f;
    rt->trans_dur = dur_sec / (float)(rt->speed_mult > 0 ? rt->speed_mult : 1);
    rt->mode = AI6_MODE_TRANSITION;
}

static void start_char_transition(Ai6Runtime *rt, float dur_sec) {
    if (dur_sec <= 0.01f || rt->skip_mode || !rt->layers[0].bgra) {
        rt->frame_dirty = 1;
        return;
    }
    ai6_image_blit(&rt->trans_from, 0, 0, &rt->screen, 0, 0, rt->screen_w, rt->screen_h, 0, 255);
    ai6_image_blit(&rt->trans_to, 0, 0, &rt->layers[0], 0, 0, rt->screen_w, rt->screen_h, 0, 255);
    ai6_runtime_composite_char(rt, &rt->trans_to, 0, 0);
    rt->trans_mode = 0;
    rt->trans_prog = 0.0f;
    rt->trans_dur = dur_sec / (float)(rt->speed_mult > 0 ? rt->speed_mult : 1);
    rt->mode = AI6_MODE_TRANSITION;
    rt->frame_dirty = 1;
}

static void open_archive_ci(Ai6Archive *arc, const char *dir, const char *name) {
    if (!name || !name[0]) return;
    char path[768];
    if (ai6_find_file_ci(dir, name, path, sizeof(path)) == 0) {
        if (ai6_arc_open(arc, path) == 0) {
            log_msg("[ai6] Opened %s (%u entries)", name, arc->count);
        }
    }
}

static void init_archive_loose_fallback(Ai6Archive *arc, const char *dir, const char *stem) {
    if (!arc->fp) {
        snprintf(arc->dir, sizeof(arc->dir), "%.511s", dir);
        snprintf(arc->stem, sizeof(arc->stem), "%.127s", stem);
    }
}

Ai6Runtime *ai6_runtime_create(const char *game_dir, const char *save_dir,
                               const char *font_path, Ai6Encoding enc, int headless) {
    Ai6Runtime *rt = (Ai6Runtime *)calloc(1, sizeof(Ai6Runtime));
    if (!rt) return NULL;
    snprintf(rt->game_dir, sizeof(rt->game_dir), "%.511s", game_dir ? game_dir : ".");
    if (save_dir && save_dir[0]) {
        snprintf(rt->save_dir, sizeof(rt->save_dir), "%.511s", save_dir);
    } else {
        snprintf(rt->save_dir, sizeof(rt->save_dir), "%.500s/save", rt->game_dir);
    }
    rt->headless = headless;
    rt->speed_mult = 1;
    rt->msg_box_alpha = 185;
    rt->msg_speed = 80;
    rt->title_hover = -1;
    rt->choice_hover = -1;
    rt->area_hover = -1;
    rt->gallery_view_group = -1;
    rt->cg_thumbs_page = -1;
    rt->ng_view_idx = -1;
    rt->bgm_playing_idx = -1;

    Ai6IniCfg ini;
    detect_ini_and_encoding(rt, enc, &ini);
    rt->screen_w = ini.width;
    rt->screen_h = ini.height;
    snprintf(rt->startup_script, sizeof(rt->startup_script), "%.63s", ini.startup);

    open_archive_ci(&rt->mes_arc,    rt->game_dir, ini.mes_arc);
    if (!rt->mes_arc.fp) open_archive_ci(&rt->mes_arc, rt->game_dir, "mes_cn.arc");
    if (!rt->mes_arc.fp) open_archive_ci(&rt->mes_arc, rt->game_dir, "mes_chs.arc");
    if (!rt->mes_arc.fp) open_archive_ci(&rt->mes_arc, rt->game_dir, "mes_sc.arc");
    if (!rt->mes_arc.fp) open_archive_ci(&rt->mes_arc, rt->game_dir, "mes_cht.arc");
    if (!rt->mes_arc.fp) open_archive_ci(&rt->mes_arc, rt->game_dir, "mes_zh.arc");
    if (!rt->mes_arc.fp) open_archive_ci(&rt->mes_arc, rt->game_dir, "mes.arc");
    if (!rt->mes_arc.fp) open_archive_ci(&rt->mes_arc, rt->game_dir, "script.arc");
    if (!rt->mes_arc.fp) open_archive_ci(&rt->mes_arc, rt->game_dir, "patch.arc");
    if (!rt->mes_arc.fp) open_archive_ci(&rt->mes_arc, rt->game_dir, "cn.arc");
    if (!rt->mes_arc.fp) open_archive_ci(&rt->mes_arc, rt->game_dir, "chs.arc");
    ai6_arc_set_encode_mode(&rt->mes_arc, ini.script_encode);
    init_archive_loose_fallback(&rt->mes_arc, rt->game_dir, "mes");

    open_archive_ci(&rt->data_arc,   rt->game_dir, ini.data_arc);
    if (!rt->data_arc.fp) open_archive_ci(&rt->data_arc, rt->game_dir, "data_cn.arc");
    if (!rt->data_arc.fp) open_archive_ci(&rt->data_arc, rt->game_dir, "data_chs.arc");
    if (!rt->data_arc.fp) open_archive_ci(&rt->data_arc, rt->game_dir, "data.arc");
    ai6_arc_set_encode_mode(&rt->data_arc, ini.data_encode);
    init_archive_loose_fallback(&rt->data_arc, rt->game_dir, "data");

    open_archive_ci(&rt->layer_arc,  rt->game_dir, ini.layer_arc);
    if (!rt->layer_arc.fp) open_archive_ci(&rt->layer_arc, rt->game_dir, "layer.arc");
    if (!rt->layer_arc.fp) open_archive_ci(&rt->layer_arc, rt->game_dir, "rmt.arc");
    if (!rt->layer_arc.fp) open_archive_ci(&rt->layer_arc, rt->game_dir, "cg.arc");
    if (!rt->layer_arc.fp) open_archive_ci(&rt->layer_arc, rt->game_dir, "chip.arc");
    if (!rt->layer_arc.fp) open_archive_ci(&rt->layer_arc, rt->game_dir, "graphic.arc");
    if (!rt->layer_arc.fp) open_archive_ci(&rt->layer_arc, rt->game_dir, "bg.arc");
    ai6_arc_set_encode_mode(&rt->layer_arc, ini.layer_encode);
    init_archive_loose_fallback(&rt->layer_arc, rt->game_dir, "layer");

    open_archive_ci(&rt->music_arc,  rt->game_dir, ini.music_arc);
    if (!rt->music_arc.fp) open_archive_ci(&rt->music_arc, rt->game_dir, "music.arc");
    if (!rt->music_arc.fp) open_archive_ci(&rt->music_arc, rt->game_dir, "bgm.arc");
    ai6_arc_set_encode_mode(&rt->music_arc, ini.music_encode);
    init_archive_loose_fallback(&rt->music_arc, rt->game_dir, "music");

    open_archive_ci(&rt->effect_arc, rt->game_dir, ini.effect_arc);
    if (!rt->effect_arc.fp) open_archive_ci(&rt->effect_arc, rt->game_dir, "effect.arc");
    if (!rt->effect_arc.fp) open_archive_ci(&rt->effect_arc, rt->game_dir, "se.arc");
    ai6_arc_set_encode_mode(&rt->effect_arc, ini.effect_encode);
    init_archive_loose_fallback(&rt->effect_arc, rt->game_dir, "effect");

    open_archive_ci(&rt->voice_arc,  rt->game_dir, ini.voice_arc);
    if (!rt->voice_arc.fp) open_archive_ci(&rt->voice_arc, rt->game_dir, "voice.arc");
    ai6_arc_set_encode_mode(&rt->voice_arc, ini.voice_encode);
    init_archive_loose_fallback(&rt->voice_arc, rt->game_dir, "voice");

    if (!rt->mes_arc.fp) {
        log_msg("[ai6] Note: script archive not found in %s; attempting loose-file fallback", rt->game_dir);
    }
    if (!rt->layer_arc.fp) {
        log_msg("[ai6] Note: layer archive not found in %s; attempting loose-file fallback", rt->game_dir);
    }

    rt->vm = ai6_vm_create();
    if (!rt->vm) {
        log_msg("[ai6] ERROR: Failed to allocate VM");
        ai6_runtime_destroy(rt);
        return NULL;
    }
    rt->font = ai6_font_create(font_path);
    rt->audio = ai6_audio_create(headless);
    if (rt->audio) {
        ai6_audio_set_archives(rt->audio, &rt->music_arc, &rt->effect_arc, &rt->voice_arc);
        ai6_audio_set_zip_overlay(rt->audio, rt_zip(rt));
    }
    ai6_movie_init(&rt->movie);
    ai6_ax_init(&rt->ax);
    ai6_3dmap_init(&rt->map3d);

    if (ai6_image_alloc(&rt->screen, rt->screen_w, rt->screen_h) != 0 ||
        ai6_image_alloc(&rt->trans_from, rt->screen_w, rt->screen_h) != 0 ||
        ai6_image_alloc(&rt->trans_to, rt->screen_w, rt->screen_h) != 0) {
        log_msg("[ai6] ERROR: Failed to allocate screen buffers (%dx%d)", rt->screen_w, rt->screen_h);
        ai6_runtime_destroy(rt);
        return NULL;
    }
    for (int i = 0; i < 6; i++) {
        if (ai6_image_alloc(&rt->layers[i], rt->screen_w, rt->screen_h) != 0) {
            log_msg("[ai6] ERROR: Failed to allocate layer %d (%dx%d)", i, rt->screen_w, rt->screen_h);
            ai6_runtime_destroy(rt);
            return NULL;
        }
    }

    /* Preload UI areas & title button sprites */
    load_area_file(rt, &rt->title_area[0], "title_00.area");
    load_area_file(rt, &rt->title_area[1], "title_01.area");
    load_area_file(rt, &rt->map_area, "map.area");

    {
        uint8_t *raw = NULL; size_t sz = 0;
        Ai6ZipOverlay *zip = rt_zip(rt);
        if (ai6_arc_read_name(&rt->layer_arc, zip, "title_p1.rmt", &raw, &sz) == 0) {
            ai6_rmt_decode(raw, sz, &rt->title_btn1);
            free(raw);
        }
        if (ai6_arc_read_name(&rt->layer_arc, zip, "title_p2.rmt", &raw, &sz) == 0) {
            ai6_rmt_decode(raw, sz, &rt->title_btn2);
            free(raw);
        }
    }

    /* Load existing global flags & read bitset if present */
    ai6_save_load_global(rt->save_dir, rt->vm);
    ai6_onemes_load(rt->save_dir, rt->onemes, sizeof(rt->onemes));

    /* Boot startup script (INI StartUp -> common fallbacks -> first .mes in mes_arc) */
    int start_mod = ai6_runtime_load_script(rt, rt->startup_script);
    if (start_mod < 0) {
        static const char *k_startup_fallbacks[] = { "start.mes", "main.mes", "open.mes", "title.mes" };
        for (size_t i = 0; i < sizeof(k_startup_fallbacks) / sizeof(k_startup_fallbacks[0]) && start_mod < 0; i++) {
            if (strcasecmp(rt->startup_script, k_startup_fallbacks[i]) == 0) continue;
            start_mod = ai6_runtime_load_script(rt, k_startup_fallbacks[i]);
            if (start_mod >= 0) {
                snprintf(rt->startup_script, sizeof(rt->startup_script), "%.63s", k_startup_fallbacks[i]);
            }
        }
    }
    if (start_mod < 0 && rt->mes_arc.fp) {
        for (uint32_t i = 0; i < rt->mes_arc.count; i++) {
            const char *en = rt->mes_arc.entries[i].name;
            size_t el = strlen(en);
            if (el >= 4 && strcasecmp(en + el - 4, ".mes") == 0) {
                start_mod = ai6_runtime_load_script(rt, en);
                if (start_mod >= 0) {
                    snprintf(rt->startup_script, sizeof(rt->startup_script), "%.63s", en);
                    break;
                }
            }
        }
    }
    if (start_mod < 0) {
        log_crash_diag_rt("Missing/invalid startup script (%s) in %s [mes_arc=%u data_arc=%u layer_arc=%u encode=%d vm_err=%s]",
                          rt->startup_script, rt->game_dir,
                          rt->mes_arc.count, rt->data_arc.count, rt->layer_arc.count,
                          rt->mes_arc.encode_mode, rt->vm ? rt->vm->error : "");
        ai6_runtime_destroy(rt);
        return NULL;
    }
    ai6_vm_start(rt->vm, start_mod);
    rt->mode = AI6_MODE_RUNNING;
    rt->initialized = 1;
    return rt;
}

void ai6_runtime_destroy(Ai6Runtime *rt) {
    if (!rt) return;
    if (rt->initialized && rt->vm) {
        ai6_save_merge_global(rt->save_dir, rt->vm);
        ai6_onemes_save(rt->save_dir, rt->onemes, sizeof(rt->onemes));
    }
    ai6_3dmap_unload(&rt->map3d);
    ai6_ax_free(&rt->ax);
    ai6_movie_free(&rt->movie);
    ai6_audio_destroy(rt->audio);
    ai6_font_destroy(rt->font);
    ai6_vm_destroy(rt->vm);
    for (int i = 0; i < AI6_MAX_LAYERS; i++) ai6_image_free(&rt->layers[i]);
    ai6_image_free(&rt->screen);
    ai6_image_free(&rt->trans_from);
    ai6_image_free(&rt->trans_to);
    ai6_image_free(&rt->char_base);
    ai6_image_free(&rt->char_anim);
    ai6_image_free(&rt->char_composed);
    ai6_image_free(&rt->title_btn1);
    ai6_image_free(&rt->title_btn2);
    ai6_image_free(&rt->gallery_img);
    ai6_image_free(&rt->cg_parts);
    ai6_image_free(&rt->cg_thumbs);
    ai6_area_free(&rt->cg_area);
    free(rt->trans_mask);
    for (int i = 0; i < 4; i++) ai6_area_free(&rt->areas[i]);
    ai6_area_free(&rt->title_area[0]);
    ai6_area_free(&rt->title_area[1]);
    ai6_area_free(&rt->map_area);
    ai6_zip_close(&rt->zip_overlay);
    ai6_arc_close(&rt->mes_arc);
    ai6_arc_close(&rt->data_arc);
    ai6_arc_close(&rt->layer_arc);
    ai6_arc_close(&rt->music_arc);
    ai6_arc_close(&rt->effect_arc);
    ai6_arc_close(&rt->voice_arc);
    free(rt);
}

int ai6_runtime_save_slot(Ai6Runtime *rt, int slot) {
    if (!rt || !rt->vm || slot < 0 || slot > 100) return -1;
    const char *sname = (rt->vm->module >= 0) ? rt->vm->modules[rt->vm->module].name : "main.mes";
    int rc = ai6_save_write_flag(rt->save_dir, slot, rt->vm, sname, rt->last_ckpt_id);
    if (rc == 0 && slot > 0) {
        ai6_save_write_thumb(rt->save_dir, slot, rt->screen.bgra ? &rt->screen : &rt->layers[0]);
        if (slot <= 100) rt->sl_slot_exists[slot] = 1;
    }
    ai6_save_merge_global(rt->save_dir, rt->vm);
    return rc;
}

int ai6_runtime_load_slot(Ai6Runtime *rt, int slot) {
    if (!rt || !rt->vm || slot < 1 || slot > 100) return -1;
    char sname[260] = "";
    if (ai6_save_read_flag(rt->save_dir, slot, rt->vm, sname, sizeof(sname), 0) != 0) return -1;
    if (!sname[0]) return -1;

    int mod = ai6_runtime_load_script(rt, sname);
    if (mod < 0) return -1;
    uint32_t ckpt = (uint32_t)rt->vm->globals[0][48].number;
    ai6_vm_start(rt->vm, mod);
    size_t ip = 0;
    if (ai6_vm_checkpoint_offset(rt->vm, mod, ckpt, &ip) == 0) {
        rt->vm->ip = ip;
    }
    /* Reset stale character overlay before restoring saved scene */
    char_clear_all(rt);
    /* Restore background/BGM stored in g1[0] / g1[52] if present */
    if (rt->vm->globals[1][0].str && rt->vm->globals[1][0].str[0]) {
        const char *g0s = rt->vm->globals[1][0].str;
        const char *g1s = (rt->vm->globals[1][1].str && rt->vm->globals[1][1].str[0])
                          ? rt->vm->globals[1][1].str : NULL;
        size_t g0len = strlen(g0s);
        if (g1s && strstr(g1s, ".ax") && g0len > 6 &&
            strcasecmp(g0s + g0len - 6, "an.rmt") == 0) {
            /* Saved while standing character portrait was active */
            char base_name[160];
            size_t stem = g0len - 6;
            if (stem > sizeof(base_name) - 5) stem = sizeof(base_name) - 5;
            memcpy(base_name, g0s, stem);
            memcpy(base_name + stem, ".rmt", 5);
            Ai6Image dec;
            if (load_rmt_decoded(rt, base_name, &dec) == 0) {
                rt->char_base = dec;
                if (load_rmt_decoded(rt, g0s, &dec) == 0) rt->char_anim = dec;
                uint8_t *raw = NULL; size_t sz = 0;
                if (ai6_arc_read_name(&rt->data_arc, rt_zip(rt), g1s, &raw, &sz) == 0) {
                    ai6_ax_load(&rt->ax, g1s, raw, sz);
                    free(raw);
                    char_select_expr(rt, 0, rt->vm->globals[1][2].number);
                }
                rt->char_visible = 1;
                rt->char_dirty = 1;
            }
        } else {
            ai6_runtime_load_rmt_to_layer(rt, 2, g0s);
            ai6_image_blit(&rt->layers[1], 0, 0, &rt->layers[2], 0, 0, rt->screen_w, rt->screen_h, 0, 255);
            ai6_image_blit(&rt->layers[0], 0, 0, &rt->layers[1], 0, 0, rt->screen_w, rt->screen_h, 0, 255);
        }
    }
    if (rt->vm->globals[1][52].str && rt->vm->globals[1][52].str[0]) {
        ai6_audio_bgm_play(rt->audio, rt->vm->globals[1][52].str, 1);
    }
    ai6_movie_stop(&rt->movie);
    rt->cur_text[0] = 0;
    rt->cur_text_len = 0;
    rt->msg_visible = 0;
    rt->mode = AI6_MODE_RUNNING;
    rt->frame_dirty = 1;
    return 0;
}

/* ---- Syscall Helpers ---- */

static int pop_i(Ai6Vm *v) {
    int32_t x = 0;
    if (ai6_vm_pop_int(v, &x) != 0) return 0;
    return x;
}

static void pop_s(Ai6Vm *v, char *dst, size_t cap) {
    dst[0] = 0;
    Ai6Value val;
    if (ai6_vm_pop(v, &val) != 0) return;
    if (val.str) snprintf(dst, cap, "%s", val.str);
    else snprintf(dst, cap, "%d", val.number);
    ai6_val_free(&val);
}

static void collect_choices_from_list(Ai6Runtime *rt, int32_t list_id) {
    rt->choice_count = 0;
    rt->choice_hover = 0;
    Ai6ListGroup *lg = ai6_vm_list_find(rt->vm, list_id);
    if (!lg) return;
    for (unsigned i = 0; i < lg->count && rt->choice_count < AI6_MAX_CHOICES; i++) {
        Ai6ListItem *it = &lg->items[i];
        Ai6ChoiceItem *ci = &rt->choices[rt->choice_count++];
        memset(ci, 0, sizeof(*ci));
        ci->value = it->value;
        ci->module = it->module;
        ci->ip = it->ip;
        /* Scan the choice body for the first PUSH_STR / TEXT string */
        if (it->module >= 0 && (unsigned)it->module < rt->vm->module_count) {
            const Ai6Module *m = &rt->vm->modules[it->module];
            size_t p = it->ip;
            for (int guard = 0; guard < 32 && p < m->code_size; guard++) {
                uint8_t op = m->code[p++];
                if (op == 0x0a || op == 0x0b || op == 0x33) {
                    const uint8_t *nul = (const uint8_t *)memchr(m->code + p, 0, m->code_size - p);
                    if (!nul) break;
                    const char *s = (const char *)(m->code + p);
                    if (s[0] && ci->label[0] == 0) {
                        snprintf(ci->label, sizeof(ci->label), "%s", s);
                        break;
                    }
                    p = (size_t)(nul - m->code) + 1u;
                } else if (op == 0x14 || op == 0x15 || op == 0x16 || op == 0x19 || op == 0x1a || op == 0x32) {
                    if (m->code_size - p < 4u) break;
                    p += 4u;
                } else if (op == 0x1b) {
                    if (m->code_size - p < 1u) break;
                    p += 1u;
                } else if (op == 0x00 || op == 0x01) {
                    break;
                }
            }
        }
        if (!ci->label[0]) snprintf(ci->label, sizeof(ci->label), "Option %d", rt->choice_count);
    }
}

static void handle_3dmap_cmd(Ai6Runtime *rt) {
    Ai6Vm *v = rt->vm;
    int cmd = pop_i(v);
    switch (cmd) {
    case 0: { /* Load .3dm */
        char fn[128]; pop_s(v, fn, sizeof(fn));
        log_msg("[3d] Load3DM: %s", fn);
        ai6_3dmap_load(&rt->map3d, &rt->data_arc, &rt->layer_arc,
                       rt->has_zip_overlay ? &rt->zip_overlay : NULL, fn);
        break;
    }
    case 1: { /* Run interactive 3D exploration -> pushes event_id */
        rt->msg_visible = 0;
        rt->char_visible = 0;
        rt->mode = AI6_MODE_3DMAP;
        rt->frame_dirty = 1;
        break;
    }
    case 2: { /* Render current 3D view into layer 0/1 */
        if (rt->map3d.loaded) {
            ai6_3dmap_render(&rt->map3d, &rt->layers[1], rt->font, rt->encoding);
            ai6_image_blit(&rt->layers[0], 0, 0, &rt->layers[1], 0, 0, rt->screen_w, rt->screen_h, 0, 255);
            rt->frame_dirty = 1;
        }
        break;
    }
    case 3: { /* SetPos(tx, tz, dir) — popped in reverse: tx, tz, dir */
        int tx = pop_i(v);
        int tz = pop_i(v);
        int dir = pop_i(v);
        ai6_3dmap_set_pos(&rt->map3d, tx, tz, dir);
        if (rt->map3d.loaded) {
            ai6_3dmap_render(&rt->map3d, &rt->layers[1], rt->font, rt->encoding);
            rt->frame_dirty = 1;
        }
        break;
    }
    case 4: /* Step forward in cutscene */
        ai6_3dmap_action(&rt->map3d, 0);
        rt->map3d.cam_x = rt->map3d.target_x; rt->map3d.cam_z = rt->map3d.target_z; rt->map3d.moving = 0;
        if (rt->map3d.loaded) ai6_3dmap_render(&rt->map3d, &rt->layers[1], rt->font, rt->encoding);
        break;
    case 5: /* Step backward in cutscene */
        ai6_3dmap_action(&rt->map3d, 1);
        rt->map3d.cam_x = rt->map3d.target_x; rt->map3d.cam_z = rt->map3d.target_z; rt->map3d.moving = 0;
        if (rt->map3d.loaded) ai6_3dmap_render(&rt->map3d, &rt->layers[1], rt->font, rt->encoding);
        break;
    case 6: /* Turn left in cutscene */
        ai6_3dmap_action(&rt->map3d, 2);
        rt->map3d.cam_yaw = rt->map3d.target_yaw; rt->map3d.moving = 0;
        if (rt->map3d.loaded) ai6_3dmap_render(&rt->map3d, &rt->layers[1], rt->font, rt->encoding);
        break;
    case 7: /* Turn right in cutscene */
        ai6_3dmap_action(&rt->map3d, 3);
        rt->map3d.cam_yaw = rt->map3d.target_yaw; rt->map3d.moving = 0;
        if (rt->map3d.loaded) ai6_3dmap_render(&rt->map3d, &rt->layers[1], rt->font, rt->encoding);
        break;
    case 8: { int arg = pop_i(v); (void)arg; break; }
    case 9: { int lm = pop_i(v); rt->map3d.light_mode = lm; break; }
    case 10: { (void)pop_i(v); (void)pop_i(v); (void)pop_i(v); break; }
    case 11: { /* Set tile walkable / door state: [val, z, x] */
        int x = pop_i(v), z = pop_i(v), val = pop_i(v);
        ai6_3dmap_set_tile_walkable(&rt->map3d, x, z, val);
        break;
    }
    case 12: { (void)pop_i(v); (void)pop_i(v); ai6_vm_push_int(v, 0); break; }
    case 13: { ai6_vm_push_int(v, rt->map3d.dir); break; }
    case 14: { (void)pop_i(v); break; }
    case 15: break;
    case 16: { int vis = pop_i(v); rt->map3d.show_minimap = vis; break; }
    case 17: { ai6_3dmap_unload(&rt->map3d); break; }
    case 18: break;
    case 19: { (void)pop_i(v); break; }
    case 20: { (void)pop_i(v); break; }
    case 21: { int p = pop_i(v); rt->map3d.cam_pitch = (float)p; break; }
    case 22: {
        if (strcasecmp(rt->map3d.map_name, "floor01.3dm") == 0) {
            if (v->bytes[0x320] == 1) ai6_3dmap_set_tile_walkable(&rt->map3d, 12, 25, 0);
            if (v->bytes[0x321] == 1) ai6_3dmap_set_tile_walkable(&rt->map3d, 2, 19, 0);
            if (v->bytes[0x322] == 1) ai6_3dmap_set_tile_walkable(&rt->map3d, 1, 17, 0);
        }
        break;
    }
    default: break;
    }
}

static void handle_exec_syscall(Ai6Runtime *rt, int sub) {
    Ai6Vm *v = rt->vm;
    switch (sub) {
    case 0: case 1: { /* Choice menu from list_id -> push selected value */
        int list_id = pop_i(v);
        collect_choices_from_list(rt, list_id);
        if (rt->choice_count > 0) {
            rt->mode = AI6_MODE_CHOICE;
        } else {
            ai6_vm_push_int(v, 0);
        }
        break;
    }
    case 2: { /* Screen shake / scroll offset (AI6WIN.exe 0x444860: a==0 pops 2, a==1 pops 3, else pops 1) */
        int a = pop_i(v);
        if (a == 0) {
            int b = pop_i(v);
            rt->shake_x = b;
            rt->shake_y = 0;
            rt->shake_frames = b ? 8 : 0;
        } else if (a == 1) {
            int b = pop_i(v);
            int c = pop_i(v);
            rt->shake_x = c;
            rt->shake_y = b;
            rt->shake_frames = (b || c) ? 12 : 0;
        }
        break;
    }
    case 3: /* Exit confirmation */
        if (!is_overlay_mode(rt->mode)) rt->prev_mode = rt->mode;
        rt->mode = AI6_MODE_CONFIRM_EXIT;
        break;
    case 4:
        rt->mode = AI6_MODE_QUIT;
        break;
    case 10: { /* CMesWnd command (subcmd on stack!) */
        int mcmd = pop_i(v);
        switch (mcmd) {
        case 0: /* Clear text buffer */
            rt->cur_text[0] = 0;
            rt->cur_text_len = 0;
            rt->text_reveal_chars = 0.0f;
            break;
        case 1: /* Hide / close message box */
            rt->msg_visible = 0;
            break;
        case 2: /* Show message box */
            rt->msg_visible = 1;
            break;
        case 3: case 4: case 5: case 6: { /* Box param / wait / alpha / color */
            int arg = pop_i(v);
            (void)arg;
            break;
        }
        default: break;
        }
        rt->frame_dirty = 1;
        break;
    }
    case 11: { /* CNormalSelect -> collect list 0 or active list, push chosen value */
        int lid = (v->current_list >= 0) ? v->lists[v->current_list].id : 0;
        collect_choices_from_list(rt, lid);
        if (rt->choice_count > 0) rt->mode = AI6_MODE_CHOICE;
        else ai6_vm_push_int(v, 0);
        break;
    }
    case 12: { /* Message box show/hide/clear */
        int op = pop_i(v);
        if (op == 0) rt->msg_visible = 1;
        else if (op == 1) rt->msg_visible = 0;
        else { rt->cur_text[0] = 0; rt->cur_text_len = 0; }
        rt->frame_dirty = 1;
        break;
    }
    case 13: { /* CScriptAnime (standing character portrait + .ax expression/blink overlay) */
        int acmd = pop_i(v);
        if (acmd == 8) { /* Load base character standing portrait .rmt (1 arg: filename in layer.arc) */
            char fn[128]; pop_s(v, fn, sizeof(fn));
            Ai6Image dec;
            if (load_rmt_decoded(rt, fn, &dec) == 0) {
                ai6_image_free(&rt->char_base);
                rt->char_base = dec;
                rt->char_expr_valid = 0;
                rt->char_blink_valid = 0;
                rt->char_dirty = 1;
                rt->frame_dirty = 1;
            } else {
                /* Fallback for non-portrait .ax callers passing an .ax file to acmd 8 */
                uint8_t *raw = NULL; size_t sz = 0;
                if (ai6_arc_read_name(&rt->data_arc, rt_zip(rt), fn, &raw, &sz) == 0) {
                    ai6_ax_load(&rt->ax, fn, raw, sz);
                    free(raw);
                }
            }
        } else if (acmd == 0) { /* Reset animation/expression sheet (keep char_base loaded by acmd 8) */
            ai6_ax_free(&rt->ax);
            ai6_image_free(&rt->char_anim);
            rt->char_expr_valid = 0;
            rt->char_blink_valid = 0;
            rt->char_dirty = 1;
        } else if (acmd == 5) { /* Setup .ax + anim .rmt + initial (bank, cell): top->bot: ax, anim_rmt, bank, cell */
            char ax_fn[128], anim_rmt[128];
            pop_s(v, ax_fn, sizeof(ax_fn));
            pop_s(v, anim_rmt, sizeof(anim_rmt));
            int bank = pop_i(v);
            int cell = pop_i(v);
            if (anim_rmt[0]) {
                Ai6Image dec;
                if (load_rmt_decoded(rt, anim_rmt, &dec) == 0) {
                    ai6_image_free(&rt->char_anim);
                    rt->char_anim = dec;
                }
            }
            if (ax_fn[0]) {
                uint8_t *raw = NULL; size_t sz = 0;
                if (ai6_arc_read_name(&rt->data_arc, rt_zip(rt), ax_fn, &raw, &sz) == 0) {
                    ai6_ax_load(&rt->ax, ax_fn, raw, sz);
                    free(raw);
                }
            }
            char_select_expr(rt, bank, cell);
        } else if (acmd == 6 || acmd == 7) { /* Expression change: top->bot: bank, cell */
            int bank = pop_i(v);
            int cell = pop_i(v);
            char_select_expr(rt, bank, cell);
        } else if (acmd == 1) { /* Show character immediately (e.g., while faded out / save restore) */
            rt->char_visible = 1;
            rt->char_dirty = 1;
            rt->frame_dirty = 1;
        } else if (acmd == 2) { /* Hide character immediately */
            rt->char_visible = 0;
            ai6_ax_control(&rt->ax, 10, 0, 0);
            rt->frame_dirty = 1;
        } else if (acmd == 3) { /* Show character with smooth crossfade */
            rt->char_visible = 1;
            rt->char_dirty = 1;
            start_char_transition(rt, 0.22f);
        } else if (acmd == 4) { /* Hide character with smooth crossfade */
            rt->char_visible = 0;
            ai6_ax_control(&rt->ax, 10, 0, 0);
            start_char_transition(rt, 0.22f);
        }
        break;
    }
    case 14: { /* CAreaSelect: wait for user click inside loaded areas[0] -> sets g0[0] */
        rt->area_slot = 0;
        rt->area_hover = -1;
        rt->mode = AI6_MODE_AREA_SELECT;
        break;
    }
    case 15:
        handle_3dmap_cmd(rt);
        break;
    case 16: /* CLoadDialog from Title */
        rt->sl_is_save = 0;
        rt->sl_from_title = 1;
        rt->sl_cache_valid = 0;
        rt->prev_mode = AI6_MODE_RUNNING;
        rt->mode = AI6_MODE_SAVE_LOAD;
        break;
    case 17: /* Hide character + transition to new background (g1[54]==2) */
    case 20: { /* Show staged character + transition to new background (g1[54]==1) */
        int speed = pop_i(v);
        float dur = (speed > 0) ? (float)speed / 60.0f : 0.2f;
        if (dur > 1.5f) dur = 1.5f;
        if (sub == 17) {
            rt->char_visible = 0;
            ai6_ax_control(&rt->ax, 10, 0, 0);
        } else if (sub == 20 && rt->char_base.bgra) {
            rt->char_visible = 1;
            rt->char_dirty = 1;
        }
        rt->fade_visible = 0;
        rt->fade_alpha = 0.0f;
        start_transition(rt, 0, dur);
        break;
    }
    case 21: { /* AI6WIN.exe 0x4456e0: pop subcmd; if subcmd==0 pop 1 more */
        int subcmd = pop_i(v);
        if (subcmd == 0) (void)pop_i(v);
        rt->frame_dirty = 1;
        break;
    }
    case 22: { /* AI6WIN.exe 0x445d70: pop 2 */
        (void)pop_i(v);
        (void)pop_i(v);
        rt->frame_dirty = 1;
        break;
    }
    case 23: { /* AI6WIN.exe 0x4461a0: special effect, pop 3 */
        (void)pop_i(v);
        (void)pop_i(v);
        (void)pop_i(v);
        rt->frame_dirty = 1;
        break;
    }
    case 24: { /* AI6WIN.exe 0x446da0: pop 1, push 2 */
        Ai6Value arg;
        if (ai6_vm_pop(v, &arg) == 0) ai6_val_free(&arg);
        ai6_vm_push_int(v, 0);
        ai6_vm_push_int(v, 0);
        break;
    }
    case 25: { /* Floor move transition (move.rmt) */
        int arg = pop_i(v);
        (void)arg;
        start_transition(rt, 0, 0.25f);
        break;
    }
    case 26: { /* CDresser (AI6WIN.exe 0x446390: pops 1, pushes 0) */
        int ch = pop_i(v);
        rt->dresser_char = ch;
        rt->dresser_outfit = 0;
        rt->dresser_push_ret = 0;
        rt->mode = AI6_MODE_DRESSER;
        break;
    }
    case 27: /* CDrChar (AI6WIN.exe 0x4464a0: pops 0, pushes 1) */
        rt->dresser_char = 0;
        rt->dresser_push_ret = 1;
        rt->mode = AI6_MODE_DRESSER;
        break;
    case 28: /* CMovieView */
        rt->gallery_page = 0;
        rt->mode = AI6_MODE_MOVIE_VIEW;
        break;
    case 29: /* Credits (staff2.rmt + ev*_end.rmt) */
        rt->credits_scroll = 0.0f;
        rt->credits_img_idx = 0;
        rt->mode = AI6_MODE_CREDITS;
        break;
    case 30: /* CCGMode */
        rt->gallery_page = 0;
        rt->gallery_view_group = -1;
        rt->gallery_view_var = 0;
        rt->gallery_scroll_y = 0.0f;
        rt->cg_thumbs_page = -1;
        ai6_image_free(&rt->gallery_img);
        ai6_image_free(&rt->cg_parts);
        ai6_image_free(&rt->cg_thumbs);
        if (rt->cg_area.count == 0) {
            load_area_file(rt, &rt->cg_area, "cgmode.area");
        }
        {
            uint8_t *raw = NULL; size_t sz = 0;
            if (ai6_arc_read_name(&rt->layer_arc, rt_zip(rt), "cgmode_p.rmt", &raw, &sz) == 0) {
                ai6_rmt_decode(raw, sz, &rt->cg_parts);
                free(raw);
            }
            if (rt->cg_parts.bgra) {
                ai6_runtime_load_rmt_to_layer(rt, 0, "omake.rmt");
            }
        }
        rt->mode = AI6_MODE_CG_GALLERY;
        break;
    case 31: /* CBGMMode */
        rt->mode = AI6_MODE_BGM_MODE;
        break;
    case 32: { /* CTitle(page_mode, extra_flag) -> pushes selected button id */
        int arg0 = pop_i(v);
        int arg1 = pop_i(v);
        rt->title_arg0 = arg0;
        rt->title_has_extra = (arg1 != 0) ? 1 : 0;
        /* In main.mes: arg0==0 is main title, arg0==2 is bangai/extra menu */
        rt->title_page = (arg0 == 1) ? 1 : 0;
        rt->title_hover = -1;
        rt->msg_visible = 0;
        rt->mode = AI6_MODE_TITLE;
        rt->frame_dirty = 1;
        break;
    }
    case 33: { /* CScMode(arg) -> pushes ret */
        int arg = pop_i(v);
        (void)arg;
        rt->gallery_page = 0;
        rt->mode = AI6_MODE_SCENE_MODE;
        break;
    }
    case 35: { /* Dialog07 (load/confirm) -> pushes 2 ints */
        ai6_vm_push_int(v, 0);
        ai6_vm_push_int(v, 0);
        break;
    }
    case 36: /* CNGMode */
        rt->gallery_page = 0;
        rt->ng_view_idx = -1;
        rt->ng_view_layer = 0;
        rt->mode = AI6_MODE_NG_GALLERY;
        break;
    default:
        break;
    }
}

static void dispatch_syscall(Ai6Runtime *rt) {
    Ai6Vm *v = rt->vm;
    int sc = v->syscall_id;
    int sub = pop_i(v);

    switch (sc) {
    case 1: { /* List group clear */
        if (sub == 0) {
            int gid = pop_i(v);
            ai6_vm_list_clear(v, gid);
        }
        break;
    }
    case 10: { /* CFuncFont */
        int h = pop_i(v), w = pop_i(v);
        (void)w;
        if (rt->font && h >= 12 && h <= 64) ai6_font_set_size(rt->font, h);
        break;
    }
    case 11: { /* CFuncValue: int -> string */
        int val = pop_i(v);
        char buf[32];
        snprintf(buf, sizeof(buf), "%d", val);
        ai6_vm_push_str(v, buf);
        break;
    }
    case 12: { /* CFuncMouse (AI6WIN.exe 0x44bcc0) */
        if (sub == 3) {
            (void)pop_i(v);
            (void)pop_i(v);
        } else if (sub == 4) {
            ai6_vm_push_int(v, rt->mouse_down ? 1 : 0);
        } else if (sub == 5 || sub == 6) {
            (void)pop_i(v);
        }
        break;
    }
    case 13: { /* CFuncAnime (AI6WIN.exe 0x4428d0) */
        if (sub == 0) {
            char fn[128];
            pop_s(v, fn, sizeof(fn));
            uint8_t *raw = NULL;
            size_t sz = 0;
            if (fn[0] && ai6_arc_read_name(&rt->data_arc, rt_zip(rt), fn, &raw, &sz) == 0) {
                ai6_ax_load(&rt->ax, fn, raw, sz);
                free(raw);
            }
        } else if ((sub >= 1 && sub <= 5) || sub == 8 || sub == 9) {
            int bank = pop_i(v);
            int cell = pop_i(v);
            if (rt->ax.data && bank >= 0 && cell >= 0) {
                ai6_ax_control(&rt->ax, sub, (unsigned)bank, (unsigned)cell);
            }
        } else if (sub == 6 || sub == 7 || sub == 10 || sub == 11) {
            if (rt->ax.data) ai6_ax_control(&rt->ax, sub, 0, 0);
        }
        break;
    }
    case 14: { /* CFuncFlag */
        switch (sub) {
        case 0: {
            int bc = pop_i(v), wc = pop_i(v), gbc = pop_i(v), gc = pop_i(v);
            if (bc > 0 && bc <= AI6_VM_BYTES_CAP) v->byte_count = (unsigned)bc;
            if (wc > 0 && wc <= AI6_VM_WORDS_CAP) v->word_count = (unsigned)wc;
            if (gbc > 0 && gbc <= AI6_VM_GBYTES_CAP) v->gbyte_count = (unsigned)gbc;
            if (gc > 0 && gc <= AI6_VM_GLOBALS_CAP) v->global_count[1] = (unsigned)gc;
            break;
        }
        case 1: { int slot = pop_i(v); ai6_runtime_load_slot(rt, slot); break; }
        case 2: { int slot = pop_i(v); ai6_runtime_save_slot(rt, slot); break; }
        case 3: /* restore bytes[start..start+cnt] from FLAG%03d */
        case 4: /* restore words[start..start+cnt] from FLAG%03d */
        case 6: { /* restore globals[1][start..start+cnt] from FLAG%03d */
            int slot = pop_i(v), start = pop_i(v), cnt = pop_i(v);
            ai6_save_read_range(rt->save_dir, slot, v, sub, start, cnt);
            break;
        }
        case 5: { /* clear g0 range */
            int val = pop_i(v), start = pop_i(v), cnt = pop_i(v);
            for (int i = 0; i < cnt && start + i < AI6_VM_GLOBALS_CAP; i++) {
                if (start + i >= 0) {
                    ai6_val_free(&v->globals[0][start + i]);
                    v->globals[0][start + i] = ai6_val_int(val);
                }
            }
            break;
        }
        case 7: case 8: { /* fill gbytes */
            int val = pop_i(v), start = pop_i(v), cnt = pop_i(v);
            for (int i = 0; i < cnt && start + i < AI6_VM_GBYTES_CAP; i++) {
                if (start + i >= 0) v->gbytes[start + i] = (uint8_t)val;
            }
            break;
        }
        case 9: case 10: { /* AI6WIN.exe 0x4483a0: fill/copy gwords/gdwords (3 args) */
            int val = pop_i(v), start = pop_i(v), cnt = pop_i(v);
            for (int i = 0; i < cnt && start + i < AI6_VM_WORDS_CAP; i++) {
                if (start + i >= 0) {
                    if (sub == 9) v->gwords[start + i] = (uint16_t)val;
                    else v->gdwords[start + i] = (uint32_t)val;
                }
            }
            break;
        }
        case 11: { (void)pop_i(v); ai6_save_merge_global(rt->save_dir, v); break; }
        case 12: { (void)pop_i(v); ai6_save_write_global(rt->save_dir, v); break; }
        case 13: { /* clear game variables (preserving g0) */
            memset(v->bytes, 0, sizeof(v->bytes));
            memset(v->words, 0, sizeof(v->words));
            for (int i = 0; i < AI6_VM_GLOBALS_CAP; i++) {
                ai6_val_free(&v->globals[1][i]);
                v->globals[1][i] = ai6_val_int(0);
            }
            break;
        }
        default: break;
        }
        break;
    }
    case 15: { /* CFuncMusic (BGM) */
        if (sub == 0 || sub == 6) { (void)pop_i(v); }
        else if (sub == 1 || sub == 5) {
            char fn[128]; pop_s(v, fn, sizeof(fn));
            int ch = pop_i(v); (void)ch;
            snprintf(rt->last_bgm, sizeof(rt->last_bgm), "%.63s", fn);
            ai6_audio_bgm_play(rt->audio, fn, sub == 1 ? 1 : 0);
        } else if (sub == 2) { (void)pop_i(v); ai6_audio_bgm_stop(rt->audio); }
        else if (sub == 3 || sub == 4) { int fr = pop_i(v); (void)pop_i(v); ai6_audio_bgm_fade(rt->audio, fr); }
        else if (sub == 7) { (void)pop_i(v); ai6_vm_push_int(v, ai6_audio_bgm_playing(rt->audio)); }
        break;
    }
    case 16: { /* CFuncEffectEx (SE) */
        if (sub == 0 || sub == 6) { (void)pop_i(v); }
        else if (sub == 1 || sub == 5) {
            char fn[128]; pop_s(v, fn, sizeof(fn));
            int ch = pop_i(v);
            ai6_audio_se_play(rt->audio, ch, fn, sub == 5 ? 1 : 0);
        } else if (sub == 2) { int ch = pop_i(v); ai6_audio_se_stop(rt->audio, ch); }
        else if (sub == 3 || sub == 4) { int fr = pop_i(v), ch = pop_i(v); ai6_audio_se_fade(rt->audio, ch, fr); }
        else if (sub == 7) { int ch = pop_i(v); ai6_vm_push_int(v, ai6_audio_se_playing(rt->audio, ch)); }
        break;
    }
    case 17: { /* CFuncVoice */
        if (sub == 0 || sub == 6) { (void)pop_i(v); }
        else if (sub == 1 || sub == 5) {
            char fn[128]; pop_s(v, fn, sizeof(fn));
            (void)pop_i(v);
            snprintf(rt->cur_voice, sizeof(rt->cur_voice), "%.63s", fn);
            ai6_audio_voice_play(rt->audio, fn);
        } else if (sub == 2) { (void)pop_i(v); ai6_audio_voice_stop(rt->audio); }
        else if (sub == 3 || sub == 4) { (void)pop_i(v); (void)pop_i(v); ai6_audio_voice_stop(rt->audio); }
        else if (sub == 7) { (void)pop_i(v); ai6_vm_push_int(v, ai6_audio_voice_playing(rt->audio)); }
        break;
    }
    case 18: { /* CFuncFile (.area) */
        if (sub == 0) { (void)pop_i(v); }
        else if (sub == 1) {
            char fn[128]; pop_s(v, fn, sizeof(fn));
            int slot = pop_i(v);
            if (slot >= 0 && slot < 4) load_area_file(rt, &rt->areas[slot], fn);
        }
        break;
    }
    case 19: { /* CFuncLayer */
        switch (sub) {
        case 0: { (void)pop_i(v); break; }
        case 1: { /* Load RMT: push layer, push name -> pop name, pop layer */
            char fn[128]; pop_s(v, fn, sizeof(fn));
            int lid = pop_i(v);
            ai6_runtime_load_rmt_to_layer(rt, lid, fn);
            break;
        }
        case 2: { /* Alloc layer: push layer, h, w -> pop w, h, layer */
            int w = pop_i(v), h = pop_i(v), lid = pop_i(v);
            if (lid >= 0 && lid < AI6_MAX_LAYERS) ai6_image_alloc(&rt->layers[lid], w, h);
            break;
        }
        case 3: case 4: case 8: { /* Blit: push dst, src, dy, dx, key_or_alpha, sh, sw, sy, sx */
            int sx = pop_i(v), sy = pop_i(v), sw = pop_i(v), sh = pop_i(v);
            int key = pop_i(v), dx = pop_i(v), dy = pop_i(v), src = pop_i(v), dst = pop_i(v);
            if (src >= 0 && src < AI6_MAX_LAYERS && dst >= 0 && dst < AI6_MAX_LAYERS) {
                int use_a = (sub == 4 || sub == 8 || key >= 0);
                uint8_t op = (sub == 8 && key > 0 && key <= 255) ? (uint8_t)key : 255;
                ai6_image_blit(&rt->layers[dst], dx, dy, &rt->layers[src], sx, sy, sw, sh, use_a, op);
                rt->frame_dirty = 1;
            }
            break;
        }
        case 5: { /* Blit within/from layer -> layer 1 (8 args) */
            int sx = pop_i(v), sy = pop_i(v), sw = pop_i(v), sh = pop_i(v);
            int key = pop_i(v), dx = pop_i(v), dy = pop_i(v), src = pop_i(v);
            if (src >= 0 && src < AI6_MAX_LAYERS && rt->layers[src].bgra) {
                uint8_t op = (key > 0 && key <= 255) ? (uint8_t)key : 255;
                ai6_image_blit(&rt->layers[1], dx, dy, &rt->layers[src], sx, sy, sw, sh, 1, op);
                rt->frame_dirty = 1;
            }
            break;
        }
        case 6: { /* Fill rect (7 args): push layer, color, mode, h, w, y, x */
            int x = pop_i(v), y = pop_i(v), w = pop_i(v), h = pop_i(v);
            int mode = pop_i(v), color = pop_i(v), lid = pop_i(v);
            (void)mode;
            if (lid >= 0 && lid < AI6_MAX_LAYERS && rt->layers[lid].bgra) {
                uint8_t b = (uint8_t)(color & 0xFF);
                uint8_t g = (uint8_t)((color >> 8) & 0xFF);
                uint8_t r = (uint8_t)((color >> 16) & 0xFF);
                ai6_ui_draw_rect(&rt->layers[lid], x, y, w, h, r, g, b, 255);
                rt->frame_dirty = 1;
            }
            break;
        }
        case 7: { (void)pop_i(v); (void)pop_i(v); (void)pop_i(v); (void)pop_i(v); (void)pop_i(v); break; }
        case 9: { (void)pop_i(v); (void)pop_i(v); (void)pop_i(v); (void)pop_i(v); (void)pop_i(v); (void)pop_i(v); break; }
        default: break;
        }
        break;
    }
    case 20: { /* CFuncSprite (AI6WIN.exe 0x4508c0: sub 0/1 pop 1) */
        if (sub == 0 || sub == 1) {
            Ai6Value arg;
            if (ai6_vm_pop(v, &arg) == 0) ai6_val_free(&arg);
        }
        break;
    }
    case 21: { /* CFuncScreen (Fade Overlay) */
        switch (sub) {
        case 0: { /* Fade OUT overlay: push dur, color -> pop color, dur */
            int col = pop_i(v), steps = pop_i(v);
            if (col != -1) {
                rt->fade_b = (uint8_t)(col & 0xFF);
                rt->fade_g = (uint8_t)((col >> 8) & 0xFF);
                rt->fade_r = (uint8_t)((col >> 16) & 0xFF);
            }
            rt->fade_visible = 1;
            rt->fade_alpha = 1.0f;
            if (steps > 0 && !rt->skip_mode) {
                ai6_image_blit(&rt->trans_from, 0, 0, &rt->screen, 0, 0, rt->screen_w, rt->screen_h, 0, 255);
                ai6_image_fill(&rt->trans_to, rt->fade_r, rt->fade_g, rt->fade_b, 255);
                rt->trans_mode = 0;
                rt->trans_prog = 0.0f;
                float dur = (float)steps / 60.0f;
                if (dur > 1.5f) dur = 1.5f;
                rt->trans_dur = dur / (float)(rt->speed_mult > 0 ? rt->speed_mult : 1);
                rt->mode = AI6_MODE_TRANSITION;
            }
            rt->frame_dirty = 1;
            break;
        }
        case 1: { /* Fade IN overlay (reveal layers[1]): pop steps */
            int steps = pop_i(v);
            rt->fade_visible = 0;
            rt->fade_alpha = 0.0f;
            float dur = (steps > 0) ? (float)steps / 60.0f : 0.2f;
            if (dur > 1.5f) dur = 1.5f;
            start_transition(rt, 0, dur);
            break;
        }
        case 2: { /* Fade rect out (7 args): push speed, dir, color, h, w, y, x */
            int x = pop_i(v), y = pop_i(v), w = pop_i(v), h = pop_i(v);
            int color = pop_i(v), dir = pop_i(v), speed = pop_i(v);
            (void)x; (void)y; (void)w; (void)h; (void)dir;
            float dur = (speed > 0) ? (float)speed / 60.0f : 0.25f;
            if (dur > 1.5f) dur = 1.5f;
            uint8_t c = (color == 0xFFFFFF) ? 255 : 0;
            rt->fade_r = rt->fade_g = rt->fade_b = c;
            rt->fade_visible = 1;
            rt->fade_alpha = 1.0f;
            ai6_image_blit(&rt->trans_from, 0, 0, &rt->screen, 0, 0, rt->screen_w, rt->screen_h, 0, 255);
            ai6_image_fill(&rt->trans_to, c, c, c, 255);
            rt->trans_mode = 0;
            rt->trans_prog = 0.0f;
            rt->trans_dur = dur / (float)(rt->speed_mult > 0 ? rt->speed_mult : 1);
            if (!rt->skip_mode && dur > 0.01f) rt->mode = AI6_MODE_TRANSITION;
            rt->frame_dirty = 1;
            break;
        }
        case 3: { /* Present rect (6 args): push speed, mode, h, w, y, x */
            int x = pop_i(v), y = pop_i(v), w = pop_i(v), h = pop_i(v);
            int mode = pop_i(v), speed = pop_i(v);
            (void)x; (void)y; (void)w; (void)h; (void)mode;
            float dur = (speed > 0) ? (float)speed / 60.0f : 0.2f;
            if (dur > 1.5f) dur = 1.5f;
            rt->fade_visible = 0;
            rt->fade_alpha = 0.0f;
            start_transition(rt, 0, dur);
            break;
        }
        case 4:
            ai6_vm_push_int(v, rt->fade_visible ? 1 : 0);
            break;
        default: break;
        }
        break;
    }
    case 22: { /* CFuncScript */
        char fn[128]; pop_s(v, fn, sizeof(fn));
        int mod = ai6_runtime_load_script(rt, fn);
        if (mod >= 0) {
            if (sub == 0) ai6_vm_start(v, mod);
            else if (sub == 1 || sub == 2) ai6_vm_call_module(v, mod);
        }
        break;
    }
    case 23: { /* CFuncBackLog */
        if (sub == 0) { (void)pop_i(v); }
        else if (sub == 1) { rt->backlog_count = rt->backlog_head = 0; }
        else if (sub == 2) { /* Mark voice/speaker */ }
        else if (sub == 3) { /* Commit text to backlog */ }
        else if (sub == 4) { ai6_vm_push_int(v, rt->backlog_count); }
        else if (sub >= 5 && sub <= 7) { (void)pop_i(v); ai6_vm_push_int(v, 0); }
        break;
    }
    case 24: { /* CFuncMovie (.mov / .vsd) */
        switch (sub) {
        case 0: { /* Load .mov */
            char fn[128]; pop_s(v, fn, sizeof(fn));
            int slot = pop_i(v); (void)slot;
            uint8_t *raw = NULL; size_t sz = 0;
            if (ai6_arc_read_name(&rt->data_arc, rt_zip(rt), fn, &raw, &sz) == 0) {
                ai6_movie_load_mov(&rt->movie, raw, sz);
                free(raw);
            }
            break;
        }
        case 1: ai6_movie_stop(&rt->movie); break;
        case 2: ai6_vm_push_int(v, rt->movie.active ? 1 : 0); break; /* AI6WIN.exe 0x44c350: pops 0, pushes 1 */
        case 3: { /* Play movie: 5 args (top: name_or_entry, a1, a2, a3, a4) */
            Ai6Value v0;
            char fn[128] = "";
            int idx = -1;
            if (ai6_vm_pop(v, &v0) == 0) {
                if (v0.str && v0.str[0]) snprintf(fn, sizeof(fn), "%.127s", v0.str);
                else idx = v0.number;
                ai6_val_free(&v0);
            }
            int a1 = pop_i(v), a2 = pop_i(v), a3 = pop_i(v), a4 = pop_i(v);
            (void)a1; (void)a2; (void)a3; (void)a4;
            if (fn[0]) {
                uint8_t *raw = NULL; size_t sz = 0;
                if (ai6_arc_read_name(&rt->data_arc, rt_zip(rt), fn, &raw, &sz) == 0) {
                    ai6_movie_load_mov(&rt->movie, raw, sz);
                    free(raw);
                    idx = 0;
                } else {
                    ai6_movie_play_vsd_direct(&rt->movie, rt->game_dir, fn, 0, 0, 0);
                }
            }
            if (idx >= 0 && ai6_movie_play_entry(&rt->movie, rt->game_dir, idx) == 0) {
                const Ai6MovEntry *e = &rt->movie.table.entries[idx];
                if (e->wav_name[0]) ai6_audio_se_play(rt->audio, 2, e->wav_name, e->loop);
            }
            break;
        }
        case 4: { (void)pop_i(v); (void)pop_i(v); break; }
        case 5: { (void)pop_i(v); (void)pop_i(v); (void)pop_i(v); break; }
        case 6: { (void)pop_i(v); break; }
        case 7: rt->movie.paused = 1; break;
        case 8: rt->movie.paused = 0; break;
        case 9: {
            int entry = pop_i(v), slot = pop_i(v); (void)slot;
            if (ai6_movie_play_entry(&rt->movie, rt->game_dir, entry) == 0) {
                const Ai6MovEntry *e = &rt->movie.table.entries[entry];
                if (e->wav_name[0]) ai6_audio_se_play(rt->audio, 2, e->wav_name, e->loop);
            }
            break;
        }
        case 10: {
            int entry = pop_i(v), slot = pop_i(v); (void)slot;
            if (rt->movie.active) ai6_movie_play_entry(&rt->movie, rt->game_dir, entry);
            break;
        }
        default: break;
        }
        break;
    }
    case 25: { /* CFuncOneMes */
        if (sub == 0) { (void)pop_i(v); }
        else if (sub == 1) { memset(rt->onemes, 0, sizeof(rt->onemes)); }
        else if (sub == 2) { ai6_onemes_load(rt->save_dir, rt->onemes, sizeof(rt->onemes)); }
        else if (sub == 3) { ai6_onemes_save(rt->save_dir, rt->onemes, sizeof(rt->onemes)); }
        else if (sub == 4) {
            int bit = pop_i(v);
            if (bit >= 0 && bit < AI6_ONEMES_BITS) rt->onemes[bit >> 3] |= (uint8_t)(1u << (bit & 7));
        } else if (sub == 5) {
            int bit = pop_i(v);
            int r = (bit >= 0 && bit < AI6_ONEMES_BITS) ? ((rt->onemes[bit >> 3] >> (bit & 7)) & 1) : 0;
            ai6_vm_push_int(v, r);
        }
        break;
    }
    case 26: { /* CFuncIni (AI6WIN.exe 0x44a580) */
        if (sub == 0) {
            char sec[64], key[64];
            pop_s(v, sec, sizeof(sec));
            pop_s(v, key, sizeof(key));
            Ai6Value def_val;
            if (ai6_vm_pop(v, &def_val) == 0) {
                ai6_vm_push(v, def_val);
            } else {
                ai6_vm_push_int(v, 0);
            }
            (void)sec; (void)key;
        } else if (sub == 1) {
            char sec[64], key[64];
            pop_s(v, sec, sizeof(sec));
            pop_s(v, key, sizeof(key));
            Ai6Value val;
            if (ai6_vm_pop(v, &val) == 0) ai6_val_free(&val);
            (void)sec; (void)key;
        }
        break;
    }
    case 27: { /* CFuncUI (wait / input poll) */
        if (sub == 0) {
            int ms = pop_i(v);
            if (ms > 0 && !rt->skip_mode) {
                rt->wait_timer_sec = (float)ms / 1000.0f;
                rt->mode = AI6_MODE_WAIT_TIMER;
            }
        } else if (sub == 1) {
            int code = pop_i(v);
            int pressed = 0;
            if (code == 256) pressed = (rt->mouse_clicked || rt->key_enter || rt->skip_mode) ? 1 : 0;
            else if (code == 257 || code == 258 || code == 259) pressed = (rt->mouse_rclicked || rt->key_cancel || rt->key_ctrl || rt->skip_mode) ? 1 : 0;
            ai6_vm_push_int(v, pressed);
        }
        break;
    }
    case 28: { /* CFuncSave / Control snapshot */
        switch (sub) {
        case 0: { int slot = pop_i(v); ai6_runtime_save_slot(rt, slot); break; }
        case 1: { int slot = pop_i(v); ai6_runtime_load_slot(rt, slot); break; }
        case 2: { (void)pop_i(v); (void)pop_i(v); (void)pop_i(v); ai6_vm_push_int(v, 0); break; }
        case 3: { (void)pop_i(v); (void)pop_i(v); ai6_vm_push_int(v, 0); break; }
        case 4: { (void)pop_i(v); (void)pop_i(v); (void)pop_i(v); (void)pop_i(v); break; }
        case 5: { (void)pop_i(v); (void)pop_i(v); break; }
        case 6: { (void)pop_i(v); break; }
        case 10: break;
        case 11: /* Opcode 0x19 checkpoint */
            rt->last_ckpt_id = (uint32_t)v->globals[0][48].number;
            break;
        default: break;
        }
        break;
    }
    case 29: { /* CFuncWait (AI6WIN.exe 0x451f10: sub 0/1 pop 2) */
        if (sub == 0 || sub == 1) {
            int a = pop_i(v), b = pop_i(v);
            int ms = (a > 0) ? a : (b > 0 ? b : 0);
            if (ms > 0 && ms <= 10000 && !rt->skip_mode) {
                rt->wait_timer_sec = (float)ms / 1000.0f;
                rt->mode = AI6_MODE_WAIT_TIMER;
            }
        }
        break;
    }
    case 30: { /* CFuncTrans: crossfade layers[1] -> layers[0] */
        if (sub == 0) {
            int speed = pop_i(v);
            float dur = (speed > 0) ? (float)speed / 60.0f : 0.2f;
            if (dur > 1.5f) dur = 1.5f;
            rt->fade_visible = 0;
            rt->fade_alpha = 0.0f;
            start_transition(rt, 0, dur);
        } else if (sub == 1) {
            int x = pop_i(v), y = pop_i(v), w = pop_i(v), h = pop_i(v);
            int mode = pop_i(v), speed = pop_i(v);
            (void)x; (void)y; (void)w; (void)h; (void)mode;
            float dur = (speed > 0) ? (float)speed / 60.0f : 0.3f;
            if (dur > 1.5f) dur = 1.5f;
            rt->fade_visible = 0;
            rt->fade_alpha = 0.0f;
            start_transition(rt, rt->trans_mask ? 3 : 0, dur);
        }
        break;
    }
    case 31:
        handle_exec_syscall(rt, sub);
        break;
    case 32: { /* CFunc3D overlay fade */
        if (sub == 0) { rt->fade_alpha = 0.0f; rt->frame_dirty = 1; }
        else if (sub == 1) { rt->fade_alpha = 1.0f; rt->fade_r = rt->fade_g = rt->fade_b = 0; rt->frame_dirty = 1; }
        else if (sub == 2 || sub == 3) {
            int steps = pop_i(v);
            float dur = (steps > 0) ? (float)steps / 60.0f : 0.25f;
            if (dur > 1.5f) dur = 1.5f;
            if (sub == 3) {
                ai6_image_blit(&rt->layers[1], 0, 0, &rt->layers[2], 0, 0, rt->screen_w, rt->screen_h, 0, 255);
            }
            start_transition(rt, 0, dur);
        }
        break;
    }
    default:
        log_msg("[ai6] Unhandled syscall %d sub=%d", sc, sub);
        break;
    }
}

static void handle_vm_text(Ai6Runtime *rt) {
    const char *txt = rt->vm->text_ptr;
    if (!txt || !txt[0]) return;
    /* Check if this is a speaker name (wrapped in 【...】 or short standalone before dialogue) */
    size_t tlen = strlen(txt);
    /* Append to current message buffer */
    if (rt->cur_text_len > 0 && rt->cur_text_len + 2 < sizeof(rt->cur_text)) {
        rt->cur_text[rt->cur_text_len++] = '\n';
        rt->cur_text[rt->cur_text_len] = 0;
    }
    size_t avail = sizeof(rt->cur_text) - 1 - rt->cur_text_len;
    size_t cp = tlen < avail ? tlen : avail;
    memcpy(rt->cur_text + rt->cur_text_len, txt, cp);
    rt->cur_text_len += cp;
    rt->cur_text[rt->cur_text_len] = 0;

    push_backlog(rt, rt->cur_speaker, txt, rt->cur_voice);
    rt->cur_voice[0] = 0;
    rt->msg_visible = 1;
    rt->text_reveal_chars = (rt->skip_mode || rt->msg_speed >= 95) ? 99999.0f : 0.0f;
    rt->auto_timer = 0.0f;
    rt->mode = AI6_MODE_WAIT_CLICK;
    rt->frame_dirty = 1;
}

static void step_vm(Ai6Runtime *rt) {
    if (!rt || !rt->vm) return;
    for (int iter = 0; iter < 512 && rt->mode == AI6_MODE_RUNNING; iter++) {
        Ai6VmStatus st = ai6_vm_run(rt->vm, 256);
        if (st == AI6_VM_SYSCALL) {
            ai6_vm_resume(rt->vm);
            dispatch_syscall(rt);
            if (rt->mode == AI6_MODE_TITLE || rt->mode == AI6_MODE_CHOICE ||
                rt->mode == AI6_MODE_AREA_SELECT || rt->mode == AI6_MODE_3DMAP) {
                rt->vm_err_streak = 0;
            }
        } else if (st == AI6_VM_TEXT) {
            rt->vm_err_streak = 0;
            handle_vm_text(rt);
            ai6_vm_resume(rt->vm);
        } else if (st == AI6_VM_YIELD) {
            ai6_vm_resume(rt->vm);
            /* If we have active text or need a frame break, stop for this frame */
            break;
        } else if (st == AI6_VM_BUDGET) {
            ai6_vm_resume(rt->vm);
        } else if (st == AI6_VM_DONE) {
            /* Script ended -> return to main.mes or startup script */
            int m = ai6_runtime_load_script(rt, "main.mes");
            if (m < 0 && rt->startup_script[0]) m = ai6_runtime_load_script(rt, rt->startup_script);
            if (m >= 0) ai6_vm_start(rt->vm, m);
            else rt->mode = AI6_MODE_QUIT;
            break;
        } else if (st == AI6_VM_ERROR) {
            rt->vm_err_streak++;
            log_crash_diag_rt("VM ERROR (#%d): %s [sp=%u last_sc=%d]",
                              rt->vm_err_streak, rt->vm->error, rt->vm->sp, rt->vm->syscall_id);
            snprintf(rt->status_msg, sizeof(rt->status_msg), "VM Error: %.240s", rt->vm->error);
            if (rt->vm_err_streak >= 3) {
                log_crash_diag_rt("Consecutive VM error limit (%d) reached; halting script loop", rt->vm_err_streak);
                rt->fatal_error = 1;
                rt->mode = AI6_MODE_QUIT;
                break;
            }
            /* Recover to startup_script if lib funcs are not initialized yet, else main.mes first */
            int has_funcs = 0;
            for (unsigned fi = 0; fi < AI6_VM_MAX_FUNCS; fi++) {
                if (rt->vm->functions[fi].valid) { has_funcs = 1; break; }
            }
            int m = -1;
            if (has_funcs) {
                m = ai6_runtime_load_script(rt, "main.mes");
                if (m < 0 && rt->startup_script[0]) m = ai6_runtime_load_script(rt, rt->startup_script);
            } else {
                if (rt->startup_script[0]) m = ai6_runtime_load_script(rt, rt->startup_script);
                if (m < 0) m = ai6_runtime_load_script(rt, "main.mes");
            }
            if (m >= 0) ai6_vm_start(rt->vm, m);
            else { rt->fatal_error = 1; rt->mode = AI6_MODE_QUIT; }
            break;
        }
    }
}

int ai6_runtime_tick(Ai6Runtime *rt, uint32_t dt_ms) {
    if (!rt) return -1;
    if (dt_ms > 100) dt_ms = 100;
    rt->tick_ms += dt_ms;
    float dt_sec = (float)dt_ms / 1000.0f;

    /* Update movie player & .ax animation */
    if (rt->movie.active) {
        int mrc = ai6_movie_update(&rt->movie, (double)dt_sec);
        if (mrc == 1 && rt->movie.bgra && rt->layers[0].bgra) {
            Ai6Image mf = { 0, 0, rt->movie.width, rt->movie.height, rt->movie.bgra };
            ai6_image_blit(&rt->layers[0], 0, 0, &mf, 0, 0, mf.w, mf.h, 0, 255);
            rt->frame_dirty = 1;
        } else if (mrc == 2) {
            ai6_movie_stop(&rt->movie);
        }
    }
    if (rt->audio && (rt->tick_ms / 500u) != ((rt->tick_ms - dt_ms) / 500u)) {
        ai6_audio_reap_stopped(rt->audio);
    }
    if (rt->ax.data) {
        rt->ax.accum_ms += dt_ms;
        while (rt->ax.accum_ms >= 33) {
            rt->ax.accum_ms -= 33;
            ai6_ax_tick(&rt->ax, ax_draw_callback, rt);
        }
    }
    if (rt->shake_frames > 0) {
        rt->shake_frames--;
        if (rt->shake_frames == 0) rt->shake_x = rt->shake_y = 0;
        rt->frame_dirty = 1;
    }

    /* Update modal state / VM */
    if (rt->mode == AI6_MODE_RUNNING) {
        step_vm(rt);
    } else if (rt->mode == AI6_MODE_WAIT_TIMER) {
        rt->wait_timer_sec -= dt_sec * (float)(rt->speed_mult > 0 ? rt->speed_mult : 1);
        if (rt->wait_timer_sec <= 0.0f || rt->mouse_clicked || rt->key_enter || rt->key_ctrl || rt->skip_mode) {
            rt->wait_timer_sec = 0.0f;
            rt->mode = AI6_MODE_RUNNING;
            step_vm(rt);
        }
    } else if (rt->mode == AI6_MODE_TRANSITION) {
        rt->trans_prog += dt_sec / (rt->trans_dur > 0.01f ? rt->trans_dur : 0.01f);
        if (rt->trans_prog >= 1.0f || rt->mouse_clicked || rt->key_enter || rt->skip_mode) {
            rt->trans_prog = 1.0f;
            ai6_image_blit(&rt->screen, 0, 0, &rt->trans_to, 0, 0, rt->screen_w, rt->screen_h, 0, 255);
            rt->mode = AI6_MODE_RUNNING;
            step_vm(rt);
        }
    }

    /* Render & handle interactive UI modes */
    ai6_ui_update_and_draw(rt, dt_sec);

    /* Clear single-frame edge triggers */
    rt->mouse_clicked = 0;
    rt->mouse_rclicked = 0;
    rt->wheel_delta = 0;
    rt->key_enter = 0;
    rt->key_cancel = 0;
    rt->key_up = rt->key_down = rt->key_left = rt->key_right = 0;

    return (rt->mode == AI6_MODE_QUIT) ? 1 : 0;
}

/* ---- Input & External Controls ---- */

void ai6_runtime_mouse_move(Ai6Runtime *rt, int x, int y) {
    if (!rt) return;
    rt->mouse_x = x;
    rt->mouse_y = y;
}

void ai6_runtime_mouse_button(Ai6Runtime *rt, int button, int down, int x, int y) {
    if (!rt) return;
    rt->mouse_x = x;
    rt->mouse_y = y;
    if (button == 1) {
        if (down && !rt->mouse_down) rt->mouse_clicked = 1;
        rt->mouse_down = down;
    } else if (button == 3 && down) {
        rt->mouse_rclicked = 1;
    }
}

void ai6_runtime_mouse_wheel(Ai6Runtime *rt, int delta_y) {
    if (rt) rt->wheel_delta += delta_y;
}

void ai6_runtime_key(Ai6Runtime *rt, int sdl_keycode, int down) {
    if (!rt) return;
    if (sdl_keycode == SDLK_LCTRL || sdl_keycode == SDLK_RCTRL) {
        rt->key_ctrl = down;
        return;
    }
    if (!down) return;
    switch (sdl_keycode) {
    case SDLK_RETURN: case SDLK_SPACE: case SDLK_z: rt->key_enter = 1; break;
    case SDLK_ESCAPE: case SDLK_x: case SDLK_BACKSPACE: rt->key_cancel = 1; break;
    case SDLK_UP:    case SDLK_w: rt->key_up = 1; break;
    case SDLK_DOWN:  case SDLK_s: rt->key_down = 1; break;
    case SDLK_LEFT:  case SDLK_a: rt->key_left = 1; break;
    case SDLK_RIGHT: case SDLK_d: rt->key_right = 1; break;
    case SDLK_PAGEUP:   rt->wheel_delta += 2; break;
    case SDLK_PAGEDOWN: rt->wheel_delta -= 2; break;
    case SDLK_F5: ai6_runtime_quick_save(rt); break;
    case SDLK_F9: ai6_runtime_quick_load(rt); break;
    case SDLK_TAB: ai6_runtime_toggle_skip(rt); break;
    default: break;
    }
}

void ai6_runtime_toggle_skip(Ai6Runtime *rt) { if (rt) { rt->skip_mode = !rt->skip_mode; if (rt->skip_mode) rt->auto_mode = 0; } }
void ai6_runtime_toggle_auto(Ai6Runtime *rt) { if (rt) { rt->auto_mode = !rt->auto_mode; if (rt->auto_mode) rt->skip_mode = 0; } }
void ai6_runtime_set_speed(Ai6Runtime *rt, int mult) { if (rt) rt->speed_mult = (mult < 1 ? 1 : mult > 4 ? 4 : mult); }

void ai6_runtime_open_backlog(Ai6Runtime *rt) {
    if (!rt || rt->mode == AI6_MODE_BACKLOG) return;
    if (!is_overlay_mode(rt->mode)) rt->prev_mode = rt->mode;
    rt->backlog_scroll = 0;
    rt->mode = AI6_MODE_BACKLOG;
}

void ai6_runtime_open_save(Ai6Runtime *rt, int is_save) {
    if (!rt) return;
    if (!is_overlay_mode(rt->mode)) rt->prev_mode = rt->mode;
    rt->sl_is_save = is_save ? 1 : 0;
    rt->sl_from_title = 0;
    rt->sl_cache_valid = 0;
    rt->mode = AI6_MODE_SAVE_LOAD;
}

void ai6_runtime_open_config(Ai6Runtime *rt) {
    if (!rt || rt->mode == AI6_MODE_CONFIG) return;
    if (!is_overlay_mode(rt->mode)) rt->prev_mode = rt->mode;
    rt->mode = AI6_MODE_CONFIG;
}

void ai6_runtime_quick_save(Ai6Runtime *rt) {
    if (!rt) return;
    if (ai6_runtime_save_slot(rt, 99) == 0) {
        snprintf(rt->status_msg, sizeof(rt->status_msg), "快速存档已保存 (Slot 99)");
    }
}

void ai6_runtime_quick_load(Ai6Runtime *rt) {
    if (!rt) return;
    if (ai6_runtime_load_slot(rt, 99) == 0) {
        snprintf(rt->status_msg, sizeof(rt->status_msg), "快速读档完成 (Slot 99)");
    }
}

void ai6_runtime_return_title(Ai6Runtime *rt) {
    if (!rt || !rt->vm) return;
    ai6_save_merge_global(rt->save_dir, rt->vm);
    ai6_movie_stop(&rt->movie);
    ai6_3dmap_unload(&rt->map3d);
    char_clear_all(rt);
    ai6_audio_voice_stop(rt->audio);
    rt->cur_text[0] = 0;
    rt->cur_text_len = 0;
    rt->msg_visible = 0;
    rt->skip_mode = 0;
    rt->auto_mode = 0;
    rt->vm_err_streak = 0;
    int m = ai6_runtime_load_script(rt, "main.mes");
    if (m < 0 && rt->startup_script[0]) m = ai6_runtime_load_script(rt, rt->startup_script);
    if (m >= 0) {
        ai6_vm_start(rt->vm, m);
        rt->mode = AI6_MODE_RUNNING;
    }
}

int ai6_runtime_save_bmp(const Ai6Runtime *rt, const char *path) {
    if (!rt || !rt->screen.bgra || !path || rt->screen.w <= 0 || rt->screen.h <= 0) return -1;
    int w = rt->screen.w, h = rt->screen.h;
    size_t stride = ((size_t)w * 3u + 3u) & ~3u;
    uint8_t *row = (uint8_t *)calloc(1, stride);
    if (!row) return -1;
    FILE *fp = fopen(path, "wb");
    if (!fp) { free(row); return -1; }

    uint32_t img_sz = (uint32_t)(stride * (size_t)h);
    uint32_t file_sz = 54u + img_sz;
    uint8_t hdr[54];
    memset(hdr, 0, sizeof(hdr));
    hdr[0] = 'B'; hdr[1] = 'M';
    hdr[2]  = (uint8_t)file_sz;         hdr[3]  = (uint8_t)(file_sz >> 8);
    hdr[4]  = (uint8_t)(file_sz >> 16); hdr[5]  = (uint8_t)(file_sz >> 24);
    hdr[10] = 54;
    hdr[14] = 40;
    hdr[18] = (uint8_t)w;               hdr[19] = (uint8_t)((uint32_t)w >> 8);
    hdr[20] = (uint8_t)((uint32_t)w >> 16); hdr[21] = (uint8_t)((uint32_t)w >> 24);
    hdr[22] = (uint8_t)h;               hdr[23] = (uint8_t)((uint32_t)h >> 8);
    hdr[24] = (uint8_t)((uint32_t)h >> 16); hdr[25] = (uint8_t)((uint32_t)h >> 24);
    hdr[26] = 1;
    hdr[28] = 24;
    hdr[34] = (uint8_t)img_sz;          hdr[35] = (uint8_t)(img_sz >> 8);
    hdr[36] = (uint8_t)(img_sz >> 16);  hdr[37] = (uint8_t)(img_sz >> 24);

    int ok = (fwrite(hdr, 1, 54, fp) == 54);
    for (int y = h - 1; ok && y >= 0; y--) {
        const uint8_t *sp = rt->screen.bgra + (size_t)y * (size_t)w * 4u;
        for (int x = 0; x < w; x++) {
            row[x * 3 + 0] = sp[x * 4 + 0];
            row[x * 3 + 1] = sp[x * 4 + 1];
            row[x * 3 + 2] = sp[x * 4 + 2];
        }
        if (fwrite(row, 1, stride, fp) != stride) ok = 0;
    }
    free(row);
    if (fclose(fp) != 0) ok = 0;
    return ok ? 0 : -1;
}
