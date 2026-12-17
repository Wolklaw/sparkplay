/* Runs one ROM twice in step: the interpreter taking interrupts at block boundaries (mode 1)
 * and the translated code (mode 2), with the same scripted input, and compares the whole
 * console state every N frames. Also times the plain interpreter (mode 0) and the two.
 *
 *   difftest rom.z64 translation.so [frames] [every] [script] [gameplay-start-frame]
 *
 * script is "first-last:hexbuttons[:x:y],..." per frame (empty = the default, which reaches gameplay).
 * REC_STATE=path: both start from that saved state instead of power-on (frame numbers in the
 * script then count from it, and all of it is gameplay). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <time.h>
#include "spark64.h"
#include "n64/n64.h"

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static double cpu_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* the default script: pick file 1, name it, watch the intro, wake up in Link's house (about frame
 * 14800), walk, pause, walk out into Kokiri Forest and around */
#define GAMEPLAY_START 14800
static const char *default_script(void) {
    static char buf[16384];
    char t[64];
    strcpy(buf, "500-506:1000,700-706:1000,950-956:8000,1050-1056:8000,1150-1156:1000,1200-1206:8000,1300-1306:8000,1500-1506:8000");
    for (int f = 1700; f <= 6000; f += 150) { snprintf(t, sizeof t, ",%d-%d:8000", f, f + 5); strcat(buf, t); }
    for (int f = 6040; f <= 14800; f += 40) { snprintf(t, sizeof t, ",%d-%d:8000", f, f + 4); strcat(buf, t); }
    strcat(buf, ",15000-15300:0:0:80,15300-15500:0:80:0,15500-16100:0:0:-80,16300-16306:1000,16500-16506:1000");
    strcat(buf, ",16700-17300:0:0:-80,17300-17700:0:-80:0,17700-18200:0:0:80,18200-18700:0:80:0,18700-19200:0:0:-80");
    return buf;
}

static unsigned buttons(const char *scr, int f, int *sx, int *sy) {
    unsigned btn = 0;
    const char *p = scr;
    *sx = *sy = 0;
    while (p && *p) {
        int fs, fe, x = 0, y = 0;
        unsigned bb;
        int k = sscanf(p, "%d-%d:%x:%d:%d", &fs, &fe, &bb, &x, &y);
        if (k >= 3 && f >= fs && f < fe) {
            btn |= bb;
            if (k == 5) { *sx = x; *sy = y; }
        }
        p = strchr(p, ',');
        if (p) p++;
    }
    return btn;
}

static short audio[2 * 48000];

static void frame(s64_core *c, const char *scr, int f) {
    int sx, sy;
    unsigned b = buttons(scr, f, &sx, &sy);
    s64_set_input(c, 0, b, sx, sy);
    s64_run_frame(c);
    s64_audio(c, audio, 48000);
}

/* the console's state up to state_end, with the CPU's address-translation caches (which only
 * depend on what was touched, not on what the guest can see) cleared */
static size_t snapshot(n64 *n, unsigned char *buf) {
    size_t len = offsetof(n64, state_end);
    memcpy(buf, n, len);
    vr4300 *c = (vr4300 *)(buf + offsetof(n64, cpu));
    memset(c->rtag, 0, sizeof c->rtag); memset(c->wtag, 0, sizeof c->wtag);
    memset(c->rpage, 0, sizeof c->rpage); memset(c->wpage, 0, sizeof c->wpage);
    return len;
}

static const char *field_of(size_t off) {
    static char s[96];
    size_t cpu = offsetof(n64, cpu);
    if (off < offsetof(n64, rdram) + RDRAM_SIZE) {
        snprintf(s, sizeof s, "RDRAM 0x%06zX", off - offsetof(n64, rdram));
    } else if (off >= cpu && off < cpu + sizeof(vr4300)) {
        size_t o = off - cpu;
        if (o < offsetof(vr4300, hi)) snprintf(s, sizeof s, "cpu.gpr[%zu]", o / 8);
        else if (o < offsetof(vr4300, pc)) snprintf(s, sizeof s, "cpu.hi/lo");
        else if (o < offsetof(vr4300, cop0)) snprintf(s, sizeof s, "cpu.pc");
        else if (o < offsetof(vr4300, fpr)) snprintf(s, sizeof s, "cpu.cop0[%zu]", (o - offsetof(vr4300, cop0)) / 8);
        else if (o < offsetof(vr4300, fcr0)) snprintf(s, sizeof s, "cpu.fpr[%zu]", (o - offsetof(vr4300, fpr)) / 8);
        else snprintf(s, sizeof s, "cpu+0x%zX", o);
    } else if (off >= offsetof(n64, cycles) && off < offsetof(n64, cycles) + 8) {
        snprintf(s, sizeof s, "n->cycles");
    } else {
        snprintf(s, sizeof s, "n64+0x%zX", off);
    }
    return s;
}

static int compare(n64 *a, n64 *b, unsigned char *sa, unsigned char *sb, int f) {
    size_t len = snapshot(a, sa);
    snapshot(b, sb);
    int bad = 0;
    for (size_t i = 0; i < len && bad < 12; i++) {
        if (sa[i] != sb[i]) {
            printf("frame %d: differs at %s (byte 0x%zX): mode 1 %02X, mode 2 %02X\n", f, field_of(i), i, sa[i], sb[i]);
            bad++;
            i |= 7;
        }
    }
    if (a->rec.hrem != b->rec.hrem) { printf("frame %d: hrem %u vs %u\n", f, a->rec.hrem, b->rec.hrem); bad++; }
    if (bad) {
        vr4300 *x = &a->cpu, *y = &b->cpu;
        printf("  mode 1: pc %016llX cycles %llu   mode 2: pc %016llX cycles %llu\n", (unsigned long long)x->pc,
               (unsigned long long)a->cycles, (unsigned long long)y->pc, (unsigned long long)b->cycles);
    }
    return bad;
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: difftest rom translation.so [frames] [every] [script] [gameplay-start-frame]\n"); return 2; }
    int frames = argc > 3 ? atoi(argv[3]) : 1500;
    int every = argc > 4 ? atoi(argv[4]) : 60;
    const char *scr = argc > 5 && argv[5][0] ? argv[5] : default_script();
    int gstart = argc > 6 ? atoi(argv[6]) : GAMEPLAY_START;
    uint64_t gn0 = 0, gi0 = 0, go0 = 0;
    char err[256];

    s64_core *a = s64_open(argv[1], err, sizeof err);
    s64_core *b = s64_open(argv[1], err, sizeof err);
    if (!a || !b) { puts(err); return 2; }
    unsigned char *st = NULL;
    long stz = 0;
    if (getenv("REC_STATE")) {
        FILE *fp = fopen(getenv("REC_STATE"), "rb");
        if (!fp) { printf("no state at %s\n", getenv("REC_STATE")); return 2; }
        fseek(fp, 0, SEEK_END); stz = ftell(fp); rewind(fp);
        st = malloc((size_t)stz);
        if (fread(st, 1, (size_t)stz, fp) != (size_t)stz) { puts("short state"); return 2; }
        fclose(fp);
        gstart = 0;
    }
    /* REC_SWITCH=N: both run the plain interpreter for N frames, then a takes mode 1 and b loads
     * the translation and takes mode 2 (what the player does when a build finishes mid-game) */
    /* REC_SPEED=mode: time one mode alone (0 plain interpreter, 2 translated), with CPU use, and the
     * gameplay part (from the start frame) separately */
    if (getenv("REC_SPEED")) {
        int m = atoi(getenv("REC_SPEED"));
        s64_core *c = s64_open(argv[1], err, sizeof err);
        if (m == 2 && s64_rec_load(c, argv[2], err, sizeof err) < 0) { puts(err); return 2; }
        s64_rec_mode(c, m);
        if (st && s64_state_load(c, st, (size_t)stz)) { puts("state load failed"); return 2; }
        double w0 = now(), c0 = cpu_now(), wg = 0, cg = 0;
        for (int i = 0; i < frames; i++) {
            if (i == gstart) { wg = now(); cg = cpu_now(); }
            frame(c, scr, i);
        }
        double w = now() - w0, cp = cpu_now() - c0;
        printf("mode %d: %.1f fps over %d frames (cpu %.1f s of %.1f s wall)", m, frames / w, frames, cp, w);
        if (frames > gstart)
            printf("; gameplay frames %d-%d: %.1f fps (cpu %.1f s of %.1f s)", gstart, frames,
                   (frames - gstart) / (now() - wg), cpu_now() - cg, now() - wg);
        printf("\n");
        s64_close(c);
        return 0;
    }
    int sw = getenv("REC_SWITCH") ? atoi(getenv("REC_SWITCH")) : 0;
    int hooks = 0;
    if (!sw) {
        if (s64_rec_load(b, argv[2], err, sizeof err) < 0) { puts(err); return 2; }
        hooks = s64_rec_hooks(b, 1);
        s64_rec_hooks(a, 1);
        s64_rec_mode(a, 1);
        s64_rec_mode(b, 2);
    }
    if (st) {
        if (s64_state_load(a, st, (size_t)stz) || s64_state_load(b, st, (size_t)stz)) { puts("state load failed"); return 2; }
    }
    n64 *na = s64_debug_n64(a), *nb = s64_debug_n64(b);
    unsigned char *sa = malloc(sizeof(n64)), *sb = malloc(sizeof(n64));

    double ta = 0, tb = 0;
    int bad = 0, f;
    for (f = 0; f < frames && !bad; f++) {
        if (sw && f == sw) {
            if (s64_rec_load(b, argv[2], err, sizeof err) < 0) { puts(err); return 2; }
            s64_rec_mode(a, 1);
            s64_rec_mode(b, 2);
            printf("frame %d: switched from the plain interpreter\n", f);
        }
        double t0 = now();
        frame(a, scr, f);
        double t1 = now();
        frame(b, scr, f);
        double t2 = now();
        ta += t1 - t0; tb += t2 - t1;
        if (f == gstart) { uint64_t x, y, z; s64_rec_stats(b, &x, &y, &z); gn0 = x; gi0 = y; go0 = nb->rec.ovl_insns; }
        if ((f + 1) % every == 0 || f + 1 == frames) bad = compare(na, nb, sa, sb, f + 1);
        if (s64_halt_reason(a) || s64_halt_reason(b)) {
            printf("halt at frame %d: %s / %s\n", f, s64_halt_reason(a) ? s64_halt_reason(a) : "-",
                   s64_halt_reason(b) ? s64_halt_reason(b) : "-");
            break;
        }
    }
    uint64_t nat, itp, calls;
    s64_rec_stats(b, &nat, &itp, &calls);
    uint64_t ca = 0, cb = 0, cn = 0;
    ca = nb->rec.native_cycles; cb = nb->rec.interp_cycles; cn = ca + cb;
    if (bad) printf("%d frames: DIFFER\n", f);
    else printf("%d frames: identical (RDRAM, registers, COP0, FPU and the rest of the console, compared every %d frames)\n", f, every);
    (void)hooks; (void)cn;
    printf("native %llu instructions, interpreted %llu: %.1f%% native (%.1f%% of the cycles)\n", (unsigned long long)nat,
           (unsigned long long)itp, 100.0 * (double)nat / (double)(nat + itp + 1), 100.0 * (double)ca / (double)(ca + cb + 1));
    if (f > gstart)
        printf("gameplay only (frames %d-%d): native %llu, interpreted %llu: %.1f%% native\n", gstart, f,
               (unsigned long long)(nat - gn0), (unsigned long long)(itp - gi0),
               100.0 * (double)(nat - gn0) / (double)(nat - gn0 + itp - gi0 + 1));
    printf("overlay code: %llu of the native instructions (gameplay: %llu); %llu registered, %llu unregistered, %llu pages with none\n",
           (unsigned long long)nb->rec.ovl_insns, (unsigned long long)(nb->rec.ovl_insns - go0),
           (unsigned long long)nb->rec.ovl_regs, (unsigned long long)nb->rec.ovl_unregs, (unsigned long long)nb->rec.ovl_fails);
    printf("hook calls %llu (hooks installed: %d)\n", (unsigned long long)calls, hooks);

    /* the plain interpreter and both block modes, alone, for speed */
    s64_close(a); s64_close(b);
    if (!bad) {
        const char *names[3] = { "plain interpreter", "interpreter, block boundaries", "translated + interpreter" };
        for (int m = 0; m < 3; m++) {
            s64_core *c = s64_open(argv[1], err, sizeof err);
            if (m == 2 && s64_rec_load(c, argv[2], err, sizeof err) < 0) { puts(err); return 2; }
            s64_rec_mode(c, m);
            if (st && s64_state_load(c, st, (size_t)stz)) { puts("state load failed"); return 2; }
            double t = now();
            for (int i = 0; i < frames; i++) frame(c, scr, i);
            t = now() - t;
            printf("%-30s %7.1f fps\n", names[m], frames / t);
            s64_close(c);
        }
    }
    (void)ta; (void)tb;
    free(sa); free(sb); free(st);
    return bad ? 1 : 0;
}
