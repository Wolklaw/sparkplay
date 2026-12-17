/* The Wind Waker (US, GameCube): 16:9, the same way as Twilight Princess's, and autosave. Part of tp_enh.c.
 *
 * The camera's shape is the screen's times one number (made for a television's edges). The
 * picture is 640 x 480. */
#define WW_ASPECT  0x803B9A08u
#define WW_SQUARE  0x3F75C28Fu                          /* 0.96 */
#define WW_WIDE    0x3FA3D70Au                          /* 1.28 */
#define WW_PROJECT 0x80017748u                          /* mDoLib_project */
#define WW_VIEW    0x803EDA58u                          /* j3dSys */
#define WW_PHOTO   0x003F68C8u                          /* where a photo is copied to (mCaptureCaptureBuffer) */

/* r3 place, r4 result: the game's own routine, then x pulled from the middle by 4/3 */
static const u32 ww_cave[] = {
    0x7C0802A6, 0x90010004, 0x9421FFF0, 0x90810008, 0,  /* mflr r0; stw r0,4(r1); stwu r1,-16(r1); stw r4,8(r1); bl WW_PROJECT */
    0x80810008, 0xC0040000, 0x3D808000, 0xC02C2C44,     /* lwz r4,8(r1); lfs f0,0(r4); lis r12,0x8000; lfs f1,320 */
    0xEC000828, 0xC04C2C48, 0xEC0008BA, 0xD0040000,     /* fsubs f0,f0,f1; lfs f2,4/3; fmadds f0,f0,f2,f1; stfs f0,0(r4) */
    0x38210010, 0x80010004, 0x7C0803A6, 0x4E800020,     /* addi r1,r1,16; lwz r0,4(r1); mtlr r0; blr */
    0x43A00000, 0x3FAAAAAB,                             /* 320, 4/3 */
};

/* r3 a screen of the heads-up display, r4 where it's drawn: the game's own routine, with what's
 * on the left of it 107 further left (an edge of the wider picture), what's on the right 107
 * further right; and then all of it back where it was. What's in the middle stays, and so do
 * the enemies' meters below it, whose names start with en and be. */
#define WW_HUD  0x80002C50u
#define WW_DRAW 0x802D0F2Cu                             /* J2DScreen::draw */
static const u32 ww_hud[] = {
    0x7C0802A6, 0x90010004, 0x9421FFE0, 0x93E1001C, 0x7C7F1B78, /* mflr r0; stw r0,4(r1); stwu r1,-32(r1); stw r31,28(r1); mr r31,r3 */
    0x3D808000, 0xC06C2D18, 0xC08C2D1C, 0x48000031,     /* lis r12,0x8000; lfs f3,-107; lfs f4,107; bl shift */
    0x7FE3FB78, 0,                                      /* mr r3,r31; bl WW_DRAW */
    0x3D808000, 0xC06C2D1C, 0xC08C2D18, 0x48000019,     /* lis r12,0x8000; lfs f3,107; lfs f4,-107; bl shift */
    0x83E1001C, 0x38210020, 0x80010004, 0x7C0803A6, 0x4E800020, /* lwz r31,28(r1); addi r1,r1,32; lwz r0,4(r1); mtlr r0; blr */
    /* shift: the first pane's panes */
    0x80BF00B0, 0x28050000, 0x4D820020, 0x80A50000, 0x80A500B0, /* lwz r5,0xB0(r31); cmplwi r5,0; beqlr; lwz r5,0(r5); lwz r5,0xB0(r5) */
    0x3D808000, 0x28050000, 0x4D820020,                 /* lis r12,0x8000; next: cmplwi r5,0; beqlr */
    0x80C50000, 0x80A5000C, 0xA0E60008,                 /* lwz r6,0(r5); lwz r5,12(r5); lhz r7,8(r6) */
    0x2807656E, 0x4182FFE8, 0x28076265, 0x4182FFE0,     /* cmplwi r7,"en"; beq next; cmplwi r7,"be"; beq next */
    0xC0A6000C, 0xC0C60014, 0xECA5302A, 0xC0E60048,     /* lfs f5,12(r6); lfs f6,20(r6); fadds f5,f5,f6; lfs f7,0x48(r6) */
    0xC0CC2D20, 0xFC053040, 0x41800018,                 /* lfs f6,500; fcmpo f5,f6; blt left */
    0xC0CC2D24, 0xFC053040, 0x4081FFB8,                 /* lfs f6,800; fcmpo f5,f6; ble next */
    0xECE7202A, 0x48000008, 0xECE7182A,                 /* fadds f7,f7,f4; b put; left: fadds f7,f7,f3 */
    0xD0E60048, 0x4BFFFFA4,                             /* put: stfs f7,0x48(r6); b next */
    0xC2D60000, 0x42D60000, 0x43FA0000, 0x44480000,     /* -107, 107, 500, 800 */
};
static const u32 ww_screens[] = { 0x801F0648, 0x801F065C, 0x801F070C };     /* where they're drawn */

static const struct { u32 at, off, on; } ww_map[] = {   /* the small map: where its left edge is, and off the screen */
    { 0x803E68E4, 0x00230152, 0xFFB80152 },             /* 35, -72 */
    { 0x803E68E8, 0xFF4C0000, 0xFEE10000 },             /* -180, -287 */
    { 0x8004A434, 0x40800014, 0x48000014 },             /* and what's on it isn't cut at the screen's old edge */
};
/* The arrows round it are the display's, and placed by it: where it was, then. */
#define WW_ARROWS 0x80002D30u
static const u32 ww_arrows[] = {
    0xA80D89F8, 0x3000006B, 0x4E800020,                 /* lha r0,map(r13); addic r0,r0,107; blr */
    0xA86D89F8, 0x3863006B, 0x4E800020,                 /* lha r3,map(r13); addi r3,r3,107; blr */
};

static int ww_put(gc *g, u32 at, const u32 *code, u32 n, u32 to, int want) {
    int ok = 1;
    for (u32 i = 0; ok && i < n; i++, at += 4) {
        u32 v = code[i] ? code[i] : bl(at, to), now = rd(g, at);
        if (now != v && now) ok = 0;
        else if (now != v && want) wr(g, at, v);
    }
    return ok;
}

static const u32 ww_marks[] = {
    0x800E1624, 0x80129550,                             /* the boomerang's marks; bow and hook sights */
    0x801F8104, 0x801F9910,                             /* an enemy's health; the magic that comes to Medli or Makar */
    0x8020DF5C, 0x8020F518,                             /* speech */
    0x802229D0, 0x80222ADC,                             /* the sparkle on the baton */
    0x800CD1B4, 0x800CD1D4, 0x800CD208, 0x800CD228, 0x800CD2AC,     /* how much of a photo something takes up */
    0x800CD2FC, 0x800CD374, 0x800CD394, 0x800CD3C4, 0x800CD3E4,
    0x800CD468, 0x800CD4B8, 0x800CD5AC, 0x800CD5F4, 0x800CD63C,
};

static void ww_enh(gc *g, int want) {
    if (!want && rd(g, WW_ASPECT) != WW_WIDE) return;
    if (!put(g, WW_ASPECT, WW_SQUARE, WW_WIDE, want)) return;
    g->wide = (u8)want;
    g->wide_photo = want ? WW_PHOTO : 0;

    int ok = rd(g, WW_PROJECT) == 0x9421FFE0u;
    ok = ok && ww_put(g, CAVE, ww_cave, sizeof ww_cave / 4, WW_PROJECT, want);
    for (u32 i = 0; ok && i < sizeof ww_marks / sizeof *ww_marks; i++)
        put(g, ww_marks[i], bl(ww_marks[i], WW_PROJECT), bl(ww_marks[i], CAVE), want);

    ok = rd(g, 0x801F0608) == 0x9421FFF0u && ww_put(g, WW_HUD, ww_hud, sizeof ww_hud / 4, WW_DRAW, want);
    for (u32 i = 0; ok && i < sizeof ww_screens / sizeof *ww_screens; i++)
        put(g, ww_screens[i], bl(ww_screens[i], WW_DRAW), bl(ww_screens[i], WW_HUD), want);
    for (u32 i = 0; ok && i < sizeof ww_map / sizeof *ww_map; i++) put(g, ww_map[i].at, ww_map[i].off, ww_map[i].on, want);
    if (ok && rd(g, 0x803E68E8) == (want ? 0xFEE10000u : 0xFF4C0000u) && ww_put(g, WW_ARROWS, ww_arrows, sizeof ww_arrows / 4, 0, want)) {
        put(g, 0x801FB830, 0xA80D89F8, bl(0x801FB830, WW_ARROWS), want);
        put(g, 0x801FB8D4, 0xA86D89F8, bl(0x801FB8D4, WW_ARROWS + 12), want);
    }
    for (u32 at = 0x803E5EC0; at <= 0x803E5EC4; at += 4) {          /* the cloth behind the pause screens */
        put(g, at, 0x3FE3D70A, 0x4017E4B1, want);
        put(g, at + 0xB0, 0x3FD9999A, 0x40111111, want);
    }
}

/* ── autosave, as tp_extra.h's: just before Link's turn ── */
#define WW_LINK      0x80122D3Cu
#define WW_SAVE      0x803C4C08u
#define WW_STAGE     0x803C9D3Cu
#define WW_ROOM      0x803F6A78u
#define WW_EVENT     0x803C9EA2u
#define WW_STAGE_OBJ 0x803C9D58u
#define WW_CARD      0x803B39A0u                        /* the game's copy of the card; what it's doing with it */
#define WW_PICTURES  0x803CA6A8u                        /* photos: where each is in the sound memory; which to save */
#define WW_LOG       0x770u
#define WW_USED      0x768u
#define WW_NAME      0x157u                             /* Link's name on the card, and in the file being played */
#define WW_NAME_NOW  0x15Cu

static void ww_save(gc *g) {
    u32 n = *mem(g, WW_SAVE + 0x1290);
    u8 *all[12], *now = mem(g, WW_SAVE + WW_NAME_NOW);
    if (n > 2 || *mem(g, WW_SAVE + 0x1292) /* playing without saving */ || !g->card.present || rd(g, WW_CARD + 0x165C) || !card_find(g, "gczelda", all, 12)) return;
    u8 block[CARD_BLOCK], *log = block + 8 + WW_LOG * n;
    memcpy(block, all[1], CARD_BLOCK);
    for (u32 i = 0; i < 3; i++) {
        u32 o = 8 + WW_LOG * i;
        if (!log_ok(block + o, WW_LOG) && log_ok(all[2] + o, WW_LOG)) memcpy(block + o, all[2] + o, WW_LOG);
    }
    if (be(block + 4, 4) || !log_ok(log, WW_LOG) || !*now) return;
    if (log[WW_NAME] && !same_name(log + WW_NAME, now)) return;

    u32 info = rd(g, WW_STAGE_OBJ + 0x48);
    if (info < 0x80003100u || info >= 0x817FFF00u) return;
    u32 args[3] = { WW_SAVE, *mem(g, info + 9) >> 1 & 0x7F };
    gekko_call(g, 0x8005D988u, args, 2);                /* this area's flags into the file */
    gekko_call(g, 0x800548FCu, args, 0);                /* where it starts */
    args[0] = WW_SAVE; args[1] = WW_CARD; args[2] = n;
    gekko_call(g, 0x8005E780u, args, 3);                /* the file, as it's written */
    u8 *made = mem(g, WW_CARD + WW_LOG * n);
    if (!same_name(made + WW_NAME, now)) return;
    memcpy(log, made, WW_USED);
    log_sum(log, WW_LOG, log + WW_USED);
    for (u32 i = 0; i < 3; i++) {
        if (!(*mem(g, WW_PICTURES + 0x15B) >> i & 1)) continue;
        u32 at = rd(g, WW_PICTURES + 4 * i);
        if (at < 0x80003100u || at >= 0x817FFF00u) continue;
        at = rd(g, at + 0x14);
        if (at <= ARAM_SIZE - CARD_BLOCK) memcpy(all[3 + 3 * n + i], g->aram + at, CARD_BLOCK);
    }
    u32 saves = be(block, 4) + 1;
    for (int i = 0; i < 4; i++) block[i] = (u8)(saves >> (24 - 8 * i));
    card_put(g, block, all[1], all[2]);
    g->as_rest = 600;
}

static int ww_before(void *u) {
    gc *g = u;
    const char *stage = (const char *)mem(g, WW_STAGE);
    if (!autosave_now(g, WW_STAGE, WW_ROOM, *mem(g, WW_EVENT))) return 0;
    if (!be(mem(g, WW_SAVE + 2), 2)) return 0;
    if (!strncmp(stage, "sea_T", 6) || !strncmp(stage, "Name", 5) || !strncmp(stage, "Xboss", 5) || !strncmp(stage, "PShip", 6)) return 0;
    ww_save(g);
    return 0;
}

static void ww_link(gc *g) {
    if (g->link_hooked || rd(g, WW_LINK) != 0x4BFFEB35u) return;
    g->link_hooked = 1;
    gekko_hook(g, WW_LINK, ww_before, g);
}

/* ── cheats: the switches Twilight Princess's have, on the file being played (dSv_player_c) ── */
static u32 ww8(gc *g, u32 off) { return *mem(g, WW_SAVE + off); }
static void ww_set8(gc *g, u32 off, u32 v) {
    u8 *p = mem(g, WW_SAVE + off);
    if (*p != (u8)v) { *p = (u8)v; gc_dirty(g, (WW_SAVE + off) & 0x1FFFFFF, 1); }
}
static void ww_set16(gc *g, u32 off, u32 v) { ww_set8(g, off, v >> 8); ww_set8(g, off + 1, v & 255); }
static const char *const ww_dungeons[] = { "M_NewD2", "kindan", "Siren", "M_Dai", "kaze" };     /* those with small keys */

static void ww_cheats(gc *g) {
    u32 max = be(mem(g, WW_SAVE), 2), life = be(mem(g, WW_SAVE + 2), 2);
    if (max < 12 || max > 80 || !ww8(g, WW_NAME_NOW)) return;     /* (no file yet) */
    if (g->tp[TP_INF_HEALTH] && life && life < max / 4 * 4) ww_set16(g, 2, max / 4 * 4);     /* whole hearts */
    if (g->tp[TP_INF_MAGIC] && ww8(g, 0x13) <= 32 && ww8(g, 0x14) < ww8(g, 0x13)) ww_set8(g, 0x14, ww8(g, 0x13));
    if (g->tp[TP_INF_RUPEES]) {
        static const u16 wallet[3] = { 200, 1000, 5000 };
        u32 w = ww8(g, 0x12);
        if (w < 3 && be(mem(g, WW_SAVE + 4), 2) < wallet[w]) ww_set16(g, 4, wallet[w]);
    }
    if (g->tp[TP_INF_AMMO]) {                           /* arrows, bombs: as many as the quiver and bag hold, once there's one */
        for (u32 i = 0; i < 2; i++) {
            u32 most = ww8(g, 0x6F + i);
            if (most && most <= 99 && ww8(g, 0x69 + i) < most) ww_set8(g, 0x69 + i, most);
        }
    }
    if (g->tp[TP_INF_KEYS]) {                           /* the stage's own memory, which goes back to the dungeon's when Link leaves */
        const char *stage = (const char *)mem(g, WW_STAGE);
        for (u32 i = 0; i < sizeof ww_dungeons / sizeof *ww_dungeons; i++)
            if (!strncmp(stage, ww_dungeons[i], strlen(ww_dungeons[i]) + 1) && ww8(g, 0x778 + 0x20) < 1) ww_set8(g, 0x778 + 0x20, 1);
    }
}
