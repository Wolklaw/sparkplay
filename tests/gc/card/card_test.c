/* The memory card's EXI protocol, driven the way a game does: immediate transfers on
 * channel 0 with chip select 1. Build: see `make gc-card-test`. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define SGC_INTERNAL
#include "sparkgc.h"
#include "gc/gc.h"

static gc *g;
#define EXI 0x0C006800u
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static void sel(int on) { gc_write(g, EXI, on ? (1u << 7) : 0, 4); }
static void imm_w(u32 d, int n) { gc_write(g, EXI + 0x10, d, 4); gc_write(g, EXI + 0xC, 1 | ((n - 1) << 4) | (1 << 2), 4); }
static u32 imm_r(int n) { gc_write(g, EXI + 0xC, 1 | ((n - 1) << 4), 4); return gc_read(g, EXI + 0x10, 4); }
static void cmd_addr(u8 c, u32 a) {                     /* command + 4 address bytes */
    imm_w((u32)c << 24 | (a >> 17 & 0x7F) << 16 | (a >> 9 & 0xFF) << 8 | (a >> 7 & 3), 4);
    imm_w((a & 0x7F) << 24, 1);
}

int main(int argc, char **argv) {
    char err[256];
    sgc_core *c = sgc_open(argv[1], err, sizeof err);
    if (!c) { printf("open: %s\n", err); return 1; }
    g = sgc_machine(c);
    CHECK(!(gc_read(g, EXI, 4) & 0x1000));
    sgc_card_insert(c, NULL, 0);
    CHECK(gc_read(g, EXI, 4) & 0x1000);
    sel(1); imm_w(0, 2); CHECK(imm_r(4) == 0x10); sel(0);
    sel(1); imm_w(0x83000000u, 2); CHECK((imm_r(1) >> 24) == 0x00); sel(0);   /* locked until the game unlocks it */
    /* erase sector 1, program a page, read it back */
    sel(1); imm_w(0xF1000000u | (0x2000u >> 17 << 16) | ((0x2000u >> 9 & 0xFF) << 8), 3); sel(0);
    CHECK(sgc_card_dirty(c));
    sel(1); cmd_addr(0xF2, 0x2000 + 0x80);
    for (int i = 0; i < 4; i++) imm_w(0x01020304u + i * 0x04040404u, 4);
    sel(0);
    sel(1); cmd_addr(0x52, 0x2000 + 0x80); imm_w(0, 4);
    CHECK(imm_r(4) == 0x01020304u);
    CHECK(imm_r(4) == 0x05060708u);
    sel(0);
    static u8 img[GC_CARD_SIZE];
    CHECK(sgc_card_take(c, img, sizeof img));
    CHECK(img[0x2080] == 1 && img[0x2081] == 2 && img[0x2000] == 0xFF && !sgc_card_dirty(c));
    sgc_close(c);
    printf(fails ? "%d failed\n" : "card: all passed\n", fails);
    return fails != 0;
}
