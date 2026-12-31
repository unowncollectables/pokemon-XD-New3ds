#!/usr/bin/env python3
"""Run parts of the game's own code on this system layer, in a 32-bit process.

    run_game_tests.py --decomp DIR --gx DIR --work DIR [--align]

DIR after --decomp is a checkout of Pokemon-XD-Decomp outside this repository.
It is copied to the work folder, and tools/fix_32bit.py and fix_unaligned.py run
on the copy. All of the game's portable files are compiled and linked into one
x86 test program together with the layer. Everything that belongs to other parts
of the port (graphics, sound, matrix math) is linked as a function that stops
with its own name, so a test can only pass on code that really ran. No disc, no
game data: the tests bring their own made-up files.

What it shows: the game's thread, file, controller and save code work with this
layer when pointers have 4 bytes. What it does not: anything about ARM or a 3DS.
"""
import argparse, glob, os, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
TESTS = os.path.dirname(HERE)
sys.path.insert(0, TESTS)
import run_tests  # noqa: E402

ap = argparse.ArgumentParser()
for a in ("--decomp", "--gx", "--work"):
    ap.add_argument(a, required=True)
ap.add_argument("--align", action="store_true", help="also list reads and writes at unaligned addresses")
o = ap.parse_args()
TOOLS = os.path.join(TESTS, "..", "..", "tools")
shutil.rmtree(o.work, ignore_errors=True)
os.makedirs(o.work)
copy = os.path.join(o.work, "changed-source")
for part in ("src/game", "include"):
    shutil.copytree(os.path.join(o.decomp, part), os.path.join(copy, part))
shutil.copy(os.path.join(o.decomp, "configure.py"), copy)
for fix in ("fix_32bit.py", "fix_unaligned.py"):
    subprocess.check_call([sys.executable, os.path.join(TOOLS, fix), copy])
objs = os.path.join(o.work, "objects")
FLAGS = ["-m32", "-O2", "-DBARE32", "-fno-pic", "-fno-stack-protector", "-fno-tree-loop-distribute-patterns",
         "-U_FORTIFY_SOURCE", "-g0"]
subprocess.check_call([sys.executable, os.path.join(HERE, "compile_game.py"), "--decomp", copy, "--gx", o.gx,
                       "--out", objs, "--gcc", "--", "-fno-pic", "-fno-stack-protector", "-fno-threadsafe-statics",
                       *(["-fsanitize=alignment"] if o.align else [])])

out = os.path.join(o.work, "test")
os.makedirs(out, exist_ok=True)
ours = run_tests.layer() + [os.path.join(TESTS, f) for f in ("bare32.c", "bare32_main.c", "fake_disc.c", "host_virtual.c")]
ours += sorted(glob.glob(os.path.join(HERE, "*.c*")))


GCC = subprocess.check_output(["gcc", "-dumpversion"], text=True).strip().split(".")[0]


def one(src):
    obj = os.path.join(out, os.path.basename(src) + ".o")
    cxx = src.endswith(".cpp")
    r = subprocess.run(["g++" if cxx else "gcc", "-std=gnu++20" if cxx else "-std=gnu11", "-Wall", *FLAGS,
                        *([] if cxx else ["-ffreestanding"]), *(["-fno-exceptions", "-fno-rtti", "-isystem", "/usr/include/x86_64-linux-gnu/c++/" + GCC] if cxx else []),
                        *run_tests.bare_headers(o.work), "-I" + os.path.join(run_tests.LAYER, "include"), "-I" + TESTS,
                        "-c", src, "-o", obj], capture_output=True, text=True)
    if r.returncode:
        sys.exit(r.stderr[:3000])
    return obj


with ThreadPoolExecutor() as ex:
    ours = list(ex.map(one, ours))
game = sorted(glob.glob(objs + "/*.o"))


def names(files):
    have, want = set(), set()
    for line in subprocess.run(["nm", *files], capture_output=True, text=True).stdout.splitlines():
        t = line.split()
        if len(t) >= 2 and t[-2] in "Uw":
            want.add(t[-1])
        elif len(t) >= 2 and len(t[-2]) == 1 and t[-2] not in "UwaN" and (t[-2].isupper() or t[-2] in "vu"):
            have.add(t[-1])
    return have, want


h1, w1 = names(ours)
h2, w2 = names(game)
lost = sorted((w1 | w2) - h1 - h2 - {"_GLOBAL_OFFSET_TABLE_", "__init_array_start", "__init_array_end", "xd_dol_map", "xd_dol_map_count"})
open(os.path.join(o.work, "other_parts.txt"), "w").write("\n".join(lost) + "\n")
stub = os.path.join(out, "stubs.s")
with open(stub, "w") as f:
    for i, n in enumerate(lost):
        f.write(f'.section .rodata\nn{i}: .asciz "{n}"\n.text\n.globl "{n}"\n"{n}": pushl $n{i}\n call t_not_ours\n')
    f.write('.section .note.GNU-stack,"",@progbits\n')
subprocess.check_call(["gcc", "-m32", "-c", stub, "-o", stub + ".o"])
exe = os.path.join(out, "game_tests")
# Our own objects come first: where a test replaces a function of the game, the
# linker takes the first one it meets.
r = subprocess.run(["gcc", "-m32", "-static", "-nostdlib", "-no-pie", "-Wl,--allow-multiple-definition", *ours, *game,
                    stub + ".o", "-o", exe], capture_output=True, text=True)
if r.returncode:
    sys.exit(r.stderr[-3000:])
double = sorted(h1 & h2)
print(f"{len(game)} game files linked, {len(lost)} names of other parts stop when called")
print("replaced by the tests:", ", ".join(double))
sys.stdout.flush()
failed = run_tests.run_all("game", exe)
if o.align:
    seen = set()
    for t in subprocess.run([exe], capture_output=True, text=True).stdout.split():
        r = subprocess.run([exe, t], capture_output=True, text=True, timeout=30)
        seen |= {x.split("/src/")[-1] for x in (r.stdout + r.stderr).splitlines() if x.startswith("unaligned: ")}
    print(f"{len(seen)} places in the game used an unaligned address:")
    print("\n".join("  " + x for x in sorted(seen)))
sys.exit(1 if failed else 0)
