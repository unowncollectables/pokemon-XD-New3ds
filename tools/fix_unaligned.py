#!/usr/bin/env python3
"""Make a local checkout of the decomp read packed data safely on ARM11.

    tools/fix_unaligned.py DECOMP            change the files in place
    tools/fix_unaligned.py DECOMP --check    only say whether every spot is found

The GameCube's processor reads 2 and 4 byte values at any address. The 3DS does
that for single integers only: loads and stores of floats and of several
registers at once stop the program, and the compiler picks those by itself when
it believes an address is a multiple of 4. These spots tell it the truth.
docs/UNALIGNED.md explains each one. Run after tools/fix_32bit.py. Running it
twice does no harm; a spot that is no longer there is an error.
"""
import os, sys

GS = "src/game/pxdvs/GSAPI/"
MSG = GS + "GSmsg/GSmsg.cpp"
U16, U32 = "*(xd_u16_any*)", "*(xd_u32_any*)"
FLOOR = """{ /* xd n3ds: the state starts wherever the script's text ended */
            u32 xdSize = state.m_header->m_unkC;
            void* xdCopy = GSmemAlloc(xdSize);
            if (xdCopy == 0) OSPanic(__FILE__, __LINE__, "no memory for the saved floor state");
            memcpy(xdCopy, state.m_end, xdSize);
            m_modules->restorePopState(xdCopy, FLOOR_STATE_MODE_3, true);
        }"""

# (file, text there now, new text, how often)
SPOTS = [
    (MSG, "        cursor = (u16*)t->ip;\n        code = *cursor;", "        cursor = (u16*)t->ip;\n        code = *(xd_u16_any*)cursor;", 1),
    (MSG, "        code = *(u16*)p;", "        code = *(xd_u16_any*)p;", 1),
    (MSG, "        *(u16*)s = c;", "        *(xd_u16_any*)s = c;", 1),
    (MSG, "        *out = code;\n        out++;", "        *(xd_u16_any*)out = code;\n        out++;", 1),
    (MSG, "    *out = 0;\n    return dst;", "    *(xd_u16_any*)out = 0;\n    return dst;", 1),
    (GS + "GSparticle/peParticle.cpp", "*idx++ = 0xffff;", "*(xd_u16_any*)idx++ = 0xffff;", 4),
    *[(GS + "GSparticle/" + f, f"        idx[{i}] = 0xffff;", f"        ((xd_u16_any*)idx)[{i}] = 0xffff;", 1)
      for f in ("peDistortion.cpp", "peParticleStrip.cpp") for i in range(3)],
    (GS + "GSparticle/peParticleStrip.cpp", "            *idx = 0xffff;", "            *(xd_u16_any*)idx = 0xffff;", 1),
    ("src/game/pxdvs/app/memcard/memcard.cpp", '*(u32*)"GXX', U32 + '"GXX', 3),
    ("src/game/pxdvs/app/memcard/memcard.cpp", '*(u16*)"01"', U16 + '"01"', 3),
    ("src/game/pxdvs/app/floor/floorManager.cpp", "m_modules->restorePopState(state.m_end, FLOOR_STATE_MODE_3, false);", FLOOR, 1),
]


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    root, check = sys.argv[1], "--check" in sys.argv
    files, lost, count = {}, [], 0
    for name, old, new, times in SPOTS:
        t = files.setdefault(name, open(os.path.join(root, name), encoding="utf-8", newline="").read())
        count += times
        if t.count(new) == times and t.replace(new, "").count(old) == 0:
            continue
        if t.count(old) != times:
            lost.append((name, old, t.count(old)))
            continue
        files[name] = t.replace(old, new)
    for name, old, n in lost:
        print(f"found {n} times: {name}: {old.strip()}")
    if lost:
        return 1
    if not check:
        for name, t in files.items():
            open(os.path.join(root, name), "w", encoding="utf-8", newline="").write(t)
    print(f"{count} spots in {len(files)} files")
    return 0


if __name__ == "__main__":
    sys.exit(main())
