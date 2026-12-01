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
 * Each instruction and descriptor is decoded once, when the game uploads it: register
 * numbers into one register file (pica_shstate), swizzles into shuffle masks, write masks
 * into blend masks. Running then works on whole four-float vectors.
 *
 * Floats follow the GPU's rule that 0 times anything (even infinity) is 0. Dot products
 * add their terms in order, one at a time, so results match a plain scalar evaluation. */
#include "pica.h"
#include <math.h>
#include <string.h>

#define MAX_STEPS 0x40000u   /* a shader that runs longer than this is stuck */

typedef pica_v4 v4;
typedef pica_v4i v4i;

/* What a decoded instruction does. Everything before K_FLOW reads operands through a
 * descriptor; the rest steer the program. */
enum {
    K_ADD, K_DP3, K_DP4, K_DPH, K_DST, K_EX2, K_LG2, K_LITP, K_MUL, K_SGE, K_SLT, K_FLR,
    K_MAX, K_MIN, K_RCP, K_RSQ, K_MOV, K_MOVA, K_CMP, K_MAD,
    K_FLOW,
    K_BREAK = K_FLOW, K_NOP, K_END, K_BREAKC, K_CALL, K_CALLC, K_CALLU, K_IFU, K_IFC, K_LOOP,
    K_EMIT, K_SETEMIT, K_JMPC, K_JMPU,
};

/* ── decoding ── */

/* A destination register (5 bits): o0-o15, then r0-r15 */
static u8 dst_reg(u32 d) {
    return (u8)(d < 0x10 ? PSH_OUT + d : d);
}

void pica_shader_decode(pica_shader *sh, u32 pc) {
    pc &= 4095;
    u32 ins = sh->code[pc], op = ins >> 26;
    pica_sins e = {0};
    e.ins = ins;
    if (op >= 0x30) {   /* MAD (0x38-0x3F), MADI (0x30-0x37) */
        e.kind = K_MAD;
        e.desc = (u8)(ins & 0x1F);
        e.dst = dst_reg(ins >> 24 & 0x1F);
        e.s[0] = (u8)(ins >> 17 & 0x1F);
        u32 ix = ins >> 22 & 3;
        if (op < 0x38) e.s[1] = (u8)(ins >> 12 & 0x1F), e.s[2] = (u8)(ins >> 5 & 0x7F), e.relsrc = 2;
        else e.s[1] = (u8)(ins >> 10 & 0x7F), e.s[2] = (u8)(ins >> 5 & 0x1F), e.relsrc = 1;
        if (e.s[e.relsrc] >= 0x20) e.rel = (u8)ix;
    } else if (op < 0x20 || op == 0x2E || op == 0x2F) {
        static const u8 kinds[0x20] = {
            K_ADD, K_DP3, K_DP4, K_DPH, K_DST, K_EX2, K_LG2, K_LITP,
            K_MUL, K_SGE, K_SLT, K_FLR, K_MAX, K_MIN, K_RCP, K_RSQ,
            K_MOV, K_MOV, K_MOVA, K_MOV, K_MOV, K_MOV, K_MOV, K_MOV,
            K_DPH, K_DST, K_SGE, K_SLT, K_MOV, K_MOV, K_MOV, K_MOV,
        };
        e.kind = op >= 0x2E ? K_CMP : kinds[op];
        e.desc = (u8)(ins & 0x7F);
        e.dst = dst_reg(ins >> 21 & 0x1F);
        u32 ix = ins >> 19 & 3;
        /* DPHI, DSTI, SGEI, SLTI: the second source is the wide one */
        if (op >= 0x18 && op <= 0x1B) e.s[0] = (u8)(ins >> 14 & 0x1F), e.s[1] = (u8)(ins >> 7 & 0x7F), e.relsrc = 1;
        else e.s[0] = (u8)(ins >> 12 & 0x7F), e.s[1] = (u8)(ins >> 7 & 0x1F), e.relsrc = 0;
        e.s[2] = PSH_ZERO;
        if (e.s[e.relsrc] >= 0x20) e.rel = (u8)ix;
    } else {
        static const u8 flow[14] = {
            K_BREAK, K_NOP, K_END, K_BREAKC, K_CALL, K_CALLC, K_CALLU, K_IFU, K_IFC, K_LOOP,
            K_EMIT, K_SETEMIT, K_JMPC, K_JMPU,
        };
        e.kind = flow[op - 0x20];
    }
    sh->prog[pc] = e;
}

static v4i swizzle_mask(u32 sw) {
    return (v4i){(s32)(sw >> 6 & 3), (s32)(sw >> 4 & 3), (s32)(sw >> 2 & 3), (s32)(sw & 3)};
}

void pica_shader_decode_desc(pica_shader *sh, u32 i) {
    i &= 127;
    u32 d = sh->desc[i];
    pica_sdesc *o = &sh->sdesc[i];
    static const u32 sw_at[3] = {5, 14, 23}, neg_at[3] = {4, 13, 22};
    for (int k = 0; k < 3; k++) {
        o->sw[k] = swizzle_mask(d >> sw_at[k] & 0xFF);
        s32 n = d >> neg_at[k] & 1 ? (s32)0x80000000u : 0;
        o->neg[k] = (v4i){n, n, n, n};
    }
    o->mask = (v4i){d & 8 ? -1 : 0, d & 4 ? -1 : 0, d & 2 ? -1 : 0, d & 1 ? -1 : 0};
    o->bits = d & 0xF;
}

void pica_shader_decode_all(pica_shader *sh) {
    for (u32 pc = 0; pc < 4096; pc++) pica_shader_decode(sh, pc);
    for (u32 i = 0; i < 128; i++) pica_shader_decode_desc(sh, i);
}

/* ── running ── */

static inline v4 shuffle(v4 x, v4i m) {
#if defined(__clang__)
    return (v4){x[m[0]], x[m[1]], x[m[2]], x[m[3]]};
#else
    return __builtin_shuffle(x, m);
#endif
}

static inline float mul(float a, float b) {
    float r = a * b;
    if (r != r && a == a && b == b) return 0.0f;   /* 0 * inf */
    return r;
}

static inline v4 vmul(v4 a, v4 b) {
    v4 r = a * b;
    v4i bad = (r != r) & (a == a) & (b == b);
    return (v4)((v4i)r & ~bad);
}

static inline v4 splat(float t) {
    return (v4){t, t, t, t};
}

static inline v4 pick(v4i m, v4 a, v4 b) {
    return (v4)(((v4i)a & m) | ((v4i)b & ~m));
}

static inline v4 operand(const v4 *reg, u32 idx, v4i sw, v4i neg) {
    return (v4)((v4i)shuffle(reg[idx], sw) ^ neg);
}

/* A constant index moved by an address register (1 = a0.x, 2 = a0.y, 3 = aL) */
static u32 rel(const pica_shstate *st, u32 idx, u32 which) {
    s32 off = which == 1 ? st->a0[0] : which == 2 ? st->a0[1] : st->al;
    s32 i = (s32)idx - 0x20 + off;
    return i >= 0 && i < 96 ? (u32)i + 0x20 : PSH_ZERO;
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

static int cond(const pica_shstate *st, u32 ins) {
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

static void run(pica_shstate *st, const pica_shader *sh, u32 entry) {
    frame stack[24];
    int sp = 0;
    u32 pc = entry & 4095;
    v4 *R = st->reg;
    for (u32 steps = 0; steps < MAX_STEPS; steps++) {
        const pica_sins *e = &sh->prog[pc & 4095];
        u32 next = pc + 1;
        if (e->kind < K_FLOW) {
            const pica_sdesc *d = &sh->sdesc[e->desc];
            u32 s[3] = {e->s[0], e->s[1], e->s[2]};
            if (e->rel) s[e->relsrc] = rel(st, s[e->relsrc], e->rel);
            v4 a = operand(R, s[0], d->sw[0], d->neg[0]);
            v4 b = operand(R, s[1], d->sw[1], d->neg[1]);
            v4 o;
            switch (e->kind) {
            case K_ADD: o = a + b; break;
            case K_DP3: {
                v4 m = vmul(a, b);
                o = splat(m[0] + m[1] + m[2]);
                break;
            }
            case K_DP4: {
                v4 m = vmul(a, b);
                o = splat(m[0] + m[1] + m[2] + m[3]);
                break;
            }
            case K_DPH: {
                v4 m = vmul(a, b);
                o = splat(m[0] + m[1] + m[2] + b[3]);
                break;
            }
            case K_DST: o = (v4){1.0f, mul(a[1], b[1]), a[2], b[3]}; break;
            case K_EX2: o = splat(exp2f(a[0])); break;
            case K_LG2: o = splat(log2f(a[0])); break;
            case K_LITP:
                o = (v4){a[0] > 0 ? a[0] : 0, a[1] > 0 ? a[1] : 0,
                         a[2] < -127.9961f ? -127.9961f : a[2] > 127.9961f ? 127.9961f : a[2],
                         a[3] > 0 ? a[3] : 0};
                st->cmp[0] = a[0] > 0, st->cmp[1] = a[3] > 0;
                break;
            case K_MUL: o = vmul(a, b); break;
            case K_SGE: o = (v4)((a >= b) & (v4i)splat(1.0f)); break;
            case K_SLT: o = (v4)((a < b) & (v4i)splat(1.0f)); break;
            case K_FLR: o = (v4){floorf(a[0]), floorf(a[1]), floorf(a[2]), floorf(a[3])}; break;
            case K_MAX: o = pick(a > b, a, b); break;
            case K_MIN: o = pick(a < b, a, b); break;
            case K_RCP: o = splat(1.0f / a[0]); break;
            case K_RSQ: o = splat(1.0f / sqrtf(a[0])); break;
            case K_MAD: o = vmul(a, b) + operand(R, s[2], d->sw[2], d->neg[2]); break;
            case K_MOVA:
                if (d->bits & 8) st->a0[0] = (s32)a[0];
                if (d->bits & 4) st->a0[1] = (s32)a[1];
                goto advance;
            case K_CMP:
                st->cmp[0] = compare(e->ins >> 24 & 7, a[0], b[0]);
                st->cmp[1] = compare(e->ins >> 21 & 7, a[1], b[1]);
                goto advance;
            default: o = a; break;   /* MOV */
            }
            R[e->dst] = pick(d->mask, o, R[e->dst]);
        } else {
            u32 ins = e->ins, num = ins & 0xFF, to = ins >> 10 & 0xFFF;
            switch (e->kind) {
            case K_BREAK:
            case K_BREAKC:
                if (e->kind == K_BREAK || cond(st, ins)) {
                    while (sp > 0 && stack[sp - 1].kind != F_LOOP) sp--;
                    if (sp > 0) next = stack[--sp].end;
                }
                break;
            case K_NOP: break;
            case K_END: return;
            case K_CALL: case K_CALLC: case K_CALLU:
                if (e->kind == K_CALL ||
                    (e->kind == K_CALLC ? cond(st, ins) : (int)(st->bools >> (ins >> 22 & 15) & 1))) {
                    if (sp < 24) stack[sp++] = (frame){to + num, next, F_CALL, 0, 0};
                    next = to;
                }
                break;
            case K_IFU: case K_IFC: {
                int t = e->kind == K_IFC ? cond(st, ins) : (int)(st->bools >> (ins >> 22 & 15) & 1);
                if (t) {
                    if (sp < 24) stack[sp++] = (frame){to, to + num, F_IF, 0, 0};
                } else {
                    next = to;
                }
                break;
            }
            case K_LOOP: { /* x + 1 times, aL from y, step z */
                u32 iv = st->ints[ins >> 22 & 3];
                st->al = (s32)(iv >> 8 & 0xFF);
                if (sp < 24) stack[sp++] = (frame){to + 1, next, F_LOOP, iv & 0xFF, (s8)(iv >> 16)};
                break;
            }
            case K_EMIT:   /* hands over the outputs as the vertex SETEMIT chose */
                if (st->emit)
                    st->emit(st->user, (float (*)[4])&R[PSH_OUT], st->emit_vtx, st->emit_prim,
                             st->emit_inv);
                break;
            case K_SETEMIT:   /* vertex slot (bits 24-25), make a triangle (23), invert (22) */
                st->emit_vtx = ins >> 24 & 3;
                st->emit_prim = ins >> 23 & 1;
                st->emit_inv = ins >> 22 & 1;
                break;
            case K_JMPC: if (cond(st, ins)) next = to; break;
            case K_JMPU:   /* jump if the boolean is set (clear if num bit 0) */
                if ((st->bools >> (ins >> 22 & 15) & 1) != (num & 1)) next = to;
                break;
            default:
                return;
            }
        }
    advance:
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

/* Uniforms: constants, booleans and integers (uni = the unit's register block) */
static void setup(pica_shstate *st, const pica_shader *sh, const u32 *uni) {
    memcpy(&st->reg[0x20], sh->f, sizeof sh->f);
    st->reg[PSH_ZERO] = splat(0.0f);
    st->bools = uni[0] & 0xFFFF;
    for (int i = 0; i < 4; i++) st->ints[i] = uni[1 + i];
    st->emit_vtx = st->emit_prim = st->emit_inv = 0;
    st->emit = NULL;
    st->user = NULL;
}

/* Clears what one run leaves behind (the inputs are the caller's) */
static void fresh(pica_shstate *st) {
    memset(&st->reg[0x10], 0, 16 * sizeof(v4));
    memset(&st->reg[PSH_OUT], 0, 16 * sizeof(v4));
    st->a0[0] = st->a0[1] = st->al = 0;
    st->cmp[0] = st->cmp[1] = 0;
}

/* The vertex unit's registers start at 0x2B0: booleans, integers, then (0x2BA) entry */
void pica_vs_setup(const n3ds_pica *p, pica_shstate *st) {
    setup(st, &p->vs, &p->regs[0x2B0]);
}

void pica_vs_exec(const n3ds_pica *p, pica_shstate *st) {
    fresh(st);
    run(st, &p->vs, p->regs[0x2BA] & 0xFFFF);
}

void pica_run_vs(n3ds_pica *p, float in[16][4], float out[16][4]) {
    pica_shstate st;
    pica_vs_setup(p, &st);
    memcpy(&st.reg[0], in, 16 * sizeof(v4));
    pica_vs_exec(p, &st);
    memcpy(out, &st.reg[PSH_OUT], 16 * sizeof(v4));
}

/* The geometry unit's registers start at 0x280. Its constants are read again on every
 * run: the uniform primitive modes store vertices in them between runs. */
void pica_run_gs(n3ds_pica *p, float in[16][4], pica_emit_fn *emit, void *user) {
    pica_shstate st;
    setup(&st, &p->gs, &p->regs[0x280]);
    memcpy(&st.reg[0], in, 16 * sizeof(v4));
    fresh(&st);
    st.emit = emit;
    st.user = user;
    run(&st, &p->gs, p->regs[0x28A] & 0xFFFF);
    p->regs[0x280] |= 0x8000;   /* b15 turns on after the first run */
}
