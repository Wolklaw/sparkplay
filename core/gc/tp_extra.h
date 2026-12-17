/* Twilight Princess (US, GameCube): the switches that aren't about 16:9. Part of tp_enh.c.
 *
 * Text that's there at once, rupee messages shown once, no low-health beep, people and things
 * drawn from further away, no logos at the start, music and effects volumes, the right stick
 * turning the camera up and down, faster climbing, wolf and back or the iron boots on one button,
 * autosave, and cheats. Where changing a word of the game isn't enough,
 * the game calls a short routine of ours, in the memory it doesn't use (after tp_enh.c's). */

/* ── our routines ── */
#define LIS(d, i)       (15u << 26 | (u32)(d) << 21 | ((i) & 0xFFFF))
#define DFORM(op, d, a, i) ((u32)(op) << 26 | (u32)(d) << 21 | (u32)(a) << 16 | ((i) & 0xFFFF))
#define ADDI(d, a, i)   DFORM(14, d, a, i)
#define LWZ(d, i, a)    DFORM(32, d, a, i)
#define STW(d, i, a)    DFORM(36, d, a, i)
#define STWU(d, i, a)   DFORM(37, d, a, i)
#define LFS(d, i, a)    DFORM(48, d, a, i)
#define STFS(d, i, a)   DFORM(52, d, a, i)
#define CMPWI(a, i)     DFORM(11, 0, a, i)
#define FMULS(d, a, c)  (59u << 26 | (u32)(d) << 21 | (u32)(a) << 16 | (u32)(c) << 6 | 25u << 1)
#define BEQ(n)          (0x41820000u | 4 * (n))         /* past n - 1 instructions */
#define BL(at, to)      (0x48000001u | (((to) - (at)) & 0x3FFFFFCu))
#define B(at, to)       (BL(at, to) & ~1u)
#define MFLR0           0x7C0802A6u
#define MTLR0           0x7C0803A6u
#define BEQLR           0x4D820020u
#define BLR             0x4E800020u

/* What they and we tell each other, as offsets from 0x80000000 */
#define V_COUNT 0x2E00                                  /* how often the camera has asked */
#define V_CAM   0x2E04                                  /* the camera */
#define V_OWN   0x2E08                                  /* its up/down angle is ours... */
#define V_PITCH 0x2E0C                                  /* ...and this (s16) */
#define V_TURN  0x2E10                                  /* sideways speed, float */
#define V_MUSIC 0x2E14                                  /* volumes, floats */
#define V_SE    0x2E18
#define V_FORM  0x2E1C                                  /* change to a wolf or back, if Link can */
#define V_PARAM 0x2E20                                  /* sound settings with our volume in them, 5 floats */
#define VAR(v)  (0x80000000u + (v))

#define X_CODE  0x80002C40u
#define X_CHASE X_CODE                                  /* the camera that follows Link: its angle */
#define X_RIDE  (X_CHASE + 4 * 10)                      /* the same on Epona */
#define X_TURN  (X_RIDE + 4 * 10)                       /* how far the stick turns it */
#define X_SE    (X_TURN + 4 * 11)                       /* sound settings: effects, */
#define X_SEQ   (X_SE + 4 * 4)                          /* music, */
#define X_STR   (X_SEQ + 4 * 4)                         /* streamed music */
#define X_MIX   (X_STR + 4 * 4)
#define X_FORM  (X_MIX + 4 * 13)                        /* does Link change now? */
#define SET_V   0x8008FA58u                             /* cSGlobe::V */
#define SET_RVU 0x80271A08u                             /* cSGlobe::Val */
#define CURVE   0x8008813Cu                             /* dCamMath::rationalBezierRatio */
#define CALL_M  0x80362084u                             /* calls the method r12 points to */
#define NFORM   26

/* n: what it adds to the count, which is how we know who asked */
#define PITCH(at, to, n) \
    LIS(12, 0x8000), LWZ(11, V_COUNT, 12), ADDI(11, 11, n), STW(11, V_COUNT, 12), STW(31, V_CAM, 12), \
    LWZ(11, V_OWN, 12), CMPWI(11, 0), BEQ(2), ADDI(4, 12, V_PITCH), B((at) + 4 * 9, to)

static const u32 xcode[] = {
    PITCH(X_CHASE, SET_V, 0x100),
    PITCH(X_RIDE, SET_RVU, 1),
    MFLR0, STW(0, 4, 1), STWU(1, -16, 1), BL(X_TURN + 4 * 3, CURVE), LIS(12, 0x8000), LFS(0, V_TURN, 12),
    FMULS(1, 1, 0), ADDI(1, 1, 16), LWZ(0, 4, 1), MTLR0, BLR,
    LIS(12, 0x8000), LFS(1, V_SE, 12), ADDI(4, 29, 0x6D4), B(X_SE + 4 * 3, X_MIX),
    LIS(12, 0x8000), LFS(1, V_MUSIC, 12), ADDI(4, 30, 0x14), B(X_SEQ + 4 * 3, X_MIX),
    LIS(12, 0x8000), LFS(1, V_MUSIC, 12), ADDI(4, 30, 4), B(X_STR + 4 * 3, X_MIX),
    LFS(0, 0, 4), FMULS(0, 0, 1), STFS(0, V_PARAM, 12), LFS(0, 4, 4), STFS(0, V_PARAM + 4, 12),
    LFS(0, 8, 4), STFS(0, V_PARAM + 8, 12), LFS(0, 12, 4), STFS(0, V_PARAM + 12, 12),
    LFS(0, 16, 4), STFS(0, V_PARAM + 16, 12), ADDI(4, 12, V_PARAM), BLR,
    /* Link's flags, with those for changing if we asked for it and Midna would do it (which is
     * also where the game has that nobody may be looking) */
    LWZ(0, 0x588, 31), LIS(12, 0x8000), LWZ(11, V_FORM, 12), CMPWI(11, 0), BEQLR,
    ADDI(11, 0, 0), STW(11, V_FORM, 12), LWZ(11, -0x7568, 13), CMPWI(11, 0), BEQLR,
    MFLR0, STW(0, 4, 1), STWU(1, -16, 1), ADDI(3, 11, 0), ADDI(12, 3, 0x9D4), BL(X_FORM + 4 * 15, CALL_M),
    ADDI(1, 1, 16), LWZ(0, 4, 1), MTLR0, ADDI(6, 0, 0x20), CMPWI(3, 0), ADDI(3, 31, 0), LWZ(0, 0x588, 31),
    BEQLR, ADDI(0, 0, 3), BLR,
};
#define NXCODE (sizeof xcode / sizeof *xcode)
_Static_assert(X_CODE + 4 * NXCODE == X_FORM + 4 * NFORM && X_CODE + 4 * NXCODE <= VAR(V_COUNT), "routines");

static int xcode_in(gc *g) {
    /* Ours already, perhaps another version's (from a save state)? */
    int ours = rd(g, X_CODE) == xcode[0] && rd(g, X_CODE + 4) == xcode[1];
    for (u32 i = 0; i < NXCODE && !ours; i++)
        if (rd(g, X_CODE + 4 * i)) return 0;            /* someone else's (a randomizer's, say) */
    for (u32 i = 0; i < NXCODE; i++)
        if (rd(g, X_CODE + 4 * i) != xcode[i]) wr(g, X_CODE + 4 * i, xcode[i]);
    return 1;
}

static u32 fbits(float f) { u32 u; memcpy(&u, &f, 4); return u; }
static void var(gc *g, u32 v, u32 x) { if (rd(g, VAR(v)) != x) wr(g, VAR(v), x); }

/* ── words of the game that only need changing ── */
static const struct { int opt; u32 at, off, on; } words[] = {
    { TP_TEXT,   0x8022BEA0, 0x40820010, 0x48000010 },  /* each text box: as if A was pressed to have it all */
    { TP_RUPEES, 0x80259084, 0x3C608040, 0x48000060 },  /* starting a file doesn't forget the rupees it has seen */
    { TP_BEEP,   0x802B5FA4, 0x41820118, 0x48000118 },
    { TP_FAR,    0x8001AD34, 0xC03E0520, 0xC0228204 },  /* how far off a thing is left out: 0, not its own number */
    { TP_FAR,    0x8018179C, 0x4182000C, 0x60000000 },  /* and the area's own limit: as far as the camera sees */
    { TP_LOGOS,  0x80256E08, 0x38000003, 0x3800000E },  /* after the safety screen: wait for the disc, not the logos */
    { TP_BOOTS,  0x800C93C8, 0x41820010, 0x60000000 },  /* the iron boots stay on when they're on no button */
    { TP_CLIMB,  0x8038EBB4, 0x3F4CCCCD, 0x3FCCCCCD },  /* ladders, vines and fences: how fast Link's animation goes */
    { TP_CLIMB,  0x8038EBBC, 0x3F800000, 0x3FE66666 },
    { TP_CLIMB,  0x8038EBC4, 0x3F800000, 0x3FE66666 },
    { TP_CLIMB,  0x8038EBCC, 0x3F99999A, 0x40000000 },
    { TP_CLIMB,  0x8038EBD4, 0x3ECCCCCD, 0x3F4CCCCD },
    { TP_CLIMB,  0x8038EBD8, 0x3F666666, 0x3FD9999A },
    { TP_CLIMB,  0x8038EBE8, 0x3F4CCCCD, 0x3FC00000 },
    { TP_CLIMB,  0x8038EBEC, 0x3F933333, 0x40066666 },
    { TP_CLIMB,  0x8038EBF0, 0x3F666666, 0x3FCCCCCD },
    { TP_CLIMB,  0x8038EBF4, 0x3FACCCCD, 0x4019999A },
    { TP_LOGOS,  0x80256C38, 0x38000DB6, 0x3800005A },  /* the safety screen: 3 seconds, not two minutes */
};

/* ── the camera ── */
#define SAVE 0x804061C0u                                /* the file being played, and what's going on */
static int in_event(gc *g) { return g->mem1[(SAVE + 0x4FAD) & 0x1FFFFFF] != 0; }

static u32 camera(gc *g) {
    u32 c = rd(g, VAR(V_CAM));
    return c >= 0x80003000u && c < 0x81800000u - 0x1000 && !(c & 3) ? c : 0;
}

static void tp_camera(gc *g) {
    int want = g->tp[TP_CAM], ok = want && xcode_in(g);
    put(g, 0x8016BE58, BL(0x8016BE58u, SET_V), BL(0x8016BE58u, X_CHASE), ok);
    put(g, 0x8017D638, BL(0x8017D638u, SET_RVU), BL(0x8017D638u, X_RIDE), ok);
    put(g, 0x8016B780, BL(0x8016B780u, CURVE), BL(0x8016B780u, X_TURN), ok);
    put(g, 0x8017D038, BL(0x8017D038u, CURVE), BL(0x8017D038u, X_TURN), ok);
    g->cam_on = 0;
    if (!ok) { g->look = 0; return; }

    int vx = g->tp[TP_CAM_X] ? g->tp[TP_CAM_X] : 100, vy = g->tp[TP_CAM_Y] ? g->tp[TP_CAM_Y] : 100;
    var(g, V_TURN, fbits((float)(vx < 0 ? -vx : vx) / 100.0f));

    u32 n = rd(g, VAR(V_COUNT)), cam = camera(g);
    int moved = n != g->cam_n;
    if (moved) g->cam_ride = ((n - g->cam_n) & 0xFF) != 0;
    g->cam_n = n;
    g->cam_idle = moved ? 0 : g->cam_idle < 100 ? g->cam_idle + 1 : 100;
    int mode = cam ? (int)rd(g, cam + 0x1A4) : -1;
    int on = g->cam_idle < 5 && mode == 0 && !in_event(g);
    g->cam_on = (u8)on;

    /* The right stick's click looks around through Link's eyes and back: C up, C down */
    int down = (g->buttons[0] & SGC_LOOK) != 0;
    if (!down) g->look = 0;
    else if (!g->look) g->look = mode == 4 ? -1 : 1;

    if (!on || !rd(g, cam + 0x174)) { var(g, V_OWN, 0); return; }
    if (!moved) return;
    int y = g->cstick_y[0];
    if (y > -18 && y < 18) return;
    s16 p = (s16)(rd(g, VAR(V_PITCH)) >> 16);
    if (!rd(g, VAR(V_OWN))) p = (s16)(rd(g, cam + 0x60) >> 16);
    int step = (y > 0 ? y - 17 : y + 17) * 6 * vy / 100; /* all the way: about 2.7 degrees, 30 times a second */
    int to = p - step;                                  /* up looks up, so the camera goes down */
    int low = g->cam_ride || rd(g, cam + 0x190) ? -0x700 : -0x1800;     /* 34 degrees from below (Epona, wolf: 10), */
    to = to < low ? low : to > 0x3400 ? 0x3400 : to;    /* 73 from above */
    wr(g, VAR(V_PITCH), (u32)(u16)(s16)to << 16);
    var(g, V_OWN, 1);
}

/* ── sound ── */
static void tp_sound(gc *g) {
    int m = 100 - g->tp[TP_MUSIC_CUT], e = 100 - g->tp[TP_SE_CUT];
    int ok = (m != 100 || e != 100) && xcode_in(g);
    if (ok) {
        var(g, V_MUSIC, fbits((float)m / 100.0f));
        var(g, V_SE, fbits((float)e / 100.0f));
    }
    put(g, 0x802A0734, ADDI(4, 29, 0x6D4), BL(0x802A0734u, X_SE), ok);
    put(g, 0x802A1F28, ADDI(4, 30, 0x14), BL(0x802A1F28u, X_SEQ), ok);
    put(g, 0x802A4144, ADDI(4, 30, 4), BL(0x802A4144u, X_STR), ok);
}

/* ── wolf and back: Down on the d-pad ── */
static u32 save8(gc *g, u32 off) { return g->mem1[(SAVE + off) & 0x1FFFFFF]; }

static void tp_form(gc *g) {
    /* Once he has the Shadow Crystal; until then Down opens the item wheel as ever */
    int ok = g->tp[TP_FORM] && save8(g, 0x7F0 + 0x0D) & 4 && xcode_in(g);
    put(g, 0x801F9FA4, 0x5403F7FE, ADDI(3, 0, 0), ok);  /* dMw_DOWN_TRIGGER: never */
    put(g, 0x800B9F90, LWZ(0, 0x588, 31), BL(0x800B9F90u, X_FORM), ok);
    put(g, 0x80129AB4, LWZ(0, 0x588, 31), BL(0x80129AB4u, X_FORM), ok);
    int down = (g->buttons[0] & SGC_DOWN) != 0;
    if (!ok) g->form = 0;
    else if (down && !g->form_held && !in_event(g)) g->form = 8;        /* for a moment, so that a press isn't kept */
    else if (g->form) g->form--;
    if (down && !g->form_held && g->form == 8) var(g, V_FORM, 1);
    else if (!g->form && ok) var(g, V_FORM, 0);
    g->form_held = (u8)down;
}

/* ── cheats ── */
static u32 save16(gc *g, u32 off) { return save8(g, off) << 8 | save8(g, off + 1); }
static void put8(gc *g, u32 off, u32 v) {
    u32 a = (SAVE + off) & 0x1FFFFFF;
    if (g->mem1[a] != (u8)v) { g->mem1[a] = (u8)v; gc_dirty(g, a, 1); }
}
static void put16(gc *g, u32 off, u32 v) { put8(g, off, v >> 8); put8(g, off + 1, v & 255); }
static int has(gc *g, u32 item) {
    for (u32 i = 0; i < 24; i++) if (save8(g, 0x9C + i) == item) return 1;
    return 0;
}

static void tp_cheats(gc *g) {
    u32 max = save16(g, 0), life = save16(g, 2);
    if (max < 15 || max > 100) return;                  /* (no file yet) */
    if (g->tp[TP_INF_HEALTH] && life && life < max / 5 * 4) put16(g, 2, max / 5 * 4);
    if (g->tp[TP_INF_OIL] && save16(g, 6)) put16(g, 8, save16(g, 6));
    if (g->tp[TP_INF_RUPEES]) {
        static const u16 wallet[3] = { 300, 600, 1000 };
        u32 w = save8(g, 0x19);
        if (w < 3 && save16(g, 4) < wallet[w]) put16(g, 4, wallet[w]);
    }
    if (g->tp[TP_INF_AMMO]) {
        u32 arrows = save8(g, 0xF8), big = (rd(g, SAVE + 0xCC + 4 * (0x4F / 32)) >> (0x4F % 32)) & 1;
        if (has(g, 0x43) && save8(g, 0xEC) < arrows) put8(g, 0xEC, arrows);
        if (has(g, 0x4B)) put8(g, 0xF4, 50);
        for (u32 i = 0; i < 3; i++) {                   /* a bag keeps the kind of bomb it has */
            u32 kind = save8(g, 0x9C + 15 + i);
            u32 most = kind == 0x70 ? save8(g, 0xF9) : kind == 0x71 ? save8(g, 0xFA) : kind == 0x72 ? save8(g, 0xFE) : 0;
            if (most && save8(g, 0xED + i)) put8(g, 0xED + i, most << big);
        }
    }
    /* the stage's own memory, which goes back to the dungeon's when Link leaves: dungeons only, as in the Zelda 64 games */
    if (g->tp[TP_INF_KEYS] && !memcmp(g->mem1 + (0x8040AFC0u & 0x1FFFFFF), "D_MN", 4) && save8(g, 0x958 + 0x1C) < 1)
        put8(g, 0x958 + 0x1C, 1);
    if (g->tp[TP_ALL_POES]) {                           /* what Jovani counts; and his cat's itself again, as at 20 */
        if (save8(g, 0x10C) != 60) put8(g, 0x10C, 60);
        put8(g, 0x7F0 + 0x38, save8(g, 0x7F0 + 0x38) | 0x40);
    }
}

/* ── just before and after Link's turn: the iron boots on a button of their own, and autosave ── */
#define LINK_TURN   0x800CAFB4u
#define PAD_HELD    0x803DD318u                         /* the first pad's buttons, held and just pressed */
#define PAD_PRESSED 0x803DD31Cu
#define X_ITEM      0x8040C02Cu                         /* what's on X, and what it's combined with */
#define X_WITH      (SAVE + 0xF)
#define BOOTS_ITEM  0x45
static u8 *mem(gc *g, u32 va) { return g->mem1 + (va & 0x1FFFFFF); }

/* The game's own way of putting them on, with all its rules: as if they were on X for one of its frames, and X was pressed */
static void boots_before(gc *g) {
    if (!g->boots) return;
    g->boots = 0;
    if (!g->tp[TP_BOOTS] || in_event(g) || save8(g, 0x1E) || !has(g, BOOTS_ITEM)) return;
    g->boots_x[0] = *mem(g, X_ITEM); g->boots_x[1] = *mem(g, X_WITH);
    g->boots_on = 1;
    *mem(g, X_ITEM) = BOOTS_ITEM; *mem(g, X_WITH) = 0xFF;
    wr(g, PAD_HELD, rd(g, PAD_HELD) | SGC_X);
    wr(g, PAD_PRESSED, rd(g, PAD_PRESSED) | SGC_X);
}
static void boots_after(gc *g) {
    if (!g->boots_on) return;
    g->boots_on = 0;
    *mem(g, X_ITEM) = g->boots_x[0]; *mem(g, X_WITH) = g->boots_x[1];
}

/* Autosave: the file as the game would save it, put straight on the memory card. The game reads the
 * card again whenever it saves or loads, so it needn't know. Only over the same file: the card's has
 * Link's and the horse's names, or is empty and this one is new. */
#define CARD_BLOCK 0x2000u
#define LOG_SIZE   0xA94u                               /* a file on the card, the last 8 bytes a checksum */
#define LOG_USED   0x958u
#define LOG_LINK   0x1B4u
#define LOG_HORSE  0x1C5u
#define CARD_CTL   0x803EAF40u                          /* the game's copy of the card; what it's doing with it */

static u32 be(const u8 *p, u32 n) { u32 v = 0; while (n--) v = v << 8 | *p++; return v; }
static u32 sum16(const u8 *p, u32 bytes) {
    u32 a = 0, b = 0;
    for (u32 i = 0; i < bytes; i += 2) { u32 w = be(p + i, 2); a += w; b += ~w; }
    return (a & 0xFFFF) << 16 | (b & 0xFFFF);
}
static int card_ok(const u8 *p, u32 bytes, const u8 *sum) {
    u32 s = sum16(p, bytes);
    if (s >> 16 == 0xFFFF) s &= 0xFFFF;
    if ((s & 0xFFFF) == 0xFFFF) s &= 0xFFFF0000u;
    return s == be(sum, 4);
}
static void log_sum(const u8 *p, u32 size, u8 out[8]) {
    u32 a = 0, b = 0;
    for (u32 i = 0; i < size - 8; i++) { a += p[i]; b += ~(u32)p[i]; }
    for (int i = 0; i < 4; i++) { out[i] = (u8)(a >> (24 - 8 * i)); out[4 + i] = (u8)(b >> (24 - 8 * i)); }
}
static int log_ok(const u8 *p, u32 size) { u8 s[8]; log_sum(p, size, s); return !memcmp(s, p + size - 8, 8); }

/* Where the first blocks of a game's file are on the card */
static int card_find(gc *g, const char *file, u8 **at, u32 count) {
    u8 *d = g->card.data, *dir = NULL, *bat = NULL;
    for (u32 k = 1; k <= 2; k++) {
        u8 *p = d + CARD_BLOCK * k;
        if (card_ok(p, 0x1FFC, p + 0x1FFC) && (!dir || (s16)(be(p + 0x1FFA, 2) - be(dir + 0x1FFA, 2)) > 0)) dir = p;
        p = d + CARD_BLOCK * (k + 2);
        if (card_ok(p + 4, 0x1FFC, p) && (!bat || (s16)(be(p + 4, 2) - be(bat + 4, 2)) > 0)) bat = p;
    }
    if (!dir || !bat) return 0;
    for (u32 i = 0; i < 127; i++) {
        const u8 *e = dir + 64 * i;
        if (memcmp(e, g->game_id, 6) || strncmp((const char *)e + 8, file, 32)) continue;
        u32 b = be(e + 0x36, 2), most = GC_CARD_SIZE / CARD_BLOCK;
        for (u32 n = 0; n < count; n++) {
            if (b < 5 || b >= most) return 0;
            at[n] = d + CARD_BLOCK * b;
            b = be(bat + 0xA + 2 * (b - 5), 2);
        }
        return 1;
    }
    return 0;
}

static int same_name(const u8 *a, const u8 *b) { return !strncmp((const char *)a, (const char *)b, 16); }

/* A block of files, checksummed, into both of its places */
static void card_put(gc *g, u8 *block, u8 *a, u8 *b) {
    u32 s = sum16(block, CARD_BLOCK - 4);
    for (int i = 0; i < 4; i++) block[CARD_BLOCK - 4 + i] = (u8)(s >> (24 - 8 * i));
    memcpy(a, block, CARD_BLOCK);
    memcpy(b, block, CARD_BLOCK);
    g->card.dirty = 1;
    g->autosaves++;
}

static int autosave(gc *g) {
    u32 n = save8(g, 0xF18);
    u8 *all[4], **at = all + 2, *now = mem(g, SAVE);
    if (n > 2 || save8(g, 0xF1A) || !g->card.present || rd(g, CARD_CTL + 0x1FC0) || !card_find(g, "gczelda2", all, 4)) return 0;
    u8 block[CARD_BLOCK], *log = block + 8 + LOG_SIZE * n;
    memcpy(block, at[0], CARD_BLOCK);
    for (u32 i = 0; i < 3; i++) {
        u32 o = 8 + LOG_SIZE * i;
        if (!log_ok(block + o, LOG_SIZE) && log_ok(at[1] + o, LOG_SIZE)) memcpy(block + o, at[1] + o, LOG_SIZE);
    }
    int fresh = save8(g, 0xF19) == 0x80;
    if (be(block + 4, 4) != 6 || !log_ok(log, LOG_SIZE) || !now[LOG_LINK]) return 0;
    if (log[LOG_LINK] ? !same_name(log + LOG_LINK, now + LOG_LINK) || !same_name(log + LOG_HORSE, now + LOG_HORSE) : !fresh) return 0;
    if (!fresh && !rd(g, SAVE + 0xF30) && !rd(g, SAVE + 0xF34)) return 0;      /* no file was loaded */

    u32 stage = SAVE + 0x4E20, args[3] = { stage }, info = rd(g, rd(g, stage) + 0xBC);
    if (info < 0x80003100u || info >= 0x80400000u) return 0;
    info = gekko_call(g, info, args, 1);
    if (info < 0x80003100u || info >= 0x817FFF00u) return 0;
    args[0] = SAVE; args[1] = *mem(g, info + 9) >> 1 & 0x1F;
    gekko_call(g, 0x800350F0u, args, 2);                                        /* this area's flags into the file */
    args[0] = SAVE; args[1] = CARD_CTL; args[2] = n;
    gekko_call(g, 0x80035798u, args, 3);                                        /* the file, as it's written */
    u8 *made = mem(g, CARD_CTL + LOG_SIZE * n);
    if (!same_name(made + LOG_LINK, now + LOG_LINK)) return 0;
    memcpy(log, made, LOG_USED);
    log_sum(log, LOG_SIZE, log + LOG_SIZE - 8);
    card_put(g, block, at[0], at[1]);
    return 1;
}

/* A couple of seconds after Link comes into a new area or room, and not more than every 20 */
static int autosave_now(gc *g, u32 stage, u32 room, int busy) {
    u32 key = 2166136261u;
    for (u32 i = 0; i < 8; i++) key = (key ^ *mem(g, stage + i)) * 16777619u;
    key = (key ^ *mem(g, room)) * 16777619u;
    if (g->as_skip) { g->as_skip = 0; g->as_due = 0; g->as_key = key; }         /* a state was loaded: nothing new */
    if (key != g->as_key) { g->as_key = key; g->as_due = 60; }
    if (g->as_rest) g->as_rest--;
    if (!g->as_due || busy) return 0;
    if (g->as_due > 1) { g->as_due--; return 0; }
    if (g->as_rest) return 0;
    g->as_due = 0;
    return g->tp[TP_AUTOSAVE];
}

static void tp_autosave(gc *g) {
    if (!autosave_now(g, 0x8040AFC0u, 0x80450D64u, in_event(g))) return;
    if (!save16(g, 2) || !strncmp((char *)mem(g, 0x8040AFC0u), "F_SP102", 7)) return;
    if (autosave(g)) g->as_rest = 600;
}

static int link_before(void *u) { gc *g = u; tp_autosave(g); boots_before(g); return 0; }
static int link_after(void *u) { boots_after(u); return 0; }

static void tp_link(gc *g) {
    if (!g->link_hooked && rd(g, LINK_TURN) == 0x4BFFD74Du) {
        g->link_hooked = 1;
        if (gekko_hook(g, LINK_TURN, link_before, g) >= 0) gekko_hook(g, LINK_TURN + 4, link_after, g);
    }
    int down = (g->buttons[0] & SGC_BOOTS) != 0;
    if (down && !g->boots_held) g->boots = 10;          /* for a moment, so that a press isn't kept */
    else if (g->boots) g->boots--;
    g->boots_held = (u8)down;
}

static void tp_extra(gc *g) {
    for (u32 i = 0; i < sizeof words / sizeof *words; i++) put(g, words[i].at, words[i].off, words[i].on, g->tp[words[i].opt]);
    tp_camera(g);
    tp_sound(g);
    tp_form(g);
    tp_link(g);
    tp_cheats(g);
}
