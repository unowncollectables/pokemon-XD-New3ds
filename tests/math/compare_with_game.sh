#!/bin/sh
# usage: compare_with_game.sh DECOMP_CHECKOUT [work folder]
# Builds six of the game's math files three ways and compares results (see the .c file).
# The first way uses the game's own fused header and nothing of ours.
# Needs clang and an x86-64 Linux host. The checkout is only read.
set -eu
S=$1; W=${2:-$(mktemp -d)}
T=$(cd "$(dirname "$0")" && pwd); M=$T/../../platform/n3ds/compat
R=$(clang -print-resource-dir)/include
mkdir -p "$W/inc"
for h in float stddef stdint stdarg limits; do echo "#include \"$R/$h.h\"" > "$W/inc/$h.h"; done
cp "$T/game_shim/math.h" "$W/inc/"
build() { # name, extra flags
    v=$1; shift
    for f in maximum/GSAPI/baselib/quatlib maximum/GSAPI/baselib/spline maximum/GSAPI/baselib/mtx_base \
             pxdvs/GSAPI/GSmath/GSvec pxdvs/GSAPI/GSmath/GSlerp pxdvs/GSAPI/GScolsys/GScolsys2Util; do
        case $f in maximum*) L="-x c";; *) L="-x c++ -std=gnu++14";; esac
        clang $L -O2 -ffp-contract=off -fno-builtin -fPIC -w -fms-extensions -fno-strict-aliasing -ffreestanding \
            -Dasm= '-Dstatic_assert(...)=' -DXD_PORT=1 -Wno-implicit-function-declaration -Wno-int-conversion \
            -nostdinc -isystem "$R" -include "$T/game_shim/shim.h" "$@" -I"$W/inc" -I"$S/include" \
            -I"$S/include/hsd_ref" -I"$S/include/libc" -c "$S/src/game/$f.cpp" -o "$W/$v.$(basename $f).o" &
    done; wait
    gcc -shared -o "$W/lib$v.so" "$W/$v".*.o -lm -Wl,--unresolved-symbols=ignore-all
}
build ref; build mine "-I$M"; build fast "-I$M" -DXD_FUSED_MODE=2
gcc -O2 -w -ffp-contract=off -rdynamic -I"$M" "$T/compare_with_game.c" "$M/xd_kernels.c" "$M/xd_fused.c" -ldl -lm -o "$W/compare"
"$W/compare" "$W/libref.so" "$W/libmine.so" "$W/libfast.so"
