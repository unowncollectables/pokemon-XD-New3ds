#!/usr/bin/env python3
"""Make copies of the console's graphics library that write into the port's pipe.

    tools/fix_gx.py DECOMP OUT          write the changed copies into the folder OUT
    tools/fix_gx.py DECOMP OUT --list   and print their names, one a line

Most of that library only turns calls into commands for the graphics chip, and
those are what the port reads. Its source is in the player's own checkout of the
decompilation (DECOMP) and stays there: the copies are written to the build
folder, never into this repository. What talks to the chip itself is taken out
here and supplied by platform/n3ds/gx/gx_fifo.cpp.

A spot that is not where it should be is an error.
"""
import os
import re
import sys

FROM = "src/dolphin/gx"
FILES = ["GXAttr", "GXBump", "GXDisplayList", "GXDraw", "GXFrameBuf", "GXGeometry", "GXInit", "GXLight", "GXMisc",
         "GXPerf", "GXPixel", "GXStubs", "GXTev", "GXTexture", "GXTransform"]

# Functions that are taken out: for the chip, the processor's own registers, or
# written in PowerPC assembly. The port has its own under the same names.
OUT_OF = {
    "GXInit": ["IsWriteGatherBufferEmpty", "EnableWriteGatherPipe", "DisableWriteGatherPipe"],
    "GXMisc": ["GXResetWriteGatherPipe", "__GXAbortWait", "__GXAbortWaitPECopyDone", "__GXAbort", "GXReadDrawSync",
               "GXSetDrawDone", "GXWaitDrawDone", "GXDrawDone", "GXPeekARGB", "GXPokeARGB", "GXPeekZ", "GXPokeZ",
               "GXSetDrawSyncCallback", "GXTokenInterruptHandler", "GXSetDrawDoneCallback", "GXFinishInterruptHandler",
               "__GXPEInit"],
    "GXLight": ["PushLight"],
    "GXTransform": ["WriteProjPS", "Copy6Floats", "WriteMTXPS4x3", "WriteMTXPS3x3from3x4", "WriteMTXPS3x3", "WriteMTXPS4x2"],
}

# (file, text there now, new text, how often). Colours are read as one number
# there, with red in the highest byte; that holds on the console only.
SPOTS = [
    ("GXLight", "*(u32*)&obj->Color = *(u32*)&color;", "obj->Color = xd_color32(&color);", 1),
    ("GXLight", "*(u32*)color = *(u32*)&obj->Color;", "xd_color_from32(color, obj->Color);", 1),
    ("GXPixel", "rgba = *(u32*)&color;", "rgba = xd_color32(&color);", 2),
    ("GXTev", "rgba = *(u32*)&color;", "rgba = xd_color32(&color);", 2),
    ("GXTev", "sRG = *(u32*)&color;", "sRG = xd_pair32(&color.r);", 1),
    ("GXTev", "sBA = *((u32*)&color + 1);", "sBA = xd_pair32(&color.b);", 1),
    ("GXTransform", "&GXWGFifo.f32", "0", 5),
    # An address had 26 bits on the console, of which 21 are kept; the 3DS's have more,
    # and the registers have room for 24 (textureAddress in render_screen.h).
    ("GXTexture", "t->image3, 21, 0, imageBase)", "t->image3, 24, 0, imageBase & 0xFFFFFF)", 2),
    ("GXTexture", "t->loadTlut0, 21, 0, ((u32)lut & 0x3FFFFFFF) >> 5)", "t->loadTlut0, 24, 0, ((u32)lut >> 5) & 0xFFFFFF)", 1),
    ("GXTexture", "(GET_REG_FIELD(t->image3, 21, 0) << 5)", "xd_texture_address(GET_REG_FIELD(t->image3, 24, 0))", 2),
    ("GXTexture", "(GET_REG_FIELD(t->loadTlut0, 21, 0) << 5)", "xd_texture_address(GET_REG_FIELD(t->loadTlut0, 24, 0))", 2),
    ("GXFrameBuf", "reg, 21, 0, phyAddr >> 5)", "reg, 24, 0, (phyAddr >> 5) & 0xFFFFFF)", 2),
    # Sets one bit of a register and drops the result unless the compiler is the console's own.
    ("GXGeometry", "__rlwimi(hwMode, mode, 1, 30, 30);", "hwMode = (GXCullMode)__rlwimi(hwMode, mode, 1, 30, 30);", 1),
]


def fail(text):
    sys.exit("fix_gx: " + text)


def without(text, name, where):
    """The text without the definition of one function."""
    found = list(re.finditer(r"^(?:[A-Za-z_][\w ]*[ *]+)?" + re.escape(name) + r"\s*\([^;{}]*\)\s*\{", text, re.M))
    if len(found) != 1:
        fail(f"{where}.c: {name} was found {len(found)} times")
    at, depth = found[0].end(), 1
    while depth:
        depth += {"{": 1, "}": -1}.get(text[at], 0)
        at += 1
    return text[:found[0].start()] + text[at:]


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    root, out = sys.argv[1], sys.argv[2]
    os.makedirs(out, exist_ok=True)

    def read(name):
        path = os.path.join(root, FROM, name)
        if not os.path.exists(path):
            fail(path + " is not there")
        return open(path, encoding="utf-8", errors="surrogateescape", newline="").read().replace("\r\n", "\n")

    def write(name, text):
        path = os.path.join(out, name)
        if not os.path.exists(path) or open(path, encoding="utf-8", errors="surrogateescape", newline="").read() != text:
            open(path, "w", encoding="utf-8", errors="surrogateescape", newline="").write(text)

    texts = {f: read(f + ".c") for f in FILES}
    for f, names in OUT_OF.items():
        for name in names:
            texts[f] = without(texts[f], name, f)
    for f, old, new, count in SPOTS:
        if texts[f].count(old) != count:
            fail(f"{f}.c: {old!r} was found {texts[f].count(old)} times, not {count}")
        texts[f] = texts[f].replace(old, new)
    for f, text in texts.items():
        if re.search(r"\basm\b\s*(\{|[a-z])", text):
            fail(f"{f}.c still has assembly")
        write(f + ".c", text)
    # The macros that store into the pipe, given new meanings after their definitions.
    header = read("__gx.h")
    for macro in ("GX_WRITE_U8", "GX_WRITE_U16", "GX_WRITE_U32", "GX_WRITE_F32"):
        if f"#define {macro}(" not in header:
            fail("__gx.h has no " + macro)
    write("__gx.h", header + "\n#undef GX_WRITE_U8\n#undef GX_WRITE_U16\n#undef GX_WRITE_U32\n#undef GX_WRITE_F32\n"
          "#define GX_WRITE_U8(v) xd_put8((u8)(v))\n#define GX_WRITE_U16(v) xd_put16((u16)(v))\n"
          "#define GX_WRITE_U32(v) xd_put32((u32)(v))\n#define GX_WRITE_F32(v) xd_putf((f32)(v))\n")
    if "--list" in sys.argv:
        for f in FILES:
            print(os.path.join(out, f + ".c"))


if __name__ == "__main__":
    main()
