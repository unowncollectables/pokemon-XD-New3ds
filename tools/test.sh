#!/usr/bin/env bash
# Build everything and run every test together, from a clean build folder.
# Any failure stops here with a non-zero exit status.
#
# XD_DECOMP=/path/to/Pokemon-XD-Decomp adds the tests that run the game's own
# drawing, material, sound and math source. The checkout has to be outside this folder.
# XD_GX_HEADERS=/path/to/aurora/include with it adds the game's own thread, file
# and save code on the system layer.
set -euo pipefail
cd "$(dirname "$0")/.."
jobs=$(getconf _NPROCESSORS_ONLN)

cmake -E rm -rf build/host
cmake -S . -B build/host -DCMAKE_BUILD_TYPE=Debug "-DXD_DECOMP=${XD_DECOMP:-}" "-DXD_GX_HEADERS=${XD_GX_HEADERS:-}"
cmake --build build/host --parallel "$jobs"
ctest --test-dir build/host --parallel "$jobs" --output-on-failure --no-tests=error

if [ -z "${XD_DECOMP:-}" ]; then
  echo "NOT RUN: the game-source tests. Set XD_DECOMP to a checkout of the decompilation to run them."
elif [ -z "${XD_GX_HEADERS:-}" ]; then
  echo "NOT RUN: the system layer with the game's own code. Set XD_GX_HEADERS to Aurora's include folder to run it."
fi
if ! command -v clang >/dev/null; then
  echo "NOT RUN: the compile of the system layer for the 3DS's processor, and the saves with the game's own code. They need clang."
elif [ -n "${XD_DECOMP:-}" ] && ! command -v ld.lld >/dev/null; then
  echo "NOT RUN: the saves with the game's own code. They need clang and ld.lld."
fi
if grep -q '^XD_FFMPEG.*NOTFOUND' build/host/CMakeCache.txt; then
  echo "NOT RUN: the check of our sound decoder against ffmpeg's. It needs ffmpeg."
fi
