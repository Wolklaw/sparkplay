/* Runs one ROM twice with the same scripted input, once with the RSP and RDP (the reference) and
 * once with the GPU graphics path (core/n64/hle.h), and compares the pictures.
 *
 *   hle_test rom.z64 translation.so|- frames "f1,f2,..." [threshold] [script] [outdir]
 *   hle_test rom.z64 translation.so|- frames fps          times both paths
 *
 * At each listed frame both screens are saved side by side (reference left, GPU right, and the
 * absolute difference scaled up on the far right) as <outdir>/<tag>_<frame>.png, and a
 * similarity is printed: 100 minus the mean absolute error as a percentage of full scale, and the
 * share of pixels that differ by more than 24 in any channel. A frame fails if the similarity is
 * under the threshold (default 95).
 *
 * The GPU path needs an OpenGL 3.3 context; this makes a surfaceless one through EGL. */
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdint.h>
#include "spark64.h"
#include "n64/n64.h"

typedef void *EGLDisplay, *EGLConfig, *EGLContext;
typedef int EGLint;
typedef unsigned EGLBoolean, EGLenum;

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void *(*get_proc_egl)(const char *);

static int make_context(void) {
    void *lib = dlopen("libEGL.so.1", RTLD_NOW | RTLD_GLOBAL);
    if (!lib) { fprintf(stderr, "no libEGL\n"); return -1; }
    get_proc_egl = (void *(*)(const char *))dlsym(lib, "eglGetProcAddress");
    EGLDisplay (*getPlatformDisplay)(EGLenum, void *, const EGLint *) =
        (EGLDisplay(*)(EGLenum, void *, const EGLint *))get_proc_egl("eglGetPlatformDisplayEXT");
    EGLDisplay (*getDisplay)(void *) = (EGLDisplay(*)(void *))dlsym(lib, "eglGetDisplay");
    EGLBoolean (*init)(EGLDisplay, EGLint *, EGLint *) = (EGLBoolean(*)(EGLDisplay, EGLint *, EGLint *))dlsym(lib, "eglInitialize");
    EGLBoolean (*bind)(EGLenum) = (EGLBoolean(*)(EGLenum))dlsym(lib, "eglBindAPI");
    EGLBoolean (*choose)(EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *) =
        (EGLBoolean(*)(EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *))dlsym(lib, "eglChooseConfig");
    EGLContext (*create)(EGLDisplay, EGLConfig, EGLContext, const EGLint *) =
        (EGLContext(*)(EGLDisplay, EGLConfig, EGLContext, const EGLint *))dlsym(lib, "eglCreateContext");
    EGLBoolean (*current)(EGLDisplay, void *, void *, EGLContext) =
        (EGLBoolean(*)(EGLDisplay, void *, void *, EGLContext))dlsym(lib, "eglMakeCurrent");
    EGLDisplay d = NULL;
    if (getPlatformDisplay) d = getPlatformDisplay(0x31DD /* surfaceless */, NULL, NULL);
    if (!d) d = getDisplay(NULL);
    EGLint maj, min;
    if (!d || !init(d, &maj, &min)) { fprintf(stderr, "eglInitialize failed\n"); return -1; }
    bind(0x30A2);
    EGLint ca[] = { 0x3040, 0x8, 0x3033, 0, 0x3038 };           /* OPENGL_BIT, no surface type */
    EGLConfig cfg; EGLint nc = 0;
    if (!choose(d, ca, &cfg, 1, &nc) || nc < 1) {
        EGLint cb[] = { 0x3040, 0x8, 0x3038 };
        if (!choose(d, cb, &cfg, 1, &nc) || nc < 1) { fprintf(stderr, "no EGL config\n"); return -1; }
    }
    EGLint xa[] = { 0x3098, 3, 0x30FB, 3, 0x30FD, 1, 0x3038 };  /* 3.3 core */
    EGLContext cx = create(d, cfg, NULL, xa);
    if (!cx) { fprintf(stderr, "no GL 3.3 context\n"); return -1; }
    if (!current(d, NULL, NULL, cx)) { fprintf(stderr, "eglMakeCurrent failed\n"); return -1; }
    return 0;
}

static void *gp(const char *n) { return get_proc_egl(n); }

/* the script: "first-last:hexbuttons[:x:y],..." */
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
        if (k >= 3 && f >= fs && f < fe) { btn |= bb; if (k == 5) { *sx = x; *sy = y; } }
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

/* a PNG writer: stored deflate blocks, so no compression library is needed */
static uint32_t crc_table[256];
static uint32_t crc(uint32_t c, const unsigned char *p, size_t n) {
    if (!crc_table[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t v = i; for (int k = 0; k < 8; k++) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1; crc_table[i] = v; }
    c = ~c;
    while (n--) c = crc_table[(c ^ *p++) & 255] ^ (c >> 8);
    return ~c;
}
static void chunk(FILE *f, const char *type, const unsigned char *d, uint32_t n) {
    unsigned char h[8] = { (unsigned char)(n >> 24), (unsigned char)(n >> 16), (unsigned char)(n >> 8), (unsigned char)n, type[0], type[1], type[2], type[3] };
    fwrite(h, 1, 8, f);
    if (n) fwrite(d, 1, n, f);
    uint32_t c = crc(0, h + 4, 4);
    c = ~c; /* continue the CRC over the data */
    uint32_t v = c;
    const unsigned char *p = d;
    for (uint32_t i = 0; i < n; i++) v = crc_table[(v ^ p[i]) & 255] ^ (v >> 8);
    v = ~v;
    unsigned char t[4] = { (unsigned char)(v >> 24), (unsigned char)(v >> 16), (unsigned char)(v >> 8), (unsigned char)v };
    fwrite(t, 1, 4, f);
}
static void write_png(const char *path, const uint32_t *px, int w, int h) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    unsigned char ih[13] = { (unsigned char)(w >> 24), (unsigned char)(w >> 16), (unsigned char)(w >> 8), (unsigned char)w,
                             (unsigned char)(h >> 24), (unsigned char)(h >> 16), (unsigned char)(h >> 8), (unsigned char)h, 8, 2, 0, 0, 0 };
    chunk(f, "IHDR", ih, 13);
    size_t row = 1 + (size_t)w * 3, raw = row * (size_t)h;
    unsigned char *r = malloc(raw);
    for (int y = 0; y < h; y++) {
        r[y * row] = 0;
        for (int x = 0; x < w; x++) {
            uint32_t c = px[(size_t)y * (size_t)w + (size_t)x];
            r[y * row + 1 + (size_t)x * 3] = (unsigned char)(c >> 16); r[y * row + 2 + (size_t)x * 3] = (unsigned char)(c >> 8);
            r[y * row + 3 + (size_t)x * 3] = (unsigned char)c;
        }
    }
    size_t nb = (raw + 65534) / 65535, zn = 2 + raw + nb * 5 + 4;
    unsigned char *z = malloc(zn), *q = z;
    *q++ = 0x78; *q++ = 1;
    uint32_t s1 = 1, s2 = 0;
    for (size_t i = 0; i < raw; i++) { s1 = (s1 + r[i]) % 65521; s2 = (s2 + s1) % 65521; }
    for (size_t o = 0; o < raw; o += 65535) {
        size_t n = raw - o > 65535 ? 65535 : raw - o;
        *q++ = o + n >= raw; *q++ = (unsigned char)n; *q++ = (unsigned char)(n >> 8); *q++ = (unsigned char)~n; *q++ = (unsigned char)(~n >> 8);
        memcpy(q, r + o, n); q += n;
    }
    uint32_t ad = s2 << 16 | s1;
    *q++ = (unsigned char)(ad >> 24); *q++ = (unsigned char)(ad >> 16); *q++ = (unsigned char)(ad >> 8); *q++ = (unsigned char)ad;
    chunk(f, "IDAT", z, (uint32_t)(q - z));
    chunk(f, "IEND", NULL, 0);
    fclose(f);
    free(r); free(z);
}

static double compare_save(const char *dir, const char *tag, int f, const uint32_t *a, int aw, int ah, const uint32_t *b, int bw, int bh, double *bad_share) {
    int w = aw < bw ? aw : bw, h = ah < bh ? ah : bh;
    uint32_t *out = calloc((size_t)(aw + bw + w) * (size_t)(ah > bh ? ah : bh), 4);
    int ow = aw + bw + w, oh = ah > bh ? ah : bh;
    double err = 0; long bad = 0;
    for (int y = 0; y < ah; y++) for (int x = 0; x < aw; x++) out[(size_t)y * (size_t)ow + (size_t)x] = a[(size_t)y * (size_t)aw + (size_t)x];
    for (int y = 0; y < bh; y++) for (int x = 0; x < bw; x++) out[(size_t)y * (size_t)ow + (size_t)(aw + x)] = b[(size_t)y * (size_t)bw + (size_t)x];
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint32_t p = a[(size_t)y * (size_t)aw + (size_t)x], q = b[(size_t)y * (size_t)bw + (size_t)x];
            int dr = abs((int)((p >> 16) & 255) - (int)((q >> 16) & 255)), dg = abs((int)((p >> 8) & 255) - (int)((q >> 8) & 255)),
                db = abs((int)(p & 255) - (int)(q & 255));
            err += dr + dg + db;
            if (dr > 24 || dg > 24 || db > 24) bad++;
            int m = dr > dg ? dr : dg; if (db > m) m = db;
            m = m * 4 > 255 ? 255 : m * 4;
            out[(size_t)y * (size_t)ow + (size_t)(aw + bw + x)] = (uint32_t)(m << 16 | m << 8 | m);
        }
    char path[512];
    snprintf(path, sizeof path, "%s/%s_%05d.png", dir, tag, f);
    write_png(path, out, ow, oh);
    free(out);
    *bad_share = 100.0 * (double)bad / (double)(w * h);
    return 100.0 - 100.0 * err / (3.0 * 255.0 * (double)(w * h));
}

static void timing(const char *rom, const char *so, int frames, const char *scr) {
    char err[256];
    for (int hle = 0; hle < 2; hle++)
        for (int mode = 0; mode < 3; mode += 2) {
            if (mode == 2 && (!so || !strcmp(so, "-"))) continue;
            s64_core *c = s64_open(rom, err, sizeof err);
            if (mode == 2 && s64_rec_load(c, so, err, sizeof err) < 0) { puts(err); return; }
            if (mode == 2) s64_rec_hooks(c, 1);
            s64_rec_mode(c, mode);
            if (hle && s64_hle_enable(c, gp, 1, err, sizeof err) < 0) { printf("hle: %s\n", err); return; }
            double t = now();
            for (int i = 0; i < frames; i++) frame(c, scr, i);
            t = now() - t;
            printf("%-12s %-10s %7.1f fps over %d frames\n", mode == 2 ? "recompiled" : "interpreter", hle ? "GPU path" : "RSP + RDP", frames / t, frames);
            s64_close(c);
        }
}

int main(int argc, char **argv) {
    if (argc < 5) { fprintf(stderr, "usage: hle_test rom translation.so|- frames \"f1,f2,..\"|fps [threshold] [script] [outdir]\n"); return 2; }
    const char *rom = argv[1], *so = argv[2], *list = argv[4];
    int frames = atoi(argv[3]);
    double thr = argc > 5 ? atof(argv[5]) : 95.0;
    const char *scr = argc > 6 && argv[6][0] ? argv[6] : default_script();
    const char *dir = argc > 7 ? argv[7] : "/tmp/hle-out";
    const char *tag = getenv("HLE_TAG") ? getenv("HLE_TAG") : "zle";
    char err[512];
    if (make_context() < 0) return 2;
    if (!strcmp(list, "fps")) { timing(rom, so, frames, scr); return 0; }
    s64_core *a = s64_open(rom, err, sizeof err), *b = s64_open(rom, err, sizeof err);
    if (!a || !b) { puts(err); return 2; }
    int use_so = so && strcmp(so, "-");
    if (use_so) {
        if (s64_rec_load(a, so, err, sizeof err) < 0 || s64_rec_load(b, so, err, sizeof err) < 0) { puts(err); return 2; }
        s64_rec_hooks(a, 1); s64_rec_hooks(b, 1);
        s64_rec_mode(a, 2); s64_rec_mode(b, 2);
    }
    if (getenv("HLE_WS")) { s64_widescreen(a, 1); s64_widescreen(b, 1); }   /* 16:9 view, see s64_widescreen */
    if (getenv("HLE_SRA")) {          /* a save file (.sra/.eep/.fla) loaded into both consoles */
        FILE *sf = fopen(getenv("HLE_SRA"), "rb");
        if (!sf) { printf("no save %s\n", getenv("HLE_SRA")); return 2; }
        static uint8_t sv[1 << 17];
        size_t sn = fread(sv, 1, sizeof sv, sf);
        fclose(sf);
        if (s64_save_put(a, sv, (uint32_t)sn) < 0 || s64_save_put(b, sv, (uint32_t)sn) < 0) { puts("save size mismatch"); return 2; }
    }
    int scale = getenv("HLE_SCALE") ? atoi(getenv("HLE_SCALE")) : 1;
    if (!getenv("HLE_OFF") && s64_hle_enable(b, gp, scale, err, sizeof err) < 0) { printf("GPU path unavailable: %s\n", err); return 2; }
    /* HLE_INTERP=1: in-between pictures on (s64_hle_set_interpolation). The VI is asked for its
       picture after every frame, as a player would, so the frame-buffer addresses and the game's
       frame period are learned. HLE_SEQ=f1,f2,..: from each of those frames, the next 8 pictures
       the VI would show are saved as <tag>_seq_<f>_<k>.png, marked mid (in-between) or real. */
    if (getenv("HLE_MSAA")) printf("msaa %d\n", s64_hle_set_msaa(b, atoi(getenv("HLE_MSAA"))));
    int interp = getenv("HLE_INTERP") ? atoi(getenv("HLE_INTERP")) : 0;
    if (interp && s64_hle_set_interpolation(b, 1) < 0) { puts("no interpolation"); return 2; }
    void (*glBindTex)(unsigned, unsigned) = (void (*)(unsigned, unsigned))gp("glBindTexture");
    void (*glGetTex)(unsigned, int, unsigned, unsigned, void *) = (void (*)(unsigned, int, unsigned, unsigned, void *))gp("glGetTexImage");
    const char *seq = getenv("HLE_SEQ");
    int seq_from = -1;
    uint64_t last_mid = 0;
    int fails = 0, shots = 0;
    double sum = 0;
    const char *lp = list;
    int next = atoi(lp);
    /* HLE_SAVE=prefix HLE_SAVE_AT=frame writes both consoles' states (prefix.a, prefix.b) after that
       frame; HLE_LOAD=prefix HLE_START=frame resumes from them, so a late frame needs no replay. */
    int start = 0;
    if (getenv("HLE_LOAD") && getenv("HLE_START")) {
        for (int k = 0; k < 2; k++) {
            char sp[512]; snprintf(sp, sizeof sp, "%s.%c", getenv("HLE_LOAD"), k ? 'b' : 'a');
            FILE *sf = fopen(sp, "rb");
            if (!sf) { printf("no state %s\n", sp); return 2; }
            fseek(sf, 0, SEEK_END); long sn = ftell(sf); fseek(sf, 0, SEEK_SET);
            void *sb = malloc((size_t)sn);
            if (fread(sb, 1, (size_t)sn, sf) != (size_t)sn || s64_state_load(k ? b : a, sb, (size_t)sn) < 0) { printf("state load failed\n"); return 2; }
            free(sb); fclose(sf);
        }
        start = atoi(getenv("HLE_START"));
    }
    for (int f = start; f < frames; f++) {
        frame(a, scr, f);
        frame(b, scr, f);
        if (interp) {
            uint32_t tex = 0; int tw, th, sw, sh;
            int direct = s64_hle_scanout(b, &tex, &tw, &th, &sw, &sh);
            uint64_t st13[13]; s64_hle_stats(b, st13, 13);
            int mid = st13[11] != last_mid;
            last_mid = st13[11];
            if (seq) {
                for (const char *q = seq; q && *q; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL)
                    if (atoi(q) == f + 1) seq_from = f + 1;
                int k = f + 1 - seq_from;
                if (seq_from >= 0 && k >= 0 && k < 8 && direct == 1 && tex) {
                    uint32_t *all = malloc((size_t)tw * (size_t)th * 4), *out = malloc((size_t)sw * (size_t)sh * 4);
                    glBindTex(0x0DE1, tex);
                    glGetTex(0x0DE1, 0, 0x1908, 0x1401, all);
                    for (int y = 0; y < sh; y++)
                        for (int x = 0; x < sw; x++) {
                            uint32_t c = all[(size_t)y * (size_t)tw + (size_t)x];
                            out[(size_t)y * (size_t)sw + (size_t)x] = 0xFF000000u | (c & 255) << 16 | (c & 0xFF00) | ((c >> 16) & 255);
                        }
                    char sp[512]; snprintf(sp, sizeof sp, "%s/%s_seq_%05d_%d_%s.png", dir, tag, seq_from, k, mid ? "mid" : "real");
                    write_png(sp, out, sw, sh);
                    free(all); free(out);
                    printf("frame %5d: seq %d %s\n", f + 1, k, mid ? "mid" : "real");
                }
            }
        }
        if (getenv("HLE_SAVE") && getenv("HLE_SAVE_AT") && f + 1 == atoi(getenv("HLE_SAVE_AT"))) {
            for (int k = 0; k < 2; k++) {
                s64_core *c = k ? b : a;
                size_t sn = s64_state_get(c, NULL, 0);
                uint8_t *sb = malloc(sn);
                char sp[512]; snprintf(sp, sizeof sp, "%s.%c", getenv("HLE_SAVE"), k ? 'b' : 'a');
                FILE *sf = fopen(sp, "wb");
                if (sb && sf && s64_state_get(c, sb, sn) == sn) fwrite(sb, 1, sn, sf);
                if (sf) fclose(sf);
                free(sb);
            }
        }
        if (s64_halt_reason(a) || s64_halt_reason(b)) { printf("halt at frame %d: %s / %s\n", f, s64_halt_reason(a) ? s64_halt_reason(a) : "-", s64_halt_reason(b) ? s64_halt_reason(b) : "-"); fails++; break; }
        if (f + 1 == next) {
            int aw, ah, bw, bh;
            const uint32_t *pa = s64_screen(a, &aw, &ah), *pb = s64_screen(b, &bw, &bh);
            double bad;
            /* HLE_SCAN=1: compare the GPU's own picture at the render scale (box-filtered down to the
               RSP + RDP picture's size) instead of the console's native copy of it */
            uint32_t *boxed = NULL;
            if (getenv("HLE_SCAN")) {
                size_t cap = (size_t)640 * 240 * (size_t)scale * (size_t)scale;
                uint32_t *big = malloc(cap * 4);
                int sw = 0, sh = 0;
                if (big && s64_hle_read_scan(b, big, cap, &sw, &sh) && sw > 0 && sh > 0) {
                    boxed = malloc((size_t)aw * (size_t)ah * 4);
                    for (int y = 0; y < ah; y++)
                        for (int x = 0; x < aw; x++) {
                            int x0 = x * sw / aw, x1 = (x + 1) * sw / aw, y0 = y * sh / ah, y1 = (y + 1) * sh / ah;
                            if (x1 <= x0) x1 = x0 + 1;
                            if (y1 <= y0) y1 = y0 + 1;
                            unsigned long r = 0, gg = 0, bb = 0, k = 0;
                            for (int yy = y0; yy < y1; yy++)
                                for (int xx = x0; xx < x1; xx++) {
                                    uint32_t c = big[(size_t)yy * (size_t)sw + (size_t)xx];
                                    r += c & 255; gg += (c >> 8) & 255; bb += (c >> 16) & 255; k++;
                                }
                            /* the compare reads 0xAARRGGBB */
                            boxed[(size_t)y * (size_t)aw + (size_t)x] = (uint32_t)(0xFF000000u | (r / k) << 16 | (gg / k) << 8 | (bb / k));
                        }
                    pb = boxed; bw = aw; bh = ah;
                    char sp[512];
                    snprintf(sp, sizeof sp, "%s/%s_full_%05d.png", dir, tag, f + 1);
                    uint32_t *flat = malloc((size_t)sw * (size_t)sh * 4);
                    for (int i = 0; i < sw * sh; i++) { uint32_t c = big[i]; flat[i] = 0xFF000000u | (c & 255) << 16 | (c & 0xFF00) | ((c >> 16) & 255); }
                    write_png(sp, flat, sw, sh);
                    free(flat);
                } else printf("frame %5d: no scan picture from the GPU\n", f + 1);
                free(big);
            }
            double sim = compare_save(dir, tag, f + 1, pa, aw, ah, pb, bw, bh, &bad);
            free(boxed);
            uint64_t st[8]; s64_hle_stats(b, st, 8);
            if (getenv("HLE_RDDUMP")) {        /* both consoles' RDRAM, for comparing images in memory */
                for (int k = 0; k < 2; k++) {
                    char dp[512]; snprintf(dp, sizeof dp, "%s_%05d.%c", getenv("HLE_RDDUMP"), f + 1, k ? 'b' : 'a');
                    FILE *df = fopen(dp, "wb");
                    if (df) { fwrite(((n64 *)s64_debug_n64(k ? b : a))->rdram, 1, RDRAM_SIZE, df); fclose(df); }
                }
            }
            if (getenv("HLE_HASH")) {
                /* the whole console's state, hashed: must not depend on the render scale */
                size_t n = s64_state_get(b, NULL, 0);
                uint8_t *buf = malloc(n);
                uint64_t h = 1469598103934665603ull;
                if (buf && s64_state_get(b, buf, n) == n) for (size_t i = 0; i < n; i++) h = (h ^ buf[i]) * 1099511628211ull;
                printf("frame %5d: state hash %016llx  tasks %llu tris %llu\n", f + 1, (unsigned long long)h, (unsigned long long)st[0], (unsigned long long)st[1]);
                if (buf && getenv("HLE_DUMP")) {
                    char dp[512]; snprintf(dp, sizeof dp, "%s_%05d.bin", getenv("HLE_DUMP"), f + 1);
                    FILE *df = fopen(dp, "wb"); if (df) { fwrite(buf, 1, n, df); fclose(df); }
                }
                if (buf && getenv("HLE_ABDIFF")) {      /* how far the software and GPU consoles' states differ */
                    size_t na = s64_state_get(a, NULL, 0);
                    uint8_t *ba = malloc(na);
                    if (ba && na == n && s64_state_get(a, ba, na) == na) {
                        size_t nd = 0, first = (size_t)-1;
                        for (size_t i = 0; i < n; i++) if (ba[i] != buf[i]) { if (first == (size_t)-1) first = i; nd++; }
                        printf("frame %5d: a vs b: %zu bytes differ, first at 0x%zx\n", f + 1, nd, first);
                        if (getenv("HLE_DUMPA")) { FILE *df = fopen(getenv("HLE_DUMPA"), "wb"); if (df) { fwrite(ba, 1, na, df); fclose(df); } }
                        if (getenv("HLE_ABRANGES")) {
                            size_t rs = 0, re = 0; int cnt = 0;
                            for (size_t i = 0; i < n && cnt < 80; i++) if (ba[i] != buf[i]) {
                                if (re && i < re + 64) re = i + 1;
                                else { if (re) { printf("  diff 0x%zx +%zu\n", rs, re - rs); cnt++; } rs = i; re = i + 1; }
                            }
                            if (re && cnt < 80) printf("  diff 0x%zx +%zu\n", rs, re - rs);
                        }
                    }
                    free(ba);
                }
                free(buf);
            }
            printf("frame %5d: similarity %6.2f%%  (%.1f%% of pixels off by more than 24)  %s   [gpu tasks %llu, tris %llu, unknown cmds %llu]\n", f + 1, sim, bad, sim >= thr ? "ok" : "FAIL",
                   (unsigned long long)st[0], (unsigned long long)st[1], (unsigned long long)st[7]);
            if (interp) {
                uint64_t st13[13]; s64_hle_stats(b, st13, 13);
                printf("frame %5d: interp loads %llu matched %llu (%.1f%%) cuts %llu, shown mid %llu real %llu\n", f + 1,
                       (unsigned long long)st13[8], (unsigned long long)st13[9], st13[8] ? 100.0 * (double)st13[9] / (double)st13[8] : 0.0,
                       (unsigned long long)st13[10], (unsigned long long)st13[11], (unsigned long long)st13[12]);
            }
            if (sim < thr) fails++;
            sum += sim; shots++;
            lp = strchr(lp, ',');
            next = lp ? atoi(++lp) : -1;
        }
    }
    if (shots) printf("%d frames compared, mean similarity %.2f%%, %d below %.0f%%\n", shots, sum / shots, fails, thr);
    s64_close(a); s64_close(b);
    return fails ? 1 : 0;
}
