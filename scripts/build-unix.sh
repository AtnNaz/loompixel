#!/bin/sh
# Builds and tests LoomPixel on macOS or Linux. Usage: build-unix.sh [preset]
#
# With VCPKG_ROOT set, or a vcpkg checkout in build/vcpkg, OpenCV and libtiff are
# built from source. Otherwise the ones installed on the system are used.
set -eu
cd "$(dirname "$0")/.."
root="$PWD"
preset="${1:-release}"
vcpkg="${VCPKG_ROOT:-$root/build/vcpkg}"
set -- --preset "$preset"
if [ -f "$vcpkg/scripts/buildsystems/vcpkg.cmake" ]; then
    set -- "$@" "-DCMAKE_TOOLCHAIN_FILE=$vcpkg/scripts/buildsystems/vcpkg.cmake" \
        "-DVCPKG_INSTALLED_DIR=$root/build/vcpkg_installed"
fi
cmake "$@"
cmake --build --preset "$preset"
ctest --preset "$preset" --parallel 4
