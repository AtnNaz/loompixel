#!/bin/sh
# Builds and tests LoomPixel on macOS or Linux. Usage: build-unix.sh [preset]
set -eu
cd "$(dirname "$0")/.."
preset="${1:-release}"
cmake --preset "$preset"
cmake --build --preset "$preset"
ctest --preset "$preset" --parallel 4
