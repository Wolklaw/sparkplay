/* Twilight Princess (US, GameCube): 16:9, and the switches of tp_extra.h. And The Wind Waker's
 * 16:9 and autosave (ww_enh.h).
 *
 * The game's camera takes its shape from one number, so a wider number there gives a wider
 * view, and what the game leaves out because it's off screen follows it too. The picture is
 * still 608 x 448 and gets stretched to 16:9 when it's shown, so everything that isn't the
 * world has to be squeezed first, or it would look fat: gx_gl.c does that to the flat
 * drawing (menus, the heads-up display, text) and the 3D pieces in menus. What's left are the
 * few marks the game puts on the flat layer over something in the world (aiming sights, the
 * shop's cursor): their places are worked out by a routine of ours in memory the game
 * doesn't use.
 *
 * Every word is checked before it's changed, so another version of the game, or a changed
 * one, is left as it is. The changes are made again every field, and taken back when 16:9
 * is turned off; the switches work the same way. */
#include "gc/gc.h"

#define ASPECT43  0x3FADB6DBu                           /* 608 / 448 */
#define ASPECT169 0x3FE79E79u                           /* 4/3 of it */

static u32 rd(gc *g, u32 va) {
    const u8 *p = g->mem1 + (va & 0x1FFFFFF);
    return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3];
}
static void wr(gc *g, u32 va, u32 v) {
    u8 *p = g->mem1 + (va & 0x1FFFFFF);
    p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v;
    gc_dirty(g, va & 0x1FFFFFF, 4);
}
/* a word that's `off` or `on`; 0 if it's something else */
static int put(gc *g, u32 va, u32 off, u32 on, int want) {
    u32 v = rd(g, va);
    if (v != off && v != on) return 0;
    if (v != (want ? on : off)) wr(g, va, want ? on : off);
    return 1;
}

#include "gc/tp_extra.h"

/* ── 16:9 ── */
#define PROJECT 0x80015310u                             /* mDoLib_project: where a place in the world is on the screen */
#define CAVE    0x80002C00u
static u32 bl(u32 at, u32 to) { return 0x48000001u | ((to - at) & 0x3FFFFFCu); }

/* r3 place, r4 result: the game's own routine, then x pulled from the middle by 4/3 */
static const u32 cave[] = {
    0x7C0802A6, 0x90010004, 0x9421FFF0, 0x90810008, 0,  /* mflr r0; stw r0,4(r1); stwu r1,-16(r1); stw r4,8(r1); bl PROJECT */
    0x80810008, 0xC0040000, 0xC0228194, 0xEC000828,     /* lwz r4,8(r1); lfs f0,0(r4); lfs f1,304; fsubs f0,f0,f1 */
    0xC0429F04, 0xEC0008BA, 0xD0040000, 0x38210010,     /* lfs f2,4/3; fmadds f0,f0,f2,f1; stfs f0,0(r4); addi r1,r1,16 */
    0x80010004, 0x7C0803A6, 0x4E800020,                 /* lwz r0,4(r1); mtlr r0; blr */
};
#define NCAVE (sizeof cave / sizeof *cave)

static const u32 marks[] = {
    0x8015F318,                                         /* bow, slingshot and clawshot sights */
    0x80199134, 0x80199994, 0x80199A6C, 0x80199AFC,     /* the shop's cursor */
    0x8026113C,                                         /* what's collected against the clock */
};

/* The same in the parts the game loads from the disc as it goes: the gale boomerang's
 * marks (46) and the balloon game's points (159) */
static void modules(gc *g, int want) {
    u32 h = rd(g, 0x800030C8);
    for (int n = 0; h && n < 400; n++) {
        if (h < 0x80003000u || h >= 0x81800000u - 0x50) return;
        u32 id = rd(g, h), nsec = rd(g, h + 12), sec = rd(g, h + 16);
        if ((id == 46 || id == 159) && nsec < 32 && sec >= 0x80003000u && sec < 0x81800000u - 0x100)
            for (u32 i = 0; i < nsec; i++) {
                u32 o = rd(g, sec + 8 * i), len = rd(g, sec + 8 * i + 4);
                if (!(o & 1) || len > 0x40000) continue;
                o &= ~3u;
                if (o < 0x80003000u || o + len > 0x81800000u) continue;
                for (u32 a = o; a < o + len; a += 4) {
                    u32 v = rd(g, a);
                    if (v == bl(a, want ? PROJECT : CAVE)) wr(g, a, bl(a, want ? CAVE : PROJECT));
                }
            }
        h = rd(g, h + 4);
    }
}

/* The heads-up display, moved out to the sides: the game's own numbers for where it goes,
 * and what they become. 90 of the 101 units a side the wider picture adds. */
static const struct { u32 at, off, on; } hud[] = {
#define HIO 0x8042EBC8u
    { HIO + 0x028, 0x40A00000, 0xC2AA0000 },            /* hearts: 5, -85 */
    { HIO + 0x04C, 0xC2280000, 0xC3040000 },            /* magic (unused by the game): -42, -132 */
    { HIO + 0x060, 0x41000000, 0xC2A40000 },            /* lantern oil: 8, -82 */
    { HIO + 0x074, 0x41000000, 0xC2A40000 },            /* air: 8, -82 */
    { HIO + 0x400, 0x41400000, 0xC29C0000 },            /* D-pad: 12, -78 */
    { HIO + 0x408, 0x41400000, 0xC29C0000 },
    { HIO + 0x08C, 0xC1700000, 0x42960000 },            /* buttons: -15, 75 */
    { HIO + 0x340, 0x41133333, 0x42C66666 },            /* rupees and keys: 9.2, 99.2 */
    { HIO + 0xE8C, 0xC1900000, 0x42900000 },            /* vessel of light: -18, 72 */
    { 0x8020D734, 0x38030023, 0x3803FFC9 },             /* the map's left edge: 35, -55 */
    { 0x80454840, 0xC2100000, 0xC3090000 },             /* and where it slides off to: -36, -137 */
};

#include "gc/ww_enh.h"

/* The camera: the matrix that takes the world to the eye, which the game's 3D library keeps
 * (j3dSys). 0 if this isn't the game, or there's no camera yet. */
int tp_enh_view(gc *g, float v[12]) {
    u32 at = !memcmp(g->game_id, "GZ2E01", 6) ? 0x80434AC8u : !memcmp(g->game_id, "GZLE01", 6) ? WW_VIEW : 0;
    if (!at) return 0;
    for (u32 i = 0; i < 12; i++) { u32 w = rd(g, at + 4 * i); memcpy(&v[i], &w, 4); }
    for (u32 r = 0; r < 3; r++) {
        float n = v[r * 4] * v[r * 4] + v[r * 4 + 1] * v[r * 4 + 1] + v[r * 4 + 2] * v[r * 4 + 2];
        if (!(n > 0.98f && n < 1.02f)) return 0;
    }
    return 1;
}

void tp_enh_frame(gc *g) {
    int want = g->wide_want && g->gl;
    g->wide = 0;
    g->half_w = 304;
    g->wide_photo = 0;
    if (!memcmp(g->game_id, "GZLE01", 6)) { g->half_w = 320; ww_enh(g, want); ww_link(g); ww_cheats(g); return; }
    if (memcmp(g->game_id, "GZ2E01", 6)) return;
    tp_extra(g);
    if (!want && rd(g, 0x8045391C) != ASPECT169) return;    /* (a state saved in 16:9 can bring it back) */
    if (!put(g, 0x8045391C, ASPECT43, ASPECT169, want)) return;
    g->wide = (u8)want;

    for (u32 i = 0; i < sizeof hud / sizeof *hud; i++) put(g, hud[i].at, hud[i].off, hud[i].on, want);

    int ok = rd(g, 0x80451B94) == 0x43980000u && rd(g, 0x80453904) == 0x3FAAAAABu
          && rd(g, PROJECT) == 0x9421FFD0u && rd(g, 0x80015320) == 0x4834CEBDu;
    for (u32 i = 0; ok && i < NCAVE; i++) {
        u32 at = CAVE + 4 * i, v = cave[i] ? cave[i] : bl(at, PROJECT), now = rd(g, at);
        if (now != v && now) ok = 0;
        else if (now != v && want) wr(g, at, v);
    }
    if (!ok) return;
    for (u32 i = 0; i < sizeof marks / sizeof *marks; i++) put(g, marks[i], bl(marks[i], PROJECT), bl(marks[i], CAVE), want);
    modules(g, want);
}
