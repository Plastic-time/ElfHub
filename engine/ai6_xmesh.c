#include "ai6_xmesh.h"
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define AI6_XMESH_MAX_UNPACKED (64u * 1024u * 1024u)
#define AI6_XMESH_MAX_DEPTH    64
#define AI6_XMESH_MAX_ELEMS    (16u * 1024u * 1024u)

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static float lef32(const uint8_t *p) {
    uint32_t u = le32(p);
    float f;
    memcpy(&f, &u, 4);
    return f;
}

static int unpack_mszip_x(const uint8_t *data, size_t size, uint8_t **out_buf, size_t *out_len) {
    if (!data || size < 20) return -1;
    if (memcmp(data, "xof 0303bin ", 12) == 0 || memcmp(data, "xof 0302bin ", 12) == 0) {
        size_t n = size - 16;
        if (n > AI6_XMESH_MAX_UNPACKED) return -1;
        uint8_t *b = (uint8_t *)malloc(n ? n : 1u);
        if (!b) return -1;
        if (n > 0) memcpy(b, data + 16, n);
        *out_buf = b;
        *out_len = n;
        return 0;
    }
    if (memcmp(data, "xof 0303bzip0032", 16) != 0 && memcmp(data, "xof 0302bzip0032", 16) != 0) {
        return -1;
    }

    uint32_t est = le32(data + 16);
    size_t cap = 131072u;
    if (est > 65536u && est <= AI6_XMESH_MAX_UNPACKED) {
        cap = (size_t)est + 65536u;
        if (cap > AI6_XMESH_MAX_UNPACKED) cap = AI6_XMESH_MAX_UNPACKED;
    }
    uint8_t *out = (uint8_t *)malloc(cap);
    if (!out) return -1;
    size_t len = 0;

    uint8_t dict[32768];
    size_t dict_len = 0;
    size_t pos = 20;

    while (pos <= size && size - pos >= 4u) {
        uint16_t u_sz = le16(data + pos);
        uint16_t c_sz = le16(data + pos + 2);
        pos += 4u;
        if (c_sz < 2u || (size_t)c_sz > size - pos) break;
        const uint8_t *blk = data + pos;
        pos += (size_t)c_sz;
        if (blk[0] != 'C' || blk[1] != 'K') { free(out); return -1; }

        size_t need = (u_sz > 0 ? (size_t)u_sz : 32768u);
        if (len >= AI6_XMESH_MAX_UNPACKED || need > AI6_XMESH_MAX_UNPACKED - len) {
            free(out);
            return -1;
        }
        if (cap - len < need + 1024u) {
            size_t new_cap = (len + need) * 2u + 65536u;
            if (new_cap < len + need || new_cap > AI6_XMESH_MAX_UNPACKED) {
                new_cap = AI6_XMESH_MAX_UNPACKED;
            }
            if (new_cap < len + need) { free(out); return -1; }
            uint8_t *np = (uint8_t *)realloc(out, new_cap);
            if (!np) { free(out); return -1; }
            out = np;
            cap = new_cap;
        }

        z_stream zs;
        memset(&zs, 0, sizeof(zs));
        zs.next_in = (Bytef *)(blk + 2);
        zs.avail_in = (uInt)(c_sz - 2u);
        zs.next_out = out + len;
        size_t avail_out = cap - len;
        if (avail_out > (size_t)UINT_MAX) avail_out = (size_t)UINT_MAX;
        zs.avail_out = (uInt)avail_out;
        if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) { free(out); return -1; }
        if (dict_len > 0) inflateSetDictionary(&zs, dict, (uInt)dict_len);
        int rc = inflate(&zs, Z_FINISH);
        size_t got = (size_t)zs.total_out;
        inflateEnd(&zs);
        if (rc != Z_STREAM_END && rc != Z_OK && got == 0) { free(out); return -1; }
        if (got > cap - len || got > AI6_XMESH_MAX_UNPACKED - len) { free(out); return -1; }

        if (got >= 32768u) {
            memcpy(dict, out + len + got - 32768u, 32768u);
            dict_len = 32768u;
        } else if (got > 0) {
            if (dict_len + got > 32768u) {
                size_t drop = dict_len + got - 32768u;
                memmove(dict, dict + drop, dict_len - drop);
                dict_len -= drop;
            }
            memcpy(dict + dict_len, out + len, got);
            dict_len += got;
        }
        len += got;
    }

    *out_buf = out;
    *out_len = len;
    return 0;
}

typedef struct {
    const uint8_t *buf;
    size_t size;
    size_t pos;
} XReader;

static int has_bytes(const XReader *r, size_t n) {
    return r->pos <= r->size && n <= r->size - r->pos;
}

static int has_u32_array(const XReader *r, uint32_t count) {
    return r->pos <= r->size && (size_t)count <= (r->size - r->pos) / 4u;
}

static int next_tok(XReader *r, uint16_t *tok) {
    if (!has_bytes(r, 2u)) return -1;
    *tok = le16(r->buf + r->pos);
    r->pos += 2u;
    return 0;
}

static int read_u32(XReader *r, uint32_t *out) {
    if (!has_bytes(r, 4u)) return -1;
    *out = le32(r->buf + r->pos);
    r->pos += 4u;
    return 0;
}

static int read_name_str(XReader *r, char *dst, size_t cap) {
    uint32_t n = 0;
    if (read_u32(r, &n) != 0 || !has_bytes(r, (size_t)n)) return -1;
    if (dst && cap > 0) {
        size_t cp = (size_t)n < cap - 1u ? (size_t)n : cap - 1u;
        memcpy(dst, r->buf + r->pos, cp);
        dst[cp] = 0;
    }
    r->pos += (size_t)n;
    return 0;
}

static int skip_token_payload(XReader *r, uint16_t tok);

static void skip_block(XReader *r) {
    int depth = 1;
    while (depth > 0 && has_bytes(r, 2u)) {
        uint16_t tok = 0;
        if (next_tok(r, &tok) != 0) break;
        if (tok == 10) {
            depth++;
        } else if (tok == 11) {
            depth--;
        } else {
            if (skip_token_payload(r, tok) != 0) break;
        }
    }
}

static int skip_token_payload(XReader *r, uint16_t tok) {
    switch (tok) {
    case 1: { /* TOKEN_NAME */
        uint32_t n = 0;
        if (read_u32(r, &n) != 0 || !has_bytes(r, (size_t)n)) return -1;
        r->pos += (size_t)n;
        return 0;
    }
    case 2: { /* TOKEN_STRING: len + bytes + 2-byte terminator token */
        uint32_t n = 0;
        if (read_u32(r, &n) != 0 || !has_bytes(r, (size_t)n)) return -1;
        r->pos += (size_t)n;
        if (!has_bytes(r, 2u)) return -1;
        r->pos += 2u;
        return 0;
    }
    case 3: /* TOKEN_INTEGER */
        if (!has_bytes(r, 4u)) return -1;
        r->pos += 4u;
        return 0;
    case 5: /* TOKEN_GUID */
        if (!has_bytes(r, 16u)) return -1;
        r->pos += 16u;
        return 0;
    case 6: /* TOKEN_INTEGER_LIST */
    case 7: { /* TOKEN_FLOAT_LIST */
        uint32_t c = 0;
        if (read_u32(r, &c) != 0 || !has_u32_array(r, c)) return -1;
        r->pos += (size_t)c * 4u;
        return 0;
    }
    case 10: /* TOKEN_OBRACE */
        skip_block(r);
        return 0;
    default:
        /* Punctuation & type keyword tokens carry no payload */
        return 0;
    }
}

typedef struct { float m[16]; } Mat4;

static Mat4 mat4_ident(void) {
    Mat4 r;
    memset(&r, 0, sizeof(r));
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
    return r;
}

static Mat4 mat4_mul(const Mat4 *a, const Mat4 *b) {
    Mat4 r;
    for (int row = 0; row < 4; row++) {
        for (int col = 0; col < 4; col++) {
            float s = 0.0f;
            for (int k = 0; k < 4; k++) s += a->m[row * 4 + k] * b->m[k * 4 + col];
            r.m[row * 4 + col] = s;
        }
    }
    return r;
}

static void mat4_xform_pt(const Mat4 *m, float x, float y, float z, float *ox, float *oy, float *oz) {
    *ox = x * m->m[0] + y * m->m[4] + z * m->m[8]  + m->m[12];
    *oy = x * m->m[1] + y * m->m[5] + z * m->m[9]  + m->m[13];
    *oz = x * m->m[2] + y * m->m[6] + z * m->m[10] + m->m[14];
}

static void mat4_xform_dir(const Mat4 *m, float x, float y, float z, float *ox, float *oy, float *oz) {
    float rx = x * m->m[0] + y * m->m[4] + z * m->m[8];
    float ry = x * m->m[1] + y * m->m[5] + z * m->m[9];
    float rz = x * m->m[2] + y * m->m[6] + z * m->m[10];
    float l = sqrtf(rx * rx + ry * ry + rz * rz);
    if (l > 1e-6f) { rx /= l; ry /= l; rz /= l; }
    *ox = rx; *oy = ry; *oz = rz;
}

typedef struct {
    Ai6XVertex   *verts; uint32_t vc, vcap;
    Ai6XTri      *tris;  uint32_t tc, tcap;
    Ai6XMaterial *mats;  uint32_t mc, mcap;
    int oom;
} MeshBuilder;

static int mb_push_vert(MeshBuilder *mb, const Ai6XVertex *v) {
    if (mb->oom) return -1;
    if (mb->vc >= mb->vcap) {
        if (mb->vcap >= AI6_XMESH_MAX_ELEMS) { mb->oom = 1; return -1; }
        uint32_t ncap = mb->vcap ? mb->vcap * 2u : 1024u;
        if (ncap < mb->vcap || ncap > AI6_XMESH_MAX_ELEMS) ncap = AI6_XMESH_MAX_ELEMS;
        Ai6XVertex *np = (Ai6XVertex *)realloc(mb->verts, (size_t)ncap * sizeof(Ai6XVertex));
        if (!np) { mb->oom = 1; return -1; }
        mb->verts = np;
        mb->vcap = ncap;
    }
    mb->verts[mb->vc++] = *v;
    return 0;
}

static int mb_push_tri(MeshBuilder *mb, uint32_t i0, uint32_t i1, uint32_t i2, int32_t mat) {
    if (mb->oom) return -1;
    if (mb->tc >= mb->tcap) {
        if (mb->tcap >= AI6_XMESH_MAX_ELEMS) { mb->oom = 1; return -1; }
        uint32_t ncap = mb->tcap ? mb->tcap * 2u : 1024u;
        if (ncap < mb->tcap || ncap > AI6_XMESH_MAX_ELEMS) ncap = AI6_XMESH_MAX_ELEMS;
        Ai6XTri *np = (Ai6XTri *)realloc(mb->tris, (size_t)ncap * sizeof(Ai6XTri));
        if (!np) { mb->oom = 1; return -1; }
        mb->tris = np;
        mb->tcap = ncap;
    }
    Ai6XTri t = { i0, i1, i2, mat };
    mb->tris[mb->tc++] = t;
    return 0;
}

static int32_t mb_push_mat(MeshBuilder *mb, const Ai6XMaterial *m) {
    if (mb->oom) return -1;
    if (mb->mc >= mb->mcap) {
        if (mb->mcap >= 65536u) { mb->oom = 1; return -1; }
        uint32_t ncap = mb->mcap ? mb->mcap * 2u : 32u;
        if (ncap < mb->mcap || ncap > 65536u) ncap = 65536u;
        Ai6XMaterial *np = (Ai6XMaterial *)realloc(mb->mats, (size_t)ncap * sizeof(Ai6XMaterial));
        if (!np) { mb->oom = 1; return -1; }
        mb->mats = np;
        mb->mcap = ncap;
    }
    mb->mats[mb->mc] = *m;
    return (int32_t)(mb->mc++);
}

/* Helpers to read sequential integer/float arrays across one or more INT_LIST/FLOAT_LIST tokens */
typedef struct {
    uint32_t *ints; uint32_t ic, icap;
    float    *flts; uint32_t fc, fcap;
    int oom;
} TokenStream;

static void ts_free(TokenStream *ts) { free(ts->ints); free(ts->flts); memset(ts, 0, sizeof(*ts)); }

static int ts_add_ints(TokenStream *ts, const uint8_t *p, uint32_t c) {
    if (ts->oom) return -1;
    if (c == 0) return 0;
    if ((size_t)c > (size_t)AI6_XMESH_MAX_ELEMS || (size_t)ts->ic > (size_t)AI6_XMESH_MAX_ELEMS - (size_t)c) {
        ts->oom = 1;
        return -1;
    }
    size_t need = (size_t)ts->ic + (size_t)c;
    if (need > (size_t)ts->icap) {
        size_t ncap = need * 2u + 64u;
        if (ncap < need || ncap > (size_t)AI6_XMESH_MAX_ELEMS) ncap = (size_t)AI6_XMESH_MAX_ELEMS;
        uint32_t *np = (uint32_t *)realloc(ts->ints, ncap * sizeof(uint32_t));
        if (!np) { ts->oom = 1; return -1; }
        ts->ints = np;
        ts->icap = (uint32_t)ncap;
    }
    for (uint32_t i = 0; i < c; i++) ts->ints[ts->ic++] = le32(p + (size_t)i * 4u);
    return 0;
}

static int ts_add_flts(TokenStream *ts, const uint8_t *p, uint32_t c) {
    if (ts->oom) return -1;
    if (c == 0) return 0;
    if ((size_t)c > (size_t)AI6_XMESH_MAX_ELEMS || (size_t)ts->fc > (size_t)AI6_XMESH_MAX_ELEMS - (size_t)c) {
        ts->oom = 1;
        return -1;
    }
    size_t need = (size_t)ts->fc + (size_t)c;
    if (need > (size_t)ts->fcap) {
        size_t ncap = need * 2u + 64u;
        if (ncap < need || ncap > (size_t)AI6_XMESH_MAX_ELEMS) ncap = (size_t)AI6_XMESH_MAX_ELEMS;
        float *np = (float *)realloc(ts->flts, ncap * sizeof(float));
        if (!np) { ts->oom = 1; return -1; }
        ts->flts = np;
        ts->fcap = (uint32_t)ncap;
    }
    for (uint32_t i = 0; i < c; i++) ts->flts[ts->fc++] = lef32(p + (size_t)i * 4u);
    return 0;
}

static void parse_material_block(XReader *r, MeshBuilder *mb) {
    Ai6XMaterial mat;
    memset(&mat, 0, sizeof(mat));
    mat.diffuse[0] = mat.diffuse[1] = mat.diffuse[2] = mat.diffuse[3] = 1.0f;
    mat.tex_idx = -1;

    TokenStream ts = {0};
    char last[128] = "";
    while (has_bytes(r, 2u) && !mb->oom) {
        uint16_t tok = 0;
        if (next_tok(r, &tok) != 0) break;
        if (tok == 11) break; /* } */
        else if (tok == 1) {
            char nm[128];
            if (read_name_str(r, nm, sizeof(nm)) != 0) break;
            if (!last[0]) snprintf(last, sizeof(last), "%s", nm);
        } else if (tok == 7) {
            uint32_t c = 0;
            if (read_u32(r, &c) != 0 || !has_u32_array(r, c)) break;
            if (ts_add_flts(&ts, r->buf + r->pos, c) != 0) { mb->oom = 1; break; }
            r->pos += (size_t)c * 4u;
        } else if (tok == 10) {
            if (strcmp(last, "TextureFilename") == 0) {
                while (has_bytes(r, 2u)) {
                    uint16_t t2 = 0;
                    if (next_tok(r, &t2) != 0 || t2 == 11) break;
                    if (t2 == 2) {
                        if (read_name_str(r, mat.tex_name, sizeof(mat.tex_name)) != 0) break;
                        if (!has_bytes(r, 2u)) break;
                        r->pos += 2u;
                    } else {
                        if (skip_token_payload(r, t2) != 0) break;
                    }
                }
            } else {
                skip_block(r);
            }
            last[0] = 0;
        } else {
            if (skip_token_payload(r, tok) != 0) break;
        }
    }
    if (ts.fc >= 4) {
        mat.diffuse[0] = ts.flts[0]; mat.diffuse[1] = ts.flts[1];
        mat.diffuse[2] = ts.flts[2]; mat.diffuse[3] = ts.flts[3];
    }
    if (ts.fc >= 11) {
        mat.emissive[0] = ts.flts[8]; mat.emissive[1] = ts.flts[9]; mat.emissive[2] = ts.flts[10];
    }
    ts_free(&ts);
    mb_push_mat(mb, &mat);
}

static void parse_mesh_block(XReader *r, const Mat4 *xform, MeshBuilder *mb) {
    TokenStream main_ts = {0};
    TokenStream norm_ts = {0};
    TokenStream uv_ts   = {0};
    TokenStream mat_ts  = {0};
    int32_t mat_base = (int32_t)mb->mc;
    int mat_count_local = 0;

    char last[128] = "";
    char type_name[128] = "";
    while (has_bytes(r, 2u) && !mb->oom) {
        uint16_t tok = 0;
        if (next_tok(r, &tok) != 0) break;
        if (tok == 11) break; /* } */
        else if (tok == 1) {
            char nm[128];
            if (read_name_str(r, nm, sizeof(nm)) != 0) break;
            if (!type_name[0]) snprintf(type_name, sizeof(type_name), "%s", nm);
            snprintf(last, sizeof(last), "%s", nm);
        } else if (tok == 6) {
            uint32_t c = 0;
            if (read_u32(r, &c) != 0 || !has_u32_array(r, c)) break;
            if (ts_add_ints(&main_ts, r->buf + r->pos, c) != 0) { mb->oom = 1; break; }
            r->pos += (size_t)c * 4u;
        } else if (tok == 7) {
            uint32_t c = 0;
            if (read_u32(r, &c) != 0 || !has_u32_array(r, c)) break;
            if (ts_add_flts(&main_ts, r->buf + r->pos, c) != 0) { mb->oom = 1; break; }
            r->pos += (size_t)c * 4u;
        } else if (tok == 10) {
            if (strcmp(type_name, "MeshNormals") == 0) {
                while (has_bytes(r, 2u) && !mb->oom) {
                    uint16_t t2 = 0;
                    if (next_tok(r, &t2) != 0 || t2 == 11) break;
                    if (t2 == 6) {
                        uint32_t c = 0;
                        if (read_u32(r, &c) != 0 || !has_u32_array(r, c)) break;
                        if (ts_add_ints(&norm_ts, r->buf + r->pos, c) != 0) { mb->oom = 1; break; }
                        r->pos += (size_t)c * 4u;
                    } else if (t2 == 7) {
                        uint32_t c = 0;
                        if (read_u32(r, &c) != 0 || !has_u32_array(r, c)) break;
                        if (ts_add_flts(&norm_ts, r->buf + r->pos, c) != 0) { mb->oom = 1; break; }
                        r->pos += (size_t)c * 4u;
                    } else {
                        if (skip_token_payload(r, t2) != 0) break;
                    }
                }
            } else if (strcmp(type_name, "MeshTextureCoords") == 0) {
                while (has_bytes(r, 2u) && !mb->oom) {
                    uint16_t t2 = 0;
                    if (next_tok(r, &t2) != 0 || t2 == 11) break;
                    if (t2 == 6) {
                        uint32_t c = 0;
                        if (read_u32(r, &c) != 0 || !has_u32_array(r, c)) break;
                        if (ts_add_ints(&uv_ts, r->buf + r->pos, c) != 0) { mb->oom = 1; break; }
                        r->pos += (size_t)c * 4u;
                    } else if (t2 == 7) {
                        uint32_t c = 0;
                        if (read_u32(r, &c) != 0 || !has_u32_array(r, c)) break;
                        if (ts_add_flts(&uv_ts, r->buf + r->pos, c) != 0) { mb->oom = 1; break; }
                        r->pos += (size_t)c * 4u;
                    } else {
                        if (skip_token_payload(r, t2) != 0) break;
                    }
                }
            } else if (strcmp(type_name, "MeshMaterialList") == 0) {
                char mtype[128] = "";
                while (has_bytes(r, 2u) && !mb->oom) {
                    uint16_t t2 = 0;
                    if (next_tok(r, &t2) != 0 || t2 == 11) break;
                    if (t2 == 1) {
                        char mn[128];
                        if (read_name_str(r, mn, sizeof(mn)) != 0) break;
                        if (!mtype[0]) snprintf(mtype, sizeof(mtype), "%s", mn);
                    } else if (t2 == 6) {
                        uint32_t c = 0;
                        if (read_u32(r, &c) != 0 || !has_u32_array(r, c)) break;
                        if (ts_add_ints(&mat_ts, r->buf + r->pos, c) != 0) { mb->oom = 1; break; }
                        r->pos += (size_t)c * 4u;
                    } else if (t2 == 10) {
                        if (strcmp(mtype, "Material") == 0) { parse_material_block(r, mb); mat_count_local++; }
                        else skip_block(r);
                        mtype[0] = 0;
                    } else {
                        if (skip_token_payload(r, t2) != 0) break;
                    }
                }
            } else {
                skip_block(r);
            }
            type_name[0] = 0;
            last[0] = 0;
        } else {
            if (skip_token_payload(r, tok) != 0) break;
        }
    }

    /* Assemble vertices & faces with overflow-safe checks */
    if (!mb->oom && main_ts.ic >= 2u) {
        uint32_t nverts = main_ts.ints[0];
        uint32_t nfaces = main_ts.ints[1];
        if (nverts > 0 && (size_t)nverts <= (size_t)main_ts.fc / 3u) {
            uint32_t vbase = mb->vc;
            int has_norms = ((size_t)nverts <= (size_t)norm_ts.fc / 3u);
            int has_uvs   = ((size_t)nverts <= (size_t)uv_ts.fc / 2u);
            for (uint32_t i = 0; i < nverts; i++) {
                Ai6XVertex v;
                size_t i3 = (size_t)i * 3u;
                mat4_xform_pt(xform, main_ts.flts[i3], main_ts.flts[i3 + 1u], main_ts.flts[i3 + 2u],
                              &v.x, &v.y, &v.z);
                if (has_norms) {
                    mat4_xform_dir(xform, norm_ts.flts[i3], norm_ts.flts[i3 + 1u], norm_ts.flts[i3 + 2u],
                                   &v.nx, &v.ny, &v.nz);
                } else {
                    v.nx = 0.0f; v.ny = 1.0f; v.nz = 0.0f;
                }
                if (has_uvs) {
                    size_t i2 = (size_t)i * 2u;
                    v.u = uv_ts.flts[i2];
                    v.v = uv_ts.flts[i2 + 1u];
                } else {
                    v.u = v.v = 0.0f;
                }
                if (mb_push_vert(mb, &v) != 0) break;
            }
            uint32_t ip = 2u;
            uint32_t n_fmat = (mat_ts.ic >= 2u) ? mat_ts.ints[1] : 0u;
            for (uint32_t f = 0; !mb->oom && f < nfaces && ip < main_ts.ic; f++) {
                uint32_t fcnt = main_ts.ints[ip++];
                if (fcnt > main_ts.ic - ip) break;
                int32_t m_idx = -1;
                if (mat_count_local > 0) {
                    uint32_t local_m = (f < n_fmat && mat_ts.ic >= 2u && f < mat_ts.ic - 2u)
                                           ? mat_ts.ints[2u + f] : 0u;
                    if (local_m < (uint32_t)mat_count_local) m_idx = mat_base + (int32_t)local_m;
                    else m_idx = mat_base;
                }
                for (uint32_t k = 1u; fcnt >= 3u && k < fcnt - 1u; k++) {
                    uint32_t a = main_ts.ints[ip];
                    uint32_t b = main_ts.ints[ip + k];
                    uint32_t c = main_ts.ints[ip + k + 1u];
                    if (a < nverts && b < nverts && c < nverts) {
                        if (mb_push_tri(mb, vbase + a, vbase + b, vbase + c, m_idx) != 0) break;
                    }
                }
                ip += fcnt;
            }
        }
    }

    ts_free(&main_ts);
    ts_free(&norm_ts);
    ts_free(&uv_ts);
    ts_free(&mat_ts);
}

static void parse_frame_block(XReader *r, const Mat4 *parent_xform, MeshBuilder *mb, int depth) {
    if (depth >= AI6_XMESH_MAX_DEPTH) {
        skip_block(r);
        return;
    }
    Mat4 cur = *parent_xform;
    char type_name[128] = "";
    while (has_bytes(r, 2u) && !mb->oom) {
        uint16_t tok = 0;
        if (next_tok(r, &tok) != 0) break;
        if (tok == 11) break; /* } */
        else if (tok == 1) {
            char nm[128];
            if (read_name_str(r, nm, sizeof(nm)) != 0) break;
            if (!type_name[0]) snprintf(type_name, sizeof(type_name), "%s", nm);
        } else if (tok == 31) {
            /* template */
            snprintf(type_name, sizeof(type_name), "template");
        } else if (tok == 10) {
            if (strcmp(type_name, "FrameTransformMatrix") == 0) {
                TokenStream ts = {0};
                while (has_bytes(r, 2u) && !mb->oom) {
                    uint16_t t2 = 0;
                    if (next_tok(r, &t2) != 0 || t2 == 11) break;
                    if (t2 == 7) {
                        uint32_t c = 0;
                        if (read_u32(r, &c) != 0 || !has_u32_array(r, c)) break;
                        if (ts_add_flts(&ts, r->buf + r->pos, c) != 0) { mb->oom = 1; break; }
                        r->pos += (size_t)c * 4u;
                    } else {
                        if (skip_token_payload(r, t2) != 0) break;
                    }
                }
                if (ts.fc >= 16u) {
                    Mat4 loc;
                    memcpy(loc.m, ts.flts, 16u * sizeof(float));
                    cur = mat4_mul(&loc, parent_xform);
                }
                ts_free(&ts);
            } else if (strcmp(type_name, "Frame") == 0) {
                parse_frame_block(r, &cur, mb, depth + 1);
            } else if (strcmp(type_name, "Mesh") == 0) {
                parse_mesh_block(r, &cur, mb);
            } else {
                skip_block(r);
            }
            type_name[0] = 0;
        } else {
            if (skip_token_payload(r, tok) != 0) break;
        }
    }
}

void ai6_xmesh_free(Ai6XMesh *mesh) {
    if (!mesh) return;
    free(mesh->verts);
    free(mesh->tris);
    free(mesh->mats);
    memset(mesh, 0, sizeof(*mesh));
}

int ai6_xmesh_parse(const char *name, const uint8_t *data, size_t size, Ai6XMesh *out) {
    memset(out, 0, sizeof(*out));
    uint8_t *raw = NULL;
    size_t raw_len = 0;
    if (unpack_mszip_x(data, size, &raw, &raw_len) != 0) return -1;

    XReader r = { raw, raw_len, 0 };
    MeshBuilder mb = {0};
    Mat4 ident = mat4_ident();

    char type_name[128] = "";
    while (has_bytes(&r, 2u) && !mb.oom) {
        uint16_t tok = 0;
        if (next_tok(&r, &tok) != 0) break;
        if (tok == 1) {
            char nm[128];
            if (read_name_str(&r, nm, sizeof(nm)) != 0) break;
            if (!type_name[0]) snprintf(type_name, sizeof(type_name), "%s", nm);
        } else if (tok == 31) {
            snprintf(type_name, sizeof(type_name), "template");
        } else if (tok == 10) {
            if (strcmp(type_name, "Frame") == 0) parse_frame_block(&r, &ident, &mb, 0);
            else if (strcmp(type_name, "Mesh") == 0) parse_mesh_block(&r, &ident, &mb);
            else skip_block(&r);
            type_name[0] = 0;
        } else {
            if (skip_token_payload(&r, tok) != 0) break;
        }
    }
    free(raw);

    if (mb.oom) {
        free(mb.verts);
        free(mb.tris);
        free(mb.mats);
        return -1;
    }

    snprintf(out->name, sizeof(out->name), "%s", name ? name : "");
    out->verts = mb.verts;
    out->vert_count = mb.vc;
    out->tris = mb.tris;
    out->tri_count = mb.tc;
    out->mats = mb.mats;
    out->mat_count = mb.mc;

    if (out->vert_count > 0) {
        out->bmin[0] = out->bmax[0] = out->verts[0].x;
        out->bmin[1] = out->bmax[1] = out->verts[0].y;
        out->bmin[2] = out->bmax[2] = out->verts[0].z;
        for (uint32_t i = 1; i < out->vert_count; i++) {
            float x = out->verts[i].x, y = out->verts[i].y, z = out->verts[i].z;
            if (x < out->bmin[0]) out->bmin[0] = x;
            if (y < out->bmin[1]) out->bmin[1] = y;
            if (z < out->bmin[2]) out->bmin[2] = z;
            if (x > out->bmax[0]) out->bmax[0] = x;
            if (y > out->bmax[1]) out->bmax[1] = y;
            if (z > out->bmax[2]) out->bmax[2] = z;
        }
    }
    return 0;
}
