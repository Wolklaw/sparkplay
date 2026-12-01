/* Starts a 3DS game on our core with no screen and runs it for a number of frames,
 * printing the kernel's log: which system calls and services the game reached and
 * where it stopped.
 *
 *   build/n3ds_boot game.3ds [frames] [-t] [-s prefix] [-k frame:buttons]... [-T frame:x,y]... [-S frame]...
 *                   [-P save.bin] [-W sound.wav] [-X frame:state.bin]... [-L state.bin]
 *
 * -t logs every system call and request; -s writes both screens at the end to
 * prefix-top.png and prefix-bottom.png; -k holds buttons for 10 frames from the
 * given frame, for example -k 600:start or -k 900:a+up (also zl, zr and the C-stick:
 * cright, cleft, cup, cdown, and the Circle Pad: sright, sleft, sup, sdown); -T touches the bottom
 * screen for 10 frames (or as many as given after a third colon), for example
 * -T 900:160,120 or -T 900:160,120:2; -S frame also writes the
 * screens at that frame, to prefix-frame-top.png and prefix-frame-bottom.png;
 * -P loads the game's saves from a file (if it exists) and writes them back at the end;
 * -W writes what the game played to a WAV file; -X saves a state after the given frame;
 * -L starts from a saved state (frame numbers in the other options stay the game's own,
 * so a run from a state made at frame 1000 goes on at 1000).
 *
 * Exits 0 if it ran every frame, 1 if the game halted. */
#define _FILE_OFFSET_BITS 64
#include "n3ds/n3ds.h"
#include "n3ds/pica.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int read_file(void *user, u64 off, void *buf, u32 len) {
    FILE *f = user;
    if (fseeko(f, (off_t)off, SEEK_SET)) return -1;
    return fread(buf, 1, len, f) == len ? 0 : -1;
}

/* A 16-bit stereo WAV whose sizes are filled in at the end */
static void wav_header(FILE *f, u32 frames) {
    u32 data = frames * 4, rate = N3DS_AUDIO_RATE, bytes = rate * 4;
    u8 h[44];
    memcpy(h, "RIFF", 4);
    u32 riff = 36 + data;
    memcpy(h + 4, &riff, 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    u32 fmt = 16;
    u16 pcm = 1, ch = 2, align = 4, bits = 16;
    memcpy(h + 16, &fmt, 4);
    memcpy(h + 20, &pcm, 2);
    memcpy(h + 22, &ch, 2);
    memcpy(h + 24, &rate, 4);
    memcpy(h + 28, &bytes, 4);
    memcpy(h + 32, &align, 2);
    memcpy(h + 34, &bits, 2);
    memcpy(h + 36, "data", 4);
    memcpy(h + 40, &data, 4);
    fseek(f, 0, SEEK_SET);
    fwrite(h, 1, sizeof h, f);
}

static n3ds *g_s;

/* The local wall clock as milliseconds since 1970-01-01 00:00, without timegm or
 * tm_gmtoff (Windows has neither): days from the civil date, then the time of day. */
/* The system font games ask for; the default is used when present, -F must work */
#define DEFAULT_FONT "core/n3ds/font/sparkfont.bcfnt"

static int load_font(n3ds *s, const char *path, int required) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        if (!required) return 0;
        perror(path);
        return 1;
    }
    u8 *buf = NULL;
    long n = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
    int bad = n <= 0 || n > 0x1000000 || fseek(f, 0, SEEK_SET) || !(buf = malloc((size_t)n)) ||
              fread(buf, 1, (size_t)n, f) != (size_t)n || n3ds_set_shared_font(s, buf, (u32)n);
    free(buf);
    fclose(f);
    if (bad) fprintf(stderr, "%s: not a font the core can use\n", path);
    return bad;
}

/* -Y titleid:file: a system data title (decrypted .app or bare RomFS) dumped from a console */
static int load_sysdata(n3ds *s, const char *arg) {
    char *end;
    unsigned long long tid = strtoull(arg, &end, 16);
    if (*end != ':') {
        fprintf(stderr, "-Y wants titleid:file\n");
        return 1;
    }
    FILE *f = fopen(end + 1, "rb");
    if (!f) {
        perror(end + 1);
        return 1;
    }
    u8 *buf = NULL;
    long n = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
    int bad = n <= 0 || n > 0x10000000 || fseek(f, 0, SEEK_SET) || !(buf = malloc((size_t)n)) ||
              fread(buf, 1, (size_t)n, f) != (size_t)n || n3ds_set_system_archive(s, tid, buf, (u32)n);
    free(buf);
    fclose(f);
    if (bad) fprintf(stderr, "%s: not a decrypted NCCH or RomFS the core can use\n", end + 1);
    return bad;
}

static s64 local_ms(void) {
    time_t now = time(NULL);
    struct tm *lt = localtime(&now);
    if (!lt) return (s64)now * 1000;
    s64 y = lt->tm_year + 1900, m = lt->tm_mon + 1, d = lt->tm_mday;
    y -= m <= 2;
    s64 era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    s64 doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    s64 days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    return ((days * 24 + lt->tm_hour) * 60 + lt->tm_min) * 60000 + (s64)lt->tm_sec * 1000;
}

/* ───────────── a small PNG writer (stored deflate blocks, no compression) ───────────── */

static u32 crc_table[256];

static u32 crc(u32 c, const u8 *p, size_t n) {
    if (!crc_table[1])
        for (u32 i = 0; i < 256; i++) {
            u32 v = i;
            for (int k = 0; k < 8; k++) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            crc_table[i] = v;
        }
    c = ~c;
    while (n--) c = crc_table[(c ^ *p++) & 0xFF] ^ (c >> 8);
    return ~c;
}

static void be32(u8 *p, u32 v) { p[0] = (u8)(v >> 24), p[1] = (u8)(v >> 16), p[2] = (u8)(v >> 8), p[3] = (u8)v; }

static void chunk(FILE *f, const char *type, const u8 *data, u32 len) {
    u8 h[8];
    be32(h, len);
    memcpy(h + 4, type, 4);
    fwrite(h, 1, 8, f);
    if (len) fwrite(data, 1, len, f);
    u32 c = crc(crc(0, (const u8 *)type, 4), data, len);
    be32(h, c);
    fwrite(h, 1, 4, f);
}

static int write_png(const char *path, const u8 *rgb, u32 w, u32 h) {
    u32 row = w * 3 + 1, raw = row * h;
    u32 blocks = (raw + 65534) / 65535;
    u32 zlen = 2 + blocks * 5 + raw + 4;
    u8 *z = malloc(zlen), *img = malloc(raw);
    if (!z || !img) { free(z); free(img); return -1; }
    for (u32 y = 0; y < h; y++) {
        img[y * row] = 0;
        memcpy(img + y * row + 1, rgb + (size_t)y * w * 3, w * 3);
    }
    u32 o = 0, a = 1, b = 0;
    z[o++] = 0x78, z[o++] = 0x01;
    for (u32 i = 0; i < raw; i += 65535) {
        u32 n = raw - i < 65535 ? raw - i : 65535;
        z[o++] = i + n == raw;
        z[o++] = (u8)n, z[o++] = (u8)(n >> 8), z[o++] = (u8)~n, z[o++] = (u8)(~n >> 8);
        memcpy(z + o, img + i, n);
        o += n;
    }
    for (u32 i = 0; i < raw; i++) a = (a + img[i]) % 65521, b = (b + a) % 65521;
    be32(z + o, b << 16 | a);
    o += 4;
    FILE *f = fopen(path, "wb");
    if (!f) { free(z); free(img); return -1; }
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    u8 ihdr[13];
    be32(ihdr, w), be32(ihdr + 4, h);
    ihdr[8] = 8, ihdr[9] = 2, ihdr[10] = ihdr[11] = ihdr[12] = 0;
    chunk(f, "IHDR", ihdr, 13);
    chunk(f, "IDAT", z, o);
    chunk(f, "IEND", NULL, 0);
    fclose(f);
    free(z);
    free(img);
    return 0;
}

static void save_screens(n3ds *s, const char *prefix) {
    static u8 rgb[400 * 240 * 3];
    static const char *name[2] = {"top", "bottom"};
    for (int scr = 0; scr < 2; scr++) {
        char path[1024];
        snprintf(path, sizeof path, "%s-%s.png", prefix, name[scr]);
        if (!n3ds_screen(s, scr, rgb)) {
            printf("%s screen: nothing shown\n", name[scr]);
            continue;
        }
        if (write_png(path, rgb, scr ? 320 : 400, 240)) perror(path);
        else printf("%s screen: %s\n", name[scr], path);
    }
}

/* Bit k is key_names[k]; zl and zr are the New 3DS's, cright..cdown push its C-stick
 * and sright..sdown the Circle Pad */
static const char *key_names[] = {"a", "b", "select", "start", "right", "left", "up", "down",
                                   "r", "l", "x", "y", "", "", "zl", "zr", "", "", "", "",
                                   "", "", "", "", "cright", "cleft", "cup", "cdown",
                                   "sright", "sleft", "sup", "sdown"};
#define STICK_KEYS (0xFFu << 24)

/* "a+up" -> N3DS_KEY_A | N3DS_KEY_UP, or 0 if a name is unknown */
static u32 parse_keys(const char *p) {
    u32 keys = 0;
    while (*p) {
        size_t n = strcspn(p, "+");
        u32 bit = 0;
        for (u32 k = 0; k < sizeof key_names / sizeof *key_names; k++)
            if (n && strlen(key_names[k]) == n && !strncmp(p, key_names[k], n)) bit = 1u << k;
        if (!bit) return 0;
        keys |= bit;
        p += n;
        if (*p) p++;
    }
    return keys;
}

static void print_line(void *user, const char *line) {
    printf("[%6llu] %s\n", (unsigned long long)g_s->frames, line);
}

int main(int argc, char **argv) {
    const char *path = NULL;
    long frames = 60;
    int trace = 0;
    const char *shot = NULL;
    const char *font = NULL;
    const char *savefile = NULL;
    const char *wavfile = NULL;
    const char *statefile = NULL;
    long state_at[8];
    const char *state_to[8];
    int nstate = 0;
    const char *sysdata[4];
    int nsysdata = 0;
    enum { MAX_DUMPS = 8, MAX_EVENTS = 512 };
    u32 dump_at[MAX_DUMPS], dump_len[MAX_DUMPS];
    int ndump = 0;
    static long press_at[MAX_EVENTS], touch_at[MAX_EVENTS], shot_at[MAX_EVENTS];
    static u32 press_keys[MAX_EVENTS];
    static int touch_x[MAX_EVENTS], touch_y[MAX_EVENTS], touch_len[MAX_EVENTS];
    int npress = 0, ntouch = 0, nshot = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-t")) trace = 1;
        else if (!strcmp(argv[i], "-s") && i + 1 < argc) shot = argv[++i];
        else if (!strcmp(argv[i], "-F") && i + 1 < argc) font = argv[++i];
        else if (!strcmp(argv[i], "-P") && i + 1 < argc) savefile = argv[++i];
        else if (!strcmp(argv[i], "-W") && i + 1 < argc) wavfile = argv[++i];
        else if (!strcmp(argv[i], "-L") && i + 1 < argc) statefile = argv[++i];
        else if (!strcmp(argv[i], "-X") && i + 1 < argc && nstate < 8) {
            char *colon;
            state_at[nstate] = strtol(argv[++i], &colon, 0);
            if (*colon != ':' || !colon[1]) {
                fprintf(stderr, "-X wants frame:file\n");
                return 2;
            }
            state_to[nstate++] = colon + 1;
        }
        else if (!strcmp(argv[i], "-Y") && i + 1 < argc && nsysdata < 4) sysdata[nsysdata++] = argv[++i];
        else if ((!strcmp(argv[i], "-m") && ndump == MAX_DUMPS) || (!strcmp(argv[i], "-k") && npress == MAX_EVENTS) ||
                 (!strcmp(argv[i], "-T") && ntouch == MAX_EVENTS) || (!strcmp(argv[i], "-S") && nshot == MAX_EVENTS)) {
            fprintf(stderr, "too many %s options\n", argv[i]);
            return 2;
        }
        else if (!strcmp(argv[i], "-m") && i + 1 < argc) {
            /* -m address:length: print that memory at the end */
            char *end;
            dump_at[ndump] = (u32)strtoul(argv[++i], &end, 16);
            dump_len[ndump++] = *end == ':' ? (u32)strtoul(end + 1, NULL, 16) : 0x40;
        }
        else if (!strcmp(argv[i], "-k") && i + 1 < argc) {
            char *end;
            press_at[npress] = strtol(argv[++i], &end, 0);
            press_keys[npress] = *end == ':' ? parse_keys(end + 1) : 0;
            if (!press_keys[npress]) {
                fprintf(stderr, "-k wants frame:buttons, buttons from a b select start right left up down r l x y zl zr cright cleft cup cdown sright sleft sup sdown\n");
                return 2;
            }
            npress++;
        }
        else if (!strcmp(argv[i], "-T") && i + 1 < argc) {
            touch_len[ntouch] = 10;
            if (sscanf(argv[++i], "%ld:%d,%d:%d", &touch_at[ntouch], &touch_x[ntouch], &touch_y[ntouch],
                       &touch_len[ntouch]) < 3 || touch_len[ntouch] < 1 || touch_x[ntouch] < 0 || touch_x[ntouch] >= 320 || touch_y[ntouch] < 0 || touch_y[ntouch] >= 240) {
                fprintf(stderr, "-T wants frame:x,y[:frames] inside the 320x240 bottom screen\n");
                return 2;
            }
            ntouch++;
        }
        else if (!strcmp(argv[i], "-S") && i + 1 < argc) shot_at[nshot++] = strtol(argv[++i], NULL, 0);
        else if (argv[i][0] == '-') {
            fprintf(stderr, "unknown option or missing value: %s\n", argv[i]);
            return 2;
        }
        else if (!path) path = argv[i];
        else frames = strtol(argv[i], NULL, 0);
    }
    if (!path) {
        fprintf(stderr, "usage: n3ds_boot game.3ds [frames] [-t] [-s prefix] [-F font.bcfnt] [-P save] [-W sound.wav] [-X frame:state]... [-L state] [-Y titleid:file]... [-m hexaddr:hexlen]... [-k frame:buttons]... [-T frame:x,y]... [-S frame]...\n");
        return 2;
    }
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return 2; }
    fseeko(f, 0, SEEK_END);
    u64 size = (u64)ftello(f);

    char err[256];
    n3ds *s = n3ds_create(read_file, f, size, err, sizeof err, local_ms());
    if (!s) {
        printf("error: %s\n", err);
        fclose(f);
        return 1;
    }
    int bad_sys = 0;
    for (int i = 0; i < nsysdata; i++) bad_sys |= load_sysdata(s, sysdata[i]);
    if (bad_sys || load_font(s, font ? font : DEFAULT_FONT, font != NULL)) {
        n3ds_destroy(s);
        fclose(f);
        return 2;
    }
    if (savefile) {
        FILE *sf = fopen(savefile, "rb");
        if (sf) {
            fseeko(sf, 0, SEEK_END);
            long n = (long)ftello(sf);
            fseeko(sf, 0, SEEK_SET);
            void *blob = n > 0 ? malloc((size_t)n) : NULL;
            int ok = blob && fread(blob, 1, (size_t)n, sf) == (size_t)n && !n3ds_save_set(s, blob, (u32)n);
            printf("saves: %s %s\n", ok ? "loaded" : "could not load", savefile);
            free(blob);
            fclose(sf);
        }
    }
    long first = 0;
    if (statefile) {
        FILE *sf = fopen(statefile, "rb");
        void *blob = NULL;
        long n = 0;
        if (sf) {
            fseeko(sf, 0, SEEK_END);
            n = (long)ftello(sf);
            fseeko(sf, 0, SEEK_SET);
            blob = n > 0 ? malloc((size_t)n) : NULL;
            if (blob && fread(blob, 1, (size_t)n, sf) != (size_t)n) n = 0;
            fclose(sf);
        }
        struct timespec la, lb;
        clock_gettime(CLOCK_MONOTONIC, &la);
        int rc = blob && n ? n3ds_state_load(s, blob, (size_t)n, 1) : -1;
        clock_gettime(CLOCK_MONOTONIC, &lb);
        free(blob);
        if (rc) {
            printf("state: could not load %s (%d)\n", statefile, rc);
            n3ds_destroy(s);
            fclose(f);
            return 2;
        }
        first = (long)s->frames;
        printf("state: loaded %s (%ld bytes, frame %ld) in %.1f ms\n", statefile, n, first,
               (double)(lb.tv_sec - la.tv_sec) * 1e3 + (double)(lb.tv_nsec - la.tv_nsec) / 1e6);
    }
    g_s = s;
    s->log = print_line;
    s->trace = trace;
    printf("%s \"%s\": entry %08x, priority %u, linear heap at %08x\n", s->title.product_code,
           s->title.title, s->title.text.addr, s->title.priority, s->linear_base);

    struct timespec a, b;
    FILE *wav = wavfile ? fopen(wavfile, "wb") : NULL;
    if (wavfile && !wav) fprintf(stderr, "can't write %s\n", wavfile);
    if (wav) wav_header(wav, 0);
    u32 wav_frames = 0;
    u64 loud = 0;
    clock_gettime(CLOCK_MONOTONIC, &a);
    for (long i = first; i < frames && !s->halted; i++) {
        u32 keys = 0;
        for (int k = 0; k < npress; k++)
            if (i >= press_at[k] && i < press_at[k] + 10) keys |= press_keys[k];
        s->hid.buttons = keys & ~STICK_KEYS;
        s->hid.cstick_x = (s16)(keys & 1u << 24 ? 156 : keys & 1u << 25 ? -156 : 0);
        s->hid.cstick_y = (s16)(keys & 1u << 26 ? 156 : keys & 1u << 27 ? -156 : 0);
        s->hid.circle_x = (s16)(keys & 1u << 28 ? 156 : keys & 1u << 29 ? -156 : 0);
        s->hid.circle_y = (s16)(keys & 1u << 30 ? 156 : keys & 1u << 31 ? -156 : 0);
        s->hid.touching = 0;
        for (int k = 0; k < ntouch; k++)
            if (i >= touch_at[k] && i < touch_at[k] + touch_len[k])
                s->hid.touching = 1, s->hid.touch_x = (u16)touch_x[k], s->hid.touch_y = (u16)touch_y[k];
        n3ds_run_frame(s);
        s16 pcm[4096 * 2];
        size_t got;
        while ((got = n3ds_audio(s, pcm, 4096)) > 0) {
            for (size_t k = 0; k < got * 2; k++) loud += pcm[k] > 256 || pcm[k] < -256;
            if (wav) fwrite(pcm, 4, got, wav);
            wav_frames += (u32)got;
        }
        for (int k = 0; k < nshot && shot; k++)
            if (shot_at[k] == i + 1) {
                char pre[1024];
                snprintf(pre, sizeof pre, "%s-%ld", shot, i + 1);
                save_screens(s, pre);
            }
        for (int k = 0; k < nstate; k++)
            if (state_at[k] == i + 1) {
                struct timespec sa, sb;
                clock_gettime(CLOCK_MONOTONIC, &sa);
                size_t n = 0;
                void *blob = n3ds_state_get(s, &n);
                clock_gettime(CLOCK_MONOTONIC, &sb);
                FILE *sf = blob ? fopen(state_to[k], "wb") : NULL;
                int ok = sf && fwrite(blob, 1, n, sf) == n;
                if (sf) fclose(sf);
                printf("state: %s %s (%zu bytes) in %.1f ms\n", ok ? "wrote" : "could not write",
                       state_to[k], n,
                       (double)(sb.tv_sec - sa.tv_sec) * 1e3 + (double)(sb.tv_nsec - sa.tv_nsec) / 1e6);
                n3ds_state_free(blob);
            }
    }
    clock_gettime(CLOCK_MONOTONIC, &b);
    double secs = (double)(b.tv_sec - a.tv_sec) + (double)(b.tv_nsec - a.tv_nsec) / 1e9;

    int threads = 0;
    for (int i = 0; i < N3DS_MAX_THREADS; i++)
        if (s->threads[i].state != TH_FREE && s->threads[i].state != TH_DEAD) threads++;
    printf("%llu frames, %llu instructions, %.0f%% idle, %d threads, %u KB committed, %.2f s\n",
           (unsigned long long)s->frames, (unsigned long long)s->cpu.ticks,
           100.0 * (double)s->idle / (double)(n3ds_now(s) ? n3ds_now(s) : 1), threads,
           s->app_used / 1024, secs);
    printf("gpu: %llu draws, %llu triangles\n", (unsigned long long)s->pica->draws,
           (unsigned long long)s->pica->triangles);
    for (int scr = 0; scr < 2; scr++) {
        const u32 *fb = s->gsp.fb[scr];
        printf("%s framebuffer: %08x, stride %u, format %u\n", scr ? "bottom" : "top", fb[1],
               fb[3], fb[4] & 7);
    }
    printf("audio: %u samples, %.1f s, %llu loud\n", wav_frames, wav_frames / (double)N3DS_AUDIO_RATE,
           (unsigned long long)loud);
    if (wav) {
        wav_header(wav, wav_frames);
        fclose(wav);
    }
    if (shot) save_screens(s, shot);
    for (int i = 0; i < N3DS_MAX_THREADS; i++) {
        n3ds_thread *t = &s->threads[i];
        static const char *st[] = {"free", "ready", "wait", "arbiter", "sleep", "dead"};
        if (t->state == TH_FREE) continue;
        u32 pc = i == s->cur ? s->cpu.pc : t->ctx.pc;
        u32 lr = i == s->cur ? s->cpu.r[14] : t->ctx.r[14];
        u32 sp = i == s->cur ? s->cpu.r[13] : t->ctx.r[13];
        const u32 *r = i == s->cur ? s->cpu.r : t->ctx.r;
        printf("  thread %u prio %d core %d %s pc %08x lr %08x sp %08x r0-r3 %08x %08x %08x %08x\n",
               t->id, t->prio, t->core, st[t->state], pc, lr, sp, r[0], r[1], r[2], r[3]);
        if (t->state == TH_WAIT_SYNC && t->nwait) {   /* what it waits on: kind and object number */
            static const char *ko[] = {"free", "process", "thread", "event", "mutex", "semaphore",
                                       "timer", "arbiter", "shmem", "session", "reslimit"};
            printf("    waits on");
            for (int k = 0; k < t->nwait && k < 8; k++) {
                const n3ds_obj *o = &s->objs[t->wait[k]];
                printf(" %s#%u", o->type < sizeof ko / sizeof ko[0] ? ko[o->type] : "?", t->wait[k]);
            }
            printf("\n");
        }
    }
    for (int d = 0; d < ndump; d++) {
        for (u32 off = 0; off < dump_len[d]; off += 16) {
            u8 line[16];
            u32 n = mem_copy_in(s, line, dump_at[d] + off, 16);
            printf("%08x:", dump_at[d] + off);
            for (u32 k = 0; k < n; k++) printf(" %02x", line[k]);
            printf("\n");
            if (n < 16) break;
        }
    }
    if (savefile && n3ds_save_dirty(s)) {
        u32 n;
        void *blob = n3ds_save_get(s, &n);
        FILE *sf = blob ? fopen(savefile, "wb") : NULL;
        if (sf && fwrite(blob, 1, n, sf) == n) printf("saves: wrote %u bytes to %s\n", n, savefile);
        else printf("saves: could not write %s\n", savefile);
        if (sf) fclose(sf);
        n3ds_save_free(blob);
    }
    int halted = s->halted;
    if (halted) {
        printf("halted: %s\n", s->halt_reason);
        for (int r = 0; r < 16; r++) printf("r%-2d %08x%s", r, s->cpu.r[r], r % 4 == 3 ? "\n" : "  ");
    }
    n3ds_destroy(s);
    fclose(f);
    return halted ? 1 : 0;
}
