/* Checks the high-level BIOS calls against hand-built inputs with known answers. */
#define GBA_INTERNAL
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/gba/gba.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static void put(G *g, u32 a, const u8 *d, size_t n) { for (size_t i = 0; i < n; i++) bus_write8(g, a + (u32)i, d[i]); }
static int same(G *g, u32 a, const char *want, size_t n) {
    for (size_t i = 0; i < n; i++) if (bus_read8(g, a + (u32)i) != (u8)want[i]) return 0;
    return 1;
}
static void swi(G *g, u32 n, u32 r0, u32 r1, u32 r2, u32 r3) {
    g->s.r[0] = r0; g->s.r[1] = r1; g->s.r[2] = r2; g->s.r[3] = r3;
    hle_swi(g, n);
}

int main(void) {
    u8 *rom = calloc(1, 0x1000);
    wr32(rom, 0xEAFFFFFE);
    rom[0xB2] = 0x96;
    u8 chk = 0;
    for (int i = 0xA0; i <= 0xBC; i++) chk = (u8)(chk - rom[i]);
    rom[0xBD] = (u8)(chk - 0x19);
    G *g = gba_create(rom, 0x1000, NULL, 0, 0);
    const u32 SRC = 0x02000000, DST = 0x02010000, VR = 0x06000000;

    /* LZ77: "ABC" then a 9-byte back reference at distance 3 */
    const u8 lz[] = {0x10, 12, 0, 0, 0x10, 'A', 'B', 'C', 0x60, 0x02};
    put(g, SRC, lz, sizeof lz);
    swi(g, 0x11, SRC, DST, 0, 0);
    CHECK(same(g, DST, "ABCABCABCABC", 12), "LZ77Wram");
    swi(g, 0x12, SRC, VR, 0, 0);
    CHECK(same(g, VR, "ABCABCABCABC", 12), "LZ77Vram");
    /* overlapping distance-1 run through the VRAM halfword buffer */
    const u8 lz1[] = {0x10, 8, 0, 0, 0x40, 'Z', 0x40, 0x00};
    put(g, SRC, lz1, sizeof lz1);
    swi(g, 0x12, SRC, VR + 0x100, 0, 0);
    CHECK(same(g, VR + 0x100, "ZZZZZZZZ", 8), "LZ77Vram distance 1");

    /* RL: run of 5 'A' then literal 'B' */
    const u8 rl[] = {0x30, 6, 0, 0, 0x82, 'A', 0x00, 'B'};
    put(g, SRC, rl, sizeof rl);
    swi(g, 0x14, SRC, DST, 0, 0);
    CHECK(same(g, DST, "AAAAAB", 6), "RLWram");
    swi(g, 0x15, SRC, VR + 0x200, 0, 0);
    CHECK(same(g, VR + 0x200, "AAAAAB", 6), "RLVram");

    /* Huffman 8-bit, two leaves: 0 -> 'X', 1 -> 'Y'; stream 0101 */
    const u8 hf[] = {0x28, 4, 0, 0, 0x01, 0xC0, 'X', 'Y', 0, 0, 0, 0x50};
    put(g, SRC, hf, sizeof hf);
    swi(g, 0x13, SRC, DST, 0, 0);
    CHECK(same(g, DST, "XYXY", 4), "Huff");

    /* Diff8 / Diff16 */
    const u8 d8[] = {0x81, 4, 0, 0, 1, 1, 1, 1};
    put(g, SRC, d8, sizeof d8);
    swi(g, 0x16, SRC, DST, 0, 0);
    CHECK(same(g, DST, "\1\2\3\4", 4), "Diff8Wram");
    const u8 d16[] = {0x82, 4, 0, 0, 0x00, 0x01, 0x00, 0x01};
    put(g, SRC, d16, sizeof d16);
    swi(g, 0x18, SRC, DST, 0, 0);
    CHECK(bus_read16(g, DST) == 0x100 && bus_read16(g, DST + 2) == 0x200, "Diff16");

    /* BitUnPack 4 -> 8 bits, offset 0 */
    const u8 bu_src[] = {0x21, 0x43};
    const u8 bu_info[] = {2, 0, 4, 8, 0, 0, 0, 0};
    put(g, SRC, bu_src, 2);
    put(g, SRC + 0x40, bu_info, 8);
    swi(g, 0x10, SRC, DST, SRC + 0x40, 0);
    CHECK(bus_read32(g, DST) == 0x04030201, "BitUnPack %08x", bus_read32(g, DST));

    /* CpuSet 32-bit fill, CpuFastSet copy rounds up to 8 words */
    bus_write32(g, SRC, 0xCAFEBABE);
    swi(g, 0x0B, SRC, DST, (1u << 24) | (1u << 26) | 3, 0);
    CHECK(bus_read32(g, DST + 8) == 0xCAFEBABE && bus_read32(g, DST + 12) != 0xCAFEBABE, "CpuSet fill");
    for (u32 i = 0; i < 8; i++) bus_write32(g, SRC + 4 * i, i + 1);
    swi(g, 0x0C, SRC, DST + 0x100, 1, 0);
    CHECK(bus_read32(g, DST + 0x100 + 28) == 8, "CpuFastSet rounds up");
    swi(g, 0x0B, 0x00000000, DST + 0x200, 4, 0);   /* source in BIOS: ignored */
    CHECK(bus_read32(g, DST + 0x200) == 0, "CpuSet from BIOS was not blocked");

    /* math */
    swi(g, 0x06, (u32)-7, 2, 0, 0);
    CHECK((s32)g->s.r[0] == -3 && (s32)g->s.r[1] == -1 && g->s.r[3] == 3, "Div");
    swi(g, 0x07, 2, (u32)-7, 0, 0);
    CHECK((s32)g->s.r[0] == -3, "DivArm");
    swi(g, 0x08, 144, 0, 0, 0);
    CHECK(g->s.r[0] == 12, "Sqrt");
    swi(g, 0x08, 0xFFFFFFFF, 0, 0, 0);
    CHECK(g->s.r[0] == 0xFFFF, "Sqrt max");
    swi(g, 0x0A, 0, 1, 0, 0);
    CHECK(g->s.r[0] == 0x4000, "ArcTan2 90deg = %x", g->s.r[0]);
    swi(g, 0x0A, 0x100, 0x100, 0, 0);
    CHECK(g->s.r[0] >= 0x1FF0 && g->s.r[0] <= 0x2010, "ArcTan2 45deg = %x", g->s.r[0]);
    swi(g, 0x0A, (u32)-0x100, 0, 0, 0);
    CHECK(g->s.r[0] == 0x8000, "ArcTan2 180deg = %x", g->s.r[0]);
    swi(g, 0x0D, 0, 0, 0, 0);
    CHECK(g->s.r[0] == 0xBAAE187F, "GetBiosChecksum");

    /* BgAffineSet: no rotation, scale 1.0, centre (8,8) at origin 0x1000 */
    u8 bg[20] = {0};
    wr32(bg, 0x1000); wr32(bg + 4, 0x1000);
    wr16(bg + 8, 8); wr16(bg + 10, 8); wr16(bg + 12, 0x100); wr16(bg + 14, 0x100); wr16(bg + 16, 0);
    put(g, SRC, bg, 20);
    swi(g, 0x0E, SRC, DST, 1, 0);
    CHECK(bus_read16(g, DST) == 0x100 && bus_read16(g, DST + 2) == 0 && bus_read16(g, DST + 6) == 0x100 &&
          bus_read32(g, DST + 8) == 0x800, "BgAffineSet");
    /* ObjAffineSet: 90 degrees */
    u8 ob[8] = {0};
    wr16(ob, 0x100); wr16(ob + 2, 0x100); wr16(ob + 4, 0x4000);
    put(g, SRC, ob, 8);
    swi(g, 0x0F, SRC, DST, 1, 2);
    CHECK(bus_read16(g, DST) == 0 && (s16)bus_read16(g, DST + 2) == -0x100 && bus_read16(g, DST + 4) == 0x100,
          "ObjAffineSet %d %d %d", (s16)bus_read16(g, DST), (s16)bus_read16(g, DST + 2), (s16)bus_read16(g, DST + 4));

    /* MidiKey2Freq: key 180 = base frequency, one octave down halves it */
    bus_write32(g, SRC + 4, 0x10000000);
    swi(g, 0x1F, SRC, 180, 0, 0);
    CHECK(g->s.r[0] == 0x10000000, "MidiKey2Freq %08x", g->s.r[0]);
    swi(g, 0x1F, SRC, 168, 0, 0);
    CHECK(g->s.r[0] >= 0x07FFFFF0 && g->s.r[0] <= 0x08000010, "MidiKey2Freq octave %08x", g->s.r[0]);

    /* IntrWait with the flag already raised returns at once; otherwise halts */
    wr16(g->s.iwram + 0x7FF8, 1);
    g->s.halted = 0;
    swi(g, 0x04, 0, 1, 0, 0);
    CHECK(!g->s.halted && rd16(g->s.iwram + 0x7FF8) == 0, "IntrWait with flag set");
    swi(g, 0x05, 0, 0, 0, 0);
    CHECK(g->s.halted == 1 && bus_read16(g, 0x04000208) == 1, "VBlankIntrWait halts with IME on");

    gba_destroy(g);
    free(rom);
    printf(fails ? "swi_test: %d failure(s)\n" : "swi_test: all passed\n", fails);
    return fails != 0;
}
