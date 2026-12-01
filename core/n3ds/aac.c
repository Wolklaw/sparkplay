/* Spark Play 3DS core: AAC-LC decoding (see aac.h).
 *
 * Follows the bitstream syntax and decoding process of ISO/IEC 14496-3 (subpart 4,
 * General Audio) and 13818-7. The fixed tables are in aac_tables.c; the windows and
 * transform twiddles are computed when a decoder is made. The inverse MDCT goes
 * through a DCT-IV of half its size, computed with a complex FFT of a quarter size. */
#include "aac.h"
#include "aac_tables.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979323846

enum { ONLY_LONG, LONG_START, EIGHT_SHORT, LONG_STOP };
enum { ZERO_HCB = 0, ESC_HCB = 11, NOISE_HCB = 13, INTENSITY_HCB2 = 14, INTENSITY_HCB = 15 };
enum { ID_SCE, ID_CPE, ID_CCE, ID_LFE, ID_DSE, ID_PCE, ID_FIL, ID_END };

#define MAX_SFB 64
#define TREE_NODES 300   /* a book of n symbols needs n - 1 nodes; the largest has 289 */
#define POW43_SIZE 8192

static const int sample_rates[13] = {
    96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350,
};
/* the highest band temporal noise shaping may reach, by sampling rate (LC profile) */
static const u8 tns_max_bands_long[13] = {31, 31, 34, 40, 42, 51, 46, 46, 42, 42, 42, 39, 39};
static const u8 tns_max_bands_short[13] = {9, 9, 10, 14, 14, 14, 14, 14, 14, 14, 14, 14, 14};

/* spectral codebooks: values per codeword, signed, largest absolute value */
static const struct { u8 dim, sign, lav; } book_shape[12] = {
    {0, 0, 0}, {4, 1, 1}, {4, 1, 1}, {4, 0, 2}, {4, 0, 2}, {2, 1, 4}, {2, 1, 4},
    {2, 0, 7}, {2, 0, 7}, {2, 0, 12}, {2, 0, 12}, {2, 0, 16},
};

typedef struct {
    s16 node[TREE_NODES][2];   /* > 0: next node, < 0: -(symbol + 1), 0: no code */
} htree;

typedef struct {
    int n;                       /* complex points */
    u16 rev[512];
    float wr[256], wi[256];      /* exp(-2 pi i k / n) */
} fft_plan;

typedef struct {
    int m;                       /* DCT-IV size: half the window */
    fft_plan fft;
    float pre_r[512], pre_i[512], post_r[512], post_i[512];
} mdct_plan;

typedef struct {
    int seq, shape, max_sfb, groups, windows;
    int group_len[8];
    const u16 *swb;
    int num_swb;
} ics_info;

typedef struct {
    ics_info ii;
    int global_gain;
    u8 cb[8][MAX_SFB];
    int sf[8][MAX_SFB];
    int pulse, pulse_n, pulse_start, pulse_off[4], pulse_amp[4];
    int tns;
    u8 tns_nf[8], tns_res[8];
    u8 tns_len[8][4], tns_ord[8][4], tns_dir[8][4];
    s8 tns_coef[8][4][32];
    s32 q[AAC_FRAME];
    float spec[AAC_FRAME];
} ics;

struct aac_dec {
    htree tree[12];
    float pow43[POW43_SIZE];
    float win_long[2][1024], win_short[2][128];   /* rising halves: [0] sine, [1] KBD */
    mdct_plan mdct_long, mdct_short;
    float overlap[AAC_MAX_CH][AAC_FRAME];
    u8 prev_shape[AAC_MAX_CH];
    float pcm[AAC_MAX_CH][AAC_FRAME];
    u8 role[AAC_MAX_CH];          /* element type each channel came from */
    int nch;
    u32 rng;
    ics ch[2], cce;
    float buf[2048], tmp_r[512], tmp_i[512], dct[1024];
};

/* ───────────── bits ───────────── */

typedef struct {
    const u8 *p;
    u32 bits, pos;
    int err;
} bitrd;

static u32 rd(bitrd *b, int n) {
    if (n <= 0) return 0;
    if (b->bits - b->pos < (u32)n) {
        b->err = 1;
        b->pos = b->bits;
        return 0;
    }
    u32 v = 0;
    while (n > 0) {
        int off = b->pos & 7, take = 8 - off;
        if (take > n) take = n;
        v = v << take | ((u32)(b->p[b->pos >> 3] >> (8 - off - take)) & ((1u << take) - 1));
        b->pos += take;
        n -= take;
    }
    return v;
}

static void align(bitrd *b) {
    u32 p = (b->pos + 7) & ~7u;
    if (p > b->bits) { b->err = 1; p = b->bits; }
    b->pos = p;
}

static void skip(bitrd *b, u32 n) {
    if (b->bits - b->pos < n) { b->err = 1; b->pos = b->bits; return; }
    b->pos += n;
}

static int huff(bitrd *b, const htree *t) {
    int n = 0;
    for (;;) {
        int c = t->node[n][rd(b, 1)];
        if (c < 0) return -c - 1;
        if (c == 0 || b->err) { b->err = 1; return 0; }
        n = c;
    }
}

/* ───────────── setup ───────────── */

static void build_tree(htree *t, const aac_hbook *bk) {
    int used = 1;
    memset(t, 0, sizeof *t);
    for (int e = 0; e < bk->count; e++) {
        const aac_hcode *h = &bk->codes[e];
        int n = 0;
        for (int i = h->len - 1; i >= 0; i--) {
            int bit = (h->code >> i) & 1;
            if (i == 0) {
                t->node[n][bit] = (s16)-(h->sym + 1);
            } else {
                if (t->node[n][bit] <= 0 && used < TREE_NODES) t->node[n][bit] = (s16)used++;
                n = t->node[n][bit];
            }
        }
    }
}

static void fft_init(fft_plan *f, int n) {
    int bits = 0;
    f->n = n;
    while ((1 << bits) < n) bits++;
    for (int i = 0; i < n; i++) {
        int r = 0;
        for (int k = 0; k < bits; k++) if (i & (1 << k)) r |= 1 << (bits - 1 - k);
        f->rev[i] = (u16)r;
    }
    for (int k = 0; k < n / 2; k++) {
        f->wr[k] = (float)cos(2 * PI * k / n);
        f->wi[k] = (float)-sin(2 * PI * k / n);
    }
}

static void mdct_init(mdct_plan *p, int m) {
    p->m = m;
    fft_init(&p->fft, m / 2);
    for (int n = 0; n < m / 2; n++) {
        double a = -PI * (4 * n + 1) / (4.0 * m), b = -PI * n / m;
        p->pre_r[n] = (float)cos(a);
        p->pre_i[n] = (float)sin(a);
        p->post_r[n] = (float)cos(b);
        p->post_i[n] = (float)sin(b);
    }
}

/* modified Bessel function of the first kind, order 0 */
static double bessel_i0(double x) {
    double sum = 1, term = 1;
    for (int k = 1; k < 50; k++) {
        term *= (x / (2 * k)) * (x / (2 * k));
        sum += term;
        if (term < sum * 1e-17) break;
    }
    return sum;
}

/* rising half of a Kaiser-Bessel-derived window of length 2 * half */
static void kbd_window(float *w, int half, double alpha) {
    double kern[1025], total = 0, acc = 0;
    for (int n = 0; n <= half; n++) {
        double r = (n - half / 2.0) / (half / 2.0);
        kern[n] = bessel_i0(PI * alpha * sqrt(1 - r * r));
        total += kern[n];
    }
    for (int n = 0; n < half; n++) {
        acc += kern[n];
        w[n] = (float)sqrt(acc / total);
    }
}

aac_dec *aac_new(void) {
    aac_dec *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    for (int i = 0; i < 12; i++) build_tree(&d->tree[i], &aac_books[i]);
    for (int i = 0; i < POW43_SIZE; i++) d->pow43[i] = (float)pow(i, 4.0 / 3.0);
    for (int n = 0; n < 1024; n++) d->win_long[0][n] = (float)sin(PI / 2048 * (n + 0.5));
    for (int n = 0; n < 128; n++) d->win_short[0][n] = (float)sin(PI / 256 * (n + 0.5));
    kbd_window(d->win_long[1], 1024, 4);
    kbd_window(d->win_short[1], 128, 6);
    mdct_init(&d->mdct_long, 1024);
    mdct_init(&d->mdct_short, 128);
    aac_reset(d);
    return d;
}

void aac_free(aac_dec *d) { free(d); }

void aac_reset(aac_dec *d) {
    memset(d->overlap, 0, sizeof d->overlap);
    memset(d->prev_shape, 0, sizeof d->prev_shape);
    d->rng = 0x1F2E3D4Cu;
}

/* ───────────── the transform ───────────── */

static void fft(const fft_plan *f, float *re, float *im) {
    int n = f->n;
    for (int i = 0; i < n; i++) {
        int j = f->rev[i];
        if (j > i) {
            float t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (int len = 2; len <= n; len <<= 1) {
        int half = len / 2, step = n / len;
        for (int i = 0; i < n; i += len) {
            for (int j = 0; j < half; j++) {
                float wr = f->wr[j * step], wi = f->wi[j * step];
                int a = i + j, c = a + half;
                float tr = re[c] * wr - im[c] * wi, ti = re[c] * wi + im[c] * wr;
                re[c] = re[a] - tr;
                im[c] = im[a] - ti;
                re[a] += tr;
                im[a] += ti;
            }
        }
    }
}

/* out[0 .. 2m) = (1/m) sum_k x[k] cos(pi/m (n + 1/2 + m/2)(k + 1/2)): the inverse MDCT
 * with the 2/N of the standard */
static void imdct(aac_dec *d, const mdct_plan *p, const float *x, float *out) {
    int m = p->m, l = m / 2, h = m / 2;
    float *re = d->tmp_r, *im = d->tmp_i, *u = d->dct;
    for (int n = 0; n < l; n++) {
        float a = x[2 * n], b = x[m - 1 - 2 * n];
        re[n] = a * p->pre_r[n] - b * p->pre_i[n];
        im[n] = a * p->pre_i[n] + b * p->pre_r[n];
    }
    fft(&p->fft, re, im);
    float scale = 1.0f / m;
    for (int k = 0; k < l; k++) {
        float r = re[k] * p->post_r[k] - im[k] * p->post_i[k];
        float i = re[k] * p->post_i[k] + im[k] * p->post_r[k];
        u[2 * k] = r * scale;
        u[m - 1 - 2 * k] = -i * scale;
    }
    for (int n = 0; n < h; n++) out[n] = u[h + n];
    for (int n = h; n < 3 * h; n++) out[n] = -u[3 * h - 1 - n];
    for (int n = 3 * h; n < 2 * m; n++) out[n] = -u[n - 3 * h];
}

/* windows, overlaps and adds one channel's spectrum into d->pcm[c] */
static void filterbank(aac_dec *d, const ics *x, int c) {
    float *buf = d->buf;
    int prev = d->prev_shape[c], cur = x->ii.shape;
    const float *lp = d->win_long[prev], *lc = d->win_long[cur];
    const float *sp = d->win_short[prev], *sc = d->win_short[cur];
    switch (x->ii.seq) {
    case ONLY_LONG:
        imdct(d, &d->mdct_long, x->spec, buf);
        for (int n = 0; n < 1024; n++) {
            buf[n] *= lp[n];
            buf[1024 + n] *= lc[1023 - n];
        }
        break;
    case LONG_START:
        imdct(d, &d->mdct_long, x->spec, buf);
        for (int n = 0; n < 1024; n++) buf[n] *= lp[n];
        for (int n = 0; n < 128; n++) buf[1472 + n] *= sc[127 - n];
        for (int n = 1600; n < 2048; n++) buf[n] = 0;
        break;
    case LONG_STOP:
        imdct(d, &d->mdct_long, x->spec, buf);
        for (int n = 0; n < 448; n++) buf[n] = 0;
        for (int n = 0; n < 128; n++) buf[448 + n] *= sp[n];
        for (int n = 0; n < 1024; n++) buf[1024 + n] *= lc[1023 - n];
        break;
    default: { /* eight short windows, in the middle of the long one */
        float w[256];
        memset(buf, 0, sizeof d->buf);
        for (int k = 0; k < 8; k++) {
            const float *rise = k ? sc : sp;
            imdct(d, &d->mdct_short, x->spec + k * 128, w);
            float *o = buf + 448 + k * 128;
            for (int n = 0; n < 128; n++) {
                o[n] += w[n] * rise[n];
                o[128 + n] += w[128 + n] * sc[127 - n];
            }
        }
        break;
    }
    }
    for (int n = 0; n < 1024; n++) {
        d->pcm[c][n] = buf[n] + d->overlap[c][n];
        float o = buf[1024 + n];
        d->overlap[c][n] = fabsf(o) < 1e30f ? o : 0;   /* no NaN carried into later frames */
    }
    d->prev_shape[c] = (u8)cur;
}

/* ───────────── one channel stream ───────────── */

static int read_ics_info(bitrd *b, ics_info *ii, int sri) {
    const aac_swb *sw;
    rd(b, 1);   /* reserved */
    ii->seq = (int)rd(b, 2);
    ii->shape = (int)rd(b, 1);
    if (ii->seq == EIGHT_SHORT) {
        ii->max_sfb = (int)rd(b, 4);
        u32 grouping = rd(b, 7);
        ii->windows = 8;
        ii->groups = 1;
        ii->group_len[0] = 1;
        for (int i = 0; i < 7; i++) {
            if (grouping & (0x40u >> i)) ii->group_len[ii->groups - 1]++;
            else ii->group_len[ii->groups++] = 1;
        }
        sw = &aac_swb_short[sri > 11 ? 11 : sri];
    } else {
        ii->max_sfb = (int)rd(b, 6);
        ii->windows = 1;
        ii->groups = 1;
        ii->group_len[0] = 1;
        if (rd(b, 1)) return -1;   /* prediction: Main profile only */
        sw = &aac_swb_long[sri > 11 ? 11 : sri];
    }
    ii->swb = sw->offset;
    ii->num_swb = sw->count;
    return (b->err || ii->max_sfb > ii->num_swb) ? -1 : 0;
}

static int read_sections(bitrd *b, ics *x) {
    int bits = x->ii.seq == EIGHT_SHORT ? 3 : 5, esc = (1 << bits) - 1;
    memset(x->cb, 0, sizeof x->cb);
    for (int g = 0; g < x->ii.groups; g++) {
        int k = 0;
        while (k < x->ii.max_sfb) {
            int cb = (int)rd(b, 4), len = 0, inc;
            if (cb == 12) return -1;
            while ((inc = (int)rd(b, bits)) == esc && !b->err) len += esc;
            len += inc;
            if (b->err || k + len > x->ii.max_sfb) return -1;
            while (len--) x->cb[g][k++] = (u8)cb;
        }
    }
    return 0;
}

static int read_scalefactors(aac_dec *d, bitrd *b, ics *x) {
    const htree *t = &d->tree[0];
    int sf = x->global_gain, is = 0, noise = x->global_gain - 90, noise_first = 1;
    for (int g = 0; g < x->ii.groups; g++) {
        for (int s = 0; s < x->ii.max_sfb; s++) {
            switch (x->cb[g][s]) {
            case ZERO_HCB:
                x->sf[g][s] = 0;
                break;
            case INTENSITY_HCB:
            case INTENSITY_HCB2:
                is += huff(b, t) - 60;
                x->sf[g][s] = is;
                break;
            case NOISE_HCB:
                if (noise_first) {
                    noise += (int)rd(b, 9) - 256;
                    noise_first = 0;
                } else {
                    noise += huff(b, t) - 60;
                }
                x->sf[g][s] = noise;
                break;
            default:
                sf += huff(b, t) - 60;
                if (sf < 0 || sf > 255) return -1;
                x->sf[g][s] = sf;
                break;
            }
            if (b->err) return -1;
        }
    }
    return 0;
}

static int read_tns(bitrd *b, ics *x) {
    int sh = x->ii.seq == EIGHT_SHORT;
    for (int w = 0; w < x->ii.windows; w++) {
        x->tns_nf[w] = (u8)rd(b, sh ? 1 : 2);
        if (!x->tns_nf[w]) continue;
        x->tns_res[w] = (u8)rd(b, 1);
        for (int f = 0; f < x->tns_nf[w]; f++) {
            x->tns_len[w][f] = (u8)rd(b, sh ? 4 : 6);
            x->tns_ord[w][f] = (u8)rd(b, sh ? 3 : 5);
            if (!x->tns_ord[w][f]) continue;
            x->tns_dir[w][f] = (u8)rd(b, 1);
            int compress = (int)rd(b, 1);
            int bits = x->tns_res[w] + 3 - compress;
            for (int i = 0; i < x->tns_ord[w][f]; i++) {
                int v = (int)rd(b, bits);
                if (v & (1 << (bits - 1))) v -= 1 << bits;
                x->tns_coef[w][f][i] = (s8)v;
            }
        }
    }
    return b->err ? -1 : 0;
}

static int read_spectral(aac_dec *d, bitrd *b, ics *x) {
    const ics_info *ii = &x->ii;
    int w0 = 0, wstride = ii->seq == EIGHT_SHORT ? 128 : 0;
    memset(x->q, 0, sizeof x->q);
    for (int g = 0; g < ii->groups; g++) {
        for (int s = 0; s < ii->max_sfb; s++) {
            int cb = x->cb[g][s];
            if (cb == ZERO_HCB || cb > ESC_HCB) continue;
            const htree *t = &d->tree[cb];
            int dim = book_shape[cb].dim, sign = book_shape[cb].sign, lav = book_shape[cb].lav;
            int mod = sign ? 2 * lav + 1 : lav + 1;
            for (int w = w0; w < w0 + ii->group_len[g]; w++) {
                s32 *q = x->q + w * wstride;
                for (int k = ii->swb[s]; k < ii->swb[s + 1]; k += dim) {
                    int sym = huff(b, t), v[4];
                    for (int j = dim - 1; j >= 0; j--) {
                        v[j] = sym % mod - (sign ? lav : 0);
                        sym /= mod;
                    }
                    if (!sign) {
                        for (int j = 0; j < dim; j++)
                            if (v[j] && rd(b, 1)) v[j] = -v[j];
                    }
                    if (cb == ESC_HCB) {
                        for (int j = 0; j < 2; j++) {
                            if (v[j] != 16 && v[j] != -16) continue;
                            int n = 0;
                            while (rd(b, 1) && !b->err) if (++n > 8) return -1;
                            int mag = (1 << (n + 4)) + (int)rd(b, n + 4);
                            v[j] = v[j] < 0 ? -mag : mag;
                        }
                    }
                    if (b->err) return -1;
                    for (int j = 0; j < dim; j++) q[k + j] = v[j];
                }
            }
        }
        w0 += ii->group_len[g];
    }
    return 0;
}

/* individual_channel_stream: common is set inside a pair sharing its ics_info */
static int read_ics(aac_dec *d, bitrd *b, ics *x, int common, int sri) {
    x->global_gain = (int)rd(b, 8);
    if (!common && read_ics_info(b, &x->ii, sri)) return -1;
    if (read_sections(b, x) || read_scalefactors(d, b, x)) return -1;
    x->pulse = (int)rd(b, 1);
    if (x->pulse) {
        if (x->ii.seq == EIGHT_SHORT) return -1;
        x->pulse_n = (int)rd(b, 2) + 1;
        x->pulse_start = (int)rd(b, 6);
        for (int i = 0; i < x->pulse_n; i++) {
            x->pulse_off[i] = (int)rd(b, 5);
            x->pulse_amp[i] = (int)rd(b, 4);
        }
    }
    x->tns = (int)rd(b, 1);
    if (x->tns && read_tns(b, x)) return -1;
    if (rd(b, 1)) return -1;   /* gain control: SSR profile only */
    return read_spectral(d, b, x);
}

static float sf_gain(int sf) {   /* 2^((sf - 100) / 4) */
    static const float frac[4] = {1.0f, 1.18920712f, 1.41421356f, 1.68179283f};
    return ldexpf(frac[sf & 3], (sf >> 2) - 25);
}

/* pulse data, inverse quantization and scaling into x->spec; noise and intensity bands
 * stay zero for now */
static int dequantize(aac_dec *d, ics *x) {
    const ics_info *ii = &x->ii;
    if (x->pulse) {
        if (x->pulse_start >= ii->num_swb) return -1;
        int k = ii->swb[x->pulse_start];
        for (int i = 0; i < x->pulse_n; i++) {
            k += x->pulse_off[i];
            if (k >= AAC_FRAME) return -1;
            x->q[k] += x->q[k] > 0 ? x->pulse_amp[i] : -x->pulse_amp[i];
        }
    }
    memset(x->spec, 0, sizeof x->spec);
    int w0 = 0, wstride = ii->seq == EIGHT_SHORT ? 128 : 0;
    for (int g = 0; g < ii->groups; g++) {
        for (int s = 0; s < ii->max_sfb; s++) {
            int cb = x->cb[g][s];
            if (cb == ZERO_HCB || cb > ESC_HCB) continue;
            float gain = sf_gain(x->sf[g][s]);
            for (int w = w0; w < w0 + ii->group_len[g]; w++) {
                const s32 *q = x->q + w * wstride;
                float *o = x->spec + w * wstride;
                for (int k = ii->swb[s]; k < ii->swb[s + 1]; k++) {
                    s32 v = q[k], a = v < 0 ? -v : v;
                    float m = a < POW43_SIZE ? d->pow43[a] : powf((float)a, 4.0f / 3.0f);
                    o[k] = (v < 0 ? -m : m) * gain;
                }
            }
        }
        w0 += ii->group_len[g];
    }
    return 0;
}

static float noise_sample(aac_dec *d) {
    d->rng = d->rng * 1664525u + 1013904223u;
    return (float)(s32)d->rng * (1.0f / 2147483648.0f);
}

/* perceptual noise substitution: random values with the band's energy */
static void noise_band(aac_dec *d, float *o, int n, int nrg) {
    float e = 0;
    for (int i = 0; i < n; i++) {
        o[i] = noise_sample(d);
        e += o[i] * o[i];
    }
    if (e <= 0) return;
    float scale = ldexpf(1.0f, 0) * powf(2.0f, 0.25f * (float)nrg) / sqrtf(e);
    for (int i = 0; i < n; i++) o[i] *= scale;
}

/* fills the noise bands of x; where both channels of a pair are noise and mid/side is
 * on, the right channel gets the left one's noise (ms set, from points to the left) */
static void apply_pns(aac_dec *d, ics *x, const ics *from, const u8 (*ms)[MAX_SFB]) {
    const ics_info *ii = &x->ii;
    int w0 = 0, wstride = ii->seq == EIGHT_SHORT ? 128 : 0;
    for (int g = 0; g < ii->groups; g++) {
        for (int s = 0; s < ii->max_sfb; s++) {
            if (x->cb[g][s] != NOISE_HCB) continue;
            int lo = ii->swb[s], n = ii->swb[s + 1] - lo;
            for (int w = w0; w < w0 + ii->group_len[g]; w++) {
                float *o = x->spec + w * wstride + lo;
                if (from && ms && ms[g][s] && from->cb[g][s] == NOISE_HCB) {
                    const float *src = from->spec + w * wstride + lo;
                    float e = 0;
                    for (int i = 0; i < n; i++) e += src[i] * src[i];
                    float scale = e > 0 ? powf(2.0f, 0.25f * (float)x->sf[g][s]) / sqrtf(e) : 0;
                    for (int i = 0; i < n; i++) o[i] = src[i] * scale;
                } else {
                    noise_band(d, o, n, x->sf[g][s]);
                }
            }
        }
        w0 += ii->group_len[g];
    }
}

static void apply_tns(ics *x, int sri) {
    const ics_info *ii = &x->ii;
    int sh = ii->seq == EIGHT_SHORT;
    int mb = sh ? tns_max_bands_short[sri] : tns_max_bands_long[sri];
    int max_order = sh ? 7 : 12;
    if (mb > ii->max_sfb) mb = ii->max_sfb;
    if (!x->tns) return;
    for (int w = 0; w < ii->windows; w++) {
        float *spec = x->spec + (sh ? w * 128 : 0);
        int bottom = ii->num_swb;
        for (int f = 0; f < x->tns_nf[w]; f++) {
            int top = bottom;
            bottom = top - x->tns_len[w][f];
            if (bottom < 0) bottom = 0;
            int order = x->tns_ord[w][f];
            if (order > max_order) order = max_order;
            if (!order) continue;
            /* coefficients to reflection coefficients to an LPC filter */
            int res = x->tns_res[w] + 3;
            float iq = (float)(((1 << (res - 1)) - 0.5) / (PI / 2));
            float iq_neg = (float)(((1 << (res - 1)) + 0.5) / (PI / 2));
            float k[32], a[33], t[33];
            for (int i = 0; i < order; i++) {
                int c = x->tns_coef[w][f][i];
                k[i] = sinf((float)c / (c >= 0 ? iq : iq_neg));
            }
            a[0] = 1;
            for (int m = 1; m <= order; m++) {
                for (int i = 1; i < m; i++) t[i] = a[i] + k[m - 1] * a[m - i];
                for (int i = 1; i < m; i++) a[i] = t[i];
                a[m] = k[m - 1];
            }
            int lo = bottom < mb ? bottom : mb, hi = top < mb ? top : mb;
            int start = ii->swb[lo], end = ii->swb[hi];
            int size = end - start;
            if (size <= 0) continue;
            int inc = 1, pos = start;
            if (x->tns_dir[w][f]) { inc = -1; pos = end - 1; }
            float state[32] = {0};
            for (int i = 0; i < size; i++, pos += inc) {
                float y = spec[pos];
                for (int j = 0; j < order; j++) y -= a[j + 1] * state[j];
                for (int j = order - 1; j > 0; j--) state[j] = state[j - 1];
                state[0] = y;
                spec[pos] = y;
            }
        }
    }
}

/* ───────────── elements ───────────── */

static int new_channel(aac_dec *d, int role) {
    if (d->nch >= AAC_MAX_CH) return -1;
    d->role[d->nch] = (u8)role;
    return d->nch++;
}

static int decode_single(aac_dec *d, bitrd *b, int sri, int role) {
    ics *x = &d->ch[0];
    rd(b, 4);   /* element instance tag */
    if (read_ics(d, b, x, 0, sri) || dequantize(d, x)) return -1;
    if (role == ID_LFE && x->ii.seq == EIGHT_SHORT) return -1;
    apply_pns(d, x, NULL, NULL);
    apply_tns(x, sri);
    int c = new_channel(d, role);
    if (c >= 0) filterbank(d, x, c);
    return 0;
}

static int decode_pair(aac_dec *d, bitrd *b, int sri) {
    ics *l = &d->ch[0], *r = &d->ch[1];
    u8 ms[8][MAX_SFB];
    int ms_present = 0;
    rd(b, 4);
    int common = (int)rd(b, 1);
    memset(ms, 0, sizeof ms);
    if (common) {
        if (read_ics_info(b, &l->ii, sri)) return -1;
        r->ii = l->ii;
        ms_present = (int)rd(b, 2);
        if (ms_present == 3) return -1;
        for (int g = 0; g < l->ii.groups; g++)
            for (int s = 0; s < l->ii.max_sfb; s++)
                ms[g][s] = (u8)(ms_present == 2 ? 1 : ms_present == 1 ? rd(b, 1) : 0);
    }
    if (read_ics(d, b, l, common, sri) || read_ics(d, b, r, common, sri)) return -1;
    if (dequantize(d, l) || dequantize(d, r)) return -1;
    apply_pns(d, l, NULL, NULL);
    apply_pns(d, r, l, common ? ms : NULL);
    if (common) {
        const ics_info *ii = &l->ii;
        int w0 = 0, wstride = ii->seq == EIGHT_SHORT ? 128 : 0;
        for (int g = 0; g < ii->groups; g++) {
            for (int s = 0; s < ii->max_sfb; s++) {
                int rcb = r->cb[g][s], lcb = l->cb[g][s];
                int lo = ii->swb[s], hi = ii->swb[s + 1];
                for (int w = w0; w < w0 + ii->group_len[g]; w++) {
                    float *ls = l->spec + w * wstride, *rs = r->spec + w * wstride;
                    if (rcb == INTENSITY_HCB || rcb == INTENSITY_HCB2) {
                        float sc = powf(0.5f, 0.25f * (float)r->sf[g][s]);
                        if (rcb == INTENSITY_HCB2) sc = -sc;
                        if (ms[g][s]) sc = -sc;   /* also when mid/side is on in every band */
                        for (int k = lo; k < hi; k++) rs[k] = ls[k] * sc;
                    } else if (ms[g][s] && rcb != NOISE_HCB && lcb != NOISE_HCB) {
                        for (int k = lo; k < hi; k++) {
                            float m = ls[k], sd = rs[k];
                            ls[k] = m + sd;
                            rs[k] = m - sd;
                        }
                    }
                }
            }
            w0 += ii->group_len[g];
        }
    }
    apply_tns(l, sri);
    apply_tns(r, sri);
    int cl = new_channel(d, ID_CPE), cr = new_channel(d, ID_CPE);
    if (cl >= 0) filterbank(d, l, cl);
    if (cr >= 0) filterbank(d, r, cr);
    return 0;
}

/* a coupling channel: read so the elements after it can be, but not mixed in */
static int skip_coupling(aac_dec *d, bitrd *b, int sri) {
    ics *x = &d->cce;
    rd(b, 4);
    int ind_sw = (int)rd(b, 1);
    int coupled = (int)rd(b, 3) + 1, lists = 0;
    for (int i = 0; i < coupled; i++) {
        lists++;
        int is_cpe = (int)rd(b, 1);
        rd(b, 4);
        if (is_cpe) {
            int cl = (int)rd(b, 1), cr = (int)rd(b, 1);
            if (cl && cr) lists++;
        }
    }
    rd(b, 4);   /* domain, gain sign, gain scale */
    if (read_ics(d, b, x, 0, sri)) return -1;
    for (int c = 1; c < lists; c++) {
        int common_gain = ind_sw ? 1 : (int)rd(b, 1);
        if (common_gain) {
            huff(b, &d->tree[0]);
        } else {
            for (int g = 0; g < x->ii.groups; g++)
                for (int s = 0; s < x->ii.max_sfb; s++)
                    if (x->cb[g][s] != ZERO_HCB) huff(b, &d->tree[0]);
        }
    }
    return b->err ? -1 : 0;
}

static void skip_pce(bitrd *b) {
    rd(b, 4 + 2 + 4);
    int front = (int)rd(b, 4), side = (int)rd(b, 4), back = (int)rd(b, 4);
    int lfe = (int)rd(b, 2), assoc = (int)rd(b, 3), cc = (int)rd(b, 4);
    if (rd(b, 1)) rd(b, 4);   /* mono mixdown */
    if (rd(b, 1)) rd(b, 4);   /* stereo mixdown */
    if (rd(b, 1)) rd(b, 3);   /* matrix mixdown */
    skip(b, (u32)(front + side + back) * 5 + (u32)lfe * 4 + (u32)assoc * 4 + (u32)cc * 5);
    align(b);
    skip(b, rd(b, 8) * 8);    /* comment */
}

static int raw_data_block(aac_dec *d, bitrd *b, int sri) {
    for (;;) {
        int id = (int)rd(b, 3);
        if (b->err) return -1;
        switch (id) {
        case ID_SCE:
        case ID_LFE:
            if (decode_single(d, b, sri, id)) return -1;
            break;
        case ID_CPE:
            if (decode_pair(d, b, sri)) return -1;
            break;
        case ID_CCE:
            if (skip_coupling(d, b, sri)) return -1;
            break;
        case ID_DSE: {
            rd(b, 4);
            int byte_align = (int)rd(b, 1);
            u32 n = rd(b, 8);
            if (n == 255) n += rd(b, 8);
            if (byte_align) align(b);
            skip(b, n * 8);
            break;
        }
        case ID_PCE:
            skip_pce(b);
            break;
        case ID_FIL: {
            u32 n = rd(b, 4);
            if (n == 15) n += rd(b, 8) - 1;
            skip(b, n * 8);   /* extension payloads (SBR among them) aren't used */
            break;
        }
        default:
            align(b);
            return b->err ? -1 : 0;
        }
    }
}

static s16 clip16(float v) {
    if (v != v) return 0;   /* a broken stream's noise or intensity scale can reach NaN */
    if (v >= 32767.0f) return 32767;
    if (v <= -32768.0f) return -32768;
    return (s16)(int)floorf(v + 0.5f);
}

/* the channels of one block as stereo: a lone channel goes to both sides; more than
 * two (centre first, then front pairs, surrounds, LFE) are mixed down */
static void output(aac_dec *d, s16 *left, s16 *right) {
    if (d->nch == 1) {
        for (int n = 0; n < AAC_FRAME; n++) left[n] = right[n] = clip16(d->pcm[0][n]);
        return;
    }
    if (d->nch == 2) {
        for (int n = 0; n < AAC_FRAME; n++) {
            left[n] = clip16(d->pcm[0][n]);
            right[n] = clip16(d->pcm[1][n]);
        }
        return;
    }
    /* the side each channel goes to: centre and other lone channels to both at -3 dB,
     * pairs left and right; LFE dropped */
    float gl[AAC_MAX_CH], gr[AAC_MAX_CH], tl = 0, tr = 0;
    for (int c = 0; c < d->nch; c++) {
        gl[c] = gr[c] = 0;
        if (d->role[c] == ID_LFE) continue;
        if (d->role[c] == ID_CPE) {
            int first = c == 0 || d->role[c - 1] != ID_CPE;
            for (int k = c - 1; k >= 0 && d->role[k] == ID_CPE; k--) first = !first;
            if (first) gl[c] = 1; else gr[c] = 1;
        } else {
            gl[c] = gr[c] = 0.70710678f;
        }
        tl += gl[c];
        tr += gr[c];
    }
    float nl = tl > 1 ? 1 / tl : 1, nr = tr > 1 ? 1 / tr : 1;
    for (int n = 0; n < AAC_FRAME; n++) {
        float l = 0, r = 0;
        for (int c = 0; c < d->nch; c++) {
            l += gl[c] * d->pcm[c][n];
            r += gr[c] * d->pcm[c][n];
        }
        left[n] = clip16(l * nl);
        right[n] = clip16(r * nr);
    }
}

int aac_decode_adts(aac_dec *d, const u8 *data, u32 len, s16 *left, s16 *right, u32 max,
                    aac_info *info) {
    bitrd b = {data, len * 8u, 0, 0};
    aac_info dummy;
    if (!info) info = &dummy;
    memset(info, 0, sizeof *info);
    if (len < 7 || rd(&b, 12) != 0xFFF) return -1;
    rd(&b, 3);   /* ID, layer */
    int protection_absent = (int)rd(&b, 1);
    int profile = (int)rd(&b, 2);
    int sri = (int)rd(&b, 4);
    rd(&b, 1);
    int config = (int)rd(&b, 3);
    rd(&b, 4);
    u32 frame_len = rd(&b, 13);
    rd(&b, 11);
    int blocks = (int)rd(&b, 2) + 1;
    if (sri > 12) return -1;
    info->sample_rate = sample_rates[sri];
    info->channels = config == 7 ? 8 : config;
    info->frame_bytes = frame_len;
    if (profile != 1) return -1;   /* 1 is LC */
    if (frame_len < 7 || frame_len > len) return -1;
    b.bits = frame_len * 8;
    if (!protection_absent) skip(&b, (u32)(blocks - 1) * 16 + 16);
    int done = 0;
    for (int blk = 0; blk < blocks; blk++) {
        d->nch = 0;
        if (raw_data_block(d, &b, sri)) return -1;
        if (!protection_absent && blocks > 1) skip(&b, 16);
        if (!d->nch) continue;
        if (!config) info->channels = d->nch;
        if ((u32)(done + 1) * AAC_FRAME > max) break;
        output(d, left + done * AAC_FRAME, right + done * AAC_FRAME);
        done++;
    }
    info->blocks = done;
    return done * AAC_FRAME;
}

/* ───────────── save states ─────────────
 * What carries from one frame to the next: the overlap, window shapes, the channel
 * layout and the noise generator. */
#define AAC_STATE_SIZE (sizeof(float) * AAC_MAX_CH * AAC_FRAME * 2 + AAC_MAX_CH * 2 + 8)

size_t aac_state_size(void) { return AAC_STATE_SIZE; }

void aac_state_save(const aac_dec *d, u8 *out) {
    u8 *p = out;
    memcpy(p, d->overlap, sizeof d->overlap), p += sizeof d->overlap;
    memcpy(p, d->pcm, sizeof d->pcm), p += sizeof d->pcm;
    memcpy(p, d->prev_shape, AAC_MAX_CH), p += AAC_MAX_CH;
    memcpy(p, d->role, AAC_MAX_CH), p += AAC_MAX_CH;
    s32 nch = d->nch;
    memcpy(p, &nch, 4), p += 4;
    memcpy(p, &d->rng, 4);
}

int aac_state_load(aac_dec *d, const u8 *in) {
    const u8 *p = in + sizeof d->overlap + sizeof d->pcm + AAC_MAX_CH * 2;
    s32 nch;
    memcpy(&nch, p, 4);
    if (nch < 0 || nch > AAC_MAX_CH) return -1;
    p = in;
    memcpy(d->overlap, p, sizeof d->overlap), p += sizeof d->overlap;
    memcpy(d->pcm, p, sizeof d->pcm), p += sizeof d->pcm;
    memcpy(d->prev_shape, p, AAC_MAX_CH), p += AAC_MAX_CH;
    memcpy(d->role, p, AAC_MAX_CH), p += AAC_MAX_CH + 4;
    for (int i = 0; i < AAC_MAX_CH; i++) d->prev_shape[i] &= 1;
    d->nch = nch;
    memcpy(&d->rng, p, 4);
    return 0;
}
