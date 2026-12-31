#!/bin/sh
# Compiles the game's own graphics library calls for colour stages, blending, fog
# and warps on this machine, from a checkout that stays outside this folder.
# gx_regs_test.cpp then checks that mat_regs reads back what they write.
# usage: XD_DECOMP=/path/to/Pokemon-XD-Decomp build.sh OUT_DIR      (needs clang)
set -eu
: "${XD_DECOMP:?set XD_DECOMP to a checkout of Pokemon-XD-Decomp}"
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1/inc/dolphin" "$1/gx"
out=$(cd "$1" && pwd)
sed -e '/s32;/s/signed  *long/signed int/' -e '/u32;/s/unsigned  *long/unsigned int/' \
  "$XD_DECOMP/include/dolphin/types.h" > "$out/inc/dolphin/types.h"
# Stores to the console's command pipe become calls to regs_put().
sed -E 's/GXWGFifo\.(u8|u16|u32|f32) = \((u8|u16|u32|f32)\)\((ub|us|ui|f)\);?/regs_put_\1(\3)/' \
  "$XD_DECOMP/src/dolphin/gx/__gx.h" > "$out/gx/__gx.h"
# The console compiler lets a rotate-and-insert standing alone change its first operand.
for f in GXTev GXPixel GXBump; do
  sed -E 's/^( *)(__rlwimi\(([^,]+),.*;)/\1\3 = \2/' "$XD_DECOMP/src/dolphin/gx/$f.c" > "$out/gx/$f.c"
  clang -x c -std=gnu17 -w -fms-extensions -fcommon -O1 -g -fno-strict-aliasing -fwrapv -include "$here/host.h" -I"$out/inc" -I"$out/gx" \
    -I"$XD_DECOMP/include" -c "$out/gx/$f.c" -o "$out/$f.o"
done
clang -x c -std=gnu17 -w -fms-extensions -fcommon -O1 -include "$here/host.h" -include string.h -I"$out/inc" -I"$out/gx" -I"$XD_DECOMP/include" -c "$here/game_side.c" -o "$out/game_side.o"
rm -f "$out/libgxregs.a"
ar rcs "$out/libgxregs.a" "$out/GXTev.o" "$out/GXPixel.o" "$out/GXBump.o" "$out/game_side.o"
