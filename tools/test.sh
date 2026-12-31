#!/usr/bin/env bash
# Build everything and run every test together, from a clean build folder.
# Any failure stops here with a non-zero exit status.
#
# XD_DECOMP=/path/to/Pokemon-XD-Decomp adds the tests that run the game's own
# drawing and math source. The checkout has to be outside this folder.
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
if grep -q '^XD_FFMPEG.*NOTFOUND' build/host/CMakeCache.txt; then
  echo "NOT RUN: the check of our sound decoder against ffmpeg's. It needs ffmpeg."
fi
