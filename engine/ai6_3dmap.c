#include "ai6_3dmap.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static float lef32(const uint8_t *p) {
    uint32_t u = le32(p);
    float f;
    memcpy(&f, &u, 4);
    return f;
}
static const char *strip_path(const char *p) {
    const char *s = p;
    for (const char *c = p; *c; c++) {
        if (*c == '/' || *c == '\\') s = c + 1;
    }
    return s;
}

static float dir_to_yaw(int dir) {
    switch (dir & 3) {
    case 0: return 0.0f;    /* +Z North */
    case 1: return 90.0f;   /* +X East  */
    case 2: return 180.0f;  /* -Z South */
    case 3: return -90.0f;  /* -X West  */
    default: return 0.0f;
    }
}

/* Clockwise forward tile delta for dir 0..3 matching DirectX LH yaw rotation around +Y:
 * yaw=0 -> (0, +1), yaw=+90 -> (+1, 0), yaw=180 -> (0, -1), yaw=-90 -> (-1, 0) */
static void dir_to_delta(int dir, int *dx, int *dz) {
    switch (dir & 3) {
    case 0: *dx = 0;  *dz = 1;  break;
    case 1: *dx = 1;  *dz = 0;  break;
    case 2: *dx = 0;  *dz = -1; break;
    case 3: *dx = -1; *dz = 0;  break;
    default: *dx = 0; *dz = 0;  break;
    }
}

static char light_mode_suffix(int lm) {
    /* Exact AI6WIN.exe (0x40c06c) g1[65] time-of-day mapping: 0=d, 1=e, 2=n, 3=m, 4=s */
    switch (lm) {
    case 1: return 'e';
    case 2: return 'n';
    case 3: return 'm';
    case 4: return 's';
    default: return 'd';
    }
}

static int ext_gxx_bpp_3d(const char *fn) {
    if (!fn) return 0;
    size_t n = strlen(fn);
    if (n < 4) return 0;
    if (strcasecmp(fn + n - 4, ".g32") == 0) return 32;
    if (strcasecmp(fn + n - 4, ".g24") == 0) return 24;
    if (strcasecmp(fn + n - 4, ".g16") == 0) return 16;
    return 0;
}

/* Swap "_d" time-of-day tag in stem (e.g. tex_0_d.bmp -> tex_0_n.bmp, or tex_0_d.bmp -> tex_0_d_a.rmt when alt_tex!=0) */
static int make_time_variant_name(const char *bn, char suf, int alt_tex, char *out, size_t cap) {
    if (!bn || !bn[0] || cap < 16) return 0;
    /* AI6WIN.exe 0x404a80 (cmd 16): tex_0_<tod>[_a].rmt; when g1[65]==4 ('s'), swaps to tex_0_m[_a] */
    if (alt_tex && strncasecmp(bn, "tex_0_", 6) == 0) {
        char s2 = (suf == 's') ? 'm' : suf;
        snprintf(out, cap, "tex_0_%c_a.rmt", s2);
        return 1;
    }
    if (suf == 'd') return 0;
    const char *dot = strrchr(bn, '.');
    size_t stem_len = dot ? (size_t)(dot - bn) : strlen(bn);
    size_t full_len = strlen(bn);
    if (full_len + 1u > cap) return 0;
    for (size_t i = 0; i + 2u <= stem_len; i++) {
        if (bn[i] == '_' && (bn[i + 1u] == 'd' || bn[i + 1u] == 'D') &&
            (i + 2u == stem_len || bn[i + 2u] == '_')) {
            memcpy(out, bn, full_len + 1u);
            out[i + 1u] = suf;
            return 1;
        }
    }
    return 0;
}

static void invalidate_3d_cache(Ai63dMap *m) {
    if (!m) return;
    m->fb_cache_valid = 0;
    m->state_gen++;
}

void ai6_3dmap_init(Ai63dMap *m) {
    memset(m, 0, sizeof(*m));
    m->last_event_id = 0xFFFF;
    m->show_minimap = 1;
}

void ai6_3dmap_unload(Ai63dMap *m) {
    if (!m) return;
    for (int i = 0; i < m->obj_count; i++) {
        if (!m->objs[i].mesh_shared) ai6_xmesh_free(&m->objs[i].mesh);
    }
    for (int i = 0; i < m->bg_count; i++) {
        if (!m->bg_meshes[i].mesh_shared) ai6_xmesh_free(&m->bg_meshes[i].mesh);
    }
    for (int i = 0; i < m->tex_count; i++) ai6_image_free(&m->textures[i].img);
    ai6_image_free(&m->fb_cache);
    free(m->walk_grid);
    free(m->visited);
    free(m->zbuf);
    ai6_3dmap_init(m);
}

typedef struct {
    Ai6Archive *layer_arc;
    Ai6ZipOverlay *zip;
} TexBaseCtx;

static int tex_base_resolver(void *ctx, const char *base_name, uint8_t **out_data, size_t *out_size) {
    TexBaseCtx *tc = (TexBaseCtx *)ctx;
    if (!tc || !base_name || !base_name[0]) return -1;
    if (ai6_arc_read_name(tc->layer_arc, tc->zip, base_name, out_data, out_size) == 0) return 0;
    const char *dot = strrchr(base_name, '.');
    size_t stem_len = dot ? (size_t)(dot - base_name) : strlen(base_name);
    char alt[160];
    if (stem_len > sizeof(alt) - 6u) stem_len = sizeof(alt) - 6u;
    memcpy(alt, base_name, stem_len);
    static const char *k_exts[] = { ".rmt", ".akb", ".bmp", ".png", ".g32", ".g24", ".g16" };
    for (size_t i = 0; i < sizeof(k_exts) / sizeof(k_exts[0]); i++) {
        snprintf(alt + stem_len, sizeof(alt) - stem_len, "%s", k_exts[i]);
        if (ai6_arc_read_name(tc->layer_arc, tc->zip, alt, out_data, out_size) == 0) return 0;
    }
    return -1;
}

static int read_tex_candidate(Ai6Archive *layer_arc, Ai6ZipOverlay *zip, const char *bn,
                              uint8_t **out_raw, size_t *out_sz, char *out_matched, size_t out_cap) {
    if (ai6_arc_read_name(layer_arc, zip, bn, out_raw, out_sz) == 0) {
        snprintf(out_matched, out_cap, "%s", bn);
        return 1;
    }
    const char *dot = strrchr(bn, '.');
    size_t stem_len = dot ? (size_t)(dot - bn) : strlen(bn);
    char cand[128];
    if (stem_len > sizeof(cand) - 6u) stem_len = sizeof(cand) - 6u;
    static const char *k_exts[] = { ".rmt", ".akb", ".bmp", ".png", ".g32", ".g24", ".g16" };
    for (size_t i = 0; i < sizeof(k_exts) / sizeof(k_exts[0]); i++) {
        memcpy(cand, bn, stem_len);
        snprintf(cand + stem_len, sizeof(cand) - stem_len, "%s", k_exts[i]);
        if (ai6_arc_read_name(layer_arc, zip, cand, out_raw, out_sz) == 0) {
            snprintf(out_matched, out_cap, "%s", cand);
            return 1;
        }
    }
    return 0;
}

static int load_texture_rmt(Ai63dMap *m, Ai6Archive *layer_arc, Ai6ZipOverlay *zip, const char *tex_name) {
    if (!tex_name || !tex_name[0]) return -1;
    const char *bn = strip_path(tex_name);
    char suf = light_mode_suffix(m->light_mode);
    char var_bn[128] = "";
    int has_var = make_time_variant_name(bn, suf, m->alt_tex, var_bn, sizeof(var_bn));
    const char *primary = has_var ? var_bn : bn;

    /* Check cache for requested primary (time-variant) name or .rmt alias */
    const char *dot = strrchr(primary, '.');
    size_t stem_len = dot ? (size_t)(dot - primary) : strlen(primary);
    char cand[128];
    if (stem_len > sizeof(cand) - 6u) stem_len = sizeof(cand) - 6u;
    memcpy(cand, primary, stem_len);
    memcpy(cand + stem_len, ".rmt", 5u);

    for (int i = 0; i < m->tex_count; i++) {
        if (strcasecmp(m->textures[i].name, primary) == 0 ||
            strcasecmp(m->textures[i].name, cand) == 0) {
            return i;
        }
    }
    if (m->tex_count >= AI6_3DM_MAX_TEX) return -1;

    uint8_t *raw = NULL;
    size_t sz = 0;
    char matched_name[128] = "";
    int found = 0;

    if (has_var) {
        found = read_tex_candidate(layer_arc, zip, var_bn, &raw, &sz, matched_name, sizeof(matched_name));
    }
    if (!found) {
        /* Fallback to base (_d) texture; check cache first if variant wasn't found */
        if (has_var) {
            const char *bdot = strrchr(bn, '.');
            size_t bstem = bdot ? (size_t)(bdot - bn) : strlen(bn);
            char bcand[128];
            if (bstem > sizeof(bcand) - 6u) bstem = sizeof(bcand) - 6u;
            memcpy(bcand, bn, bstem);
            memcpy(bcand + bstem, ".rmt", 5u);
            for (int i = 0; i < m->tex_count; i++) {
                if (strcasecmp(m->textures[i].name, bn) == 0 ||
                    strcasecmp(m->textures[i].name, bcand) == 0) {
                    return i;
                }
            }
        }
        found = read_tex_candidate(layer_arc, zip, bn, &raw, &sz, matched_name, sizeof(matched_name));
    }
    if (!found) return -1;

    TexBaseCtx tctx = { layer_arc, zip };
    Ai6Image img;
    int rc = -1;
    int g_bpp = ext_gxx_bpp_3d(matched_name);
    if (g_bpp > 0) {
        rc = ai6_gxx_decode(raw, sz, g_bpp, &img);
    }
    if (rc != 0) {
        rc = ai6_rmt_decode_ex(raw, sz, tex_base_resolver, &tctx, 0, &img);
    }
    free(raw);
    if (rc != 0) return -1;

    int id = m->tex_count++;
    snprintf(m->textures[id].name, sizeof(m->textures[id].name), "%.63s", matched_name);
    m->textures[id].img = img;
    return id;
}

static void bind_mesh_textures(Ai63dMap *m, Ai6XMesh *mesh, Ai6Archive *layer_arc, Ai6ZipOverlay *zip) {
    for (uint32_t i = 0; i < mesh->mat_count; i++) {
        if (mesh->mats[i].tex_name[0]) {
            mesh->mats[i].tex_idx = load_texture_rmt(m, layer_arc, zip, mesh->mats[i].tex_name);
        } else {
            mesh->mats[i].tex_idx = -1;
        }
    }
}

void ai6_3dmap_set_tod_and_alt(Ai63dMap *m, int tod_mode, int alt_tex,
                               Ai6Archive *layer_arc, Ai6ZipOverlay *zip_overlay) {
    if (!m) return;
    int norm_tod = (tod_mode >= 0 && tod_mode <= 4) ? tod_mode : 0;
    int norm_alt = alt_tex ? 1 : 0;
    char old_suf = light_mode_suffix(m->light_mode);
    char new_suf = light_mode_suffix(norm_tod);
    int old_alt = m->alt_tex ? 1 : 0;
    m->light_mode = norm_tod;
    m->alt_tex = norm_alt;
    if (!m->loaded || !layer_arc || (old_suf == new_suf && old_alt == norm_alt)) return;

    for (int i = 0; i < m->tex_count; i++) {
        ai6_image_free(&m->textures[i].img);
        m->textures[i].name[0] = 0;
    }
    m->tex_count = 0;
    for (int i = 0; i < m->bg_count; i++) {
        if (!m->bg_meshes[i].mesh_shared) {
            bind_mesh_textures(m, &m->bg_meshes[i].mesh, layer_arc, zip_overlay);
        }
    }
    for (int i = 0; i < m->obj_count; i++) {
        if (!m->objs[i].mesh_shared) {
            bind_mesh_textures(m, &m->objs[i].mesh, layer_arc, zip_overlay);
        }
    }
    invalidate_3d_cache(m);
}

static const Ai6XMesh *find_existing_xmesh(const Ai63dMap *m, const char *bn) {
    for (int i = 0; i < m->obj_count; i++) {
        if (!m->objs[i].mesh_shared && m->objs[i].mesh.verts &&
            strcasecmp(m->objs[i].mesh_name, bn) == 0) {
            return &m->objs[i].mesh;
        }
    }
    for (int i = 0; i < m->bg_count; i++) {
        if (!m->bg_meshes[i].mesh_shared && m->bg_meshes[i].mesh.verts &&
            strcasecmp(m->bg_meshes[i].mesh_name, bn) == 0) {
            return &m->bg_meshes[i].mesh;
        }
    }
    return NULL;
}

void ai6_3dmap_set_light_mode(Ai63dMap *m, int light_mode, Ai6Archive *layer_arc,
                              Ai6ZipOverlay *zip_overlay) {
    if (!m) return;
    ai6_3dmap_set_tod_and_alt(m, light_mode, m->alt_tex, layer_arc, zip_overlay);
}

int ai6_3dmap_load(Ai63dMap *m, Ai6Archive *data_arc, Ai6Archive *layer_arc,
                   Ai6ZipOverlay *zip_overlay, const char *filename) {
    if (!m || !data_arc || !filename) return -1;
    ai6_3dmap_unload(m);

    uint8_t *buf = NULL;
    size_t sz = 0;
    if (ai6_arc_read_name(data_arc, zip_overlay, filename, &buf, &sz) != 0 || sz < 32) {
        free(buf);
        return -1;
    }

    uint32_t ver = le32(buf + 0);
    uint32_t gw  = le32(buf + 4);
    uint32_t gh  = le32(buf + 8);
    uint32_t n1  = le32(buf + 12);
    uint32_t n2  = le32(buf + 16);
    uint32_t n3  = le32(buf + 20);
    uint32_t n4  = le32(buf + 24);
    if (gw > 1024u || gh > 1024u || n1 > 4096u || n2 > 4096u || n3 > 4096u || n4 > 4096u) {
        free(buf);
        return -1;
    }
    size_t off = (ver >= 7u) ? 32u : 28u;
    float yoff = (ver >= 7u) ? lef32(buf + 28) : 0.0f;
    if (!isfinite(yoff)) yoff = 0.0f;

    m->version = (int)ver;
    m->grid_w = (int)(gw * 2u);
    m->grid_h = (int)(gh * 2u);
    m->y_offset = yoff;
    snprintf(m->map_name, sizeof(m->map_name), "%.63s", strip_path(filename));

    /* Section 1: n1 objects (stride 0x410) */
    for (uint32_t i = 0; i < n1 && off <= sz && sz - off >= 0x410u; i++, off += 0x410u) {
        const uint8_t *p = buf + off;
        char xname[65];
        memcpy(xname, p, 64);
        xname[64] = 0;
        const char *bn = strip_path(xname);
        if (m->obj_count >= AI6_3DM_MAX_OBJS) continue;

        /* Skip toon outline/light proxy meshes for crisp textured walls */
        int is_tone = (strstr(bn, "_tone") != NULL || strstr(bn, "_light") != NULL);
        Ai63dObj *o = &m->objs[m->obj_count];
        memset(o, 0, sizeof(*o));
        snprintf(o->mesh_name, sizeof(o->mesh_name), "%.63s", bn);
        o->pos[0] = lef32(p + 0x400);
        o->pos[1] = lef32(p + 0x404);
        o->pos[2] = lef32(p + 0x408);
        o->rot_y  = lef32(p + 0x40c);
        if (!isfinite(o->pos[0])) o->pos[0] = 0.0f;
        if (!isfinite(o->pos[1])) o->pos[1] = 0.0f;
        if (!isfinite(o->pos[2])) o->pos[2] = 0.0f;
        if (!isfinite(o->rot_y))  o->rot_y  = 0.0f;
        o->visible = !is_tone;
        o->is_tone = is_tone;

        if (!is_tone) {
            const Ai6XMesh *shared = find_existing_xmesh(m, bn);
            if (shared) {
                o->mesh = *shared;
                o->mesh_shared = 1;
                m->obj_count++;
            } else {
                uint8_t *xd = NULL;
                size_t xsz = 0;
                if (ai6_arc_read_name(data_arc, zip_overlay, bn, &xd, &xsz) == 0) {
                    if (ai6_xmesh_parse(bn, xd, xsz, &o->mesh) == 0) {
                        bind_mesh_textures(m, &o->mesh, layer_arc, zip_overlay);
                        m->obj_count++;
                    }
                    free(xd);
                }
            }
        }
    }

    /* Section 2: n2 lights (stride 0x10c) */
    {
        size_t sec2 = (size_t)n2 * 0x10cu;
        if (off > sz || sec2 > sz - off) off = sz;
        else off += sec2;
    }

    /* Section 3: n3 events (stride 0x124) */
    for (uint32_t i = 0; i < n3 && off <= sz && sz - off >= 0x124u; i++, off += 0x124u) {
        if (m->event_count >= AI6_3DM_MAX_EVENTS) continue;
        const uint8_t *p = buf + off;
        Ai63dEvent *ev = &m->events[m->event_count++];
        memset(ev, 0, sizeof(*ev));
        ev->event_id = le32(p + 0);
        float fx0 = lef32(p + 4);
        float fz0 = lef32(p + 12);
        float fx1 = lef32(p + 16);
        float fz1 = lef32(p + 24);
        float fyv = lef32(p + 28);
        ev->x0 = (isfinite(fx0) && fx0 >= -1000000.0f && fx0 <= 1000000.0f) ? (int)floorf(fx0) : 0;
        ev->z0 = (isfinite(fz0) && fz0 >= -1000000.0f && fz0 <= 1000000.0f) ? (int)floorf(fz0) : 0;
        ev->x1 = (isfinite(fx1) && fx1 >= -1000000.0f && fx1 <= 1000000.0f) ? (int)floorf(fx1) : 0;
        ev->z1 = (isfinite(fz1) && fz1 >= -1000000.0f && fz1 <= 1000000.0f) ? (int)floorf(fz1) : 0;
        ev->y_val = isfinite(fyv) ? fyv : 0.0f;
        ev->dir_flag = p[0x20];
        ev->enabled = 1;
        memcpy(ev->label, p + 0x24, 63);
        ev->label[63] = 0;
    }

    /* Section 4: n4 background architecture .x meshes (stride 0x40) */
    for (uint32_t i = 0; i < n4 && off <= sz && sz - off >= 0x40u; i++, off += 0x40u) {
        char xname[65];
        memcpy(xname, buf + off, 64);
        xname[64] = 0;
        const char *bn = strip_path(xname);
        if (strstr(bn, "_tone") != NULL) continue; /* skip silhouette pass */
        if (m->bg_count >= AI6_3DM_MAX_BGMESH) continue;

        Ai63dObj *o = &m->bg_meshes[m->bg_count];
        memset(o, 0, sizeof(*o));
        snprintf(o->mesh_name, sizeof(o->mesh_name), "%.63s", bn);
        o->visible = 1;
        const Ai6XMesh *shared = find_existing_xmesh(m, bn);
        if (shared) {
            o->mesh = *shared;
            o->mesh_shared = 1;
            m->bg_count++;
        } else {
            uint8_t *xd = NULL;
            size_t xsz = 0;
            if (ai6_arc_read_name(data_arc, zip_overlay, bn, &xd, &xsz) == 0) {
                if (ai6_xmesh_parse(bn, xd, xsz, &o->mesh) == 0) {
                    bind_mesh_textures(m, &o->mesh, layer_arc, zip_overlay);
                    m->bg_count++;
                }
                free(xd);
            }
        }
    }

    /* Tail: walk_grid (grid_w * grid_h bytes: 0=walkable, !=0=wall/blocked) */
    size_t cells = (size_t)m->grid_w * (size_t)m->grid_h;
    m->walk_grid = (uint8_t *)calloc(cells ? cells : 1u, 1);
    m->visited   = (uint8_t *)calloc(cells ? cells : 1u, 1);
    if (!m->walk_grid || !m->visited) {
        free(buf);
        ai6_3dmap_unload(m);
        return -1;
    }
    if (cells > 0 && off <= sz && cells <= sz - off) {
        memcpy(m->walk_grid, buf + off, cells);
    } else if (cells > 0) {
        memset(m->walk_grid, 0, cells);
    }
    free(buf);

    m->override_count = 0;
    m->zbuf = NULL;
    m->zbuf_w = 0;
    m->zbuf_h = 0;
    m->loaded = 1;
    m->last_event_id = 0xFFFF;
    invalidate_3d_cache(m);
    return 0;
}

static void mark_visited(Ai63dMap *m, int tx, int tz) {
    if (!m->visited) return;
    for (int dz = -1; dz <= 1; dz++) {
        for (int dx = -1; dx <= 1; dx++) {
            int x = tx + dx, z = tz + dz;
            if (x >= 0 && x < m->grid_w && z >= 0 && z < m->grid_h) {
                m->visited[z * m->grid_w + x] = 1;
            }
        }
    }
}

static float tile_floor_y(const Ai63dMap *m, int tx, int tz) {
    if (!m) return 0.0f;
    /* Biniku multi-floor maps (floor02*.3dm) contain 2F (tx >= 5), the L-shaped
     * 16-step staircase from (5,1) -> corner (2,1) -> (2,6) matching AI6WIN.exe
     * STAIR_POS (0x4e3da0/0x4e40e0), and the 3F attic (tx <= 4 && tz >= 6). */
    if (strncasecmp(m->map_name, "floor02", 7) == 0) {
        if (tx >= 5) {
            if (m->has_script_floor_y && m->script_floor_y >= 2.0f && m->script_floor_y <= 4.0f) {
                return m->script_floor_y;
            }
            return 3.00f; /* cam_y = 4.50f (STAIR_POS[0].y) */
        }
        if (tz >= 6) {
            return 5.95f; /* cam_y = 7.45f (STAIR_POS[15].y, 3F attic centered inside mesh y=6.20..8.23) */
        }
        /* 2F -> 3F L-shaped staircase */
        if (tz <= 1) {
            if (tx == 4) return 3.40f; /* cam_y = 4.90f */
            if (tx == 3) return 3.70f; /* cam_y = 5.20f */
            return 4.00f;              /* (2,1) corner landing: cam_y = 5.50f (STAIR_POS[5].y) */
        }
        if (tz == 2) return 4.35f;     /* cam_y = 5.85f */
        if (tz == 3) return 4.75f;     /* cam_y = 6.25f */
        if (tz == 4) return 5.20f;     /* cam_y = 6.70f */
        return 5.70f;                  /* (2,5): cam_y = 7.20f */
    }
    /* Single-floor maps: respect cmd 9 explicit floor height if set */
    if (m->has_script_floor_y) {
        return m->script_floor_y;
    }
    /* AI6WIN.exe 0x45a33e populates tile event slots in reverse order (last event wins) */
    for (int i = m->event_count - 1; i >= 0; i--) {
        const Ai63dEvent *e = &m->events[i];
        if (tx >= e->x0 && tx < e->x1 && tz >= e->z0 && tz < e->z1 &&
            isfinite(e->y_val) && fabsf(e->y_val) > 0.01f) {
            return -e->y_val;
        }
    }
    return -m->y_offset;
}

void ai6_3dmap_set_floor_y(Ai63dMap *m, float floor_y) {
    if (!m || !isfinite(floor_y)) return;
    m->script_floor_y = floor_y;
    m->has_script_floor_y = 1;
    float fy = tile_floor_y(m, m->tile_x, m->tile_z);
    m->cam_y = m->target_y = fy + 1.5f;
    invalidate_3d_cache(m);
}

void ai6_3dmap_set_pitch(Ai63dMap *m, float pitch_deg) {
    if (!m || !isfinite(pitch_deg)) return;
    if (pitch_deg < -45.0f) pitch_deg = -45.0f;
    if (pitch_deg > 45.0f) pitch_deg = 45.0f;
    m->cam_pitch = pitch_deg;
    invalidate_3d_cache(m);
}

void ai6_3dmap_set_pos(Ai63dMap *m, int tx, int tz, int dir) {
    if (!m) return;
    if (tx >= 0) m->tile_x = tx;
    if (tz >= 0) m->tile_z = tz;
    if (dir >= 0) m->dir = dir & 3;
    m->cam_x = m->target_x = (float)m->tile_x + 0.5f;
    m->cam_y = m->target_y = tile_floor_y(m, m->tile_x, m->tile_z) + 1.5f;
    m->cam_z = m->target_z = (float)m->tile_z + 0.5f;
    m->cam_yaw = m->target_yaw = dir_to_yaw(m->dir);
    m->cam_pitch = 0.0f;
    m->moving = 0;
    mark_visited(m, m->tile_x, m->tile_z);
    /* Seed current event so spawning directly inside an event doesn't immediately re-trigger.
     * Reverse order matches AI6WIN.exe 0x45a33e (higher-index overlapping event takes priority). */
    m->last_event_id = 0xFFFF;
    for (int i = m->event_count - 1; i >= 0; i--) {
        const Ai63dEvent *e = &m->events[i];
        if (!e->enabled) continue;
        if (m->tile_x >= e->x0 && m->tile_x < e->x1 && m->tile_z >= e->z0 && m->tile_z < e->z1) {
            m->last_event_id = (int)e->event_id;
            break;
        }
    }
    invalidate_3d_cache(m);
}

void ai6_3dmap_set_dir(Ai63dMap *m, int dir) {
    if (!m) return;
    m->dir = dir & 3;
    m->cam_yaw = m->target_yaw = dir_to_yaw(m->dir);
    invalidate_3d_cache(m);
}

void ai6_3dmap_set_tile_walkable(Ai63dMap *m, int tx, int tz, int blocked) {
    if (!m || !m->walk_grid) return;
    if (tx >= 0 && tx < m->grid_w && tz >= 0 && tz < m->grid_h) {
        uint8_t val = blocked ? 1u : 0u;
        m->walk_grid[(size_t)tz * (size_t)m->grid_w + (size_t)tx] = val;
        invalidate_3d_cache(m);
        for (int i = 0; i < m->override_count; i++) {
            if (m->overrides[i].tx == (int16_t)tx && m->overrides[i].tz == (int16_t)tz) {
                m->overrides[i].val = val;
                return;
            }
        }
        if (m->override_count < AI6_3DM_MAX_OVERRIDES) {
            m->overrides[m->override_count].tx = (int16_t)tx;
            m->overrides[m->override_count].tz = (int16_t)tz;
            m->overrides[m->override_count].val = val;
            m->override_count++;
        }
    }
}

int ai6_3dmap_can_walk(const Ai63dMap *m, int tx, int tz) {
    if (!m || !m->walk_grid) return 0;
    if (tx < 0 || tx >= m->grid_w || tz < 0 || tz >= m->grid_h) return 0;
    return (m->walk_grid[(size_t)tz * (size_t)m->grid_w + (size_t)tx] == 0);
}

int ai6_3dmap_query_tile_event(const Ai63dMap *m) {
    if (!m || !m->loaded) return -1;
    /* AI6WIN.exe 0x45a33e iterates the .3dm event table backwards (n3-1..0), so higher-index
     * overlapping events (e.g. floor02g.3dm ev[18] id=23 over ev[17] id=22 at (6,8)) win slot 0. */
    for (int i = m->event_count - 1; i >= 0; i--) {
        const Ai63dEvent *e = &m->events[i];
        if (!e->enabled) continue;
        if (m->tile_x >= e->x0 && m->tile_x < e->x1 && m->tile_z >= e->z0 && m->tile_z < e->z1) {
            return (int)e->event_id;
        }
    }
    return -1;
}

int ai6_3dmap_check_event(Ai63dMap *m) {
    if (!m || !m->loaded) return 0xFFFF;
    for (int i = m->event_count - 1; i >= 0; i--) {
        const Ai63dEvent *e = &m->events[i];
        if (!e->enabled) continue;
        if (m->tile_x >= e->x0 && m->tile_x < e->x1 && m->tile_z >= e->z0 && m->tile_z < e->z1) {
            if ((int)e->event_id != m->last_event_id) {
                m->last_event_id = (int)e->event_id;
                return (int)e->event_id;
            }
            return 0xFFFF;
        }
    }
    m->last_event_id = 0xFFFF;
    return 0xFFFF;
}

int ai6_3dmap_action(Ai63dMap *m, int action) {
    if (!m || !m->loaded) return 0;
    if (action == 0 || action == 1) {
        int dx = 0, dz = 0;
        dir_to_delta(m->dir, &dx, &dz);
        if (action == 1) { dx = -dx; dz = -dz; }
        int nx = m->tile_x + dx;
        int nz = m->tile_z + dz;
        if (ai6_3dmap_can_walk(m, nx, nz)) {
            m->tile_x = nx;
            m->tile_z = nz;
            m->target_x = (float)nx + 0.5f;
            m->target_y = tile_floor_y(m, nx, nz) + 1.5f;
            m->target_z = (float)nz + 0.5f;
            m->moving = 1;
            mark_visited(m, nx, nz);
            return 1;
        }
        return 0;
    } else if (action == 2) {
        /* Turn left: -90 deg CCW (dir: 0->3->2->1->0).
         * AI6WIN.exe 0x402dbb resets last_event_id = 0xFFFF so directional door/stair events fire on turn. */
        m->dir = (m->dir + 3) & 3;
        m->target_yaw -= 90.0f;
        m->last_event_id = 0xFFFF;
        m->moving = 1;
        return 1;
    } else if (action == 3) {
        /* Turn right: +90 deg CW (dir: 0->1->2->3->0).
         * AI6WIN.exe 0x402bdb resets last_event_id = 0xFFFF so directional door/stair events fire on turn. */
        m->dir = (m->dir + 1) & 3;
        m->target_yaw += 90.0f;
        m->last_event_id = 0xFFFF;
        m->moving = 1;
        return 1;
    }
    return 0;
}

void ai6_3dmap_snap_anim(Ai63dMap *m) {
    if (!m) return;
    m->cam_x = m->target_x;
    m->cam_y = m->target_y;
    m->cam_z = m->target_z;
    m->cam_yaw = dir_to_yaw(m->dir);
    m->target_yaw = m->cam_yaw;
    m->moving = 0;
    invalidate_3d_cache(m);
}

void ai6_3dmap_step_anim(Ai63dMap *m, float dt_sec) {
    if (!m || !m->moving) return;
    float alpha = dt_sec * 12.0f;
    if (alpha > 1.0f) alpha = 1.0f;
    m->cam_x += (m->target_x - m->cam_x) * alpha;
    m->cam_y += (m->target_y - m->cam_y) * alpha;
    m->cam_z += (m->target_z - m->cam_z) * alpha;
    m->cam_yaw += (m->target_yaw - m->cam_yaw) * alpha;
    if (fabsf(m->target_x - m->cam_x) < 0.01f &&
        fabsf(m->target_y - m->cam_y) < 0.01f &&
        fabsf(m->target_z - m->cam_z) < 0.01f &&
        fabsf(m->target_yaw - m->cam_yaw) < 0.5f) {
        m->cam_x = m->target_x;
        m->cam_y = m->target_y;
        m->cam_z = m->target_z;
        m->cam_yaw = dir_to_yaw(m->dir);
        m->target_yaw = m->cam_yaw;
        m->moving = 0;
    }
}

/* ---- Perspective-Correct Textured Z-Buffered 3D Software Rasterizer ---- */

typedef struct {
    float x, y, z; /* view-space or projected screen x, y, inv_z */
    float u, v;    /* u*inv_z, v*inv_z after projection */
    float shade;
} ClipVert;

static ClipVert lerp_v(const ClipVert *a, const ClipVert *b, float t) {
    ClipVert r;
    r.x = a->x + (b->x - a->x) * t;
    r.y = a->y + (b->y - a->y) * t;
    r.z = a->z + (b->z - a->z) * t;
    r.u = a->u + (b->u - a->u) * t;
    r.v = a->v + (b->v - a->v) * t;
    r.shade = a->shade + (b->shade - a->shade) * t;
    return r;
}

static void raster_tri(Ai6Image *dst, float *zbuf, const ClipVert *p0, const ClipVert *p1, const ClipVert *p2,
                       const Ai6Image *tex, float mr, float mg, float mb) {
    const int W = dst->w, H = dst->h;
    /* Backface / degenerate check (screen-space signed area) */
    float area = (p1->x - p0->x) * (p2->y - p0->y) - (p2->x - p0->x) * (p1->y - p0->y);
    if (fabsf(area) < 0.5f) return;
    /* Ensure counter-clockwise orientation in screen coords for edge functions */
    const ClipVert *v0 = p0, *v1 = p1, *v2 = p2;
    if (area < 0.0f) { v1 = p2; v2 = p1; area = -area; }
    float inv_area = 1.0f / area;

    float fminx = fminf(v0->x, fminf(v1->x, v2->x));
    float fmaxx = fmaxf(v0->x, fmaxf(v1->x, v2->x));
    float fminy = fminf(v0->y, fminf(v1->y, v2->y));
    float fmaxy = fmaxf(v0->y, fmaxf(v1->y, v2->y));
    if (!isfinite(fminx) || !isfinite(fmaxx) || !isfinite(fminy) || !isfinite(fmaxy)) return;
    if (fmaxx < 0.0f || fmaxy < 0.0f || fminx >= (float)W || fminy >= (float)H) return;
    int minx = (fminx <= 0.0f) ? 0 : (int)floorf(fminx);
    int maxx = (fmaxx >= (float)(W - 1)) ? (W - 1) : (int)ceilf(fmaxx);
    int miny = (fminy <= 0.0f) ? 0 : (int)floorf(fminy);
    int maxy = (fmaxy >= (float)(H - 1)) ? (H - 1) : (int)ceilf(fmaxy);
    if (minx > maxx || miny > maxy) return;

    float dx12 = v2->x - v1->x, dy12 = v2->y - v1->y;
    float dx20 = v0->x - v2->x, dy20 = v0->y - v2->y;
    float dx01 = v1->x - v0->x, dy01 = v1->y - v0->y;

    int tw = tex ? tex->w : 0;
    int th = tex ? tex->h : 0;
    const uint8_t *tpx = tex ? tex->bgra : NULL;

    for (int y = miny; y <= maxy; y++) {
        float py = (float)y + 0.5f;
        float px0 = (float)minx + 0.5f;
        float w0 = (py - v1->y) * dx12 - (px0 - v1->x) * dy12;
        float w1 = (py - v2->y) * dx20 - (px0 - v2->x) * dy20;
        float w2 = (py - v0->y) * dx01 - (px0 - v0->x) * dy01;

        size_t row_off = (size_t)y * (size_t)W;
        for (int x = minx; x <= maxx; x++, w0 -= dy12, w1 -= dy20, w2 -= dy01) {
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;
            float b0 = w0 * inv_area;
            float b1 = w1 * inv_area;
            float b2 = w2 * inv_area;

            float inv_z = b0 * v0->z + b1 * v1->z + b2 * v2->z; /* z stores 1/z_view */
            size_t idx = row_off + (size_t)x;
            if (inv_z <= zbuf[idx]) continue; /* larger 1/z = closer */

            float z = 1.0f / inv_z;
            float sh = (b0 * v0->shade + b1 * v1->shade + b2 * v2->shade);
            /* Subtle distance fog for mansion atmosphere */
            float fog = 1.0f - fminf(fmaxf((z - 8.0f) / 36.0f, 0.0f), 0.72f);
            sh *= fog;

            uint8_t cr, cg, cb;
            uint8_t ca = 255;
            if (tpx && tw > 0 && th > 0) {
                float u = (b0 * v0->u + b1 * v1->u + b2 * v2->u) * z;
                float v = (b0 * v0->v + b1 * v1->v + b2 * v2->v) * z;
                u = u - floorf(u);
                v = v - floorf(v);
                int tx = (int)(u * (float)tw);
                int ty = (int)(v * (float)th);
                if (tx < 0) tx = 0; else if (tx >= tw) tx = tw - 1;
                if (ty < 0) ty = 0; else if (ty >= th) ty = th - 1;
                const uint8_t *sp = tpx + ((size_t)ty * (size_t)tw + (size_t)tx) * 4u;
                ca = sp[3];
                if (ca == 0) continue;
                cb = (uint8_t)fmaxf(0.0f, fminf(255.0f, sp[0] * mb * sh));
                cg = (uint8_t)fmaxf(0.0f, fminf(255.0f, sp[1] * mg * sh));
                cr = (uint8_t)fmaxf(0.0f, fminf(255.0f, sp[2] * mr * sh));
            } else {
                cb = (uint8_t)fmaxf(0.0f, fminf(255.0f, 200.0f * mb * sh));
                cg = (uint8_t)fmaxf(0.0f, fminf(255.0f, 200.0f * mg * sh));
                cr = (uint8_t)fmaxf(0.0f, fminf(255.0f, 200.0f * mr * sh));
            }

            uint8_t *dp = dst->bgra + idx * 4u;
            if (ca == 255) {
                zbuf[idx] = inv_z;
                dp[0] = cb; dp[1] = cg; dp[2] = cr; dp[3] = 255;
            } else {
                unsigned a = ca;
                unsigned inv = 255u - a;
                dp[0] = (uint8_t)((cb * a + dp[0] * inv + 127u) / 255u);
                dp[1] = (uint8_t)((cg * a + dp[1] * inv + 127u) / 255u);
                dp[2] = (uint8_t)((cr * a + dp[2] * inv + 127u) / 255u);
                dp[3] = 255;
                if (ca >= 128) zbuf[idx] = inv_z;
            }
        }
    }
}

static void render_mesh(const Ai63dMap *m, const Ai63dObj *obj, Ai6Image *dst,
                        float cos_y, float sin_y, float cos_p, float sin_p,
                        float fx, float fy, float cx, float cy) {
    const Ai6XMesh *mesh = &obj->mesh;
    if (!obj->visible || mesh->tri_count == 0) return;

    float ox = obj->pos[0], oy = obj->pos[1], oz = obj->pos[2];
    float orad = obj->rot_y * (float)(M_PI / 180.0);
    float ocos = cosf(orad), osin = sinf(orad);
    int has_rot = (fabsf(obj->rot_y) > 0.01f);

    /* Quick bounding-sphere distance/behind-camera cull */
    float lmidx = 0.5f * (mesh->bmin[0] + mesh->bmax[0]);
    float lmidy = 0.5f * (mesh->bmin[1] + mesh->bmax[1]);
    float lmidz = 0.5f * (mesh->bmin[2] + mesh->bmax[2]);
    if (has_rot) {
        float rx = lmidx * ocos + lmidz * osin;
        float rz = -lmidx * osin + lmidz * ocos;
        lmidx = rx;
        lmidz = rz;
    }
    float midx = lmidx + ox - m->cam_x;
    float midy = lmidy + oy - m->cam_y;
    float midz = lmidz + oz - m->cam_z;
    float rad = 0.5f * sqrtf((mesh->bmax[0] - mesh->bmin[0]) * (mesh->bmax[0] - mesh->bmin[0]) +
                             (mesh->bmax[1] - mesh->bmin[1]) * (mesh->bmax[1] - mesh->bmin[1]) +
                             (mesh->bmax[2] - mesh->bmin[2]) * (mesh->bmax[2] - mesh->bmin[2]));
    float cam_mid_z0 = midx * sin_y + midz * cos_y;
    float cam_mid_z = midy * sin_p + cam_mid_z0 * cos_p;
    if (cam_mid_z + rad < 0.1f) return;

    /* Ambient/tint by time of day */
    char tod = light_mode_suffix(m->light_mode);
    float amb = (tod == 'n') ? 0.44f : (tod == 'e') ? 0.56f : (tod == 'm') ? 0.54f : (tod == 's') ? 0.50f : 0.64f;
    float tr  = (tod == 'e') ? 1.04f : (tod == 'n') ? 0.84f : (tod == 'm') ? 0.94f : (tod == 's') ? 0.90f : 1.0f;
    float tg  = (tod == 'e') ? 0.90f : (tod == 'n') ? 0.88f : (tod == 'm') ? 0.95f : (tod == 's') ? 0.92f : 1.0f;
    float tb  = (tod == 'e') ? 0.80f : (tod == 'n') ? 1.02f : (tod == 'm') ? 1.04f : (tod == 's') ? 1.02f : 1.0f;

    const float znear = 0.15f;

    for (uint32_t ti = 0; ti < mesh->tri_count; ti++) {
        const Ai6XTri *t = &mesh->tris[ti];
        const Ai6XVertex *sv[3] = { &mesh->verts[t->i0], &mesh->verts[t->i1], &mesh->verts[t->i2] };
        ClipVert cv[3];
        int inside = 0;
        for (int k = 0; k < 3; k++) {
            float wx = sv[k]->x, wy = sv[k]->y, wz = sv[k]->z;
            if (has_rot) {
                float rx = wx * ocos + wz * osin;
                float rz = -wx * osin + wz * ocos;
                wx = rx; wz = rz;
            }
            wx += ox - m->cam_x;
            wy += oy - m->cam_y;
            wz += oz - m->cam_z;
            /* Left-handed view transform with yaw (Y) then pitch (X) */
            float vx  = wx * cos_y - wz * sin_y;
            float vy0 = wy;
            float vz0 = wx * sin_y + wz * cos_y;
            float vy  = vy0 * cos_p - vz0 * sin_p;
            float vz  = vy0 * sin_p + vz0 * cos_p;
            cv[k].x = vx; cv[k].y = vy; cv[k].z = vz;
            cv[k].u = sv[k]->u; cv[k].v = sv[k]->v;
            /* Soft directional + hemisphere lighting */
            float ndl = sv[k]->nx * 0.35f + sv[k]->ny * 0.80f + sv[k]->nz * 0.45f;
            if (ndl < 0.0f) ndl = -ndl * 0.25f;
            cv[k].shade = amb + (1.0f - amb) * fminf(1.0f, ndl);
            if (vz >= znear) inside++;
        }
        if (inside == 0) continue;

        /* Clip triangle against z = znear */
        ClipVert poly[4];
        int pcnt = 0;
        for (int k = 0; k < 3; k++) {
            const ClipVert *a = &cv[k];
            const ClipVert *b = &cv[(k + 1) % 3];
            int ia = (a->z >= znear);
            int ib = (b->z >= znear);
            if (ia) poly[pcnt++] = *a;
            if (ia != ib) {
                float frac = (znear - a->z) / (b->z - a->z);
                poly[pcnt++] = lerp_v(a, b, frac);
            }
        }
        if (pcnt < 3) continue;

        /* Project to 800x600 screen */
        for (int k = 0; k < pcnt; k++) {
            float inv_z = 1.0f / poly[k].z;
            poly[k].x = cx + poly[k].x * fx * inv_z;
            poly[k].y = cy - poly[k].y * fy * inv_z;
            poly[k].z = inv_z;
            poly[k].u *= inv_z;
            poly[k].v *= inv_z;
        }

        const Ai6Image *tex = NULL;
        float mr = tr, mg = tg, mb_c = tb;
        if (t->mat >= 0 && (uint32_t)t->mat < mesh->mat_count) {
            const Ai6XMaterial *mt = &mesh->mats[t->mat];
            mr *= mt->diffuse[0];
            mg *= mt->diffuse[1];
            mb_c *= mt->diffuse[2];
            if (mt->tex_idx >= 0 && mt->tex_idx < m->tex_count) {
                tex = &m->textures[mt->tex_idx].img;
            }
        }

        raster_tri(dst, m->zbuf, &poly[0], &poly[1], &poly[2], tex, mr, mg, mb_c);
        if (pcnt == 4) {
            raster_tri(dst, m->zbuf, &poly[0], &poly[2], &poly[3], tex, mr, mg, mb_c);
        }
    }
}

static void draw_rect_alpha(Ai6Image *dst, int x, int y, int w, int h,
                            uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (!dst || !dst->bgra || w <= 0 || h <= 0 || a == 0) return;
    int64_t x0 = (x < 0) ? 0 : (int64_t)x;
    int64_t y0 = (y < 0) ? 0 : (int64_t)y;
    int64_t x1 = (int64_t)x + (int64_t)w;
    int64_t y1 = (int64_t)y + (int64_t)h;
    if (x1 > (int64_t)dst->w) x1 = (int64_t)dst->w;
    if (y1 > (int64_t)dst->h) y1 = (int64_t)dst->h;
    if (x0 >= x1 || y0 >= y1) return;
    for (int py = (int)y0; py < (int)y1; py++) {
        uint8_t *dp = dst->bgra + ((size_t)py * (size_t)dst->w + (size_t)x0) * 4u;
        unsigned inv = 255u - a;
        for (int px = (int)x0; px < (int)x1; px++, dp += 4) {
            dp[0] = (uint8_t)((b * a + dp[0] * inv + 127u) / 255u);
            dp[1] = (uint8_t)((g * a + dp[1] * inv + 127u) / 255u);
            dp[2] = (uint8_t)((r * a + dp[2] * inv + 127u) / 255u);
            dp[3] = 255;
        }
    }
}

void ai6_3dmap_render(Ai63dMap *m, Ai6Image *dst, Ai6Font *font, Ai6Encoding enc) {
    if (!m || !m->loaded || !dst || !dst->bgra || dst->w <= 0 || dst->h <= 0) return;

    int has_font = (font != NULL);
    if (!m->moving && m->fb_cache_valid && m->fb_cache.bgra &&
        m->fb_cache_w == dst->w && m->fb_cache_h == dst->h &&
        m->fb_cache_gen == m->state_gen &&
        m->fb_cache_has_font == has_font && m->fb_cache_enc == enc &&
        m->fb_cache_tile_x == m->tile_x && m->fb_cache_tile_z == m->tile_z &&
        m->fb_cache_dir == m->dir &&
        m->fb_cache_show_minimap == m->show_minimap &&
        m->fb_cache_light_mode == m->light_mode &&
        m->fb_cache_alt_tex == m->alt_tex &&
        m->fb_cache_cam_x == m->cam_x && m->fb_cache_cam_y == m->cam_y &&
        m->fb_cache_cam_z == m->cam_z && m->fb_cache_cam_yaw == m->cam_yaw &&
        m->fb_cache_cam_pitch == m->cam_pitch) {
        memcpy(dst->bgra, m->fb_cache.bgra, (size_t)dst->w * (size_t)dst->h * 4u);
        return;
    }

    if (!m->zbuf || m->zbuf_w != dst->w || m->zbuf_h != dst->h) {
        size_t need = (size_t)dst->w * (size_t)dst->h;
        float *nz = (float *)malloc(need * sizeof(float));
        if (!nz) return;
        free(m->zbuf);
        m->zbuf = nz;
        m->zbuf_w = dst->w;
        m->zbuf_h = dst->h;
    }
    /* Clear background sky/ceiling gradient & Z-buffer */
    char tod = light_mode_suffix(m->light_mode);
    for (int y = 0; y < dst->h; y++) {
        uint8_t r, g, b;
        if (tod == 'n') { r = 12; g = 14; b = 26; }
        else if (tod == 'e') { r = 56; g = 32; b = 28; }
        else if (tod == 'm') { r = 24; g = 30; b = 46; }
        else if (tod == 's') { r = 20; g = 22; b = 36; }
        else { r = (uint8_t)(28 + (y * 18) / dst->h); g = (uint8_t)(24 + (y * 14) / dst->h); b = (uint8_t)(26 + (y * 16) / dst->h); }
        uint8_t *row = dst->bgra + (size_t)y * (size_t)dst->w * 4u;
        for (int x = 0; x < dst->w; x++, row += 4) {
            row[0] = b; row[1] = g; row[2] = r; row[3] = 255;
        }
    }
    memset(m->zbuf, 0, (size_t)dst->w * (size_t)dst->h * sizeof(float));

    float yaw_rad = m->cam_yaw * (float)(M_PI / 180.0);
    float cos_y = cosf(yaw_rad);
    float sin_y = sinf(yaw_rad);
    float pitch_rad = m->cam_pitch * (float)(M_PI / 180.0);
    float cos_p = cosf(pitch_rad);
    float sin_p = sinf(pitch_rad);
    /* Vertical FOV ~52 degrees */
    float fy = (float)dst->h / (2.0f * tanf(26.0f * (float)(M_PI / 180.0)));
    float fx = fy;
    float cx = (float)dst->w * 0.5f;
    float cy = (float)dst->h * 0.5f;

    for (int i = 0; i < m->bg_count; i++) {
        render_mesh(m, &m->bg_meshes[i], dst, cos_y, sin_y, cos_p, sin_p, fx, fy, cx, cy);
    }
    for (int i = 0; i < m->obj_count; i++) {
        render_mesh(m, &m->objs[i], dst, cos_y, sin_y, cos_p, sin_p, fx, fy, cx, cy);
    }

    /* Draw translucent minimap + directional HUD in top-right corner */
    if (m->show_minimap && m->walk_grid && m->grid_w > 0 && m->grid_h > 0 &&
        m->grid_w <= 2048 && m->grid_h <= 2048) {
        int cell = 3;
        if (m->grid_w > 60 || m->grid_h > 60) cell = 2;
        if (m->grid_w > 90 || m->grid_h > 90) cell = 1;
        int64_t mw64 = (int64_t)m->grid_w * (int64_t)cell;
        int64_t mh64 = (int64_t)m->grid_h * (int64_t)cell;
        int max_mw = (dst->w > 60) ? (dst->w / 2) : dst->w;
        int max_mh = (dst->h > 60) ? (dst->h / 2) : dst->h;
        if (mw64 > 0 && mh64 > 0 && mw64 <= max_mw && mh64 <= max_mh) {
            int mw = (int)mw64;
            int mh = (int)mh64;
            int mx = dst->w - mw - 18;
            int my = 18;
            draw_rect_alpha(dst, mx - 6, my - 6, mw + 12, mh + 12, 10, 12, 18, 175);
            for (int z = 0; z < m->grid_h; z++) {
                for (int x = 0; x < m->grid_w; x++) {
                    size_t cidx = (size_t)z * (size_t)m->grid_w + (size_t)x;
                    int px = mx + x * cell;
                    int py = my + (m->grid_h - 1 - z) * cell;
                    if (m->walk_grid[cidx] != 0) {
                        /* Crisp wall / locked-door lines */
                        draw_rect_alpha(dst, px, py, cell, cell, 155, 182, 215, 235);
                    } else if (m->visited && m->visited[cidx]) {
                        /* Explored walkable corridor tint */
                        draw_rect_alpha(dst, px, py, cell, cell, 48, 60, 82, 185);
                    }
                }
            }
            /* Event markers */
            for (int i = 0; i < m->event_count; i++) {
                const Ai63dEvent *e = &m->events[i];
                if (!e->enabled) continue;
                if (e->x0 < 0 || e->x0 >= m->grid_w || e->z0 < 0 || e->z0 >= m->grid_h) continue;
                int px = mx + e->x0 * cell;
                int py = my + (m->grid_h - 1 - e->z0) * cell;
                draw_rect_alpha(dst, px, py, cell + 1, cell + 1, 255, 196, 64, 230);
            }
            /* Player dot + clear directional facing arrow/nose */
            if (m->tile_x >= 0 && m->tile_x < m->grid_w && m->tile_z >= 0 && m->tile_z < m->grid_h) {
                int ppx = mx + m->tile_x * cell;
                int ppy = my + (m->grid_h - 1 - m->tile_z) * cell;
                int ddx = 0, ddz = 0;
                dir_to_delta(m->dir, &ddx, &ddz);
                draw_rect_alpha(dst, ppx - 1, ppy - 1, cell + 2, cell + 2, 240, 75, 120, 255);
                int tip_step = cell + 1;
                int ax = ppx + ddx * tip_step;
                int ay = ppy - ddz * tip_step;
                draw_rect_alpha(dst, ax, ay, cell > 1 ? cell : 2, cell > 1 ? cell : 2, 255, 245, 120, 255);
            }
        }
    }

    /* Subtle touch-navigation arrows & current room hint */
    if (font) {
        ai6_font_set_size(font, 16);
        const char *room = NULL;
        for (int i = m->event_count - 1; i >= 0; i--) {
            const Ai63dEvent *e = &m->events[i];
            if (e->enabled && m->tile_x >= e->x0 && m->tile_x < e->x1 &&
                m->tile_z >= e->z0 && m->tile_z < e->z1 && e->label[0]) {
                room = e->label;
                break;
            }
        }
        if (!room) {
            for (int i = m->event_count - 1; i >= 0; i--) {
                const Ai63dEvent *e = &m->events[i];
                if (e->enabled && m->tile_x >= e->x0 - 1 && m->tile_x <= e->x1 &&
                    m->tile_z >= e->z0 - 1 && m->tile_z <= e->z1 && e->label[0]) {
                    room = e->label;
                    break;
                }
            }
        }
        char hud[128];
        snprintf(hud, sizeof(hud), "%s (%d, %d)", m->map_name, m->tile_x, m->tile_z);
        int hud_w = (dst->w >= 640) ? 264 : 220;
        if (hud_w > dst->w - 28) hud_w = dst->w - 28;
        draw_rect_alpha(dst, 14, 14, hud_w, 32, 10, 12, 18, 165);
        ai6_font_draw_text(font, dst, 22, 20, hud_w - 16, 20, hud, AI6_ENC_UTF8, 240, 240, 245, 1);
        if (room) {
            /* .3dm event labels live in data.arc as Shift-JIS unless explicitly translated */
            (void)enc;
            Ai6Encoding room_enc = ai6_detect_text_encoding(room, strlen(room), AI6_ENC_CP932);
            draw_rect_alpha(dst, 14, 50, hud_w, 28, 10, 12, 18, 165);
            ai6_font_draw_text(font, dst, 22, 54, hud_w - 16, 20, room, room_enc, 255, 220, 140, 1);
        }
    }

    /* Cache completed static frame so stationary 3D views avoid 60Hz full software rasterization */
    if (!m->moving && (has_font || !m->fb_cache_valid)) {
        if (!m->fb_cache.bgra || m->fb_cache.w != dst->w || m->fb_cache.h != dst->h) {
            ai6_image_alloc(&m->fb_cache, dst->w, dst->h);
        }
        if (m->fb_cache.bgra && m->fb_cache.w == dst->w && m->fb_cache.h == dst->h) {
            memcpy(m->fb_cache.bgra, dst->bgra, (size_t)dst->w * (size_t)dst->h * 4u);
            m->fb_cache_w = dst->w;
            m->fb_cache_h = dst->h;
            m->fb_cache_has_font = has_font;
            m->fb_cache_enc = enc;
            m->fb_cache_tile_x = m->tile_x;
            m->fb_cache_tile_z = m->tile_z;
            m->fb_cache_dir = m->dir;
            m->fb_cache_show_minimap = m->show_minimap;
            m->fb_cache_light_mode = m->light_mode;
            m->fb_cache_alt_tex = m->alt_tex;
            m->fb_cache_cam_x = m->cam_x;
            m->fb_cache_cam_y = m->cam_y;
            m->fb_cache_cam_z = m->cam_z;
            m->fb_cache_cam_yaw = m->cam_yaw;
            m->fb_cache_cam_pitch = m->cam_pitch;
            m->fb_cache_gen = m->state_gen;
            m->fb_cache_valid = 1;
        }
    }
}
