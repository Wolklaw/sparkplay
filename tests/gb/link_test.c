/* Link cable and save state checks for the Game Boy core, with two tiny hand-assembled ROMs.
 * The master (internal clock) sends 0, 1, 2 ... 63; the slave (external clock) stores what it
 * gets and answers with that byte + 0x80. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/gb/gb_int.h"

static const uint8_t MASTER[] = {
    0xF3, 0x06, 0x00, 0x21, 0x00, 0xC1,             /* DI; LD B,0; LD HL,C100      */
    0x78, 0xE0, 0x01, 0x3E, 0x81, 0xE0, 0x02,       /* loop: SB=B; SC=81           */
    0xF0, 0x02, 0xCB, 0x7F, 0x20, 0xFA,             /* wait for SC bit 7 to clear  */
    0xF0, 0x01, 0x22,                               /* (HL+) = SB                  */
    0x0E, 0x40, 0x0D, 0x20, 0xFD,                   /* delay: the slave re-arms    */
    0x04, 0x78, 0xFE, 0x40, 0x20, 0xE5,             /* B++; until B == 64          */
    0x3E, 0x01, 0xEA, 0x00, 0xC0, 0x18, 0xFE,       /* C000 = 1; halt here         */
};
static const uint8_t SLAVE[] = {
    0xF3, 0x3E, 0x80, 0xE0, 0x01, 0x21, 0x00, 0xC1, /* DI; SB=80; LD HL,C100       */
    0x3E, 0x80, 0xE0, 0x02,                         /* arm: SC=80 (external clock) */
    0xF0, 0x02, 0xCB, 0x7F, 0x20, 0xFA,             /* wait                        */
    0xF0, 0x01, 0x22, 0xC6, 0x80, 0xE0, 0x01,       /* (HL+)=SB; SB=SB+80          */
    0x18, 0xED,                                     /* JR arm                      */
};

static uint8_t *make_rom(const uint8_t *code, size_t n)
{
    uint8_t *r = calloc(1, 0x8000);
    r[0x100] = 0x00; r[0x101] = 0xC3; r[0x102] = 0x50; r[0x103] = 0x01;   /* NOP; JP 0150 */
    memcpy(r + 0x134, "LINKTEST", 8);
    uint8_t x = 0;
    for (int i = 0x134; i <= 0x14C; i++) x = x - r[i] - 1;
    r[0x14D] = x;
    memcpy(r + 0x150, code, n);
    return r;
}

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static uint64_t fb_hash(gb_core *g)
{
    int w, h;
    const uint32_t *fb = gb_framebuffer(g, &w, &h);
    uint64_t x = 1469598103934665603ULL;
    for (int i = 0; i < w * h; i++) { x ^= fb[i]; x *= 1099511628211ULL; }
    for (int i = 0; i < 0x2000; i++) { x ^= g->s.wram[i]; x *= 1099511628211ULL; }
    return x ^ g->s.pc ^ ((uint64_t)g->s.dots << 16);
}

int main(void)
{
    uint8_t *rm = make_rom(MASTER, sizeof MASTER), *rs = make_rom(SLAVE, sizeof SLAVE);
    CHECK(gb_detect(rm, 0x8000) == SC_GB, "detect");

    /* 1. linked exchange */
    gb_core *pair[2] = { gb_create(rm, 0x8000, NULL, 0, 0), gb_create(rs, 0x8000, NULL, 0, 0) };
    CHECK(gb_link(pair, 2) == 0, "link");
    for (int f = 0; f < 30; f++) gb_run_frame_linked(pair, 2);
    CHECK(pair[0]->s.wram[0] == 1, "master did not finish 64 exchanges");
    int bad = 0;
    for (int k = 0; k < 64; k++) {
        uint8_t got_m = pair[0]->s.wram[0x100 + k], got_s = pair[1]->s.wram[0x100 + k];
        uint8_t want_m = k == 0 ? 0x80 : (uint8_t)(k - 1 + 0x80);
        if (got_m != want_m || got_s != k) {
            if (bad++ < 4) printf("  exchange %d: master got %02X (want %02X), slave got %02X\n", k, got_m, want_m, got_s);
        }
    }
    CHECK(bad == 0, "%d of 64 exchanges wrong", bad);
    long drift = (long)pair[0]->s.dots - (long)pair[1]->s.dots;
    CHECK(drift < 512 && drift > -512, "cores drifted %ld dots apart", drift);

    /* 2. unlinked master reads FF */
    gb_unlink(pair[0]);
    CHECK(pair[0]->peer == NULL && pair[1]->peer == NULL, "unlink clears both sides");
    gb_core *solo = gb_create(rm, 0x8000, NULL, 0, 0);
    for (int f = 0; f < 30; f++) gb_run_frame(solo);
    CHECK(solo->s.wram[0] == 1 && solo->s.wram[0x100] == 0xFF && solo->s.wram[0x13F] == 0xFF,
          "no peer: master should read FF");

    /* 3. save state: constant size, round trip is deterministic */
    size_t sz = gb_state_size(solo);
    uint8_t *st = malloc(sz);
    CHECK(gb_state_save(solo, st, sz) == sz, "state save size");
    for (int f = 0; f < 10; f++) gb_run_frame(solo);
    uint64_t h1 = fb_hash(solo);
    CHECK(gb_state_load(solo, st, sz) == 0, "state load");
    for (int f = 0; f < 10; f++) gb_run_frame(solo);
    CHECK(fb_hash(solo) == h1, "state round trip diverged");
    st[0] ^= 1;
    CHECK(gb_state_load(solo, st, sz) != 0, "corrupt state accepted");
    CHECK(gb_state_load(solo, st, sz - 1) != 0, "short state accepted");
    CHECK(gb_state_size(pair[1]) == sz, "state size differs between games");

    /* 4. audio comes out at about 48 kHz */
    int16_t buf[8192 * 2];
    size_t total = 0;
    gb_audio(solo, buf, 8192);
    for (int f = 0; f < 60; f++) { gb_run_frame(solo); total += gb_audio(solo, buf, 8192); }
    CHECK(total > 47000 && total < 49000, "audio frames per second: %zu", total);

    /* 5. MBC3 + RTC battery save: 32 KiB RAM + 48-byte clock, survives a round trip */
    uint8_t *rc = make_rom(MASTER, sizeof MASTER);
    rc[0x147] = 0x10; rc[0x149] = 0x03;
    { uint8_t x = 0; for (int i = 0x134; i <= 0x14C; i++) x = x - rc[i] - 1; rc[0x14D] = x; }
    gb_core *c = gb_create(rc, 0x8000, NULL, 0, 0);
    CHECK(gb_save_size(c) == 0x8000 + 48, "MBC3 save size %zu", gb_save_size(c));
    gb_bus_write(c, 0x0000, 0x0A);                  /* RAM on */
    gb_bus_write(c, 0x4000, 0x02);                  /* bank 2 */
    gb_bus_write(c, 0xA123, 0x5A);
    gb_bus_write(c, 0x4000, 0x0A);                  /* RTC hours */
    gb_bus_write(c, 0xA000, 7);
    CHECK(gb_save_dirty(c), "save not dirty after a write");
    CHECK(!gb_save_dirty(c), "dirty flag not cleared after reading it");
    uint8_t *sv = malloc(gb_save_size(c));
    size_t n = gb_save_get(c, sv, gb_save_size(c));
    gb_core *c2 = gb_create(rc, 0x8000, NULL, 0, 0);
    CHECK(gb_save_put(c2, sv, n) == 0, "save put");
    gb_bus_write(c2, 0x0000, 0x0A);
    gb_bus_write(c2, 0x4000, 0x02);
    CHECK(gb_bus_read(c2, 0xA123) == 0x5A, "cart RAM lost in save round trip");
    gb_bus_write(c2, 0x6000, 0); gb_bus_write(c2, 0x6000, 1);   /* latch */
    gb_bus_write(c2, 0x4000, 0x0A);
    CHECK(gb_bus_read(c2, 0xA000) == 7, "RTC hours lost in save round trip");
    gb_set_rtc_offset(c2, 3600);                    /* one hour ahead */
    gb_bus_write(c2, 0x6000, 0); gb_bus_write(c2, 0x6000, 1);
    CHECK(gb_bus_read(c2, 0xA000) == 8, "RTC offset not applied (%d)", gb_bus_read(c2, 0xA000));
    gb_destroy(c); gb_destroy(c2); free(rc); free(sv);

    gb_destroy(pair[0]); gb_destroy(pair[1]); gb_destroy(solo);
    free(rm); free(rs); free(st);
    printf(fails ? "link_test: %d failure(s)\n" : "link_test: all passed\n", fails);
    return fails != 0;
}
