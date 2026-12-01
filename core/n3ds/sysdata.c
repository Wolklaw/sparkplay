/*
 * Stand-ins for console data that games expect to find, made here instead of taken
 * from a console: the Mii database a console keeps in shared extra data F000000B,
 * holding one Personal Mii, and the Mii resources system title 0004009B00010202.
 *
 * Layouts follow public documentation (3dbrew's RomFS and CFL_DB pages, kinnay's
 * Mii data notes). The content is our own: a plain default Mii named "Player" and
 * an empty resource file, enough for games that only check that they're there.
 */
#include "n3ds.h"

#include <stdlib.h>
#include <string.h>

/* CRC-16 with polynomial 0x1021 and start value 0 (XMODEM), as the database uses */
static u16 crc16(const u8 *b, u32 n) {
    u16 c = 0;
    for (u32 i = 0; i < n; i++) {
        c ^= (u16)(b[i] << 8);
        for (int k = 0; k < 8; k++) c = (c & 0x8000) ? (u16)((c << 1) ^ 0x1021) : (u16)(c << 1);
    }
    return c;
}

static void put16le(u8 *b, u16 v) { b[0] = (u8)v; b[1] = (u8)(v >> 8); }
static void put16be(u8 *b, u16 v) { b[0] = (u8)(v >> 8); b[1] = (u8)v; }
static void put32le(u8 *b, u32 v) { put16le(b, (u16)v); put16le(b + 2, (u16)(v >> 16)); }

/* A Mii in the 3DS's 0x5C-byte format, with plain middle-of-the-range features */
static void default_mii(u8 *m) {
    static const char name[] = "Player";
    memset(m, 0, 0x5C);
    m[0] = 3;                                     /* format version */
    m[1] = 1;                                     /* may be copied */
    m[3] = 0x30;                                  /* made on a 3DS */
    memcpy(m + 4, "SPRK\0\0\0\1", 8);             /* author id: ours, not a console's */
    put16be(m + 0x0C, 0x80AB);                    /* Mii id: a normal Mii, then a timestamp */
    put16be(m + 0x0E, 0xCDEF);
    memcpy(m + 0x10, "\x02SPRAK", 6);             /* a locally administered MAC address */
    put16le(m + 0x18, 1 << 1 | 1 << 5 | 4 << 10); /* male, born 1 January, favourite colour */
    for (int i = 0; name[i]; i++) put16le(m + 0x1A + 2 * i, (u16)name[i]);   /* UTF-16 */
    m[0x2E] = 64;                                 /* height */
    m[0x2F] = 64;                                 /* build */
    put16le(m + 0x30, 1 << 5 | 2 << 1);                          /* face shape, skin */
    put16le(m + 0x32, 1 << 8 | 33);                              /* hair style, colour */
    put16le(m + 0x34, 3 << 13 | 4 << 9 | 0 << 6 | 2);            /* eyes */
    put16le(m + 0x36, 12 << 9 | 2 << 5 | 4);
    put16le(m + 0x38, 3 << 12 | 4 << 8 | 1 << 5 | 6);            /* eyebrows */
    put16le(m + 0x3A, 10 << 9 | 2 << 5 | 6);
    put16le(m + 0x3C, 9 << 9 | 4 << 5 | 1);                      /* nose */
    put16le(m + 0x3E, 3 << 13 | 4 << 9 | 0 << 6 | 23);           /* mouth */
    put16le(m + 0x40, 0 << 5 | 13);
    put16le(m + 0x42, 10 << 10 | 4 << 6);                        /* beard, moustache */
    put16le(m + 0x44, 10 << 11 | 4 << 7);
    put16le(m + 0x46, 20 << 10 | 2 << 5 | 4 << 1);               /* glasses, mole */
}

#define DB_SIZE 310560u

/* CFL_DB.dat: the Personal Mii, then the Mii list (3000 empty slots), each part
 * closed by a big-endian CRC over everything before it in that part */
u8 *sysdata_mii_db(u32 *size) {
    u8 *d = calloc(1, DB_SIZE);
    if (!d) return NULL;
    memcpy(d, "CFOG\0\1\0\0", 8);
    default_mii(d + 8);
    memcpy(d + 0x23F8, "CFHE\xff\xff\xff\xff", 8);
    for (u32 i = 0; i < 3000; i++) memcpy(d + 0x2400 + 14 * i + 10, "\xff\x7f\xff\x7f", 4);
    put16be(d + 0xC81E, crc16(d, 0xC81E));
    memcpy(d + 0xC820, "CFRA", 4);
    put16be(d + 0xE4BE, crc16(d + 0xC820, 0xE4BE - 0xC820));
    *size = DB_SIZE;
    return d;
}

/* The RomFS name hash: start from the parent directory's offset, then rotate and mix
 * in each UTF-16 unit */
static u32 romfs_hash(u32 parent, const char *name) {
    u32 v = parent ^ 123456789u;
    for (; *name; name++) v = (v >> 5 | v << 27) ^ (u8)*name;
    return v;
}

/* A level 3 RomFS holding one file in its root, the way system titles are read */
static u8 *romfs_one_file(const char *name, u32 file_size, u32 *size) {
    enum { NB = 3, HDR = 0x28, DH = HDR, DM = DH + 4 * NB, FH = DM + 0x18, FM = FH + 4 * NB };
    u32 name_len = (u32)strlen(name) * 2, fm_len = (0x20 + name_len + 3) & ~3u;
    u32 data = (FM + fm_len + 15) & ~15u, total = data + file_size;
    u8 *b = calloc(1, total);
    if (!b) return NULL;
    const u32 hdr[10] = {HDR, DH, 4 * NB, DM, 0x18, FH, 4 * NB, FM, fm_len, data};
    for (int i = 0; i < 10; i++) put32le(b + 4 * i, hdr[i]);
    for (int i = 0; i < NB; i++) put32le(b + DH + 4 * i, ~0u), put32le(b + FH + 4 * i, ~0u);
    put32le(b + DH + 4 * (romfs_hash(0, "") % NB), 0);             /* the root, at 0 */
    /* root: parent 0, no sibling, no subdirectory, first file at 0, no hash chain, no name */
    const u32 root[6] = {0, ~0u, ~0u, 0, ~0u, 0};
    for (int i = 0; i < 6; i++) put32le(b + DM + 4 * i, root[i]);
    put32le(b + FH + 4 * (romfs_hash(0, name) % NB), 0);           /* the file, at 0 */
    u8 *f = b + FM;   /* parent, sibling, data offset (u64), size (u64), hash chain, name */
    put32le(f, 0);
    put32le(f + 4, ~0u);
    put32le(f + 0x10, file_size);
    put32le(f + 0x18, ~0u);
    put32le(f + 0x1C, name_len);
    for (u32 i = 0; name[i]; i++) put16le(f + 0x20 + 2 * i, (u16)(u8)name[i]);
    *size = total;
    return b;
}

/* Mii resources: games that only make sure the archive and its file exist get an
 * empty one (Mario Maker), since the shapes and textures in it are Nintendo's */
u8 *sysdata_mii_res(u32 *size) { return romfs_one_file("CFL_Res.dat", 0x1000, size); }
