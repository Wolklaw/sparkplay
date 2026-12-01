/* Spark Play 3DS core: dsp::DSP, the audio processor.
 *
 * A game loads the audio firmware (LoadComponent), then talks to it through pipes: it
 * writes a state command to the audio pipe (2), and the firmware answers with the
 * addresses of its structures in DSP memory (3dbrew, "DSP Memory Region"). Those live
 * twice, in two regions; the game fills one each audio frame and stamps it with a frame
 * counter, so the newer counter marks the configuration to use.
 *
 * We don't run the firmware; this file does its job. Every audio frame (160 samples at
 * 32728 Hz) it reads the configuration the game changed (each change carries a dirty
 * flag, which we clear), steps every playing source through its queue of buffers
 * (PCM8, PCM16 or DSP-ADPCM, mono or stereo), resamples, filters and mixes them, writes
 * each source's status back, and fires the pipe interrupt. The layouts follow libctru's
 * documented NDSP structures. Effects on the auxiliary buses aren't mixed. */
#include "n3ds.h"
#include <math.h>
#include <string.h>
#include "aac.h"

#define PIPE_AUDIO 2
#define PIPE_BINARY 3             /* the AAC decoder's requests and responses */
#define IRQ_PIPE 2

/* DSP data memory words map to the ARM at 0x1FF40000 + word * 2 */
#define DSP_TO_ARM(w) (0x1FF40000u + (u32)(w) * 2)
#define REGION1_OFFSET 0x20000u   /* region 1 sits this far after region 0 */

#define FRAME_SAMPLES 160
#define FRAME_TICKS (FRAME_SAMPLES * 8192ull)   /* the DSP runs at the ARM clock / 8192 */

/* The structure addresses the audio firmware reports, in order (3dbrew) */
enum { ST_COUNTER, ST_CONFIGS, ST_STATUSES, ST_COEFS, ST_DSPCONFIG, ST_DSPSTATUS, ST_FINAL,
       ST_AUXMIX };
static const u16 audio_structs[15] = {
    0xBFFF, /* frame counter */
    0x9E92, /* source configurations, 24 x 0xC0 bytes */
    0x8680, /* source statuses, 24 x 12 bytes */
    0xA792, /* ADPCM coefficients, 24 x 16 halfwords */
    0x9430, /* DSP configuration */
    0x8400, /* DSP status */
    0x8540, /* final samples, 160 stereo */
    0x9492, /* intermediate mix samples: the aux buses, for the game's effects */
    0x8710, /* compressor table */
    0x8410, /* debug */
    0xA912, 0xAA12, 0xAAD2, 0xAC52, 0xAC5C,
};

/* Source configuration: offsets and dirty flags */
#define SC_SIZE 0xC0
#define SC_FLAGS 0x00
#define SC_MIX 0x04          /* 12 floats: main, aux 0, aux 1; 4 speakers each */
#define SC_RATE 0x34
#define SC_INTERP 0x38
#define SC_FILTER 0x3A
#define SC_MONO 0x3C
#define SC_BIQUAD 0x40
#define SC_ACTIVE 0x4A       /* bit n: queue slot n holds a new buffer */
#define SC_QUEUE 0x4C        /* 4 x 0x14: paddr, count, ADPCM ps + history, has ADPCM, loop, seq */
#define SC_PLAY 0xA0
#define SC_SYNC 0xA2
#define SC_PADDR 0xAC        /* the first buffer, given straight in the configuration */
#define SC_COUNT 0xB0
#define SC_FORMAT 0xB4
#define SC_ADPCM 0xB6
#define SC_MORE 0xBC         /* bit 0 ADPCM state given, bit 1 looping */
#define SC_SEQ 0xBE

#define CF_COEFS 0x00000004u
#define CF_FIRST 0x40000000u
#define CF_PLAY 0x00010000u
#define CF_RATE 0x00040000u
#define CF_QUEUE 0x00080000u
#define CF_FORMAT 0x00200000u
#define CF_FILTER 0x00400000u
#define CF_MONO 0x00800000u
#define CF_BIQUAD 0x01000000u
#define CF_MIX 0x0E000000u
#define CF_SYNC 0x10000000u

#define STATUS_SIZE 12

/* The DSP configuration (libctru's DspMasterStatus): offsets and dirty flags */
#define DC_SIZE 0xC4
#define DC_FLAGS 0x00
#define DC_VOLUME 0x04
#define DC_AUX_RETURN 0x08   /* 2 floats */
#define DC_AUX_BYPASS 0x24   /* 2 halfwords */
#define DC_AUX_ENABLE 0x28   /* 2 halfwords */
#define DF_VOLUME 0x00010000u
#define DF_AUX_BYPASS(i) (0x00000040u << (i))
#define DF_AUX_ENABLE(i) (0x00000100u << (i))
#define DF_AUX_RETURN(i) (0x01000000u << (i))

/* The intermediate mix: each aux bus's frame as 32-bit samples, one block of 160 per speaker
 * (front left, front right, back left, back right). Unlike the DSP's other 32-bit values these
 * are in the ARM's order, since the game's code works on them directly. The DSP hands a bus over through it each frame, the game runs
 * its effects (reverb, delay) over the samples where they are, and the next frame mixes what's
 * there back into the main bus. */
#define AUXMIX_BUS (4 * FRAME_SAMPLES * 4)

static void reply(u32 *cmd, u32 id, int normal, int translate, u32 rc) {
    cmd[0] = IPC_HDR(id, normal, translate);
    cmd[1] = rc;
}

static void pipe_push(n3ds_dsp *d, int pipe, const void *data, u32 len) {
    if (pipe < 0 || pipe >= 4) return;
    u32 room = sizeof d->pipe[pipe] - d->pipe_len[pipe];
    if (len > room) len = room;
    memcpy(d->pipe[pipe] + d->pipe_len[pipe], data, len);
    d->pipe_len[pipe] += len;
}

static u32 pipe_pop(n3ds_dsp *d, int pipe, void *out, u32 want) {
    if (pipe < 0 || pipe >= 4) return 0;
    u32 n = want < d->pipe_len[pipe] ? want : d->pipe_len[pipe];
    memcpy(out, d->pipe[pipe], n);
    memmove(d->pipe[pipe], d->pipe[pipe] + n, d->pipe_len[pipe] - n);
    d->pipe_len[pipe] -= n;
    return n;
}

static void src_reset(n3ds_dsp_src *c);

static void irq(n3ds *s, int type, int channel) {
    if (type < 0 || type >= 3 || channel < 0 || channel >= 4) return;
    u16 ev = s->audio.irq_obj[type][channel];
    if (ev) kernel_signal_event(s, ev);
}

/* The binary pipe carries 32-byte requests to the firmware's AAC decoder:
 *   u16 codec (1 = AAC), u16 command (0 = initialize, 1 = decode, 2 = shut down),
 *   u32 unused, then for decode: u32 source address, u32 source size (one ADTS frame),
 *   u32 left and right destination addresses (physical), then a virtual address and a
 *   sample count we don't need.
 * The answer is 32 bytes back on the same pipe: the codec and command, a result (0 is
 * fine), then for decode the sample rate as a code, the channels, the bytes read, two
 * words left 0 and the samples written per channel. Games we've run only use 48 kHz
 * (code 0); the other codes follow the AAC rate order and haven't been seen. */
static u32 aac_rate_code(int hz) {
    static const int rates[9] = {48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000};
    for (u32 i = 0; i < 9; i++) if (rates[i] == hz) return i;
    return 0;
}

static void aac_request(n3ds *s, const u8 *req, u32 len) {
    n3ds_dsp *d = &s->audio;
    u8 r[32] = {0};
    u16 cmd;
    if (len < 4) return;
    memcpy(r, req, 4);
    memcpy(&cmd, req + 2, 2);
    if (cmd == 0 || cmd == 2) {
        if (d->aac) aac_reset(d->aac);
    } else if (cmd == 1 && len >= 24) {
        u32 src, size, dst[2], result = 1, rate = 0, ch = 0, used = 0, samples = 0;
        memcpy(&src, req + 8, 4);
        memcpy(&size, req + 12, 4);
        memcpy(dst, req + 16, 8);
        if (!d->aac) d->aac = aac_new();
        const u8 *in = size <= 0x10000 ? mem_phys(s, src, size) : NULL;
        u8 *out_l = mem_phys(s, dst[0], AAC_FRAME * 2), *out_r = mem_phys(s, dst[1], AAC_FRAME * 2);
        if (d->aac && in && out_l && out_r) {
            s16 left[AAC_FRAME], right[AAC_FRAME];
            aac_info info;
            int n = aac_decode_adts(d->aac, in, size, left, right, AAC_FRAME, &info);
            if (n >= 0) {
                result = 0;
            } else {   /* a broken frame plays as silence */
                n = AAC_FRAME;
                memset(left, 0, sizeof left);
                memset(right, 0, sizeof right);
            }
            memcpy(out_l, left, (size_t)n * 2);
            memcpy(out_r, right, (size_t)n * 2);
            rate = aac_rate_code(info.sample_rate);
            ch = (u32)info.channels;
            used = info.frame_bytes;
            samples = (u32)n;
        }
        memcpy(r + 4, &result, 4);
        memcpy(r + 8, &rate, 4);
        memcpy(r + 12, &ch, 4);
        memcpy(r + 16, &used, 4);
        memcpy(r + 28, &samples, 4);
    }
    pipe_push(d, PIPE_BINARY, r, sizeof r);
    irq(s, IRQ_PIPE, PIPE_BINARY);
}

/* The game wrote to a pipe: the audio pipe takes state commands */
static void pipe_write(n3ds *s, int pipe, const u8 *data, u32 len) {
    n3ds_dsp *d = &s->audio;
    if (pipe == PIPE_BINARY) {
        aac_request(s, data, len);
        return;
    }
    if (pipe != PIPE_AUDIO || len < 2) return;
    u16 state;   /* a 16-bit state; the rest of the write is padding */
    memcpy(&state, data, 2);
    switch (state) {
    case 0: { /* initialize: answer with the structure addresses */
        u16 msg[16];
        msg[0] = 15;
        memcpy(msg + 1, audio_structs, sizeof audio_structs);
        d->pipe_len[PIPE_AUDIO] = 0;
        pipe_push(d, PIPE_AUDIO, msg, sizeof msg);
        for (int i = 0; i < N3DS_DSP_SOURCES; i++) src_reset(&d->src[i]);
        d->volume = 1.0f;
        d->aux_on[0] = d->aux_on[1] = d->aux_bypass[0] = d->aux_bypass[1] = 0;
        d->aux_return[0] = d->aux_return[1] = 1.0f;
        d->have_counter = 0;
        d->next_frame = n3ds_now(s) + FRAME_TICKS;
        d->running = 1;
        break;
    }
    case 1:   /* shutdown */
        d->running = 0;
        break;
    case 2:   /* wake up */
        if (!d->running) d->next_frame = n3ds_now(s) + FRAME_TICKS;
        d->running = 1;
        break;
    case 3:   /* sleep */
        d->running = 0;
        break;
    }
    irq(s, IRQ_PIPE, PIPE_AUDIO);
}

/* ───────────── the mixer ───────────── */

static u16 rd16(const u8 *p) { u16 v; memcpy(&v, p, 2); return v; }
static u32 rd32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static float rdf(const u8 *p) { float v; memcpy(&v, p, 4); return v; }
static void wr16(u8 *p, u16 v) { memcpy(p, &v, 2); }
static void wr32(u8 *p, u32 v) { memcpy(p, &v, 4); }
/* the DSP keeps 32-bit addresses and counts as two halfwords, high one first */
static u32 swap_halves(u32 v) { return v << 16 | v >> 16; }

static u8 *region(n3ds *s, int which, int reg, u32 len) {
    return mem_phys(s, DSP_TO_ARM(audio_structs[which]) + (reg ? REGION1_OFFSET : 0), len);
}

static s16 clamp16(s32 v) { return (s16)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }

static void src_reset(n3ds_dsp_src *c) {
    u16 sync = c->sync;
    memset(c, 0, sizeof *c);
    c->sync = sync;
    c->rate = 1.0f;
    c->mix[0] = c->mix[1] = 1.0f;
    c->format = 1 | 1 << 2;   /* mono PCM16 */
}

static void start_buffer(n3ds_dsp_src *c, const n3ds_dsp_buf *b) {
    c->cur = *b;
    c->have_cur = 1;
    c->pos = 0;
    if (b->has_adpcm) {
        c->ps = b->adpcm_ps;
        c->hist[0] = b->adpcm_h[0];
        c->hist[1] = b->adpcm_h[1];
    }
    c->changed = 1;
}

/* The current buffer ran out: loop it, or move to the queued one that comes next */
static void next_buffer(n3ds_dsp_src *c) {
    if (c->cur.looping) {
        start_buffer(c, &c->cur);
        c->changed = 0;   /* the same buffer again */
        return;
    }
    c->last_seq = c->cur.seq;
    c->have_cur = 0;
    c->changed = 1;
    int best = -1;
    for (int i = 0; i < c->queued; i++)
        if (best < 0 || (u16)(c->queue[i].seq - c->cur.seq) < (u16)(c->queue[best].seq - c->cur.seq))
            best = i;
    if (best < 0) return;
    n3ds_dsp_buf b = c->queue[best];
    c->queue[best] = c->queue[--c->queued];
    start_buffer(c, &b);
}

/* The next sample of a source (both channels); silence once its buffers run out */
static void fetch(n3ds *s, n3ds_dsp_src *c, s16 out[2]) {
    out[0] = out[1] = 0;
    for (int tries = 0; c->have_cur && c->pos >= c->cur.count; tries++) {
        if (tries == 8) {   /* empty buffers looping into each other */
            c->have_cur = 0;
            return;
        }
        next_buffer(c);
    }
    if (!c->have_cur) return;
    u32 n = c->pos++;
    int stereo = (c->format & 3) == 2;
    switch (c->format >> 2 & 3) {
    case 0: {   /* PCM8 */
        u8 *p = mem_phys(s, c->cur.paddr + n * (stereo ? 2 : 1), stereo ? 2 : 1);
        if (!p) break;
        out[0] = (s16)((s8)p[0] * 256);
        out[1] = stereo ? (s16)((s8)p[1] * 256) : out[0];
        break;
    }
    case 1: {   /* PCM16 */
        u8 *p = mem_phys(s, c->cur.paddr + n * (stereo ? 4 : 2), stereo ? 4 : 2);
        if (!p) break;
        out[0] = (s16)rd16(p);
        out[1] = stereo ? (s16)rd16(p + 2) : out[0];
        break;
    }
    case 2: {   /* DSP-ADPCM: 8-byte frames, a header byte then 14 four-bit samples */
        u32 frame = n / 14, i = n % 14;
        u8 *p = mem_phys(s, c->cur.paddr + frame * 8, 8);
        if (!p) break;
        if (i == 0) c->ps = p[0];
        u8 byte = p[1 + i / 2];
        s32 nib = i & 1 ? byte & 15 : byte >> 4;
        if (nib >= 8) nib -= 16;
        int k = c->ps >> 4 & 7;
        s32 v = ((nib << (c->ps & 15)) << 11) + 1024 + c->coef[k * 2] * c->hist[0] +
                c->coef[k * 2 + 1] * c->hist[1];
        s16 x = clamp16(v >> 11);
        c->hist[1] = c->hist[0];
        c->hist[0] = x;
        out[0] = out[1] = x;
        break;
    }
    default:
        break;
    }
}

/* The biquad, per channel */
static float filter(n3ds_dsp_src *c, int ch, float x) {
    if (c->filters & 2) {
        float y = (c->biquad[4] * x + c->biquad[3] * c->bq_x[ch][0] + c->biquad[2] * c->bq_x[ch][1] +
                   c->biquad[1] * c->bq_y[ch][0] + c->biquad[0] * c->bq_y[ch][1]) / 16384.0f;
        c->bq_x[ch][1] = c->bq_x[ch][0];
        c->bq_x[ch][0] = x;
        c->bq_y[ch][1] = c->bq_y[ch][0];
        c->bq_y[ch][0] = y;
        x = y;
    }
    return x;
}

/* Reads what the game changed in a source's configuration, and clears the flags */
static void read_config(n3ds *s, int reg, int i) {
    n3ds_dsp_src *c = &s->audio.src[i];
    u8 *p = region(s, ST_CONFIGS, reg, N3DS_DSP_SOURCES * SC_SIZE);
    if (!p) return;
    p += i * SC_SIZE;
    u32 f = rd32(p + SC_FLAGS);
    if (!f) return;
    if (f & CF_SYNC) {
        u16 sync = rd16(p + SC_SYNC);
        if (sync != c->sync) {   /* the game cleared the source: forget its buffers */
            c->sync = sync;
            c->have_cur = 0;
            c->queued = 0;
            c->pos = 0;
            c->last_seq = 0;
            c->changed = 0;
        }
    }
    if (f & CF_MIX)   /* three flags, one per bus, always set together */
        for (int k = 0; k < 12; k++) c->mix[k] = rdf(p + SC_MIX + k * 4);
    if (f & CF_RATE) {
        float r = rdf(p + SC_RATE);
        c->rate = r > 0 && r < 64 ? r : 1.0f;
    }
    if (f & CF_FILTER) c->filters = (u8)(rd16(p + SC_FILTER) & 3);
    if (f & CF_MONO)
        for (int k = 0; k < 2; k++) c->mono[k] = (s16)rd16(p + SC_MONO + k * 2);
    if (f & CF_BIQUAD)
        for (int k = 0; k < 5; k++) c->biquad[k] = (s16)rd16(p + SC_BIQUAD + k * 2);
    if (f & CF_COEFS) {
        u8 *q = region(s, ST_COEFS, reg, N3DS_DSP_SOURCES * 32);
        if (q)
            for (int k = 0; k < 16; k++) c->coef[k] = (s16)rd16(q + i * 32 + k * 2);
    }
    if (f & (CF_FORMAT | CF_FIRST)) c->format = (u8)(rd16(p + SC_FORMAT) & 0xF);
    if (f & CF_FIRST) {
        n3ds_dsp_buf b = {0};
        b.paddr = swap_halves(rd32(p + SC_PADDR));
        b.count = swap_halves(rd32(p + SC_COUNT));
        u16 more = rd16(p + SC_MORE);
        b.looping = more >> 1 & 1;
        b.has_adpcm = more & 1;
        b.adpcm_ps = rd16(p + SC_ADPCM);
        b.adpcm_h[0] = (s16)rd16(p + SC_ADPCM + 2);
        b.adpcm_h[1] = (s16)rd16(p + SC_ADPCM + 4);
        b.seq = rd16(p + SC_SEQ);
        c->queued = 0;
        start_buffer(c, &b);
        c->s0[0] = c->s0[1] = c->s1[0] = c->s1[1] = 0;
        c->frac = 1.0f;   /* fetch the first sample straight away */
    }
    if (f & CF_QUEUE) {
        u16 active = rd16(p + SC_ACTIVE);
        for (int k = 0; k < 4; k++) {
            if (!(active >> k & 1)) continue;
            const u8 *q = p + SC_QUEUE + k * 0x14;
            n3ds_dsp_buf b = {0};
            b.paddr = swap_halves(rd32(q));
            b.count = swap_halves(rd32(q + 4));
            b.adpcm_ps = rd16(q + 8);
            b.adpcm_h[0] = (s16)rd16(q + 10);
            b.adpcm_h[1] = (s16)rd16(q + 12);
            b.has_adpcm = q[14];
            b.looping = q[15];
            b.seq = rd16(q + 16);
            int dup = c->have_cur && c->cur.seq == b.seq;
            for (int j = 0; j < c->queued; j++) dup |= c->queue[j].seq == b.seq;
            if (dup || c->queued == N3DS_DSP_QUEUE) continue;
            c->queue[c->queued++] = b;
            if (!c->have_cur && c->last_seq && (u16)(b.seq - c->last_seq) == 1) next_buffer(c);
        }
        wr16(p + SC_ACTIVE, 0);   /* taken */
    }
    if (f & CF_PLAY) c->playing = (rd16(p + SC_PLAY) & 0xFF) == 1;
    wr32(p + SC_FLAGS, 0);
}

static void write_status(n3ds *s, int i) {
    n3ds_dsp_src *c = &s->audio.src[i];
    for (int reg = 0; reg < 2; reg++) {
        u8 *p = region(s, ST_STATUSES, reg, N3DS_DSP_SOURCES * STATUS_SIZE);
        if (!p) return;
        p += i * STATUS_SIZE;
        wr16(p, (u16)((c->playing && c->have_cur) | c->changed << 8));
        wr16(p + 2, c->sync);
        wr32(p + 4, swap_halves(c->have_cur ? c->pos : 0));
        wr16(p + 8, c->have_cur ? c->cur.seq : 0);
        wr16(p + 10, c->last_seq);
    }
}

/* The DSP configuration: only the parts the game marked as changed */
static void read_master(n3ds *s, int reg) {
    n3ds_dsp *d = &s->audio;
    u8 *m = region(s, ST_DSPCONFIG, reg, DC_SIZE);
    if (!m) return;
    u32 f = rd32(m + DC_FLAGS);
    if (f & DF_VOLUME) {
        float v = rdf(m + DC_VOLUME);
        d->volume = v >= 0 && v < 8 ? v : 1.0f;
    }
    for (int a = 0; a < 2; a++) {
        if (f & DF_AUX_ENABLE(a)) d->aux_on[a] = rd16(m + DC_AUX_ENABLE + a * 2) != 0;
        if (f & DF_AUX_BYPASS(a)) d->aux_bypass[a] = rd16(m + DC_AUX_BYPASS + a * 2) != 0;
        if (f & DF_AUX_RETURN(a)) {
            float v = rdf(m + DC_AUX_RETURN + a * 4);
            d->aux_return[a] = v >= 0 && v < 8 ? v : 1.0f;
        }
    }
    wr32(m + DC_FLAGS, 0);
}

static void push_out(n3ds_dsp *d, s16 l, s16 r) {
    u32 cap = sizeof d->out / sizeof d->out[0] / 2;
    if (d->out_w - d->out_r >= cap) d->out_r++;   /* nobody reads: drop the oldest */
    u32 at = d->out_w++ % cap;
    d->out[at * 2] = l;
    d->out[at * 2 + 1] = r;
}

static void audio_frame(n3ds *s) {
    n3ds_dsp *d = &s->audio;
    /* the configuration with the newer counter, if the game wrote one since last time */
    u8 *c0 = region(s, ST_COUNTER, 0, 2), *c1 = region(s, ST_COUNTER, 1, 2);
    if (!c0 || !c1) return;
    u16 n0 = rd16(c0), n1 = rd16(c1);
    int reg = (s16)(n1 - n0) > 0;
    u16 n = reg ? n1 : n0;
    if (n && (!d->have_counter || n != d->last_counter)) {
        d->have_counter = 1;
        d->last_counter = n;
        for (int i = 0; i < N3DS_DSP_SOURCES; i++) d->src[i].changed = 0;   /* seen */
        for (int i = 0; i < N3DS_DSP_SOURCES; i++) read_config(s, reg, i);
        read_master(s, reg);
    }

    /* each source into the three buses, four speakers each */
    float bus[3][4][FRAME_SAMPLES];
    memset(bus, 0, sizeof bus);
    for (int i = 0; i < N3DS_DSP_SOURCES; i++) {
        n3ds_dsp_src *c = &d->src[i];
        if (!c->playing || !c->have_cur) continue;
        int sends = 1 | (d->aux_on[0] && (c->mix[4] || c->mix[5] || c->mix[6] || c->mix[7])) << 1 |
                    (d->aux_on[1] && (c->mix[8] || c->mix[9] || c->mix[10] || c->mix[11])) << 2;
        for (int k = 0; k < FRAME_SAMPLES && c->have_cur; k++) {
            while (c->frac >= 1.0f) {
                c->s0[0] = c->s1[0];
                c->s0[1] = c->s1[1];
                fetch(s, c, c->s1);
                c->frac -= 1.0f;
            }
            float l = c->s0[0] + (c->s1[0] - c->s0[0]) * c->frac;
            float r = c->s0[1] + (c->s1[1] - c->s0[1]) * c->frac;
            if (c->filters & 1) {   /* one pole, shared by both channels' average */
                float y = (c->mono[0] * l + c->mono[1] * c->mono_y) / 32768.0f;
                r = y + (r - l);
                l = y;
                c->mono_y = y;
            }
            l = filter(c, 0, l);
            r = filter(c, 1, r);
            for (int b = 0; b < 3; b++) {
                if (!(sends >> b & 1)) continue;
                const float *g = c->mix + b * 4;
                bus[b][0][k] += l * g[0];
                bus[b][1][k] += r * g[1];
                bus[b][2][k] += l * g[2];
                bus[b][3][k] += r * g[3];
            }
            c->frac += c->rate;
        }
    }

    /* the aux buses: what the game's effects made of last frame's samples comes back into the
     * main bus, and this frame's go out to it; with the front bypassed, the front speakers come
     * straight back instead */
    for (int a = 0; a < 2; a++) {
        if (!d->aux_on[a]) continue;
        float back[4][FRAME_SAMPLES];
        u8 *im = region(s, ST_AUXMIX, reg, 2 * AUXMIX_BUS);
        if (!im) continue;
        im += a * AUXMIX_BUS;
        for (int ch = 0; ch < 4; ch++)
            for (int k = 0; k < FRAME_SAMPLES; k++)
                back[ch][k] = (float)(s32)rd32(im + (ch * FRAME_SAMPLES + k) * 4);
        if (d->aux_bypass[a])
            for (int ch = 0; ch < 2; ch++) memcpy(back[ch], bus[1 + a][ch], sizeof back[ch]);
        for (int ch = 0; ch < 4; ch++)
            for (int k = 0; k < FRAME_SAMPLES; k++) bus[0][ch][k] += back[ch][k] * d->aux_return[a];
        for (int r = 0; r < 2; r++) {
            u8 *out = region(s, ST_AUXMIX, r, 2 * AUXMIX_BUS);
            if (!out) continue;
            out += a * AUXMIX_BUS;
            for (int ch = 0; ch < 4; ch++)
                for (int k = 0; k < FRAME_SAMPLES; k++) {
                    float v = bus[1 + a][ch][k];
                    s32 w = v >= 2147483520.0f ? INT32_MAX : v <= -2147483648.0f ? INT32_MIN
                                                                                  : (s32)lrintf(v);
                    wr32(out + (ch * FRAME_SAMPLES + k) * 4, (u32)w);
                }
        }
    }

    /* two speakers: the back ones fold into the front. The output mode (mono, stereo,
     * surround) isn't followed: games don't agree on what its values mean (Pokemon Y asks for
     * 0 with the console set to stereo), and stereo is what every game expects to sound right */
    s16 final[FRAME_SAMPLES][2];
    for (int k = 0; k < FRAME_SAMPLES; k++) {
        float l = bus[0][0][k] + bus[0][2][k], r = bus[0][1][k] + bus[0][3][k];
        final[k][0] = clamp16((s32)lrintf(l * d->volume));
        final[k][1] = clamp16((s32)lrintf(r * d->volume));
        push_out(d, final[k][0], final[k][1]);
    }
    for (int r = 0; r < 2; r++) {
        u8 *p = region(s, ST_FINAL, r, sizeof final);
        if (p) memcpy(p, final, sizeof final);
        u8 *st = region(s, ST_DSPSTATUS, r, 4);
        if (st) memset(st, 0, 4);   /* no frames dropped */
    }
    for (int i = 0; i < N3DS_DSP_SOURCES; i++) write_status(s, i);
}

void dsp_run_due(n3ds *s, u64 now) {
    n3ds_dsp *d = &s->audio;
    if (!d->running) return;
    if (now - d->next_frame > FRAME_TICKS * 64 && now > d->next_frame)
        d->next_frame = now;   /* far behind (the game slept): don't catch up in a burst */
    while (d->running && now >= d->next_frame) {
        audio_frame(s);
        d->next_frame += FRAME_TICKS;
        irq(s, IRQ_PIPE, PIPE_AUDIO);
    }
}

u64 dsp_next_event(const n3ds *s) {
    return s->audio.running ? s->audio.next_frame : ~0ull;
}

size_t n3ds_audio(n3ds *s, s16 *out, size_t max_frames) {
    n3ds_dsp *d = &s->audio;
    u32 cap = sizeof d->out / sizeof d->out[0] / 2;
    size_t n = 0;
    while (n < max_frames && d->out_r != d->out_w) {
        u32 at = d->out_r++ % cap;
        out[n * 2] = d->out[at * 2];
        out[n * 2 + 1] = d->out[at * 2 + 1];
        n++;
    }
    return n;
}

void dsp_service(n3ds *s, n3ds_obj *ses, u32 *cmd) {
    n3ds_dsp *d = &s->audio;
    u32 id = cmd[0] >> 16;
    switch (id) {
    case 0x0001:   /* RecvData(register): the firmware says it's ready */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = 1;
        return;
    case 0x0002:   /* RecvDataIsReady */
    case 0x0004:   /* SendDataIsEmpty */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = 1;
        return;
    case 0x0003:   /* SendData */
    case 0x0007:   /* SetSemaphore */
    case 0x0012:   /* UnloadComponent */
    case 0x0013:   /* FlushDataCache */
    case 0x0014:   /* InvalidateDataCache */
    case 0x0017:   /* SetSemaphoreMask */
    case 0x0021:   /* ForceHeadphoneOut */
        reply(cmd, id, 1, 0, R_OK);
        return;
    case 0x000C: { /* ConvertProcessAddressFromDspDram(word address; bit 16 = region 1) */
        u32 w = cmd[1] & 0x1FFFF;
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = DSP_TO_ARM(w);
        return;
    }
    case 0x000D: { /* WriteProcessPipe(pipe, size, data in static buffer) */
        u8 buf[64];
        u32 len = cmd[2] < sizeof buf ? cmd[2] : sizeof buf;
        u32 got = mem_copy_in(s, buf, cmd[4], len);
        if (s->trace) n3ds_log(s, "dsp: pipe %u, %u bytes written", cmd[1], got);
        pipe_write(s, (int)cmd[1], buf, got);
        reply(cmd, id, 1, 0, R_OK);
        return;
    }
    case 0x000E:   /* ReadPipe(pipe, peer, size) */
    case 0x0010: { /* ReadPipeIfPossible(pipe, peer, size): size read, data */
        u8 buf[64];
        u32 want = (cmd[3] & 0xFFFF) < sizeof buf ? (cmd[3] & 0xFFFF) : sizeof buf;
        u32 n = pipe_pop(d, (int)cmd[1], buf, want);
        u32 addr = ipc_static_out(s, 0, buf, n);
        if (s->trace) n3ds_log(s, "dsp: pipe %u, %u of %u bytes read", cmd[1], n, want);
        if (id == 0x0010) {
            reply(cmd, id, 2, 2, R_OK);
            cmd[2] = n;
            cmd[3] = n << 14 | 2;
            cmd[4] = addr;
        } else {
            reply(cmd, id, 1, 2, R_OK);
            cmd[2] = n << 14 | 2;
            cmd[3] = addr;
        }
        return;
    }
    case 0x000F:   /* GetPipeReadableSize(pipe, peer) */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = cmd[1] < 4 ? d->pipe_len[cmd[1]] : 0;
        return;
    case 0x0011: { /* LoadComponent(size, program mask, data mask, buffer): loaded */
        u32 desc = cmd[4], addr = cmd[5];
        reply(cmd, id, 2, 2, R_OK);
        cmd[2] = 1;
        cmd[3] = desc;
        cmd[4] = addr;
        return;
    }
    case 0x0015: { /* RegisterInterruptEvents(interrupt, channel, event; 0 = remove) */
        u32 type = cmd[1], ch = cmd[2];
        if (type >= 3 || ch >= 4) {
            reply(cmd, id, 1, 0, 0xD9001806u);   /* out of range */
            return;
        }
        u16 *slot = &d->irq_obj[type][ch];
        if (*slot) kernel_obj_put(s, *slot);
        *slot = 0;
        if (cmd[4]) {
            int ev = kernel_obj_index(s, cmd[4], KO_EVENT);
            if (ev < 0) {
                reply(cmd, id, 1, 0, R_INVALID_HANDLE);
                return;
            }
            s->objs[ev].refs++;
            *slot = (u16)ev;
        }
        reply(cmd, id, 1, 0, R_OK);
        return;
    }
    case 0x0016: { /* GetSemaphoreEventHandle */
        u32 h = 0;
        if (!d->sem_obj) {
            int o = kernel_new_event(s, RESET_ONESHOT);
            if (o > 0) d->sem_obj = (u16)o;
        }
        if (d->sem_obj) h = kernel_handle_to(s, d->sem_obj);
        reply(cmd, id, 1, 2, h ? R_OK : R_OUT_OF_HANDLES);
        cmd[2] = 0;   /* copy handle */
        cmd[3] = h;
        return;
    }
    case 0x001F:   /* GetHeadphoneStatus: none plugged in */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = 0;
        return;
    }
    ipc_stub(s, ses, cmd);
}
