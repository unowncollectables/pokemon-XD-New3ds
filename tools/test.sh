#!/usr/bin/env bash
# Build everything and run every test together, from a clean build folder.
# Any failure stops here with a non-zero exit status.
#
# XD_DECOMP=/path/to/Pokemon-XD-Decomp adds the tests that run the game's own
# source on the port. The checkout has to be outside this folder.
set -euo pipefail
cd "$(dirname "$0")/.."
jobs=$(getconf _NPROCESSORS_ONLN)

cmake -E rm -rf build/host
cmake -S . -B build/host -DCMAKE_BUILD_TYPE=Debug "-DXD_DECOMP=${XD_DECOMP:-}"
cmake --build build/host --parallel "$jobs"
ctest --test-dir build/host --parallel "$jobs" --output-on-failure --no-tests=error

if [ -z "${XD_DECOMP:-}" ]; then
  echo "NOT RUN: the game-source tests. Set XD_DECOMP to a checkout of the decompilation to run them."
fi
if ! command -v clang >/dev/null; then
  echo "NOT RUN: the compile of the system layer for the 3DS's processor, and the saves with the game's own code. They need clang."
elif [ -n "${XD_DECOMP:-}" ] && ! command -v ld.lld >/dev/null; then
  echo "NOT RUN: the saves with the game's own code. They need clang and ld.lld."
fi
if ! command -v arm-none-eabi-gcc >/dev/null || [ -z "${LIBCTRU:-}" ] || [ -z "${CITRO3D:-}" ]; then
  echo "NOT RUN: the 3DS programs with a general ARM compiler. It needs arm-none-eabi-gcc, and LIBCTRU and CITRO3D set to the include folders of those two."
fi
if ! command -v arm-linux-gnueabihf-g++ >/dev/null || ! command -v qemu-arm >/dev/null; then
  echo "NOT RUN: the tests as code for the 3DS's kind of processor. They need g++-arm-linux-gnueabihf and qemu-arm."
fi
if grep -q '^XD_FFMPEG.*NOTFOUND' build/host/CMakeCache.txt; then
  echo "NOT RUN: the check of our sound decoder against ffmpeg's. It needs ffmpeg."
fi
