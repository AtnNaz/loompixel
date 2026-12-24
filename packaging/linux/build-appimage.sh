#!/bin/sh
# Packs an installed build as an AppImage. Needs qmake of the Qt used on the PATH.
# Usage: build-appimage.sh <build directory> <output directory>
set -eu
here="$(cd "$(dirname "$0")" && pwd)"
build="$(cd "$1" && pwd)"
mkdir -p "$2"
output="$(cd "$2" && pwd)"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

# The build must have been configured with -DLOOM_LINUX_BUNDLE_QT=OFF.
DESTDIR="$work/AppDir" cmake --install "$build" --prefix /usr
cd "$work"
base=https://github.com/linuxdeploy
for tool in linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage \
    linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-x86_64.AppImage; do
    curl -fsSLO "$base/$tool"
done
chmod +x linuxdeploy*.AppImage
# Containers and CI runners often have no FUSE.
export APPIMAGE_EXTRACT_AND_RUN=1
export EXTRA_PLATFORM_PLUGINS="libqwayland-egl.so;libqwayland-generic.so;libqoffscreen.so"
export LDAI_OUTPUT="$output/LoomPixel-x86_64.AppImage"
./linuxdeploy-x86_64.AppImage --appdir AppDir --plugin qt --output appimage \
    --desktop-file "$here/loompixel.desktop"
