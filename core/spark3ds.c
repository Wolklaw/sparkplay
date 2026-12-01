/* The s3_ API (spark3ds.h) over the 3DS core in core/n3ds. */
#include "spark3ds.h"
#include "n3ds/n3ds.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#endif

struct s3_core {
    n3ds *s;
    FILE *f;
    u64 size;
    u8 *font;
    u32 font_size;
    struct { u64 tid; u8 *data; u32 size; } sys[4];
    int nsys;
    int language;                 /* -1 = the region's own */
    int verbose;
    u8 *blob;                     /* a save blob taken from the core, not yet handed out */
    u32 blob_size;
    void *state;                  /* a save state made by s3_state_get(NULL), not yet copied out */
    size_t state_size;
    u8 rgb[S3_TOP_W * S3_H * 3];
    u32 screen[2][S3_TOP_W * S3_H];
    char product[17], name[9];
};

/* ── the game file ── */

static FILE *open_utf8(const char *path) {
#ifdef _WIN32
    int n = MultiByteToWideChar(CP_UTF8, 0, path, -1, NULL, 0);
    if (n <= 0) return NULL;
    wchar_t *w = malloc((size_t)n * sizeof *w);
    if (!w) return NULL;
    MultiByteToWideChar(CP_UTF8, 0, path, -1, w, n);
    FILE *f = _wfopen(w, L"rb");
    free(w);
    return f;
#else
    return fopen(path, "rb");
#endif
}

static int seek64(FILE *f, u64 off) {
#ifdef _WIN32
    return _fseeki64(f, (__int64)off, SEEK_SET);
#else
    return fseeko(f, (off_t)off, SEEK_SET);
#endif
}

static int read_file(void *user, u64 off, void *buf, u32 len) {
    FILE *f = user;
    if (seek64(f, off)) return -1;
    return fread(buf, 1, len, f) == len ? 0 : -1;
}

/* The local wall clock as milliseconds since 1970-01-01 00:00 (no timegm or tm_gmtoff on
 * Windows): days from the civil date, then the time of day */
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

static void log_line(void *user, const char *line) {
    (void)user;
    fprintf(stderr, "3ds: %s\n", line);
}

/* The region from the product code's last letter (CTR-P-AJRE: E = the Americas), with a
 * country and language that go with it */
static void set_region(s3_core *c) {
    const char *p = c->s->title.product_code;
    size_t n = strlen(p);
    char r = n ? p[n - 1] : 'E';
    n3ds_cfg *cfg = &c->s->cfg;
    switch (r) {
    case 'J': cfg->region = 0, cfg->country = 1, cfg->language = 0; break;
    case 'P': case 'D': case 'F': case 'S': case 'I': case 'H': case 'V': case 'Z': case 'R':
        cfg->region = 2, cfg->country = 110, cfg->language = 1; break;   /* Europe, UK */
    case 'K': cfg->region = 5, cfg->country = 136, cfg->language = 7; break;
    case 'C': cfg->region = 4, cfg->country = 160, cfg->language = 6; break;
    default: cfg->region = 1, cfg->country = 49, cfg->language = 1; break;   /* Americas, US */
    }
    if (c->language >= 0) cfg->language = (u8)c->language;
}

/* A new core for the open file, with everything the frontend gave the last one */
static n3ds *start(s3_core *c, char *err, int errlen) {
    char e[256] = "";
    n3ds *s = n3ds_create(read_file, c->f, c->size, e, sizeof e, local_ms());
    if (!s) {
        if (err && errlen > 0) snprintf(err, (size_t)errlen, "%s", e);
        return NULL;
    }
    c->s = s;
    if (c->verbose) s->log = log_line;
    set_region(c);
    if (c->font) n3ds_set_shared_font(s, c->font, c->font_size);
    for (int i = 0; i < c->nsys; i++) n3ds_set_system_archive(s, c->sys[i].tid, c->sys[i].data, c->sys[i].size);
    return s;
}

S3_API s3_core *s3_open(const char *path, char *err, int errlen) {
    if (err && errlen > 0) err[0] = 0;
    s3_core *c = calloc(1, sizeof *c);
    if (!c) {
        if (err && errlen > 0) snprintf(err, (size_t)errlen, "Out of memory.");
        return NULL;
    }
    c->language = -1;
    c->f = path ? open_utf8(path) : NULL;
    if (!c->f || seek64(c->f, 0) || fseek(c->f, 0, SEEK_END)) {
        if (err && errlen > 0) snprintf(err, (size_t)errlen, "Couldn't open the game file.");
        s3_close(c);
        return NULL;
    }
#ifdef _WIN32
    __int64 end = _ftelli64(c->f);
#else
    off_t end = ftello(c->f);
#endif
    if (end <= 0) {
        if (err && errlen > 0) snprintf(err, (size_t)errlen, "The game file is empty.");
        s3_close(c);
        return NULL;
    }
    c->size = (u64)end;
    if (!start(c, err, errlen)) {
        s3_close(c);
        return NULL;
    }
    memcpy(c->product, c->s->title.product_code, sizeof c->product - 1);
    memcpy(c->name, c->s->title.title, sizeof c->name - 1);
    return c;
}

S3_API void s3_close(s3_core *c) {
    if (!c) return;
    n3ds_destroy(c->s);
    if (c->f) fclose(c->f);
    free(c->font);
    for (int i = 0; i < c->nsys; i++) free(c->sys[i].data);
    n3ds_save_free(c->blob);
    n3ds_state_free(c->state);
    free(c);
}

S3_API uint64_t s3_title_id(s3_core *c) { return c->s->title.program_id; }
S3_API const char *s3_product_code(s3_core *c) { return c->product; }
S3_API const char *s3_short_name(s3_core *c) { return c->name; }

S3_API int s3_set_font(s3_core *c, const void *data, uint32_t size) {
    if (n3ds_set_shared_font(c->s, data, size)) return -1;
    u8 *copy = malloc(size);
    if (!copy) return -1;
    memcpy(copy, data, size);
    free(c->font);
    c->font = copy, c->font_size = size;
    return 0;
}

S3_API int s3_set_system_archive(s3_core *c, uint64_t title_id, const void *data, uint32_t size) {
    if (c->nsys == 4 || n3ds_set_system_archive(c->s, title_id, data, size)) return -1;
    u8 *copy = malloc(size);
    if (!copy) return -1;
    memcpy(copy, data, size);
    c->sys[c->nsys].tid = title_id, c->sys[c->nsys].data = copy, c->sys[c->nsys].size = size;
    c->nsys++;
    return 0;
}

S3_API void s3_set_language(s3_core *c, int language) {
    if (language < 0 || language > 11) return;
    c->language = language;
    c->s->cfg.language = (u8)language;
}

S3_API void s3_set_verbose(s3_core *c, int on) {
    c->verbose = on;
    c->s->log = on ? log_line : NULL;
}

/* ── saves ── */

S3_API int s3_save_put(s3_core *c, const void *data, uint32_t size) { return n3ds_save_set(c->s, data, size); }

S3_API int s3_save_dirty(s3_core *c) { return c->blob != NULL || n3ds_save_dirty(c->s); }

S3_API size_t s3_save_get(s3_core *c, uint8_t *out, size_t cap) {
    if (!c->blob) {
        c->blob = n3ds_save_get(c->s, &c->blob_size);
        if (!c->blob) return 0;
    }
    size_t n = c->blob_size;
    if (out && cap >= n) {
        memcpy(out, c->blob, n);
        n3ds_save_free(c->blob);
        c->blob = NULL;
    }
    return n;
}

/* ── running ── */

static s16 clamp_axis(int v) { return (s16)(v < -156 ? -156 : v > 156 ? 156 : v); }

S3_API void s3_set_input(s3_core *c, uint32_t buttons, int circle_x, int circle_y, int cstick_x,
                         int cstick_y, int touching, int touch_x, int touch_y) {
    n3ds_hid *h = &c->s->hid;
    h->buttons = buttons & 0xCFFF;
    h->circle_x = clamp_axis(circle_x), h->circle_y = clamp_axis(circle_y);
    h->cstick_x = clamp_axis(cstick_x), h->cstick_y = clamp_axis(cstick_y);
    h->touching = touching && touch_x >= 0 && touch_x < S3_BOTTOM_W && touch_y >= 0 && touch_y < S3_H;
    if (h->touching) h->touch_x = (u16)touch_x, h->touch_y = (u16)touch_y;
}

S3_API void s3_run_frame(s3_core *c) { n3ds_run_frame(c->s); }

S3_API double s3_frame_rate(void) { return (double)N3DS_TICK_HZ / (double)N3DS_FRAME_TICKS; }

S3_API const uint32_t *s3_screen(s3_core *c, int screen) {
    if (screen != 0 && screen != 1) return NULL;
    u32 *out = c->screen[screen];
    u32 n = (screen ? S3_BOTTOM_W : S3_TOP_W) * S3_H;
    if (!n3ds_screen(c->s, screen, c->rgb)) {
        memset(out, 0, n * sizeof *out);
        return out;
    }
    const u8 *p = c->rgb;
    for (u32 i = 0; i < n; i++, p += 3) out[i] = (u32)p[0] << 16 | (u32)p[1] << 8 | p[2];
    return out;
}

S3_API size_t s3_audio(s3_core *c, int16_t *out, size_t max_frames) { return n3ds_audio(c->s, out, max_frames); }

S3_API const char *s3_halt_reason(s3_core *c) { return c->s->halted ? c->s->halt_reason : NULL; }

/* ── save states ── */

S3_API size_t s3_state_get(s3_core *c, uint8_t *out, size_t cap) {
    if (!c->state) {
        c->state = n3ds_state_get(c->s, &c->state_size);
        if (!c->state) return 0;
    }
    size_t n = c->state_size;
    if (out && cap >= n) {
        memcpy(out, c->state, n);
        n3ds_state_free(c->state);
        c->state = NULL;
    }
    return n;
}

S3_API int s3_state_load(s3_core *c, const void *data, size_t size) {
    n3ds_state_free(c->state);   /* made before this load: no longer the console's */
    c->state = NULL;
    n3ds_save_free(c->blob);     /* the same for a save blob taken out and not handed over */
    c->blob = NULL;
    /* The checks before anything changes catch all damage a state from this build can
     * have; for the rest, the console as it was is kept to go back to. */
    size_t now_n = 0;
    void *now = n3ds_state_get(c->s, &now_n);
    int rc = n3ds_state_load(c->s, data, size, 0);
    if (rc == -2 && now) rc = n3ds_state_load(c->s, now, now_n, 1) ? -2 : -1;
    n3ds_state_free(now);
    return rc;
}

S3_API int s3_reset(s3_core *c, char *err, int errlen) {
    u32 n = 0;
    void *blob = c->blob;
    if (blob) n = c->blob_size;
    else blob = n3ds_save_get(c->s, &n);
    c->blob = NULL;
    n3ds *old = c->s;
    if (!start(c, err, errlen)) {
        c->s = old;               /* keep the old one running rather than nothing */
        if (blob) c->blob = blob, c->blob_size = n;
        return -1;
    }
    n3ds_destroy(old);
    n3ds_state_free(c->state);
    c->state = NULL;
    if (blob) n3ds_save_set(c->s, blob, n);
    n3ds_save_free(blob);
    return 0;
}
