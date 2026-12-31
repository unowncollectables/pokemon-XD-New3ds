#!/usr/bin/env python3
"""Runs the ARM build of the movie decoder on a PC and estimates its time on a New 3DS.

    tests/movies/arm_cost.py FILM.thp [--first N] [--frames N] [--mhz 804]

Needs arm-none-eabi-gcc with newlib, and Python's unicorn, capstone and numpy.

The machine code is what GCC makes for the 3DS's processor. It runs in the Unicorn
emulator, which says what it does but not how long it takes. The time is a model:
  - every instruction starts one after the other, and waits for its inputs: a load
    and a 16-bit multiply give their result 2 cycles late, a 32-bit multiply 3, a
    shift amount or an address is needed 1 cycle early (ARM1136/MPCore manuals);
  - a taken branch costs 1 cycle, and a wrongly predicted one 6. The predictor has
    128 entries of 2 bits;
  - a 16 KB, 4-way first-level data cache of 32-byte lines is simulated. What a miss
    costs on a New 3DS depends on its second-level cache and on memory, so the
    result is given for three costs instead of one.
Not modelled: instruction cache misses, the store buffer, other programs, other
cores. The pictures that come out are compared with the PC build's.
"""
import argparse
import ctypes
import os
import struct
import subprocess
import sys
import tempfile

import capstone
import capstone.arm as A
import unicorn as U
import unicorn.arm_const as R

HERE = os.path.dirname(os.path.abspath(__file__))
MOVIE = os.path.join(HERE, "..", "..", "platform", "n3ds", "movie")
AUDIO = os.path.join(MOVIE, "..", "audio")
ap = argparse.ArgumentParser()
ap.add_argument("film")
ap.add_argument("--frames", type=int, default=1)
ap.add_argument("--first", type=int, default=0)
ap.add_argument("--mhz", type=float, default=804)
o = ap.parse_args()

SOURCES = [os.path.join(MOVIE, f) for f in ("xd_thp_picture.c", "xd_thp_sound.c", "xd_movie_screen.c")] + [
    os.path.join(AUDIO, "xd_adpcm.c")]
work = tempfile.mkdtemp()
inc = ["-I" + MOVIE, "-I" + os.path.join(MOVIE, "..", "compat"), "-I" + AUDIO]
elf = os.path.join(work, "arm.elf")
subprocess.check_call(["arm-none-eabi-gcc", "-march=armv6k+fp", "-mtune=mpcore", "-mfloat-abi=hard", "-O2", "-std=gnu11",
                       "-nostartfiles", "-Wl,-Ttext=0x100000", "-Wl,-e,xd_thp_picture", "-Wl,--unresolved-symbols=ignore-all",
                       *inc, *SOURCES, "-lc", "-lgcc", "-o", elf], stderr=subprocess.DEVNULL)
pc = os.path.join(work, "pc.so")
subprocess.check_call(["gcc", "-O2", "-std=gnu11", "-shared", "-fPIC", *inc, *SOURCES, "-o", pc])
symbols = {}
for line in subprocess.check_output(["arm-none-eabi-nm", elf], text=True).splitlines():
    t = line.split()
    symbols[t[-1]] = int(t[0], 16) if len(t) == 3 else 0

uc = U.Uc(U.UC_ARCH_ARM, U.UC_MODE_ARM)
uc.ctl_set_cpu_model(R.UC_CPU_ARM_11MPCORE)
uc.mem_map(0x100000, 0x100000)
raw = open(elf, "rb").read()
phoff, phnum = struct.unpack_from("<I", raw, 28)[0], struct.unpack_from("<H", raw, 44)[0]
for i in range(phnum):
    kind, off, va, _, filesz = struct.unpack_from("<5I", raw, phoff + 32 * i)
    if kind == 1:
        uc.mem_write(va, raw[off:off + filesz])
HEAP, STACK, STOP = 0x08000000, 0x0FF00000, 0x1F0000
uc.mem_map(HEAP, 0x2000000)
uc.mem_map(STACK, 0x100000)
# unaligned loads and stores of one word are allowed, as the 3DS sets it
uc.reg_write(R.UC_ARM_REG_CP_REG, (15, 0, 0, 1, 0, 0, 0, uc.reg_read(R.UC_ARM_REG_CP_REG, (15, 0, 0, 1, 0, 0, 0)) | 1 << 22))

md = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_ARM | capstone.CS_MODE_V6 if hasattr(capstone, "CS_MODE_V6") else capstone.CS_MODE_ARM)
md.detail = True
LOADS = {A.ARM_INS_LDR, A.ARM_INS_LDRB, A.ARM_INS_LDRH, A.ARM_INS_LDRSB, A.ARM_INS_LDRSH, A.ARM_INS_LDRD, A.ARM_INS_LDM, A.ARM_INS_POP}
HALF = {A.ARM_INS_SMLAD, A.ARM_INS_SMUAD, A.ARM_INS_SMUSD, A.ARM_INS_SMLSD, A.ARM_INS_SMULBB, A.ARM_INS_SMULBT, A.ARM_INS_SMULTB,
        A.ARM_INS_SMULTT, A.ARM_INS_SMLABB, A.ARM_INS_SMLABT, A.ARM_INS_SMLATB, A.ARM_INS_SMLATT, A.ARM_INS_SMUADX, A.ARM_INS_SMLADX,
        A.ARM_INS_SMUSDX}
FULL = {A.ARM_INS_MUL, A.ARM_INS_MLA, A.ARM_INS_SMULL, A.ARM_INS_UMULL, A.ARM_INS_SMLAL, A.ARM_INS_UMLAL}
SAT = {A.ARM_INS_SSAT, A.ARM_INS_USAT}


def block_cost(address, size):
    """Cycles for one pass through a straight piece of code, and what ends it."""
    ready, now, last = {}, 0, None
    for i in md.disasm(bytes(uc.mem_read(address, size)), address):
        reads, writes = i.regs_access()
        early = set()
        for op in i.operands:
            if op.type == A.ARM_OP_MEM:
                early |= {op.mem.base, op.mem.index}
            elif op.type == A.ARM_OP_REG and op.shift.type >= A.ARM_SFT_ASR_REG and op.shift.type != 0:
                early |= {op.shift.value}
        if i.id in HALF | FULL:
            early |= set(reads)
        start = now
        for r in reads:
            start = max(start, ready.get(r, 0) + (1 if r in early else 0))
        n = 1
        if i.id in FULL:
            n = 2
        elif i.id in (A.ARM_INS_LDM, A.ARM_INS_STM, A.ARM_INS_POP, A.ARM_INS_PUSH, A.ARM_INS_LDRD, A.ARM_INS_STRD):
            n = max(1, len([1 for op in i.operands if op.type == A.ARM_OP_REG]) // 2)
        now = start + n
        late = 2 if i.id in LOADS | HALF else 3 if i.id in FULL else 1 if i.id in SAT else 0
        for r in writes:
            base = i.operands and i.operands[-1].type == A.ARM_OP_MEM and r == i.operands[-1].mem.base
            ready[r] = now + (0 if base else late)
        last = i
    conditional = last is not None and last.cc not in (A.ARM_CC_AL, A.ARM_CC_INVALID) and (
        A.ARM_GRP_JUMP in last.groups or A.ARM_REG_PC in last.regs_access()[1])
    return now, conditional, address + size


blocks, counts = {}, {}
state = {"previous": None, "cycles": 0, "branches": 0, "wrong": 0, "misses": 0, "written": 0, "accesses": 0}
predictor = {}
sets = [[] for _ in range(128)]


def on_block(_, address, size, __):
    p = state["previous"]
    if p is not None:
        cost, conditional, after = blocks[p]
        taken = address != after
        state["cycles"] += cost + (1 if taken else 0)
        counts[p] = counts.get(p, 0) + 1
        if conditional:
            state["branches"] += 1
            slot = p >> 2 & 127
            tag, v = predictor.get(slot, (None, 1))
            if tag != p:
                v = 2 if blocks[p][2] > address else 1  # unknown: backward is taken
            if (v >= 2) != taken:
                state["wrong"] += 1
                state["cycles"] += 6
            predictor[slot] = p, min(3, v + 1) if taken else max(0, v - 1)
    if address not in blocks:
        blocks[address] = block_cost(address, size)
    state["previous"] = address


def on_memory(_, access, address, size, __, ___):
    line = address >> 5
    ways = sets[line & 127]
    state["accesses"] += 1
    if line in ways:
        ways.remove(line)
    else:
        state["misses"] += 1
        if access == U.UC_MEM_WRITE:
            state["written"] += 1
        if len(ways) == 4:
            ways.pop()
    ways.insert(0, line)


uc.hook_add(U.UC_HOOK_BLOCK, on_block)
uc.hook_add(U.UC_HOOK_MEM_READ | U.UC_HOOK_MEM_WRITE, on_memory)


def call(name, *arguments):
    for k in state:
        state[k] = 0
    state["previous"] = None
    counts.clear()
    sp = STACK + 0xF0000
    for i, a in enumerate(arguments):
        if i < 4:
            uc.reg_write(R.UC_ARM_REG_R0 + i, a)
        else:
            uc.mem_write(sp + 4 * (i - 4), struct.pack("<I", a))
    uc.reg_write(R.UC_ARM_REG_SP, sp)
    uc.reg_write(R.UC_ARM_REG_LR, STOP)
    uc.emu_start(symbols[name], STOP)
    return uc.reg_read(R.UC_ARM_REG_R0), dict(state)


film = open(o.film, "rb").read()
frame_count, first = struct.unpack(">2I", film[0x14:0x1C])
at = struct.unpack(">I", film[0x28:0x2C])[0]
parts = struct.unpack(">I", film[0x30:0x34])[0]
width, height = struct.unpack(">2I", film[0x44:0x4C])
rate = struct.unpack(">f", film[0x10:0x14])[0]
pixels = width * height
DECODER, DATA, PLANES, LIST, SOUND, TEXTURE, JOB = (HEAP + x for x in (0, 0x100000, 0x400000, 0x80000, 0x90000, 0x800000, 0x81000))
planes = [PLANES, PLANES + pixels, PLANES + pixels * 5 // 4]
uc.mem_write(LIST, struct.pack("<3I", *planes))
call("xd_thp_decoder_init", DECODER)

lib = ctypes.CDLL(pc)
decoder = ctypes.create_string_buffer(1 << 16)
lib.xd_thp_decoder_init(decoder)
own = [ctypes.create_string_buffer(pixels), ctypes.create_string_buffer(pixels // 4), ctypes.create_string_buffer(pixels // 4)]
own_list = (ctypes.c_void_p * 3)(*map(ctypes.addressof, own))


def tell(what, s, bytes_in=0):
    c = s["cycles"]
    print(f"  {what}: {c / 1e6:.2f} million cycles without cache misses" + (f", {c / bytes_in / 8:.1f} for each bit" if bytes_in else "") +
          f"; {s['wrong']} of {s['branches']} branches guessed wrong; {s['misses']} cache misses, {s['written']} of them writing")
    low, middle, high = ((c + s["misses"] * m) / (o.mhz * 1e3) for m in (20, 50, 100))
    print(f"    {low:.1f} / {middle:.1f} / {high:.1f} ms at {o.mhz:.0f} MHz with 20 / 50 / 100 cycles for each miss; "
          f"at {rate:.2f} a second {low * rate / 10:.0f} / {middle * rate / 10:.0f} / {high * rate / 10:.0f} % of one core")
    return middle


size = first
for n in range(min(frame_count, o.first + o.frames)):
    following, _, picture = struct.unpack(">3I", film[at:at + 12])
    if n >= o.first:
        start = at + 8 + 4 * parts
        data = film[start:start + picture]
        uc.mem_write(DATA, data)
        print(f"frame {n}: {width} by {height}, {picture} bytes")
        result, s = call("xd_thp_picture", DECODER, DATA, picture, width, height, LIST, 0)
        got = [bytes(uc.mem_read(p, len(q))) for p, q in zip(planes, own)]
        check = lib.xd_thp_picture(decoder, data, ctypes.c_size_t(picture), width, height, own_list, 0)
        if result or check or any(g != q.raw for g, q in zip(got, own)):
            sys.exit(f"FAILED: the ARM build does not give what the PC build gives ({result}, {check})")
        tell("picture", s, picture)
        if parts == 2:
            block = struct.unpack(">I", film[at + 12:at + 16])[0]
            uc.mem_write(DATA, film[start + picture:start + picture + block])
            result, s = call("xd_thp_sound", SOUND, 8192, DATA, block, SOUND - 16)
            if result:
                sys.exit("FAILED: sound")
            tell("sound", s)
        tw = 8
        while tw < width:
            tw *= 2
        uc.mem_write(JOB, struct.pack("<7I", *planes, width, height, TEXTURE, tw))
        _, s = call("xd_movie_convert", JOB)
        tell("colours by processor, only if the converter fails", s)
    at += size
    size = following
