#!/usr/bin/env python3
"""Make a local checkout of the decomp draw from the 3DS's memory.

    tools/fix_drawing.py DECOMP            change the two files in place
    tools/fix_drawing.py DECOMP --check    only say whether every spot is found

The game puts the addresses of palettes and of copies of the screen into 21 bits
of a register, because the GameCube's memory needs no more. On the 3DS they are
larger. The registers have 3 more bits that nothing else uses; gx/render_screen.h,
textureAddress, reads all 24. tools/fix_gx.py does the same to the graphics library.

Running it twice does no harm; a spot that is no longer there is an error.
"""
import os
import re
import sys

FOLDER = "src/game/pxdvs/GSAPI/GSgfxM/"
FILES = ["gamecube.cpp", "layerState.cpp"]
# The registers' fields as the game's files describe them: 3 unused bits between the
# register's number and an address of 21.
REGISTERS = ["RegDest", "RegTlutLoad0"]


def widen(text, name):
    """The text with one register's address widened over the unused bits, and how often it was there."""
    field = r"\s*:\s*"
    old = re.compile(r"(struct " + name + r"\s*\{\s*)GC_BITS3(\([^{}]*?),\s*u32 pad" + field + r"3,(\s*u32 \w+)" + field + r"21\)")
    new = re.compile(r"struct " + name + r"\s*\{\s*GC_BITS2\([^{}]*?" + field + r"24\)")
    done = len(new.findall(text))
    return (text, done) if done else old.subn(r"\1GC_BITS2\2,\3 : 24)", text)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    root, check = sys.argv[1], "--check" in sys.argv
    files, lost = {}, []
    for name in FILES:
        with open(os.path.join(root, FOLDER, name), encoding="utf-8", newline="") as f:
            text = f.read()
        for register in REGISTERS:
            text, count = widen(text, register)
            if count != 1:
                lost.append(f"{name}: {register} with its unused bits was found {count} times")
        files[name] = text
    if lost:
        print("\n".join(lost))
        return 1
    if not check:
        for name, text in files.items():
            with open(os.path.join(root, FOLDER, name), "w", encoding="utf-8", newline="") as f:
                f.write(text)
    print(f"{len(FILES) * len(REGISTERS)} spots in {len(files)} files")
    return 0


if __name__ == "__main__":
    sys.exit(main())
