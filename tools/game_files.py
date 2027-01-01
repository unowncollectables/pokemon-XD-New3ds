#!/usr/bin/env python3
"""Get the game's own source files ready for the port's compiler.

    tools/game_files.py DECOMP OUT

  DECOMP   the player's checkout of the decompilation; only read
  OUT      a folder in the build folder; gets
           src, include      changed copies of the parts that are needed (the
                             four fix_*.py tools for the game's files run on them)
           headers           one header made from the checkout's own
           game-files.cmake  the files to compile and the flags they need

Nothing of it belongs into this repository. A file that comes out the same as
before keeps its time, so that a second build has little to do.
"""
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
PORT = os.path.join(HERE, "..", "platform", "n3ds")
FIXES = ("fix_32bit.py", "fix_unaligned.py", "fix_movies.py", "fix_drawing.py", "fix_startup.py")
PARTS = ("src/game", "include")
DEBUG_HEADER = "sysdolphin/baselib/debug.h"

# Left out: PowerPC assembly, the assembly movie decoder and the movie drawing
# (platform/n3ds/movie has ours), the replacement of operator new (the C++
# library's is used), and an unused import table.
SKIP = re.compile(r"/THPDec\.cpp$|/THPAudio\.cpp$|/THPDraw\.cpp$|/memOverride\.cpp$|/dsp_import\.c$")

# What every compiler of the GCC kind has to be told about these files.
FLAGS = ["-w", "-O2", "-fno-builtin", "-fms-extensions", "-fno-strict-aliasing", "-fwrapv",
         "-fno-delete-null-pointer-checks", "-fsigned-char", "-fno-exceptions", "-ffp-contract=off",
         "-ffunction-sections", "-fno-short-enums", "-DXD_PORT=1", "-DTARGET_PC=1", "-D_UINTPTR_T_DEFINED",
         # The C library has two functions of these names, and uses them itself.
         "-D__assert=xd_game_assert", "-D__fpclassifyf=xd_game_fpclassifyf"]
# Newer versions of GCC stop at old habits of C that older ones only warned about.
OLD_C_FLAGS = ["-Wno-incompatible-pointer-types", "-Wno-int-conversion", "-Wno-implicit-function-declaration"]
C_FLAGS = ["-std=gnu11", "-Dstatic_assert=_Static_assert", *OLD_C_FLAGS]
CXX_FLAGS = ["-std=gnu++20", "-Wno-register", "-Wno-narrowing"]
GCC_CXX_FLAGS = ["-fpermissive", "-fno-threadsafe-statics"]
ONE_FILE = {
    "game/main.cpp": ["-Dmain=xd_game_main"],  # the 3DS program has a main of its own
    # Its own two of the vertex calls; under their real names they would be there twice.
    "game/pxdvs/GSAPI/GSgfxM/layerEffect.cpp": ["-DGXPosition3f32=xd_effect_position", "-DGXColor4u8=xd_effect_color"],
}
# The 3DS's processor, and the compiler for the tests that run its code in qemu-arm.
ARM11 = ["-marm", "-march=armv6k", "-mtune=mpcore", "-mfloat-abi=hard", "-mfpu=vfpv2"]
ARM_LINUX = "arm-linux-gnueabihf-"
FORCED = ["xd_ptr32.h", "xd_compat.h", "xd_gx.h"]


def game_files(root):
    """The decomp's configure.py has a line for each source file. Some .cpp files
    are really C there, and some need the older graphics library's headers."""
    files = []
    for line in open(os.path.join(root, "configure.py"), encoding="utf-8"):
        m = re.search(r'"(game/[\w/.]+\.(c|cpp))"', line)
        if m and not SKIP.search(m[1]):
            files.append({"source": m[1], "cxx": m[2] == "cpp" and '"-lang=c"' not in line, "hsd": "include/hsd_ref" in line})
    if not files:
        sys.exit("game_files: the checkout's configure.py lists no game files in a form this script knows")
    return files


def link_order(files):
    """As the 3DS program has them (the root CMakeLists.txt). It decides which variables are neighbours."""
    return sorted(files, key=lambda f: (f["hsd"], f["cxx"]))


def include_folders(root, headers, hsd):
    """In the order in which they are searched: ours stand before the console's."""
    ours = [os.path.join(PORT, "include"), os.path.join(PORT, "movie"), os.path.join(root, "include")]
    return ([headers, os.path.join(root, "include", "hsd_ref")] if hsd else []) + ours


def forced_headers():
    return [os.path.join(PORT, "include", h) for h in FORCED]


def make_header(root, headers):
    """The C++ files define these functions without the mark that they never return."""
    with open(os.path.join(root, "include/hsd_ref", DEBUG_HEADER), encoding="utf-8") as f:
        text = f.read().replace("ATTRIBUTE_NORETURN ", "")
    path = os.path.join(headers, DEBUG_HEADER)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def changed_copy(decomp, out):
    """Copies what is needed, with plain line ends, and runs the fix tools on it."""
    for part in PARTS:
        base = os.path.join(decomp, part)
        if not os.path.isdir(base):
            sys.exit(f"game_files: {base} is not there; is this a checkout of the decompilation?")
        for folder, _, names in os.walk(base):
            to = os.path.join(out, os.path.relpath(folder, decomp))
            os.makedirs(to, exist_ok=True)
            for name in names:
                with open(os.path.join(folder, name), "rb") as f:
                    data = f.read()
                with open(os.path.join(to, name), "wb") as f:
                    f.write(data.replace(b"\r\n", b"\n"))
    shutil.copyfile(os.path.join(decomp, "configure.py"), os.path.join(out, "configure.py"))
    for fix in FIXES:
        subprocess.check_call([sys.executable, os.path.join(HERE, fix), out])


def all_files(root):
    return {os.path.relpath(os.path.join(d, n), root) for d, _, names in os.walk(root) for n in names}


def replace_changed(new, out):
    """Makes `out` the same as `new`, leaving alone what already is."""
    fresh = all_files(new)
    for name in (all_files(out) - fresh if os.path.isdir(out) else ()):
        os.remove(os.path.join(out, name))
    for name in fresh:
        a, b = os.path.join(new, name), os.path.join(out, name)
        with open(a, "rb") as f:
            data = f.read()
        if os.path.exists(b):
            with open(b, "rb") as f:
                if f.read() == data:
                    continue
        os.makedirs(os.path.dirname(b), exist_ok=True)
        with open(b, "wb") as f:
            f.write(data)
    shutil.rmtree(new)


def cmake_list(files):
    def lines(name, values):
        return f"set({name}\n" + "".join(f"  {v}\n" for v in values) + ")\n"

    kinds = {"XD_GAME_CXX_FILES": lambda f: f["cxx"], "XD_GAME_C_FILES": lambda f: not f["cxx"],
             "XD_GAME_HSD_FILES": lambda f: f["hsd"]}
    text = "# Made by tools/game_files.py. Paths of files begin at src.\n"
    for name, wanted in kinds.items():
        text += lines(name, [f["source"] for f in files if wanted(f)])
    text += lines("XD_GAME_FLAGS", FLAGS) + lines("XD_GAME_C_FLAGS", C_FLAGS)
    text += lines("XD_GAME_CXX_FLAGS", CXX_FLAGS + GCC_CXX_FLAGS) + lines("XD_GAME_FORCED_HEADERS", FORCED)
    text += lines("XD_GAME_ONE_FILE", ONE_FILE)
    for i, flags in enumerate(ONE_FILE.values()):
        text += lines(f"XD_GAME_ONE_FILE_{i}", flags)
    return text


def check(files):
    lost = set(ONE_FILE) - {f["source"] for f in files}
    if lost:
        sys.exit("game_files: the checkout doesn't list " + ", ".join(sorted(lost)))


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    decomp, out = (os.path.abspath(a) for a in sys.argv[1:])
    new = out + "-new"
    shutil.rmtree(new, ignore_errors=True)
    changed_copy(decomp, new)
    make_header(new, os.path.join(new, "headers"))
    files = game_files(new)
    check(files)
    with open(os.path.join(new, "game-files.cmake"), "w", encoding="utf-8", newline="\n") as f:
        f.write(cmake_list(files))
    replace_changed(new, out)
    print(f"{len(files)} game files are ready")


if __name__ == "__main__":
    main()
