#!/usr/bin/env bash
# Build everything and run every test together, from a clean build folder.
# Any failure stops here with a non-zero exit status.
set -euo pipefail
cd "$(dirname "$0")/.."
jobs=$(getconf _NPROCESSORS_ONLN)

cmake -E rm -rf build/host
cmake -S . -B build/host -DCMAKE_BUILD_TYPE=Debug
cmake --build build/host --parallel "$jobs"
ctest --test-dir build/host --parallel "$jobs" --output-on-failure --no-tests=error
