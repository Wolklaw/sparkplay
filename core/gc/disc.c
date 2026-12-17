/* GameCube disc images: plain .iso/.gcm, and Dolphin's .rvz (and the .wia it grew from).
 *
 * An RVZ cuts the disc into raw-data ranges, each range into fixed-size groups (chunks), and
 * keeps each group zstd-compressed on its own, so any byte can be had by inflating one group.
 * Much of a GameCube disc is "junk": the mastering tool filled unused space with the output
 * of a lagged Fibonacci generator, which doesn't compress. RVZ stores a seed and a length
 * instead and we regenerate the bytes ("RVZ packing"). Format notes: Dolphin's
 * docs/WiaAndRvz.md. Wii discs (partitions, hashes, exception lists) aren't read. */
#define _FILE_OFFSET_BITS 64
#include "gc/disc.h"
#include "gc/zstd.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#define fseeko _fseeki64
#endif

typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;

static u32 be32(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static u64 be64(const u8 *p) { return (u64)be32(p) << 32 | be32(p + 4); }

#define CACHE_SLOTS 4
#define HEADER_LEN 0x80       /* the disc's first bytes live in the RVZ header itself */
#define MAX_CHUNK (64u << 20)

typedef struct { u64 off, size; u32 first, n; } raw_range;     /* off/size rounded to 0x8000 */
typedef struct { u32 off4, size, packed; } group;
typedef struct { u32 gi; u64 stamp; u8 *buf; } slot;           /* gi = ~0 when empty */
typedef struct { u64 off; u32 len; u8 *data; } over;

struct gc_disc {
    FILE *f;
    u64 size, file_size;
    int rvz;                       /* 0 plain image, 1 compressed */
    int is_rvz;                    /* RVZ (12-byte groups, packing) rather than WIA */
    int comp;                      /* 0 none, 5 zstd */
    u32 chunk;
    u8 head[HEADER_LEN];
    raw_range *raw; u32 nraw;
    group *grp; u32 ngrp;
    slot cache[CACHE_SLOTS]; u64 clock;
    u8 *cbuf; size_t cbuf_cap;     /* compressed bytes of one group */
    u8 *dbuf; size_t dbuf_cap;     /* inflated bytes, before unpacking */
    zstd_dctx *z;
    over *ov; u32 nov;             /* bytes that stand in for the image's (disc_overlay) */
};

static void fail(char *err, int errlen, const char *msg) {
    if (err && errlen > 0) snprintf(err, errlen, "%s", msg);
}

static FILE *open_utf8(const char *path) {
#ifdef _WIN32
    wchar_t w[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024)) return NULL;
    return _wfopen(w, L"rb");
#else
    return fopen(path, "rb");
#endif
}

static int read_at(FILE *f, u64 off, void *buf, size_t n) {
    return fseeko(f, (off_t)off, SEEK_SET) == 0 && fread(buf, 1, n, f) == n ? 0 : -1;
}

/* ── the lagged Fibonacci generator (x[i] = x[i-32] ^ x[i-521]) behind the junk ── */
typedef struct { u32 b[521]; int i; } lfg;

static void lfg_step(u32 *b) {
    for (int i = 0; i < 32; i++) b[i] ^= b[i + 521 - 32];
    for (int i = 32; i < 521; i++) b[i] ^= b[i - 32];
}
static void lfg_seed(lfg *l, const u8 *seed) {
    for (int i = 0; i < 17; i++) l->b[i] = be32(seed + 4 * i);
    for (int i = 17; i < 521; i++) l->b[i] = l->b[i - 17] << 23 ^ l->b[i - 16] >> 9 ^ l->b[i - 1];
    for (int i = 0; i < 4; i++) lfg_step(l->b);
    l->i = 0;
}
/* Fast-forwards by n bytes, so output can start at a position inside a 32 KiB block */
static int lfg_skip(lfg *l, u32 n) {
    l->i += n / 4;
    while (l->i >= 521) { lfg_step(l->b); l->i -= 521; }
    return n % 4;
}
/* Writes n bytes, each word big-endian except that its second byte is bits 25..18, not
 * 23..16 (that's how the format's generator is specified). */
static void lfg_out(lfg *l, u8 *out, size_t n, int phase) {
    while (n) {
        u32 w = l->b[l->i];
        u8 t[4] = { (u8)(w >> 24), (u8)(w >> 18), (u8)(w >> 8), (u8)w };
        size_t k = (size_t)(4 - phase);
        if (k > n) k = n;
        memcpy(out, t + phase, k);
        out += k; n -= k; phase = 0;
        if (++l->i == 521) { lfg_step(l->b); l->i = 0; }
    }
}

/* ── groups ── */

/* Undoes RVZ packing: src is a run of (size, bytes) literals and (size|1<<31, seed) junk
 * entries; out gets exactly outlen bytes. disc_off is where out[0] sits on the disc, as the
 * generator's position depends on it. */
static int unpack(const u8 *src, size_t n, u8 *out, size_t outlen, u64 disc_off) {
    size_t ip = 0, op = 0;
    lfg *l = NULL;
    while (ip < n) {
        if (n - ip < 4) goto bad;
        u32 sz = be32(src + ip); ip += 4;
        if (!(sz & 0x80000000u)) {
            if (sz > n - ip || sz > outlen - op) goto bad;
            memcpy(out + op, src + ip, sz); ip += sz; op += sz;
        } else {
            sz &= 0x7FFFFFFFu;
            if (n - ip < 68 || sz > outlen - op) goto bad;
            if (!l && !(l = malloc(sizeof *l))) goto bad;
            lfg_seed(l, src + ip); ip += 68;
            int ph = lfg_skip(l, (u32)((disc_off + op) % 0x8000));
            lfg_out(l, out + op, sz, ph);
            op += sz;
        }
    }
    free(l);
    return op == outlen ? 0 : -1;
bad:
    free(l);
    return -1;
}

static int grow(u8 **p, size_t *cap, size_t need) {
    if (*cap >= need) return 0;
    u8 *q = realloc(*p, need);
    if (!q) return -1;
    *p = q; *cap = need;
    return 0;
}

/* Fills buf (chunk bytes; the first len are meaningful) with group gi, which starts at
 * disc_off on the disc. */
static int load_group(gc_disc *d, u32 gi, u64 disc_off, u32 len, u8 *buf) {
    group g = d->grp[gi];
    u32 csize = g.size & 0x7FFFFFFFu;
    memset(buf + len, 0, d->chunk - len);
    if (!csize) { memset(buf, 0, len); return 0; }       /* all zeros */
    u64 foff = (u64)g.off4 * 4;
    if (foff + csize > d->file_size || grow(&d->cbuf, &d->cbuf_cap, csize)) return -1;
    if (read_at(d->f, foff, d->cbuf, csize)) return -1;
    int compressed = d->is_rvz ? (g.size >> 31) != 0 : d->comp != 0;
    const u8 *data = d->cbuf; size_t dlen = csize;
    if (compressed) {
        size_t cap = g.packed ? g.packed : len;
        if (grow(&d->dbuf, &d->dbuf_cap, cap)) return -1;
        int64_t got = zstd_decompress(d->z, d->cbuf, csize, d->dbuf, cap);
        if (got != (int64_t)cap) return -1;
        data = d->dbuf; dlen = cap;
    }
    if (g.packed) {
        if (dlen != g.packed) return -1;
        return unpack(data, dlen, buf, len, disc_off);
    }
    if (dlen < len) return -1;
    memcpy(buf, data, len);
    return 0;
}

static slot *get_group(gc_disc *d, u32 gi, u64 disc_off, u32 len) {
    slot *victim = &d->cache[0];
    for (int i = 0; i < CACHE_SLOTS; i++) {
        slot *s = &d->cache[i];
        if (s->gi == gi) { s->stamp = ++d->clock; return s; }
        if (s->stamp < victim->stamp) victim = s;
    }
    if (!victim->buf && !(victim->buf = malloc(d->chunk))) return NULL;
    victim->gi = ~0u;
    if (load_group(d, gi, disc_off, len, victim->buf)) return NULL;
    victim->gi = gi; victim->stamp = ++d->clock;
    return victim;
}

/* ── opening ── */

static const char *comp_name(u32 c) {
    switch (c) {
    case 1: return "purge"; case 2: return "bzip2"; case 3: return "LZMA"; case 4: return "LZMA2";
    default: return NULL;
    }
}

/* Decodes a table stored with the file's compression into exactly want bytes */
static u8 *read_table(gc_disc *d, u64 off, u32 csize, size_t want, int *ok) {
    *ok = 0;
    u8 *c = malloc(csize ? csize : 1), *o = malloc(want ? want : 1);
    if (!c || !o || off + csize > d->file_size || read_at(d->f, off, c, csize)) { free(c); free(o); return NULL; }
    if (d->comp == 0) {
        if (csize < want) { free(c); free(o); return NULL; }
        memcpy(o, c, want);
    } else if (zstd_decompress(d->z, c, csize, o, want) != (int64_t)want) { free(c); free(o); return NULL; }
    free(c);
    *ok = 1;
    return o;
}

static int is_wii_head(const u8 *h) { return be32(h + 0x18) == 0x5D1C9EA3u; }
static int is_gc_head(const u8 *h) { return be32(h + 0x1C) == 0xC2339F3Du; }

static gc_disc *open_rvz(gc_disc *d, const u8 *h, char *err, int errlen) {
    const char *ext = h[0] == 'R' ? ".rvz" : ".wia";
    d->is_rvz = h[0] == 'R';
    char msg[160];
    if (be32(h + 8) > 0x01000000u) { fail(err, errlen, "This disc image is from a newer version of the format than Spark Play reads."); return NULL; }
    if (be32(h + 12) < 0xDC) { fail(err, errlen, "This disc image's header is damaged."); return NULL; }
    d->size = be64(h + 0x24);
    d->file_size = be64(h + 0x2C);
    const u8 *w = h + 0x48;
    u32 type = be32(w), comp = be32(w + 4);
    d->chunk = be32(w + 12);
    memcpy(d->head, w + 16, HEADER_LEN);
    u32 npart = be32(w + 16 + 0x80);
    if (type == 2 || npart || is_wii_head(d->head)) { fail(err, errlen, "Wii discs aren't supported."); return NULL; }
    if (comp != 0 && !(comp == 5 && d->is_rvz)) {
        const char *n = comp_name(comp);
        if (n) snprintf(msg, sizeof msg, "This %s uses %s compression, which Spark Play doesn't read yet.", ext, n);
        else snprintf(msg, sizeof msg, "This %s uses a compression method Spark Play doesn't know.", ext);
        fail(err, errlen, msg);
        return NULL;
    }
    d->comp = (int)comp;
    if (!is_gc_head(d->head)) { fail(err, errlen, "This isn't a GameCube disc image."); return NULL; }
    if (d->chunk < 0x8000 || d->chunk > MAX_CHUNK || d->chunk % 0x8000) { fail(err, errlen, "This disc image's header is damaged."); return NULL; }
    const u8 *p = w + 16 + 0x80 + 4 + 4 + 8 + 20;
    u32 nraw = be32(p), rawsz = be32(p + 12), ngrp = be32(p + 16), grpsz = be32(p + 28);
    u64 rawoff = be64(p + 4), grpoff = be64(p + 20);
    if (!nraw || nraw > 4096 || !ngrp || ngrp > (1u << 24) || d->size > (1ull << 36)) { fail(err, errlen, "This disc image's header is damaged."); return NULL; }
    d->z = zstd_dctx_new();
    int ok;
    u8 *rt = read_table(d, rawoff, rawsz, (size_t)nraw * 24, &ok);
    size_t gsz = d->is_rvz ? 12 : 8;
    u8 *gt = ok ? read_table(d, grpoff, grpsz, (size_t)ngrp * gsz, &ok) : NULL;
    if (!ok) { free(rt); free(gt); fail(err, errlen, "This disc image is damaged (its tables can't be read)."); return NULL; }
    d->raw = calloc(nraw, sizeof *d->raw);
    d->grp = calloc(ngrp, sizeof *d->grp);
    if (!d->raw || !d->grp) { free(rt); free(gt); fail(err, errlen, "Out of memory."); return NULL; }
    d->nraw = nraw; d->ngrp = ngrp;
    for (u32 i = 0; i < ngrp; i++) {
        d->grp[i].off4 = be32(gt + i * gsz);
        d->grp[i].size = be32(gt + i * gsz + 4);
        d->grp[i].packed = d->is_rvz ? be32(gt + i * gsz + 8) : 0;
    }
    for (u32 i = 0; i < nraw; i++) {
        u64 off = be64(rt + i * 24), sz = be64(rt + i * 24 + 8);
        u64 start = off & ~0x7FFFull;                    /* the first entry starts at 0x80 */
        raw_range *r = &d->raw[i];
        r->off = start; r->size = sz + (off - start);
        r->first = be32(rt + i * 24 + 16); r->n = be32(rt + i * 24 + 20);
        if (r->off + r->size > d->size || (u64)r->n * d->chunk < r->size || r->first > ngrp || r->n > ngrp - r->first) {
            free(rt); free(gt); fail(err, errlen, "This disc image is damaged (its table of contents is inconsistent)."); return NULL;
        }
    }
    free(rt); free(gt);
    /* keep ranges in disc order for the lookup */
    for (u32 i = 1; i < nraw; i++)
        for (u32 j = i; j > 0 && d->raw[j].off < d->raw[j - 1].off; j--) {
            raw_range t = d->raw[j]; d->raw[j] = d->raw[j - 1]; d->raw[j - 1] = t;
        }
    for (int i = 0; i < CACHE_SLOTS; i++) d->cache[i].gi = ~0u;
    d->rvz = 1;
    return d;
}

gc_disc *disc_open(const char *path, char *err, int errlen) {
    gc_disc *d = calloc(1, sizeof *d);
    if (!d) { fail(err, errlen, "Out of memory."); return NULL; }
    d->f = open_utf8(path);
    if (!d->f) { fail(err, errlen, "The disc image can't be opened."); free(d); return NULL; }
    u8 h[0x48 + 0xDC];
    if (fseeko(d->f, 0, SEEK_END) || (d->file_size = (u64)ftello(d->f)) < 0x440) {
        fail(err, errlen, "This file is too small to be a disc image."); disc_close(d); return NULL;
    }
    if (read_at(d->f, 0, h, sizeof h)) { fail(err, errlen, "The disc image can't be read."); disc_close(d); return NULL; }
    if (!memcmp(h, "RVZ\x01", 4) || !memcmp(h, "WIA\x01", 4)) {
        if (!open_rvz(d, h, err, errlen)) { disc_close(d); return NULL; }
        return d;
    }
    if (is_wii_head(h)) { fail(err, errlen, "Wii discs aren't supported."); disc_close(d); return NULL; }
    if (!memcmp(h, "CISO", 4)) { fail(err, errlen, "This .ciso disc image isn't supported; use a .iso or .rvz."); disc_close(d); return NULL; }
    if (!memcmp(h, "\x01\xC0\x0B\xB1", 4)) { fail(err, errlen, "This .gcz disc image isn't supported; use a .iso or .rvz."); disc_close(d); return NULL; }
    if (!is_gc_head(h)) { fail(err, errlen, "This isn't a GameCube disc image."); disc_close(d); return NULL; }
    d->size = d->file_size;
    return d;
}

void disc_close(gc_disc *d) {
    if (!d) return;
    if (d->f) fclose(d->f);
    for (int i = 0; i < CACHE_SLOTS; i++) free(d->cache[i].buf);
    for (u32 i = 0; i < d->nov; i++) free(d->ov[i].data);
    free(d->ov); free(d->raw); free(d->grp); free(d->cbuf); free(d->dbuf);
    if (d->z) zstd_dctx_free(d->z);
    free(d);
}

uint64_t disc_size(gc_disc *d) {
    u64 n = d->size;
    for (u32 i = 0; i < d->nov; i++)
        if (d->ov[i].off + d->ov[i].len > n) n = d->ov[i].off + d->ov[i].len;
    return n;
}

int disc_overlay(gc_disc *d, uint64_t off, const void *data, uint32_t len) {
    if (off > 1ull << 32 || len > 1u << 28) return -1;
    over *o = realloc(d->ov, (d->nov + 1) * sizeof *o);
    if (!o) return -1;
    d->ov = o;
    u8 *c = malloc(len ? len : 1);
    if (!c) return -1;
    memcpy(c, data, len);
    o[d->nov++] = (over){ off, len, c };
    return 0;
}

static int read_image(gc_disc *d, u64 off, u8 *buf, u32 len);

int disc_read(gc_disc *d, uint64_t off, void *vbuf, uint32_t len) {
    u8 *buf = vbuf;
    u64 end = disc_size(d);
    if (off > end || len > end - off) return -1;
    u32 n = off >= d->size ? 0 : d->size - off < len ? (u32)(d->size - off) : len;
    if (n && read_image(d, off, buf, n)) return -1;
    memset(buf + n, 0, len - n);                              /* past the image: only overlays */
    for (u32 i = 0; i < d->nov; i++) {
        over *o = &d->ov[i];
        u64 a = o->off > off ? o->off : off;
        u64 b = o->off + o->len < off + len ? o->off + o->len : off + len;
        if (a < b) memcpy(buf + (a - off), o->data + (a - o->off), (size_t)(b - a));
    }
    return 0;
}

static int read_image(gc_disc *d, u64 off, u8 *buf, u32 len) {
    if (!d->rvz) return read_at(d->f, off, buf, len);
    while (len) {
        /* the range holding off, or the gap before the next one */
        u32 lo = 0, hi = d->nraw;
        while (lo < hi) {
            u32 mid = (lo + hi) / 2;
            if (d->raw[mid].off + d->raw[mid].size <= off) lo = mid + 1; else hi = mid;
        }
        u32 n;
        if (lo == d->nraw || d->raw[lo].off > off) {         /* not stored anywhere: zeros */
            u64 next = lo == d->nraw ? d->size : d->raw[lo].off;
            n = (u32)(next - off < len ? next - off : len);
            memset(buf, 0, n);
        } else {
            raw_range *r = &d->raw[lo];
            u64 rel = off - r->off, gstart = rel / d->chunk * d->chunk;
            u64 glen = r->size - gstart < d->chunk ? r->size - gstart : d->chunk;
            slot *s = get_group(d, r->first + (u32)(rel / d->chunk), r->off + gstart, (u32)glen);
            if (!s) return -1;
            n = (u32)(glen - (rel - gstart) < len ? glen - (rel - gstart) : len);
            memcpy(buf, s->buf + (rel - gstart), n);
        }
        if (off < HEADER_LEN) {                               /* the header holds the first bytes */
            u32 k = (u32)(HEADER_LEN - off < n ? HEADER_LEN - off : n);
            memcpy(buf, d->head + off, k);
        }
        buf += n; off += n; len -= n;
    }
    return 0;
}
