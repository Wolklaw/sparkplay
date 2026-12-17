/* Boots a GameCube disc with no screen: build/gc_boot game.rvz [frames] [out.ppm]
 * Prints the PC and LR every 60 frames, the MMIO addresses nobody implements (by count) and
 * why the core stopped, and writes the last picture as a PPM. GC_VERBOSE=1 shows the core's log. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SGC_INTERNAL
#include "sparkgc.h"
#include "gc/gc.h"

static int by_count(const void *a, const void *b) {
    const u32 *x = a, *y = b;
    return (int)y[1] - (int)x[1];
}

static void save_ppm(sgc_core *c, const char *path) {
    int w, h;
    const uint32_t *p = sgc_screen(c, &w, &h);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++) {
        unsigned char px[3] = { (unsigned char)(p[i] >> 16), (unsigned char)(p[i] >> 8), (unsigned char)p[i] };
        fwrite(px, 1, 3, f);
    }
    fclose(f);
}

/* GC_SCRIPT="300=A;306=;900=START+B,0,-100" : from that frame on, hold those buttons (and stick x,y)
 * GC_SHOTS="600,900" with GC_SHOT_PREFIX=/tmp/gcplay/x : save the picture at those frames
 * GC_CARD=file : a memory card image (created blank if missing), written back if the game changed it */
static unsigned btn_bits(const char *s) {
    static const struct { const char *n; unsigned b; } t[] = { {"START", SGC_START}, {"A", SGC_A}, {"B", SGC_B}, {"X", SGC_X}, {"Y", SGC_Y},
        {"Z", SGC_Z}, {"L", SGC_L}, {"R", SGC_R}, {"UP", SGC_UP}, {"DOWN", SGC_DOWN}, {"LEFT", SGC_LEFT}, {"RIGHT", SGC_RIGHT} };
    unsigned v = 0;
    while (*s && *s != ',' && *s != ';') {
        for (unsigned i = 0; i < sizeof t / sizeof *t; i++) {
            size_t n = strlen(t[i].n);
            if (!strncmp(s, t[i].n, n) && (s[n] == '+' || s[n] == ',' || s[n] == ';' || !s[n])) { v |= t[i].b; s += n; break; }
        }
        if (*s == '+') s++; else if (*s && *s != ',' && *s != ';') s++;
    }
    return v;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: gc_boot disc [frames] [out.ppm]\n"); return 2; }
    int frames = argc > 2 ? atoi(argv[2]) : 600;
    const char *ppm = argc > 3 ? argv[3] : NULL;
    char err[256] = "";
    sgc_core *c = sgc_open(argv[1], err, sizeof err);
    if (!c) { fprintf(stderr, "open: %s\n", err); return 1; }
    sgc_set_verbose(c, getenv("GC_VERBOSE") != NULL);
    gc *g = sgc_machine(c);
    printf("%s  %s  boot via %s\n", sgc_game_id(c), sgc_title(c),
           g->boot_method == 1 ? "apploader" : "direct DOL");
    int done = 0;
    static uint8_t card[SGC_CARD_SIZE];
    const char *cardf = getenv("GC_CARD");
    if (cardf) {
        memset(card, 0xFF, sizeof card);
        FILE *cf = fopen(cardf, "rb");
        if (cf) { if (fread(card, 1, sizeof card, cf)) {} fclose(cf); }
        sgc_card_insert(c, card, sizeof card);
    }
    if (getenv("GC_RTC")) g->cpu.tb_off = (u64)(g->exi.rtc_base = (u32)strtoul(getenv("GC_RTC"), 0, 0)) * (BUS_HZ / 4);   /* pin the clock so state hashes repeat */
    const char *script = getenv("GC_SCRIPT"), *shots = getenv("GC_SHOTS"), *pre = getenv("GC_SHOT_PREFIX");
    const char *saveat = getenv("GC_SAVE_AT"), *loadf = getenv("GC_LOAD");
    if (loadf) {                                       /* start from a save state */
        FILE *lf = fopen(loadf, "rb");
        size_t n = sgc_state_get(c, NULL, 0);
        uint8_t *b = malloc(n);
        size_t got = lf && b ? fread(b, 1, n, lf) : 0;
        if (lf) fclose(lf);
        if (got != n || sgc_state_load(c, b, n) < 0) { fprintf(stderr, "can't load state %s\n", loadf); return 1; }
        free(b);
        printf("loaded state %s\n", loadf);
    }
    for (const char *pk = getenv("GC_POKE"); pk && *pk; ) {   /* addr:value[,addr:value]: patch guest memory (0 = halts there) */
        u32 a = (u32)strtoul(pk, (char **)&pk, 16);
        if (*pk != ':') break;
        u32 v = (u32)strtoul(pk + 1, (char **)&pk, 16);
        if ((a & 0x01FFFFFF) + 4 <= MEM1_SIZE) wbe32(g->mem1 + (a & 0x01FFFFFF), v);
        if (*pk == ',') pk++;
    }
    for (const char *t = getenv("GC_TP"); t && *t; ) {    /* opt=value[,opt=value]: sgc_set_tp's switches, by number */
        int o = (int)strtol(t, (char **)&t, 0);
        if (*t != '=') break;
        sgc_set_tp(c, o, (int)strtol(t + 1, (char **)&t, 0));
        if (*t == ',') t++;
    }
    FILE *wav = NULL; uint32_t wav_bytes = 0;          /* GC_WAV=file: what sgc_audio hands the frontend, as a 16-bit stereo WAV */
    if (getenv("GC_WAV") && (wav = fopen(getenv("GC_WAV"), "wb"))) { uint8_t hd[44] = {0}; fwrite(hd, 1, 44, wav); }
    for (int f = 1; f <= frames; f++) {
        if (saveat && atoi(saveat) == f - 1 + (loadf ? 0 : 0) && strchr(saveat, ':')) {   /* save before this frame runs */
            size_t n = sgc_state_get(c, NULL, 0);
            uint8_t *b = malloc(n);
            sgc_state_get(c, b, n);
            FILE *sf = fopen(strchr(saveat, ':') + 1, "wb");
            if (sf) { fwrite(b, 1, n, sf); fclose(sf); printf("saved state after frame %d (%zu bytes)\n", f - 1, n); }
            free(b);
        }
        if (script) {
            for (const char *p = script; *p; ) {
                if (atoi(p) == f && strchr(p, '=') && strchr(p, '=') < (strchr(p, ';') ? strchr(p, ';') : p + strlen(p))) {
                    const char *b = strchr(p, '=') + 1;
                    int sx = 0, sy = 0;
                    const char *cm = strchr(b, ',');
                    const char *semi = strchr(b, ';');
                    if (cm && (!semi || cm < semi)) { sx = atoi(cm + 1); const char *c2 = strchr(cm + 1, ','); if (c2 && (!semi || c2 < semi)) sy = atoi(c2 + 1); }
                    sgc_set_input(c, 0, btn_bits(b), sx, sy, 0, 0, 0, 0);
                }
                const char *n = strchr(p, ';');
                if (!n) break;
                p = n + 1;
            }
        }
        for (const char *pk = getenv("GC_POKE_AT"); pk && *pk; ) {  /* frame:addr:byte[,...]: one byte, before that frame */
            int pf = (int)strtol(pk, (char **)&pk, 10);
            if (*pk != ':') break;
            u32 a = (u32)strtoul(pk + 1, (char **)&pk, 16);
            if (*pk != ':') break;
            u32 v = (u32)strtoul(pk + 1, (char **)&pk, 16);
            if (pf == f && (a & 0x01FFFFFF) < MEM1_SIZE) { g->mem1[a & 0x01FFFFFF] = (u8)v; gc_dirty(g, a & 0x01FFFFFF, 1); }
            if (*pk == ',') pk++;
        }
        sgc_run_frame(c);
        if (wav) {
            int16_t ab[4096 * 2]; size_t n;
            while ((n = sgc_audio(c, ab, 4096)) > 0) { fwrite(ab, 4, n, wav); wav_bytes += (uint32_t)(n * 4); }
        }
        if (getenv("GC_WATCH")) {
            static u32 last = 1; u32 a = (u32)strtoul(getenv("GC_WATCH"), 0, 16) & 0x01FFFFFF, v = be32(g->mem1 + a);
            if (v != last) { printf("watch frame %d: %08X now %08X (pc %08X)\n", f, 0x80000000 + a, v, g->cpu.pc); last = v; }
        }
        if (shots && pre) {
            for (const char *p = shots; *p; ) {
                if (atoi(p) == f) { char nm[512]; snprintf(nm, sizeof nm, "%s_%d.ppm", pre, f); save_ppm(c, nm); }
                const char *n = strchr(p, ',');
                if (!n) break;
                p = n + 1;
            }
        }
        done = f;
        if (getenv("GC_HASH_EVERY") && f % atoi(getenv("GC_HASH_EVERY")) == 0) {   /* state and screen hash at this frame */
            size_t n = sgc_state_get(c, NULL, 0);
            uint8_t *b = malloc(n);
            sgc_state_get(c, b, n);
            u64 h = 1469598103934665603ull, hs = h;
            for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 1099511628211ull;
            for (int i = 0; i < g->out_w * g->out_h; i++) hs = (hs ^ g->out[i]) * 1099511628211ull;
            printf("hash frame %d state %016llX screen %016llX\n", f, (unsigned long long)h, (unsigned long long)hs);
            free(b);
        }
        if (f % (getenv("GC_EVERY") ? atoi(getenv("GC_EVERY")) : 60) == 0 || sgc_halt_reason(c))
            printf("frame %4d  pc %08X  lr %08X  msr %08X  intsr %04X intmr %04X\n", f, g->cpu.pc,
                   g->cpu.lr, g->cpu.msr, g->pi.intsr, g->pi.intmr);
        if (sgc_halt_reason(c)) break;
    }
    if (wav) {
        uint8_t hd[44]; uint32_t rate = SGC_AUDIO_RATE, br = rate * 4, riff = 36 + wav_bytes, v16 = 16;
        uint16_t fmt = 1, ch = 2, ba = 4, bits = 16;
        memcpy(hd, "RIFF", 4); memcpy(hd + 4, &riff, 4); memcpy(hd + 8, "WAVEfmt ", 8); memcpy(hd + 16, &v16, 4);
        memcpy(hd + 20, &fmt, 2); memcpy(hd + 22, &ch, 2); memcpy(hd + 24, &rate, 4); memcpy(hd + 28, &br, 4);
        memcpy(hd + 32, &ba, 2); memcpy(hd + 34, &bits, 2); memcpy(hd + 36, "data", 4); memcpy(hd + 40, &wav_bytes, 4);
        fseek(wav, 0, SEEK_SET); fwrite(hd, 1, 44, wav); fclose(wav);
        printf("wav: %u bytes, %.2f s at %u Hz\n", wav_bytes, wav_bytes / 4.0 / rate, rate);
    }
    if (getenv("GC_HASH")) {                           /* what the determinism test compares */
        size_t n = sgc_state_get(c, NULL, 0);
        uint8_t *b = malloc(n);
        sgc_state_get(c, b, n);
        u64 h = 1469598103934665603ull, hs = h;
        for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 1099511628211ull;
        for (int i = 0; i < g->out_w * g->out_h; i++) hs = (hs ^ g->out[i]) * 1099511628211ull;
        printf("state hash %016llX  screen hash %016llX  (%dx%d)\n", (unsigned long long)h, (unsigned long long)hs, g->out_w, g->out_h);
        free(b);
    }
    if (getenv("GC_DUMP")) {                           /* addr:len:file, MEM1 at the end of the run */
        u32 a = 0, n = 0; char fn[256] = "";
        if (sscanf(getenv("GC_DUMP"), "%x:%x:%255s", &a, &n, fn) == 3 && (a & 0x01FFFFFF) + n <= MEM1_SIZE) {
            FILE *df = fopen(fn, "wb"); if (df) { fwrite(g->mem1 + (a & 0x01FFFFFF), 1, n, df); fclose(df); }
        }
    }
    if (getenv("GC_SRAM")) { printf("sram:"); for (int i = 0; i < 64; i++) printf(" %02X", g->exi.sram[i]); printf("\n"); }
    printf("frames run: %d\nhalt: %s\n", done, sgc_halt_reason(c) ? sgc_halt_reason(c) : "none");
    if (getenv("GC_FINDBL")) {                         /* every call (bl) to an address: who calls it */
        u32 t = (u32)strtoul(getenv("GC_FINDBL"), 0, 16);
        for (u32 a = 0; a + 4 <= MEM1_SIZE; a += 4) {
            u32 w = be32(g->mem1 + a);
            if ((w & 0xFC000003u) == 0x48000001u) {
                u32 off = w & 0x03FFFFFC; if (off & 0x02000000u) off |= 0xFC000000u;
                if (0x80000000u + a + off == t) printf("  bl@ %08X\n", 0x80000000u + a);
            }
        }
    }
    if (getenv("GC_FINDLO")) {                         /* every addi with this 16-bit immediate */
        u32 t = (u32)strtoul(getenv("GC_FINDLO"), 0, 16);
        for (u32 a = 0; a + 4 <= MEM1_SIZE; a += 4) {
            u32 w = be32(g->mem1 + a);
            if ((w >> 26) == 14 && (w & 0xFFFF) == t) printf("  addi@ %08X\n", 0x80000000u + a);
        }
    }
    if (getenv("GC_DUMP")) {                           /* the code around the PC, to read by hand */
        u32 a = (getenv("GC_DUMP_AT") ? (u32)strtoul(getenv("GC_DUMP_AT"), 0, 16) : g->cpu.pc) & 0x01FFFFFF; a -= (getenv("GC_DUMP_BACK") ? (u32)atoi(getenv("GC_DUMP_BACK")) : 0x30);
        for (int i = 0; i < (getenv("GC_DUMP_N") ? atoi(getenv("GC_DUMP_N")) : 28) && a + (u32)i * 4 + 4 <= MEM1_SIZE; i++)
            printf("  %08X: %08X%s\n", 0x80000000 + a + (u32)i * 4, be32(g->mem1 + a + i * 4),
                   0x80000000 + a + (u32)i * 4 == g->cpu.pc ? "  <- pc" : "");
        printf("  r30 %08X r31 %08X  dsp csr %04X out_n %d in_hi %04X\n", g->cpu.gpr[30], g->cpu.gpr[31], g->dsp.reg[5], g->dsp.out_n, g->dsp.in_hi);
        printf("  VI di0-3 %04X %04X  %04X %04X  %04X %04X  %04X %04X dcr %04X; pe isr %04X; wgp %u\n", g->vi.reg[0x18], g->vi.reg[0x19], g->vi.reg[0x1A], g->vi.reg[0x1B], g->vi.reg[0x1C], g->vi.reg[0x1D], g->vi.reg[0x1E], g->vi.reg[0x1F], g->vi.reg[1], g->pe.reg[5], g->wgp_bytes);
        { u32 sp = g->cpu.gpr[1]; printf("  stack:");
          for (int d = 0; d < 14 && sp >= 0x80000000u && sp < 0x81800000u; d++) { u32 a = sp & 0x01FFFFFF; printf(" %08X", be32(g->mem1 + a + 4)); sp = be32(g->mem1 + a); }
          printf("\n");
          u32 cx = be32(g->mem1 + 0xD4) & 0x01FFFFFF;
          printf("  OS context %08X: srr0 %08X srr1 %08X lr %08X dar? %08X\n", be32(g->mem1 + 0xD4), be32(g->mem1 + cx + 0x198), be32(g->mem1 + cx + 0x19C), be32(g->mem1 + cx + 0x84), be32(g->mem1 + 0xD0));
          printf("  ctx gpr:"); for (int i = 0; i < 32; i++) printf(" %08X", be32(g->mem1 + cx + i * 4)); printf("\n"); }
        { u32 t = be32(g->mem1 + 0xDC) & 0x01FFFFFF;     /* OS threads: state, priority, pc, lr, wait queue */
          for (int n = 0; n < 24 && t && t + 0x304 < MEM1_SIZE; n++) {
              printf("  thread %08X state %d prio %d srr0 %08X lr %08X wq %08X\n", 0x80000000 + t, (int)(be32(g->mem1 + t + 0x2C8) >> 16), (int)be32(g->mem1 + t + 0x2D0),
                     be32(g->mem1 + t + 0x198), be32(g->mem1 + t + 0x84), be32(g->mem1 + t + 0x2DC));
              { u32 sp = be32(g->mem1 + t + 4); printf("    stack:");
                for (int d = 0; d < 10 && sp >= 0x80000000u && sp < 0x81800000u; d++) { u32 q = sp & 0x01FFFFFF; printf(" %08X", be32(g->mem1 + q + 4)); sp = be32(g->mem1 + q); }
                printf("\n"); }
              t = be32(g->mem1 + t + 0x2FC) & 0x01FFFFFF; } }
        printf("  r13 %08X r1 %08X\n", g->cpu.gpr[13], g->cpu.gpr[1]);
        printf("  gpr3-8: %08X %08X %08X %08X %08X %08X\n", g->cpu.gpr[3], g->cpu.gpr[4], g->cpu.gpr[5],
               g->cpu.gpr[6], g->cpu.gpr[7], g->cpu.gpr[8]);
    }
    if (cardf && sgc_card_take(c, card, sizeof card)) {
        FILE *cf = fopen(cardf, "wb");
        if (cf) { fwrite(card, 1, sizeof card, cf); fclose(cf); printf("card written: %s\n", cardf); }
    }
    printf("audio samples made by the DSP: %llu\n", (unsigned long long)sgc_audio_real(c));
    printf("write-gather bytes: %u\n", g->wgp_bytes);
    printf("unimplemented MMIO (%d addresses, %u more past the table):\n", g->miss_n, g->miss_other);
    u32 (*tab)[3] = malloc(sizeof(u32[3]) * (size_t)(g->miss_n + 1));
    for (int i = 0; i < g->miss_n; i++) { tab[i][0] = g->miss[i].addr | 0; tab[i][1] = g->miss[i].n; tab[i][2] = g->miss[i].write; }
    qsort(tab, (size_t)g->miss_n, sizeof tab[0], by_count);
    for (int i = 0; i < g->miss_n && i < 24; i++)
        printf("  %08X %-5s %u\n", tab[i][0], tab[i][2] ? "write" : "read", tab[i][1]);
    free(tab);
    if (ppm) {
        int w, h;
        const uint32_t *p = sgc_screen(c, &w, &h);
        FILE *f = fopen(ppm, "wb");
        if (f) {
            fprintf(f, "P6\n%d %d\n255\n", w, h);
            for (int i = 0; i < w * h; i++) {
                unsigned char px[3] = { (unsigned char)(p[i] >> 16), (unsigned char)(p[i] >> 8), (unsigned char)p[i] };
                fwrite(px, 1, 3, f);
            }
            fclose(f);
            printf("wrote %s (%dx%d)\n", ppm, w, h);
        }
    }
    sgc_close(c);
    return 0;
}
