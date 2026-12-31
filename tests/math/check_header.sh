#!/bin/sh
# usage: check_header.sh WORK_FOLDER [DECOMP_CHECKOUT]
# Builds header_cases.inc in C and C++ for every mode of our game/gc_fused.h. The two exact
# modes read the game's header, so they need a checkout. It is only read.
set -eu
W=$1; D=${2:-}
here=$(cd "$(dirname "$0")" && pwd); M=$here/../../platform/n3ds/compat
mkdir -p "$W"
flags="-O2 -ffp-contract=off -Wall -Wextra -Werror"
cc $flags "-I$M" -c "$M/xd_fused.c" -o "$W/xd_fused.o"
one() { # name, flags
    name=$1; shift
    cc -std=c11 $flags "-I$M" "$@" -x c "$here/header_cases.inc" -x none "$W/xd_fused.o" -lm -o "$W/$name-c"
    c++ -std=c++17 $flags "-I$M" "$@" -x c++ "$here/header_cases.inc" -x none "$W/xd_fused.o" -lm -o "$W/$name-cpp"
    for l in c cpp; do printf '%s, %s: ' "$name" $l; "$W/$name-$l"; done
}
one fast -DXD_FUSED_MODE=2
if [ -n "$D" ]; then
    # the game's header alone, so that nothing else of its include folder gets in
    mkdir -p "$W/game-header/game"
    cp "$D/include/game/gc_fused.h" "$W/game-header/game/"
    one exact "-I$W/game-header"
    one same "-I$W/game-header" -DXD_FUSED_PLAIN_DOUBLE=1
fi
