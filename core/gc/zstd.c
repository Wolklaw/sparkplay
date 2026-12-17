/* Zstandard decoder, from RFC 8878. The structure follows the format: frame -> blocks ->
 * (literals section: raw/RLE/Huffman) + (sequences section: three FSE-coded streams) ->
 * sequence execution against the output buffer. */
#include "gc/zstd.h"

#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int64_t s64;

#define BLOCK_MAX (128u << 10)

static inline u64 le64(const u8 *p) {
    u64 v; memcpy(&v, p, 8);
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    v = __builtin_bswap64(v);
#endif
    return v;
}
static inline u32 le32(const u8 *p) {
    u32 v; memcpy(&v, p, 4);
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    v = __builtin_bswap32(v);
#endif
    return v;
}
static inline u32 rd_le(const u8 *p, int n) {  /* n = 1..4 little-endian bytes */
    u32 v = 0;
    for (int i = n - 1; i >= 0; i--) v = v << 8 | p[i];
    return v;
}
static inline int hibit(u32 v) { return 31 - __builtin_clz(v); }

/* ── backward bit reader (Huffman streams and the sequence stream) ──
 * pos is how many bits are still unread, counted from the start of the buffer; the stream
 * was written forwards, so we consume from the top down. Reading past the start gives
 * zeros, which is what the FSE and Huffman header rules ask for; pos goes negative. */
typedef struct { const u8 *p; size_t len; s64 pos; } rbits;

/* Takes the stream (whose last byte holds the end marker); returns 0 if the marker is missing. */
static int rb_init(rbits *b, const u8 *p, size_t len) {
    if (!len || !p[len - 1]) return 0;
    b->p = p; b->len = len;
    b->pos = (s64)(len - 1) * 8 + hibit(p[len - 1]);
    return 1;
}
static inline u64 rb_load(const rbits *b, size_t i) {
    if (i + 8 <= b->len) return le64(b->p + i);
    u64 v = 0;
    for (size_t k = 0; k < 8 && i + k < b->len; k++) v |= (u64)b->p[i + k] << (8 * k);
    return v;
}
/* n <= 32 */
static inline u32 rb_peek(const rbits *b, int n) {
    s64 q = b->pos - n;
    if (q >= 0) return (u32)((rb_load(b, (size_t)q >> 3) >> (q & 7)) & ((1ull << n) - 1));
    if (b->pos <= 0) return 0;
    return (u32)((rb_load(b, 0) & ((1ull << b->pos) - 1)) << -q);
}
static inline u32 rb_read(rbits *b, int n) { u32 v = rb_peek(b, n); b->pos -= n; return v; }

/* ── FSE ── */
typedef struct { u16 base; u8 sym, nb; } fse_ent;
typedef struct { fse_ent e[512]; int al; } fse_tab;

/* Reads a distribution (RFC 8878 4.1.1) from src and builds the table. Returns the bytes
 * used, or -1. maxsym is the highest legal symbol, maxal the largest accuracy log. */
static int fse_read(fse_tab *t, const u8 *src, size_t len, int maxsym, int maxal) {
    if (!len) return -1;
    int al = (src[0] & 15) + 5;
    if (al > maxal) return -1;
    short prob[256];
    int remaining = (1 << al) + 1, threshold = 1 << al, nb = al + 1, sym = 0;
    size_t bitpos = 4, total = len * 8;
    while (remaining > 1 && sym <= maxsym) {
        /* up to 24 bits from bitpos, zero beyond the data */
        u32 v = 0; size_t by = bitpos >> 3;
        for (int k = 0; k < 4 && by + k < len; k++) v |= (u32)src[by + k] << (8 * k);
        v >>= bitpos & 7;
        int max = (2 * threshold - 1) - remaining, count;
        if ((int)(v & (threshold - 1)) < max) { count = v & (threshold - 1); bitpos += nb - 1; }
        else {
            count = v & (2 * threshold - 1);
            if (count >= threshold) count -= max;
            bitpos += nb;
        }
        if (bitpos > total) return -1;
        count--;
        remaining -= count < 0 ? -count : count;
        prob[sym++] = (short)count;
        if (count == 0) {
            int r;
            do {
                u32 w = 0; size_t by2 = bitpos >> 3;
                for (int k = 0; k < 2 && by2 + k < len; k++) w |= (u32)src[by2 + k] << (8 * k);
                r = (w >> (bitpos & 7)) & 3; bitpos += 2;
                if (bitpos > total || sym + r > maxsym + 1) return -1;
                for (int k = 0; k < r; k++) prob[sym++] = 0;
            } while (r == 3);
        }
        while (remaining < threshold) { nb--; threshold >>= 1; }
    }
    if (remaining != 1 || sym > maxsym + 1) return -1;
    int size = 1 << al, mask = size - 1, high = size - 1;
    u16 next[256];
    for (int s = 0; s < sym; s++) {
        if (prob[s] == -1) { t->e[high--].sym = (u8)s; next[s] = 1; }
        else next[s] = (u16)prob[s];
    }
    int step = (size >> 1) + (size >> 3) + 3, pos = 0;
    for (int s = 0; s < sym; s++)
        for (int i = 0; i < prob[s]; i++) {
            t->e[pos].sym = (u8)s;
            do pos = (pos + step) & mask; while (pos > high);
        }
    if (pos != 0) return -1;
    for (int i = 0; i < size; i++) {
        int ns = next[t->e[i].sym]++, b = al - hibit((u32)ns);
        t->e[i].nb = (u8)b;
        t->e[i].base = (u16)((ns << b) - size);
    }
    t->al = al;
    return (int)((bitpos + 7) >> 3);
}

static void fse_build_norm(fse_tab *t, const short *prob, int n, int al) {
    int size = 1 << al, mask = size - 1, high = size - 1, step = (size >> 1) + (size >> 3) + 3, pos = 0;
    u16 next[64];
    for (int s = 0; s < n; s++) {
        if (prob[s] == -1) { t->e[high--].sym = (u8)s; next[s] = 1; }
        else next[s] = (u16)prob[s];
    }
    for (int s = 0; s < n; s++)
        for (int i = 0; i < prob[s]; i++) {
            t->e[pos].sym = (u8)s;
            do pos = (pos + step) & mask; while (pos > high);
        }
    for (int i = 0; i < size; i++) {
        int ns = next[t->e[i].sym]++, b = al - hibit((u32)ns);
        t->e[i].nb = (u8)b;
        t->e[i].base = (u16)((ns << b) - size);
    }
    t->al = al;
}

static void fse_rle(fse_tab *t, u8 sym) {
    t->e[0].sym = sym; t->e[0].nb = 0; t->e[0].base = 0; t->al = 0;
}

/* ── Huffman ── */
typedef struct { u8 sym, nb; } huf_ent;
typedef struct { huf_ent e[1 << 11]; int bits; } huf_tab;

/* Decodes the tree description at src; returns bytes used or -1. */
static int huf_read(huf_tab *h, const u8 *src, size_t len) {
    if (!len) return -1;
    u8 w[256];
    int hb = src[0], n, used;
    if (hb >= 128) {
        n = hb - 127;
        used = 1 + (n + 1) / 2;
        if ((size_t)used > len) return -1;
        for (int i = 0; i < n; i++) w[i] = (i & 1) ? src[1 + i / 2] & 15 : src[1 + i / 2] >> 4;
    } else {
        used = 1 + hb;
        if (!hb || (size_t)used > len) return -1;
        fse_tab ft;
        int tl = fse_read(&ft, src + 1, hb, 255, 6);
        if (tl < 0) return -1;
        rbits b;
        if (!rb_init(&b, src + 1 + tl, hb - tl)) return -1;
        u32 s1 = rb_read(&b, ft.al), s2 = rb_read(&b, ft.al);
        if (b.pos < 0) return -1;
        n = 0;
        for (;;) {
            if (n >= 255) return -1;
            w[n++] = ft.e[s1].sym;
            s1 = ft.e[s1].base + rb_read(&b, ft.e[s1].nb);
            if (b.pos < 0) { if (n >= 255) return -1; w[n++] = ft.e[s2].sym; break; }
            if (n >= 255) return -1;
            w[n++] = ft.e[s2].sym;
            s2 = ft.e[s2].base + rb_read(&b, ft.e[s2].nb);
            if (b.pos < 0) { if (n >= 255) return -1; w[n++] = ft.e[s1].sym; break; }
        }
    }
    /* the last weight isn't stored: it makes the total a power of two */
    u32 sum = 0;
    for (int i = 0; i < n; i++) {
        if (w[i] > 11) return -1;
        if (w[i]) sum += 1u << (w[i] - 1);
    }
    if (!sum) return -1;
    int mb = hibit(sum) + 1;
    if (mb > 11) return -1;
    u32 rest = (1u << mb) - sum;
    if (!rest || (rest & (rest - 1))) return -1;
    w[n] = (u8)(hibit(rest) + 1);
    n++;
    h->bits = mb;
    int pos = 0;
    for (int wt = 1; wt <= mb; wt++)
        for (int s = 0; s < n; s++) {
            if (w[s] != wt) continue;
            int cnt = 1 << (wt - 1);
            for (int k = 0; k < cnt; k++) { h->e[pos + k].sym = (u8)s; h->e[pos + k].nb = (u8)(mb + 1 - wt); }
            pos += cnt;
        }
    return used;
}

static int huf_stream(const huf_tab *h, const u8 *src, size_t len, u8 *dst, size_t n) {
    rbits b;
    if (!rb_init(&b, src, len)) return -1;
    int mb = h->bits;
    for (size_t i = 0; i < n; i++) {
        const huf_ent *e = &h->e[rb_peek(&b, mb)];
        dst[i] = e->sym;
        b.pos -= e->nb;
    }
    return b.pos == 0 ? 0 : -1;
}

/* ── the decoder ── */
struct zstd_dctx {
    huf_tab huf; int huf_ok;
    fse_tab ll, of, ml; int fse_ok;   /* kept between blocks for Repeat_Mode */
    u32 rep[3];
    u8 lit[BLOCK_MAX + 64];
};

zstd_dctx *zstd_dctx_new(void) { return (zstd_dctx *)malloc(sizeof(zstd_dctx)); }
void zstd_dctx_free(zstd_dctx *z) { free(z); }

static const u32 ll_base[36] = { 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15, 16,18,20,22,24,28,32,40,
    48,64,128,256,512,1024,2048,4096, 8192,16384,32768,65536 };
static const u8 ll_bits[36] = { 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 1,1,1,1,2,2,3,3,
    4,6,7,8,9,10,11,12, 13,14,15,16 };
static const u32 ml_base[53] = { 3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,
    27,28,29,30,31,32,33,34, 35,37,39,41,43,47,51,59, 67,83,99,131,259,515,1027,2051,
    4099,8195,16387,32771,65539 };
static const u8 ml_bits[53] = { 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0, 1,1,1,1,2,2,3,3, 4,4,5,7,8,9,10,11, 12,13,14,15,16 };

static const short ll_def[36] = { 4,3,2,2,2,2,2,2,2,2,2,2,2,1,1,1, 2,2,2,2,2,2,2,2,2,3,2,1,1,1,1,1, -1,-1,-1,-1 };
static const short ml_def[53] = { 1,4,3,2,2,2,2,2,2,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
    1,1,1,1,1,1,1,1,1,1,1,1,1,1,-1,-1, -1,-1,-1,-1,-1 };
static const short of_def[29] = { 1,1,1,1,1,1,2,2,2,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,-1,-1,-1,-1,-1 };

/* Picks one sequence table by its mode; returns bytes consumed or -1. */
static int seq_table(fse_tab *t, int mode, const u8 *src, size_t len, int maxsym, int maxal,
                     const short *def, int ndef, int defal, int have) {
    switch (mode) {
    case 0: fse_build_norm(t, def, ndef, defal); return 0;
    case 1:
        if (!len || src[0] > maxsym) return -1;
        fse_rle(t, src[0]); return 1;
    case 2: return fse_read(t, src, len, maxsym, maxal);
    default: return have ? 0 : -1;
    }
}

/* Decodes one compressed block's content (src, n bytes) at *op; returns bytes of output or -1. */
static s64 block(zstd_dctx *z, const u8 *src, size_t n, u8 *out, size_t cap, size_t hist) {
    if (n < 1) return -1;
    /* literals section */
    int type = src[0] & 3, sf = (src[0] >> 2) & 3;
    size_t regen, comp = 0, hdr, lit_n = 0;
    int streams = 1;
    if (type < 2) {
        if (sf == 0 || sf == 2) { regen = src[0] >> 3; hdr = 1; }
        else if (sf == 1) { if (n < 2) return -1; regen = (src[0] >> 4) + (src[1] << 4); hdr = 2; }
        else { if (n < 3) return -1; regen = (src[0] >> 4) + (src[1] << 4) + ((size_t)src[2] << 12); hdr = 3; }
    } else {
        static const u8 hs[4] = { 3, 3, 4, 5 };
        hdr = hs[sf];
        if (n < hdr) return -1;
        u64 v = 0;
        for (size_t i = 0; i < hdr; i++) v |= (u64)src[i] << (8 * i);
        v >>= 4;
        int bits = sf == 0 || sf == 1 ? 10 : sf == 2 ? 14 : 18;
        regen = v & ((1u << bits) - 1);
        comp = (v >> bits) & ((1u << bits) - 1);
        streams = sf == 0 ? 1 : 4;
    }
    if (regen > BLOCK_MAX) return -1;
    size_t p = hdr;
    if (type == 0) {
        if (p + regen > n) return -1;
        memcpy(z->lit, src + p, regen); p += regen;
    } else if (type == 1) {
        if (p + 1 > n) return -1;
        memset(z->lit, src[p], regen); p += 1;
    } else {
        if (p + comp > n || !comp) return -1;
        const u8 *cs = src + p; size_t cl = comp;
        if (type == 2) {
            int u = huf_read(&z->huf, cs, cl);
            if (u < 0) return -1;
            cs += u; cl -= u; z->huf_ok = 1;
        } else if (!z->huf_ok) return -1;
        if (streams == 1) {
            if (huf_stream(&z->huf, cs, cl, z->lit, regen) < 0) return -1;
        } else {
            if (cl < 10 || regen < 6) return -1;
            size_t s1 = cs[0] | cs[1] << 8, s2 = cs[2] | cs[3] << 8, s3 = cs[4] | cs[5] << 8;
            if (s1 + s2 + s3 + 7 > cl) return -1;
            size_t s4 = cl - 6 - s1 - s2 - s3, q = (regen + 3) / 4;
            const u8 *c = cs + 6;
            if (huf_stream(&z->huf, c, s1, z->lit, q) < 0) return -1;
            c += s1;
            if (huf_stream(&z->huf, c, s2, z->lit + q, q) < 0) return -1;
            c += s2;
            if (huf_stream(&z->huf, c, s3, z->lit + 2 * q, q) < 0) return -1;
            c += s3;
            if (huf_stream(&z->huf, c, s4, z->lit + 3 * q, regen - 3 * q) < 0) return -1;
        }
        p += comp;
    }
    lit_n = regen;

    /* sequences section */
    if (p >= n) return -1;
    size_t nseq = src[p++];
    if (nseq >= 128) {
        if (nseq == 255) { if (p + 2 > n) return -1; nseq = src[p] + (src[p + 1] << 8) + 0x7F00; p += 2; }
        else { if (p + 1 > n) return -1; nseq = ((nseq - 128) << 8) + src[p]; p++; }
    }
    if (!nseq) {
        if (p != n || lit_n > cap) return -1;
        memcpy(out, z->lit, lit_n);
        return (s64)lit_n;
    }
    if (p >= n) return -1;
    int mode = src[p++];
    if (mode & 3) return -1;
    int r;
    if (!z->fse_ok && ((mode >> 6) == 3 || ((mode >> 4) & 3) == 3 || ((mode >> 2) & 3) == 3)) return -1;
    r = seq_table(&z->ll, mode >> 6, src + p, n - p, 35, 9, ll_def, 36, 6, z->fse_ok); if (r < 0) return -1; p += r;
    r = seq_table(&z->of, (mode >> 4) & 3, src + p, n - p, 31, 8, of_def, 29, 5, z->fse_ok); if (r < 0) return -1; p += r;
    r = seq_table(&z->ml, (mode >> 2) & 3, src + p, n - p, 52, 9, ml_def, 53, 6, z->fse_ok); if (r < 0) return -1; p += r;
    z->fse_ok = 1;

    rbits b;
    if (!rb_init(&b, src + p, n - p)) return -1;
    u32 sl = rb_read(&b, z->ll.al), so = rb_read(&b, z->of.al), sm = rb_read(&b, z->ml.al);
    u32 r0 = z->rep[0], r1 = z->rep[1], r2 = z->rep[2];
    size_t op = 0, lp = 0;
    for (size_t i = 0; i < nseq; i++) {
        const fse_ent *el = &z->ll.e[sl], *eo = &z->of.e[so], *em = &z->ml.e[sm];
        int oc = eo->sym;
        u32 ov = (1u << oc) + rb_read(&b, oc);
        size_t ml = ml_base[em->sym] + rb_read(&b, ml_bits[em->sym]);
        size_t ll = ll_base[el->sym] + rb_read(&b, ll_bits[el->sym]);
        if (i + 1 < nseq) {
            sl = el->base + rb_read(&b, el->nb);
            sm = em->base + rb_read(&b, em->nb);
            so = eo->base + rb_read(&b, eo->nb);
        }
        if (b.pos < 0) return -1;
        u32 off;
        if (ov > 3) { off = ov - 3; r2 = r1; r1 = r0; r0 = off; }
        else {
            u32 idx = ov - 1 + (ll == 0);
            if (idx == 0) off = r0;
            else if (idx == 1) { off = r1; r1 = r0; r0 = off; }
            else if (idx == 2) { off = r2; r2 = r1; r1 = r0; r0 = off; }
            else { off = r0 - 1; if (!off) return -1; r2 = r1; r1 = r0; r0 = off; }
        }
        if (ll > lit_n - lp || ll + ml > cap - op) return -1;
        memcpy(out + op, z->lit + lp, ll); op += ll; lp += ll;
        if (off > hist + op) return -1;
        u8 *d = out + op;
        const u8 *s = d - off;
        if (off >= ml) memcpy(d, s, ml);
        else for (size_t k = 0; k < ml; k++) d[k] = s[k];
        op += ml;
    }
    if (b.pos != 0) return -1;
    z->rep[0] = r0; z->rep[1] = r1; z->rep[2] = r2;
    if (lit_n - lp > cap - op) return -1;
    memcpy(out + op, z->lit + lp, lit_n - lp);
    return (s64)(op + lit_n - lp);
}

/* xxHash64, only to check a frame's content checksum (the low 32 bits of it) */
static inline u64 rotl(u64 v, int r) { return v << r | v >> (64 - r); }
static u64 xxh64(const u8 *p, size_t n) {
    const u64 P1 = 11400714785074694791ull, P2 = 14029467366897019727ull, P3 = 1609587929392839161ull,
              P4 = 9650029242287828579ull, P5 = 2870177450012600261ull;
    const u8 *e = p + n;
    u64 h;
#define RND(a, in) (rotl((a) + (in) * P2, 31) * P1)
    if (n >= 32) {
        u64 v1 = P1 + P2, v2 = P2, v3 = 0, v4 = 0 - P1;
        do {
            v1 = RND(v1, le64(p)); v2 = RND(v2, le64(p + 8));
            v3 = RND(v3, le64(p + 16)); v4 = RND(v4, le64(p + 24));
            p += 32;
        } while (p + 32 <= e);
        h = rotl(v1, 1) + rotl(v2, 7) + rotl(v3, 12) + rotl(v4, 18);
#define MRG(v) h = (h ^ RND(0, v)) * P1 + P4
        MRG(v1); MRG(v2); MRG(v3); MRG(v4);
    } else h = P5;
    h += n;
    while (p + 8 <= e) { h ^= RND(0, le64(p)); h = rotl(h, 27) * P1 + P4; p += 8; }
    if (p + 4 <= e) { h ^= (u64)le32(p) * P1; h = rotl(h, 23) * P2 + P3; p += 4; }
    while (p < e) { h ^= *p++ * P5; h = rotl(h, 11) * P1; }
    h ^= h >> 33; h *= P2; h ^= h >> 29; h *= P3; h ^= h >> 32;
    return h;
}

int64_t zstd_decompress(zstd_dctx *z, const void *srcv, size_t srclen, void *dstv, size_t dstcap) {
    const u8 *src = srcv; u8 *dst = dstv;
    size_t ip = 0, op = 0;
    if (!z) return -1;
    while (ip < srclen) {
        if (srclen - ip < 4) return -1;
        u32 magic = le32(src + ip);
        if ((magic & 0xFFFFFFF0u) == 0x184D2A50u) {
            if (srclen - ip < 8) return -1;
            u32 sz = le32(src + ip + 4);
            if (sz > srclen - ip - 8) return -1;
            ip += 8 + sz;
            continue;
        }
        if (magic != 0xFD2FB528u) return -1;
        ip += 4;
        if (ip >= srclen) return -1;
        int fhd = src[ip++];
        if (fhd & 8) return -1;
        int single = (fhd >> 5) & 1, csum = (fhd >> 2) & 1, fcsf = fhd >> 6, didf = fhd & 3;
        size_t need = (single ? 0 : 1) + (size_t)(1 << didf >> 1) + (fcsf ? (size_t)(1 << fcsf) : (size_t)single);
        if (srclen - ip < need) return -1;
        if (!single) ip++;
        if (didf) { u32 id = rd_le(src + ip, didf == 3 ? 4 : didf); ip += didf == 3 ? 4 : didf; if (id) return -1; }
        u64 fcs = 0; int has_fcs = fcsf || single;
        if (has_fcs) {
            int fl = fcsf == 0 ? 1 : 1 << fcsf;
            for (int i = fl - 1; i >= 0; i--) fcs = fcs << 8 | src[ip + i];
            if (fl == 2) fcs += 256;
            ip += fl;
        }
        size_t fstart = op;
        z->huf_ok = 0; z->fse_ok = 0;
        z->rep[0] = 1; z->rep[1] = 4; z->rep[2] = 8;
        for (;;) {
            if (srclen - ip < 3) return -1;
            u32 bh = src[ip] | src[ip + 1] << 8 | src[ip + 2] << 16;
            ip += 3;
            int last = bh & 1, bt = (bh >> 1) & 3;
            size_t bs = bh >> 3;
            if (bt == 0) {
                if (bs > srclen - ip || bs > dstcap - op) return -1;
                memcpy(dst + op, src + ip, bs); ip += bs; op += bs;
            } else if (bt == 1) {
                if (!(srclen - ip) || bs > dstcap - op) return -1;
                memset(dst + op, src[ip], bs); ip += 1; op += bs;
            } else if (bt == 2) {
                if (bs > BLOCK_MAX || bs > srclen - ip) return -1;
                s64 got = block(z, src + ip, bs, dst + op, dstcap - op < BLOCK_MAX ? dstcap - op : BLOCK_MAX, op - fstart);
                if (got < 0) return -1;
                ip += bs; op += (size_t)got;
            } else return -1;
            if (last) break;
        }
        if (csum) {
            if (srclen - ip < 4) return -1;
            if (le32(src + ip) != (u32)xxh64(dst + fstart, op - fstart)) return -1;
            ip += 4;
        }
        if (has_fcs && fcs != op - fstart) return -1;
    }
    return (int64_t)op;
}
