/* Gekko JIT: memory accesses, floating point and paired singles. Included by gekko_jit.h.
 *
 * Floating-point results are the interpreter's bit for bit, with two liberties: FPSCR's record
 * of the last result (FPRF) and its sticky inexact/overflow bits are not kept up (games don't
 * look at them), and anything that comes out as a NaN goes to the interpreter, which knows
 * PowerPC's rules for them. Nothing is stored before that check, so re-running is safe. */

enum { XMM0, XMM1, XMM2, XMM3, XMM4, XMM5 };           /* the ones both calling conventions let us clobber */
enum { CC_P = 10 };
#define O_PS0(n) ((s32)(offsetof(gekko, ps0) + 8u * (n)))
#define O_PS1(n) ((s32)(offsetof(gekko, ps1) + 8u * (n)))
#define O_SPR(n) ((s32)(offsetof(gekko, spr) + 4u * (n)))
#define DBL_ONE 0x3FF0000000000000ull

/* SSE: pfx is 0, 0x66, 0xF2 or 0xF3; op the byte after 0F */
static void s_rr(u32 pfx, u32 op, int reg, int rm) { if (pfx) e1(pfx); x_rr(0, 0x0F00u | op, reg, rm); }
static void s_rm(u32 pfx, u32 op, int reg, int base, s32 d) { if (pfx) e1(pfx); x_rm(0, 0x0F00u | op, reg, base, d); }
static void movq_xr(int x, int r) { e1(0x66); x_rr(1, 0x0F6E, x, r); }
static void movq_rx(int r, int x) { e1(0x66); x_rr(1, 0x0F7E, x, r); }
static void movd_xr(int x, int r) { e1(0x66); x_rr(0, 0x0F6E, x, r); }
static void movd_rx(int r, int x) { e1(0x66); x_rr(0, 0x0F7E, x, r); }
static void mov_rm64(int r, int base, s32 d) { x_rm(1, 0x8B, r, base, d); }
static void mov_mr64(int base, s32 d, int r) { x_rm(1, 0x89, r, base, d); }
static void bswap_r64(int r) { rexp(1, 0, -1, r); e1(0x0F); e1(0xC8 + (u32)(r & 7)); }
static void shift_ri64(int n, int r, int c) { x_rr(1, 0xC1, n, r); e1((u32)c); }

static void fld(int x, u32 n) { s_rm(0xF2, 0x10, x, R12, O_PS0(n)); }                  /* x = ps0[n] */
static void fld1(int x, u32 n) { s_rm(0xF2, 0x10, x, R12, O_PS1(n)); }                 /* x = ps1[n] */
static void fldp(int x, u32 n) { fld(x, n); s_rm(0x66, 0x16, x, R12, O_PS1(n)); }      /* x = the pair */
static void fst(u32 n, int x) { s_rm(0xF2, 0x11, x, R12, O_PS0(n)); }
static void fst_both(u32 n, int x) { fst(n, x); s_rm(0xF2, 0x11, x, R12, O_PS1(n)); }
static void fstp(u32 n, int x) { fst(n, x); s_rm(0x66, 0x17, x, R12, O_PS1(n)); }
static void fconst(int x, u64 bits, int pair) { mov_ri64(RAX, bits); movq_xr(x, RAX); if (pair) s_rr(0x66, 0x14, x, x); }

/* a NaN in x goes to the interpreter (clobbers xmm5, eax) */
static void nan_stub(jstub *s, int x, int pair) {
    if (!pair) { s_rr(0x66, 0x2E, x, x); stub_jcc(s, CC_P); return; }
    s_rr(0x66, 0x28, XMM5, x);
    s_rr(0x66, 0xC2, XMM5, XMM5); e1(3);               /* cmpunordpd */
    s_rr(0x66, 0x50, RAX, XMM5);                       /* movmskpd */
    test_rr(RAX, RAX);
    stub_jcc(s, CC_NE);
}

static void test_mi(int base, s32 d, u32 v) { x_rm(0, 0xF7, 0, base, d); e4(v); }
/* MSR[FP] and HID2[PSE], once per block (and again after anything that could change them) */
static void fp_check(jstub *s) {
    if (jx.fpok) return;
    test_mi(R12, (s32)offsetof(gekko, msr), MSR_FP);
    stub_jcc(s, CC_E);
    test_mi(R12, O_SPR(SPR_HID2), HID2_PSE);
    stub_jcc(s, CC_E);
    jx.fpok = 1;
}

/* r11d = the effective address */
static void emit_ea(u32 ra, u32 rb, s32 disp, int xform, int upd) {
    if (xform) {
        if (upd || ra) { ldg(R11, ra); alu_rm(0, R11, R12, O_GPR(rb)); }
        else ldg(R11, rb);
    } else if (upd || ra) { ldg(R11, ra); if (disp) alu_ri(0, R11, disp); }
    else mov_ri(R11, (u32)disp);
}

/* edx = the physical address in MEM1 of the effective address in r11d; everything else goes to the stub, except that a store
 * to a device page goes to the stub's out-of-line path for the write-gather pipe. Keeps rax (and r11); clobbers rcx, rdx, r8. */
static void emit_xlate(jstub *s, int store, int size) {
    u32 acc = store ? ACC_WRITE : ACC_READ;
    mov_rr(RCX, R11);
    shift_ri(5, RCX, 12);
    movzx8(RDX, RCX);
    x_rx(0, 0x3B, RCX, R12, RDX, 2, (s32)(offsetof(gekko, tlb_tag) + acc * 1024u));
    stub_jcc(s, CC_NE);
    mov_rr(R8, R11);
    alu_ri(4, R8, 0xFFF);
    if (size > 1) { alu_ri(7, R8, 0x1000 - size); stub_jcc(s, CC_A); }
    x_rx(0, 0x8B, RDX, R12, RDX, 2, (s32)(offsetof(gekko, tlb_pa) + acc * 1024u));
    alu_ri(7, RDX, (s32)MEM1_SIZE);
    if (store) { s->wgp = jcc(CC_AE); s->wsize = size; } else stub_jcc(s, CC_AE);
    alu_rr(1, RDX, R8);
}

/* rax (already in memory order) to [base + idx] */
static void emit_put(int size, int base, int idx, s32 disp) {
    if (size == 2) e1(0x66);
    x_rx(size == 8, size == 1 ? 0x88 : 0x89, RAX, base, idx, 0, disp);
}

/* the store itself: the value in rax in memory order, the address in r11d */
static void emit_store(jstub *s, int size, int upd, u32 ra) {
    emit_xlate(s, 1, size);
    mov_rr(R9, RDX);
    shift_ri(5, R9, 12);
    x_rx(0, 0x80, 7, R14, R9, 0, 0); e1(0);            /* cmp byte [has_code+page],0 */
    stub_jcc(s, CC_NE);
    mov_rm(R10, RBX, (s32)offsetof(gc, epoch));
    x_rx(0, 0x89, R10, RBX, R9, 2, (s32)offsetof(gc, pgstamp));
    x_rm(0, 0x81, 0, RBX, (s32)offsetof(gc, tex_vgen)); e4(1);
    emit_put(size, R13, RDX, 0);
    if (upd) mov_mr(R12, O_GPR(ra), R11);
    s->resume = jc;
    s->upd = upd ? (int)ra : -1;
}

/* out of line: a store whose page is not MEM1. Into the write-gather pipe, unless it fills it (edx = page, r8d = offset). */
static void emit_wgp_path(jstub *s) {
    patch_here(s->wgp);
    alu_ri(7, RDX, 0x0C008000);
    stub_jcc(s, CC_NE);
    alu_ri(7, R8, 0);
    stub_jcc(s, CC_NE);
    mov_rm(RCX, RBX, (s32)offsetof(gc, wgp.n));
    x_rm(0, 0x8D, RDX, RCX, s->wsize);                 /* lea edx,[rcx+size] */
    alu_ri(7, RDX, 32);
    stub_jcc(s, CC_AE);
    mov_mr(RBX, (s32)offsetof(gc, wgp.n), RDX);
    x_rm(0, 0x81, 0, RBX, (s32)offsetof(gc, wgp_bytes)); e4((u32)s->wsize);
    x_rr(1, 0x01, RBX, RCX);                           /* add rcx,rbx */
    emit_put(s->wsize, RCX, -1, (s32)offsetof(gc, wgp.data));
    if (s->upd >= 0) mov_mr(R12, O_GPR((u32)s->upd), R11);
    u8 *b = jmp32();
    s32 rel = (s32)(s->resume - (b + 4)); memcpy(b, &rel, 4);
}

static void emit_mem(u32 insn, u32 pc, u32 pb, u32 pa_, int store, int size, int sign, int rev, int upd, int xform) {
    u32 rt = (insn >> 21) & 31, ra = (insn >> 16) & 31, rb = (insn >> 11) & 31;
    jstub *s = stub_new(insn, pc, pb, pa_);
    emit_ea(ra, rb, (s16)insn, xform, upd);
    if (store) {
        ldg(RAX, rt);
        if (size == 4) { if (!rev) bswap_r(RAX); }
        else if (size == 2) { if (!rev) { bswap_r(RAX); shift_ri(5, RAX, 16); } }
        emit_store(s, size, upd, ra);
        return;
    }
    emit_xlate(s, 0, size);
    if (size == 4) { x_rx(0, 0x8B, RAX, R13, RDX, 0, 0); if (!rev) bswap_r(RAX); }
    else if (size == 2) {
        x_rx(0, 0x0FB7, RAX, R13, RDX, 0, 0);
        if (!rev) { bswap_r(RAX); shift_ri(5, RAX, 16); }
        if (sign) x_rr(0, 0x0FBF, RAX, RAX);
    } else x_rx(0, 0x0FB6, RAX, R13, RDX, 0, 0);
    stg(rt, RAX);
    if (upd) mov_mr(R12, O_GPR(ra), R11);
    s->resume = jc;
}

/* lfs lfd stfs stfd stfiwx: size 4 (single), 8 (double), or 5 for stfiwx */
static void emit_fmem(u32 insn, u32 pc, u32 pb, u32 pa_, int store, int size, int upd, int xform) {
    u32 rt = (insn >> 21) & 31, ra = (insn >> 16) & 31, rb = (insn >> 11) & 31;
    jstub *s = stub_new(insn, pc, pb, pa_);
    fp_check(s);
    if (store) {
        if (size == 4) {
            s_rm(0xF2, 0x5A, XMM0, R12, O_PS0(rt));    /* cvtsd2ss */
            s_rr(0, 0x2E, XMM0, XMM0);                 /* ucomiss */
            stub_jcc(s, CC_P);
            movd_rx(RAX, XMM0);
            bswap_r(RAX);
        } else if (size == 8) { mov_rm64(RAX, R12, O_PS0(rt)); bswap_r64(RAX); }
        else { mov_rm(RAX, R12, O_PS0(rt)); bswap_r(RAX); size = 4; }
        emit_ea(ra, rb, (s16)insn, xform, upd);
        emit_store(s, size, upd, ra);
        return;
    }
    emit_ea(ra, rb, (s16)insn, xform, upd);
    emit_xlate(s, 0, size);
    if (size == 4) {
        x_rx(0, 0x8B, RAX, R13, RDX, 0, 0);
        bswap_r(RAX);
        movd_xr(XMM0, RAX);
        s_rr(0xF3, 0x5A, XMM0, XMM0);                  /* cvtss2sd */
        nan_stub(s, XMM0, 0);
        fst_both(rt, XMM0);
    } else {
        x_rx(1, 0x8B, RAX, R13, RDX, 0, 0);
        bswap_r64(RAX);
        mov_mr64(R12, O_PS0(rt), RAX);
    }
    if (upd) mov_mr(R12, O_GPR(ra), R11);
    s->resume = jc;
}

static u64 pow2_bits(int e) { return (u64)(1023 + e) << 52; }

/* psq_l and psq_st and their forms. The GQR's type and scale are the ones it held when the block was built, checked when it runs. */
static void emit_psq(u32 insn, u32 pc, u32 pb, u32 pa_, int store, int w, u32 gi, s32 disp, int upd, int xform) {
    u32 rt = (insn >> 21) & 31, ra = (insn >> 16) & 31, rb = (insn >> 11) & 31;
    jstub *s = stub_new(insn, pc, pb, pa_);
    fp_check(s);
    u32 half = (jx.g->cpu.spr[SPR_GQR0 + gi] >> (store ? 0 : 16)) & 0xFFFF;
    u32 bit = 1u << (gi + (store ? 0 : 8));
    if (!(jx.gqrok & bit)) {
        x_rm(0, 0x0FB7, RAX, R12, O_SPR(SPR_GQR0 + gi) + (store ? 0 : 2));
        alu_ri(7, RAX, (s32)half);
        stub_jcc(s, CC_NE);
        jx.gqrok |= bit;
    }
    u32 type = half & 7, scale = (half >> 8) & 0x3F;
    int sc = (int)(scale ^ 0x20) - 0x20, sz = (int)q_size(type), size = w ? sz : 2 * sz, pair = !w;
    if (store) {
        if (pair) fldp(XMM0, rt); else fld(XMM0, rt);
        if (type < 4) {
            s_rr(pair ? 0x66 : 0xF2, 0x5A, XMM0, XMM0);        /* to single */
            if (pair) {
                s_rr(0, 0x28, XMM1, XMM0);
                s_rr(0, 0xC2, XMM1, XMM1); e1(3);              /* cmpunordps (the unused lanes are zero) */
                s_rr(0, 0x50, RAX, XMM1);
                test_rr(RAX, RAX);
                stub_jcc(s, CC_NE);
                movq_rx(RAX, XMM0);
                shift_ri64(0, RAX, 32);
                bswap_r64(RAX);
            } else {
                s_rr(0, 0x2E, XMM0, XMM0);
                stub_jcc(s, CC_P);
                movd_rx(RAX, XMM0);
                bswap_r(RAX);
            }
        } else {
            static const double lim[4][2] = { { 0, 255 }, { 0, 65535 }, { -128, 127 }, { -32768, 32767 } };
            nan_stub(s, XMM0, pair);
            if (sc) { fconst(XMM1, pow2_bits(sc), pair); s_rr(pair ? 0x66 : 0xF2, 0x59, XMM0, XMM1); }
            fconst(XMM1, d2u(lim[type - 4][0]), pair);
            s_rr(pair ? 0x66 : 0xF2, 0x5F, XMM0, XMM1);        /* max */
            fconst(XMM1, d2u(lim[type - 4][1]), pair);
            s_rr(pair ? 0x66 : 0xF2, 0x5D, XMM0, XMM1);        /* min */
            if (pair) {
                s_rr(0x66, 0xE6, XMM0, XMM0);                  /* cvttpd2dq */
                movq_rx(RAX, XMM0);
                x_rr(1, 0x89, RAX, RCX);
                shift_ri64(5, RCX, 32);
                if (sz == 1) { movzx8(RAX, RAX); shift_ri(4, RCX, 8); alu_rr(1, RAX, RCX); }
                else { shift_ri(4, RAX, 16); x_rr(0, 0x0FB7, RCX, RCX); alu_rr(1, RAX, RCX); bswap_r(RAX); }
            } else {
                s_rr(0xF2, 0x2C, RAX, XMM0);                   /* cvttsd2si */
                if (sz == 2) { bswap_r(RAX); shift_ri(5, RAX, 16); }
            }
        }
        emit_ea(ra, rb, disp, xform, upd);
        emit_store(s, size, upd, ra);
        return;
    }
    emit_ea(ra, rb, disp, xform, upd);
    emit_xlate(s, 0, size);
    if (type < 4) {
        x_rx(pair, 0x8B, RAX, R13, RDX, 0, 0);
        if (pair) { bswap_r64(RAX); shift_ri64(0, RAX, 32); movq_xr(XMM0, RAX); s_rr(0, 0x5A, XMM0, XMM0); }
        else { bswap_r(RAX); movd_xr(XMM0, RAX); s_rr(0xF3, 0x5A, XMM0, XMM0); }
        nan_stub(s, XMM0, pair);
    } else {
        u32 ext = type == 4 ? 0x0FB6 : type == 5 ? 0x0FB7 : type == 6 ? 0x0FBE : 0x0FBF;
        s_rr(0x66, 0x57, XMM0, XMM0);
        if (sz == 1) {
            x_rx(0, ext, RAX, R13, RDX, 0, 0);
            if (pair) x_rx(0, ext, RCX, R13, RDX, 0, 1);
        } else {
            x_rx(0, 0x0FB7, RAX, R13, RDX, 0, 0);
            bswap_r(RAX); shift_ri(type == 7 ? 7 : 5, RAX, 16);
            if (pair) { x_rx(0, 0x0FB7, RCX, R13, RDX, 0, 2); bswap_r(RCX); shift_ri(type == 7 ? 7 : 5, RCX, 16); }
        }
        s_rr(0xF2, 0x2A, XMM0, RAX);                   /* cvtsi2sd */
        if (pair) { s_rr(0x66, 0x57, XMM1, XMM1); s_rr(0xF2, 0x2A, XMM1, RCX); s_rr(0x66, 0x14, XMM0, XMM1); }
        if (sc) { fconst(XMM1, pow2_bits(-sc), pair); s_rr(pair ? 0x66 : 0xF2, 0x59, XMM0, XMM1); }
    }
    if (pair) fstp(rt, XMM0);
    else { fst(rt, XMM0); mov_ri64(RAX, DBL_ONE); mov_mr64(R12, O_PS1(rt), RAX); }
    if (upd) mov_mr(R12, O_GPR(ra), R11);
    s->resume = jc;
}

/* xmm0 = xmm0 * xmm1 ± xmm2, fused */
static void emit_fma(int sub, int pair) {
    e1(0xC4); e1(0xE2); e1(0x80 | ((~XMM1 & 15) << 3) | 1);
    e1((sub ? 0xAAu : 0xA8u) + (pair ? 0 : 1));        /* vf[m]add/sub213 */
    modrm_rr(XMM0, XMM2);
}
static void emit_negate(int x) {                       /* flips the sign of both halves */
    s_rr(0x66, 0x76, XMM3, XMM3);                      /* pcmpeqd: all ones */
    e1(0x66); x_rr(0, 0x0F73, 6, XMM3); e1(63);        /* psllq 63 */
    s_rr(0x66, 0x57, x, XMM3);
}

/* the arithmetic both opcodes 59/63 and paired singles have: xmm0 = the result, before rounding to single. 0 = not one of them. */
static int emit_arith(u32 xo, u32 ra, u32 rb, u32 rc, int pair) {
    u32 p = pair ? 0x66 : 0xF2;
    void (*ldx)(int, u32) = pair ? fldp : fld;
    switch (xo) {
    case 18: ldx(XMM0, ra); ldx(XMM1, rb); s_rr(p, 0x5E, XMM0, XMM1); return 1;
    case 20: ldx(XMM0, ra); ldx(XMM1, rb); s_rr(p, 0x5C, XMM0, XMM1); return 1;
    case 21: ldx(XMM0, ra); ldx(XMM1, rb); s_rr(p, 0x58, XMM0, XMM1); return 1;
    case 25: ldx(XMM0, ra); ldx(XMM1, rc); s_rr(p, 0x59, XMM0, XMM1); return 1;
    case 24: fconst(XMM0, DBL_ONE, pair); ldx(XMM1, rb); s_rr(p, 0x5E, XMM0, XMM1); return 1;
    case 26: fconst(XMM0, DBL_ONE, pair); ldx(XMM1, rb); s_rr(p, 0x51, XMM1, XMM1); s_rr(p, 0x5E, XMM0, XMM1); return 1;
    case 28: case 29: case 30: case 31:
        if (!jit_fma) return 0;
        ldx(XMM0, ra); ldx(XMM1, rc); ldx(XMM2, rb);
        emit_fma(!(xo & 1), pair);
        if (xo & 2) emit_negate(XMM0);
        return 1;
    default: return 0;
    }
}

/* fcmp: xmm0 against xmm1 */
static void emit_fcmp(jstub *s, u32 crf) {
    s_rr(0x66, 0x2E, XMM0, XMM1);
    stub_jcc(s, CC_P);
    mov_ri(RCX, 4);
    mov_ri(RDX, 8);
    cmov(CC_B, RCX, RDX);
    mov_ri(RDX, 2);
    cmov(CC_E, RCX, RDX);
    crf_store(crf);
}

/* xmm0 = a >= 0 ? xmm1 : xmm2 (halves apart), a in xmm0 */
static void emit_sel(void) {
    s_rr(0x66, 0x57, XMM3, XMM3);
    s_rr(0x66, 0xC2, XMM3, XMM0); e1(2);               /* cmplepd: 0 <= a */
    s_rr(0x66, 0x54, XMM1, XMM3);
    s_rr(0x66, 0x55, XMM3, XMM2);                      /* andnpd */
    s_rr(0x66, 0x56, XMM1, XMM3);
    s_rr(0x66, 0x28, XMM0, XMM1);
}

static int emit_fp(u32 insn, u32 pc, u32 pb, u32 pa_) {
    u32 op = insn >> 26, d = (insn >> 21) & 31, ra = (insn >> 16) & 31, rb = (insn >> 11) & 31, rc = (insn >> 6) & 31;
    u32 xo = (insn >> 1) & 0x3FF, xo5 = xo & 31, x6 = xo & 63;
    s32 d12 = (s32)(insn << 20) >> 20;
    u8 *at = jc;
    int nst = jx.nst, fpok = jx.fpok;
    jstub *s;

    switch (op) {
    case 48: case 49: emit_fmem(insn, pc, pb, pa_, 0, 4, op & 1, 0); return 1;
    case 50: case 51: emit_fmem(insn, pc, pb, pa_, 0, 8, op & 1, 0); return 1;
    case 52: case 53: emit_fmem(insn, pc, pb, pa_, 1, 4, op & 1, 0); return 1;
    case 54: case 55: emit_fmem(insn, pc, pb, pa_, 1, 8, op & 1, 0); return 1;
    case 56: case 57: emit_psq(insn, pc, pb, pa_, 0, (insn >> 15) & 1, (insn >> 12) & 7, d12, op & 1, 0); return 1;
    case 60: case 61: emit_psq(insn, pc, pb, pa_, 1, (insn >> 15) & 1, (insn >> 12) & 7, d12, op & 1, 0); return 1;
    case 31:
        switch (xo) {
        case 535: case 567: emit_fmem(insn, pc, pb, pa_, 0, 4, xo == 567, 1); return 1;
        case 599: case 631: emit_fmem(insn, pc, pb, pa_, 0, 8, xo == 631, 1); return 1;
        case 663: case 695: emit_fmem(insn, pc, pb, pa_, 1, 4, xo == 695, 1); return 1;
        case 727: case 759: emit_fmem(insn, pc, pb, pa_, 1, 8, xo == 759, 1); return 1;
        case 983: emit_fmem(insn, pc, pb, pa_, 1, 5, 0, 1); return 1;
        default: return 0;
        }
    case 4:
        if (xo == 1014) return 0;                      /* dcbz_l */
        if (x6 == 6 || x6 == 38) { emit_psq(insn, pc, pb, pa_, 0, (insn >> 10) & 1, (insn >> 7) & 7, 0, x6 == 38, 1); return 1; }
        if (x6 == 7 || x6 == 39) { emit_psq(insn, pc, pb, pa_, 1, (insn >> 10) & 1, (insn >> 7) & 7, 0, x6 == 39, 1); return 1; }
        break;
    case 59: case 63: break;
    default: return 0;
    }

    /* register to register */
    if (op == 63 && (xo == 0 || xo == 32)) {
        s = stub_new(insn, pc, pb, pa_);
        fp_check(s);
        fld(XMM0, ra); fld(XMM1, rb);
        emit_fcmp(s, (insn >> 23) & 7);
        s->resume = jc;
        return 1;
    }
    if (op == 4 && (xo == 0 || xo == 32 || xo == 64 || xo == 96)) {
        s = stub_new(insn, pc, pb, pa_);
        fp_check(s);
        if (xo >= 64) { fld1(XMM0, ra); fld1(XMM1, rb); } else { fld(XMM0, ra); fld(XMM1, rb); }
        emit_fcmp(s, (insn >> 23) & 7);
        s->resume = jc;
        return 1;
    }
    if (insn & 1) return 0;                            /* Rc: CR1 wants FPSCR */
    s = stub_new(insn, pc, pb, pa_);
    fp_check(s);
    if (op == 4) {
        int done = 1;
        switch (xo5) {
        case 10: fld(XMM0, ra); s_rm(0xF2, 0x58, XMM0, R12, O_PS1(rb)); s_rm(0x66, 0x16, XMM0, R12, O_PS1(rc)); break;
        case 11: fld(XMM1, ra); s_rm(0xF2, 0x58, XMM1, R12, O_PS1(rb)); fld(XMM0, rc); s_rr(0x66, 0x14, XMM0, XMM1); break;
        case 12: case 13:
            fldp(XMM0, ra);
            if (xo5 == 12) fld(XMM1, rc); else fld1(XMM1, rc);
            s_rr(0x66, 0x14, XMM1, XMM1);
            s_rr(0x66, 0x59, XMM0, XMM1);
            break;
        case 14: case 15:
            if (!jit_fma) { done = -1; break; }
            fldp(XMM0, ra);
            if (xo5 == 14) fld(XMM1, rc); else fld1(XMM1, rc);
            s_rr(0x66, 0x14, XMM1, XMM1);
            fldp(XMM2, rb);
            emit_fma(0, 1);
            break;
        case 23:
            fldp(XMM0, ra); fldp(XMM1, rc); fldp(XMM2, rb);
            emit_sel();
            fstp(d, XMM0);
            s->resume = jc;
            return 1;
        case 18: case 20: case 21: case 24: case 25: case 26: case 28: case 29: case 30: case 31:
            if (!emit_arith(xo5, ra, rb, rc, 1)) done = -1;
            break;
        default: done = 0;
        }
        if (done < 0) goto undo;
        if (done) {
            s_rr(0x66, 0x5A, XMM0, XMM0);              /* cvtpd2ps */
            s_rr(0, 0x5A, XMM0, XMM0);                 /* cvtps2pd */
            nan_stub(s, XMM0, 1);
            fstp(d, XMM0);
            s->resume = jc;
            return 1;
        }
        switch (xo) {
        case 40: case 136: case 264: {                 /* ps_neg nabs abs: btc, bts, btr of the sign */
            int n = xo == 40 ? 7 : xo == 136 ? 5 : 6;
            mov_rm64(RAX, R12, O_PS0(rb)); x_rr(1, 0x0FBA, n, RAX); e1(63);
            mov_rm64(RCX, R12, O_PS1(rb)); x_rr(1, 0x0FBA, n, RCX); e1(63);
            break;
        }
        case 72: mov_rm64(RAX, R12, O_PS0(rb)); mov_rm64(RCX, R12, O_PS1(rb)); break;
        case 528: case 560: case 592: case 624:
            mov_rm64(RAX, R12, (xo & 64) ? O_PS1(ra) : O_PS0(ra));
            mov_rm64(RCX, R12, (xo & 32) ? O_PS1(rb) : O_PS0(rb));
            break;
        default: goto undo;
        }
        mov_mr64(R12, O_PS0(d), RAX);
        mov_mr64(R12, O_PS1(d), RCX);
        s->resume = jc;
        return 1;
    }
    switch (xo5) {
    case 18: case 20: case 21: case 24: case 25: case 26: case 28: case 29: case 30: case 31:
        if ((xo5 == 24 && op == 63) || (xo5 == 26 && op == 59)) goto undo;
        if (!emit_arith(xo5, ra, rb, rc, 0)) goto undo;
        if (op == 59) { s_rr(0xF2, 0x5A, XMM0, XMM0); s_rr(0xF3, 0x5A, XMM0, XMM0); }
        nan_stub(s, XMM0, 0);
        if (op == 59) fst_both(d, XMM0); else fst(d, XMM0);
        s->resume = jc;
        return 1;
    case 23:
        if (op == 59) goto undo;
        fld(XMM0, ra); fld(XMM1, rc); fld(XMM2, rb);
        emit_sel();
        fst(d, XMM0);
        s->resume = jc;
        return 1;
    default: break;
    }
    if (op == 59) goto undo;
    switch (xo) {
    case 12:                                           /* frsp */
        fld(XMM0, rb);
        s_rr(0xF2, 0x5A, XMM0, XMM0); s_rr(0xF3, 0x5A, XMM0, XMM0);
        nan_stub(s, XMM0, 0);
        fst_both(d, XMM0);
        break;
    case 14: case 15:                                  /* fctiw, fctiwz */
        s_rm(0xF2, xo == 14 ? 0x2D : 0x2C, RAX, R12, O_PS0(rb));
        alu_ri(7, RAX, (s32)0x80000000u);              /* out of range, or a NaN */
        stub_jcc(s, CC_E);
        mov_ri64(RCX, 0xFFF8000000000000ull);
        x_rr(1, 0x09, RCX, RAX);
        mov_mr64(R12, O_PS0(d), RAX);
        break;
    case 40: case 136: case 264:
        mov_rm64(RAX, R12, O_PS0(rb)); x_rr(1, 0x0FBA, xo == 40 ? 7 : xo == 136 ? 5 : 6, RAX); e1(63);
        mov_mr64(R12, O_PS0(d), RAX);
        break;
    case 72: mov_rm64(RAX, R12, O_PS0(rb)); mov_mr64(R12, O_PS0(d), RAX); break;
    default: goto undo;
    }
    s->resume = jc;
    return 1;
undo:
    jc = at; jx.nst = nst; jx.fpok = fpok;
    return 0;
}
