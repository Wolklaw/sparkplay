"""Test cases for core/gc/gekko.c. Prints the case file harness.c reads.

Every case is a short assembly program at 0x1000 that ends where the label `done` is; the
expected values are known answers (worked out by hand or from the manuals), not copied from
the interpreter. Registers r30 and r31 are free for the cases to use. Handlers go in `h=`
by vector address. Data lives at 0x2000 and up, page tables at 0x10000."""
import os, struct, sys, math
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from asm import assemble_full

M = 0xFFFFFFFF
M64 = 0xFFFFFFFFFFFFFFFF
out = []
count = 0
CODE = 0x1000


def D(x):      # double -> bits
    return struct.unpack(">Q", struct.pack(">d", x))[0]


def F(x):      # a single, as the double a register holds
    return D(struct.unpack(">f", struct.pack(">f", x))[0])


def S(x):      # single bits
    return struct.unpack(">I", struct.pack(">f", x))[0]


def sgn(v):
    return v - (1 << 32) if v & 0x80000000 else v


def crn(v):    # one CR0 nibble -> whole CR
    return v << 28


def cr0_of(r, so=0):
    return crn((8 if sgn(r) < 0 else 4 if r else 2) | so)


MSR_FP, MSR_EE, MSR_PR, MSR_IR, MSR_DR, MSR_IP, MSR_ME = 0x2000, 0x8000, 0x4000, 0x20, 0x10, 0x40, 0x1000
PSE = 0x20000000


def case(name, src, pre=None, exp=None, h=None, fp=False, ps=False, steps=None, runc=None,
         irqat=None, timed=False, mem=None, stop=None):
    global count
    count += 1
    pre = dict(pre or {})
    if fp or ps:
        pre["msr"] = pre.get("msr", 0) | MSR_FP
    if ps:
        pre["spr920"] = pre.get("spr920", 0) | PSE
    text = src + "\ndone:\n"
    for vec, t in (h or {}).items():
        text += ".org 0x%X\n%s\n" % (vec, t)
    segs, labels = assemble_full(text, CODE)
    out.append("case " + name)
    for a, words in segs.items():
        out.append("mem %x %s" % (a, " ".join("%08x" % w for w in words)))
    for a, words in (mem or {}).items():
        out.append("mem %x %s" % (a, " ".join("%08x" % (w & M) for w in words)))
    for k, v in pre.items():
        out.append("set %s %x" % (k, v & (M64 if k == "cycles" or re_fp(k) else M)))
    for k, v in (exp or {}).items():
        out.append("x %s %x" % (k, v & (M64 if k == "cycles" or re_fp(k) else M)))
    if runc:
        out.append("runc %d" % runc)
    else:
        out.append("stop %x" % (labels["done"] if stop is None else stop))
    if steps:
        out.append("steps %d" % steps)
    if irqat:
        out.append("irqat %d %d" % irqat)
    if timed:
        out.append("timed")
    out.append("endcase")
    return labels


def re_fp(k):
    return len(k) > 1 and k[0] in "fp" and k[1:].isdigit()


# ── integer arithmetic: carries, overflow, record forms ─────────────────────────────────
def addm(a, b, cin):
    t = a + b + cin
    r = t & M
    return r, t >> 32, (((a ^ r) & (b ^ r)) >> 31) & 1


PAIRS = [(1, 2), (0xFFFFFFFF, 1), (0x7FFFFFFF, 1), (0x80000000, 0x80000000),
         (0x80000000, 0xFFFFFFFF), (5, 0xFFFFFFFB), (0, 0), (0x12345678, 0x0FEDCBA9)]
for opn, setca, usecin, sub in [("add", 0, 0, 0), ("addc", 1, 0, 0), ("adde", 1, 1, 0),
                                ("subf", 0, 0, 1), ("subfc", 1, 0, 1), ("subfe", 1, 1, 1)]:
    for i, (a, b) in enumerate(PAIRS):
        cin0 = i & 1 if usecin else 0
        ra, rb = a, b
        if sub:
            r, ca, ov = addm((~a) & M, b, cin0 if usecin else 1)
        else:
            r, ca, ov = addm(a, b, cin0)
        xer = (cin0 << 29) if usecin else 0
        pre_ca = (0x20000000 if usecin and cin0 else 0)
        exp_xer = (ca << 29 if setca else 0) | (ov * 0xC0000000)
        case("int/%so./%d" % (opn, i), "%so. r3, r4, r5" % opn,
             pre={"r4": a, "r5": b, "xer": pre_ca},
             exp={"r3": r, "cr": cr0_of(r, ov), "xer": exp_xer})

case("int/add_nonrecord_keeps_cr", "add r3, r4, r5", pre={"r4": 1, "r5": 2, "cr": 0x12345678},
     exp={"r3": 3, "cr": 0x12345678})
case("int/xer_so_sticky", "addo r3, r4, r5\naddo r6, r7, r8",
     pre={"r4": 0x7FFFFFFF, "r5": 1, "r7": 1, "r8": 1},
     exp={"r3": 0x80000000, "r6": 2, "xer": 0x80000000})
case("int/addo_clears_ov_keeps_so", "addo. r6, r7, r8", pre={"r7": 1, "r8": 1, "xer": 0xC0000000},
     exp={"r6": 2, "xer": 0x80000000, "cr": crn(5)})
case("int/addi_ra0_is_zero", "addi r3, r0, 5\naddi r4, r1, 5", pre={"r0": 99, "r1": 10},
     exp={"r3": 5, "r4": 15})
case("int/addis", "addis r3, r0, 0x8001\naddis r4, r5, -1", pre={"r5": 0x10000},
     exp={"r3": 0x80010000, "r4": 0})
case("int/li_lis_negative", "li r3, -1\nlis r4, -2", exp={"r3": M, "r4": 0xFFFE0000})
case("int/addic_carry", "addic r3, r4, 1", pre={"r4": M}, exp={"r3": 0, "xer": 0x20000000})
case("int/addic_dot_cr0", "addic. r3, r4, -1", pre={"r4": 1}, exp={"r3": 0, "xer": 0x20000000, "cr": crn(2)})
case("int/addic_no_carry", "addic r3, r4, 1", pre={"r4": 5, "xer": 0x20000000},
     exp={"r3": 6, "xer": 0})
case("int/subfic", "subfic r3, r4, 10", pre={"r4": 3}, exp={"r3": 7, "xer": 0x20000000})
case("int/subfic_borrow", "subfic r3, r4, 3", pre={"r4": 10}, exp={"r3": 0xFFFFFFF9, "xer": 0})
case("int/mulli", "mulli r3, r4, -3", pre={"r4": 7}, exp={"r3": (-21) & M})
for opn, ra, rb, r, ov in [("neg", 5, 0, (-5) & M, 0), ("neg", 0x80000000, 0, 0x80000000, 1),
                           ("neg", 0, 0, 0, 0)]:
    case("int/%so./%x" % (opn, ra), "nego. r3, r4", pre={"r4": ra},
         exp={"r3": r, "cr": cr0_of(r, ov), "xer": ov * 0xC0000000})
for ca0 in (0, 1):
    for a in (0, 5, 0xFFFFFFFF, 0x80000000, 0x7FFFFFFF):
        for opn, k in [("addze", (0, 0)), ("addme", (M, 0)), ("subfze", (0, 1)), ("subfme", (M, 1))]:
            if a not in (0, 0xFFFFFFFF) and ca0 == 1 and a != 0x7FFFFFFF:
                continue
            aa = (~a) & M if k[1] else a
            r, ca, ov = addm(aa, k[0], ca0)
            case("int/%so./%x/ca%d" % (opn, a, ca0), "%so. r3, r4" % opn,
                 pre={"r4": a, "xer": ca0 << 29},
                 exp={"r3": r, "cr": cr0_of(r, ov), "xer": (ca << 29) | ov * 0xC0000000})

# multiply and divide
for a, b, hi_s, hi_u, lo in [(2, 3, 0, 0, 6), (0xFFFFFFFF, 0xFFFFFFFF, 0, 0xFFFFFFFE, 1),
                             (0x80000000, 2, 0xFFFFFFFF, 1, 0), (0x7FFFFFFF, 0x7FFFFFFF, 0x3FFFFFFF, 0x3FFFFFFF, 1),
                             (0x10000, 0x10000, 1, 1, 0)]:
    case("int/mulhw/%x*%x" % (a, b), "mulhw r3, r4, r5\nmulhwu r6, r4, r5\nmullw r7, r4, r5",
         pre={"r4": a, "r5": b}, exp={"r3": hi_s, "r6": hi_u, "r7": lo})
case("int/mullwo_overflow", "mullwo. r3, r4, r5", pre={"r4": 0x10000, "r5": 0x10000},
     exp={"r3": 0, "cr": crn(3), "xer": 0xC0000000})
case("int/mullwo_ok", "mullwo. r3, r4, r5", pre={"r4": (-3) & M, "r5": 4},
     exp={"r3": (-12) & M, "cr": crn(8), "xer": 0})
for opn, a, b, r, ov in [
        ("divw", 100, 7, 14, 0), ("divw", (-100) & M, 7, (-14) & M, 0), ("divw", 100, (-7) & M, (-14) & M, 0),
        ("divw", (-100) & M, (-7) & M, 14, 0), ("divw", 5, 0, 0, 1), ("divw", (-5) & M, 0, M, 1),
        ("divw", 0, 0, 0, 1), ("divw", 0x80000000, M, M, 1), ("divw", 0x80000000, 1, 0x80000000, 0),
        ("divw", 0x80000000, 2, 0xC0000000, 0),
        ("divwu", 100, 7, 14, 0), ("divwu", 0xFFFFFFFF, 2, 0x7FFFFFFF, 0), ("divwu", 5, 0, 0, 1),
        ("divwu", 0x80000000, M, 0, 0), ("divwu", 0, 0, 0, 1)]:
    case("int/%so/%x/%x" % (opn, a, b), "%so. r3, r4, r5" % opn, pre={"r4": a, "r5": b},
         exp={"r3": r, "xer": ov * 0xC0000000, "cr": cr0_of(r, ov)})
case("int/divw_no_oe_no_ov", "divw r3, r4, r5", pre={"r4": 5, "r5": 0}, exp={"r3": 0, "xer": 0})

# logical, shifts, extends
for opn, f in [("and", lambda a, b: a & b), ("andc", lambda a, b: a & ~b & M), ("or", lambda a, b: a | b),
               ("orc", lambda a, b: (a | ~b) & M), ("xor", lambda a, b: a ^ b), ("nand", lambda a, b: ~(a & b) & M),
               ("nor", lambda a, b: ~(a | b) & M), ("eqv", lambda a, b: ~(a ^ b) & M)]:
    a, b = 0xF0F0FF00, 0x00FF0FF0
    r = f(a, b)
    case("int/" + opn, "%s. r3, r4, r5" % opn, pre={"r4": a, "r5": b}, exp={"r3": r, "cr": cr0_of(r)})
case("int/or_imm", "ori r3, r4, 0x00F0\noris r5, r4, 0x1234\nxori r6, r4, 0xFFFF\nxoris r7, r4, 0xFFFF",
     pre={"r4": 0x0F0F0F0F},
     exp={"r3": 0x0F0F0FFF, "r5": 0x1F3F0F0F, "r6": 0x0F0FF0F0, "r7": 0xF0F00F0F})
case("int/andi_dot", "andi. r3, r4, 0xFF00\nandis. r5, r4, 0x8000", pre={"r4": 0x8000FF00},
     exp={"r3": 0xFF00, "r5": 0x80000000, "cr": cr0_of(0x80000000)})
case("int/andi_zero", "andi. r3, r4, 0xFF", pre={"r4": 0x100}, exp={"r3": 0, "cr": crn(2)})
case("int/andi_so_in_cr0", "andi. r3, r4, 0xFF", pre={"r4": 1, "xer": 0x80000000}, exp={"cr": crn(5)})
case("int/mr_not", "mr r3, r4\nnot r5, r4", pre={"r4": 0x12345678}, exp={"r3": 0x12345678, "r5": 0xEDCBA987})
for n in (0, 1, 31, 32, 33, 63):
    case("int/slw/%d" % n, "slw r3, r4, r5\nsrw r6, r4, r5", pre={"r4": 0x80000001, "r5": n},
         exp={"r3": (0x80000001 << n) & M if n < 32 else 0, "r6": 0x80000001 >> n if n < 32 else 0})
for s, n, r, ca in [(0x80000000, 4, 0xF8000000, 0), (0x80000001, 4, 0xF8000000, 1), (0x7FFFFFFF, 4, 0x07FFFFFF, 0),
                    (0x80000000, 31, 0xFFFFFFFF, 0), (0x80000001, 31, 0xFFFFFFFF, 1), (0x80000000, 32, M, 1),
                    (5, 32, 0, 0), (0xFFFFFFF0, 4, 0xFFFFFFFF, 0), (0xFFFFFFF8, 4, 0xFFFFFFFF, 1), (0x80000000, 0, 0x80000000, 0)]:
    case("int/sraw/%x/%d" % (s, n), "sraw. r3, r4, r5", pre={"r4": s, "r5": n},
         exp={"r3": r, "xer": ca << 29, "cr": cr0_of(r)})
    if n < 32:
        case("int/srawi/%x/%d" % (s, n), "srawi. r3, r4, %d" % n, pre={"r4": s},
             exp={"r3": r, "xer": ca << 29, "cr": cr0_of(r)})
for v, r in [(0, 32), (1, 31), (0x80000000, 0), (0x00010000, 15), (M, 0)]:
    case("int/cntlzw/%x" % v, "cntlzw. r3, r4", pre={"r4": v}, exp={"r3": r, "cr": cr0_of(r)})
case("int/extsb_extsh", "extsb r3, r4\nextsh r5, r4\nextsb. r6, r7", pre={"r4": 0x12348085, "r7": 0x7F},
     exp={"r3": 0xFFFFFF85, "r5": 0xFFFF8085, "r6": 0x7F, "cr": crn(4)})

# rotates
case("rot/rlwinm_basic", "rlwinm r3, r4, 8, 24, 31", pre={"r4": 0x12345678}, exp={"r3": 0x12})
case("rot/rlwinm_wrap_mask", "rlwinm r3, r4, 0, 28, 3", pre={"r4": 0xFFFFFFFF}, exp={"r3": 0xF000000F})
case("rot/rlwinm_wrap_mask2", "rlwinm r3, r4, 4, 30, 1", pre={"r4": 0x12345678}, exp={"r3": 0x80000001 & 0x23456781})
case("rot/rlwinm_full", "rlwinm. r3, r4, 4, 0, 31", pre={"r4": 0x12345678}, exp={"r3": 0x23456781, "cr": cr0_of(0x23456781)})
case("rot/rlwinm_mb_eq_me", "rlwinm r3, r4, 0, 15, 15", pre={"r4": M}, exp={"r3": 0x10000})
case("rot/slwi_srwi", "slwi r3, r4, 8\nsrwi r5, r4, 8\nclrlwi r6, r4, 16\nclrrwi r7, r4, 8",
     pre={"r4": 0x12345678}, exp={"r3": 0x34567800, "r5": 0x123456, "r6": 0x5678, "r7": 0x12345600})
case("rot/rotlwi", "rotlwi r3, r4, 4\nrotrwi r5, r4, 4", pre={"r4": 0x12345678},
     exp={"r3": 0x23456781, "r5": 0x81234567})
case("rot/rlwimi", "rlwimi r3, r4, 16, 8, 15", pre={"r3": 0xAAAAAAAA, "r4": 0x000000CC},
     exp={"r3": 0xAACCAAAA})
case("rot/rlwimi_dot", "rlwimi. r3, r4, 0, 0, 31", pre={"r3": 5, "r4": 0}, exp={"r3": 0, "cr": crn(2)})
case("rot/rlwnm", "rlwnm r3, r4, r5, 0, 31\nrlwnm r6, r4, r5, 28, 31", pre={"r4": 0x12345678, "r5": 36},
     exp={"r3": 0x23456781, "r6": 1})
case("rot/inslwi_extlwi", "extlwi r3, r4, 8, 4\nextrwi r5, r4, 8, 4", pre={"r4": 0x12345678},
     exp={"r3": 0x23000000, "r5": 0x23})

# compares
case("cmp/signed", "cmpw cr0, r3, r4\ncmpw cr1, r4, r3\ncmpw cr2, r3, r3", pre={"r3": M, "r4": 1},
     exp={"cr": 0x84200000})
case("cmp/unsigned", "cmplw cr0, r3, r4\ncmplw cr7, r4, r3", pre={"r3": M, "r4": 1},
     exp={"cr": 0x40000008})
case("cmp/imm", "cmpwi cr3, r3, -1\ncmplwi cr4, r3, 0xFFFF\ncmpwi r3, 5", pre={"r3": M},
     exp={"cr": (8 << 28) | (2 << 16) | (4 << 12)})
case("cmp/so_copied", "cmpwi r3, 0", pre={"r3": 0, "xer": 0x80000000}, exp={"cr": crn(3)})
case("cmp/cmpwi_neg_vs_pos", "cmpwi r3, -5\ncmpwi cr1, r3, 5", pre={"r3": 0}, exp={"cr": (4 << 28) | (8 << 24)})
case("cmp/cmplwi_unsigned_imm", "cmplwi r3, 0xFFFF", pre={"r3": 0x10000}, exp={"cr": crn(4)})

# condition register
case("cr/mfcr_mtcrf", "mtcrf 0x81, r3\nmfcr r4", pre={"r3": 0xABCDEF12, "cr": 0x12345678},
     exp={"r4": 0xA2345672, "cr": 0xA2345672})
case("cr/mtcr", "mtcr r3", pre={"r3": 0xDEADBEEF}, exp={"cr": 0xDEADBEEF})
case("cr/crand_etc", "crand 0, 1, 2\ncror 4, 1, 2\ncrxor 5, 1, 1\ncrnor 6, 1, 2\ncrandc 7, 1, 2\ncreqv 8, 1, 2\ncrorc 9, 1, 2\ncrnand 10, 1, 2",
     pre={"cr": 0x60000000},
     exp={"cr": 0x60000000 | 0x80000000 | (1 << 27) | (1 << 23) | (1 << 22)})
case("cr/mcrf", "mcrf 7, 1", pre={"cr": 0x05000000}, exp={"cr": 0x05000005})
case("cr/mcrxr", "mcrxr 2", pre={"xer": 0xE000007F}, exp={"cr": 0x00E00000, "xer": 0x0000007F})
case("cr/cr_logic_bit_numbering", "crset_bit0: cror 31, 0, 0", pre={"cr": 0x80000000}, exp={"cr": 0x80000001})

# ── branches ──────────────────────────────────────────────────────────────────────────
case("br/b_forward", "b skip\nli r3, 1\nskip: li r4, 2", exp={"r3": 0, "r4": 2})
case("br/b_backward_loop", "li r3, 0\nli r4, 5\nmtctr r4\nlp: addi r3, r3, 2\nbdnz lp", exp={"r3": 10, "ctr": 0})
case("br/bl_sets_lr", "bl f\nli r4, 7\nb done\nf: mflr r3\nblr", exp={"r4": 7, "r3": CODE + 4})
case("br/bla_absolute", "bla 0x1010\nli r4, 1\nb done\n.org 0x1010\nmflr r3\nblr", exp={"r3": CODE + 4, "r4": 1})
case("br/ba_absolute", "ba 0x1008\nli r3, 1\nli r4, 2", exp={"r3": 0, "r4": 2})
case("br/blr_conditional", "cmpwi r3, 0\nbeqlr\nli r4, 1", pre={"r3": 0, "lr": CODE + 0x0C}, exp={"r4": 0, "pc": CODE + 0x0C})
for nm, bo, ctr0, condv, taken, ctr1 in [
        ("bo0_ctr2_false", 0, 2, 0, 1, 1), ("bo0_ctr1_false", 0, 1, 0, 0, 0), ("bo0_ctr2_true", 0, 2, 1, 0, 1),
        ("bo2_ctr1_false", 2, 1, 0, 1, 0), ("bo2_ctr2_false", 2, 2, 0, 0, 1), ("bo2_ctr1_true", 2, 1, 1, 0, 0),
        ("bo4_false", 4, 7, 0, 1, 7), ("bo4_true", 4, 7, 1, 0, 7),
        ("bo8_ctr2_true", 8, 2, 1, 1, 1), ("bo8_ctr1_true", 8, 1, 1, 0, 0), ("bo8_ctr2_false", 8, 2, 0, 0, 1),
        ("bo10_ctr1_true", 10, 1, 1, 1, 0), ("bo10_ctr2_true", 10, 2, 1, 0, 1),
        ("bo12_true", 12, 7, 1, 1, 7), ("bo12_false", 12, 7, 0, 0, 7),
        ("bo16_ctr2", 16, 2, 0, 1, 1), ("bo16_ctr1", 16, 1, 1, 0, 0),
        ("bo18_ctr1", 18, 1, 0, 1, 0), ("bo18_ctr2", 18, 2, 1, 0, 1),
        ("bo20_always", 20, 5, 0, 1, 5)]:
    case("br/bc_" + nm, "bc %d, 2, t\nli r3, 1\nb done\nt: li r3, 2" % bo,
         pre={"ctr": ctr0, "cr": condv << 29}, exp={"r3": 2 if taken else 1, "ctr": ctr1})
for nm, bo, ctr0, condv, taken, ctr1 in [("bo12_t", 12, 9, 1, 1, 9), ("bo4_f", 4, 9, 1, 0, 9),
                                         ("bo16_ctr1", 16, 1, 0, 0, 0), ("bo16_ctr3", 16, 3, 0, 1, 2),
                                         ("bo20", 20, 3, 0, 1, 3), ("bo8_ctr2_t", 8, 2, 1, 1, 1)]:
    case("br/bclr_" + nm, "bclr %d, 2\nli r3, 1\nb done" % bo,
         pre={"ctr": ctr0, "cr": condv << 29, "lr": CODE + 0xC},
         exp={"r3": 0 if taken else 1, "ctr": ctr1})
case("br/bcctr_no_decrement", "bcctr 16, 0\nli r3, 1\nb done", pre={"ctr": CODE + 0x0C}, exp={"r3": 0, "ctr": CODE + 0x0C})
case("br/bctr_bctrl", "bctrl\nli r4, 5\nb done\n.org 0x1020\nmflr r3\nblr", pre={"ctr": 0x1020},
     exp={"r3": CODE + 4, "r4": 5})
case("br/bcl_lk_even_untaken", "bcl 12, 2, done", pre={"cr": 0}, exp={"lr": CODE + 4})
case("br/bc_ca_absolute", "bca 20, 0, 0x1008\nli r3, 1\nli r4, 2", exp={"r3": 0, "r4": 2})
case("br/blr_clears_low_bits", "blr", pre={"lr": 0x1007}, stop=0x1004, exp={"pc": 0x1004})
case("br/beq_bne_blt_bgt", "cmpwi r3, 5\nbeq e\nli r4, 1\ne: bne n\nli r5, 1\nn: blt l\nli r6, 1\nl: bgt g\nli r7, 1\ng: nop",
     pre={"r3": 5}, exp={"r4": 0, "r5": 1, "r6": 1, "r7": 1})
case("br/bso_bns", "bso s\nli r3, 1\ns: bns n\nli r4, 1\nn: nop", pre={"cr": 0x10000000}, exp={"r3": 0, "r4": 1})
case("br/bdz", "bdz t\nli r3, 1\nt: nop", pre={"ctr": 1}, exp={"r3": 0, "ctr": 0})

# ── loads and stores ─────────────────────────────────────────────────────────────────
D0 = 0x2000
mem0 = {D0: [0x80FF1234, 0x56789ABC]}
case("mem/lwz_lbz_lhz_lha", "lwz r3, 0(r4)\nlbz r5, 0(r4)\nlhz r6, 0(r4)\nlha r7, 0(r4)\nlbz r8, 3(r4)\nlha r9, 2(r4)",
     pre={"r4": D0}, mem=mem0, exp={"r3": 0x80FF1234, "r5": 0x80, "r6": 0x80FF, "r7": 0xFFFF80FF, "r8": 0x34, "r9": 0x1234})
case("mem/lwz_ra0", "lwz r3, 0x2004(0)", mem=mem0, exp={"r3": 0x56789ABC})
case("mem/stw_stb_sth", "stw r3, 0(r4)\nstb r5, 4(r4)\nsth r6, 6(r4)", pre={"r3": 0x01020304, "r4": D0, "r5": 0xAB, "r6": 0xCDEF},
     exp={"m32:2000": 0x01020304, "m8:2004": 0xAB, "m16:2006": 0xCDEF})
case("mem/negative_disp", "lwz r3, -4(r4)", pre={"r4": D0 + 4}, mem=mem0, exp={"r3": 0x80FF1234})
case("mem/update_forms", "lwzu r3, 4(r4)\nstwu r3, 4(r4)\nlbzu r5, 1(r4)\nlhzu r6, 1(r4)\nlhau r7, 2(r4)\nstbu r5, 1(r4)\nsthu r6, 2(r4)",
     pre={"r4": D0}, mem=mem0,
     exp={"r3": 0x56789ABC, "r4": D0 + 15, "r5": 0x78})
case("mem/lwzu_updates_ra", "lwzu r3, 4(r4)", pre={"r4": D0}, mem=mem0, exp={"r3": 0x56789ABC, "r4": D0 + 4})
case("mem/stwu_updates_ra", "stwu r3, -8(r1)", pre={"r1": D0 + 16, "r3": 7}, exp={"r1": D0 + 8, "m32:2008": 7})
case("mem/indexed", "lwzx r3, r4, r5\nlbzx r6, r4, r5\nlhzx r7, r4, r5\nlhax r8, r4, r5\nstwx r9, r4, r10\nstbx r9, r4, r11\nsthx r9, r4, r12",
     pre={"r4": D0, "r5": 0, "r9": 0xAABBCCDD, "r10": 8, "r11": 12, "r12": 16}, mem=mem0,
     exp={"r3": 0x80FF1234, "r6": 0x80, "r7": 0x80FF, "r8": 0xFFFF80FF, "m32:2008": 0xAABBCCDD, "m8:200c": 0xDD, "m16:2010": 0xCCDD})
case("mem/indexed_update", "lwzux r3, r4, r5\nstwux r3, r4, r5\nlbzux r6, r4, r5\nlhzux r7, r4, r5\nlhaux r8, r4, r5\nstbux r3, r4, r5\nsthux r3, r4, r5",
     pre={"r4": D0, "r5": 4}, mem=mem0, exp={"r3": 0x56789ABC, "r4": D0 + 28})
case("mem/indexed_ra0", "lwzx r3, 0, r5", pre={"r5": D0 + 4, "r0": 99}, mem=mem0, exp={"r3": 0x56789ABC})
case("mem/byte_reverse", "lwbrx r3, r4, r5\nlhbrx r6, r4, r5\nstwbrx r7, r4, r8\nsthbrx r7, r4, r9",
     pre={"r4": D0, "r5": 0, "r7": 0x11223344, "r8": 8, "r9": 12}, mem=mem0,
     exp={"r3": 0x3412FF80, "r6": 0xFF80, "m32:2008": 0x44332211, "m16:200c": 0x4433})
case("mem/lmw_stmw", "lmw r28, 0(r4)\nstmw r28, 16(r4)", pre={"r4": D0},
     mem={D0: [1, 2, 3, 4]}, exp={"r28": 1, "r29": 2, "r30": 3, "r31": 4, "m32:2010": 1, "m32:2014": 2, "m32:2018": 3, "m32:201c": 4})
case("mem/lswi_full_words", "lswi r5, r4, 8", pre={"r4": D0}, mem={D0: [0x11223344, 0x55667788]}, exp={"r5": 0x11223344, "r6": 0x55667788})
case("mem/lswi_partial", "lswi r5, r4, 6", pre={"r4": D0, "r6": M}, mem={D0: [0x11223344, 0x55667788]},
     exp={"r5": 0x11223344, "r6": 0x55660000})
case("mem/lswi_zero_means_32", "lswi r0, r4, 0", pre={"r4": D0}, mem={D0: list(range(1, 9))},
     exp={"r0": 1, "r1": 2, "r7": 8})
case("mem/lswi_wraps_regs", "lswi r31, r4, 8", pre={"r4": D0}, mem={D0: [0xAABBCCDD, 0x01020304]}, exp={"r31": 0xAABBCCDD, "r0": 0x01020304})
case("mem/lswx", "lswx r5, r4, r6", pre={"r4": D0, "r6": 3, "xer": 5}, mem={D0: [0x11223344]}, exp={"r5": 0x44000000})
case("mem/stswi", "stswi r5, r4, 6", pre={"r4": D0, "r5": 0x11223344, "r6": 0x55667788},
     exp={"m32:2000": 0x11223344, "m16:2004": 0x5566, "m8:2006": 0})
case("mem/stswx", "stswx r5, r4, r6", pre={"r4": D0, "r5": 0x11223344, "r6": 0, "xer": 3}, exp={"m16:2000": 0x1122, "m8:2002": 0x33, "m8:2003": 0})
case("mem/lwarx_stwcx_ok", "lwarx r3, 0, r4\naddi r3, r3, 1\nstwcx. r3, 0, r4", pre={"r4": D0}, mem={D0: [41]},
     exp={"r3": 42, "m32:2000": 42, "cr": crn(2), "reserve": 0})
case("mem/stwcx_no_reservation", "stwcx. r3, 0, r4", pre={"r4": D0, "r3": 9}, mem={D0: [41]},
     exp={"m32:2000": 41, "cr": crn(0)})
case("mem/stwcx_wrong_address", "lwarx r5, 0, r4\nstwcx. r3, 0, r6", pre={"r4": D0, "r6": D0 + 4, "r3": 9}, mem={D0: [1, 2]},
     exp={"m32:2004": 2, "cr": crn(0)})
case("mem/stwcx_so", "lwarx r5, 0, r4\nstwcx. r3, 0, r4", pre={"r4": D0, "r3": 9, "xer": 0x80000000},
     exp={"m32:2000": 9, "cr": crn(3)})
case("mem/stwcx_clears_reservation", "lwarx r5, 0, r4\nstwcx. r3, 0, r4\nstwcx. r6, 0, r4", pre={"r4": D0, "r3": 9, "r6": 10},
     exp={"m32:2000": 9, "cr": crn(0)})
case("mem/misaligned_lwz_ok", "lwz r3, 1(r4)\nlhz r5, 1(r4)\nstw r3, 9(r4)", pre={"r4": D0}, mem={D0: [0x01020304, 0x05060708]},
     exp={"r3": 0x02030405, "r5": 0x0203, "m32:2009": 0x02030405})
case("mem/page_crossing_lwz", "lwz r3, 0(r4)\nstw r3, 0x100(r4)", pre={"r4": 0x2FFE}, mem={0x2FFC: [0x01020304], 0x3000: [0x05060708]},
     exp={"r3": 0x03040506, "m32:30fe": 0x03040506}, stop=None)
case("mem/bus_slow_path", "lwz r3, 0(r4)\nstw r3, 8(r4)\nstb r5, 12(r4)\nlhz r6, 0(r4)",
     pre={"r4": 0x08000100, "r5": 0x7A, "bus32:8000100": 0x12345678},
     exp={"r3": 0x12345678, "bus32:8000108": 0x12345678, "r6": 0x1234, "bus32:800010c": 0x7A000000})
case("mem/write_gather", "stw r3, 0(r4)\nstw r3, 4(r4)", pre={"r4": 0x0C008000, "r3": 0xCAFEBABE}, exp={"wgn": 2, "wg": 0xCAFEBABE})
case("mem/dcbz_zeroes_32", "dcbz 0, r4", pre={"r4": D0 + 0x15, "m32:1fe0": M, "m32:2000": M, "m32:2010": M, "m32:201c": M, "m32:2020": M, "m32:1fff": M},
     exp={"m32:2000": 0, "m32:2010": 0, "m32:201c": 0, "m32:2020": M, "m32:1fe0": M})
case("mem/cache_ops_are_nops", "dcbt 0, r4\ndcbtst 0, r4\ndcbf 0, r4\ndcbst 0, r4\nicbi 0, r4\nsync\neisync_placeholder: eieio\nisync\ntlbsync",
     pre={"r4": D0, "m32:2000": 0x5A5A5A5A}, exp={"m32:2000": 0x5A5A5A5A})
case("mem/dcbi_privileged_ok", "dcbi 0, r4", pre={"r4": D0, "m32:2000": 7}, exp={"m32:2000": 7})

# ── traps, sc, program ───────────────────────────────────────────────────────────────
H700 = "mfsrr0 r20\nmfsrr1 r21\nb done"
H = lambda v: "mfsrr0 r20\nmfsrr1 r21\nb done"
case("trap/tw_equal_taken", "tw 4, r3, r4\nli r5, 1", pre={"r3": 5, "r4": 5}, h={0x700: H700},
     exp={"r5": 0, "r20": CODE, "r21": 0x20000})
case("trap/tw_not_taken", "tw 4, r3, r4\nli r5, 1", pre={"r3": 5, "r4": 6}, h={0x700: H700}, exp={"r5": 1})
for nm, to, a, b, tk in [("lt_signed", 16, M, 1, 1), ("gt_signed", 8, 1, M, 1), ("lt_unsigned", 2, 1, M, 1),
                         ("gt_unsigned", 1, M, 1, 1), ("lt_signed_no", 16, 1, M, 0), ("unsigned_vs_signed", 2, M, 1, 0),
                         ("eq_no", 4, 1, 2, 0), ("all", 31, 3, 9, 1), ("none", 0, 3, 3, 0)]:
    case("trap/tw_" + nm, "tw %d, r3, r4\nli r5, 1" % to, pre={"r3": a, "r4": b}, h={0x700: H700},
         exp={"r5": 0 if tk else 1})
case("trap/twi", "twi 4, r3, -1\nli r5, 1", pre={"r3": M}, h={0x700: H700}, exp={"r5": 0, "r20": CODE, "r21": 0x20000})
case("trap/trap_unconditional", "tw 31, r0, r0\nli r5, 1", h={0x700: H700}, exp={"r5": 0, "r20": CODE})
case("trap/srr1_keeps_msr_low", "tw 31, r3, r3", pre={"msr": 0x1000 | 0x2000}, h={0x700: H700}, exp={"r21": 0x3000 | 0x20000, "msr": 0x1000})
case("trap/sc", "li r3, 1\nsc\nli r4, 2", h={0xC00: "mfsrr0 r20\nmfsrr1 r21\nb done"},
     pre={"msr": 0x8000 | 0x2000 | 0x1000}, exp={"r4": 0, "r20": CODE + 8, "r21": 0xB000, "msr": 0x1000})
case("trap/sc_ip_vector", "sc", pre={"msr": MSR_IP}, stop=0xFFF00C00, exp={"pc": 0xFFF00C00, "msr": MSR_IP, "spr26": CODE + 4})
case("trap/unknown_opcode_stops", "nop\n.word 0x00000000\nnop", exp={"halt": 1, "pc": CODE + 4})
case("trap/unknown_xo_stops", ".word 0x04000000", exp={"halt": 1})

# ── SPRs, MSR, supervisor ───────────────────────────────────────────────────────────
case("spr/lr_ctr_xer", "mtlr r3\nmtctr r4\nmtxer r5\nmflr r6\nmfctr r7\nmfxer r8",
     pre={"r3": 0x1234, "r4": 0x5678, "r5": 0xA000007F}, exp={"r6": 0x1234, "r7": 0x5678, "r8": 0xA000007F, "lr": 0x1234, "ctr": 0x5678, "xer": 0xA000007F})
case("spr/srr_sprg", "mtsrr0 r3\nmtsrr1 r4\nmtsprg0 r5\nmtsprg1 r6\nmtsprg2 r7\nmtsprg3 r8\nmfsrr0 r13\nmfsrr1 r14\nmfsprg0 r15\nmfsprg3 r16",
     pre={"r3": 1, "r4": 2, "r5": 3, "r6": 4, "r7": 5, "r8": 6}, exp={"r13": 1, "r14": 2, "r15": 3, "r16": 6, "spr272": 3, "spr273": 4, "spr274": 5, "spr275": 6})
case("spr/dsisr_dar_sdr1", "mtdsisr r3\nmtdar r4\nmtsdr1 r5\nmfdsisr r6\nmfdar r7\nmfsdr1 r8", pre={"r3": 9, "r4": 8, "r5": 7},
     exp={"r6": 9, "r7": 8, "r8": 7})
case("spr/pvr", "mfpvr r3\nmtpvr r4\nmfpvr r5", pre={"r4": 0}, exp={"r3": 0x00083214, "r5": 0x00083214})
case("spr/hid_roundtrip", "mthid0 r3\nmthid1 r4\nmfhid0 r5\nmfhid1 r6", pre={"r3": 0x8000C000, "r4": 0x80000000},
     exp={"r5": 0x8000C000, "r6": 0x80000000})
case("spr/hid0_flash_invalidate_self_clears", "mthid0 r3\nmfhid0 r4", pre={"r3": 0x0000CC00 | 0x8000}, exp={"r4": 0x0000C000 | 0x8000})
case("spr/l2cr_roundtrip", "mtl2cr r3\nmfl2cr r4", pre={"r3": 0x80000000 | 0x40000000}, exp={"r4": 0xC0000000})
case("spr/gqr_wpar", "mtgqr0 r3\nmtgqr7 r4\nmfgqr0 r5\nmfgqr7 r6\nmtwpar r7\nmfwpar r8", pre={"r3": 0x00040004, "r4": 0x3F073F07, "r7": 0x0C008000},
     exp={"r5": 0x00040004, "r6": 0x3F073F07, "r8": 0x0C008000})
case("spr/ear_unknown_stores", "mtspr 0x1F5, r3\nmfspr r4, 0x1F5", pre={"r3": 77}, exp={"r4": 77})
case("spr/bats_roundtrip", "mtibat2u r3\nmtibat2l r4\nmtdbat3u r5\nmtdbat3l r6\nmfibat2u r13\nmfdbat3l r14",
     pre={"r3": 0x1FFC | 3, "r4": 2, "r5": 7, "r6": 0x12}, exp={"r13": 0x1FFF, "r14": 0x12})
case("spr/mfmsr_mtmsr", "mfmsr r3\nmtmsr r4\nmfmsr r5", pre={"msr": 0x2000, "r4": 0xB000},
     exp={"r3": 0x2000, "r5": 0xB000, "msr": 0xB000})
case("spr/sr_roundtrip", "mtsr 3, r4\nmfsr r5, 3\nmtsrin r6, r7\nmfsrin r8, r7", pre={"r4": 0x123456, "r7": 0x50000000, "r6": 0x654321},
     exp={"sr3": 0x123456, "r5": 0x123456, "sr5": 0x654321, "r8": 0x654321})
case("spr/tlbie_nop", "tlbie r4\ntlbsync", pre={"r4": 0x1000})
case("spr/user_mfspr_privileged_traps", "mfspr r3, 26\nli r4, 1", pre={"msr": MSR_PR}, h={0x700: "mfsrr0 r20\nmfsrr1 r21\nb done"},
     exp={"r4": 0, "r20": CODE, "r21": 0x40000 | MSR_PR})
case("spr/user_mfmsr_traps", "mfmsr r3", pre={"msr": MSR_PR}, h={0x700: H700}, exp={"r20": CODE, "r21": 0x40000 | MSR_PR})
case("spr/user_mtmsr_traps", "mtmsr r3", pre={"msr": MSR_PR}, h={0x700: H700}, exp={"r20": CODE})
case("spr/user_mfspr_lr_ok", "mflr r3", pre={"msr": MSR_PR, "lr": 5}, exp={"r3": 5})
case("spr/user_mftb_ok", "mftb r3", pre={"msr": MSR_PR, "cycles": 1200000}, exp={"r3": 100000})
case("spr/user_rfi_traps", "rfi", pre={"msr": MSR_PR}, h={0x700: H700}, exp={"r20": CODE})
case("spr/user_mtsr_traps", "mtsr 1, r3", pre={"msr": MSR_PR}, h={0x700: H700}, exp={"r20": CODE})
case("spr/tb_read", "mftb r3\nmftbu r4", pre={"cycles": (0x100000005 * 12)}, exp={"r3": 5, "r4": 1})
case("spr/tb_write", "mtspr 284, r3\nmtspr 285, r4\nmftb r5\nmftbu r6", pre={"r3": 100, "r4": 7, "cycles": 12 * 1000 + 2}, exp={"r5": 100, "r6": 7})
case("spr/dec_read", "li r3, 1000\nmtdec r3\nmfdec r4", exp={"r4": 999})
# rfi and interrupts
case("exc/rfi_roundtrip", "mtsrr0 r3\nmtsrr1 r4\nrfi\nli r5, 1\ntarget: li r6, 2",
     pre={"r3": CODE + 0x10, "r4": 0xF000}, exp={"r5": 0, "r6": 2, "msr": 0xF000})
case("exc/rfi_real_encoding", "mtsrr0 r3\nmtsrr1 r4\n.word 0x4C000064\nli r5, 1\ntarget: li r6, 2",
     pre={"r3": CODE + 0x10, "r4": 0xF000}, exp={"r5": 0, "r6": 2, "msr": 0xF000})
case("exc/rfi_clears_low_pc_bits", "mtsrr0 r3\nmtsrr1 r4\nrfi\nnop\nnop", pre={"r3": CODE + 0x13, "r4": 0}, exp={"pc": CODE + 0x10}, stop=CODE + 0x10)
case("exc/external_interrupt", "mtmsr r3\nnop\nnop", pre={"r3": 0x8000 | 0x1000},
     h={0x500: "mfsrr0 r20\nmfsrr1 r21\nb done"}, irqat=(0, 1),
     exp={"r20": CODE + 4, "r21": 0x9000, "msr": 0x1000})
case("exc/external_masked_when_ee_clear", "nop\nnop\nnop", irqat=(0, 1), h={0x500: "li r20, 1\nb done"}, exp={"r20": 0})
case("exc/external_right_after_mtmsr", "mtmsr r3\nli r4, 5\nli r5, 6", pre={"r3": 0x8000 | 0x2000 | 0x1000},
     h={0x500: "mfsrr0 r20\nmfsrr1 r21\nb done"}, irqat=(0, 1),
     exp={"r4": 0, "r5": 0, "r20": CODE + 4, "r21": 0xB000})
case("exc/external_vector_ip", "mtmsr r3", pre={"r3": 0x8000 | MSR_IP}, irqat=(0, 1), stop=0xFFF00500,
     exp={"pc": 0xFFF00500, "msr": MSR_IP, "spr26": CODE + 4})
case("exc/rfi_then_irq", "mtsrr0 r3\nmtsrr1 r4\nrfi\nli r6, 1\nnop", pre={"r3": CODE + 0x10, "r4": 0x8000},
     h={0x500: "mfsrr0 r20\nb done"}, irqat=(0, 1), exp={"r6": 0, "r20": CODE + 0x10})

# the stop sequence for run-to-limit cases: translation off, then a write to the halt register
STOP = "li r0, 0\nmtmsr r0\nlis r9, 0x0C00\nori r9, r9, 0xFF00\nstw r0, 0(r9)\n"
case("exc/dec_exception", "li r3, 10\nmtdec r3\nli r4, 0\nori r4, r4, 0x8000\nmtmsr r4\nlp: b lp",
     h={0x900: "mfsrr0 r20\nmfsrr1 r21\nli r22, 1\n" + STOP}, runc=3000,
     exp={"r22": 1, "r20": CODE + 0x14, "r21": 0x8000})
case("exc/dec_masked_without_ee", "li r3, 10\nmtdec r3\nlp: b lp",
     h={0x900: "li r22, 1\n" + STOP}, runc=600, exp={"r22": 0, "cycles": 600})
case("exc/dec_fires_once", "li r3, 10\nmtdec r3\nli r4, 0\nori r4, r4, 0x8000\nmtmsr r4\nlp: b lp",
     h={0x900: "addi r22, r22, 1\nmtsrr0 r5\nli r6, 0x8000\nmtsrr1 r6\nrfi"}, runc=6000,
     pre={"r5": CODE + 0x14}, exp={"r22": 1})
case("run/cycle_limit", "lp: b lp", runc=100, exp={"cycles": 100})
case("run/halt_stops_run", "li r3, 1\n" + STOP + "li r3, 2", runc=100000, exp={"r3": 1})
case("run/stop_write_from_loop", "lp: addi r3, r3, 1\ncmpwi r3, 100\nbne lp\n" + STOP, runc=100000, exp={"r3": 100})

# ── floating point ───────────────────────────────────────────────────────────────────
from fractions import Fraction

QNAN = 0x7FF8000000000000
FX, FEX, VX, OX, UX, ZX, XX = 0x80000000, 0x40000000, 0x20000000, 0x10000000, 0x08000000, 0x04000000, 0x02000000
VXSNAN, VXISI, VXIDI, VXZDZ, VXIMZ, VXVC, VXSQRT, VXCVI = 0x01000000, 0x00800000, 0x00400000, 0x00200000, 0x00100000, 0x00080000, 0x200, 0x100
P_NORM, N_NORM, P_ZERO, N_ZERO, P_INF, N_INF, NAN_C = 0x4000, 0x8000, 0x2000, 0x12000, 0x5000, 0x9000, 0x11000


for nm, ins, fa, fb, r, fs in [
        ("fadd", "fadd f3, f1, f2", D(1.5), D(2.25), D(3.75), P_NORM),
        ("fsub", "fsub f3, f1, f2", D(1.5), D(2.25), D(-0.75), N_NORM),
        ("fsub_zero", "fsub f3, f1, f1", D(1.5), D(0), D(0), P_ZERO),
        ("fmul", "fmul f3, f1, f2", D(1.5), D(-4.0), D(-6.0), N_NORM),
        ("fdiv", "fdiv f3, f1, f2", D(9.0), D(4.0), D(2.25), P_NORM),
        ("fdiv_by_zero", "fdiv f3, f1, f2", D(1.0), D(0.0), D(math.inf), FX | ZX | P_INF),
        ("fdiv_neg_by_zero", "fdiv f3, f1, f2", D(-1.0), D(0.0), D(-math.inf), FX | ZX | N_INF),
        ("fdiv_zero_zero", "fdiv f3, f1, f2", D(0.0), D(0.0), QNAN, FX | VX | VXZDZ | NAN_C),
        ("fdiv_inf_inf", "fdiv f3, f1, f2", D(math.inf), D(math.inf), QNAN, FX | VX | VXIDI | NAN_C),
        ("fadd_inf_ninf", "fadd f3, f1, f2", D(math.inf), D(-math.inf), QNAN, FX | VX | VXISI | NAN_C),
        ("fmul_zero_inf", "fmul f3, f1, f2", D(0.0), D(math.inf), QNAN, FX | VX | VXIMZ | NAN_C),
        ("fadd_snan", "fadd f3, f1, f2", 0x7FF0000000000001, D(1.0), 0x7FF8000000000001, FX | VX | VXSNAN | NAN_C),
        ("fadd_qnan_prop", "fadd f3, f1, f2", D(1.0), 0x7FF8000000000005, 0x7FF8000000000005, NAN_C),
        ("fadd_qnan_first", "fadd f3, f1, f2", 0x7FF8000000000007, 0x7FF8000000000005, 0x7FF8000000000007, NAN_C),
        ("fadd_inexact", "fadd f3, f1, f2", D(1.0), D(2.0 ** -60), D(1.0), FX | XX | P_NORM),
        ("fmul_overflow", "fmul f3, f1, f2", D(1e300), D(1e300), D(math.inf), FX | OX | XX | P_INF),
        ("fmul_underflow_zero", "fmul f3, f1, f2", D(1e-300), D(1e-300), D(0.0), FX | UX | XX | P_ZERO),
        ("fadd_denorm_result", "fadd f3, f1, f2", D(2.0 ** -1022), D(-2.0 ** -1023), D(2.0 ** -1023), 0x14000),
        ("fadd_negzero", "fadd f3, f1, f2", D(-0.0), D(-0.0), D(-0.0), N_ZERO),
        ("fadd_poszero_cancel", "fadd f3, f1, f2", D(1.0), D(-1.0), D(0.0), P_ZERO),
        ("fsqrt", "fsqrt f3, f2", 0, D(9.0), D(3.0), P_NORM),
        ("fsqrt_neg", "fsqrt f3, f2", 0, D(-1.0), QNAN, FX | VX | VXSQRT | NAN_C),
        ("fsqrt_negzero", "fsqrt f3, f2", 0, D(-0.0), D(-0.0), N_ZERO),
        ("fadds_rounds", "fadds f3, f1, f2", D(1.0), D(2.0 ** -30), D(1.0), FX | XX | P_NORM),
        ("fsubs", "fsubs f3, f1, f2", D(1.0), D(0.25), D(0.75), P_NORM),
        ("fmuls_rounds", "fmuls f3, f1, f2", F(1.0000001), F(1.0000001), F(1.0000001 * 1.0000001), None),
        ("fdivs", "fdivs f3, f1, f2", D(1.0), D(4.0), D(0.25), P_NORM),
        ("fdivs_overflow", "fdivs f3, f1, f2", D(1e30), D(1e-30), D(math.inf), None),
        ("fsqrts", "fsqrts f3, f2", 0, D(2.25), D(1.5), P_NORM)]:
    pre = {"f1": fa, "f2": fb}
    exp = {"f3": r}
    if fs is not None:
        exp["fpscr"] = fs
    case("fp/" + nm, ins, pre=pre, exp=exp, fp=True)

# fused multiply-add family
for nm, ins, r in [("fmadd", "fmadd", 10.0), ("fmsub", "fmsub", 2.0), ("fnmadd", "fnmadd", -10.0), ("fnmsub", "fnmsub", -2.0)]:
    case("fp/" + nm, "%s f5, f1, f2, f3" % ins, pre={"f1": D(2.0), "f2": D(3.0), "f3": D(4.0)}, exp={"f5": D(r)}, fp=True)
    case("fp/%ss" % nm, "%ss f5, f1, f2, f3" % ins, pre={"f1": D(2.0), "f2": D(3.0), "f3": D(4.0)}, exp={"f5": D(r)}, fp=True)
a = 1 + 2.0 ** -27
exact = Fraction(a) * Fraction(a) - 1
case("fp/fmadd_is_fused", "fmadd f5, f1, f1, f3", pre={"f1": D(a), "f3": D(-1.0)}, exp={"f5": D(float(exact))}, fp=True)
case("fp/fmadd_is_fused_value", "fmadd f5, f1, f1, f3", pre={"f1": D(a), "f3": D(-1.0)}, exp={"f5": D(2.0 ** -26 + 2.0 ** -54)}, fp=True)
case("fp/fnmadd_nan_sign", "fnmadd f5, f1, f2, f3", pre={"f1": D(1.0), "f2": D(1.0), "f3": 0x7FF8000000000009}, exp={"f5": 0x7FF8000000000009}, fp=True)
case("fp/fmadd_invalid", "fmadd f5, f1, f2, f3", pre={"f1": D(0.0), "f2": D(math.inf), "f3": D(1.0)}, exp={"f5": QNAN, "fpscr": FX | VX | VXIMZ | NAN_C}, fp=True)
case("fp/fmadd_isi", "fmadd f5, f1, f2, f3", pre={"f1": D(1.0), "f2": D(math.inf), "f3": D(-math.inf)}, exp={"f5": QNAN, "fpscr": FX | VX | VXISI | NAN_C}, fp=True)
case("fp/fmul_c_operand_order", "fmul f5, f1, f2", pre={"f1": D(7.0), "f2": D(6.0)}, exp={"f5": D(42.0)}, fp=True)

# moves and sign ops
case("fp/fmr_fneg_fabs_fnabs", "fmr f3, f1\nfneg f4, f1\nfabs f5, f2\nfnabs f6, f1",
     pre={"f1": D(1.5), "f2": D(-2.5)}, exp={"f3": D(1.5), "f4": D(-1.5), "f5": D(2.5), "f6": D(-1.5)}, fp=True)
case("fp/fneg_nan_keeps_payload", "fneg f3, f1", pre={"f1": 0x7FF0000000000001}, exp={"f3": 0xFFF0000000000001, "fpscr": 0}, fp=True)
case("fp/fsel", "fsel f5, f1, f2, f3\nfsel f6, f4, f2, f3\nfsel f7, f8, f2, f3\nfsel f9, f10, f2, f3",
     pre={"f1": D(0.0), "f2": D(10.0), "f3": D(20.0), "f4": D(-0.0), "f8": D(-1.0), "f10": QNAN},
     exp={"f5": D(10.0), "f6": D(10.0), "f7": D(20.0), "f9": D(20.0)}, fp=True)
case("fp/frsp", "frsp f3, f1", pre={"f1": D(1.1)}, exp={"f3": F(1.1), "fpscr": FX | XX | P_NORM}, fp=True)
case("fp/frsp_exact", "frsp f3, f1", pre={"f1": D(0.5)}, exp={"f3": D(0.5), "fpscr": P_NORM}, fp=True)
case("fp/frsp_overflow", "frsp f3, f1", pre={"f1": D(1e300)}, exp={"f3": D(math.inf)}, fp=True)
case("fp/frsp_denormal", "frsp f3, f1", pre={"f1": D(2.0 ** -140)}, exp={"f3": D(2.0 ** -140)}, fp=True)
case("fp/frsp_tiny_to_zero", "frsp f3, f1", pre={"f1": D(2.0 ** -200)}, exp={"f3": D(0.0)}, fp=True)
case("fp/frsp_nan", "frsp f3, f1", pre={"f1": 0x7FF8000020000000}, exp={"f3": 0x7FF8000020000000}, fp=True)

# conversions to integer, stored with stfiwx
for nm, rm, v, op, r in [("rn_2.5", 0, 2.5, "fctiw", 2), ("rn_3.5", 0, 3.5, "fctiw", 4), ("rn_neg2.5", 0, -2.5, "fctiw", 0xFFFFFFFE),
                         ("rz_2.9", 1, 2.9, "fctiw", 2), ("up_2.1", 2, 2.1, "fctiw", 3), ("down_2.9", 3, 2.9, "fctiw", 2),
                         ("down_neg2.1", 3, -2.1, "fctiw", 0xFFFFFFFD), ("z_neg2.9", 0, -2.9, "fctiwz", 0xFFFFFFFE),
                         ("z_2.9_ignores_rn", 2, 2.9, "fctiwz", 2), ("big", 0, 1e10, "fctiwz", 0x7FFFFFFF),
                         ("neg_big", 0, -1e10, "fctiwz", 0x80000000), ("inf", 0, math.inf, "fctiw", 0x7FFFFFFF),
                         ("max", 0, 2147483647.0, "fctiwz", 0x7FFFFFFF), ("min", 0, -2147483648.0, "fctiwz", 0x80000000),
                         ("nan", 0, float("nan"), "fctiw", 0x80000000)]:
    case("fp/" + op + "/" + nm, "%s f3, f1\nstfiwx f3, 0, r4" % op, pre={"f1": D(v) if v == v else QNAN, "r4": D0, "fpscr": rm},
         exp={"m32:2000": r}, fp=True)
case("fp/fctiw_inexact_flag", "fctiwz f3, f1", pre={"f1": D(2.5)}, exp={"fpscr": FX | XX}, fp=True)

# rounding modes on arithmetic
for nm, rm, a, b, r in [("up", 2, 1.0, 2.0 ** -60, 1 + 2.0 ** -52), ("zero", 1, 1.0, 2.0 ** -60, 1.0), ("down", 3, 1.0, 2.0 ** -60, 1.0),
                        ("near", 0, 1.0, 2.0 ** -60, 1.0), ("down_neg", 3, -1.0, -(2.0 ** -60), -(1 + 2.0 ** -52)),
                        ("up_neg", 2, -1.0, -(2.0 ** -60), -1.0), ("zero_neg", 1, -1.0, -(2.0 ** -60), -1.0)]:
    case("fp/round_" + nm, "fadd f3, f1, f2", pre={"f1": D(a), "f2": D(b), "fpscr": rm}, exp={"f3": D(r)}, fp=True)
case("fp/round_mul_down", "fmul f3, f1, f2", pre={"f1": D(1 + 2.0 ** -52), "f2": D(1 + 2.0 ** -52), "fpscr": 3},
     exp={"f3": D(1 + 2.0 ** -51)}, fp=True)
case("fp/round_mul_up", "fmul f3, f1, f2", pre={"f1": D(1 + 2.0 ** -52), "f2": D(1 + 2.0 ** -52), "fpscr": 2},
     exp={"f3": D(1 + 2.0 ** -51 + 2.0 ** -52)}, fp=True)
case("fp/round_single_up", "fadds f3, f1, f2", pre={"f1": D(1.0), "f2": D(2.0 ** -40), "fpscr": 2}, exp={"f3": F(1 + 2.0 ** -23)}, fp=True)
case("fp/round_overflow_to_max_when_zero", "fmul f3, f1, f2", pre={"f1": D(1e300), "f2": D(1e300), "fpscr": 1},
     exp={"f3": D(1.7976931348623157e308)}, fp=True)

# compares
for nm, op, a, b, crf, fs in [("lt", "fcmpu", 1.0, 2.0, 8, 0x8000), ("gt", "fcmpu", 2.0, 1.0, 4, 0x4000), ("eq", "fcmpu", 2.0, 2.0, 2, 0x2000),
                              ("eq_zeros", "fcmpu", 0.0, -0.0, 2, 0x2000), ("un", "fcmpu", float("nan"), 1.0, 1, 0x1000),
                              ("o_lt", "fcmpo", 1.0, 2.0, 8, 0x8000)]:
    va = QNAN if a != a else D(a)
    case("fp/" + nm, "%s cr1, f1, f2" % op, pre={"f1": va, "f2": D(b)}, exp={"cr": crf << 24, "fpscr": fs}, fp=True)
case("fp/fcmpu_snan", "fcmpu cr1, f1, f2", pre={"f1": 0x7FF0000000000001, "f2": D(1.0)}, exp={"cr": 1 << 24, "fpscr": FX | VX | VXSNAN | 0x1000}, fp=True)
case("fp/fcmpo_qnan", "fcmpo cr1, f1, f2", pre={"f1": QNAN, "f2": D(1.0)}, exp={"cr": 1 << 24, "fpscr": FX | VX | VXVC | 0x1000}, fp=True)
case("fp/fcmpo_snan", "fcmpo cr1, f1, f2", pre={"f1": 0x7FF0000000000001, "f2": D(1.0)}, exp={"cr": 1 << 24, "fpscr": FX | VX | VXSNAN | VXVC | 0x1000}, fp=True)
case("fp/fcmpu_cr0_default", "fcmpu cr0, f1, f2", pre={"f1": D(2.0), "f2": D(1.0)}, exp={"cr": 4 << 28}, fp=True)
case("fp/fcmpu_keeps_C", "fcmpu cr0, f1, f2", pre={"f1": D(2.0), "f2": D(1.0), "fpscr": 0x10000}, exp={"fpscr": 0x4000}, fp=True)

# FPSCR access, Rc
case("fp/mffs", "mffs f3\nstfiwx f3, 0, r4", pre={"fpscr": 0x00004003, "r4": D0}, exp={"m32:2000": 0x4003}, fp=True)
case("fp/mtfsf_all", "mtfsf 0xFF, f1", pre={"f1": 0x0000000000000003}, exp={"fpscr": 3}, fp=True)
case("fp/mtfsf_mask", "mtfsf 0x01, f1", pre={"f1": 0x00000000FFFFFFFF, "fpscr": 0}, exp={"fpscr": 0xF & 0xF}, fp=True)
case("fp/mtfsfi", "mtfsfi 7, 2", exp={"fpscr": 2}, fp=True)
case("fp/mtfsb1_sets_fx", "mtfsb1 3", exp={"fpscr": FX | OX}, fp=True)
case("fp/mtfsb0", "mtfsb1 3\nmtfsb0 3", exp={"fpscr": FX}, fp=True)
case("fp/mtfsb1_rn", "mtfsb1 31\nmtfsb1 30\nmtfsb0 31", exp={"fpscr": 2}, fp=True)
case("fp/mcrfs", "mcrfs 0, 0", pre={"fpscr": FX | OX}, exp={"cr": 0x90000000, "fpscr": 0}, fp=True)
case("fp/fdiv_dot_cr1_fx", "fdiv. f3, f1, f2", pre={"f1": D(1.0), "f2": D(0.0)}, exp={"cr": (FX >> 4) | ((VX | 0) >> 4) * 0}, fp=True)
case("fp/fadd_dot_cr1_clear", "fadd. f3, f1, f2", pre={"f1": D(1.0), "f2": D(2.0), "cr": 0x0F000000}, exp={"cr": 0}, fp=True)
case("fp/fmr_dot", "fmr. f3, f1", pre={"f1": D(1.0), "cr": 0x0F000000}, exp={"cr": 0}, fp=True)
case("fp/mffs_dot_cr1", "mffs. f3", pre={"fpscr": OX | FX}, exp={"cr": 0x09000000}, fp=True)
case("fp/fres_zero", "fres f3, f2", pre={"f2": D(0.0)}, exp={"f3": D(math.inf), "fpscr": FX | ZX | P_INF}, fp=True)
case("fp/fres_inf", "fres f3, f2", pre={"f2": D(math.inf)}, exp={"f3": D(0.0)}, fp=True)
case("fp/frsqrte_zero", "frsqrte f3, f2", pre={"f2": D(0.0)}, exp={"f3": D(math.inf), "fpscr": FX | ZX | P_INF}, fp=True)
case("fp/frsqrte_neg", "frsqrte f3, f2", pre={"f2": D(-4.0)}, exp={"f3": QNAN, "fpscr": FX | VX | VXSQRT | NAN_C}, fp=True)
case("fp/frsqrte_inf", "frsqrte f3, f2", pre={"f2": D(math.inf)}, exp={"f3": D(0.0)}, fp=True)

# single-precision results and PSE
case("fp/single_op_no_pse_keeps_ps1", "fadds f3, f1, f2", pre={"f1": D(1.0), "f2": D(2.0), "p3": D(99.0)}, exp={"f3": D(3.0), "p3": D(99.0)}, fp=True)
case("fp/single_op_pse_writes_ps1", "fadds f3, f1, f2", pre={"f1": D(1.0), "f2": D(2.0), "p3": D(99.0)}, exp={"f3": D(3.0), "p3": D(3.0)}, ps=True)
case("fp/double_op_pse_keeps_ps1", "fadd f3, f1, f2", pre={"f1": D(1.0), "f2": D(2.0), "p3": D(99.0)}, exp={"f3": D(3.0), "p3": D(99.0)}, ps=True)
case("fp/fmadds_pse", "fmadds f3, f1, f2, f4", pre={"f1": D(2.0), "f2": D(3.0), "f4": D(1.0), "p3": 5}, exp={"f3": D(7.0), "p3": D(7.0)}, ps=True)
case("fp/frsp_pse", "frsp f3, f1", pre={"f1": D(1.1), "p3": 5}, exp={"f3": F(1.1), "p3": F(1.1)}, ps=True)

# loads and stores
FM = {D0: [S(1.5), S(-2.5), 0x00000001, 0x7FC00001, 0x7F800001, 0x7F800000, 0, 0],
      D0 + 0x20: [(D(3.25) >> 32), D(3.25) & M, (D(-1.0e10) >> 32), D(-1.0e10) & M]}
case("fpm/lfs", "lfs f1, 0(r4)\nlfs f2, 4(r4)", pre={"r4": D0, "p1": 7}, mem=FM, exp={"f1": D(1.5), "f2": D(-2.5), "p1": 7}, fp=True)
case("fpm/lfs_pse_fills_ps1", "lfs f1, 0(r4)", pre={"r4": D0, "p1": 7}, mem=FM, exp={"f1": D(1.5), "p1": D(1.5)}, ps=True)
case("fpm/lfs_denormal", "lfs f1, 8(r4)", pre={"r4": D0}, mem=FM, exp={"f1": D(2.0 ** -149)}, fp=True)
case("fpm/lfs_qnan", "lfs f1, 12(r4)", pre={"r4": D0}, mem=FM, exp={"f1": 0x7FF8000020000000}, fp=True)
case("fpm/lfs_snan_not_quieted", "lfs f1, 16(r4)", pre={"r4": D0}, mem=FM, exp={"f1": 0x7FF0000020000000}, fp=True)
case("fpm/lfs_inf", "lfs f1, 20(r4)", pre={"r4": D0}, mem=FM, exp={"f1": D(math.inf)}, fp=True)
case("fpm/lfd", "lfd f1, 0(r4)\nlfd f2, 8(r4)", pre={"r4": D0 + 0x20, "p1": 7}, mem=FM, exp={"f1": D(3.25), "f2": D(-1.0e10), "p1": 7}, ps=True)
case("fpm/lfd_ra0", "lfd f1, 0x2020(0)", mem=FM, exp={"f1": D(3.25)}, fp=True)
case("fpm/lfsx_lfdx", "lfsx f1, r4, r5\nlfdx f2, r4, r6", pre={"r4": D0, "r5": 4, "r6": 0x20}, mem=FM, exp={"f1": D(-2.5), "f2": D(3.25)}, fp=True)
case("fpm/lfsu_lfdu", "lfsu f1, 4(r4)\nlfdu f2, 0x1C(r4)", pre={"r4": D0}, mem=FM, exp={"f1": D(-2.5), "f2": D(3.25), "r4": D0 + 0x20}, fp=True)
case("fpm/lfsux_lfdux", "lfsux f1, r4, r5\nlfdux f2, r4, r6", pre={"r4": D0, "r5": 4, "r6": 0x1C}, mem=FM, exp={"f1": D(-2.5), "f2": D(3.25), "r4": D0 + 0x20}, fp=True)
case("fpm/stfs", "stfs f1, 0(r4)\nstfs f2, 4(r4)\nstfs f3, 8(r4)\nstfs f5, 12(r4)",
     pre={"r4": D0, "f1": D(1.5), "f2": D(1e40), "f3": D(2.0 ** -140), "f5": 0x7FF8000020000000},
     exp={"m32:2000": S(1.5), "m32:2004": 0x7F800000, "m32:2008": 0x200, "m32:200c": 0x7FC00001}, fp=True)
case("fpm/stfs_rounds", "stfs f1, 0(r4)", pre={"r4": D0, "f1": D(1.1)}, exp={"m32:2000": S(1.1)}, fp=True)
case("fpm/stfd", "stfd f1, 0(r4)", pre={"r4": D0, "f1": D(-1.0e10)}, exp={"m32:2000": D(-1.0e10) >> 32, "m32:2004": D(-1.0e10) & M}, fp=True)
case("fpm/stfdx_stfsx", "stfdx f1, r4, r5\nstfsx f1, r4, r6", pre={"r4": D0, "r5": 0, "r6": 8, "f1": D(1.5)},
     exp={"m32:2000": D(1.5) >> 32, "m32:2004": 0, "m32:2008": S(1.5)}, fp=True)
case("fpm/stfsu_stfdu_stfsux_stfdux", "stfsu f1, 4(r4)\nstfdu f1, 8(r4)\nstfsux f1, r4, r5\nstfdux f1, r4, r5",
     pre={"r4": D0, "r5": 16, "f1": D(1.5)}, exp={"m32:2004": S(1.5), "r4": D0 + 4 + 8 + 16 + 16, "m32:200c": D(1.5) >> 32}, fp=True)
case("fpm/stfiwx", "stfiwx f1, 0, r4", pre={"r4": D0, "f1": 0x1122334455667788}, exp={"m32:2000": 0x55667788}, fp=True)
case("fpm/lfd_bus_order", "lfd f1, 0(r4)\nstfd f1, 8(r4)", pre={"r4": 0x08000200, "bus32:8000200": 0x11223344, "bus32:8000204": 0x55667788},
     exp={"f1": 0x1122334455667788, "bus32:8000208": 0x11223344, "bus32:800020c": 0x55667788}, fp=True)
case("fpm/lfd_lcache", "lfd f1, 8(r4)", pre={"r4": 0xE0000000, "spr920": 0x10000000, "lc32:8": 0x3FF00000, "lc32:c": 0}, exp={"f1": D(1.0)}, fp=True)
UNAV = ["fadd f1, f2, f3", "lfs f1, 0(r4)", "lfd f1, 0(r4)", "stfd f1, 0(r4)", "stfs f1, 0(r4)", "mffs f1", "fmr f1, f2",
        "fcmpu cr0, f1, f2", "mtfsb1 3", "mtfsf 0xFF, f1", "fctiw f1, f2", "stfiwx f1, 0, r4", "fsel f1, f2, f3, f4", "mcrfs 0, 0", "mtfsfi 0, 1",
        "lfsx f1, r4, r5", "stfdu f1, 8(r4)", "fmadds f1, f2, f3, f4", "frsp f1, f2", "fabs f1, f2"]
for ins in UNAV:
    case("fpm/unavailable/" + ins.split()[0], ins + "\nli r5, 1", pre={"r4": D0, "msr": 0x1000}, h={0x800: "mfsrr0 r20\nmfsrr1 r21\nb done"},
         exp={"r5": 0, "r20": CODE, "r21": 0x1000, "msr": 0x1000})
case("fpm/unavailable_ip", "fadd f1, f2, f3", pre={"msr": MSR_IP}, stop=0xFFF00800, exp={"pc": 0xFFF00800, "spr26": CODE})
case("fpm/unavailable_after_msr_clear", "mfmsr r3\nrlwinm r3, r3, 0, 19, 17\nmtmsr r3\nfadd f1, f2, f3\nli r5, 1",
     pre={"msr": 0x2000}, h={0x800: "mfsrr0 r20\nb done"}, exp={"r5": 0, "r20": CODE + 0x0C})



# ── paired singles ────────────────────────────────────────────────────────────────────
pa = {"f1": F(1.5), "p1": F(2.5), "f2": F(0.5), "p2": F(0.25), "f4": F(3.0), "p4": F(-1.0)}
for nm, ins, r0, r1 in [
        ("ps_add", "ps_add f3, f1, f2", 2.0, 2.75), ("ps_sub", "ps_sub f3, f1, f2", 1.0, 2.25),
        ("ps_mul", "ps_mul f3, f1, f2", 0.75, 0.625), ("ps_div", "ps_div f3, f1, f2", 3.0, 10.0),
        ("ps_madd", "ps_madd f3, f1, f2, f4", 3.75, -0.375), ("ps_msub", "ps_msub f3, f1, f2, f4", -2.25, 1.625),
        ("ps_nmadd", "ps_nmadd f3, f1, f2, f4", -3.75, 0.375), ("ps_nmsub", "ps_nmsub f3, f1, f2, f4", 2.25, -1.625),
        ("ps_muls0", "ps_muls0 f3, f1, f2", 0.75, 1.25), ("ps_muls1", "ps_muls1 f3, f1, f2", 0.375, 0.625),
        ("ps_madds0", "ps_madds0 f3, f1, f2, f4", 3.75, 0.25), ("ps_madds1", "ps_madds1 f3, f1, f2, f4", 3.375, -0.375),
        ("ps_sum0", "ps_sum0 f3, f1, f2, f4", 0.5, 0.25), ("ps_sum1", "ps_sum1 f3, f1, f2, f4", 0.5, 0.5),
        ("ps_sel", "ps_sel f3, f1, f2, f4", 0.5, 0.25), ("ps_neg", "ps_neg f3, f1", -1.5, -2.5),
        ("ps_abs", "ps_abs f3, f4", 3.0, 1.0), ("ps_nabs", "ps_nabs f3, f1", -1.5, -2.5), ("ps_mr", "ps_mr f3, f1", 1.5, 2.5),
        ("ps_merge00", "ps_merge00 f3, f1, f2", 1.5, 0.5), ("ps_merge01", "ps_merge01 f3, f1, f2", 1.5, 0.25),
        ("ps_merge10", "ps_merge10 f3, f1, f2", 2.5, 0.5), ("ps_merge11", "ps_merge11 f3, f1, f2", 2.5, 0.25)]:
    case("ps/" + nm, ins, pre=dict(pa), exp={"f3": F(r0), "p3": F(r1)}, ps=True)
case("ps/ps_sel_negative", "ps_sel f3, f1, f2, f4", pre={"f1": F(-1.0), "p1": F(-0.0), "f2": F(0.5), "p2": F(0.25), "f4": F(3.0), "p4": F(-1.0)},
     exp={"f3": F(3.0), "p3": F(0.25)}, ps=True)
case("ps/ps_sel_nan_picks_b", "ps_sel f3, f1, f2, f4", pre={"f1": QNAN, "p1": QNAN, "f2": F(0.5), "p2": F(0.25), "f4": F(3.0), "p4": F(-1.0)},
     exp={"f3": F(3.0), "p3": F(-1.0)}, ps=True)
case("ps/ps_add_rounds_single", "ps_add f3, f1, f2", pre={"f1": D(1.0), "p1": D(1.0), "f2": D(2.0 ** -30), "p2": D(2.0 ** -20)},
     exp={"f3": D(1.0), "p3": F(1.0 + 2.0 ** -20)}, ps=True)
case("ps/ps_mul_in_place", "ps_mul f1, f1, f1", pre={"f1": F(3.0), "p1": F(-2.0)}, exp={"f1": F(9.0), "p1": F(4.0)}, ps=True)
case("ps/ps_div_zero_flags", "ps_div f3, f1, f2", pre={"f1": F(1.0), "p1": F(1.0), "f2": F(0.0), "p2": F(2.0)},
     exp={"f3": D(math.inf), "p3": F(0.5), "fpscr": FX | ZX | P_INF}, ps=True)
case("ps/ps_merge_overwrites_ps1_only_via_dest", "ps_merge10 f1, f1, f1", pre={"f1": F(1.0), "p1": F(2.0)}, exp={"f1": F(2.0), "p1": F(1.0)}, ps=True)
for nm, op, a0, a1, b0, b1, c in [("ps_cmpu0_lt", "ps_cmpu0", 1.0, 5.0, 2.0, 0.0, 8), ("ps_cmpu0_gt", "ps_cmpu0", 3.0, 0.0, 2.0, 9.0, 4),
                                  ("ps_cmpu1_eq", "ps_cmpu1", 0.0, 7.0, 9.0, 7.0, 2), ("ps_cmpu1_lt", "ps_cmpu1", 9.0, 1.0, 0.0, 2.0, 8),
                                  ("ps_cmpo0_lt", "ps_cmpo0", 1.0, 0.0, 2.0, 0.0, 8), ("ps_cmpo1_gt", "ps_cmpo1", 0.0, 3.0, 0.0, 2.0, 4)]:
    case("ps/" + nm, "%s cr3, f1, f2" % op, pre={"f1": F(a0), "p1": F(a1), "f2": F(b0), "p2": F(b1)}, exp={"cr": c << 16, "fpscr": c << 12}, ps=True)
case("ps/ps_cmpu0_nan", "ps_cmpu0 cr3, f1, f2", pre={"f1": QNAN, "f2": F(1.0)}, exp={"cr": 1 << 16}, ps=True)
case("ps/ps_res_special", "ps_res f3, f2", pre={"f2": F(0.0), "p2": F(math.inf)}, exp={"f3": D(math.inf), "p3": F(0.0)}, ps=True)
case("ps/ps_rsqrte_special", "ps_rsqrte f3, f2", pre={"f2": F(0.0), "p2": F(math.inf)}, exp={"f3": D(math.inf), "p3": F(0.0)}, ps=True)
case("ps/dot_form_cr1", "ps_add. f3, f1, f2", pre={"f1": F(1.0), "f2": F(1.0), "cr": 0x0F000000}, exp={"cr": 0}, ps=True)
case("ps/no_pse_program_exception", "ps_add f3, f1, f2\nli r5, 1", pre={"msr": MSR_FP}, h={0x700: "mfsrr0 r20\nmfsrr1 r21\nb done"},
     exp={"r5": 0, "r20": CODE, "r21": 0x82000})
case("ps/pse_without_fp_unavailable", "ps_add f3, f1, f2\nli r5, 1", pre={"spr920": PSE}, h={0x800: "mfsrr0 r20\nmfsrr1 r21\nb done"},
     exp={"r5": 0, "r20": CODE, "r21": 0})
case("ps/psq_no_pse_program_exception", "psq_l f1, 0(r4), 0, 0\nli r5, 1", pre={"msr": MSR_FP, "r4": D0}, h={0x700: "mfsrr0 r20\nmfsrr1 r21\nb done"},
     exp={"r5": 0, "r20": CODE, "r21": 0x82000})
case("ps/ps_merge_no_pse_program", "ps_merge00 f3, f1, f2", pre={"msr": MSR_FP}, h={0x700: "mfsrr0 r20\nb done"}, exp={"r20": CODE})

# quantised loads and stores. GQR: ST_TYPE 2:0, ST_SCALE 13:8, LD_TYPE 18:16, LD_SCALE 29:24
def ldq(t, s=0):
    return (t << 16) | ((s & 63) << 24)


def stq(t, s=0):
    return t | ((s & 63) << 8)


PM = {D0: [0x01FF8070, S(1.5) , S(-2.0), 0x8000FFFF, 0x7FFF0001]}
for nm, gqr, w, r0, r1 in [
        ("u8", ldq(4), 0, 1.0, 255.0), ("s8", ldq(6), 0, 1.0, -1.0), ("u16", ldq(5), 0, float(0x01FF), float(0x8070)),
        ("s16", ldq(7), 0, 511.0, -32656.0), ("u8_scale2", ldq(4, 2), 0, 0.25, 63.75), ("u8_scale_neg2", ldq(4, -2), 0, 4.0, 1020.0),
        ("s16_scale5", ldq(7, 5), 0, 511.0 / 32, -32656.0 / 32), ("u8_w1", ldq(4), 1, 1.0, 1.0), ("s16_w1", ldq(7), 1, 511.0, 1.0),
        ("u16_w1", ldq(5), 1, 511.0, 1.0)]:
    case("psq/l/" + nm, "psq_l f1, 0(r4), %d, 0" % w, pre={"r4": D0, "spr912": gqr}, mem=PM, exp={"f1": F(r0), "p1": F(r1)}, ps=True)
case("psq/l/float", "psq_l f1, 4(r4), 0, 0", pre={"r4": D0, "spr912": 0}, mem=PM, exp={"f1": F(1.5), "p1": F(-2.0)}, ps=True)
case("psq/l/float_w1", "psq_l f1, 4(r4), 1, 0", pre={"r4": D0, "spr912": 0}, mem=PM, exp={"f1": F(1.5), "p1": F(1.0)}, ps=True)
case("psq/l/float_ignores_scale", "psq_l f1, 4(r4), 0, 0", pre={"r4": D0, "spr912": ldq(0, 7)}, mem=PM, exp={"f1": F(1.5), "p1": F(-2.0)}, ps=True)
case("psq/l/gqr_select", "psq_l f1, 0(r4), 0, 3", pre={"r4": D0, "spr912": 0, "spr915": ldq(4)}, mem=PM, exp={"f1": F(1.0), "p1": F(255.0)}, ps=True)
case("psq/l/ra0", "psq_l f1, 4(0), 0, 0", pre={"spr912": 0}, mem={4: [S(1.5)]}, exp={"f1": F(1.5)}, ps=True)
case("psq/lu", "psq_lu f1, 4(r4), 0, 0", pre={"r4": D0, "spr912": 0}, mem=PM, exp={"f1": F(1.5), "p1": F(-2.0), "r4": D0 + 4}, ps=True)
case("psq/lx", "psq_lx f1, r4, r5, 0, 0", pre={"r4": D0, "r5": 4, "spr912": 0}, mem=PM, exp={"f1": F(1.5), "p1": F(-2.0)}, ps=True)
case("psq/lux", "psq_lux f1, r4, r5, 1, 0", pre={"r4": D0, "r5": 4, "spr912": 0}, mem=PM, exp={"f1": F(1.5), "p1": F(1.0), "r4": D0 + 4}, ps=True)
case("psq/l/unaligned", "psq_l f1, 1(r4), 0, 0", pre={"r4": D0, "spr912": ldq(4)}, mem=PM, exp={"f1": F(255.0), "p1": F(128.0)}, ps=True)
case("psq/l/denormal_float", "psq_l f1, 0(r4), 0, 0", pre={"r4": D0, "spr912": 0}, mem={D0: [1, 0x7F800000]}, exp={"f1": D(2.0 ** -149), "p1": D(math.inf)}, ps=True)
case("psq/l/lcache", "psq_l f1, 0(r4), 0, 0", pre={"r4": 0xE0000010, "spr920": 0x10000000 | PSE, "spr912": ldq(5), "lc32:10": 0x00030004}, exp={"f1": F(3.0), "p1": F(4.0)}, ps=True)
SQ = {"r4": D0, "f1": F(1.5), "p1": F(-2.0)}
for nm, gqr, w, f0, f1, words in [
        ("float", 0, 0, 1.5, -2.0, {"m32:2000": S(1.5), "m32:2004": S(-2.0)}),
        ("float_w1", 0, 1, 1.5, -2.0, {"m32:2000": S(1.5), "m32:2004": 0}),
        ("u8", stq(4), 0, 3.0, 200.0, {"m8:2000": 3, "m8:2001": 200, "m8:2002": 0}),
        ("u8_clamp", stq(4), 0, 300.0, -5.0, {"m8:2000": 255, "m8:2001": 0}),
        ("s8", stq(6), 0, 100.0, -100.0, {"m8:2000": 100, "m8:2001": 0x9C}),
        ("s8_clamp", stq(6), 0, 200.0, -200.0, {"m8:2000": 127, "m8:2001": 0x80}),
        ("u16", stq(5), 0, 1000.0, 65535.0, {"m16:2000": 1000, "m16:2002": 0xFFFF}),
        ("u16_clamp", stq(5), 0, 70000.0, -1.0, {"m16:2000": 0xFFFF, "m16:2002": 0}),
        ("s16", stq(7), 0, -1.0, 32767.0, {"m16:2000": 0xFFFF, "m16:2002": 0x7FFF}),
        ("s16_clamp", stq(7), 0, 40000.0, -40000.0, {"m16:2000": 0x7FFF, "m16:2002": 0x8000}),
        ("u8_scale2", stq(4, 2), 0, 1.0, 2.0, {"m8:2000": 4, "m8:2001": 8}),
        ("u8_scale_neg1", stq(4, -1), 0, 4.0, 10.0, {"m8:2000": 2, "m8:2001": 5}),
        ("s16_scale3", stq(7, 3), 0, 1.0, -2.0, {"m16:2000": 8, "m16:2002": 0xFFF0}),
        ("u8_w1", stq(4), 1, 7.0, 9.0, {"m8:2000": 7, "m8:2001": 0}),
        ("s16_w1", stq(7), 1, -3.0, 9.0, {"m16:2000": 0xFFFD, "m16:2002": 0})]:
    pre = dict(SQ)
    pre.update({"f1": F(f0), "p1": F(f1), "spr912": gqr})
    case("psq/st/" + nm, "psq_st f1, 0(r4), %d, 0" % w, pre=pre, exp=words, ps=True)
case("psq/st/float_double_to_single", "psq_st f1, 0(r4), 0, 0", pre={"r4": D0, "f1": D(1e40), "p1": D(2.0 ** -140), "spr912": 0},
     exp={"m32:2000": 0x7F800000, "m32:2004": 0x200}, ps=True)
case("psq/stu", "psq_stu f1, 8(r4), 0, 0", pre=dict(SQ, spr912=0), exp={"m32:2008": S(1.5), "r4": D0 + 8}, ps=True)
case("psq/stx", "psq_stx f1, r4, r5, 0, 0", pre=dict(SQ, r5=0x10, spr912=0), exp={"m32:2010": S(1.5), "m32:2014": S(-2.0)}, ps=True)
case("psq/stux", "psq_stux f1, r4, r5, 1, 0", pre=dict(SQ, r5=0x10, spr912=0), exp={"m32:2010": S(1.5), "m32:2014": 0, "r4": D0 + 0x10}, ps=True)
case("psq/st/gqr_select", "psq_st f1, 0(r4), 0, 5", pre=dict(SQ, spr917=stq(4), f1=F(9.0), p1=F(10.0)), exp={"m8:2000": 9, "m8:2001": 10}, ps=True)
case("psq/st/lcache", "psq_st f1, 0(r4), 0, 0", pre={"r4": 0xE0000020, "spr920": 0x10000000 | PSE, "spr912": stq(5), "f1": F(7.0), "p1": F(8.0)},
     exp={"lc32:20": 0x00070008}, ps=True)
case("psq/st/bus", "psq_st f1, 0(r4), 0, 0", pre={"r4": 0x08000300, "spr912": 0, "f1": F(1.5), "p1": F(-2.0)},
     exp={"bus32:8000300": S(1.5), "bus32:8000304": S(-2.0)}, ps=True)
case("psq/st/write_gather", "psq_st f1, 0(r4), 0, 0", pre={"r4": 0x0C008000, "spr912": 0, "f1": F(1.5), "p1": F(-2.0)}, exp={"wgn": 2, "wg": S(-2.0)}, ps=True)

# ── exceptions ───────────────────────────────────────────────────────────────────────
HX = "mfsrr0 r20\nmfsrr1 r21\nmfdsisr r22\nmfdar r23\nb done"
# alignment
case("exc/align_lwarx", "lwarx r3, 0, r4\nli r5, 1", pre={"r4": D0 + 2}, h={0x600: HX}, exp={"r5": 0, "r20": CODE, "r23": D0 + 2})
case("exc/align_stwcx", "stwcx. r3, 0, r4\nli r5, 1", pre={"r4": D0 + 1}, h={0x600: HX}, exp={"r5": 0, "r20": CODE, "r23": D0 + 1})
case("exc/align_lmw", "lmw r28, 0(r4)\nli r5, 1", pre={"r4": D0 + 2}, h={0x600: HX}, exp={"r5": 0, "r20": CODE, "r23": D0 + 2, "r22": 0x1F84 & 0xFFFF})
case("exc/align_stmw", "stmw r28, 0(r4)\nli r5, 1", pre={"r4": D0 + 2}, h={0x600: HX}, exp={"r5": 0, "r20": CODE, "r23": D0 + 2})
case("exc/align_srr1", "lwarx r3, 0, r4", pre={"r4": D0 + 2, "msr": MSR_ME | MSR_FP}, h={0x600: HX}, exp={"r21": 0x3000, "msr": 0x1000})
case("exc/no_align_for_fp_lfd", "lfd f1, 0(r4)\nli r5, 1", pre={"r4": D0 + 4}, exp={"r5": 1}, fp=True)
# DSI / ISI through BATs and the page table
BAT_ID_I = {"spr528": 0x00000002, "spr529": 0x00000002}      # IBAT0: 0x0 - 0x1FFFF, identity, PP=2
SDR = 0x00010000
case("mmu/bat_data_xlate", "lis r4, 0x4000\nlwz r3, 0x10(r4)\nstw r5, 0x14(r4)",
     pre={"msr": MSR_DR, "spr536": 0x40000002, "spr537": 0x00020002, "r5": 0xCAFE0001}, mem={0x20010: [0xDEADBEEF]},
     exp={"r3": 0xDEADBEEF, "m32:20014": 0xCAFE0001})
case("mmu/bat_ir_identity_fetch", "li r3, 5\nli r4, 6", pre={"msr": MSR_IR, "spr528": 0x2, "spr529": 0x2}, exp={"r3": 5, "r4": 6})
case("mmu/bat_size_128k_end", "lis r4, 0x4002\nlwz r3, -4(r4)", pre={"msr": MSR_DR, "spr536": 0x40000002, "spr537": 0x00020002}, mem={0x3FFFC: [0x1234ABCD]}, exp={"r3": 0x1234ABCD})
case("mmu/bat_bl_large", "lis r4, 0x4000\nori r4, r4, 0xFFFC\nlwz r3, 0(r4)", pre={"msr": MSR_DR, "spr536": 0x40000002 | (0x7 << 2), "spr537": 0x00000002},
     mem={0xFFFC: [0x55AA55AA]}, exp={"r3": 0x55AA55AA})
case("mmu/bat_vs_vp", "lis r4, 0x4000\nlwz r3, 0(r4)\nli r6, 1", pre={"msr": MSR_DR | MSR_PR, "spr536": 0x40000002, "spr537": 2, "spr25": SDR},
     h={0x300: HX}, exp={"r6": 0, "r22": 0x40000000, "r23": 0x40000000, "r21": MSR_DR | MSR_PR})
case("mmu/bat_vp_user", "lis r4, 0x4000\nlwz r3, 0x10(r4)", pre={"msr": MSR_DR | MSR_PR, "spr536": 0x40000001, "spr537": 2},
     mem={0x10: [0x77777777]}, exp={"r3": 0x77777777})
case("mmu/bat_vs_supervisor_vp_only_misses", "lis r4, 0x4000\nlwz r3, 0(r4)\nli r6, 1", pre={"msr": MSR_DR, "spr536": 0x40000001, "spr537": 2, "spr25": SDR},
     h={0x300: HX}, exp={"r6": 0, "r22": 0x40000000, "r23": 0x40000000})
case("mmu/bat_pp_readonly_write", "lis r4, 0x4000\nlwz r3, 0(r4)\nstw r3, 0(r4)\nli r6, 1", pre={"msr": MSR_DR, "spr536": 0x40000002, "spr537": 0x00020001},
     h={0x300: HX}, mem={0x20000: [0x11]}, exp={"r3": 0x11, "r6": 0, "r22": 0x0A000000, "r23": 0x40000000, "r20": CODE + 8, "m32:20000": 0x11})
case("mmu/bat_pp_none", "lis r4, 0x4000\nlwz r3, 0(r4)\nli r6, 1", pre={"msr": MSR_DR, "spr536": 0x40000002, "spr537": 0x00020000},
     h={0x300: HX}, exp={"r6": 0, "r22": 0x08000000, "r23": 0x40000000})
case("mmu/dsi_srr1_and_msr", "lis r4, 0x4000\nlwz r3, 0(r4)", pre={"msr": MSR_DR | MSR_ME | MSR_FP, "spr25": SDR}, h={0x300: HX},
     exp={"r21": MSR_DR | MSR_ME | MSR_FP, "msr": MSR_ME, "r20": CODE + 4})
case("mmu/dsi_vector_ip", "lis r4, 0x4000\nlwz r3, 0(r4)", pre={"msr": MSR_DR | MSR_IP, "spr25": SDR}, stop=0xFFF00300, exp={"pc": 0xFFF00300, "msr": MSR_IP})
case("mmu/dsi_store_bit", "lis r4, 0x4000\nstw r3, 0(r4)", pre={"msr": MSR_DR, "spr25": SDR}, h={0x300: HX}, exp={"r22": 0x42000000, "r23": 0x40000000})
case("mmu/dsi_update_form_ra_unchanged", "lis r4, 0x4000\nlwzu r3, 8(r4)", pre={"msr": MSR_DR, "spr25": SDR}, h={0x300: HX}, exp={"r4": 0x40000000, "r23": 0x40000008})
case("mmu/dsi_no_partial_write_lmw", "lis r4, 0x4000\nlmw r30, 0(r4)", pre={"msr": MSR_DR, "spr25": SDR, "r30": 5, "r31": 6}, h={0x300: HX}, exp={"r30": 5, "r31": 6})
case("mmu/isi_unmapped_fetch", "lis r3, 0x40\nmtctr r3\nbctr", pre=dict({"msr": MSR_IR}, **BAT_ID_I, spr25=SDR), h={0x400: HX},
     exp={"r20": 0x400000, "r21": 0x40000000 | MSR_IR, "msr": 0})
case("mmu/isi_vector_ip", "lis r3, 0x40\nmtctr r3\nbctr", pre=dict({"msr": MSR_IR | MSR_IP}, **BAT_ID_I, spr25=SDR), stop=0xFFF00400, exp={"pc": 0xFFF00400, "spr26": 0x400000})
# page table
PTE0 = 0x14880
PT_PRE = {"spr25": SDR, "sr5": 0x00000123, "msr": MSR_DR}
LOAD5 = "lis r4, 0x5000\nori r4, r4, 0x1234\n"
case("mmu/pt_load_sets_R", LOAD5 + "lwz r3, 0(r4)", pre=PT_PRE, mem={PTE0: [0x80009180, 0x00030002], 0x30234: [0x11112222]},
     exp={"r3": 0x11112222, "m32:14884": 0x00030102})
case("mmu/pt_store_sets_RC", LOAD5 + "stw r5, 0(r4)", pre=dict(PT_PRE, r5=0xABCD1234), mem={PTE0: [0x80009180, 0x00030002]},
     exp={"m32:30234": 0xABCD1234, "m32:14884": 0x00030182})
case("mmu/pt_second_load_keeps_C", LOAD5 + "stw r5, 0(r4)\nlwz r3, 0(r4)", pre=dict(PT_PRE, r5=9), mem={PTE0: [0x80009180, 0x00030002]},
     exp={"r3": 9, "m32:14884": 0x00030182})
case("mmu/pt_secondary_hash", LOAD5 + "lwz r3, 0(r4)", pre=PT_PRE, mem={0x1B740: [0x800091C0, 0x00030002], 0x30234: [0x33334444]},
     exp={"r3": 0x33334444, "m32:1b744": 0x00030102})
case("mmu/pt_second_pte_in_group", LOAD5 + "lwz r3, 0(r4)", pre=PT_PRE, mem={PTE0: [0x80001111, 0x00099002, 0x80009180, 0x00030002], 0x30234: [0x55556666]},
     exp={"r3": 0x55556666, "m32:1488c": 0x00030102})
case("mmu/pt_invalid_pte_skipped", LOAD5 + "lwz r3, 0(r4)\nli r6, 1", pre=PT_PRE, mem={PTE0: [0x00009180, 0x00030002]}, h={0x300: HX},
     exp={"r6": 0, "r22": 0x40000000, "r23": 0x50001234})
case("mmu/pt_wrong_vsid_faults", LOAD5 + "lwz r3, 0(r4)\nli r6, 1", pre=PT_PRE, mem={PTE0: [0x80009280, 0x00030002]}, h={0x300: HX}, exp={"r6": 0, "r22": 0x40000000})
case("mmu/pt_wrong_api_faults", LOAD5 + "lwz r3, 0(r4)\nli r6, 1", pre=PT_PRE, mem={PTE0: [0x80009181, 0x00030002]}, h={0x300: HX}, exp={"r6": 0, "r22": 0x40000000})
case("mmu/pt_h_bit_wrong_group_faults", LOAD5 + "lwz r3, 0(r4)\nli r6, 1", pre=PT_PRE, mem={PTE0: [0x800091C0, 0x00030002]}, h={0x300: HX}, exp={"r6": 0, "r22": 0x40000000})
case("mmu/pt_pp3_readonly_store", LOAD5 + "lwz r3, 0(r4)\nstw r5, 0(r4)\nli r6, 1", pre=PT_PRE, mem={PTE0: [0x80009180, 0x00030003], 0x30234: [1]},
     h={0x300: HX}, exp={"r3": 1, "r6": 0, "r22": 0x0A000000, "m32:30234": 1})
case("mmu/pt_ks_pp0_no_access", LOAD5 + "lwz r3, 0(r4)\nli r6, 1", pre=dict(PT_PRE, sr5=0x40000123), mem={PTE0: [0x80009180, 0x00030000]},
     h={0x300: HX}, exp={"r6": 0, "r22": 0x08000000})
case("mmu/pt_kp_user_key", LOAD5 + "lwz r3, 0(r4)\nli r6, 1", pre=dict(PT_PRE, sr5=0x20000123, msr=MSR_DR | MSR_PR), mem={PTE0: [0x80009180, 0x00030000]},
     h={0x300: HX}, exp={"r6": 0, "r22": 0x08000000})
case("mmu/pt_ks_supervisor_pp1_readable", LOAD5 + "lwz r3, 0(r4)", pre=dict(PT_PRE, sr5=0x40000123), mem={PTE0: [0x80009180, 0x00030001], 0x30234: [0x42]}, exp={"r3": 0x42})
case("mmu/pt_user_key_pp2_rw", LOAD5 + "stw r5, 0(r4)", pre=dict(PT_PRE, sr5=0x20000123, msr=MSR_DR | MSR_PR, r5=3), mem={PTE0: [0x80009180, 0x00030002]}, exp={"m32:30234": 3})
case("mmu/sr_selects_segment", "lis r4, 0x5000\nlwz r3, 0(r4)\nlis r4, 0x6000\nlwz r5, 0(r4)",
     pre={"spr25": SDR, "sr5": 0x00000123, "sr6": 0x00000124, "msr": MSR_DR},
     mem={0x148C0: [0x80009180, 0x00030002], 0x14900: [0x80009200, 0x00040002], 0x30000: [0xAAAA], 0x40000: [0xBBBB]},
     exp={"r3": 0xAAAA, "r5": 0xBBBB})
case("mmu/sdr1_htabmask", "lis r4, 0x5000\nlwz r3, 0(r4)", pre={"spr25": 0x00040003, "sr5": 0x00000522, "msr": MSR_DR},
     mem={0x54880: [0x80029100, 0x00030002], 0x30000: [0x9999]}, exp={"r3": 0x9999})
case("mmu/mtsr_changes_translation", "mtsr 5, r6\nlis r4, 0x5000\nori r4, r4, 0x1234\nlwz r3, 0(r4)",
     pre={"spr25": SDR, "r6": 0x00000123, "msr": MSR_DR}, mem={PTE0: [0x80009180, 0x00030002], 0x30234: [0x7]}, exp={"r3": 7})
case("mmu/mtsrin", "mtsrin r6, r7\nlis r4, 0x5000\nori r4, r4, 0x1234\nlwz r3, 0(r4)",
     pre={"spr25": SDR, "r6": 0x00000123, "r7": 0x50000000, "msr": MSR_DR}, mem={PTE0: [0x80009180, 0x00030002], 0x30234: [0x7]}, exp={"r3": 7})

# translation caching: run with a real cycle budget so the translation cache is live
HALT = "li r0, 0\nmtmsr r0\nlis r9, 0x0C00\nori r9, r9, 0xFF00\nstw r0, 0(r9)\n"
case("mmu/cache_flush_on_bat_write", "lis r4, 0x4000\nlwz r3, 0(r4)\nmtspr 537, r8\nlwz r6, 0(r4)\nlwz r7, 0(r4)\n" + HALT.replace("li r0, 0\nmtmsr r0\n", "li r0, 0\nmtmsr r0\n"),
     pre={"msr": MSR_DR, "spr536": 0x40000002, "spr537": 0x00020002, "r8": 0x00040002},
     mem={0x20000: [0x1111], 0x40000: [0x2222]}, runc=100000, exp={"r3": 0x1111, "r6": 0x2222, "r7": 0x2222})
case("mmu/cache_flush_on_sr_write", "lis r4, 0x5000\nlwz r3, 0(r4)\nmtsr 5, r8\nlwz r6, 0(r4)\n" + HALT,
     pre={"msr": MSR_DR, "spr25": SDR, "sr5": 0x123, "r8": 0x124},
     mem={0x148C0: [0x80009180, 0x00030002], 0x14900: [0x80009200, 0x00040002], 0x30000: [0x1111], 0x40000: [0x2222]},
     runc=100000, exp={"r3": 0x1111, "r6": 0x2222})
case("mmu/cache_store_after_load_sets_C", "lis r4, 0x5000\nlwz r3, 0(r4)\nstw r3, 4(r4)\n" + HALT,
     pre={"msr": MSR_DR, "spr25": SDR, "sr5": 0x123}, mem={0x148C0: [0x80009180, 0x00030002], 0x30000: [5]}, runc=100000, exp={"m32:30004": 5, "m32:148c4": 0x00030182})

# ── locked cache ────────────────────────────────────────────────────────────────────
LC = 0x10000000
case("lc/store_load", "stw r3, 0(r4)\nlwz r5, 0(r4)\nstb r6, 0x10(r4)\nlhz r7, 0(r4)", pre={"r4": 0xE0000000, "r3": 0x11223344, "r6": 0x55, "spr920": LC},
     exp={"r5": 0x11223344, "lc32:0": 0x11223344, "lc32:10": 0x55000000, "r7": 0x1122})
case("lc/last_word", "stw r3, 0(r4)\nlwz r5, 0(r4)", pre={"r4": 0xE0003FFC, "r3": 0xA5A5A5A5, "spr920": LC}, exp={"r5": 0xA5A5A5A5, "lc32:3ffc": 0xA5A5A5A5})
case("lc/preloaded_read", "lwz r5, 0x40(r4)", pre={"r4": 0xE0000000, "spr920": LC, "lc32:40": 0xFEEDFACE}, exp={"r5": 0xFEEDFACE})
case("lc/not_mem1", "stw r3, 0(r4)", pre={"r4": 0xE0000000, "r3": 5, "spr920": LC, "m32:0": 0}, exp={"m32:0": 0})
case("lc/dcbz_l", "dcbz_l 0, r4", pre={"r4": 0xE0000040, "spr920": LC, "lc32:3c": M, "lc32:40": M, "lc32:5c": M, "lc32:60": M},
     exp={"lc32:3c": M, "lc32:40": 0, "lc32:5c": 0, "lc32:60": M})
case("lc/dcbz_in_lc", "dcbz 0, r4", pre={"r4": 0xE0000045, "spr920": LC, "lc32:40": M, "lc32:5c": M, "lc32:60": M}, exp={"lc32:40": 0, "lc32:5c": 0, "lc32:60": M})
case("lc/dma_mem_to_lc", "mtspr 922, r3\nmtspr 923, r4", pre={"r3": 0x3000, "r4": 0xE0000000 | 0x10 | 0x8 | 0x2, "spr920": LC},
     mem={0x3000: list(range(1, 17))}, exp={"lc32:0": 1, "lc32:3c": 16, "lc32:40": 0})
case("lc/dma_lc_offset", "mtspr 922, r3\nmtspr 923, r4", pre={"r3": 0x3000, "r4": 0xE0000100 | 0x10 | 0x4 | 0x2, "spr920": LC},
     mem={0x3000: [0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xB0]}, exp={"lc32:100": 0xA1, "lc32:11c": 0xA8, "lc32:120": 0})
case("lc/dma_lc_to_mem", "mtspr 922, r3\nmtspr 923, r4", pre={"r3": 0x4000, "r4": 0xE0000000 | 0x4 | 0x2, "spr920": LC, "lc32:0": 0xDEAD0001, "lc32:1c": 0xDEAD0008, "lc32:20": 0xBAD},
     exp={"m32:4000": 0xDEAD0001, "m32:401c": 0xDEAD0008, "m32:4020": 0})
case("lc/dma_no_trigger_without_T", "mtspr 922, r3\nmtspr 923, r4", pre={"r3": 0x3000, "r4": 0xE0000000 | 0x10 | 0x4, "spr920": LC}, mem={0x3000: [9]}, exp={"lc32:0": 0})
case("lc/dma_clears_T", "mtspr 922, r3\nmtspr 923, r4\nmfspr r5, 923\nrlwinm r5, r5, 0, 30, 31", pre={"r3": 0x3000, "r4": 0xE0000000 | 0x10 | 0x4 | 0x2, "spr920": LC}, mem={0x3000: [9]},
     exp={"r5": 0, "lc32:0": 9})
case("lc/dma_len_zero_is_128_blocks", "mtspr 922, r3\nmtspr 923, r4", pre={"r3": 0x10000, "r4": 0xE0000000 | 0x10 | 0x2, "spr920": LC},
     mem={0x10000: [0x77777777], 0x10000 + 4096 - 4: [0x88888888], 0x10000 + 4096: [0x99999999]}, exp={"lc32:0": 0x77777777, "lc32:ffc": 0x88888888, "lc32:1000": 0})
case("lc/dma_len_upper_bits", "mtspr 922, r3\nmtspr 923, r4", pre={"r3": 0x10000 | 1, "r4": 0xE0000000 | 0x10 | 0x2, "spr920": LC},
     mem={0x10000: [0x77777777], 0x10000 + 4 * 32 - 4: [0x88888888], 0x10000 + 4 * 32: [0x99999999]}, exp={"lc32:0": 0x77777777, "lc32:7c": 0x88888888, "lc32:80": 0})

# ── tight loop benchmark ────────────────────────────────────────────────────────────
case("bench/tight_loop", "li r3, 0\nlis r5, 0x10\nmtctr r5\nlp: addi r3, r3, 1\nadd r7, r3, r6\nxor r8, r7, r3\nstw r8, 0(r9)\nlwz r10, 0(r9)\n"
     "rlwinm r11, r10, 3, 0, 28\nori r12, r11, 5\ncmpw r12, r3\nbdnz lp\n" + HALT,
     pre={"r6": 0x1234, "r9": 0x3000}, runc=40000000, timed=True, exp={"r3": 0x100000, "ctr": 0, "m32:3000": 0x1234})

print("\n".join(out))
