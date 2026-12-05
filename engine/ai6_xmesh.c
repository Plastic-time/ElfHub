#include "ai6_xmesh.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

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
    if (size < 20) return -1;
    if (memcmp(data, "xof 0303bin ", 12) == 0 || memcmp(data, "xof 0302bin ", 12) == 0) {
        size_t n = size - 16;
        uint8_t *b = (uint8_t *)malloc(n ? n : 1);
        if (!b) return -1;
        memcpy(b, data + 16, n);
        *out_buf = b;
        *out_len = n;
        return 0;
    }
    if (memcmp(data, "xof 0303bzip0032", 16) != 0 && memcmp(data, "xof 0302bzip0032", 16) != 0) {
        return -1;
    }

    uint32_t est = le32(data + 16);
    size_t cap = est > 65536 ? (size_t)est + 65536 : 131072;
    uint8_t *out = (uint8_t *)malloc(cap);
    if (!out) return -1;
    size_t len = 0;

    uint8_t dict[32768];
    size_t dict_len = 0;
    size_t pos = 20;

    while (pos + 4 <= size) {
        uint16_t u_sz = le16(data + pos);
        uint16_t c_sz = le16(data + pos + 2);
        pos += 4;
        if (c_sz < 2 || pos + c_sz > size) break;
        const uint8_t *blk = data + pos;
        pos += c_sz;
        if (blk[0] != 'C' || blk[1] != 'K') { free(out); return -1; }

        size_t need = (u_sz > 0 ? (size_t)u_sz : 32768u);
        if (len + need + 1024 > cap) {
            cap = (len + need) * 2u + 65536u;
            uint8_t *np = (uint8_t *)realloc(out, cap);
            if (!np) { free(out); return -1; }
            out = np;
        }

        z_stream zs;
        memset(&zs, 0, sizeof(zs));
        zs.next_in = (Bytef *)(blk + 2);
        zs.avail_in = (uInt)(c_sz - 2);
        zs.next_out = out + len;
        zs.avail_out = (uInt)(cap - len);
        if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) { free(out); return -1; }
        if (dict_len > 0) inflateSetDictionary(&zs, dict, (uInt)dict_len);
        int rc = inflate(&zs, Z_FINISH);
        size_t got = (size_t)zs.total_out;
        inflateEnd(&zs);
        if (rc != Z_STREAM_END && rc != Z_OK && got == 0) { free(out); return -1; }

        if (got >= 32768) {
            memcpy(dict, out + len + got - 32768, 32768);
            dict_len = 32768;
        } else if (got > 0) {
            if (dict_len + got > 32768) {
                size_t drop = dict_len + got - 32768;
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

static int next_tok(XReader *r, uint16_t *tok) {
    if (r->pos + 2 > r->size) return -1;
    *tok = le16(r->buf + r->pos);
    r->pos += 2;
    return 0;
}

static int read_u32(XReader *r, uint32_t *out) {
    if (r->pos + 4 > r->size) return -1;
    *out = le32(r->buf + r->pos);
    r->pos += 4;
    return 0;
}

static int read_name_str(XReader *r, char *dst, size_t cap) {
    uint32_t n = 0;
    if (read_u32(r, &n) != 0 || r->pos + n > r->size) return -1;
    size_t cp = n < cap - 1 ? n : cap - 1;
    memcpy(dst, r->buf + r->pos, cp);
    dst[cp] = 0;
    r->pos += n;
    return 0;
}

static void skip_block(XReader *r) {
    int depth = 1;
    while (depth > 0 && r->pos + 2 <= r->size) {
        uint16_t tok = 0;
        if (next_tok(r, &tok) != 0) break;
        if (tok == 1) { uint32_t n = 0; if (read_u32(r, &n) == 0 && r->pos + n <= r->size) r->pos += n; else break; }
        else if (tok == 2) { uint32_t n = 0; if (read_u32(r, &n) == 0 && r->pos + n + 2 <= r->size) r->pos += n + 2; else break; }
        else if (tok == 3) { if (r->pos + 4 <= r->size) r->pos += 4; else break; }
        else if (tok == 5) { if (r->pos + 16 <= r->size) r->pos += 16; else break; }
        else if (tok == 6 || tok == 7) {
            uint32_t c = 0;
            if (read_u32(r, &c) == 0 && r->pos + (size_t)c * 4u <= r->size) r->pos += (size_t)c * 4u;
            else break;
        }
        else if (tok == 10) depth++;
        else if (tok == 11) depth--;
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
    Ai6XVertex *verts; uint32_t vc, vcap;
    Ai6XTri    *tris;  uint32_t tc, tcap;
    Ai6XMaterial *mats; uint32_t mc, mcap;
} MeshBuilder;

static void mb_push_vert(MeshBuilder *mb, const Ai6XVertex *v) {
    if (mb->vc >= mb->vcap) {
        mb->vcap = mb->vcap ? mb->vcap * 2u : 1024u;
        mb->verts = (Ai6XVertex *)realloc(mb->verts, mb->vcap * sizeof(Ai6XVertex));
    }
    mb->verts[mb->vc++] = *v;
}

static void mb_push_tri(MeshBuilder *mb, uint32_t i0, uint32_t i1, uint32_t i2, int32_t mat) {
    if (mb->tc >= mb->tcap) {
        mb->tcap = mb->tcap ? mb->tcap * 2u : 1024u;
        mb->tris = (Ai6XTri *)realloc(mb->tris, mb->tcap * sizeof(Ai6XTri));
    }
    Ai6XTri t = { i0, i1, i2, mat };
    mb->tris[mb->tc++] = t;
}

static int32_t mb_push_mat(MeshBuilder *mb, const Ai6XMaterial *m) {
    if (mb->mc >= mb->mcap) {
        mb->mcap = mb->mcap ? mb->mcap * 2u : 32u;
        mb->mats = (Ai6XMaterial *)realloc(mb->mats, mb->mcap * sizeof(Ai6XMaterial));
    }
    mb->mats[mb->mc] = *m;
    return (int32_t)(mb->mc++);
}

/* Helpers to read sequential integer/float arrays across one or more INT_LIST/FLOAT_LIST tokens */
typedef struct {
    uint32_t *ints; uint32_t ic, icap;
    float    *flts; uint32_t fc, fcap;
} TokenStream;

static void ts_free(TokenStream *ts) { free(ts->ints); free(ts->flts); memset(ts, 0, sizeof(*ts)); }
static void ts_add_ints(TokenStream *ts, const uint8_t *p, uint32_t c) {
    if (ts->ic + c > ts->icap) {
        ts->icap = (ts->ic + c) * 2u + 64u;
        ts->ints = (uint32_t *)realloc(ts->ints, ts->icap * sizeof(uint32_t));
    }
    for (uint32_t i = 0; i < c; i++) ts->ints[ts->ic++] = le32(p + i * 4u);
}
static void ts_add_flts(TokenStream *ts, const uint8_t *p, uint32_t c) {
    if (ts->fc + c > ts->fcap) {
        ts->fcap = (ts->fc + c) * 2u + 64u;
        ts->flts = (float *)realloc(ts->flts, ts->fcap * sizeof(float));
    }
    for (uint32_t i = 0; i < c; i++) ts->flts[ts->fc++] = lef32(p + i * 4u);
}

static void parse_material_block(XReader *r, MeshBuilder *mb) {
    Ai6XMaterial mat;
    memset(&mat, 0, sizeof(mat));
    mat.diffuse[0] = mat.diffuse[1] = mat.diffuse[2] = mat.diffuse[3] = 1.0f;
    mat.tex_idx = -1;

    TokenStream ts = {0};
    char last[128] = "";
    while (r->pos + 2 <= r->size) {
        uint16_t tok = 0;
        if (next_tok(r, &tok) != 0) break;
        if (tok == 11) break; /* } */
        else if (tok == 1) {
            char nm[128];
            if (read_name_str(r, nm, sizeof(nm)) == 0 && !last[0]) {
                snprintf(last, sizeof(last), "%s", nm);
            }
        }
        else if (tok == 7) {
            uint32_t c = 0;
            if (read_u32(r, &c) == 0 && r->pos + (size_t)c * 4u <= r->size) {
                ts_add_flts(&ts, r->buf + r->pos, c);
                r->pos += (size_t)c * 4u;
            }
        } else if (tok == 10) {
            if (strcmp(last, "TextureFilename") == 0) {
                while (r->pos + 2 <= r->size) {
                    uint16_t t2 = 0;
                    if (next_tok(r, &t2) != 0 || t2 == 11) break;
                    if (t2 == 2) {
                        read_name_str(r, mat.tex_name, sizeof(mat.tex_name));
                        if (r->pos + 2 <= r->size) r->pos += 2;
                    } else if (t2 == 10) skip_block(r);
                }
            } else {
                skip_block(r);
            }
            last[0] = 0;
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
    while (r->pos + 2 <= r->size) {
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
            if (read_u32(r, &c) == 0 && r->pos + (size_t)c * 4u <= r->size) {
                ts_add_ints(&main_ts, r->buf + r->pos, c);
                r->pos += (size_t)c * 4u;
            }
        } else if (tok == 7) {
            uint32_t c = 0;
            if (read_u32(r, &c) == 0 && r->pos + (size_t)c * 4u <= r->size) {
                ts_add_flts(&main_ts, r->buf + r->pos, c);
                r->pos += (size_t)c * 4u;
            }
        } else if (tok == 10) {
            if (strcmp(type_name, "MeshNormals") == 0) {
                while (r->pos + 2 <= r->size) {
                    uint16_t t2 = 0;
                    if (next_tok(r, &t2) != 0 || t2 == 11) break;
                    if (t2 == 6) { uint32_t c = 0; if (read_u32(r, &c) == 0 && r->pos + c*4u <= r->size) { ts_add_ints(&norm_ts, r->buf + r->pos, c); r->pos += c*4u; } }
                    else if (t2 == 7) { uint32_t c = 0; if (read_u32(r, &c) == 0 && r->pos + c*4u <= r->size) { ts_add_flts(&norm_ts, r->buf + r->pos, c); r->pos += c*4u; } }
                    else if (t2 == 10) skip_block(r);
                }
            } else if (strcmp(type_name, "MeshTextureCoords") == 0) {
                while (r->pos + 2 <= r->size) {
                    uint16_t t2 = 0;
                    if (next_tok(r, &t2) != 0 || t2 == 11) break;
                    if (t2 == 6) { uint32_t c = 0; if (read_u32(r, &c) == 0 && r->pos + c*4u <= r->size) { ts_add_ints(&uv_ts, r->buf + r->pos, c); r->pos += c*4u; } }
                    else if (t2 == 7) { uint32_t c = 0; if (read_u32(r, &c) == 0 && r->pos + c*4u <= r->size) { ts_add_flts(&uv_ts, r->buf + r->pos, c); r->pos += c*4u; } }
                    else if (t2 == 10) skip_block(r);
                }
            } else if (strcmp(type_name, "MeshMaterialList") == 0) {
                char mtype[128] = "";
                while (r->pos + 2 <= r->size) {
                    uint16_t t2 = 0;
                    if (next_tok(r, &t2) != 0 || t2 == 11) break;
                    if (t2 == 1) {
                        char mn[128];
                        if (read_name_str(r, mn, sizeof(mn)) == 0 && !mtype[0]) snprintf(mtype, sizeof(mtype), "%s", mn);
                    } else if (t2 == 6) {
                        uint32_t c = 0;
                        if (read_u32(r, &c) == 0 && r->pos + c*4u <= r->size) { ts_add_ints(&mat_ts, r->buf + r->pos, c); r->pos += c*4u; }
                    } else if (t2 == 10) {
                        if (strcmp(mtype, "Material") == 0) { parse_material_block(r, mb); mat_count_local++; }
                        else skip_block(r);
                        mtype[0] = 0;
                    }
                }
            } else {
                skip_block(r);
            }
            type_name[0] = 0;
            last[0] = 0;
        }
    }

    /* Assemble vertices & faces */
    if (main_ts.ic >= 2) {
        uint32_t nverts = main_ts.ints[0];
        uint32_t nfaces = main_ts.ints[1];
        if (nverts > 0 && main_ts.fc >= nverts * 3u) {
            uint32_t vbase = mb->vc;
            for (uint32_t i = 0; i < nverts; i++) {
                Ai6XVertex v;
                mat4_xform_pt(xform, main_ts.flts[i*3], main_ts.flts[i*3+1], main_ts.flts[i*3+2],
                              &v.x, &v.y, &v.z);
                if (norm_ts.fc >= nverts * 3u) {
                    mat4_xform_dir(xform, norm_ts.flts[i*3], norm_ts.flts[i*3+1], norm_ts.flts[i*3+2],
                                   &v.nx, &v.ny, &v.nz);
                } else {
                    v.nx = 0.0f; v.ny = 1.0f; v.nz = 0.0f;
                }
                if (uv_ts.fc >= nverts * 2u) {
                    v.u = uv_ts.flts[i*2];
                    v.v = uv_ts.flts[i*2+1];
                } else {
                    v.u = v.v = 0.0f;
                }
                mb_push_vert(mb, &v);
            }
            uint32_t ip = 2;
            uint32_t n_fmat = (mat_ts.ic >= 2) ? mat_ts.ints[1] : 0;
            for (uint32_t f = 0; f < nfaces && ip < main_ts.ic; f++) {
                uint32_t fcnt = main_ts.ints[ip++];
                if (ip + fcnt > main_ts.ic) break;
                int32_t m_idx = -1;
                if (mat_count_local > 0) {
                    uint32_t local_m = (f < n_fmat && 2 + f < mat_ts.ic) ? mat_ts.ints[2 + f] : 0;
                    if (local_m < (uint32_t)mat_count_local) m_idx = mat_base + (int32_t)local_m;
                    else m_idx = mat_base;
                }
                for (uint32_t k = 1; k + 1 < fcnt; k++) {
                    uint32_t a = main_ts.ints[ip];
                    uint32_t b = main_ts.ints[ip + k];
                    uint32_t c = main_ts.ints[ip + k + 1];
                    if (a < nverts && b < nverts && c < nverts) {
                        mb_push_tri(mb, vbase + a, vbase + b, vbase + c, m_idx);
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

static void parse_frame_block(XReader *r, const Mat4 *parent_xform, MeshBuilder *mb) {
    Mat4 cur = *parent_xform;
    char type_name[128] = "";
    while (r->pos + 2 <= r->size) {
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
                while (r->pos + 2 <= r->size) {
                    uint16_t t2 = 0;
                    if (next_tok(r, &t2) != 0 || t2 == 11) break;
                    if (t2 == 7) {
                        uint32_t c = 0;
                        if (read_u32(r, &c) == 0 && r->pos + c*4u <= r->size) {
                            ts_add_flts(&ts, r->buf + r->pos, c);
                            r->pos += c*4u;
                        }
                    } else if (t2 == 10) skip_block(r);
                }
                if (ts.fc >= 16) {
                    Mat4 loc;
                    memcpy(loc.m, ts.flts, 16 * sizeof(float));
                    cur = mat4_mul(&loc, parent_xform);
                }
                ts_free(&ts);
            } else if (strcmp(type_name, "Frame") == 0) {
                parse_frame_block(r, &cur, mb);
            } else if (strcmp(type_name, "Mesh") == 0) {
                parse_mesh_block(r, &cur, mb);
            } else {
                skip_block(r);
            }
            type_name[0] = 0;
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
    while (r.pos + 2 <= r.size) {
        uint16_t tok = 0;
        if (next_tok(&r, &tok) != 0) break;
        if (tok == 1) {
            char nm[128];
            if (read_name_str(&r, nm, sizeof(nm)) != 0) break;
            if (!type_name[0]) snprintf(type_name, sizeof(type_name), "%s", nm);
        } else if (tok == 31) {
            snprintf(type_name, sizeof(type_name), "template");
        } else if (tok == 10) {
            if (strcmp(type_name, "Frame") == 0) parse_frame_block(&r, &ident, &mb);
            else if (strcmp(type_name, "Mesh") == 0) parse_mesh_block(&r, &ident, &mb);
            else skip_block(&r);
            type_name[0] = 0;
        }
    }
    free(raw);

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
