#!/usr/bin/env python3
"""Makes the game's drawing source buildable on a PC, outside this folder.

usage: prepare.py overlay CHECKOUT OUT_DIR      writes altered copies into OUT_DIR
       prepare.py stubs OUT.c file.o ...        writes stubs that stop the program

Four things change in the copies and nothing else:
  - the 32-bit types spelled "long" become "int" (64-bit hosts);
  - a store to the write-gather pipe calls xdPut(), which hands over the bytes;
  - a rlwimi standing alone gets its result assigned, as the console compiler does;
  - the six paired-single assembly blocks in GXTransform.c call the C versions
    in host.c, which store the same numbers in the same order.
"""
import os, re, subprocess, sys

def overlay(src, out):
    def put(rel, text):
        path = os.path.join(out, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write(text)
    def get(rel):
        with open(os.path.join(src, rel), encoding="utf-8", errors="surrogateescape") as f:
            return f.read()

    t = get("include/dolphin/types.h")
    t, n = re.subn(r"\b(signed|unsigned)(\s+)long(\s+)(s32|u32);", r"\1\2int\3\4;", t)
    assert n == 2, n
    put("inc/dolphin/types.h", t)

    pipe = re.compile(r"GXWGFifo\.(\w+)\s*=\s*([^;\n]+);?")
    def c_store(m):
        return "{ %s xd_v = %s; xdPut((int)sizeof xd_v, &xd_v); }" % (m.group(1), m.group(2))
    v = get("include/dolphin/gx/GXVert.h")
    v = re.sub(r"#ifdef __MWERKS__.*?#endif", '#include "host.h"', v, count=1, flags=re.S)
    v, n = pipe.subn(c_store, v)
    assert n > 10, n
    put("inc/dolphin/gx/GXVert.h", v)

    g, n = pipe.subn(lambda m: "do %s while (0)" % c_store(m), get("src/dolphin/gx/__gx.h"))
    assert n == 4, n
    put("gx/__gx.h", g)

    x = get("src/dolphin/gx/GXTransform.c")
    pieces, pos, count = [], 0, 0
    for m in re.finditer(r"\basm \{[^}]*\}", x):
        head = re.findall(r"static void (\w+)\(([^)]*)\)", x[:m.start()])[-1]
        first = re.search(r"\b(proj|src|mtx)\b", head[1]).group(1)
        pieces += [x[pos:m.start()], "xdHost_%s((const float*)%s, (float*)dest);" % (head[0], first)]
        pos = m.end()
        count += 1
    assert count == 6, count
    put("gx/GXTransform.c", '#include "host.h"\n' + "".join(pieces) + x[pos:])
    # As a statement of its own, the console compiler's rlwimi changes its first operand.
    alone = re.compile(r"^(\s*)(__rlwimi\((\w+),[^;]*;)", re.M)
    for f in ("GXAttr", "GXGeometry", "GXDraw", "GXDisplayList"):
        put("gx/%s.c" % f, alone.sub(r"\1\3 = \2", get("src/dolphin/gx/%s.c" % f)))

def stubs(out, objs):
    def names(flag):
        r = subprocess.run(["nm", flag, *objs], capture_output=True, text=True, check=True).stdout
        return {l.split()[-1] for l in r.splitlines() if l and not l.endswith(":")}
    libc = {"memcpy", "memset", "memmove", "memcmp", "malloc", "free", "abort", "puts", "printf", "sqrtf", "sinf", "cosf", "sin", "cos", "tanf", "fabsf"}
    # What game_source_test.cpp itself provides.
    test = {"xdPut", "xdListBegin", "xdListEnd", "gsgfxState", "GSgfxVideoGetEFBSize", "GSmemAllocAlign"}
    todo = sorted(n for n in names("-u") - names("--defined-only") - libc - test if not n.startswith(("_GLOBAL", "__stack_chk")))
    with open(out, "w") as f:
        f.write("extern void abort(void); extern int puts(const char*);\n")
        for n in todo:
            f.write('void %s(void) { puts("unexpected call: %s"); abort(); }\n' % (n, n))
    print(len(todo), "game functions outside this test, stubbed to stop the program if reached")

if sys.argv[1] == "overlay":
    overlay(sys.argv[2], sys.argv[3])
else:
    stubs(sys.argv[2], sys.argv[3:])
