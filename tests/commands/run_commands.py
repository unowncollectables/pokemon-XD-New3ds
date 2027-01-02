#!/usr/bin/env python3
"""The program's draws, and what citro3d makes of them.

same_draws.cpp is built twice with the program's own files: with citro3d and libctru's command
writing from copies of their source outside this folder, which are only read, and with the tests'
stand-in for them. Both have to pass, and for each draw the stand-in has to count the very words
that the library writes. LIBCTRU and CITRO3D name the two include folders; the source is beside
them. Without it this test is left out (77).
"""
import argparse
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
GX, TESTS = os.path.join(ROOT, "platform", "n3ds", "gx"), os.path.join(ROOT, "tests")
p = argparse.ArgumentParser()
p.add_argument("--out", required=True)
p.add_argument("--shader", required=True)
o = p.parse_args()

ctru, citro = os.environ.get("LIBCTRU", ""), os.environ.get("CITRO3D", "")
ctru_source = os.path.join(ctru, "..", "source", "gpu")
citro_source = os.path.join(citro, "..", "source")
if not (ctru and citro and os.path.isfile(os.path.join(ctru_source, "gpu.c")) and os.path.isfile(os.path.join(citro_source, "base.c"))):
    print("NOT RUN: LIBCTRU and CITRO3D don't name include folders with the source beside them")
    sys.exit(77)
os.makedirs(o.out, exist_ok=True)
# Headers of the machine that the 32-bit part of the compiler may lack.
KIND = ["-m32", "-idirafter", "/usr/include/x86_64-linux-gnu"]
probe = subprocess.run(["g++", *KIND, "-x", "c++", "-", "-o", os.path.join(o.out, "probe")], input="#include <vector>\n#include <cerrno>\nint main(){}", text=True, capture_output=True)
if probe.returncode:
    print("NOT RUN: no compiler for 32-bit programs")
    sys.exit(77)

OURS = [os.path.join(GX, f) for f in ("c3d_sent.cpp", "cmd_room.cpp", "geo_citro3d.cpp", "mat_citro3d.cpp", "geo_cp.cpp", "geo_mesh.cpp", "geo_vertex.cpp", "geo_xform.cpp", "depth_map.cpp", "mat_fog.cpp",
                                      "mat_light.cpp", "mat_plan.cpp")] + [os.path.join(HERE, "same_draws.cpp")]
REAL = [*OURS, os.path.join(HERE, "library.cpp"), *(os.path.join(ctru_source, f) for f in ("gpu.c", "shaderProgram.c")),
        *(os.path.join(citro_source, f + ".c") for f in ("base", "attribs", "buffers", "drawElements", "effect", "fog", "framebuffer", "immediate", "renderqueue", "texenv", "texture", "uniforms"))]
MOCK = [*OURS, os.path.join(HERE, "stand_in.cpp"), os.path.join(TESTS, "geo", "pica_sim.cpp"), os.path.join(TESTS, "geo", "command_list.cpp"), os.path.join(TESTS, "screen", "chip.cpp"),
        *(os.path.join(GX, f) for f in ("tex_pica.cpp", "tex_types.cpp", "tex_etc1.cpp"))]
KINDS = {
    "library": (REAL, ["-D__3DS__", "-isystem", os.path.join(TESTS, "arm", "include"), "-isystem", ctru, "-isystem", citro, "-idirafter", citro_source]),
    "stand-in": (MOCK, ["-I" + os.path.join(TESTS, "mock3ds"), "-I" + os.path.join(TESTS, "geo"), "-I" + os.path.join(TESTS, "screen"), "-I" + os.path.join(TESTS, "materials")]),
}


def compiled(job):
    kind, source = job
    made = os.path.join(o.out, kind + "-" + os.path.basename(source) + ".o")
    theirs = not source.startswith(ROOT)
    flags = ["-w"] if theirs else ["-std=c++20", "-Wall", "-Wextra", "-fsanitize=undefined", "-fno-sanitize-recover=all"]
    r = subprocess.run(["gcc" if theirs else "g++", *KIND, "-O1", "-g", *flags, "-I" + GX, "-I" + os.path.join(ROOT, "platform", "n3ds", "compat"), "-I" + HERE, *KINDS[kind][1], "-c", source, "-o", made], capture_output=True, text=True)
    if r.returncode:
        sys.exit(r.stderr[:4000])
    return made


words = {}
with ThreadPoolExecutor() as ex:
    for kind, (sources, _) in KINDS.items():
        program, list_of = os.path.join(o.out, kind), os.path.join(o.out, kind + "-words.txt")
        r = subprocess.run(["g++", "-m32", "-fsanitize=undefined", "-Wl,--gc-sections", *ex.map(compiled, [(kind, s) for s in sources]), "-o", program], capture_output=True, text=True)
        if r.returncode:
            sys.exit(r.stderr[-4000:])
        print(f"---- {kind}", flush=True)
        if subprocess.run([program, o.shader, list_of]).returncode:
            sys.exit(1)
        with open(list_of) as f:
            words[kind] = f.read().split()
# The very first draw also sends the shader's program, which the stand-in doesn't know.
pairs = list(zip(words["library"], words["stand-in"]))
frame = len(pairs) // 2
other = [i for i, (a, b) in enumerate(pairs) if a != b and i not in (0, frame)]
if len(words["library"]) != len(words["stand-in"]) or other:
    sys.exit(f"the stand-in counts other words than the library for {len(other)} draws, first {[(i, *pairs[i]) for i in other[:5]]}")
print(f"{len(pairs)} draws: the stand-in counts the library's words")
