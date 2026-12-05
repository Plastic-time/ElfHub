#!/usr/bin/env python3
import struct, os

EXE_PATH = '/tmp/biniku_game/AI6WIN.exe'
OUT_DIR = '/root/Rance10_CN/ElfHub/engine'

def gen_codepages():
    # Generate compact lead-byte -> 256-entry Unicode tables for GBK (0x81..0xFE) and CP932 (0x81..0x9F, 0xE0..0xFC)
    with open(os.path.join(OUT_DIR, 'ai6_codepages.h'), 'w', encoding='utf-8') as f:
        f.write("/* Auto-generated CP936 (GBK) and CP932 (Shift-JIS) to Unicode lookup tables. */\n")
        f.write("#ifndef AI6_CODEPAGES_H\n#define AI6_CODEPAGES_H\n#include <stdint.h>\n\n")

        # CP932 single-byte halfwidth katakana (0xA1..0xDF)
        f.write("static const uint16_t k_cp932_single[256] = {\n")
        for i in range(256):
            if i < 0x80: cp = i
            elif 0xA1 <= i <= 0xDF: cp = 0xFF61 + (i - 0xA1)
            else: cp = 0
            f.write(f"0x{cp:04x},")
            if (i + 1) % 16 == 0: f.write("\n")
        f.write("};\n\n")

        # CP932 double-byte: lead in [0x81..0x9F] (31) + [0xE0..0xFC] (29) = 60 rows, trail in [0x40..0xFC] (189)
        leads_932 = list(range(0x81, 0xA0)) + list(range(0xE0, 0xFD))
        f.write("static const uint16_t k_cp932_double[60][189] = {\n")
        for lead in leads_932:
            f.write("{")
            for trail in range(0x40, 0xFD):
                try:
                    ch = bytes([lead, trail]).decode('cp932')
                    cp = ord(ch) if len(ch) == 1 else 0
                except Exception:
                    cp = 0
                f.write(f"0x{cp:04x},")
            f.write("},\n")
        f.write("};\n\n")

        # CP936 (GBK) double-byte: lead in [0x81..0xFE] (126), trail in [0x40..0xFE] (191)
        f.write("static const uint16_t k_cp936_double[126][191] = {\n")
        for lead in range(0x81, 0xFF):
            f.write("{")
            for trail in range(0x40, 0xFF):
                try:
                    ch = bytes([lead, trail]).decode('gbk')
                    cp = ord(ch) if len(ch) == 1 else 0
                except Exception:
                    cp = 0
                f.write(f"0x{cp:04x},")
            f.write("},\n")
        f.write("};\n\n")
        f.write("#endif /* AI6_CODEPAGES_H */\n")
    print("Generated ai6_codepages.h")

def gen_tables():
    with open(EXE_PATH, 'rb') as f:
        exe = f.read()
    BASE = 0x400000
    def u32(va): return struct.unpack_from('<I', exe, va - BASE)[0]
    def i32(va): return struct.unpack_from('<i', exe, va - BASE)[0]
    def cstr(va):
        if not (0x4b1000 <= va < 0x4d2000): return None
        o = va - BASE; e = exe.find(b'\x00', o, o+128)
        return exe[o:e].decode('ascii', errors='replace') if e >= 0 else None

    # BGM table (16 entries @ 0x4e39f0)
    bgms = []
    for i in range(16):
        p = 0x4e39f0 + i*8
        bgms.append((cstr(u32(p)), i32(p+4)))

    # Movie table (28 entries @ 0x4e2528)
    movies = []
    for i in range(28):
        p = 0x4e2528 + i*8
        movies.append((cstr(u32(p)), i32(p+4)))

    # NG CG table (16 entries @ 0x4e23e8, stride 20: int flag, char* base, char* ng0, char* ng1, int mode)
    ngs = []
    for i in range(16):
        p = 0x4e23e8 + i*20
        ngs.append((i32(p), cstr(u32(p+4)), cstr(u32(p+8)), cstr(u32(p+12)), i32(p+16)))

    # Ending CGs (18 entries @ 0x4e23a0)
    endings = [cstr(u32(0x4e23a0 + i*4)) for i in range(18)]

    # CG groups (150 groups @ 0x4e3788)
    cg_groups = []
    for i in range(150):
        ptr = u32(0x4e3788 + i*4)
        items = []
        q = ptr
        while True:
            s = cstr(u32(q)); v = i32(q+4)
            if v == -1: break
            items.append((s, v))
            q += 8
        cg_groups.append(items)

    with open(os.path.join(OUT_DIR, 'ai6_tables.h'), 'w', encoding='utf-8') as f:
        f.write("/* Auto-generated Biniku no Kaori gallery & media tables. */\n")
        f.write("#ifndef AI6_TABLES_H\n#define AI6_TABLES_H\n\n")
        f.write("typedef struct { const char *file; int flag; } Ai6MediaEntry;\n")
        f.write("typedef struct { int flag; const char *base_rmt; const char *ng0_rmt; const char *ng1_rmt; int mode; } Ai6NgEntry;\n")
        f.write("typedef struct { int start; int count; } Ai6CgGroup;\n\n")

        f.write(f"#define AI6_BGM_COUNT {len(bgms)}\n")
        f.write("static const Ai6MediaEntry k_ai6_bgms[AI6_BGM_COUNT] = {\n")
        for fn, fl in bgms:
            f.write(f'    {{ "{fn}", {fl} }},\n')
        f.write("};\n\n")

        f.write(f"#define AI6_MOVIE_COUNT {len(movies)}\n")
        f.write("static const Ai6MediaEntry k_ai6_movies[AI6_MOVIE_COUNT] = {\n")
        for fn, fl in movies:
            f.write(f'    {{ "{fn}", {fl} }},\n')
        f.write("};\n\n")

        f.write(f"#define AI6_NG_COUNT {len(ngs)}\n")
        f.write("static const Ai6NgEntry k_ai6_ngs[AI6_NG_COUNT] = {\n")
        for fl, b, n0, n1, m in ngs:
            f.write(f'    {{ {fl}, "{b}", "{n0}", "{n1}", {m} }},\n')
        f.write("};\n\n")

        f.write(f"#define AI6_ENDING_COUNT {len(endings)}\n")
        f.write("static const char *const k_ai6_endings[AI6_ENDING_COUNT] = {\n")
        for fn in endings:
            f.write(f'    "{fn}",\n')
        f.write("};\n\n")

        flat_cgs = []
        group_spans = []
        for grp in cg_groups:
            group_spans.append((len(flat_cgs), len(grp)))
            flat_cgs.extend(grp)
        f.write(f"#define AI6_CG_ITEM_COUNT {len(flat_cgs)}\n")
        f.write("static const Ai6MediaEntry k_ai6_cg_items[AI6_CG_ITEM_COUNT] = {\n")
        for fn, fl in flat_cgs:
            f.write(f'    {{ "{fn}", {fl} }},\n')
        f.write("};\n\n")
        f.write(f"#define AI6_CG_GROUP_COUNT {len(group_spans)}\n")
        f.write("static const Ai6CgGroup k_ai6_cg_groups[AI6_CG_GROUP_COUNT] = {\n")
        for st, cnt in group_spans:
            f.write(f'    {{ {st}, {cnt} }},\n')
        f.write("};\n\n")
        f.write("#endif /* AI6_TABLES_H */\n")
    print(f"Generated ai6_tables.h: {len(bgms)} BGMs, {len(movies)} movies, {len(ngs)} NGs, {len(cg_groups)} CG groups ({len(flat_cgs)} variants)")

if __name__ == '__main__':
    gen_codepages()
    gen_tables()
