#!/bin/sh
# Compiles the game's own drawing source for this machine, from a checkout that
# stays outside this folder, and archives it for game_source_test.
# usage: XD_DECOMP=/path/to/Pokemon-XD-Decomp build.sh OUT_DIR      (needs clang)
set -eu
: "${XD_DECOMP:?set XD_DECOMP to a checkout of Pokemon-XD-Decomp}"
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1"
out=$(cd "$1" && pwd)
python3 -I "$here/prepare.py" overlay "$XD_DECOMP" "$out"
common="-w -O1 -g -fcommon -fms-extensions -fno-strict-aliasing -fwrapv -fsigned-char ${GAMEFLAGS:-} -I$out/inc -I$here"
c="clang -x c -std=gnu17 $common -Wno-int-conversion -Wno-incompatible-pointer-types -Wno-implicit-function-declaration -include $here/host.h"
base=$XD_DECOMP/src/game/maximum/GSAPI/baselib
gfx=$XD_DECOMP/src/game/pxdvs/GSAPI/GSgfxM
hsd="-I$XD_DECOMP/include/hsd_ref -I$XD_DECOMP/include"
objs=""
add() { objs="$objs $out/$1.o"; }
for f in GXDraw GXAttr GXGeometry GXTransform GXDisplayList; do
  $c -DGXBeginDisplayList=xdUnusedBegin -DGXEndDisplayList=xdUnusedEnd -I"$out/gx" -I"$XD_DECOMP/include" -c "$out/gx/$f.c" -o "$out/$f.o" & add $f
done
# game_side.c answers "is there a reflection texture?" in tobj.cpp's place.
for f in pobj displayfunc mtx_base tobj; do
  own=""; [ $f = tobj ] && own="-D_HSD_TObjGetCurrentByType=xdUnusedCurrentByType"
  $c $hsd $own -c "$base/$f.cpp" -o "$out/$f.o" & add $f
done
$c $hsd -I"$out/gx" -c "$here/game_side.c" -o "$out/game_side.o" & add game_side
cxx="clang++ -x c++ -std=c++20 $common -Dregister= -I$XD_DECOMP/include"
$cxx -c "$gfx/gamecube.cpp" -o "$out/gamecube.o" & add gamecube
$cxx -c "$gfx/vf.cpp" -o "$out/vf.o" & add vf
$cxx -c "$base/util.cpp" -o "$out/util.o" & add util
$cxx -include dolphin/gx/GXVert.h "-Dasm=extern" -c "$gfx/dl.cpp" -o "$out/dl.o" & add dl
wait
# Two fixed console addresses that every C++ file of the game defines again.
objcopy --weaken-symbol=__OSExecParams --weaken-symbol=__OSAppLoaderOffset "$out/dl.o"
python3 -I "$here/prepare.py" stubs "$out/stubs.c" $objs
clang -w -c "$out/stubs.c" -o "$out/stubs.o"
rm -f "$out/libgame.a"
ar rcs "$out/libgame.a" $objs "$out/stubs.o"
