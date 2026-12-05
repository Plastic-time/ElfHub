#include "ai6_arc.h"
#include "ai6_lzss.h"
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
static int fold_ascii(int c) { return (c >= 'A' && c <= 'Z') ? c + ('a' - 'A') : c; }

static int eq_ci(const char *a, const char *b) {
    while (*a && *b) {
        if (fold_ascii((unsigned char)*a++) != fold_ascii((unsigned char)*b++)) return 0;
    }
    return *a == *b;
}

static const char *base_name(const char *p) {
    const char *s = p;
    for (const char *c = p; *c; c++) {
        if (*c == '/' || *c == '\\') s = c + 1;
    }
    return s;
}

int ai6_find_file_ci(const char *dir, const char *name, char *out_path, size_t out_cap) {
    if (!dir || !dir[0] || !name || !name[0]) return -1;
    /* Try direct open first */
    snprintf(out_path, out_cap, "%s/%s", dir, name);
    FILE *fp = fopen(out_path, "rb");
    if (fp) { fclose(fp); return 0; }

    DIR *d = opendir(dir);
    if (!d) return -1;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (eq_ci(de->d_name, name)) {
            snprintf(out_path, out_cap, "%s/%s", dir, de->d_name);
            closedir(d);
            return 0;
        }
    }
    closedir(d);
    return -1;
}

static int read_whole_file(const char *path, uint8_t **out_data, size_t *out_size) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return -1;
    if (fseek(fp, 0, SEEK_END) != 0) { fclose(fp); return -1; }
    long len = ftell(fp);
    if (len < 0 || len > 256L * 1024 * 1024 || fseek(fp, 0, SEEK_SET) != 0) { fclose(fp); return -1; }
    uint8_t *buf = (uint8_t *)malloc((size_t)len + 1);
    if (!buf) { fclose(fp); return -1; }
    if (len > 0 && fread(buf, 1, (size_t)len, fp) != (size_t)len) { free(buf); fclose(fp); return -1; }
    buf[len] = 0;
    fclose(fp);
    *out_data = buf;
    *out_size = (size_t)len;
    return 0;
}

void ai6_arc_close(Ai6Archive *arc) {
    if (!arc) return;
    if (arc->fp) fclose(arc->fp);
    free(arc->entries);
    memset(arc, 0, sizeof(*arc));
}

int ai6_arc_open(Ai6Archive *arc, const char *path) {
    memset(arc, 0, sizeof(*arc));
    if (!path) return -1;
    const char *slash = strrchr(path, '/');
    const char *bslash = strrchr(path, '\\');
    if (bslash && (!slash || bslash > slash)) slash = bslash;
    const char *base = slash ? slash + 1 : path;
    size_t dl = slash ? (size_t)(slash - path) : 0;
    if (dl >= sizeof(arc->dir)) dl = sizeof(arc->dir) - 1;
    memcpy(arc->dir, path, dl);
    arc->dir[dl] = 0;
    size_t sl = strcspn(base, ".");
    if (sl >= sizeof(arc->stem)) sl = sizeof(arc->stem) - 1;
    memcpy(arc->stem, base, sl);
    arc->stem[sl] = 0;

    arc->fp = fopen(path, "rb");
    if (!arc->fp) return -1;
    if (fseek(arc->fp, 0, SEEK_END) != 0) goto fail;
    long file_len = ftell(arc->fp);
    if (file_len < 4 || fseek(arc->fp, 0, SEEK_SET) != 0) goto fail;

    uint8_t b[272];
    if (fread(b, 1, 4, arc->fp) != 4) goto fail;
    arc->count = le32(b);
    uint64_t hdr_end = 4ULL + (uint64_t)arc->count * 272ULL;
    if (arc->count > 1000000u || hdr_end > (uint64_t)file_len) goto fail;

    arc->entries = (Ai6ArcEntry *)calloc(arc->count ? arc->count : 1, sizeof(Ai6ArcEntry));
    if (!arc->entries) goto fail;

    for (uint32_t i = 0; i < arc->count; i++) {
        if (fread(b, 1, 272, arc->fp) != 272) goto fail;
        Ai6ArcEntry *e = &arc->entries[i];
        size_t n = 260;
        while (n > 0 && b[n - 1] == 0) n--;
        if (n == 0) goto fail;
        for (size_t k = 0; k < n; k++) {
            e->name[k] = (char)(uint8_t)(b[k] - (uint8_t)(n - k + 1));
        }
        e->name[n] = 0;
        e->packed = be32(b + 260);
        e->size   = be32(b + 264);
        e->offset = be32(b + 268);
        if (e->offset < hdr_end || (uint64_t)e->offset + e->packed > (uint64_t)file_len) goto fail;
    }
    return 0;

fail:
    ai6_arc_close(arc);
    return -1;
}

int ai6_arc_find(const Ai6Archive *arc, const char *name) {
    if (!arc || !name) return -1;
    const char *bn = base_name(name);
    for (uint32_t i = 0; i < arc->count; i++) {
        if (eq_ci(arc->entries[i].name, bn)) return (int)i;
    }
    return -1;
}

int ai6_arc_read_index(Ai6Archive *arc, uint32_t index, uint8_t **out_data, size_t *out_size) {
    *out_data = NULL;
    *out_size = 0;
    if (!arc || !arc->fp || index >= arc->count) return -1;
    const Ai6ArcEntry *e = &arc->entries[index];
    if (e->packed > 256u * 1024 * 1024 || e->size > 256u * 1024 * 1024) return -1;

    uint8_t *in = (uint8_t *)malloc(e->packed ? e->packed : 1);
    if (!in) return -1;
    if (fseek(arc->fp, (long)e->offset, SEEK_SET) != 0 ||
        (e->packed > 0 && fread(in, 1, e->packed, arc->fp) != e->packed)) {
        free(in);
        return -1;
    }
    if (e->packed == e->size) {
        *out_data = in;
        *out_size = e->size;
        return 0;
    }
    uint8_t *out = (uint8_t *)malloc(e->size + 1);
    if (!out) { free(in); return -1; }
    if (ai6_lzss_decompress(in, e->packed, out, e->size) != 0) {
        free(in);
        free(out);
        return -1;
    }
    out[e->size] = 0;
    free(in);
    *out_data = out;
    *out_size = e->size;
    return 0;
}

int ai6_arc_read_name(Ai6Archive *arc, Ai6ZipOverlay *zip_overlay, const char *name,
                      uint8_t **out_data, size_t *out_size) {
    *out_data = NULL;
    *out_size = 0;
    if (!name || !name[0]) return -1;
    const char *bn = base_name(name);

    /* 1. Check ZIP overlay (e.g. xermaoarchive.bin) first */
    if (zip_overlay && zip_overlay->fp) {
        if (ai6_zip_read_name(zip_overlay, bn, out_data, out_size) == 0) return 0;
    }

    /* 2. Check loose-file overrides beside the archive */
    if (arc && arc->dir[0]) {
        char sub[640], found[768];
        snprintf(sub, sizeof(sub), "%s/%s", arc->dir, arc->stem);
        if (ai6_find_file_ci(sub, bn, found, sizeof(found)) == 0 &&
            read_whole_file(found, out_data, out_size) == 0) {
            return 0;
        }
        if (ai6_find_file_ci(arc->dir, bn, found, sizeof(found)) == 0 &&
            read_whole_file(found, out_data, out_size) == 0) {
            return 0;
        }
    }

    /* 3. Fallback to archive entry */
    if (!arc || !arc->fp) return -1;
    int idx = ai6_arc_find(arc, bn);
    if (idx < 0) return -1;
    return ai6_arc_read_index(arc, (uint32_t)idx, out_data, out_size);
}

/* ---- Minimal ZIP overlay reader (for xermaoarchive.bin) ---- */

void ai6_zip_close(Ai6ZipOverlay *zip) {
    if (!zip) return;
    if (zip->fp) fclose(zip->fp);
    free(zip->entries);
    memset(zip, 0, sizeof(*zip));
}

int ai6_zip_open(Ai6ZipOverlay *zip, const char *path) {
    memset(zip, 0, sizeof(*zip));
    if (!path) return -1;
    zip->fp = fopen(path, "rb");
    if (!zip->fp) return -1;
    if (fseek(zip->fp, 0, SEEK_END) != 0) goto fail;
    long flen = ftell(zip->fp);
    if (flen < 22) goto fail;

    /* Scan tail up to 65KB for EOCD signature 0x06054b50 */
    long tail_len = flen < 65558 ? flen : 65558;
    uint8_t *tail = (uint8_t *)malloc((size_t)tail_len);
    if (!tail) goto fail;
    if (fseek(zip->fp, flen - tail_len, SEEK_SET) != 0 ||
        fread(tail, 1, (size_t)tail_len, zip->fp) != (size_t)tail_len) {
        free(tail);
        goto fail;
    }
    long eocd = -1;
    for (long i = tail_len - 22; i >= 0; i--) {
        if (tail[i] == 0x50 && tail[i+1] == 0x4b && tail[i+2] == 0x05 && tail[i+3] == 0x06) {
            eocd = i;
            break;
        }
    }
    if (eocd < 0) { free(tail); goto fail; }
    uint16_t count = le16(tail + eocd + 10);
    uint32_t cd_size = le32(tail + eocd + 12);
    uint32_t cd_off  = le32(tail + eocd + 16);
    free(tail);
    if ((uint64_t)cd_off + cd_size > (uint64_t)flen) goto fail;

    uint8_t *cd = (uint8_t *)malloc(cd_size ? cd_size : 1);
    if (!cd) goto fail;
    if (fseek(zip->fp, (long)cd_off, SEEK_SET) != 0 || fread(cd, 1, cd_size, zip->fp) != cd_size) {
        free(cd);
        goto fail;
    }

    zip->entries = (Ai6ZipEntry *)calloc(count ? count : 1, sizeof(Ai6ZipEntry));
    if (!zip->entries) { free(cd); goto fail; }

    size_t pos = 0;
    uint32_t out_n = 0;
    for (uint32_t i = 0; i < count && pos + 46 <= cd_size; i++) {
        if (le32(cd + pos) != 0x02014b50u) break;
        uint16_t method = le16(cd + pos + 10);
        uint32_t csize  = le32(cd + pos + 20);
        uint32_t usize  = le32(cd + pos + 24);
        uint16_t nlen   = le16(cd + pos + 28);
        uint16_t elen   = le16(cd + pos + 30);
        uint16_t clen   = le16(cd + pos + 32);
        uint32_t lhoff  = le32(cd + pos + 42);
        if (pos + 46 + nlen + elen + clen > cd_size) break;
        Ai6ZipEntry *e = &zip->entries[out_n];
        size_t cp = nlen < 260 ? nlen : 260;
        memcpy(e->name, cd + pos + 46, cp);
        e->name[cp] = 0;
        e->method = method;
        e->comp_size = csize;
        e->uncomp_size = usize;
        e->local_header_off = lhoff;
        out_n++;
        pos += 46u + nlen + elen + clen;
    }
    zip->count = out_n;
    free(cd);
    return 0;

fail:
    ai6_zip_close(zip);
    return -1;
}

int ai6_zip_read_name(Ai6ZipOverlay *zip, const char *name, uint8_t **out_data, size_t *out_size) {
    *out_data = NULL;
    *out_size = 0;
    if (!zip || !zip->fp || !name) return -1;
    const char *bn = base_name(name);
    const Ai6ZipEntry *found = NULL;
    for (uint32_t i = 0; i < zip->count; i++) {
        if (eq_ci(base_name(zip->entries[i].name), bn)) {
            found = &zip->entries[i];
            break;
        }
    }
    if (!found) return -1;

    uint8_t lh[30];
    if (fseek(zip->fp, (long)found->local_header_off, SEEK_SET) != 0 || fread(lh, 1, 30, zip->fp) != 30) return -1;
    if (le32(lh) != 0x04034b50u) return -1;
    uint16_t nlen = le16(lh + 26);
    uint16_t elen = le16(lh + 28);
    long data_off = (long)found->local_header_off + 30 + nlen + elen;
    if (fseek(zip->fp, data_off, SEEK_SET) != 0) return -1;

    uint8_t *comp = (uint8_t *)malloc(found->comp_size ? found->comp_size : 1);
    if (!comp) return -1;
    if (found->comp_size > 0 && fread(comp, 1, found->comp_size, zip->fp) != found->comp_size) {
        free(comp);
        return -1;
    }
    if (found->method == 0) {
        *out_data = comp;
        *out_size = found->comp_size;
        return 0;
    }
    if (found->method != 8) { free(comp); return -1; }

    uint8_t *out = (uint8_t *)malloc(found->uncomp_size + 1);
    if (!out) { free(comp); return -1; }
    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    zs.next_in = comp;
    zs.avail_in = found->comp_size;
    zs.next_out = out;
    zs.avail_out = found->uncomp_size;
    if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) { free(comp); free(out); return -1; }
    int rc = inflate(&zs, Z_FINISH);
    inflateEnd(&zs);
    free(comp);
    if (rc != Z_STREAM_END && rc != Z_OK) { free(out); return -1; }
    out[found->uncomp_size] = 0;
    *out_data = out;
    *out_size = found->uncomp_size;
    return 0;
}
