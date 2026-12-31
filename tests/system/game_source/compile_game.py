#!/usr/bin/env python3
"""Compile the game's portable C++ against this system layer, for 32-bit ARM11.

This is a check for missing pieces. Nothing is linked or run, no 3DS program
comes out, and it does not compare anything with the original program. It uses
clang and this PC's C library headers, not devkitARM.

    compile_game.py --decomp DIR --out DIR [--gcc | --arm] [--jobs N] [-- extra compiler flags]

  --decomp   a copy of Pokemon-XD-Decomp that has been through the fix tools
             (run_game_tests.py leaves one in its work folder); not changed here
  --out      where the object files go; also gets errors.txt and missing.txt
  --gcc      32-bit x86 with g++ instead: devkitARM is GCC, and GCC is stricter
  --arm      ARM11 with GCC, for ARM Linux: these can run in qemu-arm
"""
import argparse, collections, os, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "tools"))
import game_files  # noqa: E402

ap = argparse.ArgumentParser()
for a in ("--decomp", "--out"):
    ap.add_argument(a, required=True)
ap.add_argument("--gcc", action="store_true")
ap.add_argument("--arm", action="store_true")
ap.add_argument("--jobs", type=int, default=os.cpu_count())
ap.add_argument("extra", nargs="*")
o = ap.parse_args()
D = os.path.abspath(o.decomp)
os.makedirs(o.out, exist_ok=True)

files = game_files.game_files(D)
shim = os.path.join(o.out, "headers")
game_files.make_header(D, shim)

if o.gcc:
    TARGET = ["-m32"]
    stub = os.path.join(shim, "g", "gnu")
    os.makedirs(stub, exist_ok=True)
    open(os.path.join(stub, "stubs-32.h"), "w").close()
elif o.arm:
    TARGET = game_files.ARM11
else:
    TARGET = "--target=armv6k-linux-gnueabihf -mcpu=mpcore -mfpu=vfpv2 -mfloat-abi=hard -mtp=soft".split()


GCC = subprocess.check_output(["gcc", "-dumpversion"], text=True).strip().split(".")[0]


def system(cxx):
    if o.arm:
        return []
    if o.gcc:
        return ["-isystem", os.path.join(shim, "g"), "-isystem", "/usr/include/x86_64-linux-gnu/c++/" + GCC,
                "-isystem", "/usr/include/x86_64-linux-gnu"]
    res = subprocess.check_output(["clang", "-print-resource-dir"], text=True).strip()
    r = []
    if cxx:
        r = ["/usr/include/c++/" + GCC, "/usr/include/x86_64-linux-gnu/c++/" + GCC, f"/usr/include/c++/{GCC}/backward"]
    r += [res + "/include", os.path.join(shim, "g"), "/usr/include/x86_64-linux-gnu", "/usr/include"]
    return ["-nostdinc"] + (["-nostdinc++"] if cxx else []) + [x for p in r for x in ("-isystem", p)]


if not o.gcc and not o.arm:
    os.makedirs(os.path.join(shim, "g", "gnu"), exist_ok=True)
    for n in ("stubs-32.h", "stubs-hard.h", "stubs-soft.h"):
        open(os.path.join(shim, "g", "gnu", n), "w").close()


def one(f):
    cxx = f["cxx"]
    src = os.path.join(D, "src", f["source"])
    obj = os.path.join(o.out, f["source"].replace("/", "__") + ".o")
    if o.arm or o.gcc:
        cc = (game_files.ARM_LINUX if o.arm else "") + ("g++" if cxx else "gcc")
    else:
        cc = "clang++" if cxx else "clang"
    cmd = [cc, *TARGET, *game_files.FLAGS, *(game_files.CXX_FLAGS if cxx else game_files.C_FLAGS), "-x", "c++" if cxx else "c"]
    if cxx:
        cmd += game_files.GCC_CXX_FLAGS if o.gcc or o.arm else ["-Wno-c++11-narrowing", "-Wno-writable-strings",
                                                       "-Wno-reserved-user-defined-literal", "-ferror-limit=0"]
    folders = game_files.include_folders(D, shim, f["hsd"])
    folders.insert(2 if f["hsd"] else 0, os.path.join(HERE, "shim"))
    cmd += ["-I" + d for d in folders]
    for h in game_files.forced_headers():
        cmd += ["-include", h]
    cmd += game_files.ONE_FILE.get(f["source"], [])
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
    for line in subprocess.run(["nm", obj] if o.gcc or o.arm else ["llvm-nm", obj], capture_output=True, text=True).stdout.splitlines():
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
