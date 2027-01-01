#!/usr/bin/env python3
"""Build the 3DS program with a general ARM compiler, as far as that goes.

    check_program.py BUILD_FOLDER [DECOMP]

Runs the 3DS half of the root CMakeLists.txt with toolchain.cmake beside this
file. Every file of the port and its test programs has to compile, without a function that takes more than
2 KB of stack, and with DECOMP every file of the game, and each program has to link but for names that libctru or citro3d declares.
A name that is there twice is an error too: on a 3DS it would be one as well.
LIBCTRU and CITRO3D in the environment are the include folders of those two.

This is not a build with devkitARM, and nothing is run.
"""
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
build = os.path.abspath(sys.argv[1])
decomp = sys.argv[2] if len(sys.argv) > 2 else ""

declared = set()
for folder in (os.environ["LIBCTRU"], os.environ["CITRO3D"]):
    for at, _, names in os.walk(folder):
        for name in names:
            with open(os.path.join(at, name), encoding="utf-8", errors="replace") as f:
                declared |= set(re.findall(r"\b(\w+)\s*[(;\[]", f.read()))
if "C3D_Init" not in declared or "gfxInitDefault" not in declared:
    sys.exit("LIBCTRU and CITRO3D must be the include folders of libctru and citro3d")

subprocess.check_call(["cmake", "-S", ROOT, "-B", build, "-DCMAKE_BUILD_TYPE=Release", "-DXD_DECOMP=" + decomp,
                       "-DCMAKE_TOOLCHAIN_FILE=" + os.path.join(HERE, "toolchain.cmake")], stdout=subprocess.DEVNULL)
# All of it but the programs has to come out without an error.
programs = ["material_setups", "graphics_test"] + (["pokemon_xd"] if decomp else [])
libraries = ["xd_graphics", "xd_movies", "xd_tables"] + (["xd_sound_library", "xd_gx_library", "xd_game"] if decomp else [])
jobs = ["--parallel", str(os.cpu_count() or 1)]
built = subprocess.run(["cmake", "--build", build, *jobs, "--clean-first", "--target", *libraries, "xd_port", "xd_system"],
                       capture_output=True, text=True, env=dict(os.environ, LC_ALL="C"))
if built.returncode:
    sys.exit((built.stdout + built.stderr)[-3000:])
# Functions that take more than 2 KB of stack: the root CMakeLists.txt has the compiler tell.
big = [line for line in built.stderr.splitlines() if "frame size" in line]
bad = 0
for program in programs:
    r = subprocess.run(["cmake", "--build", build, *jobs, "--target", program], capture_output=True, text=True,
                       env=dict(os.environ, LC_ALL="C"))
    text = r.stdout + r.stderr
    big += [line for line in text.splitlines() if "frame size" in line]
    missing = set(re.findall(r"undefined reference to `([^']+)'", text))
    ours = sorted(missing - declared)
    twice = sorted(set(re.findall(r"multiple definition of `([^']+)'", text)))
    others = [e for e in re.findall(r"error: (.*)", text) if "ld returned" not in e]
    print(f"{program}: {len(missing)} names left for libctru and citro3d" if missing else f"{program}: {text[-2000:]}")
    if not missing or ours or twice or others or "C3D_Init" not in missing:
        bad = 1
        print("  missing:", ", ".join(ours) or "none")
        print("  there twice:", ", ".join(twice) or "none")
        print("  errors:", "; ".join(others) or "none")
print("\n".join(sorted(set(big))) or "no function of the port or its test programs takes more than 2 KB of stack")
sys.exit(1 if big else bad)
