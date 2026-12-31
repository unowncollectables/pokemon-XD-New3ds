#!/bin/sh
# Compiles the game's material compiler, unmodified, from an external checkout.
# usage: XD_DECOMP=/path/to/Pokemon-XD-Decomp build_game_objs.sh OUT_DIR
# Needs clang. Nothing from the checkout is written anywhere but OUT_DIR.
set -eu
: "${XD_DECOMP:?set XD_DECOMP to a checkout of Pokemon-XD-Decomp}"
out=$1
here=$(cd "$(dirname "$0")" && pwd)
gx=$here/../../../platform/n3ds/gx
base=$XD_DECOMP/src/game/maximum/GSAPI/baselib
mkdir -p "$out/overlay/dolphin"
# The game's 32-bit types are spelled "long", which is 64 bits on this host.
sed -e '/s32;/s/signed  *long/signed int/' -e '/u32;/s/unsigned  *long/unsigned int/' \
  "$XD_DECOMP/include/dolphin/types.h" > "$out/overlay/dolphin/types.h"
common="-O2 -g -w -fcommon -fms-extensions -fno-strict-aliasing -fwrapv -fsigned-char -fno-delete-null-pointer-checks -I$out/overlay"
cflags="-x c -std=gnu17 -Wno-int-conversion -Wno-incompatible-pointer-types -Wno-implicit-function-declaration $common -include $here/prelude.h -I$XD_DECOMP/include/hsd_ref -I$XD_DECOMP/include"
for f in texp texpopt texpdag tobj mobj tev; do
  extra=; [ $f = texpdag ] && extra="-fsanitize=bounds -fsanitize-trap=bounds"
  clang $cflags $extra -c "$base/$f.cpp" -o "$out/$f.o"
done
clang++ -std=c++20 $common -I"$XD_DECOMP/include" -c "$XD_DECOMP/src/game/pxdvs/GSAPI/GSmaterial/GSmaterial.cpp" -o "$out/gsmaterial.o"
clang $cflags -I"$gx" -I"$here" -c "$here/drive.c" -o "$out/drive.o"
python3 -I "$here/stubs.py" "$out/stubs.c" "$out"/texp.o "$out"/texpopt.o "$out"/texpdag.o "$out"/tobj.o "$out"/mobj.o "$out"/tev.o "$out"/gsmaterial.o "$out"/drive.o
clang -w -c "$out/stubs.c" -o "$out/stubs.o"
rm -f "$out/libgamemat.a"
ar rcs "$out/libgamemat.a" "$out"/texp.o "$out"/texpopt.o "$out"/texpdag.o "$out"/tobj.o "$out"/mobj.o "$out"/tev.o "$out"/gsmaterial.o "$out"/drive.o "$out"/stubs.o
