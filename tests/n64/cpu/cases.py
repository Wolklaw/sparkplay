"""Test cases for vr4300.c. Prints the case file harness.c reads. Avoid $at in cases: the epilogue uses it."""
import os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from asm import assemble, reg

M64 = 0xFFFFFFFFFFFFFFFF
def sx(v): return (v | 0xFFFFFFFF00000000) & M64 if v & 0x80000000 else v & 0xFFFFFFFF
def f32(x): return struct.unpack(">I", struct.pack(">f", x))[0]
def f64(x): return struct.unpack(">Q", struct.pack(">d", x))[0]

EPI = "lui $at, 0xBFFF\nsw $zero, 0($at)\nnop\nnop\n"
HANDLER_END = "lui $at, 0xBFFF\nsw $zero, 0($at)\nnop\n"
out = []
USER = ("la $t0, U\nli $t3, 0x1FFFFF\nand $t0,$t0,$t3\nlui $t3, 0x40\naddu $t0,$t0,$t3\nmtc0 $t0, epc\n"
        "li $t1, 0x12\nmtc0 $t1, status\neret\nnop\nU: ")
UTLB = ["tlb 0 400000 0 7 47"]

def w(words): return " ".join("%08x" % x for x in words)

def case(name, code, regs=None, init=(), exp=(), expreg=None, handler=None, extra=(), cycles=None):
    out.append("case " + name)
    out.append("code " + w(assemble(code + "\n" + EPI)))
    if handler: out.append("handler " + w(assemble(handler + "\n" + HANDLER_END, 0x80000180)))
    for k, v in (regs or {}).items(): out.append("reg %d %x" % (reg(k), v & M64))
    out.extend(init)
    if cycles: out.append("cycles %d" % cycles)
    out.extend(extra)
    out.append("run")
    for k, v in (expreg or {}).items():
        if k in ("k0", "k1", "gp") and 0x80000000 <= v < 1 << 32: v = sx(v)
        out.append("xreg %d %x" % (reg(k), v & M64))
    out.extend(exp)
    out.append("endcase")

# --- integer ALU
case("addu_sext", "li $t0, 0x7FFFFFFF\nli $t1, 1\naddu $t2, $t0, $t1", expreg={"t2": 0xFFFFFFFF80000000})
case("add_overflow", "li $t0, 0x7FFFFFFF\nli $t1, 1\nadd $t2, $t0, $t1\nli $t3, 5",
     expreg={"t2": 0, "t3": 0, "k0": 12 << 2, "k1": 0x8000100C})
case("addi_neg", "li $t0, 5\naddi $t1, $t0, -7", expreg={"t1": M64 - 1})
case("shifts", "li $t0, 0x80000001\nsll $t1, $t0, 1\nsrl $t2, $t0, 1\nsra $t3, $t0, 4\n"
     "li $t4, 4\nsllv $t5, $t0, $t4\nsrav $t6, $t0, $t4",
     expreg={"t1": 2, "t2": 0x40000000, "t3": 0xFFFFFFFFF8000000, "t5": 0x10, "t6": 0xFFFFFFFFF8000000})
# SRA and SRAV shift the whole 64-bit register, then sign-extend the low word (Dillon's srav test 0xC9)
case("sra_64bit_source", "dli $t0, 0x7D5E18F85F3534A4\nli $t1, 0xE\nsrav $t2, $t0, $t1\nsra $t3, $t0, 14",
     expreg={"t2": 0x63E17CD4, "t3": 0x63E17CD4})
case("dshifts", "dli $t0, 0x8000000000000001\ndsll $t1, $t0, 1\ndsrl $t2, $t0, 1\ndsra $t3, $t0, 4\n"
     "dsll32 $t4, $t0, 0\ndsrl32 $t5, $t0, 31\ndsra32 $t6, $t0, 0",
     expreg={"t1": 2, "t2": 0x4000000000000000, "t3": 0xF800000000000000, "t4": 0x0000000100000000,
             "t5": 1, "t6": 0xFFFFFFFF80000000})
case("slt", "li $t0, -1\nli $t1, 1\nslt $t2, $t0, $t1\nsltu $t3, $t0, $t1\nslti $t4, $t0, 0\nsltiu $t5, $t1, -1",
     expreg={"t2": 1, "t3": 0, "t4": 1, "t5": 1})
case("logic", "li $t0, 0xF0F0\nli $t1, 0x0FF0\nand $t2,$t0,$t1\nor $t3,$t0,$t1\nxor $t4,$t0,$t1\nnor $t5,$t0,$t1\n"
     "andi $t6,$t0,0xFF\nlui $t7,0x8000",
     expreg={"t2": 0x00F0, "t3": 0xFFF0, "t4": 0xFF00, "t5": M64 ^ 0xFFF0, "t6": 0xF0, "t7": 0xFFFFFFFF80000000})
case("daddu_dadd_ovf", "dli $t0, 0x7FFFFFFFFFFFFFFF\nli $t1, 1\ndaddu $t2,$t0,$t1\ndadd $t3,$t0,$t1",
     expreg={"t2": 0x8000000000000000, "t3": 0, "k0": 12 << 2})
case("mult_div", "li $t0, -3\nli $t1, 7\nmult $t0,$t1\nmflo $t2\nmfhi $t3\nli $t4, 100\nli $t5, 7\n"
     "div $t4,$t5\nmflo $t6\nmfhi $t7\ndivu $t4,$t5\nmflo $s0",
     expreg={"t2": sx((-21) & 0xFFFFFFFF), "t3": M64, "t6": 14, "t7": 2, "s0": 14})
case("multu_dmult", "li $t0, -1\nli $t1, 2\nmultu $t0,$t1\nmflo $t2\nmfhi $t3\n"
     "dli $t4, 0xFFFFFFFFFFFFFFFF\ndmultu $t4,$t4\nmfhi $t5\nmflo $t6\ndmult $t4,$t4\nmfhi $t7\nmflo $s0",
     expreg={"t2": 0xFFFFFFFFFFFFFFFE, "t3": 1, "t5": 0xFFFFFFFFFFFFFFFE, "t6": 1, "t7": 0, "s0": 1})
case("ddiv", "dli $t0, -100\nli $t1, 7\nddiv $t0,$t1\nmflo $t2\nmfhi $t3\nddivu $t1,$t1\nmflo $t4",
     expreg={"t2": (-14) & M64, "t3": (-2) & M64, "t4": 1})
case("div_zero", "li $t0, 5\ndivu $t0,$zero\nmflo $t1\nmfhi $t2", expreg={"t1": M64, "t2": 5})
case("hilo_moves", "li $t0, 77\nmthi $t0\nli $t0, 88\nmtlo $t0\nmfhi $t1\nmflo $t2", expreg={"t1": 77, "t2": 88})
case("r0_stays_zero", "li $t0, 5\naddu $zero, $t0, $t0\nlui $zero, 1\nmove $t1, $zero", expreg={"t1": 0})

# --- branches
case("beq_delay_slot", "li $t0, 1\nbeq $zero,$zero,L\nli $t0, 2\nli $t0, 3\nL: li $t1, 9", expreg={"t0": 2, "t1": 9})
case("bne_not_taken", "li $t0, 1\nbne $zero,$zero,L\nli $t0, 2\nli $t0, 3\nL: li $t1, 9", expreg={"t0": 3, "t1": 9})
case("beql_taken_runs_slot", "li $t0, 1\nbeql $zero,$zero,L\nli $t0, 2\nli $t0, 3\nL: li $t1, 9", expreg={"t0": 2, "t1": 9})
case("beql_skips_slot", "li $t0, 1\nbnel $zero,$zero,L\nli $t0, 2\nli $t0, 3\nL: li $t1, 9", expreg={"t0": 3, "t1": 9})
case("bltzal_link", "li $t0, -1\nbltzal $t0, L\nnop\nli $t3, 1\nL: move $t1, $ra",
     expreg={"t1": 0xFFFFFFFF8000100C})
case("bgezal_not_taken_links", "li $t0, -1\nbgezal $t0, L\nnop\nL: move $t1, $ra", expreg={"t1": 0xFFFFFFFF8000100C})
case("bgezall_not_taken_skips", "li $t0, -1\nli $t5, 0\nbgezall $t0, L\nli $t5, 7\nL: nop", expreg={"t5": 0})
case("jal_jr", "jal F\nnop\nli $t1, 5\nj END\nnop\nF: li $t0, 3\njr $ra\nnop\nEND: nop",
     expreg={"t0": 3, "t1": 5, "ra": 0xFFFFFFFF80001008})
case("jalr", "la $t0, F\njalr $t1, $t0\nnop\nli $t2, 4\nj END\nnop\nF: li $t3, 8\njr $t1\nnop\nEND: nop",
     expreg={"t3": 8, "t2": 4})
case("branch_in_delay_slot_loop", "li $t0, 0\nli $t1, 3\nL: addiu $t0,$t0,1\nbne $t0,$t1,L\nnop", expreg={"t0": 3})
case("blez_bgtz", "li $t0, 0\nli $t1, 0\nblez $t0, A\nnop\nli $t1, 99\nA: bgtz $t0, B\nnop\nli $t1, 5\nB: nop", expreg={"t1": 5})

# --- memory
case("lw_sw_be", "li $t0, 0x80002000\nli $t1, 0x11223344\nsw $t1, 0($t0)\nlbu $t2, 0($t0)\nlbu $t3, 3($t0)\n"
     "lhu $t4, 2($t0)\nlb $t5, 0($t0)\nlw $t6, 0($t0)",
     expreg={"t2": 0x11, "t3": 0x44, "t4": 0x3344, "t5": 0x11, "t6": 0x11223344},
     exp=["xmem 2000 4 11223344"])
case("lw_sign", "li $t0, 0x80002000\nli $t1, 0x80000000\nsw $t1, 0($t0)\nlw $t2, 0($t0)\nlwu $t3, 0($t0)\nlh $t4, 0($t0)",
     expreg={"t2": 0xFFFFFFFF80000000, "t3": 0x80000000, "t4": 0xFFFFFFFFFFFF8000})
case("ld_sd", "li $t0, 0x80002000\ndli $t1, 0x0102030405060708\nsd $t1, 0($t0)\nld $t2, 0($t0)\nlw $t3, 4($t0)",
     expreg={"t2": 0x0102030405060708, "t3": 0x05060708}, exp=["xmem 2000 8 0102030405060708"])
case("lwl_lwr", "li $t0, 0x80002000\nli $t1, 0xAABBCCDD\nli $t2, 0xAABBCCDD\nlwl $t1, 1($t0)\nlwr $t2, 2($t0)",
     init=["at 2000 01020304 05060708"], expreg={"t1": 0x020304DD & M64, "t2": 0xFFFFFFFFAA010203})
case("lwl_lwr_pair", "li $t0, 0x80002000\nli $t1, 0\nlwl $t1, 1($t0)\nlwr $t1, 4($t0)",
     init=["at 2000 01020304 05060708"], expreg={"t1": 0x02030405})
case("swl_swr", "li $t0, 0x80002000\nli $t1, 0xA1B2C3D4\nswl $t1, 1($t0)\nswr $t1, 6($t0)",
     init=["at 2000 01020304 05060708"], exp=["xmem 2000 8 01A1B2C3 D4A1B2C3".replace(" ", "")])
case("ldl_ldr", "li $t0, 0x80002000\nli $t1, 0\nldl $t1, 1($t0)\nldr $t1, 8($t0)",
     init=["at 2000 01020304 05060708 090A0B0C"], expreg={"t1": 0x0203040506070809})
case("sdl_sdr", "li $t0, 0x80002000\ndli $t1, 0x1122334455667788\nsdl $t1, 1($t0)\nsdr $t1, 10($t0)",
     init=["at 2000 00000000 00000000 00000000 00000000"],
     exp=["xmem 2000 8 0011223344556677", "xmem 2008 8 6677880000000000"])
case("unaligned_lw_trap", "li $t0, 0x80002001\nlw $t1, 0($t0)\nli $t2, 1",
     expreg={"t1": 0, "t2": 0, "k0": 4 << 2, "gp": 0xFFFFFFFF80002001, "k1": 0x80001008})
case("unaligned_sw_trap", "li $t0, 0x80002002\nsw $t1, 0($t0)", expreg={"k0": 5 << 2})
case("user_kseg_trap", USER + "li $t0, 0x80002000\nlw $t1, 0($t0)", init=UTLB, expreg={"k0": 4 << 2, "gp": 0x80002000})
case("kseg1_alias", "li $t0, 0xA0002000\nli $t1, 77\nsw $t1, 0($t0)\nli $t0, 0x80002000\nlw $t2, 0($t0)", expreg={"t2": 77})
case("mmio_path", "li $t0, 0xA4000008\nli $t1, 0x1234\nsw $t1, 0($t0)\nlw $t2, 0($t0)",
     expreg={"t2": 0x1234}, exp=["xmmio 1 1"])
case("ll_sc", "li $t0, 0x80002000\nll $t1, 0($t0)\naddiu $t1,$t1,1\nsc $t1, 0($t0)\nlw $t2, 0($t0)",
     init=["at 2000 00000009"], expreg={"t1": 1, "t2": 10})
case("sc_fails_after_eret", "li $t0, 0x80002000\nll $t1, 0($t0)\nla $t3, L\nmtc0 $t3, epc\nli $t4, 2\nmtc0 $t4, status\neret\nnop\nL: sc $t1, 0($t0)",
     init=["at 2000 00000009"], expreg={"t1": 0}, exp=["xmem 2000 4 00000009"])
case("lld_scd", "li $t0, 0x80002000\nlld $t1, 0($t0)\ndaddiu $t1,$t1,1\nscd $t1, 0($t0)",
     init=["at 2000 00000000 00000009"], expreg={"t1": 1}, exp=["xmem 2000 8 000000000000000A"])
# --- exceptions
case("ri", "nop\n.word 0x7C000000", expreg={"k0": 10 << 2, "k1": 0x80001004})
case("syscall", "nop\nsyscall\nnop", expreg={"k0": 8 << 2, "k1": 0x80001004})
case("break", "break", expreg={"k0": 9 << 2, "k1": 0x80001000})
case("syscall_in_delay_slot", "beq $zero,$zero,L\nsyscall\nL: nop", expreg={"k0": 0x80000000 | (8 << 2), "k1": 0x80001000})
case("trap_teq", "li $t0, 3\nteq $t0, $t0", expreg={"k0": 13 << 2, "k1": 0x80001004})
case("trap_no", "li $t0, 3\ntne $t0, $t0\nli $t1, 5\nj E\nnop\nE: nop", expreg={"t1": 5})
case("tgei", "li $t0, 3\ntgei $t0, 3", expreg={"k0": 13 << 2})
case("exc_status_exl", "syscall", exp=["xc0 12 2 2"])
case("eret_returns", "la $t0, L\nmtc0 $t0, epc\nli $t1, 2\nmtc0 $t1, status\neret\nli $t2, 1\nL: li $t3, 7",
     expreg={"t2": 0, "t3": 7}, exp=["xc0 12 0 2"])
case("cp1_unusable", "li $t0, 0x10000000\nmtc0 $t0, status\nmtc1 $zero, $f0", expreg={"k0": (11 << 2) | (1 << 28)})
case("cp0_unusable_user", USER + "mfc0 $t2, count", init=UTLB, expreg={"k0": 11 << 2, "gp": 0}, exp=[])
case("cause_bd_epc_for_branch_likely", "beql $zero,$zero,L\nsyscall\nL: nop", expreg={"k0": 0x80000000 | 0x20, "k1": 0x80001000})
case("count_reads", "mfc0 $t0, count\nnop\nnop\nnop\nnop\nnop\nnop\nnop\nnop\nmfc0 $t1, count\nsubu $t2,$t1,$t0",
     expreg={"t2": 6})
case("compare_interrupt", "li $t0, 100\nmtc0 $zero, count\nmtc0 $t0, compare\nli $t1, 0x8001\nmtc0 $t1, status\n"
     "L: b L\nnop", handler="mfc0 $k0, cause\nandi $k0, $k0, 0xFF7C\nmfc0 $k1, epc", expreg={"k0": 0x8000}, exp=["xc0 12 0x8003 0x8003"])
case("ip_interrupt", "li $t1, 0x0401\nmtc0 $t1, status\nL: b L\nnop", extra=["ip 2 1"],
     handler="mfc0 $k0, cause", expreg={"k0": 0x400}, exp=["xcycles 0 400"])
case("ip_masked", "li $t1, 0x0801\nmtc0 $t1, status\nli $t2, 1\nnop\nnop", extra=["ip 2 1"], expreg={"t2": 1})
case("cycles_nops", "\n".join(["nop"] * 100), exp=["xcycles 140 220"])

# --- TLB
TLB0 = ["tlb 0 400000 0 407 447"]
case("tlb_read_hit", "li $t0, 0x400000\nlw $t1, 0($t0)\nlw $t2, 0x1004($t0)",
     init=TLB0 + ["at 10000 DEADBEEF", "at 11004 CAFEF00D"], expreg={"t1": 0xFFFFFFFFDEADBEEF, "t2": 0xFFFFFFFFCAFEF00D})
case("tlb_write", "li $t0, 0x401008\nli $t1, 0x55\nsw $t1, 0($t0)", init=TLB0, exp=["xmem 11008 4 55"])
case("tlb_refill", "li $t0, 0x500000\nlw $t1, 0($t0)",
     handler="mfc0 $k0, cause\nmfc0 $k1, epc\nmfc0 $gp, badvaddr", extra=["at 0 " + w(assemble("mfc0 $k0, cause\nmfc0 $k1, epc\nmfc0 $gp, badvaddr\nmfc0 $s0, context\nmfc0 $s1, entryhi\nlui $at,0xBFFF\nsw $zero,0($at)", 0x80000000))],
     expreg={"k0": 2 << 2, "gp": 0x500000, "k1": 0x80001004, "s0": 0x2800, "s1": 0x500000},
     exp=[])
case("tlb_invalid", "li $t0, 0x400000\nlw $t1, 0($t0)", init=["tlb 0 400000 0 405 405"],
     expreg={"k0": 2 << 2, "gp": 0x400000})
case("tlb_modified", "li $t0, 0x400000\nsw $t0, 0($t0)", init=["tlb 0 400000 0 403 403"], expreg={"k0": 1 << 2})
case("tlb_store_miss_code", "li $t0, 0x500000\nsw $t0, 0($t0)", extra=["at 0 " + w(assemble("mfc0 $k0, cause\nlui $at,0xBFFF\nsw $zero,0($at)", 0x80000000))],
     expreg={"k0": 3 << 2})
case("tlb_asid_miss", "li $t0, 0x400000\nli $t1, 5\nmtc0 $t1, entryhi\nlw $t2, 0($t0)",
     init=["tlb 0 400001 0 406 446", "at 10000 11111111"], expreg={"k0": 2 << 2})
case("tlb_asid_hit", "li $t0, 0x400000\nli $t1, 1\nmtc0 $t1, entryhi\nlw $t2, 0($t0)",
     init=["tlb 0 400001 0 406 446", "at 10000 11111111"], expreg={"t2": 0x11111111})
case("tlbp_hit_miss", "li $t0, 0x400000\nmtc0 $t0, entryhi\ntlbp\nmfc0 $t1, index\nli $t0, 0x800000\nmtc0 $t0, entryhi\ntlbp\nmfc0 $t2, index",
     init=["tlb 3 400000 0 407 447"], expreg={"t1": 3, "t2": 0xFFFFFFFF80000000})
case("tlbwi_tlbr", "li $t0, 0x600000\nmtc0 $t0, entryhi\nli $t0, 0x1007\nmtc0 $t0, entrylo0\nli $t0, 0x1047\nmtc0 $t0, entrylo1\n"
     "li $t0, 5\nmtc0 $t0, index\ntlbwi\nmtc0 $zero, entryhi\nmtc0 $zero, entrylo0\nmtc0 $zero, entrylo1\ntlbr\n"
     "mfc0 $t1, entryhi\nmfc0 $t2, entrylo0\nmfc0 $t3, entrylo1",
     expreg={"t1": 0x600000, "t2": 0x1007, "t3": 0x1047})
case("tlb_big_page", "lui $t0, 0x1001\nlw $t1, 0x2340($t0)", init=["tlb 1 10000000 1FE000 7 407", "at 12340 77777777"],
     expreg={"t1": 0x77777777})
case("random_wired", "li $t0, 8\nmtc0 $t0, wired\nmfc0 $t1, random\nsltiu $t2,$t1,8\nsltiu $t3,$t1,32",
     expreg={"t2": 0, "t3": 1})

# --- FPU
case("add_s", f"li $t0, {f32(1.5)}\nli $t1, {f32(2.25)}\nmtc1 $t0, $f0\nmtc1 $t1, $f1\nadd.s $f2,$f0,$f1\nmfc1 $t2,$f2",
     expreg={"t2": f32(3.75)})
case("add_d", f"dli $t0, {f64(1.5)}\ndli $t1, {f64(2.25)}\ndmtc1 $t0, $f0\ndmtc1 $t1, $f2\nadd.d $f4,$f0,$f2\ndmfc1 $t2,$f4",
     expreg={"t2": f64(3.75)})
case("mul_div_sub", f"li $t0, {f32(6.0)}\nli $t1, {f32(4.0)}\nmtc1 $t0,$f0\nmtc1 $t1,$f2\nmul.s $f4,$f0,$f2\n"
     "div.s $f6,$f0,$f2\nsub.s $f8,$f0,$f2\nmfc1 $t2,$f4\nmfc1 $t3,$f6\nmfc1 $t4,$f8",
     expreg={"t2": f32(24.0), "t3": f32(1.5), "t4": f32(2.0)})
case("sqrt_abs_neg", f"li $t0, {f32(9.0)}\nmtc1 $t0,$f0\nsqrt.s $f2,$f0\nneg.s $f4,$f0\nabs.s $f6,$f4\nmov.s $f8,$f4\n"
     "mfc1 $t1,$f2\nmfc1 $t2,$f4\nmfc1 $t3,$f6\nmfc1 $t4,$f8",
     expreg={"t1": f32(3.0), "t2": sx(f32(-9.0)), "t3": f32(9.0), "t4": sx(f32(-9.0))})
case("cvt_w_modes", f"li $t0, {f32(2.5)}\nmtc1 $t0,$f0\ncvt.w.s $f2,$f0\nround.w.s $f4,$f0\ntrunc.w.s $f6,$f0\n"
     "ceil.w.s $f8,$f0\nfloor.w.s $f10,$f0\nmfc1 $t1,$f2\nmfc1 $t2,$f4\nmfc1 $t3,$f6\nmfc1 $t4,$f8\nmfc1 $t5,$f10",
     expreg={"t1": 2, "t2": 2, "t3": 2, "t4": 3, "t5": 2})
case("cvt_w_rounding_mode", f"li $t0, {f32(2.5)}\nmtc1 $t0,$f0\nli $t6, 1\nctc1 $t6,$31\ncvt.w.s $f2,$f0\nmfc1 $t1,$f2\n"
     "li $t6, 2\nctc1 $t6,$31\ncvt.w.s $f2,$f0\nmfc1 $t2,$f2\nli $t6, 3\nctc1 $t6,$31\ncvt.w.s $f2,$f0\nmfc1 $t3,$f2",
     expreg={"t1": 2, "t2": 3, "t3": 2})
case("cvt_s_w_d", "li $t0, -7\nmtc1 $t0,$f0\ncvt.s.w $f2,$f0\ncvt.d.w $f4,$f0\nmfc1 $t1,$f2\ndmfc1 $t2,$f4",
     expreg={"t1": sx(f32(-7.0)), "t2": f64(-7.0)})
case("cvt_l_d", f"dli $t0, {f64(-3.75)}\ndmtc1 $t0,$f0\ntrunc.l.d $f2,$f0\ndmfc1 $t1,$f2\ncvt.d.l $f4,$f2\ndmfc1 $t2,$f4",
     expreg={"t1": (-3) & M64, "t2": f64(-3.0)})
case("cvt_s_d", f"dli $t0, {f64(0.1)}\ndmtc1 $t0,$f0\ncvt.s.d $f2,$f0\nmfc1 $t1,$f2\ncvt.d.s $f4,$f2\ndmfc1 $t2,$f4",
     expreg={"t1": f32(0.1), "t2": f64(struct.unpack(">f", struct.pack(">I", f32(0.1)))[0])})
case("compare_branch", f"li $t0, {f32(1.0)}\nli $t1, {f32(2.0)}\nmtc1 $t0,$f0\nmtc1 $t1,$f2\nli $t5, 0\nc.lt.s $f0,$f2\n"
     "bc1t T\nnop\nli $t5, 99\nT: c.lt.s $f2,$f0\nbc1f F\nnop\nli $t5, 98\nF: li $t6, 1",
     expreg={"t5": 0, "t6": 1})
case("compare_nan", f"li $t0, 0x7FC00000\nli $t1, {f32(2.0)}\nmtc1 $t0,$f0\nmtc1 $t1,$f2\nc.eq.s $f0,$f2\ncfc1 $t2,$31\n"
     "c.un.s $f0,$f2\ncfc1 $t3,$31", expreg={"t2": 0, "t3": 0x800000})
case("bc1fl_skips", "li $t5, 1\nbc1tl L\nli $t5, 2\nL: nop", expreg={"t5": 1})
case("div_zero_flag", f"li $t0, {f32(1.0)}\nmtc1 $t0,$f0\nmtc1 $zero,$f2\ndiv.s $f4,$f0,$f2\nmfc1 $t1,$f4\ncfc1 $t2,$31",
     expreg={"t1": 0x7F800000, "t2": 0x8020})
case("div_zero_trap", f"li $t0, {f32(1.0)}\nmtc1 $t0,$f0\nmtc1 $zero,$f2\nli $t3, 0x400\nctc1 $t3,$31\ndiv.s $f4,$f0,$f2\nli $t4, 1",
     expreg={"k0": 15 << 2, "t4": 0, "k1": 0x80001014})
case("inexact_flag", f"li $t0, {f32(1.0)}\nli $t1, {f32(3.0)}\nmtc1 $t0,$f0\nmtc1 $t1,$f2\ndiv.s $f4,$f0,$f2\ncfc1 $t2,$31",
     expreg={"t2": 0x4})
case("lwc1_swc1", "li $t0, 0x80002000\nlwc1 $f1, 0($t0)\nswc1 $f1, 8($t0)\nmfc1 $t1,$f1", init=["at 2000 3F800000"],
     expreg={"t1": 0x3F800000}, exp=["xmem 2008 4 3F800000"])
case("ldc1_sdc1", "li $t0, 0x80002000\nldc1 $f2, 0($t0)\nsdc1 $f2, 8($t0)\ndmfc1 $t1,$f2", init=["at 2000 3FF00000 00000000"],
     expreg={"t1": 0x3FF0000000000000}, exp=["xmem 2008 8 3FF0000000000000"])
case("fr0_pairing", "li $t0, 0x11111111\nli $t1, 0x22222222\nmtc1 $t0,$f2\nmtc1 $t1,$f3\ndmfc1 $t2,$f2",
     expreg={"t2": 0x2222222211111111})
case("fr1_mode", "li $t0, 0x34000000\nmtc0 $t0, status\nli $t0, 0x11111111\nli $t1, 0x22222222\nmtc1 $t0,$f2\nmtc1 $t1,$f3\n"
     "dmfc1 $t2,$f2\nmfc1 $t3,$f3", expreg={"t2": 0x11111111, "t3": 0x22222222})
case("fcr0", "cfc1 $t0, $0", expreg={"t0": 0xA00})
case("ctc1_masks", "li $t0, 0x0180F07F\nctc1 $t0,$31\ncfc1 $t1,$31", expreg={"t1": 0x0180F07F})
for l in out: print(l)
