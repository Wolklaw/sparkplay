/* Tests the Zelda enhancements (core/n64/oot_enh.c) on the real game, headless.
 *
 *   hooks_test rom.z64 translation.so outdir [state-cache]
 *
 * The ROM is Ocarina of Time, GameCube US (CZLE rev 15, also Master Quest) or N64 1.0 (rev 0),
 * or Majora's Mask N64 US (NZSE). Pass "-" for translation.so to run everything in the
 * interpreter (only GameCube US has a translation); the translated-against-interpreter checks
 * then compare the interpreter with itself.
 *
 * It plays to a gameplay state once (OoT: the default script to frame 19000, then Kokiri Forest;
 * MM: a new file, then a warp to South Clock Town), caches that state and runs short scripted
 * scenes from it:
 *   1. every enhancement off, or on but with nothing to act on, must give the same state hash as
 *      the run with no enhancements (and the same in translated mode and interpreter mode)
 *   2. the right-stick camera turns the view (checked on the camera's eye/at), keeps the game's
 *      distance, hands back after idle and on Z, is the same in both modes, and stops short of walls
 *   3. no-shake removes a quake
 *   4. no-low-HP-beep silences the beeping audio
 *   5. fast text draws a text box in fewer frames (a box met on the way, cached next to the
 *      state as <state-cache>.text)
 *   6. skip-intro reaches the file select from power-on long before the title would end, and
 *      turned off again during the logo the boot is the same as without it
 *   7. no-Navi-call keeps Navi's (Tatl's) call quiet (run before 6)
 * Section 28 needs a Majora's Mask N64 US ROM for the masks (MM_ROM, else a default path; skipped
 * without one). Screenshots of the free camera go to outdir as PNG. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include "spark64.h"
#include "n64/n64.h"
#include "n64/rec.h"

/* per build (game code, revision, header checksum or 0 for any): sQuakeRequests, the quake
 * counter, gSaveContext and the health in it; the PlayState's cameraPtrs, mainCamera and
 * collision header and message mode (6: text drawing); the scene the cached state is in; and
 * where Link is moved for the wall check (distance, angle in 16ths of a turn) and the stick x
 * that swings the camera into that wall soonest */
static const struct tv {
    char code[5]; int rev; unsigned crc1, quake, qcount, save, hp;
    unsigned cam_ptrs, main_cam, col, msg_mode, scene; float wall_d; int wall_a, wall_x;
    unsigned states;            /* the game-state overlay table */
} TV[] = {
    { "CZLE", 15, 0xF3DD35BAu, 0x8011CAF0u, 0x800F7224u, 0x8011B148u, 0x30, 0x790, 0x1E0, 0x7C0, 0x103DC, 0x0055, 140, 13, -40, 0x800F0830u },
    { "CZLE", 15, 0xF034001Au, 0x8011CAD0u, 0x800F7204u, 0x8011B128u, 0x30, 0x790, 0x1E0, 0x7C0, 0x103DC, 0x0055, 140, 13, -40, 0x800F0810u }, /* Master Quest: data 0x20 lower */
    { "CZLE", 0, 0, 0x8011BF60u, 0x800F7D24u, 0x8011A5D0u, 0x30, 0x790, 0x1E0, 0x7C0, 0x103DC, 0x0055, 140, 13, -40, 0x800F1340u },
    { "NZSE", 0, 0, 0x801F5A00u, 0x801C0EC4u, 0x801EF670u, 0x36, 0x800, 0x220, 0x830, 0x1682A, 0x006F, 220, 7, -40, 0x801BD910u },
};
/* the Player overlay's get-item table, 6 bytes an entry; byte 2 is the drawing, < 0 for the short opening */
static const unsigned GI_TABLE[] = { 0x803AAFC4u, 0x803AAF84u, 0x803A9E84u, 0x80779884u };
static char text_cache[600];        /* a state with a text box drawing, saved on the way */
static const struct tv *V;
static int TR = 2;              /* the translated mode, or 1 with no translation */
static unsigned P;              /* the PlayState, found once gameplay runs (find_play) */
#define CAM (P + V->main_cam)
static int fails;
static int seed;                /* a randomizer seed's forest: Link placed by hand (make_forest) */
#define CHECK(c, ...) do { if (c) printf("  ok   "); else { printf("  FAIL "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)

static unsigned rd(n64 *n, unsigned a) { unsigned char *p = n->rdram + (a & 0x1FFFFFFF); return (unsigned)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void wr(n64 *n, unsigned a, unsigned v) { unsigned char *p = n->rdram + (a & 0x1FFFFFFF); p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void wr16(n64 *n, unsigned a, unsigned v) { unsigned char *p = n->rdram + (a & 0x1FFFFFFF); p[0] = v >> 8; p[1] = v; }
static float rf(n64 *n, unsigned a) { unsigned v = rd(n, a); float f; memcpy(&f, &v, 4); return f; }

static const char *rom_path, *so_path, *outdir;

/* The PlayState is where cameraPtrs[0] points at its own mainCamera and that camera's play
 * pointer (+0x8C) points back. Its address moves between builds. */
static unsigned find_play(n64 *n) {
    for (unsigned a = 0x80100000u; a < 0x80700000u; a += 0x10)
        if (rd(n, a + V->cam_ptrs) == a + V->main_cam && rd(n, a + V->main_cam + 0x8C) == a) return a;
    return 0;
}

static const char *default_script(void) {
    static char buf[16384]; char t[64];
    strcpy(buf, "500-506:1000,700-706:1000,950-956:8000,1050-1056:8000,1150-1156:1000,1200-1206:8000,1300-1306:8000,1500-1506:8000");
    for (int f = 1700; f <= 6000; f += 150) { snprintf(t, sizeof t, ",%d-%d:8000", f, f + 5); strcat(buf, t); }
    for (int f = 6040; f <= 14800; f += 40) { snprintf(t, sizeof t, ",%d-%d:8000", f, f + 4); strcat(buf, t); }
    strcat(buf, ",15000-15300:0:0:80,15300-15500:0:80:0,15500-16100:0:0:-80,16300-16306:1000,16500-16506:1000");
    strcat(buf, ",16700-17300:0:0:-80,17300-17700:0:-80:0,17700-18200:0:0:80,18200-18700:0:80:0,18700-19200:0:0:-80");
    return buf;
}
static unsigned script_buttons(const char *scr, int f, int *sx, int *sy) {
    unsigned btn = 0; const char *p = scr; *sx = *sy = 0;
    while (p && *p) {
        int fs, fe, x = 0, y = 0; unsigned bb;
        int k = sscanf(p, "%d-%d:%x:%d:%d", &fs, &fe, &bb, &x, &y);
        if (k >= 3 && f >= fs && f < fe) { btn |= bb; if (k == 5) { *sx = x; *sy = y; } }
        p = strchr(p, ','); if (p) p++;
    }
    return btn;
}

static short audio[2 * 48000];
static uint64_t audio_hash;
static void frame(s64_core *c, unsigned btn, int sx, int sy, int ax, int ay) {
    s64_set_aux_stick(c, ax, ay);               /* first, as the player does: aiming reads it */
    s64_set_input(c, 0, btn, sx, sy);
    s64_run_frame(c);
    int got = s64_audio(c, audio, 48000);
    for (int i = 0; i < got * 2; i++) audio_hash = (audio_hash ^ (uint16_t)audio[i]) * 1099511628211ull;
}
static void run(s64_core *c, int nf, unsigned btn, int sx, int sy, int ax, int ay) { for (int i = 0; i < nf; i++) frame(c, btn, sx, sy, ax, ay); }

static uint64_t state_hash(s64_core *c) {
    size_t z = s64_state_get(c, NULL, 0); unsigned char *b = malloc(z); s64_state_get(c, b, z);
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < z; i++) h = (h ^ b[i]) * 1099511628211ull;
    free(b); return h;
}

static s64_core *open_core(int mode) {
    char err[256]; s64_core *c = s64_open(rom_path, err, sizeof err);
    if (!c) { printf("open: %s\n", err); exit(1); }
    if (TR == 1) return c;
    if (s64_rec_load(c, so_path, err, sizeof err)) { printf("rec: %s\n", err); exit(1); }
    s64_rec_mode(c, mode);
    return c;
}

static unsigned char *load_file(const char *p, long *sz) {
    FILE *f = fopen(p, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); *sz = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *b = malloc(*sz); if (fread(b, 1, *sz, f) != (size_t)*sz) { fclose(f); free(b); return NULL; }
    fclose(f); return b;
}
static void save_state(s64_core *c, const char *p) {
    size_t z = s64_state_get(c, NULL, 0); unsigned char *b = malloc(z); s64_state_get(c, b, z);
    FILE *o = fopen(p, "wb"); fwrite(b, 1, z, o); fclose(o); free(b);
}

/* a randomizer seed may skip the text on the way: an empty file says so, and the check is skipped */
static void no_text(void) {
    seed = 1;
    puts("  no text box drawing on the way (a randomizer seed skips it): the fast text check is skipped");
    FILE *o = fopen(text_cache, "wb"); if (o) fclose(o);
    text_cache[0] = 0;
}

/* the first frame of a text box drawing: saved for the fast text check */
static int text_state(s64_core *c, n64 *n) {
    if (n->rdram[(P + V->msg_mode) & 0x1fffffff] != 6) return 0;
    save_state(c, text_cache);
    return 1;
}

/* Kokiri Forest with the main camera in Normal mode: play to 19000 (Link's house, then the
 * forest), warp to the forest entrance, then walk about until the camera has settled. */
/* the game is chaotic, so the recipe keeps the points where the state was saved and reloaded when
 * it was found: a continuous run does not end in the same place */
static s64_core *reload(s64_core *c) {
    size_t z = s64_state_get(c, NULL, 0); unsigned char *b = malloc(z); s64_state_get(c, b, z);
    s64_close(c);
    c = open_core(TR);
    if (s64_state_load(c, b, z)) { printf("reload failed\n"); exit(1); }
    free(b); return c;
}
static unsigned char *make_forest(long *sz, const char *cache) {
    snprintf(text_cache, sizeof text_cache, "%s.text", cache);
    unsigned char *b = load_file(cache, sz);
    long tz; unsigned char *t = load_file(text_cache, &tz);
    if (b && t && !tz) { text_cache[0] = 0; seed = 1; }          /* none on the way (a seed): no text check */
    if (b && t) { free(t); return b; }
    free(b); free(t);
    printf("building the forest state (once, %s)\n", cache);
    s64_core *c = open_core(TR);
    const char *scr = default_script();
    for (int f = 0; f <= 19000; f++) { int sx, sy; unsigned bt = script_buttons(scr, f, &sx, &sy); frame(c, bt, sx, sy, 0, 0); }
    c = reload(c);
    n64 *n = s64_debug_n64(c);
    P = find_play(n);
    if (!P) { puts("no PlayState found at frame 19000"); exit(1); }
    printf("PlayState at %08x\n", P);
    n->rdram[(P + 0x11E1A) & 0x1fffffff] = 2; n->rdram[(P + 0x11E1B) & 0x1fffffff] = 17; n->rdram[(P + 0x11E15) & 0x1fffffff] = 20;
    frame(c, 0, 17, 2, 0, 0); /* the warp frame (the stick values are part of the recipe) */
    run(c, 800, 0, 0, 0, 0, 0);
    size_t z0 = s64_state_get(c, NULL, 0); unsigned char *b0 = malloc(z0); s64_state_get(c, b0, z0);
    int saved = 0;
    for (int i = 0; i < 60; i++) {                               /* press A through the opening text */
        run(c, 5, 0x8000, 0, 0, 0, 0);
        for (int k = 0; k < 60; k++) { frame(c, 0, 0, 0, 0, 0); saved = saved || text_state(c, n); }
    }
    if (!saved) {
        /* no text (a seed): the A presses moved Link, so undo them. The seed puts Link and the
         * camera elsewhere after the warp, and the walk below would take him back indoors, so he
         * is put where that walk ends in the unchanged game instead. */
        no_text();
        if (s64_state_load(c, b0, z0)) { puts("reload failed"); exit(1); }
        /* the seed starts him idle on his balcony, and while idle the game puts him back where
         * he stood each frame: a few frames of walking away from the door end that. He is
         * dropped from above the ground, since a spot under his old floor height sends him back;
         * the landing moves him a little, so once down he is set on the exact spot. */
        run(c, 400, 0, 0, 0, 0, 0); run(c, 8, 0, 0, -80, 0, 0);
        unsigned link = rd(n, CAM + 0x90), v;
        for (int pass = 0; pass < 2; pass++) {
            const float at[3] = { -30, pass ? 0 : 150, 440.5f };
            for (int o = 0; o < 2; o++) for (int k = 0; k < 3; k++) { memcpy(&v, &at[k], 4); wr(n, link + (o ? 0x100 : 0x24) + 4 * k, v); }
            wr16(n, link + 0x32, 0x8000); wr16(n, link + 0xB6, 0x8000); wr16(n, link + 0x83C, 0x8000);
            run(c, pass ? 120 : 300, 0, 0, 0, 0, 0);
        }
    } else {
        c = reload(c);
        run(c, 120, 0, 0, 0, 0, 0); run(c, 120, 0, 0, 80, 0, 0); run(c, 60, 0, 0, 0, 0, 0);
        c = reload(c);
        for (int i = 0; i < 3; i++) { run(c, i ? 60 : 100, 0, 0, -80, 0, 0); run(c, 100, 0, 0, 0, 0, 0); }
        c = reload(c);
        for (int i = 0; i < 2; i++) { run(c, i ? 100 : 150, 0, 0, -80, 0, 0); run(c, 100, 0, 0, 0, 0, 0); }
    }
    free(b0);
    save_state(c, cache);
    s64_close(c);
    return load_file(cache, sz);
}

/* South Clock Town, Majora's Mask: a new file named AAA from the title screen, then a warp
 * (nextEntrance 0xD800, transitionTrigger 20) from the opening, then A through Tatl's talk. */
static void press(s64_core *c, unsigned b) { run(c, 6, b, 0, 0, 0, 0); run(c, 20, 0, 0, 0, 0, 0); }
/* Majora's Mask's file select with the new file chosen: one more A starts its opening */
static void mm_new_file(s64_core *c) {
    run(c, 1200, 0, 0, 0, 0, 0);
    press(c, 0x1000); run(c, 100, 0, 0, 0, 0, 0); press(c, 0x1000); run(c, 100, 0, 0, 0, 0, 0);
    press(c, 0x8000); run(c, 60, 0, 0, 0, 0, 0);
    press(c, 0x8000); press(c, 0x8000); press(c, 0x8000);              /* name: A A A */
    press(c, 0x1000); run(c, 30, 0, 0, 0, 0, 0);                         /* Start: to END */
    press(c, 0x8000); run(c, 80, 0, 0, 0, 0, 0); press(c, 0x8000); run(c, 60, 0, 0, 0, 0, 0);
    press(c, 0x8000); run(c, 100, 0, 0, 0, 0, 0);                        /* File 1, Yes */
}
static unsigned char *make_mm_file(long *sz, const char *cache) {
    char path[600]; snprintf(path, sizeof path, "%s.file", cache);
    unsigned char *b = load_file(path, sz);
    if (b) return b;
    s64_core *c = open_core(TR);
    mm_new_file(c);
    save_state(c, path);
    s64_close(c);
    return load_file(path, sz);
}
static unsigned char *make_clocktown(long *sz, const char *cache) {
    snprintf(text_cache, sizeof text_cache, "%s.text", cache);
    unsigned char *b = load_file(cache, sz);
    long tz; unsigned char *t = load_file(text_cache, &tz);
    if (b && t && !tz) { text_cache[0] = 0; seed = 1; }          /* none on the way (a seed): no text check */
    if (b && t) { free(t); return b; }
    free(b); free(t);
    printf("building the Clock Town state (once, %s)\n", cache);
    s64_core *c = open_core(TR);
    mm_new_file(c);
    c = reload(c);
    press(c, 0x8000); run(c, 300, 0, 0, 0, 0, 0);
    n64 *n = s64_debug_n64(c);
    P = find_play(n);
    if (!P) { puts("no PlayState in the opening"); exit(1); }
    printf("PlayState at %08x\n", P);
    wr16(n, P + 0x1887A, 0xD800); n->rdram[(P + 0x18875) & 0x1fffffff] = 20;
    run(c, 1200, 0, 0, 0, 0, 0);
    int saved = 0;
    for (int i = 0; i < 20; i++) {
        run(c, 6, 0x8000, 0, 0, 0, 0);
        for (int k = 0; k < 60; k++) { frame(c, 0, 0, 0, 0, 0); saved = saved || text_state(c, n); }
    }
    if (!saved) no_text();
    run(c, 120, 0, 0, 70, 0, 0);
    save_state(c, cache);
    s64_close(c);
    return load_file(cache, sz);
}

/* far actors: after each actor draw pass (the function the pass calls last, a0 = play), a hash
 * of every actor's flags, position and rotation and the random generator's seed. Every OoT build
 * keeps the actor lists at play + 0x1C24 + 0xC (8 bytes each, next actor at +0x124); the seed is
 * at 0x801044D0 on GameCube US, 0x801044B0 on Master Quest, 0x80105440 on N64 1.0. Majora's Mask
 * keeps them at play + 0x1CA0 + 0x10 (12 bytes each, next actor at +0x12C), the seed at 0x80097530,
 * and its last call is shared with other code, so only the call from the draw pass counts. */
#define FAR_PASSES 1024
static uint64_t far_pass_h[FAR_PASSES];
static unsigned far_pass_n, far_seed_at, far_lists = 0x1C24 + 0xC, far_stride = 8, far_next = 0x124, far_ra;
/* MM: Player's check for Tatl's call, just before it reads stateFlags2 (Player +0xA70). The test
 * sets the "Tatl wants to talk" bit (0x200000) here rather than between frames: the game clears and
 * sets that bit itself during the frame, so a bit poked between frames is seen or not depending on
 * where the frame edge falls, and an extra block boundary is enough to change that. */
static const unsigned TATL_CHECK[4] = { 0x14400018u, 0x8FA70044u, 0x8CEE0A70u, 0x000EC280u };
static unsigned tatl_link; static int tatl_hold;
static int tatl_wants(n64 *n, void *ctx) {
    (void)ctx;
    if (tatl_hold && tatl_link) wr(n, tatl_link + 0xA70, rd(n, tatl_link + 0xA70) | 0x200000);
    return 0;
}

static int far_pass(n64 *n, void *ctx) {
    (void)ctx;
    if (far_ra && (unsigned)n->cpu.gpr[31] != far_ra) return 0;
    unsigned play = (unsigned)n->cpu.gpr[4];
    uint64_t h = 1469598103934665603ull; int na = 0;
    for (int k = 0; k < 12; k++)
        for (unsigned a = rd(n, play + far_lists + far_stride * k + 4); a && na < 1000; a = rd(n, a + far_next), na++) {
            const unsigned char *q = n->rdram + (a & 0x1FFFFFFF);
            for (int b = 0; b < 4; b++) h = (h ^ q[4 + b]) * 1099511628211ull;      /* flags */
            for (int b = 0; b < 0x30; b++) h = (h ^ q[0x24 + b]) * 1099511628211ull; /* position, rotation */
        }
    h = (h ^ rd(n, far_seed_at)) * 1099511628211ull;
    if (far_pass_n < FAR_PASSES) far_pass_h[far_pass_n++] = h;
    return 0;
}

static s64_core *from_state(int mode, unsigned char *st, long sz) {
    s64_core *c = open_core(mode);
    if (s64_state_load(c, st, sz)) { printf("state_load failed\n"); exit(1); }
    return c;
}

/* camera yaw/pitch/distance of eye around at, as the game has them */
static void view(s64_core *c, float *yaw, float *pitch, float *dist) {
    n64 *n = s64_debug_n64(c);
    float ox = rf(n, CAM + 0x5C) - rf(n, CAM + 0x50), oy = rf(n, CAM + 0x60) - rf(n, CAM + 0x54), oz = rf(n, CAM + 0x64) - rf(n, CAM + 0x58);
    *dist = sqrtf(ox * ox + oy * oy + oz * oz);
    *yaw = atan2f(ox, oz);
    *pitch = asinf(oy / *dist);
}
static float angdiff(float a, float b) { float d = a - b; while (d > 3.14159265f) d -= 6.2831853f; while (d < -3.14159265f) d += 6.2831853f; return d; }

/* An independent check on the camera's wall test: does the segment a->b cross any static collision
 * triangle the camera should see? Moller-Trumbore on every polygon, without the core's shortcuts. */
static int rs16(n64 *n, unsigned a) { unsigned char *p = n->rdram + (a & 0x1FFFFFFF); return (short)(p[0] << 8 | p[1]); }
static int crosses_wall(s64_core *c, const float a[3], const float b[3]) {
    n64 *n = s64_debug_n64(c);
    unsigned hdr = rd(n, P + V->col), nv = rd(n, hdr + 0x0C) >> 16, vtx = rd(n, hdr + 0x10);
    unsigned np = rd(n, hdr + 0x14) >> 16, poly = rd(n, hdr + 0x18);
    float d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
    for (unsigned i = 0; i < np; i++) {
        unsigned q = poly + 16 * i, ia = (unsigned)rs16(n, q + 2) & 0xFFFF;
        if (ia & 0x2000) continue;                       /* the camera ignores this one */
        unsigned id[3] = { ia & 0x1FFF, (unsigned)rs16(n, q + 4) & 0x1FFF, (unsigned)rs16(n, q + 6) & 0x1FFF };
        float v[3][3];
        for (int k = 0; k < 3; k++) { if (id[k] >= nv) goto next; for (int j = 0; j < 3; j++) v[k][j] = (float)rs16(n, vtx + 6 * id[k] + 2 * j); }
        float e1[3], e2[3], s[3], h[3], qv[3];
        for (int j = 0; j < 3; j++) { e1[j] = v[1][j] - v[0][j]; e2[j] = v[2][j] - v[0][j]; s[j] = a[j] - v[0][j]; }
        h[0] = d[1] * e2[2] - d[2] * e2[1]; h[1] = d[2] * e2[0] - d[0] * e2[2]; h[2] = d[0] * e2[1] - d[1] * e2[0];
        float det = e1[0] * h[0] + e1[1] * h[1] + e1[2] * h[2];
        if (fabsf(det) < 1e-6f) continue;
        float u = (s[0] * h[0] + s[1] * h[1] + s[2] * h[2]) / det;
        qv[0] = s[1] * e1[2] - s[2] * e1[1]; qv[1] = s[2] * e1[0] - s[0] * e1[2]; qv[2] = s[0] * e1[1] - s[1] * e1[0];
        float w = (d[0] * qv[0] + d[1] * qv[1] + d[2] * qv[2]) / det;
        float t = (e2[0] * qv[0] + e2[1] * qv[1] + e2[2] * qv[2]) / det;
        if (u >= 0 && w >= 0 && u + w <= 1 && t > 0 && t < 1) return 1;
    next:;
    }
    return 0;
}

/* a small PNG writer (stored deflate), so the screenshots open anywhere */
static uint32_t crc_t[256];
static uint32_t crc(uint32_t c, const unsigned char *p, size_t n) {
    if (!crc_t[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t v = i; for (int k = 0; k < 8; k++) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1; crc_t[i] = v; }
    c = ~c; while (n--) c = crc_t[(c ^ *p++) & 255] ^ (c >> 8); return ~c;
}
static void chunk(FILE *f, const char *t, const unsigned char *d, uint32_t n) {
    unsigned char h[8] = { n >> 24, n >> 16, n >> 8, n, t[0], t[1], t[2], t[3] };
    fwrite(h, 1, 8, f); if (n) fwrite(d, 1, n, f);
    uint32_t c = crc(crc(0, (unsigned char *)t, 4), d, n);
    unsigned char e[4] = { c >> 24, c >> 16, c >> 8, c }; fwrite(e, 1, 4, f);
}
static void shot(s64_core *c, const char *name) {
    int w, h; const uint32_t *px = s64_screen(c, &w, &h);
    char path[512]; snprintf(path, sizeof path, "%s/%s.png", outdir, name);
    size_t rawn = (size_t)(w * 3 + 1) * h; unsigned char *raw = malloc(rawn), *z = malloc(rawn + rawn / 65535 * 5 + 64);
    for (int y = 0; y < h; y++) { raw[y * (w * 3 + 1)] = 0; for (int x = 0; x < w; x++) { uint32_t v = px[y * w + x]; unsigned char *o = raw + y * (w * 3 + 1) + 1 + x * 3; o[0] = v >> 16; o[1] = v >> 8; o[2] = v; } }
    size_t zn = 0; z[zn++] = 0x78; z[zn++] = 1;
    for (size_t p = 0; p < rawn || !p;) { size_t k = rawn - p > 65535 ? 65535 : rawn - p; z[zn++] = p + k >= rawn; z[zn++] = k; z[zn++] = k >> 8; z[zn++] = ~k; z[zn++] = ~k >> 8; memcpy(z + zn, raw + p, k); zn += k; p += k; if (!k) break; }
    uint32_t a = 1, b = 0; for (size_t i = 0; i < rawn; i++) { a = (a + raw[i]) % 65521; b = (b + a) % 65521; }
    uint32_t ad = b << 16 | a; z[zn++] = ad >> 24; z[zn++] = ad >> 16; z[zn++] = ad >> 8; z[zn++] = ad;
    FILE *f = fopen(path, "wb"); if (!f) { free(raw); free(z); return; }
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    unsigned char ih[13] = { w >> 24, w >> 16, w >> 8, w, h >> 24, h >> 16, h >> 8, h, 8, 2, 0, 0, 0 };
    chunk(f, "IHDR", ih, 13); chunk(f, "IDAT", z, (uint32_t)zn); chunk(f, "IEND", NULL, 0);
    fclose(f); free(raw); free(z); printf("  screenshot %s\n", path);
}

int main(int argc, char **argv) {
    if (argc < 4) { puts("usage: hooks_test rom.z64 translation.so outdir [state-cache]"); return 2; }
    rom_path = argv[1]; so_path = argv[2]; outdir = argv[3];
    if (!strcmp(so_path, "-")) TR = 1;
    { long rz; unsigned char *r = load_file(rom_path, &rz);
      for (size_t i = 0; r && rz >= 0x40 && i < sizeof TV / sizeof *TV; i++) if (!memcmp(r + 0x3B, TV[i].code, 4) && r[0x3F] == TV[i].rev && (!TV[i].crc1 || (unsigned)(r[0x10] << 24 | r[0x11] << 16 | r[0x12] << 8 | r[0x13]) == TV[i].crc1)) { V = &TV[i]; break; }
      free(r);
      if (!V) { puts("not a supported Ocarina of Time or Majora's Mask build"); return 2; } }
    const char *cache = argc > 4 ? argv[4] : "/tmp/n64-hooks-forest.bin";
    int mm = V->code[0] == 'N';
    long sz; unsigned char *st = mm ? make_clocktown(&sz, cache) : make_forest(&sz, cache);
    { s64_core *c = from_state(TR, st, sz); P = find_play(s64_debug_n64(c)); s64_close(c);
      if (!P) { puts("no PlayState in the cached state"); return 1; } }
    { s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
      printf("start: scene %04x, camera setting %d, mode %d\n", rd(n, P + 0xA4) >> 16, (int)(short)(rd(n, CAM + 0x140) & 0xffff), (int)(short)(rd(n, CAM + 0x144) >> 16));
      CHECK((rd(n, P + 0xA4) >> 16) == V->scene, "scene is %s (0x%04x)", mm ? "South Clock Town" : "Kokiri Forest", rd(n, P + 0xA4) >> 16);
      /* a hook whose first words aren't the game's never fires, and nothing else would say so
       * (the hooks go in when a switch is first turned on) */
      s64_set_enhancement(c, S64_ENH_NO_SHAKE, 1);
      run(c, 1, 0, 0, 0, 0, 0);
      const char *first = "";
      int bad = rec_hooks_mismatched(n, &first);
      CHECK(bad == 0, "every hook outside overlay code finds the words it expects (%d don't%s%s)", bad, bad ? ", first " : "", first);
      s64_close(c); }

    puts("1. features off, or with nothing to act on, change nothing");
    const int N = 240;
    uint64_t h0; { s64_core *c = from_state(TR, st, sz); run(c, N, 0, 0, 0, 0, 0); h0 = state_hash(c); s64_close(c); }
    { s64_core *c = from_state(TR, st, sz); s64_set_enhancement(c, S64_ENH_FREECAM, 1); s64_set_enhancement(c, S64_ENH_FREECAM, 0);
      run(c, N, 0, 0, 0, 0, 0); uint64_t h = state_hash(c); CHECK(h == h0, "hooks installed, all off: hash %016llx == %016llx", (unsigned long long)h, (unsigned long long)h0); s64_close(c); }
    { s64_core *c = from_state(TR, st, sz); s64_set_enhancement(c, S64_ENH_FREECAM, 1);
      run(c, N, 0, 0, 0, 0, 0); uint64_t h = state_hash(c); CHECK(h == h0, "free camera on, stick centred: hash equal"); CHECK(s64_cam_steered(c) == 0, "free camera never steered"); s64_close(c); }
    { static const struct { int id; const char *name; } f[] = { { S64_ENH_NO_SHAKE, "no shake" }, { S64_ENH_FAST_TEXT, "fast text" }, { S64_ENH_NO_LOWHP_BEEP, "no low-HP beep" }, { S64_ENH_NO_NAVI_CALL, "no Navi call" }, { S64_ENH_FAST_CHESTS, "fast chests" }, { S64_ENH_DPAD_MENUS, "D-pad in menus" } };
      for (int i = 0; i < 6; i++) { s64_core *c = from_state(TR, st, sz); s64_set_enhancement(c, f[i].id, 1);
        run(c, N, 0, 0, 0, 0, 0); uint64_t h = state_hash(c); CHECK(h == h0, "%s on, nothing for it to act on: hash equal", f[i].name); s64_close(c); } }
    { s64_core *c = from_state(1, st, sz); run(c, N, 0, 0, 0, 0, 0); uint64_t h = state_hash(c); CHECK(h == h0, "interpreter run equals translated run (no features)"); s64_close(c); }

    puts("2. free camera");
    float y0, p0, d0; float y1, p1, d1;
    uint64_t hc[2];
    {
        int mode = TR;
        s64_core *c = from_state(mode, st, sz);
        s64_set_enhancement(c, S64_ENH_FREECAM, 1);
        run(c, 30, 0, 0, 0, 0, 0);
        view(c, &y0, &p0, &d0);
        if (mode == TR) shot(c, "freecam_0_before");
        run(c, 30, 0, 0, 0, 80, 0);
        view(c, &y1, &p1, &d1);
        if (mode == TR) {
            shot(c, "freecam_1_stick_right");
            float dy = angdiff(y1, y0);
            CHECK(fabsf(dy) > 0.5f, "stick right turned the view by %.2f rad", dy);
            CHECK(dy < 0, "stick right moves the eye round to the left of Link (yaw %.2f -> %.2f), the view turns right", y0, y1);
            CHECK(fabsf(d1 - d0) < 2.0f, "distance kept (%.1f -> %.1f)", d0, d1);
            CHECK(fabsf(p1 - p0) < 0.05f, "pitch unchanged by a horizontal stick");
            CHECK(s64_cam_steered(c) >= 8, "steered %u updates", s64_cam_steered(c));
            run(c, 90, 0, 0, 0, 0, -80);
            float y2, p2, d2; view(c, &y2, &p2, &d2);
            shot(c, "freecam_2_stick_down");
            CHECK(p2 > p1 + 0.15f, "stick down raised the eye (pitch %.2f -> %.2f)", p1, p2);
            run(c, 150, 0, 0, 0, 0, 80);
            float y3, p3, d3; view(c, &y3, &p3, &d3);
            shot(c, "freecam_3_stick_up");
            CHECK(p3 < p2 - 0.15f, "stick up lowered the eye (pitch %.2f -> %.2f)", p2, p3);
            CHECK(p3 >= -0.11f && p2 <= 1.36f, "pitch stays within limits");
            /* idle hand-back: the counter stops and the game camera carries on */
            unsigned s = s64_cam_steered(c); run(c, 300, 0, 0, 0, 0, 0);
            unsigned s2 = s64_cam_steered(c); run(c, 150, 0, 0, 0, 0, 0);
            CHECK(s2 - s <= 62, "idle: still held for the 60-update idle time (%u updates after release)", s2 - s);
            CHECK(s64_cam_steered(c) == s2, "idle: handed back to the game camera after that");
            /* Z hands back at once */
            run(c, 30, 0, 0, 0, 80, 0);
            unsigned sz0 = s64_cam_steered(c); run(c, 60, 0x2000, 0, 0, 80, 0);
            unsigned sz1 = s64_cam_steered(c);
            CHECK(sz1 - sz0 <= 3, "Z held: stick no longer steers (%u updates)", sz1 - sz0);
        }
        s64_close(c);
    }
    for (int i = 0; i < 2; i++) { s64_core *c = from_state(i ? TR : 1, st, sz); s64_set_enhancement(c, S64_ENH_FREECAM, 1);
        run(c, 30, 0, 0, 0, 0, 0); run(c, 30, 0, 0, 0, 80, 0); hc[i] = state_hash(c); s64_close(c); }
    CHECK(hc[0] == hc[1], "free camera: interpreter and translated runs have the same hash");
    { s64_core *c = from_state(TR, st, sz); s64_set_enhancement(c, S64_ENH_FREECAM, 1); s64_set_enhancement(c, S64_ENH_CAM_INVERT_X, 1);
      run(c, 30, 0, 0, 0, 0, 0); float a, b, d; view(c, &a, &b, &d); run(c, 30, 0, 0, 0, 80, 0); float a2, b2, d2; view(c, &a2, &b2, &d2);
      CHECK(angdiff(a2, a) > 0.5f, "invert X turns the other way (%.2f -> %.2f)", a, a2); s64_close(c); }
    { s64_core *c = from_state(TR, st, sz); s64_set_enhancement(c, S64_ENH_FREECAM, 1); s64_set_enhancement(c, S64_ENH_CAM_SPEED, 50);
      run(c, 30, 0, 0, 0, 0, 0); float a, b, d; view(c, &a, &b, &d); run(c, 30, 0, 0, 0, 80, 0); float a2, b2, d2; view(c, &a2, &b2, &d2);
      float slow = fabsf(angdiff(a2, a)); s64_close(c);
      CHECK(slow > 0.3f && slow < 0.75f * fabsf(angdiff(y1, y0)), "speed 50%%: turned %.2f rad against %.2f at 100%%", slow, fabsf(angdiff(y1, y0))); }

    /* walls: Link stands next to a house wall, the stick swings the camera into it for 200 frames,
     * then back the other way for 160 */
    { s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
      unsigned link = rd(n, CAM + 0x90);
      float a = V->wall_a * 6.2831853f / 16, lx = rf(n, link + 0x24), lz = rf(n, link + 0x2C), v;
      unsigned u;
      v = lx + V->wall_d * sinf(a); memcpy(&u, &v, 4); wr(n, link + 0x24, u);
      v = lz + V->wall_d * cosf(a); memcpy(&u, &v, 4); wr(n, link + 0x2C, u);
      s64_set_enhancement(c, S64_ENH_FREECAM, 1);
      /* a seed's camera can start on Link's other side; the stick first takes it round to where
       * it starts in the unchanged game (yaw 180 degrees), away from the wall */
      if (seed) for (int i = 0; i < 400; i++) {
          float y, p, d; view(c, &y, &p, &d);
          if (fabsf(angdiff(y, 3.14159265f)) < 0.1f) break;
          frame(c, 0, 0, 0, V->wall_x, 0);
      }
      run(c, 30, 0, 0, 0, 0, 0);
      float dmin = 1e9f, dlast = 0, dstart, held0 = 0, held1 = 0; int behind = 0;
      { float y, p; view(c, &y, &p, &dstart); }
      for (int i = 0; i < 360; i++) {
          frame(c, 0, 0, 0, i < 200 ? V->wall_x : -V->wall_x, 0);
          float at[3] = { rf(n, CAM + 0x50), rf(n, CAM + 0x54), rf(n, CAM + 0x58) };
          float eye[3] = { rf(n, CAM + 0x5C), rf(n, CAM + 0x60), rf(n, CAM + 0x64) };
          behind += crosses_wall(c, at, eye);
          float y, p, d; view(c, &y, &p, &d); if (d < dmin) dmin = d; dlast = d;
          if (i == 160) held0 = y;
          if (i == 199) { held1 = y; shot(c, "freecam_4_wall"); }
      }
      s64_close(c);
      /* along a wall the camera comes in; at a corner it can't, and stops where it is */
      int stopped = fabsf(angdiff(held1, held0)) < 0.05f;
      CHECK(dmin < 0.66f * dstart || stopped, "the wall %s (closest %.1f of %.1f)",
            dmin < 0.66f * dstart ? "pulled the camera in" : "stopped the camera turning", dmin, dstart);
      CHECK(dmin > 40.0f, "but not into Link's head (closest %.1f)", dmin);
      CHECK(stopped, "the stick held into the wall stops turning it (%.2f rad in 40 frames)",
            fabsf(angdiff(held1, held0)));
      CHECK(behind == 0, "the eye never went behind a wall (%d frames did)", behind);
      CHECK(dlast > 0.93f * dstart, "turned back, the distance eased out again (%.1f)", dlast); }

    puts("3. no shake");
    { float mag[2];
      for (int on = 0; on < 2; on++) {
          s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
          s64_set_enhancement(c, S64_ENH_NO_SHAKE, on);
          run(c, 20, 0, 0, 0, 0, 0);
          /* one QuakeRequest in sQuakeRequests[0]: type 5 (periodic), 60 updates, on the main camera */
          unsigned q = V->quake;
          memset(n->rdram + (q & 0x1FFFFFFF), 0, 0x24);
          wr16(n, q + 0x00, 1); wr16(n, q + 0x02, 40); wr(n, q + 0x04, CAM); wr(n, q + 0x08, 5);
          wr16(n, q + 0x0C, 400); wr16(n, q + 0x0E, 400); wr16(n, q + 0x1A, 0x1234); wr16(n, q + 0x1C, 1); wr16(n, q + 0x1E, 60);
          wr(n, V->qcount, 0x00010000 | (rd(n, V->qcount) & 0xFFFF));
          float m = 0;
          for (int i = 0; i < 90; i++) { frame(c, 0, 0, 0, 0, 0);
              float v = fabsf(rf(n, CAM + 0x80)) + fabsf(rf(n, CAM + 0x84)) + fabsf(rf(n, CAM + 0x88)); if (v > m) m = v; }
          mag[on] = m; s64_close(c); }
      printf("  peak camera quake offset: off %.2f, on %.2f\n", mag[0], mag[1]);
      CHECK(mag[0] > 0.5f, "the poked quake shakes the camera when the feature is off");
      CHECK(mag[1] < 0.01f, "and not when it is on"); }

    puts("4. no low-health beep");
    { uint64_t ah[2];
      for (int on = 0; on < 2; on++) {
          s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
          s64_set_enhancement(c, S64_ENH_NO_LOWHP_BEEP, on);
          wr16(n, V->save + V->hp, 4); /* 1/4 heart */
          audio_hash = 1469598103934665603ull;
          run(c, 600, 0, 0, 0, 0, 0); ah[on] = audio_hash; s64_close(c); }
      CHECK(ah[0] != ah[1], "audio differs with the beep silenced"); }

    if (text_cache[0]) {
        puts("5. fast text");
        long tz; unsigned char *ts = load_file(text_cache, &tz);
        int took[5];
        for (int on = 0; on < 5; on++) {
            if (on == 3) continue;
            s64_core *c = from_state(TR, ts, tz); n64 *n = s64_debug_n64(c);
            unsigned p = find_play(n);
            s64_set_enhancement(c, S64_ENH_FAST_TEXT, on);
            int f = 0;
            while (f < 600 && n->rdram[(p + V->msg_mode) & 0x1fffffff] == 6) { frame(c, 0, 0, 0, 0, 0); f++; }
            took[on] = f; s64_close(c);
        }
        free(ts);
        printf("  frames to finish drawing the box: off %d, 2x %d, 3x %d, 5x %d\n", took[0], took[1], took[2], took[4]);
        CHECK(took[0] >= 10 && took[0] < 600, "the box draws over time with the feature off");
        CHECK(took[1] < 0.7f * took[0], "faster at 2x");
        CHECK(took[2] < took[1] && took[4] < took[2], "and faster again at 3x and 5x"); }

    puts("7. no call from Navi (Tatl)");
    { /* OoT: Navi calls when her timer in the save (+0x38) runs out, so it is set just short of
       * that. MM: Tatl's wish to talk is a Player state bit (stateFlags2 0x200000), held for 32
       * frames by setting it where Player checks it (tatl_wants): the call comes after about 23,
       * and again after about 50 if the bit stays. */
      uint64_t ah[2]; unsigned muted[2];
      const int NF = mm ? 120 : 2000;
      for (int on = 0; on < 2; on++) {
          s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
          s64_set_enhancement(c, S64_ENH_NO_NAVI_CALL, on);
          if (mm) { tatl_link = rd(n, CAM + 0x90); rec_hook_add_ovl(n, 0x807604F0u, TATL_CHECK, 4, tatl_wants, NULL, "test_tatl_check"); }
          if (!mm) wr16(n, V->save + 0x38, 25790);
          audio_hash = 1469598103934665603ull;
          for (int f = 0; f < NF; f++) {
              tatl_hold = mm && f < 32;
              frame(c, 0, 0, 0, 0, 0);
          }
          tatl_hold = 0;
          ah[on] = audio_hash; muted[on] = s64_navi_muted(c); s64_close(c); }
      printf("  calls kept quiet: off %u, on %u\n", muted[0], muted[1]);
      CHECK(muted[0] == 0 && muted[1] == 1, "one call, kept quiet only with the switch on");
      CHECK(ah[0] != ah[1], "audio differs with the call kept quiet");
      if (!mm) { /* the forced talks: inside the Deku Tree (entrance 0x0000) an invisible actor
         * (ElfMsg, 0x011B, params 0x1F02) in the first room makes Navi fly to Link and talk (text
         * 0x102) about 280 frames after he stands on it. Its params' top bit makes the talk an
         * optional C-up one. Link is warped there and put on it with the switch off; then it is
         * turned on (or left off) and the text box is watched for 400 frames. */
        int opened[2] = { -1, -1 }; short nt[2] = { 0, 0 }; unsigned uf[2] = { 0, 0 }, pm = 0;
        for (int on = 0; on < 2; on++) {
            s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
            unsigned p = find_play(n);
            n->rdram[(p + 0x11E1A) & 0x1FFFFFFF] = 0; n->rdram[(p + 0x11E1B) & 0x1FFFFFFF] = 0;
            n->rdram[(p + 0x11E15) & 0x1FFFFFFF] = 20;
            for (int f = 0; f < 300; f++) frame(c, 0, 0, 0, 0, 0);
            p = find_play(n);
            unsigned link = rd(n, p + 0x1C24 + 0xC + 2 * 8 + 4), msg = 0;
            for (int cat = 0; cat < 12 && !msg; cat++)
                for (unsigned a = rd(n, p + 0x1C24 + 0xC + cat * 8 + 4); a && !msg; a = rd(n, a + 0x124))
                    if ((rd(n, a) >> 16) == 0x011B && (rd(n, a + 0x1C) >> 16) == 0x1F02) msg = a;
            if (!msg) { s64_close(c); break; }
            for (int q = 0; q < 3; q++) { wr(n, link + 0x24 + 4 * q, rd(n, msg + 0x24 + 4 * q)); wr(n, link + 0x100 + 4 * q, rd(n, msg + 0x24 + 4 * q)); }
            s64_set_enhancement(c, S64_ENH_NO_NAVI_CALL, on);
            for (int f = 0; f < 400 && opened[on] < 0; f++) {
                frame(c, 0, 0, 0, 0, 0);
                if (n->rdram[(p + V->msg_mode) & 0x1FFFFFFF]) opened[on] = f;
                if (f == 100) nt[on] = (short)(rd(n, link + 0x680) >> 16);
            }
            if (on) pm = rd(n, msg + 0x1C) >> 16;
            uf[on] = s64_navi_unforced(c); s64_close(c);
        }
        printf("  Deku Tree talk: off: text box at frame %d, Navi's text %d; on: %d, %d (params %04x, %u made optional)\n",
               opened[0], nt[0], opened[1], nt[1], pm, uf[1]);
        CHECK(opened[0] >= 0 && nt[0] == -0x102, "off: Navi makes Link talk at the Deku Tree");
        CHECK(opened[1] < 0 && nt[1] == 0x102 && uf[1] >= 1, "on: the talk waits for C-up");
      }
      if (mm) { /* the forced talks: on the way to Snowhead (entrance 0xB200) an invisible actor
         * (ElfMsg3, 0x146) makes Tatl stop Link and talk (text 0x237, Player's tatlTextId -0x237)
         * while he stands in its box, if Tatl is with him (the save's hasTatl, +0x22, which the
         * test's new file doesn't have yet). Link is warped there and put on it, and the text box
         * is watched for 300 frames, with C-up pressed at frame 200 when the switch is on. */
        int opened[2] = { -1, -1 }; short tt[2] = { 0, 0 }; unsigned uf[2] = { 0, 0 };
        for (int on = 0; on < 2; on++) {
            s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
            s64_set_enhancement(c, S64_ENH_NO_NAVI_CALL, on);
            n->rdram[(V->save + 0x22) & 0x1fffffff] = 1;
            wr16(n, P + 0x1887A, 0xB200); n->rdram[(P + 0x18875) & 0x1fffffff] = 20; run(c, 600, 0, 0, 0, 0, 0);
            unsigned p = find_play(n), link = p ? rd(n, p + 0x1CB0 + 2 * 12 + 4) : 0, msg = 0;
            for (int cat = 0; p && cat < 12 && !msg; cat++)
                for (unsigned a = rd(n, p + 0x1CB0 + cat * 12 + 4); a && !msg; a = rd(n, a + 0x12C))
                    if ((rd(n, a) >> 16) == 0x0146) msg = a;
            if (!msg || !link) { printf("  no ElfMsg3 on the Snowhead path\n"); s64_close(c); break; }
            for (int q = 0; q < 3; q++) { wr(n, link + 0x24 + 4 * q, rd(n, msg + 0x24 + 4 * q)); wr(n, link + 0x108 + 4 * q, rd(n, msg + 0x24 + 4 * q)); }
            for (int f = 0; f < 300 && opened[on] < 0; f++) {
                frame(c, on && f >= 200 && f < 202 ? 0x0008 : 0, 0, 0, 0, 0);
                if (n->rdram[(p + V->msg_mode) & 0x1FFFFFFF]) opened[on] = f;
                if (f == 50) tt[on] = (short)(rd(n, link + 0xA84) >> 16);
            }
            uf[on] = s64_navi_unforced(c); s64_close(c);
        }
        printf("  Snowhead path talk: off: text box at frame %d, Tatl's text %d; on: %d, %d (%u updates made optional)\n",
               opened[0], tt[0], opened[1], tt[1], uf[1]);
        CHECK(opened[0] >= 0 && opened[0] < 200 && tt[0] == -0x237, "off: Tatl makes Link talk");
        CHECK(opened[1] >= 200 && tt[1] == 0x237 && uf[1] >= 1, "on: the talk waits for C-up, and comes with it");
      } }

    puts("8. fast chests");
    { /* OoT: Mido's house (entrance 0x0433); MM: the Clock Town chest reached by entrance 0x3000.
       * The chest is made to hold an item with the long opening (OoT 0x27 the Kokiri Sword, MM 0x37),
       * Link is put 40 units in front of it facing it, and A opens it. The text box comes sooner with
       * the switch on, and the get-item table is as it was afterwards. */
      const unsigned gi = mm ? 0x37 : 0x27, scene = mm ? 0x001B : 0x0028, box_id = mm ? 0x0006 : 0x000A;
      const unsigned list0 = mm ? 0x1CB0 : 0x1C24 + 0x0C, lstep = mm ? 12 : 8, prev = mm ? 0x108 : 0x100;
      int at[2] = { -1, -1 }; unsigned flips[2] = { 0, 0 }; int same_table = 1;
      for (int on = 0; on < 2; on++) {
          s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
          s64_set_enhancement(c, S64_ENH_FAST_CHESTS, on);
          if (mm) { wr16(n, P + 0x1887A, 0x3000); n->rdram[(P + 0x18875) & 0x1fffffff] = 20; run(c, 600, 0, 0, 0, 0, 0); }
          else { n->rdram[(P + 0x11E1A) & 0x1fffffff] = 0x04; n->rdram[(P + 0x11E1B) & 0x1fffffff] = 0x33; n->rdram[(P + 0x11E15) & 0x1fffffff] = 20; run(c, 400, 0, 0, 0, 0, 0); }
          const unsigned p = find_play(n);
          const unsigned pl = p ? rd(n, p + list0 + 2 * lstep + 4) : 0, box = p ? rd(n, p + list0 + 11 * lstep + 4) : 0;
          if (on == 0) printf("  scene %04x, chest %04x params %04x\n", p ? rd(n, p + 0xA4) >> 16 : 0, box ? rd(n, box) >> 16 : 0, box ? rd(n, box + 0x1C) >> 16 : 0);
          if (!p || (rd(n, p + 0xA4) >> 16) != scene || !box || (rd(n, box) >> 16) != box_id) { s64_close(c); break; }
          /* the item is read from the params when the chest is made; MM keeps its own copy at +0x21E */
          wr16(n, box + 0x1C, ((rd(n, box + 0x1C) >> 16) & 0xF01F) | gi << 5);
          if (mm) wr16(n, box + 0x21E, gi);
          /* in front of the chest along its facing, turned back towards it */
          const unsigned byaw = mm ? rd(n, box + 0x30) & 0xFFFF : 0x4000, lyaw = (byaw + 0x8000) & 0xFFFF;
          const float a = byaw * (6.2831853f / 65536.0f);
          float pos[3] = { rf(n, box + 0x24) + 40 * sinf(a), mm ? rf(n, box + 0x28) : 0, rf(n, box + 0x2C) + 40 * cosf(a) }; unsigned v;
          for (int o = 0; o < 2; o++) for (int k = 0; k < 3; k++) { memcpy(&v, &pos[k], 4); wr(n, pl + (o ? prev : 0x24) + 4 * k, v); }
          wr16(n, pl + 0x32, lyaw);
          if (mm) { wr16(n, pl + 0xBE, lyaw); wr16(n, pl + 0xAD4, lyaw); } else { wr16(n, pl + 0xB6, lyaw); wr16(n, pl + 0x83C, lyaw); }
          run(c, mm ? 40 : 10, 0, 0, 0, 0, 0);
          const unsigned draw = GI_TABLE[V - TV] + (gi - 1) * 6 + 2;    /* the item's draw byte */
          const unsigned char was = n->rdram[draw & 0x1fffffff];
          run(c, mm ? 6 : 3, 0x8000, 0, 0, 0, 0);
          for (int f = 0; f < 600 && at[on] < 0; f++) { frame(c, 0, 0, 0, 0, 0); if (n->rdram[(p + V->msg_mode) & 0x1fffffff]) at[on] = f; }
          flips[on] = s64_chest_flips(c);
          run(c, 30, 0, 0, 0, 0, 0);
          same_table &= was > 0 && was < 0x80 && n->rdram[draw & 0x1fffffff] == was;
          if (on) { run(c, 5, 0, 0, 0, 0, 0); shot(c, "fast_chest_text"); }
          s64_close(c);
      }
      printf("  text box at frame %d off, %d on; %u short openings counted\n", at[0], at[1], flips[1]);
      CHECK(at[0] > 0 && at[1] > 0, "the chest opened both times");
      if (!text_cache[0] && at[0] > 0 && at[0] == at[1])   /* a seed: the text was skipped on the way */
          CHECK(1, "the seed opens this chest fast itself: the same frame both ways");
      else
          CHECK(at[1] > 0 && at[1] + 200 < at[0], "on: the text box comes at least 200 frames sooner");
      CHECK(flips[0] == 0 && flips[1] > 0, "only the run with the switch on used the short opening");
      CHECK(same_table, "the get-item table is as it was afterwards (long opening for the item)");
    }

    puts("9. D-pad in menus");
    { /* the same presses three ways: the D-pad with the switch off, with it on, and the D-pad
       * together with the stick pushed the same way with it off. On must be the third exactly. */
      static const unsigned dirs[] = { 0x0100, 0x0100, 0x0400, 0x0200, 0x0800, 0x0100 };
      #define DX(d) ((d) == 0x0100 ? 80 : (d) == 0x0200 ? -80 : 0)
      #define DY(d) ((d) == 0x0800 ? 80 : (d) == 0x0400 ? -80 : 0)
      uint64_t hg[2], hp[3], hf[3]; unsigned dp[3], df[3]; int up_play = -1, up_pause = -1;
      for (int k = 0; k < 2; k++) {                      /* gameplay: the D-pad stays the D-pad */
          s64_core *c = from_state(TR, st, sz); s64_set_enhancement(c, S64_ENH_NO_SHAKE, 1); s64_set_enhancement(c, S64_ENH_DPAD_MENUS, k);
          for (int d = 0; d < 6; d++) { run(c, 10, dirs[d], 0, 0, 0, 0); run(c, 10, 0, 0, 0, 0, 0); }
          hg[k] = state_hash(c); if (k) { dp[0] = s64_dpad_frames(c); up_play = s64_menu_up(c); } s64_close(c); }
      CHECK(hg[0] == hg[1] && dp[0] == 0, "gameplay: the D-pad does what it did with the switch on (%u frames turned into the stick)", dp[0]);
      for (int k = 0; k < 3; k++) {                      /* the pause menu */
          s64_core *c = from_state(TR, st, sz); s64_set_enhancement(c, S64_ENH_NO_SHAKE, 1); s64_set_enhancement(c, S64_ENH_DPAD_MENUS, k == 1);
          run(c, 20, 0, 0, 0, 0, 0); run(c, 3, 0x1000, 0, 0, 0, 0); run(c, 80, 0, 0, 0, 0, 0);
          if (k == 1) { shot(c, "dpad_pause_before"); up_pause = s64_menu_up(c); }
          for (int d = 0; d < 6; d++) { run(c, 4, dirs[d], k == 2 ? DX(dirs[d]) : 0, k == 2 ? DY(dirs[d]) : 0, 0, 0); run(c, 15, 0, 0, 0, 0, 0); }
          if (k == 1) shot(c, "dpad_pause_after");
          hp[k] = state_hash(c); dp[k] = s64_dpad_frames(c); s64_close(c); }
      CHECK(hp[1] == hp[2] && dp[1] == 24, "pause menu: the D-pad with the switch on is the stick (%u frames)", dp[1]);
      CHECK(hp[0] != hp[1], "pause menu: and with it off the D-pad does something else (nothing)");
      CHECK(up_play == 0 && up_pause == 1, "the menu flag for the player: %d in play, %d paused", up_play, up_pause);
      for (int k = 0; k < 3; k++) {                      /* the file select, from power-on */
          s64_core *c = open_core(TR); s64_set_enhancement(c, S64_ENH_SKIP_INTRO, 1); s64_set_enhancement(c, S64_ENH_DPAD_MENUS, k == 1);
          run(c, 700, 0, 0, 0, 0, 0);
          for (int d = 2; d < 5; d++) { run(c, 4, dirs[d], k == 2 ? DX(dirs[d]) : 0, k == 2 ? DY(dirs[d]) : 0, 0, 0); run(c, 20, 0, 0, 0, 0, 0); }
          if (k == 1) shot(c, "dpad_file_select");
          hf[k] = state_hash(c); df[k] = s64_dpad_frames(c); s64_close(c); }
      CHECK(hf[1] == hf[2] && df[1] == 12, "file select: the D-pad with the switch on is the stick (%u frames)", df[1]);
      CHECK(hf[0] != hf[1], "file select: and with it off it isn't");
      (void)df; }

    puts("10. the right stick aims");
    { /* the slingshot (OoT) or bow (MM) put on C-left by hand and taken out, then the view held
       * up for 30 frames four ways: the right stick with the free camera off, with it on, the
       * main stick pushed down (the game's way to look up) with it on, and nothing. With the
       * camera on, the right stick must be the main stick pushed down exactly. */
      uint64_t ha[4]; unsigned af[4]; int mode[4]; float lift[4];
      for (int k = 0; k < 4; k++) {
          s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
          unsigned char *sv = n->rdram + (V->save & 0x1FFFFFFF);
          if (mm) { sv[0x4D] = 1; sv[0x5D] = 1; sv[0x71] = 1; sv[0xA1] = 30; }      /* bow */
          else { sv[0x69] = 6; sv[0x6C] = 6; sv[0x7A] = 6; sv[0x92] = 30; }      /* slingshot */
          s64_set_enhancement(c, S64_ENH_NO_SHAKE, 1);
          s64_set_enhancement(c, S64_ENH_FREECAM, k != 0);
          run(c, 20, 0, 0, 0, 0, 0); run(c, 3, 0x0002, 0, 0, 0, 0); run(c, 60, 0, 0, 0, 0, 0);
          mode[k] = rs16(n, CAM + 0x144);
          float y0, p0, d0, y1, p1, d1; view(c, &y0, &p0, &d0);
          run(c, 30, 0, 0, k == 2 ? -60 : 0, 0, k < 2 ? 60 : 0);
          view(c, &y1, &p1, &d1); lift[k] = (p0 - p1) * 57.3f;      /* eye lower = looking up */
          if (k == 1) shot(c, "aim_up");
          run(c, 10, 0, 0, 0, 0, 0);
          ha[k] = state_hash(c); af[k] = s64_aim_frames(c); s64_close(c); }
      printf("  camera mode once aimed: %d; view lifted %.0f / %.0f / %.0f / %.0f degrees\n", mode[1], lift[0], lift[1], lift[2], lift[3]);
      CHECK(mode[1] == (mm ? 0xC : 0xB), "the %s is out (camera mode %d)", mm ? "bow" : "slingshot", mode[1]);
      CHECK(ha[1] == ha[2] && af[1] == 30, "on: the right stick up is the main stick down (%u frames)", af[1]);
      CHECK(lift[1] > 5, "on: and it looks up (%.0f degrees)", lift[1]);
      CHECK(ha[0] == ha[3] && af[0] == 0, "off: the right stick does nothing while aiming");
      if (!mm) { /* OoT: adult Link (the age in the save and the PlayState's copy it is restored
                  * from on a scene change, at +0x11DE8, set to adult, then a warp to Kakariko)
                  * with the hookshot on C-left, the free camera on, the right stick held up */
          s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
          unsigned char *sv = n->rdram + (V->save & 0x1FFFFFFF);
          sv[4] = sv[5] = sv[6] = sv[7] = 0; n->rdram[(P + 0x11DE8) & 0x1fffffff] = 0;
          wr16(n, P + 0x11E1A, 0x00DB); n->rdram[(P + 0x11E15) & 0x1fffffff] = 20;
          run(c, 900, 0, 0, 0, 0, 0);
          sv[0x69] = 0x0A; sv[0x6C] = 9; sv[0x74 + 9] = 0x0A;                 /* hookshot */
          s64_set_enhancement(c, S64_ENH_NO_SHAKE, 1); s64_set_enhancement(c, S64_ENH_FREECAM, 1);
          run(c, 3, 0x0002, 0, 0, 0, 0); run(c, 60, 0, 0, 0, 0, 0);
          int hm = rs16(n, CAM + 0x144), age = sv[7];
          float y0, p0, d0, y1, p1, d1; view(c, &y0, &p0, &d0);
          run(c, 30, 0, 0, 0, 0, 60); view(c, &y1, &p1, &d1);
          shot(c, "aim_hookshot_up");
          unsigned hf = s64_aim_frames(c); s64_close(c);
          printf("  adult with the hookshot: age %d, camera mode %d, view lifted %.0f degrees\n", age, hm, (p0 - p1) * 57.3f);
          CHECK(age == 0 && hm == 7, "the hookshot is out as adult Link (camera mode %d)", hm);
          CHECK(hf == 30 && (p0 - p1) * 57.3f > 5, "on: the right stick aims the hookshot up (%u frames)", hf);
      }
    }

    puts("11. fast songs");
    { /* the ocarina put on C-left by hand with three songs learned, then Zelda's Lullaby (OoT) or
       * the Song of Healing (MM) played on the C buttons, off and on. The message modes the game
       * goes through are recorded: with the option on it must go through the same ones in the same
       * order, but leave the "song played" display (OoT 0x13, MM 0x14) within a few frames
       * instead of after the playback. */
      const int shown = mm ? 0x14 : 0x13, NF = 800;
      const unsigned notes[6] = { 0x2, mm ? 0x1 : 0x8, mm ? 0x4 : 0x1, 0x2, mm ? 0x1 : 0x8, mm ? 0x4 : 0x1 };
      int seq[2][32], ns[2] = { 0, 0 }, from[2] = { -1, -1 }, to[2] = { -1, -1 }, done[2] = { -1, -1 };
      unsigned skips[2];
      for (int on = 0; on < 2; on++) {
          s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
          unsigned char *sv = n->rdram + (V->save & 0x1FFFFFFF);
          if (mm) { sv[0x4D] = 0; sv[0x5D] = 0; sv[0x70] = 0; sv[0xBD] = 0x03; sv[0xBE] = 0xFF; sv[0xBF] = 0xC0; }
          else { sv[0x69] = 7; sv[0x6C] = 7; sv[0x7B] = 7; sv[0xA5] = 0x03; sv[0xA6] = 0xFF; sv[0xA7] = 0xC0; }
          s64_set_enhancement(c, S64_ENH_FAST_SONGS, on);
          for (int f = 0; f < NF; f++) {
              unsigned b = 0;
              if (f >= 30 && f < 36) b = 0x0002;                        /* take the ocarina out */
              for (int i = 0; i < 6; i++) if (f >= 120 + 20 * i && f < 128 + 20 * i) b = notes[i];
              frame(c, b, 0, 0, 0, 0);
              int m = n->rdram[(P + V->msg_mode) & 0x1fffffff];
              if (ns[on] < 32 && (ns[on] == 0 || seq[on][ns[on] - 1] != m)) seq[on][ns[on]++] = m;
              if (m == shown && from[on] < 0) from[on] = f;
              if (from[on] >= 0 && to[on] < 0 && m != shown) to[on] = f;
              if (to[on] >= 0 && done[on] < 0 && m == 0) done[on] = f;
              if (on && to[on] >= 0 && f == to[on] + 30) shot(c, "fast_songs_text");
          }
          skips[on] = s64_song_skips(c); s64_close(c);
          printf("  %s: modes", on ? "on" : "off");
          for (int i = 0; i < ns[on]; i++) printf(" %x", seq[on][i]);
          printf("; song shown frames %d-%d, back to play at %d, %u skipped\n", from[on], to[on], done[on], skips[on]);
      }
      CHECK(from[0] > 0 && to[0] - from[0] > 200 && skips[0] == 0, "off: the song plays back (%d frames)", to[0] - from[0]);
      CHECK(from[1] > 0 && to[1] - from[1] <= 5 && skips[1] == 1, "on: the playback ends at once (%d frames)", to[1] - from[1]);
      CHECK(ns[0] == ns[1] && !memcmp(seq[0], seq[1], sizeof(int) * ns[0]) && done[1] > 0,
            "on: the same steps after it (the song's name, its effect), back to play %d frames sooner", done[0] - done[1]);
    }

    puts("12. fast mask transformation");
    if (!mm) {
      /* Ocarina of Time has no transformation: with the option on, the same game */
      uint64_t h[2];
      for (int on = 0; on < 2; on++) {
          s64_core *c = from_state(TR, st, sz);
          int took = s64_set_enhancement(c, S64_ENH_FAST_TRANSFORM, on);
          if (on) CHECK(took == 0, "not offered in Ocarina of Time");
          run(c, 30, 0, 0, 0, 0, 0); run(c, 3, 0x0002, 0, 0, 0, 0); run(c, 120, 0, 0, 60, 0, 0);
          h[on] = state_hash(c); s64_close(c); }
      CHECK(h[0] == h[1], "on: nothing changes in Ocarina of Time");
    } else {
      /* the Deku Mask put on C-left by hand, put on and then taken off again, off and on. Each
       * time the stick is held up from a few frames after the press: Link moving off his spot is
       * when the game handed control back. The form byte must say Deku after the first and human
       * after the second, as without the option. */
      int moved[2][2], form[2][2], back[2][2]; unsigned sk[2];
      for (int on = 0; on < 2; on++) {
          s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
          unsigned char *sv = n->rdram + (V->save & 0x1FFFFFFF);
          sv[0x4D] = 0x32; sv[0x5D] = 0x29; sv[0x99] = 0x32;                /* Deku Mask on C-left */
          if (s64_set_enhancement(c, S64_ENH_FAST_TRANSFORM, on) != 1 && on) CHECK(0, "offered in Majora's Mask");
          run(c, 30, 0, 0, 0, 0, 0);
          for (int t = 0; t < 2; t++) {
              unsigned pl = rd(n, rd(n, P + V->cam_ptrs) + 0x90);
              float x0 = rf(n, pl + 0x24), z0 = rf(n, pl + 0x2C);
              moved[on][t] = back[on][t] = -1; int sub = 0;
              for (int f = 0; f < 500 && moved[on][t] < 0; f++) {
                  frame(c, f < 3 ? 0x0002 : 0, 0, f >= 6 ? 60 : 0, 0, 0);
                  pl = rd(n, rd(n, P + V->cam_ptrs) + 0x90);
                  float dx = rf(n, pl + 0x24) - x0, dz = rf(n, pl + 0x2C) - z0;
                  int aid = rs16(n, P + V->cam_ptrs + 0x10);           /* the active camera's id */
                  if (aid) sub = 1;
                  if (back[on][t] < 0 && sub && !aid) back[on][t] = f;
                  if (dx * dx + dz * dz > 4.0f) moved[on][t] = f;
                  if (on && t == 0 && f == 75) shot(c, "fast_transform_flash");
              }
              form[on][t] = sv[0x20];
              if (on && t == 0) shot(c, "fast_transform_deku");
              run(c, 40, 0, 0, 0, 0, 0);
          }
          sk[on] = s64_xf_skips(c); s64_close(c);
          printf("  %s: Deku Link moves at frame %d (view back at %d), human Link at %d (%d); forms %d, %d; %u cut short\n",
                 on ? "on" : "off", moved[on][0], back[on][0], moved[on][1], back[on][1], form[on][0], form[on][1], sk[on]);
      }
      CHECK(moved[0][0] > 200 && moved[0][1] > 200 && sk[0] == 0, "off: each change holds Link for %d / %d frames", moved[0][0], moved[0][1]);
      CHECK(moved[1][0] > 0 && moved[1][0] < 150 && moved[1][1] > 0 && moved[1][1] < 150 && sk[1] == 2,
            "on: Link moves after %d / %d frames", moved[1][0], moved[1][1]);
      CHECK(back[1][0] > 0 && back[1][0] <= moved[1][0] && back[1][1] > 0 && back[1][1] <= moved[1][1],
            "on: the game's view is back by then");
      CHECK(form[0][0] == 3 && form[0][1] == 4 && form[1][0] == 3 && form[1][1] == 4, "on and off: Deku, then human again");
    }

    puts("13. short Song of Time swirl");
    if (!mm) puts("  (Majora's Mask only)");
    else {
      /* the Song of Time played and "Yes" taken, with fast songs on both times; for "off" the
       * option is switched off once the swirl scene is on its way. The swirl cutscene is known by
       * its script's first words; the trip it ends in is the transition trigger (0x14) after that.
       * The save the game has made on arrival must be the same byte for byte. */
      enum { SV = 0x5000 };
      static unsigned char save[2][SV];
      int arrive[2] = { -1, -1 }, swirl[2] = { -1, -1 }; unsigned sk[2];
      const unsigned notes[6] = { 0x1, 0x8000, 0x4, 0x1, 0x8000, 0x4 };
      for (int on = 0; on < 2; on++) {
          s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
          unsigned char *sv = n->rdram + (V->save & 0x1FFFFFFF);
          sv[0x4D] = 0; sv[0x5D] = 0; sv[0x70] = 0; sv[0xBD] = 0x03; sv[0xBE] = 0xFF; sv[0xBF] = 0xC0;
          s64_set_enhancement(c, S64_ENH_FAST_SONGS, 1);
          unsigned p = P;
          for (int f = 0; f < 1700 && arrive[on] < 0; f++) {
              if (f == 600 && !on) s64_set_enhancement(c, S64_ENH_FAST_SONGS, 0);
              unsigned b = 0;
              if (f >= 30 && f < 36) b = 0x0002;                        /* take the ocarina out */
              for (int i = 0; i < 6; i++) if (f >= 120 + 20 * i && f < 128 + 20 * i) b = notes[i];
              if (f >= 450 && f < 454) b = 0x8000;                      /* "Yes" */
              frame(c, b, 0, 0, 0, 0);
              if (!(rd(n, p + V->cam_ptrs) == p + V->main_cam)) { p = find_play(n); if (!p) continue; }
              unsigned scr = rd(n, p + 0x1F28);
              if (swirl[on] < 0 && n->rdram[(p + 0x1F2C) & 0x1FFFFFFF] == 2 && scr >> 24 == 0x80
                  && rd(n, scr) == 7 && rd(n, scr + 4) == 0x4EC) swirl[on] = f;
              if (on && swirl[on] >= 0 && f == swirl[on] + 30) shot(c, "fast_songs_time_swirl");
              if (swirl[on] >= 0 && arrive[on] < 0 && n->rdram[(p + 0x18875) & 0x1FFFFFFF] == 0x14) {
                  arrive[on] = f; memcpy(save[on], sv, SV); }
          }
          sk[on] = s64_sot_skips(c); s64_close(c);
          printf("  %s: swirl from frame %d, on the way to the first day at %d; %u cut short\n",
                 on ? "on" : "off", swirl[on], arrive[on], sk[on]);
      }
      int nd = 0; for (int i = 0; i < SV; i++) nd += save[0][i] != save[1][i];
      CHECK(swirl[0] > 0 && arrive[0] - swirl[0] > 800 && sk[0] == 0, "off: the swirl runs %d frames", arrive[0] - swirl[0]);
      CHECK(swirl[1] > 0 && arrive[1] - swirl[1] < 120 && sk[1] == 1, "on: it runs %d frames", arrive[1] - swirl[1]);
      CHECK(arrive[0] > 0 && arrive[1] > 0 && nd == 0, "on: the save is the same on arrival (%d bytes differ)", nd);
    }

    puts("14. short warp song arrival");
    if (mm) puts("  (Ocarina of Time only)");
    else {
      /* the Minuet of Forest played and "OK" taken, with fast songs on both times; for "off" the
       * option is switched off on the way (after the playback was cut short). The arrival
       * cutscene is known by its script's first words; from then on the stick is held up, and
       * Link moving off the warp pad is when the game handed control back. The save (the part a
       * save file holds; after it come the HUD's fade states, at a different point by then) must
       * be the same then, apart from Navi's timer (bytes 0x38-0x39), which counts while Link moves.
       * The cutscene state is PlayState+0x1D6C in every Ocarina of Time version, its script 4 before. */
      enum { SV = 0x1354 };
      static unsigned char save[2][SV];
      int arrive[2] = { -1, -1 }, moved[2] = { -1, -1 }, scene[2] = { -1, -1 }, last[2] = { -1, -1 }; unsigned sk[2];
      const unsigned notes[6] = { 0x8000, 0x8, 0x2, 0x1, 0x2, 0x1 };
      for (int on = 0; on < 2; on++) {
          s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
          unsigned char *sv = n->rdram + (V->save & 0x1FFFFFFF);
          sv[0x69] = 7; sv[0x6C] = 7; sv[0x7B] = 7; sv[0xA5] = 0x03; sv[0xA6] = 0xFF; sv[0xA7] = 0xC0;
          s64_set_enhancement(c, S64_ENH_FAST_SONGS, 1);
          unsigned p = P; float x0 = 0, z0 = 0;
          for (int f = 0; f < 1500 && moved[on] < 0; f++) {
              if (f == 600 && !on) s64_set_enhancement(c, S64_ENH_FAST_SONGS, 0);
              unsigned b = 0;
              if (f >= 30 && f < 36) b = 0x0002;                        /* take the ocarina out */
              for (int i = 0; i < 6; i++) if (f >= 120 + 20 * i && f < 128 + 20 * i) b = notes[i];
              if (f >= 440 && f < 444) b = 0x8000;                      /* "OK" */
              frame(c, b, 0, arrive[on] >= 0 ? 60 : 0, 0, 0);
              if (!(rd(n, p + V->cam_ptrs) == p + V->main_cam)) { p = find_play(n); if (!p) continue; }
              unsigned scr = rd(n, p + 0x1D68), pl = rd(n, rd(n, p + V->cam_ptrs) + 0x90);
              last[on] = rs16(n, p + 0xA4);
              if (arrive[on] < 0 && n->rdram[(p + 0x1D6C) & 0x1FFFFFFF] == 2 && scr >> 24 == 0x80
                  && rd(n, scr) == 5 && rd(n, scr + 8) == 0x2D && rd(n, scr + 16) == 0x00050024) {
                  arrive[on] = f; scene[on] = rs16(n, p + 0xA4); x0 = rf(n, pl + 0x24); z0 = rf(n, pl + 0x2C); }
              if (on && arrive[on] >= 0 && f == arrive[on] + 95) shot(c, "fast_songs_warp_in");
              if (arrive[on] >= 0 && pl >> 24 == 0x80) {
                  float dx = rf(n, pl + 0x24) - x0, dz = rf(n, pl + 0x2C) - z0;
                  if (dx * dx + dz * dz > 4.0f) { moved[on] = f; memcpy(save[on], sv, SV); }
              }
          }
          sk[on] = s64_warp_skips(c); s64_close(c);
          printf("  %s: arrival cutscene in scene %x from frame %d, Link moves at %d; %u cut short\n",
                 on ? "on" : "off", scene[on], arrive[on], moved[on], sk[on]);
      }
      int nd = 0; for (int i = 0; i < SV; i++) nd += i != 0x38 && i != 0x39 && save[0][i] != save[1][i];
      if (arrive[0] < 0)     /* randomizer seeds leave the warp cutscenes out themselves */
        CHECK(arrive[1] < 0 && sk[0] == 0 && sk[1] == 0 && last[0] == 0x56 && last[1] == 0x56,
              "no arrival cutscene in this game: nothing cut short, Sacred Forest Meadow reached");
      else {
        CHECK(arrive[0] > 0 && moved[0] - arrive[0] > 250 && sk[0] == 0, "off: Link moves %d frames after the arrival starts", moved[0] - arrive[0]);
        CHECK(arrive[1] > 0 && moved[1] - arrive[1] < moved[0] - arrive[0] - 120 && sk[1] == 1,
              "on: after %d frames", moved[1] - arrive[1]);
        CHECK(scene[0] == 0x56 && scene[1] == 0x56 && nd == 0, "on: the same place (Sacred Forest Meadow) and save (%d bytes differ)", nd);
      }
    }

    puts("15. short Song of Double Time swirl");
    if (!mm) puts("  (Majora's Mask only)");
    else {
      /* the Song of Double Time played and "Yes" taken, with fast songs on both times; for "off"
       * the option is switched off right after "Yes" (the playback before it was cut short both
       * times). The trip at the swirl's end is the transition trigger (0x14); the save must be the
       * same byte for byte then. */
      enum { SV = 0x5000 };
      static unsigned char save[2][SV];
      int trip[2] = { -1, -1 }; unsigned sk[2], tm[2] = { 0, 0 };
      const unsigned notes[6] = { 0x1, 0x1, 0x8000, 0x8000, 0x4, 0x4 };
      for (int on = 0; on < 2; on++) {
          s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
          unsigned char *sv = n->rdram + (V->save & 0x1FFFFFFF);
          sv[0x4D] = 0; sv[0x5D] = 0; sv[0x70] = 0; sv[0xBD] = 0x03; sv[0xBE] = 0xFF; sv[0xBF] = 0xC0;
          s64_set_enhancement(c, S64_ENH_FAST_SONGS, 1);
          unsigned p = P;
          for (int f = 0; f < 1200 && trip[on] < 0; f++) {
              if (f == 460 && !on) s64_set_enhancement(c, S64_ENH_FAST_SONGS, 0);
              unsigned b = 0;
              if (f >= 30 && f < 36) b = 0x0002;                        /* take the ocarina out */
              for (int i = 0; i < 6; i++) if (f >= 120 + 20 * i && f < 128 + 20 * i) b = notes[i];
              if (f >= 450 && f < 454) b = 0x8000;                      /* "Yes" */
              frame(c, b, 0, 0, 0, 0);
              if (on && f == 540) shot(c, "fast_songs_double_time");
              if (!(rd(n, p + V->cam_ptrs) == p + V->main_cam)) { p = find_play(n); if (!p) continue; }
              if (f > 454 && n->rdram[(p + 0x18875) & 0x1FFFFFFF] == 0x14) {
                  trip[on] = f; memcpy(save[on], sv, SV); tm[on] = (sv[0xC] << 8) | sv[0xD]; }
          }
          sk[on] = s64_dt_skips(c); s64_close(c);
          printf("  %s: on the way at frame %d, clock %04x; %u cut short\n", on ? "on" : "off", trip[on], tm[on], sk[on]);
      }
      int nd = 0; for (int i = 0; i < SV; i++) nd += save[0][i] != save[1][i];
      CHECK(trip[0] > 0 && trip[0] - 454 > 300 && sk[0] == 0, "off: the swirl runs %d frames after \"Yes\"", trip[0] - 454);
      CHECK(trip[1] > 0 && trip[1] - 454 < trip[0] - 454 - 200 && sk[1] == 1, "on: %d frames", trip[1] - 454);
      CHECK(trip[0] > 0 && trip[1] > 0 && nd == 0, "on: the save is the same on the way (%d bytes differ)", nd);
    }

    puts("16. short Song of Soaring departure");
    if (!mm) puts("  (Majora's Mask only)");
    else {
      /* the Clock Town owl statue marked as activated, the Song of Soaring played, the map's
       * cursor taken (it starts on Clock Town) and "Yes"; for "off" the option is switched off
       * right after "Yes". The trip is the transition trigger (0x14) with Clock Town as the next
       * entrance both times; the save must be the same byte for byte then. */
      enum { SV = 0x5000 };
      static unsigned char save[2][SV];
      int trip[2] = { -1, -1 }; unsigned sk[2], to[2] = { 0, 0 };
      const unsigned notes[6] = { 0x4, 0x2, 0x8, 0x4, 0x2, 0x8 };
      for (int on = 0; on < 2; on++) {
          s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
          unsigned char *sv = n->rdram + (V->save & 0x1FFFFFFF);
          sv[0x4D] = 0; sv[0x5D] = 0; sv[0x70] = 0; sv[0xBD] = 0x03; sv[0xBE] = 0xFF; sv[0xBF] = 0xC0;
          sv[0x47] |= 0x10;                                             /* the Clock Town owl */
          s64_set_enhancement(c, S64_ENH_FAST_SONGS, 1);
          unsigned p = P;
          for (int f = 0; f < 1500 && trip[on] < 0; f++) {
              if (f == 656 && !on) s64_set_enhancement(c, S64_ENH_FAST_SONGS, 0);
              unsigned b = 0;
              if (f >= 30 && f < 36) b = 0x0002;                        /* take the ocarina out */
              for (int i = 0; i < 6; i++) if (f >= 120 + 20 * i && f < 128 + 20 * i) b = notes[i];
              if (f >= 600 && f < 604) b = 0x8000;                      /* Clock Town on the map */
              if (f >= 650 && f < 654) b = 0x8000;                      /* "Yes" */
              frame(c, b, 0, 0, 0, 0);
              if (on && f == 760) shot(c, "fast_songs_soaring");
              if (!(rd(n, p + V->cam_ptrs) == p + V->main_cam)) { p = find_play(n); if (!p) continue; }
              if (f > 654 && n->rdram[(p + 0x18875) & 0x1FFFFFFF] == 0x14) {
                  trip[on] = f; memcpy(save[on], sv, SV);
                  to[on] = (n->rdram[(p + 0x1887A) & 0x1FFFFFFF] << 8) | n->rdram[(p + 0x1887B) & 0x1FFFFFFF]; }
          }
          sk[on] = s64_sc_skips(c); s64_close(c);
          printf("  %s: on the way at frame %d to entrance %04x; %u cut short\n", on ? "on" : "off", trip[on], to[on], sk[on]);
      }
      int nd = 0; for (int i = 0; i < SV; i++) nd += save[0][i] != save[1][i];
      CHECK(trip[0] > 0 && trip[0] - 654 > 350 && sk[0] == 0, "off: the departure runs %d frames after \"Yes\"", trip[0] - 654);
      CHECK(trip[1] > 0 && trip[1] - 654 < trip[0] - 654 - 100 && sk[1] == 1, "on: %d frames", trip[1] - 654);
      CHECK(trip[0] > 0 && to[0] == to[1], "on: the same destination");
      CHECK(trip[0] > 0 && trip[1] > 0 && nd == 0, "on: the save is the same on the way (%d bytes differ)", nd);
    }

    puts("17. skip area intros");
    { /* a warp (next entrance, transition trigger) to two places first visited on this save, with
       * the option off and on: OoT from the forest to Kakariko Village and Lake Hylia, MM from
       * South Clock Town to the Southern Swamp and Great Bay Coast. The cutscene runs from the
       * state byte (OoT PlayState+0x1D6C, MM +0x1F2C) leaving 0 until it is back at 0. The saves
       * are compared at the same frame (after both have ended), not at each one's end: OoT's clock
       * runs during some intros (Lake Hylia's), so it only matches once as much time has passed.
       * Left out: OoT's Navi timer (0x38-0x39), which counts only while Link can move; MM's clock
       * (0x0C-0x0D, its copy at 0x3F52-0x3F53) and a value taken from it (0x3EAE-0x3EAF): MM's
       * clock stands still during a cutscene, so with the pan cut short it has run further. */
      const int SV = mm ? 0x5000 : 0x1354, NF = mm ? 900 : 800;
      const unsigned ENT = mm ? 0x1887A : 0x11E1A, TRIG = mm ? 0x18875 : 0x11E15, CS = mm ? 0x1F2C : 0x1D6C;
      static const unsigned skip_oot[] = { 0x38, 0x39 }, skip_mm[] = { 0x0C, 0x0D, 0x3F52, 0x3F53, 0x3EAE, 0x3EAF };
      static unsigned char save[2][0x5000];
      static const struct { unsigned ent, scene; const char *name; } A_OOT[] = {
          { 0x00DB, 0x52, "kakariko" }, { 0x0102, 0x57, "lake_hylia" } }, A_MM[] = {
          { 0x8400, 0x45, "southern_swamp" }, { 0x6800, 0x37, "great_bay_coast" } };
      const typeof(*A_OOT) *A = mm ? A_MM : A_OOT;
      for (int a = 0; a < 2; a++) {
          int start[2] = { -1, -1 }, end[2] = { -1, -1 }, scene[2] = { -1, -1 }; unsigned sk[2];
          for (int on = 0; on < 2; on++) {
              s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
              unsigned char *sv = n->rdram + (V->save & 0x1FFFFFFF);
              s64_set_enhancement(c, S64_ENH_SKIP_AREA_INTROS, on);
              unsigned p = P;
              wr16(n, p + ENT, A[a].ent); n->rdram[(p + TRIG) & 0x1FFFFFFF] = 20;
              for (int f = 0; f <= NF; f++) {
                  frame(c, 0, 0, 0, 0, 0);
                  if (on && end[on] >= 0 && f == end[on] + 30) {
                      char nm[64]; snprintf(nm, sizeof nm, "skip_area_intro_%s", A[a].name); shot(c, nm); }
                  if (f == NF) memcpy(save[on], sv, SV);
                  if (!(rd(n, p + V->cam_ptrs) == p + V->main_cam)) { p = find_play(n); if (!p) continue; }
                  int cs = n->rdram[(p + CS) & 0x1FFFFFFF], sc = rs16(n, p + 0xA4);
                  if (start[on] < 0 && cs && sc == (int)A[a].scene) start[on] = f;
                  if (start[on] >= 0 && end[on] < 0 && !cs) end[on] = f;
                  scene[on] = sc;
                  if (start[on] < 0 && f >= 700) break;     /* no cutscene here */
              }
              sk[on] = s64_intro_skips(c); s64_close(c);
              printf("  %s, %s: scene %x, cutscene frames %d-%d; %u cut short\n", A[a].name, on ? "on" : "off", scene[on], start[on], end[on], sk[on]);
          }
          if (start[0] < 0)     /* a save (or a seed) that has seen this place already */
            CHECK(start[1] < 0 && sk[0] == 0 && sk[1] == 0 && scene[0] == (int)A[a].scene && scene[1] == (int)A[a].scene,
                  "%s: no intro on this save, nothing cut short", A[a].name);
          else {
            int nd = 0;
            for (int i = 0; i < SV; i++) {
                int left_out = 0;
                for (unsigned k = 0; k < (mm ? 6u : 2u); k++) left_out |= (unsigned)i == (mm ? skip_mm : skip_oot)[k];
                if (!left_out && save[0][i] != save[1][i]) { nd++; printf("    save +%04x: off %02x, on %02x\n", i, save[0][i], save[1][i]); }
            }
            CHECK(end[0] - start[0] > 300 && sk[0] == 0, "%s, off: the intro runs %d frames", A[a].name, end[0] - start[0]);
            CHECK(start[1] >= 0 && end[1] - start[1] < 100 && sk[1] == 1, "%s, on: %d frames", A[a].name, end[1] - start[1]);
            CHECK(end[0] < NF && scene[1] == (int)A[a].scene && nd == 0, "%s, on: the same place and save at frame %d (%d bytes differ)", A[a].name, NF, nd);
          }
      }
    }

    puts("18. D-pad boots and tunics");
    if (mm) puts("  (Ocarina of Time only)");
    else { /* adult Link warped to Kakariko as in 10, owning the Iron and Hover Boots and the
            * Goron and Zora Tunics (save +0x9C, tunics from bit 8, boots from bit 12). A D-pad
            * press must change the equipment word in the save (+0x70: boots << 12 | tunic << 8)
            * and Link's own copy (Player +0x13C tunic, +0x13F boots, 0 = Kokiri) through the
            * game's routine, so that the boots' weight applies: the distance walked in 40 frames
            * of full stick is measured each time. */
      unsigned char *ad; long az;
      { s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
        unsigned char *sv = n->rdram + (V->save & 0x1FFFFFFF);
        sv[4] = sv[5] = sv[6] = sv[7] = 0; n->rdram[(P + 0x11DE8) & 0x1fffffff] = 0;
        wr16(n, P + 0x11E1A, 0x00DB); n->rdram[(P + 0x11E15) & 0x1fffffff] = 20;
        run(c, 900, 0, 0, 0, 0, 0);
        az = (long)s64_state_get(c, NULL, 0); ad = malloc(az); s64_state_get(c, ad, az); s64_close(c); }
      #define EQ_PLAYER(n) rd(n, P + 0x1C44)
      /* An OoT Randomizer seed stamps its version in the header and has its own D-pad: there the
       * switch isn't offered and the pad's D-pad is the game's in play, for the seed's own boots.
       * The runs after this hide the stamp, so that the switch is on top of a game that answers
       * D-pad left and right itself: it must see that and leave them alone. */
      { s64_core *c = from_state(TR, ad, az); n64 *n = s64_debug_n64(c);
        unsigned char *sv = n->rdram + (V->save & 0x1FFFFFFF);
        int maj = n->rom[0x35], mnr = n->rom[0x36], stamp = maj | mnr;
        int offered = s64_set_enhancement(c, S64_ENH_DPAD_EQUIP, 1);
        s64_set_enhancement(c, S64_ENH_FREECAM, 1);
        sv[0x9C] |= 0x77;
        run(c, 5, 0, 0, 0, 0, 0);
        int game = s64_dpad_equip(c);
        run(c, 2, 0x0200, 0, 0, 0, 0); run(c, 20, 0, 0, 0, 0, 0);
        unsigned boots = sv[0x70] >> 4, sw = s64_equip_swaps(c);
        s64_close(c);
        if (stamp) {
            printf("  randomizer seed (version %d.%d in the header)\n", maj, mnr);
            CHECK(!offered, "seed: the switch isn't offered (the seed has its own D-pad)");
            CHECK(game == 1, "seed: the D-pad is the game's in play");
            CHECK(boots == 2 && sw == 0, "seed: D-left puts on the Iron Boots by the seed's own D-pad (boots %u, our changes %u)", boots, sw);
        } else CHECK(offered && game == 1, "offered, and with it on the D-pad is the game's in play"); }
      #define EQ_HIDE(n) (((unsigned char *)n->rom)[0x35] = ((unsigned char *)n->rom)[0x36] = 0)   /* the core's own heap copy of the ROM */
      /* one D-pad press (button, frames held), then 20 frames still and 40 walking */
      struct eqr { unsigned game, swaps, eq, tunic, boots; float walk; uint64_t h; };
      #define EQ_RUN(r, mode, on, own, child, presses, np, name) do { \
          s64_core *c = from_state(mode, ad, az); n64 *n = s64_debug_n64(c); EQ_HIDE(n); \
          unsigned char *sv = n->rdram + (V->save & 0x1FFFFFFF); \
          if (own) sv[0x9C] |= 0x77; \
          if (child) { sv[7] = 1; } \
          s64_set_enhancement(c, S64_ENH_DPAD_EQUIP, on); \
          run(c, 5, 0, 0, 0, 0, 0); \
          for (int q = 0; q < (np); q++) { run(c, 2, (presses)[q], 0, 0, 0, 0); run(c, 12, 0, 0, 0, 0, 0); } \
          run(c, 20, 0, 0, 0, 0, 0); \
          if (name) shot(c, name); \
          unsigned pl = EQ_PLAYER(n); float x0 = rf(n, pl + 0x24), z0 = rf(n, pl + 0x2C); \
          run(c, 40, 0, 0, 80, 0, 0); \
          float x1 = rf(n, pl + 0x24), z1 = rf(n, pl + 0x2C); \
          (r).walk = sqrtf((x1 - x0) * (x1 - x0) + (z1 - z0) * (z1 - z0)); \
          (r).eq = sv[0x70] << 8 | sv[0x71]; (r).tunic = n->rdram[(pl + 0x13C) & 0x1FFFFFFF]; \
          (r).boots = n->rdram[(pl + 0x13F) & 0x1FFFFFFF]; (r).swaps = s64_equip_swaps(c); (r).game = s64_equip_game(c); \
          (r).h = state_hash(c); s64_close(c); } while (0)
      const unsigned DL = 0x0200, DR = 0x0100, DU = 0x0800, DD = 0x0400;
      unsigned pl_[1] = { DL }, pr_[1] = { DR }, pu_[1] = { DU }, pd_[1] = { DD }, pll[2] = { DL, DL }, none[1] = { 0 };
      struct eqr base, iron, hover, goron, zora, back, off, child, childquiet, unowned, interp, offquiet;
      EQ_RUN(base, TR, 1, 1, 0, none, 1, NULL);
      EQ_RUN(iron, TR, 1, 1, 0, pl_, 1, "dpad_iron_boots");
      EQ_RUN(hover, TR, 1, 1, 0, pr_, 1, "dpad_hover_boots");
      EQ_RUN(goron, TR, 1, 1, 0, pu_, 1, "dpad_goron_tunic");
      EQ_RUN(zora, TR, 1, 1, 0, pd_, 1, "dpad_zora_tunic");
      EQ_RUN(back, TR, 1, 1, 0, pll, 2, NULL);
      EQ_RUN(off, TR, 0, 1, 0, pl_, 1, NULL);
      EQ_RUN(offquiet, TR, 0, 1, 0, none, 1, NULL);
      EQ_RUN(child, TR, 1, 1, 1, pl_, 1, NULL);
      EQ_RUN(childquiet, TR, 1, 1, 1, none, 1, NULL);   /* the game may re-dress Link itself for his age */
      EQ_RUN(unowned, TR, 1, 0, 0, pl_, 1, NULL);
      EQ_RUN(interp, 1, 1, 1, 0, pl_, 1, NULL);
      printf("  walked in 40 frames: Kokiri %.1f, iron %.1f, hover %.1f, back to Kokiri %.1f\n", base.walk, iron.walk, hover.walk, back.walk);
      printf("  equipment words: before %04x, iron %04x, hover %04x, Goron %04x, Zora %04x, twice %04x\n", base.eq, iron.eq, hover.eq, goron.eq, zora.eq, back.eq);
      /* a randomizer seed may have its own D-pad boots: the game changes them on the press
       * before the switch would, and the switch must then leave them alone (one change, not two) */
      int own = iron.game > 0;
      if (own) puts("  this build has its own D-pad boots: the switch leaves left and right to it");
      CHECK(iron.swaps + iron.game == 1 && (iron.eq >> 12) == 2 && iron.boots == 1, "left: the Iron Boots on (save %x, Link %u)", iron.eq >> 12, iron.boots);
      CHECK(iron.walk > 0.35f * base.walk && iron.walk < 0.7f * base.walk, "and Link walks slower in them (%.1f against %.1f)", iron.walk, base.walk);
      CHECK(hover.swaps + hover.game == 1 && (hover.eq >> 12) == 3 && hover.boots == 2, "right: the Hover Boots on (save %x, Link %u)", hover.eq >> 12, hover.boots);
      CHECK(goron.swaps == 1 && goron.game == 0 && (goron.eq >> 8 & 0xF) == 2 && goron.tunic == 1, "up: the Goron Tunic on (save %x, Link %u)", goron.eq >> 8 & 0xF, goron.tunic);
      CHECK(zora.swaps == 1 && zora.game == 0 && (zora.eq >> 8 & 0xF) == 3 && zora.tunic == 2, "down: the Zora Tunic on (save %x, Link %u)", zora.eq >> 8 & 0xF, zora.tunic);
      CHECK(back.swaps + back.game == 2 && back.eq == base.eq && back.boots == 0, "left twice: back in the Kokiri Boots (%04x)", back.eq);
      CHECK(back.walk > 0.9f * base.walk, "and walking at the old speed again (%.1f)", back.walk);
      if (own) CHECK(off.swaps == 0 && off.game == 0 && off.eq == iron.eq, "off: the game's own D-pad boots, as with the switch on (%04x)", off.eq);
      else CHECK(off.swaps == 0 && off.eq == base.eq && off.h == offquiet.h, "off: the D-pad changes nothing");
      CHECK(child.swaps == 0 && child.eq == childquiet.eq && child.boots == childquiet.boots, "child Link: no change (swaps %u, %04x against %04x)", child.swaps, child.eq, childquiet.eq);
      CHECK(unowned.swaps == 0 && unowned.eq == base.eq, "boots not owned: no change");
      CHECK(TR == 1 || interp.h == iron.h, "interpreter run equals translated run");
      /* with the ocarina out (a text box to the game) the D-pad must be the host's again, for
       * the notes, and a D-pad press must change nothing; put away, the switch works again */
      { s64_core *c = from_state(TR, ad, az); n64 *n = s64_debug_n64(c); EQ_HIDE(n);
        unsigned char *sv = n->rdram + (V->save & 0x1FFFFFFF);
        sv[0x9C] |= 0x77; sv[0x69] = 7; sv[0x6C] = 7; sv[0x7B] = 7;        /* the ocarina on C-left */
        s64_set_enhancement(c, S64_ENH_DPAD_EQUIP, 1);
        run(c, 5, 0, 0, 0, 0, 0);
        int before = s64_dpad_equip(c);
        run(c, 3, 0x0002, 0, 0, 0, 0); run(c, 60, 0, 0, 0, 0, 0);
        int playing = s64_dpad_equip(c);
        run(c, 2, DL, 0, 0, 0, 0); run(c, 12, 0, 0, 0, 0, 0);
        unsigned sw_playing = s64_equip_swaps(c), boots_playing = sv[0x70] >> 4;
        shot(c, "dpad_equip_ocarina_out");
        run(c, 3, 0x4000, 0, 0, 0, 0); run(c, 60, 0, 0, 0, 0, 0);          /* B puts it away */
        int after = s64_dpad_equip(c);
        run(c, 2, DL, 0, 0, 0, 0); run(c, 20, 0, 0, 0, 0, 0);
        unsigned sw_after = s64_equip_swaps(c) + s64_equip_game(c), boots_after = sv[0x70] >> 4;
        s64_close(c);
        printf("  ocarina: D-pad is the N64's before %d, while playing %d, after %d; swaps %u then %u\n",
               before, playing, after, sw_playing, sw_after);
        CHECK(before == 1 && playing == 0 && sw_playing == 0 && boots_playing == 1,
              "ocarina out: the D-pad is the host's (notes), a press changes nothing");
        CHECK(after == 1 && sw_after == 1 && boots_after == 2, "ocarina put away: the D-pad changes boots again"); }
      free(ad);
      #undef EQ_RUN
      #undef EQ_PLAYER
      #undef EQ_HIDE
    }

    puts("19. D-pad items");
    if (!mm) { s64_core *c = from_state(TR, st, sz);
      CHECK(s64_set_enhancement(c, S64_ENH_DPAD_ITEMS, 1) == 0, "Ocarina of Time: the switch is refused");
      s64_close(c); }
    else { /* human Link in South Clock Town owning the ocarina (slot 0), the Deku (slot 0x29),
            * Zora (0x2E) and Goron (0x2F) Masks, the bow on C-left. A D-pad press must do what
            * that item on a C button does: the form byte (save +0x20: Goron 1, Zora 2, Deku 3,
            * human 4) changes for a mask, the ocarina comes out (message mode 13) for D-down.
            * C-left must hold the bow again afterwards. */
      const unsigned DL = 0x0200, DR = 0x0100, DU = 0x0800, DD = 0x0400;
      struct itr { int form, ocarina, cl_item, cl_slot; unsigned uses; uint64_t h; };
      #define IT_RUN(r, mode, on, goron, first, press, name) do { \
          s64_core *c = from_state(mode, st, sz); n64 *n = s64_debug_n64(c); \
          unsigned char *sv = n->rdram + (V->save & 0x1FFFFFFF); \
          sv[0x70] = 0x00; sv[0x71] = 0x01; sv[0xA1] = 30; sv[0x99] = 0x32; sv[0x9E] = 0x34; \
          sv[0x9F] = (goron) ? 0x33 : 0xFF; sv[0x4D] = 0x01; sv[0x5D] = 0x01; \
          s64_set_enhancement(c, S64_ENH_DPAD_ITEMS, on); \
          run(c, 5, 0, 0, 0, 0, 0); \
          if (first) { run(c, 2, (first), 0, 0, 0, 0); run(c, 400, 0, 0, 0, 0, 0); } \
          (r).ocarina = 0; \
          run(c, 2, (press), 0, 0, 0, 0); \
          for (int f = 0; f < 400; f++) { frame(c, 0, 0, 0, 0, 0); \
              if (n->rdram[(P + V->msg_mode) & 0x1FFFFFFF] == 13) (r).ocarina = 1; \
              if ((name) && f == 120) shot(c, (name)); } \
          (r).form = sv[0x20]; (r).cl_item = sv[0x4D]; (r).cl_slot = sv[0x5D]; \
          (r).uses = s64_item_uses(c); (r).h = state_hash(c); s64_close(c); } while (0)
      struct itr quiet, quiet0, up, down, left, right, deku_up, unowned, off, interp;
      IT_RUN(quiet, TR, 1, 1, 0, 0, NULL);
      IT_RUN(quiet0, TR, 1, 0, 0, 0, NULL);   /* the same without the Goron Mask, for the not-had run */
      IT_RUN(up, TR, 1, 1, 0, DU, "dpad_item_goron");
      IT_RUN(down, TR, 1, 1, 0, DD, "dpad_item_ocarina");
      IT_RUN(left, TR, 1, 1, 0, DL, "dpad_item_deku");
      IT_RUN(right, TR, 1, 1, 0, DR, "dpad_item_zora");
      IT_RUN(deku_up, TR, 1, 1, DL, DU, NULL);
      IT_RUN(unowned, TR, 1, 0, 0, DU, NULL);
      IT_RUN(off, TR, 0, 1, 0, DU, NULL);
      IT_RUN(interp, 1, 1, 1, 0, DU, NULL);
      printf("  forms: none %d, up %d, left %d, right %d, Deku then up %d; ocarina out %d; C-left after: %02x/%02x\n",
             quiet.form, up.form, left.form, right.form, deku_up.form, down.ocarina, up.cl_item, up.cl_slot);
      CHECK(quiet.form == 4 && quiet.uses == 0, "no press: human Link, nothing used");
      CHECK(up.form == 1 && up.uses == 1, "up: the Goron Mask (form %d)", up.form);
      CHECK(left.form == 3 && left.uses == 1, "left: the Deku Mask (form %d)", left.form);
      CHECK(right.form == 2 && right.uses == 1, "right: the Zora Mask (form %d)", right.form);
      CHECK(down.ocarina && down.uses == 1, "down: the ocarina comes out");
      CHECK(deku_up.form == 1 && deku_up.uses == 2, "Deku Link, then up: Goron (form %d)", deku_up.form);
      CHECK(up.cl_item == 1 && up.cl_slot == 1 && left.cl_item == 1 && down.cl_item == 1 && deku_up.cl_item == 1,
            "C-left holds the bow again after each");
      CHECK(unowned.uses == 0 && unowned.form == 4 && unowned.h == quiet0.h, "mask not had: nothing happens");
      CHECK(off.uses == 0 && off.form == 4 && off.h == quiet.h, "off: the D-pad changes nothing");
      CHECK(TR == 1 || interp.h == up.h, "interpreter run equals translated run");
      { /* a save state taken while C-left holds the lent mask: loading it gives back the bow */
        s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
        unsigned char *sv = n->rdram + (V->save & 0x1FFFFFFF);
        sv[0x70] = 0x00; sv[0x71] = 0x01; sv[0xA1] = 30; sv[0x9F] = 0x33; sv[0x4D] = 0x01; sv[0x5D] = 0x01;
        s64_set_enhancement(c, S64_ENH_DPAD_ITEMS, 1);
        run(c, 5, 0, 0, 0, 0, 0);
        int lent = 0;
        for (int f = 0; f < 6 && !lent; f++) { frame(c, DU, 0, 0, 0, 0); lent = sv[0x4D] == 0x33; }
        size_t sn = s64_state_get(c, NULL, 0); uint8_t *sb = malloc(sn);
        s64_state_get(c, sb, sn);
        s64_core *d = open_core(TR); int ok = s64_state_load(d, sb, sn) == 0;
        unsigned char *sd = ((n64 *)s64_debug_n64(d))->rdram + (V->save & 0x1FFFFFFF);
        int now_item = sd[0x4D], now_slot = sd[0x5D];
        s64_set_enhancement(d, S64_ENH_DPAD_ITEMS, 1);
        run(d, 200, 0, 0, 0, 0, 0);
        printf("  state mid-borrow: lent %d, saved C-left %02x/%02x, 200 frames later %02x/%02x form %d\n",
               lent, now_item, now_slot, sd[0x4D], sd[0x5D], sd[0x20]);
        CHECK(lent && ok && now_item == 1 && now_slot == 1 && sd[0x4D] == 1 && sd[0x5D] == 1,
              "a state saved mid-use keeps the bow on C-left");
        free(sb); s64_close(d); s64_close(c); }
      #undef IT_RUN
    }

    puts("20. full-detail Link");
    { /* a warp to where the game first draws Link with his low-detail model: Hyrule Field
       * (entrance 0x00CD), where the camera settles about 167 units in front of him. Off, nothing
       * is touched; on, the low-detail draws become full-detail ones and only the pixels around
       * Link change. Majora's Mask draws human Link with the same model at any distance (forcing
       * either one leaves every pixel as it was): not offered there. */
      if (mm) {
          s64_core *c = from_state(TR, st, sz);
          CHECK(s64_set_enhancement(c, S64_ENH_FULL_DETAIL_LINK, 1) == 0, "Majora's Mask: not offered");
          s64_close(c);
      } else {
      const unsigned ENT = 0x11E1A, TRIG = 0x11E15;
      struct ldr { unsigned forced; uint64_t h; int w, hh; uint32_t *px; } lr[3];
      for (int i = 0; i < 3; i++) {
          s64_core *c = from_state(i == 2 ? 1 : TR, st, sz); n64 *n = s64_debug_n64(c);
          s64_set_enhancement(c, S64_ENH_FULL_DETAIL_LINK, i > 0);
          wr16(n, P + ENT, 0x00CD); n->rdram[(P + TRIG) & 0x1FFFFFFF] = 20;
          run(c, 170, 0, 0, 0, 0, 0);
          if (i < 2) shot(c, i ? "full_detail_link_on" : "full_detail_link_off");
          const uint32_t *px = s64_screen(c, &lr[i].w, &lr[i].hh);
          lr[i].px = malloc((size_t)lr[i].w * lr[i].hh * 4); memcpy(lr[i].px, px, (size_t)lr[i].w * lr[i].hh * 4);
          lr[i].forced = s64_lod_forced(c); lr[i].h = state_hash(c); s64_close(c); }
      int nd = 0, x0 = 9999, y0 = 9999, x1 = -1, y1 = -1;
      if (lr[0].w == lr[1].w && lr[0].hh == lr[1].hh)
          for (int y = 0; y < lr[0].hh; y++) for (int x = 0; x < lr[0].w; x++)
              if (lr[0].px[y * lr[0].w + x] != lr[1].px[y * lr[0].w + x]) {
                  nd++; if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
      printf("  low-detail draws turned full-detail: %u; %d pixels differ, in (%d,%d)-(%d,%d)\n",
             lr[1].forced, nd, x0, y0, x1, y1);
      CHECK(lr[0].forced == 0, "off: nothing changed");
      CHECK(lr[1].forced > 0, "on: the low-detail draws became full-detail (%u)", lr[1].forced);
      CHECK(nd > 0 && x1 - x0 < lr[0].w / 3 && y1 - y0 < lr[0].hh / 2, "on: only the pixels around Link change");
      CHECK(TR == 1 || lr[2].h == lr[1].h, "interpreter run equals translated run");
      for (int i = 0; i < 3; i++) free(lr[i].px);
      }
    }

    puts("21. start where saved");
    { /* save from the pause menu (Start, B for the save prompt, A), reset, skip the intro and
       * load the file. Off, the game starts Link at his house (scene 0x34); on, at the entrance
       * he came into the forest by. Majora's Mask has its own save system: not offered there. */
      if (mm) {
          s64_core *c = from_state(TR, st, sz);
          CHECK(s64_set_enhancement(c, S64_ENH_REMEMBER_SAVE, 1) == 0, "Majora's Mask: not offered");
          s64_close(c);
      } else {
          unsigned ent_saved = 0, start_scene[2] = { 0, 0 }, start_ent[2] = { 0, 0 };
          for (int i = 0; i < 2; i++) {
              s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
              run(c, 6, 0x1000, 0, 0, 0, 0); run(c, 60, 0, 0, 0, 0, 0);
              run(c, 6, 0x4000, 0, 0, 0, 0); run(c, 40, 0, 0, 0, 0, 0);
              run(c, 6, 0x8000, 0, 0, 0, 0); run(c, 120, 0, 0, 0, 0, 0);
              const unsigned char *sr = n->sram + 0x20;
              ent_saved = (unsigned)sr[0] << 24 | sr[1] << 16 | sr[2] << 8 | sr[3];
              s64_reset(c);
              s64_set_enhancement(c, S64_ENH_SKIP_INTRO, 1);
              s64_set_enhancement(c, S64_ENH_REMEMBER_SAVE, i);
              for (int f = 0; f < 1600; f++) frame(c, f >= 500 && f < 800 && f % 60 < 5 ? 0x8000 : 0, 0, 0, 0, 0);
              unsigned p = find_play(n);
              start_scene[i] = p ? rd(n, p + 0xA4) >> 16 : 0xFFFF;
              start_ent[i] = rd(n, V->save);
              shot(c, i ? "start_where_saved_on" : "start_where_saved_off");
              s64_close(c);
          }
          printf("  saved at entrance %04x; off: scene %02x, on: scene %02x entrance %04x\n",
                 ent_saved, start_scene[0], start_scene[1], start_ent[1]);
          CHECK(ent_saved && ent_saved != 0xBB, "the pause menu saved the forest entrance");
          CHECK(start_scene[0] == 0x34, "off: the file starts at Link's house, as in the game");
          CHECK(start_scene[1] == V->scene && start_ent[1] == ent_saved, "on: the file starts where it was saved");
      }
    }

    puts("22. far actors");
    { /* Off, nothing is touched; on, actors past their draw distance are drawn, and the game runs
       * as it did: after every draw pass, every actor's flags, position and rotation and the
       * random generator's seed are the same as with it off. Compared pass by pass, since a
       * console frame can end in the middle of one. Ocarina of Time, two places: Kokiri Forest,
       * Link walking right for 5 seconds (a rock past its draw distance shows near the top of the
       * picture), and Hyrule Field, where far draws used to take random numbers and set actors'
       * focus points. Majora's Mask, one: Termina Field from its west side (entrance 0x5430), Link
       * walking ahead for 6 seconds (small things far off on the left show). The walk stays in
       * the field: a new area seeds the random generator from the CPU clock, and drawing more
       * takes more time, so the seeds would differ from there on with or without this. */
      /* the seed: Master Quest's is 0x20 lower than GameCube US's; N64 1.0's is its own */
      far_seed_at = mm ? 0x80097530u : V->rev != 15 ? 0x80105440u : V->crc1 == 0xF034001Au ? 0x801044B0u : 0x801044D0u;
      unsigned far_end_at = mm ? 0x800B5F24u : V->rev != 15 ? 0x8001B7B0u : 0x8001B5A0u;
      if (mm) { far_lists = 0x1CA0 + 0x10; far_stride = 12; far_next = 0x12C; far_ra = 0x800BA6CCu; }
      unsigned char *fst; long fsz;
      /* the field: warped to with the switch off, so both runs start from one state (the scene
       * seeds its random generator from the CPU clock when it loads). OoT: Hyrule Field, 0x00CD. */
      { s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
        if (mm) { wr16(n, P + 0x1887A, 0x5430); n->rdram[(P + 0x18875) & 0x1FFFFFFF] = 20; }
        else { unsigned char *q = n->rdram + ((P + 0x11E1A) & 0x1FFFFFFF); q[0] = 0x00; q[1] = 0xCD;
               n->rdram[(P + 0x11E15) & 0x1FFFFFFF] = 20; }
        run(c, mm ? 300 : 200, 0, 0, 0, 0, 0);
        fsz = (long)s64_state_get(c, NULL, 0); fst = malloc(fsz); s64_state_get(c, fst, fsz);
        s64_close(c); }
      for (int place = mm; place < 2; place++) {
      printf("  %s\n", mm ? "Termina Field" : place ? "Hyrule Field" : "Kokiri Forest");
      struct far { unsigned drawn, np; uint64_t h, *pass; int w, hh; uint32_t *px; } fr[3];
      for (int i = 0; i < 3; i++) {
          s64_core *c = place ? from_state(i == 2 ? 1 : TR, fst, fsz) : from_state(i == 2 ? 1 : TR, st, sz);
          n64 *n = s64_debug_n64(c);
          static const unsigned PASS_END[4] = { 0x27BDFFC8u, 0xAFB2002Cu, 0x00809025u, 0xAFBF0034u };
          static const unsigned MM_PASS_END[4] = { 0x27BDFF40u, 0xAFBF0014u, 0x00A03025u, 0x84CE000Cu };
          far_pass_n = 0;
          rec_hook_add(n, far_end_at, mm ? MM_PASS_END : PASS_END, 4, far_pass, NULL, "test_pass_end");
          rec_hooks_enable(n, 1);
          s64_set_enhancement(c, S64_ENH_FAR_ACTORS, i > 0);
          if (mm) run(c, 360, 0, 0, 60, 0, 0);
          else if (place) run(c, 300, 0, 40, 60, 0, 0);
          else { run(c, 120, 0, 60, 0, 0, 0); run(c, 30, 0, 0, 0, 0, 0); }
          if (i < 2) shot(c, place ? (i ? "far_actors_field_on" : "far_actors_field_off") : (i ? "far_actors_on" : "far_actors_off"));
          const uint32_t *px = s64_screen(c, &fr[i].w, &fr[i].hh);
          fr[i].px = malloc((size_t)fr[i].w * fr[i].hh * 4); memcpy(fr[i].px, px, (size_t)fr[i].w * fr[i].hh * 4);
          fr[i].np = far_pass_n; fr[i].pass = malloc(sizeof far_pass_h); memcpy(fr[i].pass, far_pass_h, sizeof far_pass_h);
          fr[i].drawn = s64_far_drawn(c); fr[i].h = state_hash(c); s64_close(c); }
      int nd = 0, x0 = 9999, y0 = 9999, x1 = -1, y1 = -1;
      if (fr[0].w == fr[1].w && fr[0].hh == fr[1].hh)
          for (int y = 0; y < fr[0].hh; y++) for (int x = 0; x < fr[0].w; x++)
              if (fr[0].px[y * fr[0].w + x] != fr[1].px[y * fr[0].w + x]) {
                  nd++; if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
      unsigned common = fr[0].np < fr[1].np ? fr[0].np : fr[1].np, same = 0;
      while (same < common && fr[0].pass[same] == fr[1].pass[same]) same++;
      printf("  far actor draws added: %u; %d pixels differ, in (%d,%d)-(%d,%d); draw passes off %u, on %u, alike %u\n",
             fr[1].drawn, nd, x0, y0, x1, y1, fr[0].np, fr[1].np, same);
      CHECK(fr[0].drawn == 0, "off: nothing changed");
      /* pixels only in the forest of a plain game and in Termina Field: in Hyrule Field the far
       * actors are behind the town walls, and a seed's Link is placed by hand facing elsewhere, so
       * the rock is out of frame */
      CHECK(fr[1].drawn > 0 && ((place && !mm) || seed || nd > 0), "on: far actors drawn (%u draws, %d pixels)", fr[1].drawn, nd);
      CHECK(common >= 40 && same == common, "on: after every draw pass, actors and random seed as with it off (%u of %u)", same, common);
      CHECK(TR == 1 || fr[2].h == fr[1].h, "interpreter run equals translated run");
      for (int i = 0; i < 3; i++) { free(fr[i].px); free(fr[i].pass); }
      }
      free(fst);
    }

    puts("23. fast block push");
    { /* Dodongo's Cavern, the first push block (Obj_Oshihiki): Link is set behind it and pushes
       * north for 10 seconds, the stick held toward north whatever the camera does. Off, the
       * block creeps; on, it slides about three times as fast and reaches the wall, with Link
       * right behind it all the way. Master Quest's Dodongo's Cavern has no
       * block there; its push code sits where GameCube US's does, so it is only checked that the
       * switch is offered.
       * Majora's Mask: Goron Link and the block at Snowhead Temple's entrance (0x7A; the icicles
       * before it are taken away), then Link and Woodfall Temple's (0x102). Both end where they do
       * with the switch off, sooner. */
      if (mm) {
          static const struct { unsigned ent; int room, form, id; float link[3], block[2], goal; } mb[2] = {
              { 0x3C00, -1, 1, 0x7A, { 0, 0, 1560 }, { 0, 1440 }, 1320 },
              { 0x3000, 3, 4, 0x102, { -1110, -1485, 110 }, { -1110, 0 }, -60 } };
          for (int b = 0; b < 2; b++) {
              int at[3] = { -1, -1, -1 }, first[3] = { -1, -1, -1 }; unsigned steps[3]; float end[3]; uint64_t h[3];
              for (int i = 0; i < 3; i++) {
                  s64_core *c = from_state(i == 2 ? 1 : TR, st, sz); n64 *n = s64_debug_n64(c);
                  unsigned offered = s64_set_enhancement(c, S64_ENH_FAST_PUSH, i > 0), sv = 0x801EF670u;
                  if (i) CHECK(offered == 1, "offered");
                  s64_set_enhancement(c, S64_ENH_SKIP_AREA_INTROS, 1);
                  n->rdram[(sv + 0x20) & 0x1FFFFFFF] = mb[b].form;
                  if (mb[b].room >= 0) {              /* to a place and room, as after falling */
                      wr(n, sv + 0x3CB0, 1);
                      for (int q = 0; q < 3; q++) { unsigned v; memcpy(&v, &mb[b].link[q], 4); wr(n, sv + 0x3CB4 + 4 * q, v); }
                      wr(n, sv + 0x3CC0, 0x0FFF); wr(n, sv + 0x3CC4, mb[b].ent << 16 | mb[b].room << 8); }
                  wr16(n, P + 0x1887A, mb[b].ent); n->rdram[(P + 0x18875) & 0x1FFFFFFF] = 20;
                  run(c, 500, 0, 0, 0, 0, 0);
                  unsigned pl = rd(n, P + 0x1CCC), blk = 0;
                  for (int k = 0; k < 12; k++)
                      for (unsigned a = rd(n, P + 0x1CB4 + 0xC * k); a; a = rd(n, a + 0x12C)) {
                          float dx = rf(n, a + 0x24) - mb[b].block[0], dz = rf(n, a + 0x2C) - mb[b].block[1];
                          if ((int)(rd(n, a) >> 16) == mb[b].id && fabsf(dx) < 5 && fabsf(dz) < 5) blk = a;
                          else if (b == 0 && (rd(n, a) >> 16) == 0x11F && fabsf(dx) < 100 && fabsf(dz) < 150) { wr(n, a + 0x138, 0); wr(n, a + 0x13C, 0); } }
                  run(c, 10, 0, 0, 0, 0, 0);
                  for (int q = 0; q < 3; q++) { unsigned v; memcpy(&v, &mb[b].link[q], 4); wr(n, pl + 0x24 + 4 * q, v); wr(n, pl + 0x108 + 4 * q, v); }
                  for (int f = 0; f < 330; f++) {
                      double cy = atan2(rf(n, CAM + 0x50) - rf(n, CAM + 0x5C), rf(n, CAM + 0x58) - rf(n, CAM + 0x64)), rel = M_PI - cy;
                      int sx = (int)(-sin(rel) * 75), sy = (int)(cos(rel) * 75);
                      float bz = blk ? rf(n, blk + 0x2C) : 1e9f;
                      if (first[i] < 0 && bz < mb[b].block[1] - 0.5f) first[i] = f;
                      if (at[i] < 0 && bz <= mb[b].goal) at[i] = f;
                      frame(c, f < 50 ? 0 : 0x8000, f < 20 || (f >= 50 && f < 60) ? 0 : sx, f < 20 || (f >= 50 && f < 60) ? 0 : sy, 0, 0); }
                  end[i] = blk ? rf(n, blk + 0x2C) : 1e9f;
                  if (i < 2) shot(c, i ? "fast_push_on" : "fast_push_off");
                  steps[i] = s64_push_steps(c); h[i] = state_hash(c); s64_close(c); }
              printf("  block %X: off frames %d-%d, on %d-%d; ends at z %.1f, %.1f; push steps on %u\n",
                     mb[b].id, first[0], at[0], first[1], at[1], end[0], end[1], steps[1]);
              CHECK(steps[0] == 0 && first[0] > 0 && at[0] > 0, "off: the block moves at its own speed");
              CHECK(steps[1] > 0 && first[1] > 0 && at[1] > 0 && (at[1] - first[1]) * 2 < at[0] - first[0], "on: it gets there in less than half the time");
              CHECK(end[1] == end[0] && end[1] == mb[b].goal, "on: it stops in the same place");
              CHECK(TR == 1 || h[2] == h[1], "interpreter run equals translated run"); }
      } else if (V->crc1 == 0xF034001Au) {
          s64_core *c = from_state(TR, st, sz);
          CHECK(s64_set_enhancement(c, S64_ENH_FAST_PUSH, 1) == 1, "offered (no push block in this room on Master Quest)");
          s64_close(c);
      } else {
      unsigned char *dst; long dsz;
      { s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
        wr16(n, P + 0x11E1A, 0x00C5); n->rdram[(P + 0x11E15) & 0x1FFFFFFF] = 20;
        run(c, 200, 0, 0, 0, 0, 0);
        dsz = (long)s64_state_get(c, NULL, 0); dst = malloc(dsz); s64_state_get(c, dst, dsz);
        s64_close(c); }
      struct push { float z0, z1, gap_lo, gap_hi; int wall_at; unsigned steps; uint64_t h; } pr[3];
      for (int i = 0; i < 3; i++) {
          s64_core *c = from_state(i == 2 ? 1 : TR, dst, dsz); n64 *n = s64_debug_n64(c);
          s64_set_enhancement(c, S64_ENH_FAST_PUSH, i > 0);
          unsigned pl = rd(n, P + 0x1C44), blk = 0;
          static const float at[3] = { 0.0f, 130.0f, -3110.0f };
          for (int q = 0; q < 3; q++) { unsigned b; memcpy(&b, &at[q], 4); wr(n, pl + 0x24 + 4 * q, b); wr(n, pl + 0x100 + 4 * q, b); }
          for (int k = 0; k < 12 && !blk; k++)        /* the push block nearest Link */
              for (unsigned a = rd(n, P + 0x1C24 + 0xC + 8 * k + 4); a; a = rd(n, a + 0x124))
                  if ((rd(n, a) >> 16) == 0x00FF && fabsf(rf(n, a + 0x2C) - at[2]) < 150.0f && fabsf(rf(n, a + 0x24)) < 50.0f) { blk = a; break; }
          struct push *r = &pr[i]; r->z0 = blk ? rf(n, blk + 0x2C) : 0; r->wall_at = -1; r->gap_lo = 1e9f; r->gap_hi = -1e9f;
          for (int f = 0; f < 360; f++) {
              /* the stick toward north (yaw 0x8000) as seen from the camera */
              double cy = atan2(rf(n, CAM + 0x50) - rf(n, CAM + 0x5C), rf(n, CAM + 0x58) - rf(n, CAM + 0x64)), rel = M_PI - cy;
              int sx = (int)(-sin(rel) * 75), sy = (int)(cos(rel) * 75);
              float bz = blk ? rf(n, blk + 0x2C) : 0;
              if (f >= 60 && bz < r->z0 - 1.0f && r->wall_at < 0) {    /* moving: Link's distance behind it */
                  float gap = rf(n, pl + 0x2C) - bz; if (gap < r->gap_lo) r->gap_lo = gap; if (gap > r->gap_hi) r->gap_hi = gap; }
              if (blk && r->wall_at < 0 && bz <= -3373.0f) r->wall_at = f;
              if (f < 20) frame(c, 0, 0, 0, 0, 0);
              else if (f < 50) frame(c, 0, sx, sy, 0, 0);
              else if (f < 60) frame(c, 0x8000, 0, 0, 0, 0);
              else frame(c, 0x8000, sx, sy, 0, 0); }
          r->z1 = blk ? rf(n, blk + 0x2C) : 0;
          if (i < 2) shot(c, i ? "fast_push_on" : "fast_push_off");
          r->steps = s64_push_steps(c); r->h = state_hash(c); s64_close(c); }
      printf("  block z %.1f -> off %.1f, on %.1f (wall at frame %d, off %d); Link behind it off %.1f-%.1f, on %.1f-%.1f; push steps on %u\n",
             pr[0].z0, pr[0].z1, pr[1].z1, pr[1].wall_at, pr[0].wall_at, pr[0].gap_lo, pr[0].gap_hi, pr[1].gap_lo, pr[1].gap_hi, pr[1].steps);
      CHECK(pr[0].steps == 0 && pr[0].z1 < pr[0].z0 - 20.0f, "off: the block moves at its own speed (%.1f)", pr[0].z0 - pr[0].z1);
      /* a randomizer seed may push faster itself and reach the wall with the switch off: then
       * the switch must still get there clearly sooner (pushing starts at frame 60) */
      if (pr[0].wall_at > 0)
          CHECK(pr[1].steps > 0 && pr[1].wall_at > 0 && pr[1].wall_at - 60 < (pr[0].wall_at - 60) * 85 / 100,
                "on: the game's own push already reaches the wall; on gets there sooner (%d against %d frames)",
                pr[1].wall_at - 60, pr[0].wall_at - 60);
      else
          CHECK(pr[1].steps > 0 && pr[1].wall_at > 0 && pr[0].z0 - pr[0].z1 < (pr[1].z0 - pr[1].z1) / 2,
                "on: the block reaches the wall, more than twice as far as off");
      CHECK(pr[1].gap_lo <= pr[1].gap_hi && pr[1].gap_lo > 30.0f && pr[1].gap_hi < 65.0f, "on: Link stays right behind the block");
      CHECK(TR == 1 || pr[2].h == pr[1].h, "interpreter run equals translated run");
      free(dst);
      }
    }

    puts("24. music and effects volume");
    { /* The channels of each sequence player take its volume at +0x30, the game's fade (+0x1C)
       * times its scale (+0x2C). The switch scales that by the percent squared: music (player 0)
       * or effects (player 2). Every run has no-shake on, which has nothing to act on here, so
       * the hooks are in all of them. */
      struct vol { int seen0, seen2; float a0, w0, a2, w2; unsigned writes; uint64_t ah, h; } vr[6];
      static const struct { int mode, music, sfx; } cf[6] = { { 0, 100, 100 }, { 0, 50, 100 }, { 0, 100, 0 },
                                                              { 1, 50, 100 }, { 0, 50, 100 }, { 0, 50, 100 } };
      unsigned char *vst = NULL; long vsz = 0;
      for (int i = 0; i < 6; i++) {
          s64_core *c = from_state(cf[i].mode ? 1 : TR, st, sz); n64 *n = s64_debug_n64(c);
          s64_set_enhancement(c, S64_ENH_NO_SHAKE, 1);
          if (i == 5) {   /* a state saved at 50%, loaded where music was put back to 100% */
              s64_set_enhancement(c, S64_ENH_MUSIC_VOL, 50); s64_set_enhancement(c, S64_ENH_MUSIC_VOL, 100);
              s64_state_load(c, vst, vsz); }
          else {
              int okm = s64_set_enhancement(c, S64_ENH_MUSIC_VOL, cf[i].music), oks = s64_set_enhancement(c, S64_ENH_SFX_VOL, cf[i].sfx);
              if (i == 0) CHECK(okm == 1 && oks == 1, "offered on this build");
          }
          audio_hash = 1469598103934665603ull;
          run(c, 300, 0, 0, 0, 0, 0);
          if (i == 4) {   /* back to 100% after 300 frames at 50% */
              vsz = (long)s64_state_get(c, NULL, 0); vst = malloc(vsz); s64_state_get(c, vst, vsz);
              s64_set_enhancement(c, S64_ENH_MUSIC_VOL, 100); run(c, 30, 0, 0, 0, 0, 0); }
          if (i == 5) run(c, 30, 0, 0, 0, 0, 0);
          struct vol *r = &vr[i];
          unsigned p0 = s64_seq_player(c, 0), p2 = s64_seq_player(c, 2);
          r->seen0 = p0 != 0; r->seen2 = p2 != 0;
          r->a0 = p0 ? rf(n, p0 + 0x30) : -1; r->w0 = p0 ? rf(n, p0 + 0x1C) * rf(n, p0 + 0x2C) : -1;
          r->a2 = p2 ? rf(n, p2 + 0x30) : -1; r->w2 = p2 ? rf(n, p2 + 0x1C) * rf(n, p2 + 0x2C) : -1;
          r->writes = s64_vol_writes(c); r->ah = audio_hash; r->h = state_hash(c);
          s64_close(c); }
      free(vst);
      printf("  music player: applied %.3f of %.3f off, %.3f of %.3f at 50%%; effects player: %.3f of %.3f off, %.3f of %.3f at 0%%; writes %u/%u/%u\n",
             vr[0].a0, vr[0].w0, vr[1].a0, vr[1].w0, vr[0].a2, vr[0].w2, vr[2].a2, vr[2].w2, vr[0].writes, vr[1].writes, vr[2].writes);
      CHECK(vr[0].seen0 && vr[0].seen2 && vr[0].w0 > 0 && vr[0].w2 > 0, "the music and effects players are running");
      CHECK(vr[0].writes == 0 && vr[0].a0 == vr[0].w0 && vr[0].a2 == vr[0].w2, "100%%: the game's own volumes, nothing written");
      CHECK(vr[1].writes > 0 && fabsf(vr[1].a0 - vr[1].w0 * 0.25f) < 1e-5f && vr[1].a2 == vr[1].w2,
            "music 50%%: the music player at a quarter (%.3f of %.3f), effects untouched", vr[1].a0, vr[1].w0);
      CHECK(vr[1].ah != vr[0].ah, "music 50%%: the audio differs");
      CHECK(vr[2].writes > 0 && vr[2].a2 == 0.0f && vr[2].a0 == vr[2].w0, "effects 0%%: the effects player silent, music untouched");
      CHECK(vr[2].ah != vr[0].ah && vr[2].ah != vr[1].ah, "effects 0%%: the audio differs from both");
      CHECK(TR == 1 || (vr[3].h == vr[1].h && vr[3].ah == vr[1].ah), "music 50%%: interpreter run equals translated run");
      CHECK(vr[4].a0 == vr[4].w0, "back to 100%%: the game's own music volume again (%.3f of %.3f)", vr[4].a0, vr[4].w0);
      CHECK(vr[5].a0 == vr[5].w0, "a state saved at 50%% loads at 100%% (%.3f of %.3f)", vr[5].a0, vr[5].w0);
    }

    puts("25. autosave");
    { /* Switch on in Kokiri Forest, then a warp to Kakariko (entrance 0x00DB, scene 0x52). As soon
       * as Kakariko runs, a bit is added to each of its live chest, switch, clear and collectible
       * flags, so the save shows where it took them from. The autosave's slot is then set beside
       * a pause menu save made right after it. */
      if (mm) {
          /* Clock Town to Termina Field (entrance 0x5400, scene 0x2D), its live flags marked as it
           * starts. The autosave goes where an owl statue's save does: 0x3CA0 bytes of the flash
           * at 0x8000 and again at 0xC000 for file 1. */
          enum { OWL = 0x8000, OWL2 = 0xC000, LEN = 0x3CA0 };
          static const unsigned MARK_AT[5] = { 0x1E68, 0x1E58, 0x1E5C, 0x1E6C, 0x1E74 },
                                MARK[5] = { 0x80000000u, 0x40000000u, 0x00100000u, 0x20000000u, 0x00080000u };
          static unsigned char before[0x20000], got[3][LEN], ram0[LEN], ram1[LEN];
          unsigned saves[3] = { 0, 0, 0 }, at[3] = { 0, 0, 0 }, early = 0;
          uint64_t ah[3] = { 0, 0, 0 };
          int copies = 1, others = 1, ram_ok = 0, marks = 1;
          unsigned char *kept = NULL; size_t kz = 0;      /* a state just after the autosave */
          for (int i = 0; i < 3; i++) {   /* 0 translated, 1 interpreter, 2 off */
              s64_core *c = from_state(i == 1 ? 1 : TR, st, sz); n64 *n = s64_debug_n64(c);
              memcpy(before, n->flash, sizeof before);
              int ok = s64_set_enhancement(c, S64_ENH_AUTOSAVE, i != 2), poked = 0;
              if (i == 0) CHECK(ok == 1, "offered on this build");
              run(c, 30, 0, 0, 0, 0, 0);
              if (i == 0) early = s64_autosaves(c);
              wr16(n, P + 0x1887A, 0x5400); n->rdram[(P + 0x18875) & 0x1FFFFFFF] = 20;
              for (unsigned f = 0; f < 1500 && !s64_autosaves(c) && !(i == 2 && f > at[0] + 120); f++) {
                  if (i == 0) memcpy(ram0, n->rdram + (V->save & 0x1FFFFFFF), LEN);
                  frame(c, 0, 0, 0, 0, 0);
                  unsigned pf = rd(n, P + 0x9C);
                  if (!poked && rd(n, P + 0xA4) >> 16 == 0x2D && pf >= 2 && pf < 8) {
                      for (int k = 0; k < 5; k++) wr(n, P + MARK_AT[k], rd(n, P + MARK_AT[k]) | MARK[k]);
                      poked = 1; }
                  at[i] = f + 1; }
              saves[i] = s64_autosaves(c);
              memcpy(got[i], n->flash + OWL, LEN);
              if (i < 2) copies &= memcmp(n->flash + OWL, n->flash + OWL2, LEN) == 0;
              for (unsigned k = 0; k < sizeof before; k++)
                  if ((i == 2 || !((k >= OWL && k < OWL + LEN) || (k >= OWL2 && k < OWL2 + LEN))) && n->flash[k] != before[k]) others = 0;
              ah[i] = state_hash(c);
              if (i == 0) {
                  shot(c, "autosave_field");
                  memcpy(ram1, n->rdram + (V->save & 0x1FFFFFFF), LEN);
                  ram_ok = !ram1[0x23] && rd(n, V->save) == 0x5400 && memcmp(ram0 + 0xF8, ram1 + 0xF8, LEN - 0xF8) == 0;
                  kz = s64_state_get(c, NULL, 0); kept = malloc(kz); s64_state_get(c, kept, kz);
              }
              s64_close(c); }
          const unsigned char *g = got[0], *fl = g + 0xF8 + 0x2D * 0x1C;
          unsigned sum = 0;
          for (unsigned k = 0; k < LEN; k++) if (k != 0x100A && k != 0x100B) sum += g[k];
          for (int k = 0; k < 5; k++) marks &= ((unsigned)fl[4 * k] << 24 | fl[4 * k + 1] << 16 | fl[4 * k + 2] << 8 | fl[4 * k + 3]) & MARK[k] ? 1 : 0;
          printf("  on: saved at frame %u after the warp, %u save(s); entrance %02x%02x, owl save %d\n", at[0], saves[0], g[2], g[3], g[0x23]);
          CHECK(early == 0, "turned on in an area: no save in that area");
          CHECK(saves[0] == 1 && g[2] == 0x54 && g[3] == 0 && g[0x23] == 1 && memcmp(g + 0x24, "ZELDA3", 6) == 0, "on: one save, at the new area");
          CHECK((sum & 0xFFFF) == ((unsigned)g[0x100A] << 8 | g[0x100B]), "on: its checksum is good");
          CHECK(copies, "on: the second copy holds the same");
          CHECK(marks, "on: the area's live flags are in it");
          CHECK(ram_ok, "on: the save in RAM is left alone");
          CHECK(others, "the file's own save and the other file are untouched, and off touches nothing");
          CHECK(saves[2] == 0, "off: nothing saved");
          CHECK(TR == 1 || (saves[1] == 1 && memcmp(got[0], got[1], LEN) == 0 && ah[0] == ah[1]), "interpreter run equals translated run");
          /* loaded from the file select: with the switch on (twice), with it off (twice), and
           * once the game has saved the file itself since (here, one byte of it changed) */
          for (int i = 0; i < 3 && kept; i++) {
              unsigned sc[2] = { 0, 0 }, en[2] = { 0, 0 };
              s64_core *c = open_core(TR); n64 *n = s64_debug_n64(c);
              s64_set_pads(c, 1);
              CHECK(s64_state_load(c, kept, kz) == 0, "state loads");
              s64_set_enhancement(c, S64_ENH_AUTOSAVE, i != 1);
              run(c, 10, 0, 0, 0, 0, 0);
              if (i == 2) { n->flash[0x1008] ^= 1; n->flash[0x100B] += n->flash[0x1008] & 1 ? 1 : -1; run(c, 2, 0, 0, 0, 0, 0); }
              for (int k = 0; k < 2; k++) {
                  s64_reset(c);
                  run(c, 1200, 0, 0, 0, 0, 0);
                  press(c, 0x1000); run(c, 100, 0, 0, 0, 0, 0); press(c, 0x1000); run(c, 100, 0, 0, 0, 0, 0);
                  press(c, 0x8000); run(c, 60, 0, 0, 0, 0, 0); press(c, 0x8000); run(c, 60, 0, 0, 0, 0, 0);
                  press(c, 0x8000); run(c, 400, 0, 0, 0, 0, 0);
                  unsigned p = find_play(n);
                  sc[k] = p ? rd(n, p + 0xA4) >> 16 : 0xFFFF; en[k] = rd(n, V->save);
                  if (i == 0 && k == 0) shot(c, "autosave_loaded");
                  if (i == 2) break;
              }
              printf("  %s: scene %02x entrance %04x, then scene %02x entrance %04x\n", i == 0 ? "on" : i == 1 ? "off" : "saved since", sc[0], en[0], sc[1], en[1]);
              if (i == 0) CHECK(sc[0] == 0x2D && en[0] == 0x5400 && sc[1] == 0x2D && en[1] == 0x5400, "on: the file loads back in the field, each time");
              if (i == 1) CHECK(sc[0] == 0x2D && en[0] == 0x5400 && sc[1] != 0x2D, "turned off: the autosave loads once more, then the file's own save");
              if (i == 2) CHECK(sc[0] != 0x2D, "the game has saved the file since: that save loads");
              s64_close(c); }
          free(kept);
      } else {
      #define SLOT_AT(i) (0x20u + (i) * 0x1450u)
      static const unsigned MARK_AT[4] = { 0x1D38, 0x1D28, 0x1D3C, 0x1D44 },
                            MARK[4] = { 0x80000000u, 0x40000000u, 0x00100000u, 0x20000000u };
      static unsigned char before[0x8000], aslot[3][0x1354], bslot[0x1354];
      unsigned saves[3] = { 0, 0, 0 }, at[3] = { 0, 0, 0 }, early = 0, poked[3] = { 0, 0, 0 }, ram_marked = 0;
      uint64_t ah[3] = { 0, 0, 0 };
      int others_kept = 1, backup_same = 1;
      for (int i = 0; i < 3; i++) {   /* 0 translated, 1 interpreter, 2 off */
          s64_core *c = from_state(i == 1 ? 1 : TR, st, sz); n64 *n = s64_debug_n64(c);
          memcpy(before, n->sram, sizeof before);
          int ok = s64_set_enhancement(c, S64_ENH_AUTOSAVE, i != 2);
          if (i == 0) CHECK(ok == 1, "offered on this build");
          run(c, 30, 0, 0, 0, 0, 0);
          if (i == 0) early = s64_autosaves(c);
          unsigned char *q = n->rdram + ((P + 0x11E1A) & 0x1FFFFFFF); q[0] = 0x00; q[1] = 0xDB;
          n->rdram[(P + 0x11E15) & 0x1FFFFFFF] = 20;
          for (unsigned f = 0; f < 3000 && !s64_autosaves(c) && !(i == 2 && f > at[0] + 300); f++) {
              frame(c, 0, 0, 0, 0, 0);
              unsigned pf = rd(n, P + 0x9C);
              if (!poked[i] && rd(n, P + 0xA4) >> 16 == 0x52 && pf >= 2 && pf < 8) {
                  for (int k = 0; k < 4; k++) wr(n, P + MARK_AT[k], rd(n, P + MARK_AT[k]) | MARK[k]);
                  poked[i] = pf; }
              at[i] = f + 1; }
          saves[i] = s64_autosaves(c);
          memcpy(aslot[i], n->sram + SLOT_AT(0), 0x1354);
          backup_same &= i == 2 || memcmp(n->sram + SLOT_AT(0), n->sram + SLOT_AT(3), 0x1354) == 0;
          for (unsigned k = 0; k < 0x8000; k++)
              if ((k < SLOT_AT(0) || (k >= SLOT_AT(1) && k < SLOT_AT(3)) || k >= SLOT_AT(4)) && n->sram[k] != before[k]) others_kept = 0;
          if (i == 2) others_kept &= memcmp(n->sram, before, sizeof before) == 0;
          ah[i] = state_hash(c);
          if (i == 0) {
              ram_marked = rd(n, V->save + 0xD4 + 0x52 * 0x1C) & MARK[0];
              shot(c, "autosave_kakariko");
              run(c, 6, 0x1000, 0, 0, 0, 0); run(c, 60, 0, 0, 0, 0, 0);
              run(c, 6, 0x4000, 0, 0, 0, 0); run(c, 40, 0, 0, 0, 0, 0);
              run(c, 6, 0x8000, 0, 0, 0, 0); run(c, 120, 0, 0, 0, 0, 0);
              memcpy(bslot, n->sram + SLOT_AT(0), 0x1354);
          }
          s64_close(c); }
      const unsigned char *a = aslot[0];
      unsigned sum = 0;
      for (unsigned k = 0; k < 0x1352; k += 2) sum += (unsigned)a[k] << 8 | a[k + 1];
      unsigned ent = (unsigned)a[0] << 24 | a[1] << 16 | a[2] << 8 | a[3], scn = (unsigned)a[0x66] << 8 | a[0x67];
      const unsigned char *fl = a + 0xD4 + 0x52 * 0x1C;
      int marks = 1;
      for (int k = 0; k < 4; k++) marks &= ((unsigned)fl[4 * k] << 24 | fl[4 * k + 1] << 16 | fl[4 * k + 2] << 8 | fl[4 * k + 3]) & MARK[k] ? 1 : 0;
      int ndiff = 0; char dl[256] = ""; size_t dn = 0;
      for (unsigned k = 0; k < 0x1354; k++)
          if (a[k] != bslot[k]) { ndiff++; if (dn < sizeof dl - 8) dn += snprintf(dl + dn, sizeof dl - dn, " %x", k); }
      int diff_ok = 1;
      for (unsigned k = 0; k < 0x1354; k++)
          if (a[k] != bslot[k] && !(k == 0x0C || k == 0x0D || k == 0x38 || k == 0x39 || k == 0x1352 || k == 0x1353)) diff_ok = 0;
      printf("  on: saved at frame %u after the warp (flags marked at area frame %u), %u save(s); entrance %04x, scene %02x; "
             "%d bytes differ from the pause save:%s\n", at[0], poked[0], saves[0], ent, scn, ndiff, dl);
      CHECK(early == 0, "turned on in an area: no save in that area");
      CHECK(saves[0] == 1 && ent == 0xDB && scn == 0x52, "on: one save, at the new area (entrance %04x, scene %02x)", ent, scn);
      CHECK((sum & 0xFFFF) == ((unsigned)a[0x1352] << 8 | a[0x1353]), "on: the slot's checksum is good");
      CHECK(backup_same, "on: the backup slot holds the same");
      CHECK(marks, "on: the area's live flags are in the slot's scene flags");
      CHECK(!ram_marked, "on: the save in RAM is left alone");
      CHECK(others_kept, "the other files and the header are untouched");
      CHECK(diff_ok, "on: the same bytes as a pause menu save, but for the time of day and Navi's timer");
      CHECK(saves[2] == 0, "off: nothing saved");
      CHECK(TR == 1 || (saves[1] == 1 && memcmp(aslot[0], aslot[1], 0x1354) == 0 && ah[0] == ah[1]), "interpreter run equals translated run");
      /* the file loads back where it was autosaved (start where saved on) */
      { s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
        s64_set_enhancement(c, S64_ENH_AUTOSAVE, 1);
        run(c, 30, 0, 0, 0, 0, 0);
        unsigned char *q = n->rdram + ((P + 0x11E1A) & 0x1FFFFFFF); q[0] = 0x00; q[1] = 0xDB;
        n->rdram[(P + 0x11E15) & 0x1FFFFFFF] = 20;
        for (int f = 0; f < 3000 && !s64_autosaves(c); f++) frame(c, 0, 0, 0, 0, 0);
        s64_reset(c);
        s64_set_enhancement(c, S64_ENH_SKIP_INTRO, 1);
        s64_set_enhancement(c, S64_ENH_REMEMBER_SAVE, 1);
        for (int f = 0; f < 1600; f++) frame(c, f >= 500 && f < 800 && f % 60 < 5 ? 0x8000 : 0, 0, 0, 0, 0);
        unsigned p = find_play(n), sc = p ? rd(n, p + 0xA4) >> 16 : 0xFFFF;
        unsigned n_after = s64_autosaves(c);
        shot(c, "autosave_loaded");
        printf("  loaded back: scene %02x, entrance %04x; saves after loading %u\n", sc, rd(n, V->save), n_after);
        CHECK(sc == 0x52 && rd(n, V->save) == 0xDB, "the file loads back in Kakariko");
        CHECK(n_after == 1, "no save on the title or for the area the file loads into");
        s64_close(c); }
      }
    }

    puts("26. cheats");
    { /* The file is given a magic meter, a bomb bag with 5 bombs, a hurt Link and 3 rupees; with
       * each cheat on, that is filled back up, and with them off it stays. A Link at 0 health is
       * left to die. */
      const unsigned S = V->save, H = S + V->hp - 2;               /* heart capacity */
      const unsigned MST = S + (mm ? 0x3F28 : 0x13F0), MCAP = S + (mm ? 0x3F2E : 0x13F4);
      const unsigned ITEMS = S + (mm ? 0x70 : 0x74), AMMO = S + (mm ? 0xA0 : 0x8C), UPG = S + (mm ? 0xB8 : 0xA0);
      const unsigned BOMB = mm ? 6 : 2;
      static const int IDS[4] = { S64_ENH_INF_HEALTH, S64_ENH_INF_MAGIC, S64_ENH_INF_AMMO, S64_ENH_INF_RUPEES };
      struct { int hp, cap, mag, mcap, mst, bombs, rup, wallet; unsigned refills; uint64_t h; } cr[3];
      for (int i = 0; i < 3; i++) {   /* 0 on, 1 off, 2 on in the interpreter */
          s64_core *c = from_state(i == 2 ? 1 : TR, st, sz); n64 *n = s64_debug_n64(c);
          for (int k = 0; k < 4; k++) {
              int ok = s64_set_enhancement(c, IDS[k], i != 1);
              if (i == 0) CHECK(ok == 1, "cheat %d offered on this build", k);
          }
          run(c, 10, 0, 0, 0, 0, 0);
          int cap = rs16(n, H);
          wr16(n, H + 2, (unsigned)(cap - 12));
          n->rdram[(H + 4) & 0x1FFFFFFF] = 1;                         /* magic level */
          n->rdram[(H + 5) & 0x1FFFFFFF] = 0;                         /* magic */
          n->rdram[(H + 0xC) & 0x1FFFFFFF] = 1;                       /* has magic */
          wr16(n, MCAP, 0x30); wr16(n, MST, 0);
          n->rdram[(ITEMS + BOMB) & 0x1FFFFFFF] = (unsigned char)BOMB;   /* bombs (the item id) */
          n->rdram[(AMMO + BOMB) & 0x1FFFFFFF] = 5;
          wr(n, UPG, (rd(n, UPG) & ~(7u << 3)) | 1u << 3);           /* the small bomb bag */
          wr16(n, H + 6, 3);
          run(c, 120, 0, 0, 0, 0, 0);
          cr[i].hp = rs16(n, H + 2); cr[i].cap = rs16(n, H);
          cr[i].mag = n->rdram[(H + 5) & 0x1FFFFFFF]; cr[i].mcap = rs16(n, MCAP); cr[i].mst = rs16(n, MST);
          cr[i].bombs = n->rdram[(AMMO + BOMB) & 0x1FFFFFFF];
          cr[i].rup = rs16(n, H + 6);
          { static const int W[4] = { 99, 200, 500, 500 }; cr[i].wallet = W[(rd(n, UPG) >> 12) & 3]; }
          cr[i].refills = s64_cheat_refills(c);
          cr[i].h = state_hash(c);
          if (i == 0) shot(c, "cheats_on");
          s64_close(c); }
      printf("  on: health %d/%d, magic %d/%d (state %d), bombs %d, rupees %d/%d, %u refills; off: health %d, magic %d, bombs %d, rupees %d\n",
             cr[0].hp, cr[0].cap, cr[0].mag, cr[0].mcap, cr[0].mst, cr[0].bombs, cr[0].rup, cr[0].wallet, cr[0].refills,
             cr[1].hp, cr[1].mag, cr[1].bombs, cr[1].rup);
      CHECK(cr[0].hp == cr[0].cap, "on: health back to full (%d of %d)", cr[0].hp, cr[0].cap);
      CHECK(cr[0].mag == 0x30 && cr[0].mst == 0, "on: magic back to full (%d)", cr[0].mag);
      CHECK(cr[0].bombs == 20, "on: bombs at what the small bag holds (%d)", cr[0].bombs);
      CHECK(cr[0].rup == cr[0].wallet, "on: the wallet full (%d of %d)", cr[0].rup, cr[0].wallet);
      CHECK(cr[0].refills >= 4, "on: each one filled once at least (%u)", cr[0].refills);
      CHECK(cr[1].hp == cr[1].cap - 12 && cr[1].mag == 0 && cr[1].bombs == 5 && cr[1].rup == 3 && cr[1].refills == 0, "off: nothing filled");
      CHECK(TR == 1 || cr[2].h == cr[0].h, "interpreter run equals translated run");
      /* a hit that takes the last heart still kills */
      { s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
        s64_set_enhancement(c, S64_ENH_INF_HEALTH, 1);
        run(c, 10, 0, 0, 0, 0, 0);
        unsigned r0 = s64_cheat_refills(c);
        wr16(n, H + 2, 0);
        run(c, 30, 0, 0, 0, 0, 0);
        int hp = rs16(n, H + 2);
        printf("  health set to 0: %d after 30 frames, %u refills\n", hp, s64_cheat_refills(c) - r0);
        CHECK(hp <= 0 && s64_cheat_refills(c) == r0, "at 0 health Link isn't brought back");
        s64_close(c); }
      /* on, then off again: the same frames as without it */
      { uint64_t h_off, h_onoff;
        s64_core *c = from_state(TR, st, sz); run(c, 60, 0, 0, 0, 0, 0); h_off = state_hash(c); s64_close(c);
        c = from_state(TR, st, sz);
        for (int k = 0; k < 4; k++) s64_set_enhancement(c, IDS[k], 1);
        for (int k = 0; k < 4; k++) s64_set_enhancement(c, IDS[k], 0);
        run(c, 60, 0, 0, 0, 0, 0); h_onoff = state_hash(c); s64_close(c);
        CHECK(h_onoff == h_off, "on, then off: the same frames as without it"); }
      /* tokens and small keys: set low, then raised with the cheats on and left alone with them off */
      { const unsigned TOK = S + (mm ? 0xEC0 : 0xD0), KEYS = S + (mm ? 0xCA : 0xBC), KD = mm ? 2 : 3;
        int tok[2][2], key[2], chest[2];
        for (int i = 0; i < 2; i++) {
            s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
            CHECK(s64_set_enhancement(c, S64_ENH_ALL_TOKENS, i == 0) == 1, "tokens cheat offered");
            CHECK(s64_set_enhancement(c, S64_ENH_INF_KEYS, i == 0) == 1, "keys cheat offered");
            run(c, 10, 0, 0, 0, 0, 0);
            wr16(n, TOK, 3); wr16(n, TOK + 2, 5);
            n->rdram[(KEYS + KD) & 0x1FFFFFFF] = 0;
            if (!mm) n->rdram[(KEYS + 16) & 0x1FFFFFFF] = 0xFF;   /* the Treasure Chest Shop's */
            run(c, 30, 0, 0, 0, 0, 0);
            tok[i][0] = rs16(n, TOK); tok[i][1] = rs16(n, TOK + 2);
            key[i] = (signed char)n->rdram[(KEYS + KD) & 0x1FFFFFFF];
            chest[i] = (signed char)n->rdram[(KEYS + 16) & 0x1FFFFFFF];
            s64_close(c); }
        printf("  tokens on: %d %d, off: %d %d; keys on: %d, off: %d\n", tok[0][0], tok[0][1], tok[1][0], tok[1][1], key[0], key[1]);
        CHECK(mm ? tok[0][0] == 30 && tok[0][1] == 30 : tok[0][0] == 100 && tok[0][1] == 5, "on: the token count is full");
        CHECK(tok[1][0] == 3 && tok[1][1] == 5, "off: the token count is left alone");
        CHECK(key[0] == 1 && key[1] == 0, "on: a small key; off: none");
        CHECK(mm || chest[0] == -1, "the Treasure Chest Shop's keys are left alone"); }
    }

    puts("27. start skips cutscenes");
    if (mm) {
      /* a new file's opening: three cutscenes in a row, with text. Watched with A tapped, then
       * skipped with Start 100 frames into the first one, both without drawing; then Start a second
       * time, 200 frames later. The run through must end by itself, once Link is in play and not
       * before, at the same place and with the same save. */
      long fz; unsigned char *fs = make_mm_file(&fz, cache);
      const unsigned CS = 0x1F2C;
      static unsigned char save[2][0x3CA0];
      int start[3] = { -1, -1, -1 }, end[3] = { -1, -1, -1 }, scene[3] = { -1, -1, -1 }, ran[3] = { -1, -1, -1 }, stopped[3] = { -1, -1, -1 };
      for (int k = 0; k < 3; k++) {     /* 0 watched, 1 skipped, 2 skipped and stopped */
          s64_core *c = from_state(TR, fs, fz); n64 *n = s64_debug_n64(c);
          CHECK(s64_set_enhancement(c, S64_ENH_SKIP_CUTSCENES, k > 0) == 1, "offered on this build (%s)", k ? "on" : "off");
          unsigned p = 0; int rush = 0;
          s64_set_draw_skip(c, 1);
          for (int f = 0; f < 20000; f++) {
              unsigned btn = f < 3 || (!k && f % 16 < 3) ? 0x8000u : 0;
              if (k && start[k] >= 0 && f >= start[k] + 100 && f < start[k] + 103) btn = 0x1000u;
              if (k == 2 && start[k] >= 0 && f >= start[k] + 300 && f < start[k] + 303) btn = 0x1000u;
              frame(c, btn, 0, 0, 0, 0);
              int r = s64_rushing(c);
              if (r && !rush && ran[k] < 0) ran[k] = f;
              if (!r && rush) stopped[k] = f;
              rush = r;
              if (!p || rd(n, p + V->cam_ptrs) != p + V->main_cam) { p = f % 10 ? 0 : find_play(n); if (!p) continue; }
              int cs = n->rdram[(p + CS) & 0x1FFFFFFF];
              scene[k] = rs16(n, p + 0xA4);
              if (start[k] < 0) { if (cs == 2) start[k] = f; else if (f > 1500) break; continue; }
              if (k == 2 && f == start[k] + 600) break;
              if (cs) { end[k] = -1; continue; }
              if (end[k] < 0) end[k] = f;
              if (f - end[k] >= 400) break;         /* longer than the gaps between the three */
          }
          if (k < 2) memcpy(save[k], n->rdram + (V->save & 0x1FFFFFFF), sizeof save[k]);
          s64_set_draw_skip(c, 0);
          if (k == 1) { run(c, 20, 0, 0, 0, 0, 0); shot(c, "skip_cutscene_opening"); }
          s64_close(c);
          printf("  opening, %s: scene %x, cutscenes frames %d-%d; run through from %d to %d\n", k ? k == 1 ? "skipped" : "skipped, stopped" : "watched",
                 scene[k], start[k], end[k], ran[k], stopped[k]);
      }
      free(fs);
      if (start[0] < 0)             /* a seed without it */
        CHECK(start[1] < 0 && ran[1] < 0, "no opening in this one, nothing run through");
      else {
        int nd = 0;
        for (int i = 0; i < (int)sizeof save[0]; i++)
            if (save[0][i] != save[1][i]) { nd++; printf("    save +%04x: off %02x, on %02x\n", i, save[0][i], save[1][i]); }
        CHECK(ran[0] < 0 && end[0] > start[0] + 3000, "off: Start does nothing, the opening runs %d frames", end[0] - start[0]);
        CHECK(ran[1] == start[1] + 100 && end[1] > 0 && stopped[1] > end[1] && stopped[1] < end[1] + 40,
              "on: run through from the press to just after the end");
        CHECK(scene[0] == scene[1] && nd == 0, "on: the same place and save after it (%d bytes differ)", nd);
        CHECK(ran[2] == start[2] + 100 && stopped[2] == start[2] + 300, "Start again stops it");
      }
    } else { /* a warp into the Deku Tree, whose first visit plays a cutscene: with the option off
       * and on, A tapped every 16 frames, and Start pressed once 20 frames into the cutscene. A run
       * ends 60 frames after the cutscene state byte (PlayState+0x1D6C) goes back to 0. The saves
       * are compared there; left out: the clock (0x0C-0x0D) and Navi's timer (0x38-0x39), which
       * count while Link can move, so they are ahead where the cutscene was cut short. Then the
       * Sun's Song lesson in the royal tomb (its layer 0), which waits for the song to be played:
       * Start must not jump past that. It is run through as far as the song. */
      const unsigned ENT = 0x11E1A, TRIG = 0x11E15, CS = 0x1D6C, NEXT_CS = V->save + 0x1412;
      static unsigned char save[2][0x1354];
      int start[2] = { -1, -1 }, end[2] = { -1, -1 }, scene[2] = { -1, -1 }; unsigned sk[2];
      for (int on = 0; on < 2; on++) {
          s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
          unsigned char *sv = n->rdram + (V->save & 0x1FFFFFFF);
          CHECK(s64_set_enhancement(c, S64_ENH_SKIP_CUTSCENES, on) == 1, "offered on this build (%s)", on ? "on" : "off");
          unsigned p = P; int pressed = 0;
          wr16(n, p + ENT, 0x0000); n->rdram[(p + TRIG) & 0x1FFFFFFF] = 20;
          for (int f = 0; f < 1500; f++) {
              unsigned btn = (f % 16) < 2 ? 0x8000u : 0;
              if (on && start[on] >= 0 && !pressed && rs16(n, p + CS + 8) >= 20) btn |= 0x1000u, pressed = 1;
              frame(c, btn, 0, 0, 0, 0);
              if (!(rd(n, p + V->cam_ptrs) == p + V->main_cam)) { p = find_play(n); if (!p) continue; }
              int cs = n->rdram[(p + CS) & 0x1FFFFFFF];
              scene[on] = rs16(n, p + 0xA4);
              if (start[on] < 0) { if (f > 10 && cs) start[on] = f; else if (f > 400) break; continue; }
              if (cs) { end[on] = -1; continue; }
              if (end[on] < 0) end[on] = f;
              if (f - end[on] == 30 && on) shot(c, "skip_cutscene_deku_tree");
              if (f - end[on] >= 60) break;
          }
          memcpy(save[on], sv, sizeof save[on]);
          sk[on] = s64_cs_skips(c); s64_close(c);
          printf("  deku tree, %s: scene %x, cutscene frames %d-%d; %u skipped\n", on ? "on" : "off", scene[on], start[on], end[on], sk[on]);
      }
      if (start[0] < 0)     /* a save (or a seed) that has seen it already */
        CHECK(start[1] < 0 && sk[1] == 0 && scene[0] == 0 && scene[1] == 0, "no cutscene on this save, nothing skipped");
      else {
        int nd = 0;
        for (int i = 0x10; i < (int)sizeof save[0]; i++)
            if (i != 0x38 && i != 0x39 && save[0][i] != save[1][i]) { nd++; printf("    save +%04x: off %02x, on %02x\n", i, save[0][i], save[1][i]); }
        CHECK(end[0] - start[0] > 400 && sk[0] == 0, "off: the cutscene runs %d frames", end[0] - start[0]);
        CHECK(end[1] >= 0 && end[1] - start[1] < 150 && sk[1] == 1, "on: %d frames", end[1] - start[1]);
        CHECK(scene[0] == 0 && scene[1] == 0 && nd == 0 && !memcmp(save[0], save[1], 0x0C),
              "on: the same place and save after it (%d bytes differ)", nd);
      }
      /* the Sun's Song lesson: no jump */
      { s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
        s64_set_enhancement(c, S64_ENH_SKIP_CUTSCENES, 1);
        unsigned p = P; int at = -1, fr0 = -1, fr1 = -1;
        wr16(n, NEXT_CS, 0xFFF0); wr16(n, p + ENT, 0x002C); n->rdram[(p + TRIG) & 0x1FFFFFFF] = 20;
        for (int f = 0; f < 800; f++) {
            unsigned btn = 0;
            int cs = 0, csf = 0;
            if (rd(n, p + V->cam_ptrs) == p + V->main_cam || (p = find_play(n)) != 0)
                cs = n->rdram[(p + CS) & 0x1FFFFFFF], csf = rs16(n, p + CS + 8);
            if (at < 0 && f > 10 && cs && csf >= 20) at = f, fr0 = csf, btn = 0x1000u;
            frame(c, btn, 0, 0, 0, 0);
            if (at >= 0 && f == at + 60) { fr1 = cs ? csf : -1; break; }
        }
        printf("  sun's song lesson: Start at cutscene frame %d, 60 frames later at %d; %u skipped\n", fr0, fr1, s64_cs_skips(c));
        if (at < 0 && start[0] < 0)   /* a save (or a seed) where the Deku Tree one didn't play either */
            CHECK(s64_cs_skips(c) == 0, "the song lesson cutscene didn't start here either, nothing skipped");
        else
            CHECK(at >= 0 && fr1 > fr0 && fr1 < fr0 + 120 && s64_rushing(c), "the song lesson isn't jumped but run through");
        s64_close(c); }
    }

    puts("28. Majora's Mask masks and Link's size");
    { /* Link's size: at 200% his actor's scale doubles and stays, back at 100% it is the game's
       * again, and a state saved at 200% holds the game's own size. The masks (Ocarina of Time,
       * with a Majora's Mask N64 US ROM in MM_ROM, else the user's): 22 of the 24 can be drawn;
       * one on draws on Link's head, child, and adult after a warp to Kakariko; only the pixels
       * around Link change; Great Fairy's Mask can't be picked; and the same in both modes. Three
       * work: the Bunny Hood runs x1.5 and leaves no trace when taken off or in a state; the Blast
       * Mask's B makes one explosion that hurts Link, then waits; the Giant's Mask doubles Link. */
      const unsigned head = mm ? 0x1CA0 + 0x10 + 2 * 0xC + 4 : 0x1C24 + 0xC + 2 * 8 + 4;
      const unsigned sy = mm ? 0x5C : 0x54;   /* the actor's y scale */
      { s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
        run(c, 4, 0, 0, 0, 0, 0);
        unsigned link = rd(n, P + head); float s0 = rf(n, link + sy);
        CHECK(s64_set_enhancement(c, S64_ENH_LINK_SIZE, 200) == 1, "size: offered");
        run(c, 30, 0, 0, 0, 0, 0);
        float s1 = rf(n, rd(n, P + head) + sy);
        shot(c, "link_size_200");
        size_t z = s64_state_get(c, NULL, 0); unsigned char *b = malloc(z); s64_state_get(c, b, z);
        s64_set_enhancement(c, S64_ENH_LINK_SIZE, 100);
        run(c, 4, 0, 0, 0, 0, 0);
        float s2 = rf(n, rd(n, P + head) + sy);
        s64_core *d = open_core(TR); n64 *dn = s64_debug_n64(d);
        CHECK(s64_state_load(d, b, z) == 0, "size: a state saved at 200%% loads");
        float s3 = rf(dn, rd(dn, P + head) + sy);
        printf("  scale: game %.4f, at 200%% %.4f, back at 100%% %.4f, in the state %.4f\n", s0, s1, s2, s3);
        CHECK(s0 > 0 && fabsf(s1 - 2 * s0) < 1e-6f, "size: 200%% doubles Link's scale");
        CHECK(s2 == s0, "size: back at 100%% it is the game's own");
        CHECK(s3 == s0, "size: the saved state holds the game's own size");
        free(b); s64_close(d); s64_close(c); }
      const char *mp = getenv("MM_ROM");
      if (!mp) mp = "/var/mnt/e/ROM/N64/Legend of Zelda, The - Majora's Mask (USA).z64";
      long mz = 0; unsigned char *mr = load_file(mp, &mz);
      if (mm) {
          s64_core *c = from_state(TR, st, sz);
          if (mr) s64_set_mm_rom(c, mr, mz);
          CHECK(s64_set_enhancement(c, S64_ENH_MM_MASK, 5) == 0, "masks: Majora's Mask has its own, not offered");
          s64_close(c); free(mr);
      } else if (!mr) {
          printf("  no Majora's Mask ROM at %s (MM_ROM): the mask checks are skipped\n", mp);
      } else {
          s64_core *c0 = from_state(TR, st, sz);
          unsigned bits = s64_set_mm_rom(c0, mr, mz);
          int count = 0; for (int i = 0; i < 24; i++) count += bits >> i & 1;
          CHECK(count == 22, "masks: 22 of the 24 can be drawn (%d, bits %06x)", count, bits);
          CHECK(s64_set_enhancement(c0, S64_ENH_MM_MASK, 11) == 0, "masks: Great Fairy's Mask can't be picked");
          CHECK(s64_set_enhancement(c0, S64_ENH_MM_MASK, 4) == 1, "masks: Bunny Hood can be picked (it isn't drawn)");
          s64_close(c0);
          /* child: off, Keaton (5), Fierce Deity (21) translated, Fierce Deity in the interpreter */
          static const int pick[4] = { 0, 5, 21, 21 };
          struct { unsigned draws; uint64_t h; int w, hh; uint32_t *px; } r[4];
          for (int i = 0; i < 4; i++) {
              s64_core *c = from_state(i == 3 ? 1 : TR, st, sz);
              s64_set_mm_rom(c, mr, mz);
              if (pick[i]) CHECK(s64_set_enhancement(c, S64_ENH_MM_MASK, pick[i]) == 1, "masks: mask %d offered", pick[i]);
              run(c, 20, 0, 0, 0, 0, 0);
              if (i < 3) { char nm[64]; snprintf(nm, sizeof nm, "mm_mask_child_%d", pick[i]); shot(c, nm); }
              const uint32_t *px = s64_screen(c, &r[i].w, &r[i].hh);
              r[i].px = malloc((size_t)r[i].w * r[i].hh * 4); memcpy(r[i].px, px, (size_t)r[i].w * r[i].hh * 4);
              r[i].draws = s64_mask_draws(c); r[i].h = state_hash(c); s64_close(c);
          }
          int nd = 0, x0 = 9999, y0 = 9999, x1 = -1, y1 = -1;
          if (r[0].w == r[1].w && r[0].hh == r[1].hh)
              for (int y = 0; y < r[0].hh; y++) for (int x = 0; x < r[0].w; x++)
                  if (r[0].px[y * r[0].w + x] != r[1].px[y * r[0].w + x]) {
                      nd++; if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
          printf("  child: %u and %u masks drawn; Keaton: %d pixels differ, in (%d,%d)-(%d,%d)\n", r[1].draws, r[2].draws, nd, x0, y0, x1, y1);
          CHECK(r[0].draws == 0 && r[1].draws >= 5 && r[2].draws >= 5, "masks: drawn on child Link on each picture the game makes (20 a second)");
          CHECK(nd > 0 && x1 - x0 < r[0].w / 4 && y1 - y0 < r[0].hh / 4, "masks: only the pixels around Link's head change");
          CHECK(TR == 1 || r[3].h == r[2].h, "masks: interpreter run equals translated run");
          for (int i = 0; i < 4; i++) free(r[i].px);
          /* adult, in Kakariko */
          { s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
            s64_set_mm_rom(c, mr, mz);
            s64_set_enhancement(c, S64_ENH_MM_MASK, 21);
            wr(n, V->save + 4, 0); wr(n, P + 0x11DE8, 0);
            wr16(n, P + 0x11E1A, 0x00DB); n->rdram[(P + 0x11E15) & 0x1FFFFFFF] = 20;
            run(c, 900, 0, 0, 0, 0, 0);   /* past the camera's pan over the village */
            unsigned before = s64_mask_draws(c);
            run(c, 20, 0, 0, 0, 0, 0);
            shot(c, "mm_mask_adult_21");
            unsigned scene = rd(n, P + 0xA4) >> 16;
            printf("  adult: scene %02x, %u masks drawn in 20 frames\n", scene, s64_mask_draws(c) - before);
            CHECK(scene == 0x52 && s64_mask_draws(c) - before >= 5, "masks: drawn on adult Link in Kakariko");
            s64_close(c); }
          /* Bunny Hood: 15 updates of running, stick held up; then the same with it taken off, and
           * from a state saved with it on */
          { float dist[4]; unsigned boosts = 0; size_t z = 0; unsigned char *b = NULL;
            for (int i = 0; i < 3; i++) {
                s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
                if (i == 2) { s64_close(c); c = open_core(TR); n = s64_debug_n64(c);
                              CHECK(s64_state_load(c, b, z) == 0, "bunny: a state saved with it on loads");
                              run(c, 30, 0, 0, 0, 0, 0); }   /* saved mid-run: let him stop first */
                if (i == 1) s64_set_enhancement(c, S64_ENH_MM_MASK, 4);
                run(c, 3, 0, 0, 0, 0, 0);
                unsigned link = rd(n, P + head);
                float x0 = rf(n, link + 0x24), z0 = rf(n, link + 0x2C);
                run(c, 45, 0, 0, 80, 0, 0);
                float x1 = rf(n, link + 0x24), z1 = rf(n, link + 0x2C);
                dist[i] = sqrtf((x1 - x0) * (x1 - x0) + (z1 - z0) * (z1 - z0));
                if (i == 1) {
                    boosts = s64_mask_bunny_boosts(c);
                    shot(c, "mm_mask_bunny");
                    z = s64_state_get(c, NULL, 0); b = malloc(z); s64_state_get(c, b, z);
                    s64_set_enhancement(c, S64_ENH_MM_MASK, 0);
                    run(c, 30, 0, 0, 0, 0, 0);
                    CHECK(rf(n, link + 0x828) == 0.0f, "bunny: Link stops when the stick is let go");
                    float x2 = rf(n, link + 0x24), z2 = rf(n, link + 0x2C);
                    run(c, 45, 0, 0, 80, 0, 0);
                    float x3 = rf(n, link + 0x24), z3 = rf(n, link + 0x2C);
                    dist[3] = sqrtf((x3 - x2) * (x3 - x2) + (z3 - z2) * (z3 - z2));
                }
                s64_close(c);
            }
            free(b);
            printf("  bunny: ran %.1f units, with it %.1f (%u updates sped up), off again %.1f, from its state %.1f\n",
                   dist[0], dist[1], boosts, dist[3], dist[2]);
            CHECK(dist[0] > 50 && dist[1] > dist[0] * 1.35f && boosts > 0, "bunny: runs about half again as far");
            CHECK(dist[3] < dist[0] * 1.1f, "bunny: taken off, the game's speed is back");
            CHECK(fabsf(dist[2] - dist[0]) < 2.0f, "bunny: a state saved with it on holds the game's speed"); }
          /* Blast Mask: B makes an explosion that hurts Link; B again at once does nothing, after
           * two seconds it works again */
          { s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
            s64_set_mm_rom(c, mr, mz);
            CHECK(s64_set_enhancement(c, S64_ENH_MM_MASK, 18) == 1, "blast: offered");
            run(c, 6, 0, 0, 0, 0, 0);
            int hp0 = (short)(rd(n, V->save + V->hp) >> 16);
            run(c, 3, 0x4000, 0, 0, 0, 0);
            unsigned bomb = s64_mask_blast_bomb(c), n1 = s64_mask_blasts(c);
            CHECK(n1 == 1 && bomb && rd(n, bomb) >> 16 == 0x0010, "blast: B makes a bomb (%u, %08x)", n1, bomb);
            run(c, 12, 0, 0, 0, 0, 0);
            shot(c, "mm_mask_blast");
            run(c, 30, 0, 0, 0, 0, 0);
            int hp1 = (short)(rd(n, V->save + V->hp) >> 16);
            run(c, 3, 0x4000, 0, 0, 0, 0); run(c, 3, 0, 0, 0, 0, 0);
            unsigned n2 = s64_mask_blasts(c);
            run(c, 150, 0, 0, 0, 0, 0);
            run(c, 3, 0x4000, 0, 0, 0, 0); run(c, 3, 0, 0, 0, 0, 0);
            unsigned n3 = s64_mask_blasts(c);
            printf("  blast: health %d -> %d; blasts %u, B again %u, after two seconds %u\n", hp0, hp1, n1, n2, n3);
            CHECK(hp1 < hp0, "blast: it goes off at once and hurts Link");
            CHECK(n2 == 1 && n3 == 2, "blast: then waits before working again");
            s64_close(c); }
          /* Giant's Mask: twice the game's scale; with 200% set, 300% */
          { s64_core *c = from_state(TR, st, sz); n64 *n = s64_debug_n64(c);
            s64_set_mm_rom(c, mr, mz);
            run(c, 4, 0, 0, 0, 0, 0);
            float g0 = rf(n, rd(n, P + head) + sy);
            s64_set_enhancement(c, S64_ENH_MM_MASK, 20);
            run(c, 30, 0, 0, 0, 0, 0);
            float g1 = rf(n, rd(n, P + head) + sy);
            shot(c, "mm_mask_giant");
            s64_set_enhancement(c, S64_ENH_LINK_SIZE, 200);
            run(c, 6, 0, 0, 0, 0, 0);
            float g2 = rf(n, rd(n, P + head) + sy);
            s64_set_enhancement(c, S64_ENH_LINK_SIZE, 100); s64_set_enhancement(c, S64_ENH_MM_MASK, 0);
            run(c, 6, 0, 0, 0, 0, 0);
            float g3 = rf(n, rd(n, P + head) + sy);
            printf("  giant: scale %.4f, with it %.4f, and 200%% %.4f, off %.4f\n", g0, g1, g2, g3);
            CHECK(fabsf(g1 - 2 * g0) < 1e-6f && fabsf(g2 - 3 * g0) < 1e-6f && g3 == g0, "giant: twice the size, up to 300%%, then the game's");
            s64_close(c); }
          free(mr);
      }
    }

    puts("6. skip the intro");
    { /* from power-on: entry 4 (title setup) and 5 (file select) of the game-state table; an
       * entry is running while its first word, the overlay's load address, is set */
      const unsigned e4 = V->states + 4 * 0x30, e5 = V->states + 5 * 0x30;
      /* before the code segment is loaded the table's place holds leftovers */
      #define TABLE_OK(n) ((rd(n, e5 + 4) >> 24) == 0 && rd(n, e5 + 4) && rd(n, e4 + 0x2C) < 0x100000 && rd(n, e5 + 0x2C) && rd(n, e5 + 0x2C) < 0x100000)
      const int NF = 900;
      int title_at = -1, fs_off = -1; uint64_t h_off;
      { s64_core *c = open_core(TR); n64 *n = s64_debug_n64(c);
        for (int f = 0; f < NF; f++) { frame(c, 0, 0, 0, 0, 0);
            if (!TABLE_OK(n)) continue;
            if (title_at < 0 && rd(n, e4)) title_at = f;
            if (fs_off < 0 && (rd(n, e5) || (rd(n, e4) && rd(n, e4 + 4) == rd(n, e5 + 4)))) fs_off = f; }
        h_off = state_hash(c); s64_close(c); }
      int fs_on = -1;
      { s64_core *c = open_core(TR); n64 *n = s64_debug_n64(c);
        s64_set_enhancement(c, S64_ENH_SKIP_INTRO, 1);
        for (int f = 0; f < NF && fs_on < 0; f++) { frame(c, 0, 0, 0, 0, 0);
            if (TABLE_OK(n) && rd(n, e4) && rd(n, e4 + 4) == rd(n, e5 + 4)) fs_on = f; }
        if (fs_on >= 0) { run(c, 90, 0, 0, 0, 0, 0); shot(c, "skip_intro_file_select"); }
        s64_close(c); }
      printf("  off: title setup at frame %d, file select %d; on: file select at frame %d\n", title_at, fs_off, fs_on);
      CHECK(title_at > 0 && fs_off < 0, "off: the logo hands over to the title, no file select by frame %d", NF);
      CHECK(fs_on > 0 && fs_on <= title_at + 5, "on: the file select comes where the title would");
      { s64_core *c = open_core(TR);
        s64_set_enhancement(c, S64_ENH_SKIP_INTRO, 1);
        run(c, title_at / 2, 0, 0, 0, 0, 0);
        s64_set_enhancement(c, S64_ENH_SKIP_INTRO, 0);
        run(c, NF - title_at / 2, 0, 0, 0, 0, 0);
        uint64_t h = state_hash(c);
        CHECK(h == h_off, "on, then off again during the logo: the same boot as without it");
        s64_close(c); } }

    printf("%s (%d failed)\n", fails ? "FAIL" : "PASS", fails);
    return fails != 0;
}
