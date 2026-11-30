/* Link cable checks for the GBA core: multiplayer with 2 and 4 consoles, normal 32-bit mode,
 * an unlinked transfer, and a save state round trip. The ROM is just "b ." -- the test drives
 * the serial registers from outside through the bus, the way a game's code would. */
#define GBA_INTERNAL
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/gba/gba.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static uint8_t *make_rom(void) {
    uint8_t *r = calloc(1, 0x1000);
    wr32(r, 0xEAFFFFFE);                       /* b . */
    memcpy(r + 0xA0, "LINKTEST", 8);
    memcpy(r + 0xAC, "LNKT", 4);
    r[0xB2] = 0x96;
    uint8_t chk = 0;
    for (int i = 0xA0; i <= 0xBC; i++) chk = (uint8_t)(chk - r[i]);
    r[0xBD] = (uint8_t)(chk - 0x19);
    return r;
}

static void multi_setup(G *g, uint16_t send) {
    bus_write16(g, 0x04000134, 0x0000);        /* RCNT: serial mode */
    bus_write16(g, 0x04000128, 0x6003);        /* multiplayer, 115200 bps, IRQ on */
    bus_write16(g, 0x0400012A, send);          /* SIOMLT_SEND */
    bus_write16(g, 0x04000202, 0xFFFF);        /* clear IF */
}

static void multi_round(G **c, int n, const char *label) {
    static const uint16_t sends[4] = {0x1111, 0x2222, 0x3333, 0x4444};
    gba_link(c, n);
    for (int i = 0; i < n; i++) multi_setup(c[i], sends[i]);
    for (int i = 0; i < n; i++) {
        uint16_t cnt = bus_read16(c[i], 0x04000128);
        CHECK(((cnt >> 4) & 3) == i, "%s: player %d reads ID %d", label, i, (cnt >> 4) & 3);
        CHECK(((cnt >> 2) & 1) == (i != 0), "%s: player %d SI bit wrong", label, i);
        CHECK(cnt & 8, "%s: player %d SD bit not set", label, i);
    }
    /* a child cannot start a transfer */
    bus_write16(c[n - 1], 0x04000128, 0x6083);
    CHECK(!c[n - 1]->s.sio_active, "%s: child started a transfer", label);
    bus_write16(c[0], 0x04000128, 0x6083);     /* parent: start */
    for (int i = 0; i < n; i++)
        CHECK(bus_read16(c[i], 0x04000128) & 0x80, "%s: player %d not busy after start", label, i);
    gba_run_frame_linked(c, n);
    for (int i = 0; i < n; i++) {
        CHECK(!(bus_read16(c[i], 0x04000128) & 0x80), "%s: player %d still busy", label, i);
        CHECK(bus_read16(c[i], 0x04000202) & IRQ_SERIAL, "%s: player %d got no serial IRQ", label, i);
        for (int k = 0; k < 4; k++) {
            uint16_t want = k < n ? sends[k] : 0xFFFF;
            uint16_t got = bus_read16(c[i], 0x04000120 + 2 * k);
            CHECK(got == want, "%s: player %d SIOMULTI%d = %04x, want %04x", label, i, k, got, want);
        }
    }
    for (int i = 0; i < n; i++) gba_unlink(c[i]);
}

int main(void) {
    uint8_t *rom = make_rom();
    G *c[4];
    for (int i = 0; i < 4; i++) {
        c[i] = gba_create(rom, 0x1000, NULL, 0, 0);
        if (!c[i]) { printf("FAIL: create\n"); return 1; }
        gba_run_frame(c[i]);
    }

    multi_round(c, 2, "2 players");
    multi_round(c, 4, "4 players");
    multi_round(c, 3, "3 players");

    /* repeated trades, like a game exchanging a Pokemon block word by word */
    gba_link(c, 2);
    int bad = 0;
    for (int w = 0; w < 200; w++) {
        multi_setup(c[0], (uint16_t)w);
        multi_setup(c[1], (uint16_t)(0x8000 | w));
        bus_write16(c[0], 0x04000128, 0x6083);
        gba_run_frame_linked(c, 2);
        if (bus_read16(c[0], 0x04000122) != (0x8000 | w) || bus_read16(c[1], 0x04000120) != w) bad++;
    }
    CHECK(bad == 0, "200 word exchange: %d words wrong", bad);

    /* normal mode, 32-bit: player 0 drives the clock, player 1 waits on the external clock */
    bus_write16(c[0], 0x04000134, 0);
    bus_write16(c[1], 0x04000134, 0);
    bus_write16(c[1], 0x04000128, 0x5000);     /* 32-bit, external clock, IRQ */
    bus_write16(c[1], 0x04000120, 0xBEEF);
    bus_write16(c[1], 0x04000122, 0xDEAD);
    bus_write16(c[1], 0x04000128, 0x5080);     /* armed */
    bus_write16(c[0], 0x04000128, 0x5003);     /* 32-bit, internal 2 MHz, IRQ */
    bus_write16(c[0], 0x04000120, 0x5678);
    bus_write16(c[0], 0x04000122, 0x1234);
    bus_write16(c[0], 0x04000202, 0xFFFF);
    bus_write16(c[1], 0x04000202, 0xFFFF);
    bus_write16(c[0], 0x04000128, 0x5083);     /* go */
    gba_run_frame_linked(c, 2);
    uint32_t got0 = bus_read16(c[0], 0x04000120) | (uint32_t)bus_read16(c[0], 0x04000122) << 16;
    uint32_t got1 = bus_read16(c[1], 0x04000120) | (uint32_t)bus_read16(c[1], 0x04000122) << 16;
    CHECK(got0 == 0xDEADBEEF, "normal: player 0 got %08x", got0);
    CHECK(got1 == 0x12345678, "normal: player 1 got %08x", got1);
    CHECK(!(bus_read16(c[1], 0x04000128) & 0x80), "normal: player 1 still armed");
    CHECK(bus_read16(c[1], 0x04000202) & IRQ_SERIAL, "normal: player 1 got no IRQ");
    gba_unlink(c[0]);
    CHECK(c[1]->link_n == 0, "unlink of a pair leaves the other linked");

    /* unlinked multiplayer start completes alone */
    multi_setup(c[2], 0x7777);
    bus_write16(c[2], 0x04000128, 0x6083);
    gba_run_frame(c[2]);
    CHECK(bus_read16(c[2], 0x04000120) == 0x7777 && bus_read16(c[2], 0x04000122) == 0xFFFF,
          "solo transfer: %04x %04x", bus_read16(c[2], 0x04000120), bus_read16(c[2], 0x04000122));

    /* save state round trip: constant size, restores exactly */
    size_t n = gba_state_size(c[0]);
    uint8_t *a = malloc(n), *b = malloc(n);
    CHECK(gba_state_save(c[0], a, n) == n, "state save size");
    for (int f = 0; f < 5; f++) gba_run_frame(c[0]);
    CHECK(gba_state_load(c[0], a, n) == 0, "state load");
    gba_state_save(c[0], b, n);
    CHECK(!memcmp(a, b, n), "state differs after load");
    CHECK(gba_state_load(c[0], a, n - 1) != 0, "short state accepted");

    for (int i = 0; i < 4; i++) gba_destroy(c[i]);
    free(rom); free(a); free(b);
    printf(fails ? "link_test: %d failure(s)\n" : "link_test: all passed\n", fails);
    return fails != 0;
}
