#ifndef AI6_XMESH_H
#define AI6_XMESH_H

#include "ai6_rmt.h"
#include "ai6_arc.h"
#include <stddef.h>
#include <stdint.h>

typedef struct {
    float x, y, z;
    float nx, ny, nz;
    float u, v;
} Ai6XVertex;

typedef struct {
    float diffuse[4];
    float emissive[3];
    char tex_name[128];
    int tex_idx; /* index into shared texture bank, -1 if untextured */
} Ai6XMaterial;

typedef struct {
    uint32_t i0, i1, i2;
    int32_t mat;
} Ai6XTri;

typedef struct {
    char name[128];
    Ai6XVertex *verts;
    uint32_t vert_count;
    Ai6XTri *tris;
    uint32_t tri_count;
    Ai6XMaterial *mats;
    uint32_t mat_count;
    float bmin[3];
    float bmax[3];
} Ai6XMesh;

/* Parse DirectX 'xof 0303bzip0032' (MSZIP binary) or uncompressed binary .x mesh. */
int  ai6_xmesh_parse(const char *name, const uint8_t *data, size_t size, Ai6XMesh *out);
void ai6_xmesh_free(Ai6XMesh *mesh);

#endif /* AI6_XMESH_H */
