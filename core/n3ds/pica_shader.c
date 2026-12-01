/* Spark Play 3DS core: the PICA200 shader units, interpreted.
 *
 * A shader is a list of 32-bit instructions (3dbrew, "Shader Instruction Set") working on
 * four-float registers: 16 inputs (v), 16 temporaries (r), 96 constants (c), 16 outputs
 * (o), plus an address register (a0.xy), a loop counter (aL), two condition flags, 16
 * boolean and 4 integer constants. Which parts of a source register an instruction reads
 * (swizzle, negation) and which parts of the destination it writes come from an operand
 * descriptor table the game uploads with the code. The geometry shader also has SETEMIT
 * and EMIT, which hand finished vertices and triangles to the rasterizer (SETEMIT's bits
 * follow the picasso assembler).
 *
 * Floats follow the GPU's rule that 0 times anything (even infinity) is 0. */
#include "pica.h"
#include <math.h>
#include <string.h>

#define MAX_STEPS 0x40000u   /* a shader that runs longer than this is stuck */

typedef struct {
    float in[16][4], r[16][4], *out;
    const float (*c)[4];
    const u32 *code, *desc;
    s32 a0[2], al;
    int cmp[2];
    u32 bools;
    u32 ints[4];
    int emit_vtx, emit_prim, emit_inv;   /* geometry shader: set by SETEMIT */
    pica_emit_fn *emit;
    void *user;
} state;

static inline float mul(float a, float b) {
    float r = a * b;
    if (r != r && a == a && b == b) return 0.0f;   /* 0 * inf */
    return r;
}

/* Reads source register `idx` (7-bit space) with swizzle and negation */
static void src(const state *st, u32 idx, u32 sw, int neg, float o[4]) {
    const float *v;
    static const float zero[4];
    if (idx < 0x10) v = st->in[idx];
    else if (idx < 0x20) v = st->r[idx - 0x10];
    else if (idx < 0x80) v = st->c[idx - 0x20];
    else v = zero;
    for (int k = 0; k < 4; k++) {
        float x = v[sw >> (6 - 2 * k) & 3];
        o[k] = neg ? -x : x;
    }
}

/* Adds the address register to a constant index */
static u32 rel(const state *st, u32 idx, u32 which) {
    if (idx < 0x20 || !which) return idx;
    s32 off = which == 1 ? st->a0[0] : which == 2 ? st->a0[1] : st->al;
    s32 i = (s32)idx - 0x20 + off;
    return i >= 0 && i < 96 ? (u32)i + 0x20 : 0x80;
}

static void dst(state *st, u32 idx, u32 mask, const float v[4]) {
    float *d = idx < 0x10 ? st->out + idx * 4 : st->r[idx & 0xF];
    for (int k = 0; k < 4; k++)
        if (mask & (8 >> k)) d[k] = v[k];
}

static int compare(u32 op, float a, float b) {
    switch (op) {
    case 0: return a == b;
    case 1: return a != b;
    case 2: return a < b;
    case 3: return a <= b;
    case 4: return a > b;
    case 5: return a >= b;
    }
    return 1;
}

static int cond(const state *st, u32 ins) {
    int rx = ins >> 25 & 1, ry = ins >> 24 & 1;
    int x = st->cmp[0] == rx, y = st->cmp[1] == ry;
    switch (ins >> 22 & 3) {
    case 0: return x || y;
    case 1: return x && y;
    case 2: return x;
    }
    return y;
}

enum { F_CALL, F_IF, F_LOOP };
typedef struct {
    u32 end, ret;
    u8 kind;
    u32 count;
    s32 inc;
} frame;

/* Arithmetic on prepared operands */
static void alu(state *st, u32 op, const float *a, const float *b, float *o) {
    float t;
    switch (op) {
    case 0x00: for (int k = 0; k < 4; k++) o[k] = a[k] + b[k]; return;   /* ADD */
    case 0x01: /* DP3 */
        t = mul(a[0], b[0]) + mul(a[1], b[1]) + mul(a[2], b[2]);
        o[0] = o[1] = o[2] = o[3] = t;
        return;
    case 0x02: /* DP4 */
        t = mul(a[0], b[0]) + mul(a[1], b[1]) + mul(a[2], b[2]) + mul(a[3], b[3]);
        o[0] = o[1] = o[2] = o[3] = t;
        return;
    case 0x03: case 0x18: /* DPH, DPHI */
        t = mul(a[0], b[0]) + mul(a[1], b[1]) + mul(a[2], b[2]) + b[3];
        o[0] = o[1] = o[2] = o[3] = t;
        return;
    case 0x04: case 0x19: /* DST, DSTI */
        o[0] = 1.0f, o[1] = mul(a[1], b[1]), o[2] = a[2], o[3] = b[3];
        return;
    case 0x05: t = exp2f(a[0]); o[0] = o[1] = o[2] = o[3] = t; return;   /* EX2 */
    case 0x06: t = log2f(a[0]); o[0] = o[1] = o[2] = o[3] = t; return;   /* LG2 */
    case 0x07: /* LITP */
        o[0] = a[0] > 0 ? a[0] : 0;
        o[1] = a[1] > 0 ? a[1] : 0;
        o[2] = a[2] < -127.9961f ? -127.9961f : a[2] > 127.9961f ? 127.9961f : a[2];
        o[3] = a[3] > 0 ? a[3] : 0;
        st->cmp[0] = a[0] > 0, st->cmp[1] = a[3] > 0;
        return;
    case 0x08: for (int k = 0; k < 4; k++) o[k] = mul(a[k], b[k]); return;   /* MUL */
    case 0x09: case 0x1A: for (int k = 0; k < 4; k++) o[k] = a[k] >= b[k]; return;   /* SGE */
    case 0x0A: case 0x1B: for (int k = 0; k < 4; k++) o[k] = a[k] < b[k]; return;    /* SLT */
    case 0x0B: for (int k = 0; k < 4; k++) o[k] = floorf(a[k]); return;   /* FLR */
    case 0x0C: for (int k = 0; k < 4; k++) o[k] = a[k] > b[k] ? a[k] : b[k]; return;   /* MAX */
    case 0x0D: for (int k = 0; k < 4; k++) o[k] = a[k] < b[k] ? a[k] : b[k]; return;   /* MIN */
    case 0x0E: t = 1.0f / a[0]; o[0] = o[1] = o[2] = o[3] = t; return;   /* RCP */
    case 0x0F: t = 1.0f / sqrtf(a[0]); o[0] = o[1] = o[2] = o[3] = t; return;   /* RSQ */
    case 0x13: memcpy(o, a, 16); return;   /* MOV */
    }
    memcpy(o, a, 16);
}

static void run(state *st, u32 entry) {
    frame stack[24];
    int sp = 0;
    u32 pc = entry & 4095;
    for (u32 steps = 0; steps < MAX_STEPS; steps++) {
        u32 ins = st->code[pc & 4095];
        u32 op = ins >> 26, next = pc + 1;
        float a[4], b[4], c[4], o[4];
        if (op >= 0x30) { /* MAD (0x38-0x3F), MADI (0x30-0x37) */
            int madi = op < 0x38;
            u32 d = st->desc[ins & 0x1F];
            u32 s1 = ins >> 17 & 0x1F, ix = ins >> 22 & 3, rd = ins >> 24 & 0x1F;
            u32 s2, s3;
            if (madi) s2 = ins >> 12 & 0x1F, s3 = rel(st, ins >> 5 & 0x7F, ix);
            else s2 = rel(st, ins >> 10 & 0x7F, ix), s3 = ins >> 5 & 0x1F;
            src(st, s1, d >> 5 & 0xFF, d >> 4 & 1, a);
            src(st, s2, d >> 14 & 0xFF, d >> 13 & 1, b);
            src(st, s3, d >> 23 & 0xFF, d >> 22 & 1, c);
            for (int k = 0; k < 4; k++) o[k] = mul(a[k], b[k]) + c[k];
            dst(st, rd, d & 0xF, o);
        } else if (op < 0x20 || op == 0x2E || op == 0x2F) {
            u32 d = st->desc[ins & 0x7F], ix = ins >> 19 & 3, rd = ins >> 21 & 0x1F;
            u32 s1, s2;
            if (op >= 0x18 && op <= 0x1B) s1 = ins >> 14 & 0x1F, s2 = rel(st, ins >> 7 & 0x7F, ix);
            else s1 = rel(st, ins >> 12 & 0x7F, ix), s2 = ins >> 7 & 0x1F;
            src(st, s1, d >> 5 & 0xFF, d >> 4 & 1, a);
            src(st, s2, d >> 14 & 0xFF, d >> 13 & 1, b);
            if (op >= 0x2E) { /* CMP */
                st->cmp[0] = compare(ins >> 24 & 7, a[0], b[0]);
                st->cmp[1] = compare(ins >> 21 & 7, a[1], b[1]);
            } else if (op == 0x12) { /* MOVA */
                if (d & 8) st->a0[0] = (s32)a[0];
                if (d & 4) st->a0[1] = (s32)a[1];
            } else if (op != 0x21) {
                alu(st, op, a, b, o);
                dst(st, rd, d & 0xF, o);
            }
        } else {
            u32 num = ins & 0xFF, to = ins >> 10 & 0xFFF;
            switch (op) {
            case 0x20: /* BREAK */
            case 0x23: /* BREAKC */
                if (op == 0x20 || cond(st, ins)) {
                    while (sp > 0 && stack[sp - 1].kind != F_LOOP) sp--;
                    if (sp > 0) next = stack[--sp].end;
                }
                break;
            case 0x21: break;          /* NOP */
            case 0x22: return;         /* END */
            case 0x24: case 0x25: case 0x26: /* CALL, CALLC, CALLU */
                if (op == 0x24 || (op == 0x25 ? cond(st, ins) : (int)(st->bools >> (ins >> 22 & 15) & 1))) {
                    if (sp < 24) stack[sp++] = (frame){to + num, next, F_CALL, 0, 0};
                    next = to;
                }
                break;
            case 0x27: case 0x28: { /* IFU, IFC */
                int t = op == 0x28 ? cond(st, ins) : (int)(st->bools >> (ins >> 22 & 15) & 1);
                if (t) {
                    if (sp < 24) stack[sp++] = (frame){to, to + num, F_IF, 0, 0};
                } else {
                    next = to;
                }
                break;
            }
            case 0x29: { /* LOOP: x + 1 times, aL from y, step z */
                u32 iv = st->ints[ins >> 22 & 3];
                st->al = (s32)(iv >> 8 & 0xFF);
                if (sp < 24) stack[sp++] = (frame){to + 1, next, F_LOOP, iv & 0xFF, (s8)(iv >> 16)};
                break;
            }
            case 0x2A:   /* EMIT: hands over the outputs as the vertex SETEMIT chose */
                if (st->emit)
                    st->emit(st->user, (float (*)[4])st->out, st->emit_vtx, st->emit_prim,
                             st->emit_inv);
                break;
            case 0x2B:   /* SETEMIT: vertex slot (bits 24-25), make a triangle (23), invert (22) */
                st->emit_vtx = ins >> 24 & 3;
                st->emit_prim = ins >> 23 & 1;
                st->emit_inv = ins >> 22 & 1;
                break;
            case 0x2C: if (cond(st, ins)) next = to; break;   /* JMPC */
            case 0x2D:   /* JMPU: jump if the boolean is set (clear if num bit 0) */
                if ((st->bools >> (ins >> 22 & 15) & 1) != (num & 1)) next = to;
                break;
            default:
                return;
            }
        }
        pc = next;
        while (sp > 0 && pc == stack[sp - 1].end) {
            frame *f = &stack[sp - 1];
            if (f->kind == F_LOOP) {
                if (!f->count) { sp--; continue; }
                f->count--;
                st->al += f->inc;
                pc = f->ret;
                break;
            }
            pc = f->ret;
            sp--;
        }
    }
}

static void init(state *st, const pica_shader *sh, const u32 *uni, float in[16][4],
                 float out[16][4]) {
    memcpy(st->in, in, sizeof st->in);
    memset(st->r, 0, sizeof st->r);
    st->out = &out[0][0];
    st->c = (const float (*)[4])sh->f;
    st->code = sh->code;
    st->desc = sh->desc;
    st->a0[0] = st->a0[1] = st->al = 0;
    st->cmp[0] = st->cmp[1] = 0;
    st->bools = uni[0] & 0xFFFF;
    for (int i = 0; i < 4; i++) st->ints[i] = uni[1 + i];
    st->emit_vtx = st->emit_prim = st->emit_inv = 0;
    st->emit = NULL;
    st->user = NULL;
}

/* The geometry unit's registers start at 0x280: booleans, integers, then (0x28A) entry */
void pica_run_gs(n3ds_pica *p, float in[16][4], pica_emit_fn *emit, void *user) {
    state st;
    float out[16][4] = {{0}};
    init(&st, &p->gs, &p->regs[0x280], in, out);
    st.emit = emit;
    st.user = user;
    run(&st, p->regs[0x28A] & 0xFFFF);
    p->regs[0x280] |= 0x8000;   /* b15 turns on after the first run */
}

void pica_run_vs(n3ds_pica *p, float in[16][4], float out[16][4]) {
    state st;
    init(&st, &p->vs, &p->regs[0x2B0], in, out);
    run(&st, p->regs[0x2BA] & 0xFFFF);
}
