#!/usr/bin/env python3
"""Make prolog_cases.h: short PowerPC pieces and what a PowerPC does with them.

    make_prolog_cases.py > prolog_cases.h

It assembles each piece below, runs it with five sets of numbers in qemu-ppc and writes down
the registers that come out. test_rel.c lets os/os_prolog.c carry out the same pieces, as part
of a module's start code, and compares. So the tests themselves need no PowerPC tools; this
script needs powerpc-linux-gnu-gcc and qemu-ppc, and is only for changing the list.

A piece finds numbers in r3, r4 and r5, a carry, and all condition bits set to something. It
leaves its results in r3, r4 and r5, and may use r8 to r11, CTR, LR and a few words of stack.
"""
import os, re, subprocess, sys, tempfile

PIECES = """
mr 5,3
mr. 5,3
addi 5,3,-2
addis 5,3,0x1234
addic 5,3,-1
addic. 5,3,0x7000
subfic 5,3,-5
mulli 5,3,-77
ori 5,3,0x8001
oris 5,3,0x8001
xori 5,3,0xF0F0
xoris 5,3,0xF0F0
andi. 5,3,0xFF00
andis. 5,3,0xFF00
nop
add 5,3,4
add. 5,3,4
addc 5,3,4
adde 5,3,4
addze 5,3
addme 5,3
subf 5,3,4
subf. 5,3,4
subfc 5,3,4
subfe 5,3,4
subfe 5,5,5
subfze 5,3
subfme 5,3
neg 5,3
mullw 5,3,4
mulhw 5,3,4
mulhwu 5,3,4
divw 5,3,4
divwu. 5,3,4
and 5,3,4
and. 5,4,4
andc 5,3,4
or 5,3,4
orc 5,3,4
nor 5,3,4
nand 5,3,4
xor 5,3,4
xor 5,3,3
eqv 5,3,4
slw 5,3,4
srw 5,3,4
sraw 5,3,4
srawi 5,3,7
srawi. 5,3,0
srawi 5,3,31
cntlzw 5,3
cntlzw. 5,4
extsb 5,3
extsh. 5,3
rlwinm 5,3,2,0,29
rlwinm. 5,3,28,20,31
rlwinm 5,3,5,28,3
rlwimi 5,3,8,8,15
rlwnm 5,3,4,0,31
cmpwi 3,0
cmpwi 2,3,-3
cmplwi 7,3,0xFFFF
cmpw 1,3,4
cmplw 6,3,4
mfcr 5
mtcrf 0x5A,3
mcrf 3,6
crand 2,5,9; cror 3,9,10; crxor 4,9,10; crnand 6,9,10; crnor 7,8,9; creqv 9,13,14; crandc 10,13,14; crorc 11,13,14
crclr 6; crset 7; crnot 8,9; crmove 12,13
stw 3,-8(1); lhz 5,-6(1); lbz 4,-8(1); lha 3,-8(1)
stwu 3,-16(1); stb 4,1(1); sth 4,2(1); lwz 5,0(1); addi 1,1,16
li 8,-12; stwx 3,1,8; lhax 5,1,8; lbzx 4,1,8; lwzux 3,8,1; subf 8,1,8; add 5,5,8
li 8,-12; stwx 5,1,8; stbx 3,1,8; sthx 4,1,8; lhzx 5,1,8; lwzx 3,1,8
addi 9,1,-32; stwu 3,4(9); stbu 4,4(9); sthu 4,4(9); lbz 5,-4(9); lhz 4,0(9); subf 3,1,9
addi 9,1,-32; sth 3,4(9); stb 4,6(9); lhzu 5,4(9); lbzu 4,2(9); subf 3,1,9
addi 9,1,-32; sth 3,4(9); lhau 5,4(9); subf 3,1,9
mr 29,3; mr 30,4; li 31,7; stmw 29,-12(1); li 29,0; li 30,0; lmw 29,-12(1); mr 5,30; mr 4,29; mr 3,31
li 8,5; mtctr 8; li 5,0; 1: add 5,5,3; bdnz 1b; mfctr 4
li 5,1; cmpw 3,4; blt 1f; li 5,2; 1: cmplw 3,4; bgt 2f; ori 5,5,16; 2: cmpw 7,3,4; beq 7,3f; ori 5,5,32; 3: nop
bl 1f; b 2f; 1: add 5,3,4; blr; 2: xor 4,5,3
bl 1f; 1: mflr 8; addi 8,8,20; mtctr 8; bctr; li 5,1; add 5,5,3
mtlr 3; mflr 5
addic 8,3,-1; subfe 5,8,3
cmpwi 3,0; mfcr 5; rlwinm 5,5,1,31,31
stwu 1,-32(1); stw 31,28(1); mr 31,1; stw 3,8(31); lwz 5,8(31); addi 11,31,32; lwz 31,-4(11); mr 1,11
mflr 0; stw 0,4(1); stwu 1,-24(1); stw 31,20(1); mr 31,1; lwz 11,0(1); lwz 0,4(11); mtlr 0; lwz 31,-4(11); mr 1,11; sync; isync
""".strip().splitlines()
SETS = [(0x12345678, 0x9ABCDEF0, 0x0F0F1234, 0), (0xFFFFFFFF, 1, 0x55AA55AA, 1), (0x80000000, 0x7FFFFFFF, 0, 1),
        (5, 0xFFFFFFFD, 0xFFFFFFFF, 0), (0, 0x25, 7, 1)]
START_CR = 0x12345678

asm = ['.globl main', 'main: mflr 0', 'stw 0,4(1)', 'stwu 1,-1024(1)', 'lis 20,out@ha', 'la 20,out@l(20)', 'stmw 21,64(1)']
for n, piece in enumerate(PIECES):
    for s, (a, b, c, carry) in enumerate(SETS):
        asm += [f"lis 8,{START_CR >> 16}", f"ori 8,8,{START_CR & 0xFFFF}", "mtcrf 0xFF,8", f"li 8,{carry}", "addic 8,8,-1"]
        for r, v in ((3, a), (4, b), (5, c)):
            asm += [f"lis {r},{v >> 16}", f"ori {r},{r},{v & 0xFFFF}"]
        asm += [f"p{n}_{s}:"] + piece.split("; ") + [f"e{n}_{s}:", "li 6,0", "addze 6,6", "mfcr 7", "stw 3,0(20)",
                "stw 4,4(20)", "stw 5,8(20)", "stw 6,12(20)", "stw 7,16(20)", "addi 20,20,20"]
asm += ['lis 4,out@ha', 'la 4,out@l(4)', 'li 3,1', f'lis 5,{20 * len(PIECES) * len(SETS) >> 16}', f'ori 5,5,{20 * len(PIECES) * len(SETS) & 0xFFFF}',
        'li 0,4', 'sc', 'li 3,0', 'li 0,1', 'sc', '.bss', '.balign 4', f'out: .space {20 * len(PIECES) * len(SETS)}']
with tempfile.TemporaryDirectory() as d:
    src, exe = os.path.join(d, "a.s"), os.path.join(d, "a")
    open(src, "w").write("\n".join(asm) + "\n")
    subprocess.check_call(["powerpc-linux-gnu-gcc", "-mregnames", "-static", "-no-pie", "-mcpu=750", "-Wl,-z,noexecstack", src, "-o", exe])
    out = subprocess.run(["qemu-ppc", exe], stdout=subprocess.PIPE, check=True).stdout
    listing = subprocess.run(["powerpc-linux-gnu-objdump", "-d", exe], capture_output=True, text=True, check=True).stdout
assert len(out) == 20 * len(PIECES) * len(SETS)

words, name = {}, None
for line in listing.splitlines():
    if m := re.match(r"[0-9a-f]+ <(\w+)>:", line):
        name = m[1]
    elif name and name.startswith("p") and name.endswith("_0") and (m := re.match(r"\s*[0-9a-f]+:\t((?:[0-9a-f]{2} ){4})", line)):
        words.setdefault(name, []).append("0x" + m[1].replace(" ", "").upper())
print("""/* Made by make_prolog_cases.py with qemu-ppc; not to be changed by hand.
 * Each piece: its instructions, and then for each set of numbers what is in
 * r3, r4, r5, the carry and the condition register afterwards. */
enum { SETS = %d, START_CR = 0x%08X };
static const struct { u32 r3, r4, r5, carry; } k_sets[SETS] = {%s};
static const struct { const char* text; u32 count, words[%d], out[SETS][5]; } k_pieces[] = {""" % (
    len(SETS), START_CR, ", ".join("{%s}" % ", ".join("0x%08Xu" % v for v in s) for s in SETS), max(map(len, words.values()))))
at = 0
for n, piece in enumerate(PIECES):
    rows = []
    for _ in SETS:
        rows.append("{" + ", ".join("0x%08Xu" % int.from_bytes(out[at + k:at + k + 4], "big") for k in range(0, 20, 4)) + "}")
        at += 20
    w = words[f"p{n}_0"]
    print('    {"%s", %d,\n     {%s},\n     {%s}},' % (piece, len(w), ", ".join(w), ",\n      ".join(rows)))
print("};")
