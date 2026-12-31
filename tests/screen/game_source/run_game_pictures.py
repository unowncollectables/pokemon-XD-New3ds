#!/usr/bin/env python3
"""Let the game's own drawing code make pictures on the simulated 3DS.

    run_game_pictures.py --work DIR --decomp DIR --shader graphics.v.pica [--arm]

DIR after --work is the folder with the game files that system/game_source/run_game_tests.py has
compiled. They become one 32-bit x86 program together with the game's graphics library (its
source in the checkout, changed by tools/fix_gx.py), the port's graphics, movie, math and
system parts, and the simulated 3DS. Names of parts that are not in it stop the program when
they are called. The scene is made up; there is no disc and no game data.

It needs a compiler that can make 32-bit programs with its usual libraries (on Debian or
Ubuntu: g++-multilib). Without one it says so and ends with 77, which CTest shows as skipped.
"""
import argparse, glob, os, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", "..", ".."))
LAYER = os.path.join(ROOT, "platform", "n3ds")
TESTS = os.path.join(ROOT, "tests")

ap = argparse.ArgumentParser()
for a in ("--work", "--decomp", "--shader"):
    ap.add_argument(a, required=True)
ap.add_argument("--arm", action="store_true")
o = ap.parse_args()
sys.path.insert(0, os.path.join(ROOT, "tools"))
import game_files  # noqa: E402

out = os.path.abspath(os.path.join(o.work, "pictures-test" + ("-arm" if o.arm else "")))
KIND, BEFORE, RUN = (game_files.ARM11, game_files.ARM_LINUX, ["qemu-arm"]) if o.arm else (
    ["-m32", "-idirafter", "/usr/include/x86_64-linux-gnu"], "", [])  # Ubuntu's ARM compilers push out g++-multilib's headers
GXX, GCC = BEFORE + "g++", BEFORE + "gcc"
os.makedirs(out, exist_ok=True)

probe = os.path.join(out, "probe.cpp")
open(probe, "w").write("#include <vector>\nint main() { return int(std::vector<int>().size()); }\n")
if subprocess.run([GXX, *KIND, probe, "-o", probe + ".out"], capture_output=True).returncode:
    print("This compiler has no 32-bit libraries (g++-multilib), so the test can't run.")
    sys.exit(77)

library = os.path.join(out, "library")
subprocess.check_call([sys.executable, os.path.join(ROOT, "tools", "fix_gx.py"), o.decomp, library])

PLAIN = [*KIND, "-O2", "-g1", "-fno-pie"]
LIB = os.path.join(LAYER, "gx", "library")
IN = lambda *d: ["-I" + x for x in d]
OURS = IN(*(os.path.join(LAYER, d) for d in ("include", "gx", "compat", "movie", "audio")),
          *(os.path.join(TESTS, d) for d in ("system", "mock3ds", "geo", "textures", "materials", "screen")))
GAME = ["-w", "-fpermissive", "-fms-extensions", "-fno-strict-aliasing", "-fwrapv", "-std=gnu++20", "-fno-exceptions",
        "-DXD_PORT=1", "-DTARGET_PC=1", "-D_UINTPTR_T_DEFINED",
        *IN(os.path.join(LAYER, "include"), os.path.join(o.work, "changed-source", "include")),
        *(x for h in ("xd_ptr32.h", "xd_compat.h", "xd_gx.h") for x in ("-include", os.path.join(LAYER, "include", h)))]

only_3ds = {"gfx_ctr.cpp", "xd_out_ndsp.c", "xd_movie_core2.c", "xd_movie_y2r.c", "main_ctr.c", "xd_host_ctr.c", "xd_musyx.c"}
jobs = []
for part in ("ar", "audio", "card", "compat", "dvd", "gx", "hooks", "movie", "os", "pad", "si", "tables", "vi"):
    for f in sorted(os.listdir(os.path.join(LAYER, part))):
        if f.endswith((".c", ".cpp", ".S")) and f not in only_3ds:
            jobs.append((os.path.join(LAYER, part, f), OURS))
for f in ("system/host_virtual.c", "system/fake_disc.c", "geo/pica_sim.cpp", "screen/chip.cpp", "textures/gen_images.cpp",
          "screen/game_source/game_pictures.cpp"):
    jobs.append((os.path.join(TESTS, f), OURS))
jobs.append((os.path.join(HERE, "game_scene.cpp"), GAME))
for f in sorted(glob.glob(os.path.join(library, "*.c"))):
    jobs.append((f, ["-w", "-fno-strict-aliasing", "-fwrapv", *IN(LIB, os.path.join(LAYER, "include"), os.path.join(o.decomp, "include")),
                     "-include", os.path.join(LIB, "xd_gx_library.h")]))


def compiled(job):
    src, flags = job
    obj = os.path.join(out, os.path.basename(src) + ".o")
    kind = [GXX, "-fno-rtti", *([] if flags is GAME else ["-std=c++17"])] if src.endswith(".cpp") else [GCC, *([] if src.endswith(".S") else ["-std=gnu11"])]
    r = subprocess.run([*kind, *PLAIN, *flags, "-c", src, "-o", obj], capture_output=True, text=True)
    if r.returncode:
        sys.exit(r.stderr[:3000])
    return obj


with ThreadPoolExecutor() as ex:
    ours = list(ex.map(compiled, jobs))
objects = os.path.join(o.work, "objects")
if o.arm:
    objects = os.path.join(out, "objects")
    subprocess.check_call([sys.executable, os.path.join(TESTS, "system", "game_source", "compile_game.py"), "--arm",
                           "--decomp", os.path.join(o.work, "changed-source"), "--out", objects, "--", "-fno-pic", "-g1"])
game = sorted(glob.glob(os.path.join(objects, "*.o")))
if not game:
    sys.exit(f"{o.work} holds no compiled game files; run_game_tests.py --decomp makes them")

exe = os.path.join(out, "game_pictures")
stubs = os.path.join(out, "stubs.s")


def link(*more):
    # Ours come first: where a name is there twice, the first one is taken.
    return subprocess.run([GXX, *KIND, "-static", "-no-pie", "-Wl,--allow-multiple-definition", "-Wl,--wrap=xd_host_wait",
                           "-Wl,--no-demangle", "-Wl,--no-warn-search-mismatch", *ours, *game, *more, "-lm", "-o", exe],
                          capture_output=True, text=True, env={**os.environ, "LC_ALL": "C"})


r = link()
lost = sorted(set(re.findall(r"undefined reference to `([^']+)'", r.stderr)))
with open(stubs, "w") as f:
    for i, n in enumerate(lost):
        call = f"ldr r0, =n{i}\n bl t_not_ours\n .ltorg" if o.arm else f"pushl $n{i}\n call t_not_ours"
        f.write(f'.section .rodata\nn{i}: .asciz "{n}"\n.text\n.balign 4\n.globl "{n}"\n"{n}": {call}\n')
    f.write('.section .note.GNU-stack,"",%progbits\n')
subprocess.check_call([GCC, *KIND, "-c", stubs, "-o", stubs + ".o"])
r = link(stubs + ".o")
if r.returncode:
    sys.exit(r.stderr[-3000:])
print(f"{len(game)} game files linked, {len(lost)} names of other parts stop when called")
sys.stdout.flush()
sys.exit(subprocess.run([*RUN, exe, o.shader], cwd=out).returncode)
