/* Majora's Mask's masks for Ocarina of Time. See mm_masks.h.
 *
 * Facts about Majora's Mask N64 US this uses (found by reading the ROM; the zeldaret mm
 * decompilation gave the names):
 *   - the file table (dmadata) is at ROM 0x1A500: 16-byte entries of vromStart, vromEnd, romStart,
 *     romEnd; romEnd 0 means the file is stored as is, else it is Yaz0-compressed.
 *   - the code file is the one at vrom 0xB3C000, run from 0x800A5AC0. In it:
 *       0x801BFDA0  the object each mask's model is in (s16 x 24, by mask number - 1)
 *       0x801C0B20  each mask's display list (u32 x 24, segment 0x0A is the mask's object, 0x04
 *                   gameplay_keep for the four transformation masks)
 *       0x801C2740  the object table: 8-byte entries of vromStart, vromEnd
 *   - gameplay_keep is object 1.
 * The display lists are the same microcode (F3DZEX2) Ocarina of Time uses. Each model is copied into
 * one image, and every segmented address its display lists use is turned into the physical address
 * of the copy, so the lists can be called from anywhere. Masks whose lists reach for anything else
 * (Bunny Hood and Great Fairy's Mask animate parts from segments the game fills each frame) are
 * left out; the Blast Mask's one call into segment 9 (set per frame) gets an empty list. */
#include <stdlib.h>
#include <string.h>
#include "mm_masks.h"

#define MM_DMADATA 0x1A500u
#define MM_CODE_VROM 0xB3C000u
#define MM_CODE_RAM 0x800A5AC0u
#define MM_MASK_OBJ 0x801BFDA0u
#define MM_MASK_DL 0x801C0B20u
#define MM_OBJ_TABLE 0x801C2740u
#define MM_OBJ_COUNT 0x283u

static void put32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }

/* Yaz0: "Yaz0", the decompressed size, 8 reserved bytes, then groups of a code byte and 8 items */
static u8 *yaz0(const u8 *src, size_t len, u32 *out_len) {
    if (len < 16 || memcmp(src, "Yaz0", 4) != 0) return NULL;
    u32 n = be32(src + 4);
    if (n == 0 || n > (16u << 20)) return NULL;
    u8 *dst = malloc(n);
    if (!dst) return NULL;
    size_t s = 16; u32 d = 0;
    while (d < n) {
        if (s >= len) { free(dst); return NULL; }
        u8 code = src[s++];
        for (int b = 0; b < 8 && d < n; b++, code <<= 1) {
            if (code & 0x80) {
                if (s >= len) { free(dst); return NULL; }
                dst[d++] = src[s++];
                continue;
            }
            if (s + 2 > len) { free(dst); return NULL; }
            u32 b1 = src[s], b2 = src[s + 1]; s += 2;
            u32 back = ((b1 & 0xF) << 8 | b2) + 1, cnt = b1 >> 4;
            if (cnt == 0) { if (s >= len) { free(dst); return NULL; } cnt = (u32)src[s++] + 0x12; }
            else cnt += 2;
            if (back > d) { free(dst); return NULL; }
            for (u32 i = 0; i < cnt && d < n; i++, d++) dst[d] = dst[d - back];
        }
    }
    *out_len = n;
    return dst;
}

/* a file by its vrom start, decompressed; NULL if it isn't there */
static u8 *file_at(const u8 *rom, size_t len, u32 vrom, u32 *out_len) {
    for (u32 o = MM_DMADATA; o + 16 <= len && o < MM_DMADATA + 0x10000u; o += 16) {
        u32 vs = be32(rom + o), ve = be32(rom + o + 4), rs = be32(rom + o + 8), re = be32(rom + o + 12);
        if (o > MM_DMADATA && vs == 0 && ve == 0) break;
        if (vs != vrom) continue;
        if (rs == 0xFFFFFFFFu || ve <= vs) return NULL;
        if (re == 0) {
            if ((size_t)rs + (ve - vs) > len) return NULL;
            u8 *b = malloc(ve - vs);
            if (b) { memcpy(b, rom + rs, ve - vs); *out_len = ve - vs; }
            return b;
        }
        if (re <= rs || re > len) return NULL;
        u8 *b = yaz0(rom + rs, re - rs, out_len);
        if (b && *out_len != ve - vs) { free(b); return NULL; }
        return b;
    }
    return NULL;
}

/* Turns segment `seg` addresses in the display list at `off` of `obj` (and the lists it calls in
 * the same segment) into physical addresses at `phys`. A segment 9 call becomes `empty`; any other
 * segment fails the mask (returns 0). Lists already turned are left alone. */
static int relocate(u8 *obj, u32 olen, u32 seg, u32 off, u32 phys, u32 empty, int depth) {
    if (depth > 16) return 0;
    for (u32 p = off; p + 8 <= olen; p += 8) {
        u32 w0 = be32(obj + p), w1 = be32(obj + p + 4), op = w0 >> 24, s = w1 >> 24 & 0xF;
        int addr = op == 0x01 || op == 0xDE || op == 0xFD || op == 0xDA || op == 0xDC || op == 0xE1;
        if (addr && w1 >> 28 == 0 && s != 0) {
            u32 o = w1 & 0xFFFFFFu;
            if (s == seg) {
                if (o >= olen) return 0;
                put32(obj + p + 4, phys + o);
                if ((op == 0xDE || op == 0xE1) && !relocate(obj, olen, seg, o, phys, empty, depth + 1)) return 0;
            } else if (s == 9 && op == 0xDE && empty) {
                put32(obj + p + 4, empty);
            } else return 0;
        }
        if (op == 0xDF) return 1;                         /* end of list */
        if (op == 0xDE && (w0 >> 16 & 0xFF) == 1) return 1; /* a jump: this list ends there */
    }
    return 0;                                             /* ran off the end of the file */
}

void mm_masks_free(mm_masks *m) {
    if (!m) return;
    free(m->img);
    memset(m, 0, sizeof *m);
}

int mm_masks_build(mm_masks *m, const u8 *rom_in, size_t len) {
    mm_masks_free(m);
    if (!rom_in || len < 0x1000000u || len > 0x4000000u) return 0;
    /* big-endian copy */
    u8 *rom = malloc(len);
    if (!rom) return 0;
    memcpy(rom, rom_in, len);
    if (rom[0] == 0x37 && rom[1] == 0x80)
        for (size_t i = 0; i + 1 < len; i += 2) { u8 t = rom[i]; rom[i] = rom[i + 1]; rom[i + 1] = t; }
    else if (rom[0] == 0x40 && rom[1] == 0x12)
        for (size_t i = 0; i + 3 < len; i += 4) { u8 a = rom[i], b = rom[i + 1]; rom[i] = rom[i + 3]; rom[i + 1] = rom[i + 2]; rom[i + 2] = b; rom[i + 3] = a; }
    int count = 0;
    u32 clen = 0, klen = 0;
    u8 *code = NULL, *keep = NULL, *img = NULL;
    if (rom[0] != 0x80 || memcmp(rom + 0x3B, "NZSE", 4) != 0 || rom[0x3F] != 0) goto out;
    code = file_at(rom, len, MM_CODE_VROM, &clen);
    if (!code || clen < MM_OBJ_TABLE - MM_CODE_RAM + MM_OBJ_COUNT * 8u) goto out;
    const u8 *ids = code + (MM_MASK_OBJ - MM_CODE_RAM), *dls = code + (MM_MASK_DL - MM_CODE_RAM),
             *objs = code + (MM_OBJ_TABLE - MM_CODE_RAM);
    img = calloc(1, MM_MASKS_ROOM);
    if (!img) goto out;
    /* the header: a tag, the size, then an empty list and the scale matrix slot */
    memcpy(img, "SPMM", 4);
    u32 at = 0x10, empty = MM_MASKS_AT + at;
    put32(img + at, 0xDF000000u); at += 8;
    at = 0x40;
    m->scale_mtx = MM_MASKS_AT + at; at += 0x40;
    /* gameplay_keep, for the transformation masks */
    u32 keep_at = 0;
    keep = file_at(rom, len, be32(objs + 8), &klen);
    if (keep && at + klen <= MM_MASKS_ROOM) { keep_at = at; memcpy(img + at, keep, klen); at = (at + klen + 15) & ~15u; }
    for (int i = 0; i < MM_MASK_COUNT; i++) {
        u32 id = (u32)(s16)(ids[2 * i] << 8 | ids[2 * i + 1]), dl = be32(dls + 4 * i);
        u32 seg = dl >> 24, off = dl & 0xFFFFFFu;
        if (seg == 4) {
            /* in the copy of gameplay_keep, which all four share */
            if (keep_at && off < klen && relocate(img + keep_at, klen, 4, off, MM_MASKS_AT + keep_at, empty, 0)) {
                m->dl[i] = MM_MASKS_AT + keep_at + off; count++;
            }
            continue;
        }
        if (seg != 0xA || id == 0 || id >= MM_OBJ_COUNT) continue;
        u32 olen = 0;
        u8 *obj = file_at(rom, len, be32(objs + 8 * id), &olen);
        if (!obj) continue;
        if (off < olen && at + olen <= MM_MASKS_ROOM && relocate(obj, olen, 0xA, off, MM_MASKS_AT + at, empty, 0)) {
            memcpy(img + at, obj, olen);
            m->dl[i] = MM_MASKS_AT + at + off; count++;
            at = (at + olen + 15) & ~15u;
        }
        free(obj);
    }
    put32(img + 4, at);
    m->img = img; m->size = at; img = NULL;
out:
    free(img); free(keep); free(code); free(rom);
    if (!count) mm_masks_free(m);
    return count;
}

int mm_masks_place(n64 *n, const mm_masks *m) {
    if (!m->img) return 0;
    u8 *r = n->rdram + MM_MASKS_AT;
    if (memcmp(r, m->img, 8) == 0) return 1;
    int ours = memcmp(r, "SPMM", 4) == 0;
    if (!ours)
        for (u32 i = 0; i < m->size; i += 4)
            if (r[i] | r[i + 1] | r[i + 2] | r[i + 3]) return 0;
    memcpy(r, m->img, m->size);       /* an older copy's longer tail is never reached */
    return 1;
}
