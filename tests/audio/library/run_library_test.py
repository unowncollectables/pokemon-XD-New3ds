#!/usr/bin/env python3
"""Build and run the test of the game's own sound library on the port's mixer.

    run_library_test.py WORK_FOLDER FLAGS... -- LIBRARY_FILES...

The root CMakeLists.txt calls this with the library's files and flags, the same
ones a 3DS build gets. They come from a checkout of Pokemon-XD-Decomp outside
this repository and are only read. The program is a 32-bit one, because the
library keeps addresses in 32-bit numbers.
"""
import os, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
SYSTEM = os.path.join(HERE, "..", "..", "system")
sys.path.insert(0, SYSTEM)
import run_tests  # noqa: E402

AUDIO = os.path.join(run_tests.LAYER, "audio")
work = sys.argv[1]
cut = sys.argv.index("--")
flags, library = sys.argv[2:cut], sys.argv[cut + 1:]
shutil.rmtree(work, ignore_errors=True)
os.makedirs(work)

COMMON = ["-m32", "-O2", "-std=gnu11", "-DBARE32", "-ffreestanding", "-fno-pic", "-fno-stack-protector",
          "-fno-tree-loop-distribute-patterns", "-U_FORTIFY_SOURCE", "-msse2", "-mfpmath=sse",
          *run_tests.bare_headers(work)]
PORT = ["-Wall", "-Wextra", "-Werror", "-I" + os.path.join(run_tests.LAYER, "include")]
system_part = run_tests.layer() + [os.path.join(SYSTEM, f) for f in
                                   ("bare32.c", "bare32_main.c", "bare32_math.c", "fake_disc.c", "host_virtual.c",
                                    "stand_ins.c")]
mixer = [os.path.join(AUDIO, f) for f in ("xd_adpcm.c", "xd_wave.c", "xd_voice.c", "xd_sound.c")]
jobs = [(f, [*PORT, "-I" + SYSTEM]) for f in system_part]
jobs += [(f, [*PORT, "-I" + os.path.join(run_tests.LAYER, "compat")]) for f in mixer]
jobs += [(os.path.join(HERE, "..", "made_group.c"), [*PORT, "-I" + AUDIO])]
jobs += [(f, [*flags, "-w"]) for f in library]
jobs += [(os.path.join(AUDIO, "xd_musyx.c"), [*flags, "-Wall", "-Wextra", "-Werror"])]
jobs += [(os.path.join(HERE, "test_library.c"),
          [*flags, "-Wall", "-Wextra", "-Werror", "-I" + SYSTEM, "-I" + os.path.join(HERE, "..")])]


def one(job):
    src, extra = job
    obj = os.path.join(work, os.path.basename(src) + ".o")
    r = subprocess.run(["gcc", *COMMON, *extra, "-c", src, "-o", obj], capture_output=True, text=True)
    if r.returncode or r.stderr:
        print(r.stderr[:3000])
    return obj if r.returncode == 0 else None


with ThreadPoolExecutor() as ex:
    objects = list(ex.map(one, jobs))
if None in objects or len(set(objects)) != len(objects):
    sys.exit("sound library: does not compile")
exe = os.path.join(work, "test_library")
r = subprocess.run(["gcc", "-m32", "-static", "-nostdlib", "-no-pie", *objects, "-o", exe], capture_output=True, text=True)
if r.returncode:
    sys.exit(r.stderr[-3000:])
sys.exit(1 if run_tests.run_all("sound library", exe) else 0)
