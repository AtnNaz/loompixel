#!/bin/sh
# Builds and tests LoomPixel on macOS or Linux.
# Usage: build-unix.sh [preset] [further CMake arguments]
#
# With VCPKG_ROOT set, or a vcpkg checkout in build/vcpkg, OpenCV and libtiff are
# built from source. Otherwise the ones installed on the system are used.
set -eu
cd "$(dirname "$0")/.."
root="$PWD"
preset="${1:-release}"
[ $# -gt 0 ] && shift
vcpkg="${VCPKG_ROOT:-$root/build/vcpkg}"
if [ -f "$vcpkg/scripts/buildsystems/vcpkg.cmake" ]; then
    set -- "-DCMAKE_TOOLCHAIN_FILE=$vcpkg/scripts/buildsystems/vcpkg.cmake" \
        "-DVCPKG_INSTALLED_DIR=$root/build/vcpkg_installed" \
        "-DVCPKG_OVERLAY_TRIPLETS=$root/cmake/triplets" "$@"
fi
cmake --preset "$preset" "$@"
# Keeps going after an error, so that one run shows all of them.
cmake --build --preset "$preset" -- -k 0
ctest --preset "$preset" --parallel 4
