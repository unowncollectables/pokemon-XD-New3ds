#!/usr/bin/env python3
"""Compile the game's portable C++ against this system layer, for 32-bit ARM11.

This is a check for missing pieces. Nothing is linked or run, no 3DS program
comes out, and it does not compare anything with the original program. It uses
clang and this PC's C library headers, not devkitARM.

    compile_game.py --decomp DIR --gx DIR --out DIR [--gcc] [--jobs N] [-- extra compiler flags]

  --decomp   a copy of Pokemon-XD-Decomp that has been through tools/fix_32bit.py
             (run_game_tests.py leaves one in its work folder); not changed here
  --gx       a folder with dolphin/gx.h, mtx.h, thp.h and so on (Aurora's
             include folder); only for what is not ours to declare
  --out      where the object files go; also gets errors.txt and missing.txt
  --gcc      32-bit x86 with g++ instead: devkitARM is GCC, and GCC is stricter
"""
import argparse, collections, os, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
LAYER = os.path.join(HERE, "..", "..", "..", "platform", "n3ds")
ap = argparse.ArgumentParser()
for a in ("--decomp", "--gx", "--out"):
    ap.add_argument(a, required=True)
ap.add_argument("--gcc", action="store_true")
ap.add_argument("--jobs", type=int, default=os.cpu_count())
ap.add_argument("extra", nargs="*")
o = ap.parse_args()
D = os.path.abspath(o.decomp)
os.makedirs(o.out, exist_ok=True)

# Left out: PowerPC assembly, the assembly movie decoder and the movie drawing
# (platform/n3ds/movie has ours), the replacement of operator new (the C++
# library's is used), and an unused import table.
SKIP = re.compile(r"/THPDec\.cpp$|/THPAudio\.cpp$|/THPDraw\.cpp$|/memOverride\.cpp$|/dsp_import\.c$")


def game_files():
    """The decomp's configure.py has a line for each source file. Some .cpp files
    are really C there, and some need the older graphics library's headers."""
    for line in open(os.path.join(D, "configure.py"), encoding="utf-8"):
        m = re.search(r'"(game/[\w/.]+\.(c|cpp))"', line)
        if m and not SKIP.search(m[1]):
            yield {"source": m[1], "cxx": m[2] == "cpp" and '"-lang=c"' not in line, "hsd": "include/hsd_ref" in line}


files = list(game_files())
if not files:
    sys.exit("compile_game: the checkout's configure.py lists no game files in a form this script knows")

shim = os.path.join(o.out, "headers")  # one small header is made from the decomp's own at run time
dbg = "sysdolphin/baselib/debug.h"
os.makedirs(os.path.dirname(os.path.join(shim, dbg)), exist_ok=True)
text = open(os.path.join(D, "include/hsd_ref", dbg)).read()
text = text.replace("ATTRIBUTE_NORETURN ", "")  # the C++ files define these without it
open(os.path.join(shim, dbg), "w").write(text)

if o.gcc:
    TARGET = ["-m32"]
    stub = os.path.join(shim, "g", "gnu")
    os.makedirs(stub, exist_ok=True)
    open(os.path.join(stub, "stubs-32.h"), "w").close()
else:
    TARGET = "--target=armv6k-linux-gnueabihf -mcpu=mpcore -mfpu=vfpv2 -mfloat-abi=hard -mtp=soft".split()


GCC = subprocess.check_output(["gcc", "-dumpversion"], text=True).strip().split(".")[0]


def system(cxx):
    if o.gcc:
        return ["-isystem", os.path.join(shim, "g"), "-isystem", "/usr/include/x86_64-linux-gnu/c++/" + GCC,
                "-isystem", "/usr/include/x86_64-linux-gnu"]
    res = subprocess.check_output(["clang", "-print-resource-dir"], text=True).strip()
    r = []
    if cxx:
        r = ["/usr/include/c++/" + GCC, "/usr/include/x86_64-linux-gnu/c++/" + GCC, f"/usr/include/c++/{GCC}/backward"]
    r += [res + "/include", os.path.join(shim, "g"), "/usr/include/x86_64-linux-gnu", "/usr/include"]
    return ["-nostdinc"] + (["-nostdinc++"] if cxx else []) + [x for p in r for x in ("-isystem", p)]


if not o.gcc:
    os.makedirs(os.path.join(shim, "g", "gnu"), exist_ok=True)
    for n in ("stubs-32.h", "stubs-hard.h", "stubs-soft.h"):
        open(os.path.join(shim, "g", "gnu", n), "w").close()


def one(f):
    cxx = f["cxx"]
    src = os.path.join(D, "src", f["source"])
    obj = os.path.join(o.out, f["source"].replace("/", "__") + ".o")
    cc = ("g++" if cxx else "gcc") if o.gcc else ("clang++" if cxx else "clang")
    cmd = [cc, *TARGET, "-w", "-O2", "-fno-builtin", "-fms-extensions", "-fno-strict-aliasing", "-fwrapv",
           "-fno-delete-null-pointer-checks", "-fsigned-char", "-fno-exceptions", "-ffp-contract=off",
           "-ffunction-sections", "-x", "c++" if cxx else "c"]
    if cxx:
        cmd += ["-std=gnu++20", "-Wno-register", "-Wno-narrowing"]
        cmd += ["-fpermissive"] if o.gcc else ["-Wno-c++11-narrowing", "-Wno-writable-strings",
                                               "-Wno-reserved-user-defined-literal", "-ferror-limit=0"]
    else:
        cmd += ["-std=gnu11", "-Dstatic_assert=_Static_assert"]
    cmd += ["-DXD_PORT=1", "-DTARGET_PC=1", "-D_UINTPTR_T_DEFINED"]
    if f["hsd"]:
        cmd += ["-I" + shim, "-I" + os.path.join(D, "include/hsd_ref")]
    cmd += ["-I" + os.path.join(HERE, "shim"), "-I" + os.path.join(LAYER, "include"), "-I" + os.path.abspath(o.gx), "-I" + os.path.join(D, "include")]
    for h in (os.path.join(LAYER, "include/xd_ptr32.h"), os.path.join(LAYER, "include/xd_compat.h"),
              os.path.join(HERE, "shim/gx_standin.h")):
        cmd += ["-include", h]
    if f["source"] == "game/main.cpp":
        cmd.append("-Dmain=xd_game_main")
    r = subprocess.run(cmd + o.extra + system(cxx) + ["-c", src, "-o", obj], capture_output=True, text=True)
    return f["source"], r.returncode, r.stderr, obj


with ThreadPoolExecutor(o.jobs) as ex:
    results = list(ex.map(one, files))
bad = [r for r in results if r[1]]
print(f"{len(results) - len(bad)} of {len(results)} game files compile")
kinds = collections.Counter(m for r in bad for m in set(re.findall(r"error: (.*)", r[2])))
with open(os.path.join(o.out, "errors.txt"), "w") as f:
    for s, _, e, _ in bad:
        f.write(f"=== {s}\n{e}\n")
for m, n in kinds.most_common(12):
    print(f"  {n:3} files: {m[:150]}")

defined, wanted = set(), collections.defaultdict(set)
for s, rc, _, obj in results:
    if rc:
        continue
    for line in subprocess.run(["nm", obj] if o.gcc else ["llvm-nm", obj], capture_output=True, text=True).stdout.splitlines():
        t = line.split()
        if t[-2] in "Uw":
            wanted[t[-1]].add(s)
        elif t[-2].isupper():
            defined.add(t[-1])
with open(os.path.join(o.out, "missing.txt"), "w") as f:
    for n in sorted(set(wanted) - defined):
        f.write(f"{n}\t{len(wanted[n])}\t{sorted(wanted[n])[0]}\n")
print(f"{len(set(wanted) - defined)} names used by them are defined by none of them (missing.txt)")
sys.exit(1 if bad else 0)
