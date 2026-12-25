#!/bin/sh
# Has a disk image installed over a copy of an older program, as an update does, in a
# temporary folder:   test-update-macos.sh <old .app> <new .dmg> <loom_update_helper>
set -eu
folder=$(cd "$(mktemp -d)" && pwd -P)
app="$folder/Program Folder/LoomPixel.app"
version() { defaults read "$app/Contents/Info.plist" CFBundleShortVersionString; }
cleanup() {
    pkill -f "$app" 2>/dev/null || true
    sleep 1
    # Or Launchpad may go on showing it.
    /System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -u "$app" || true
    rm -rf "$folder"
}
trap cleanup EXIT
mkdir "$folder/Program Folder" "$folder/updates"
ditto "$1" "$app"
cp "$2" "$folder/updates/new.dmg"
before=$(version)
"$3" "$folder/updates/new.dmg" "$app"
tries=0
until pgrep -f "$app/Contents/MacOS" >/dev/null; do
    tries=$((tries + 1))
    [ "$tries" -lt 60 ] || { cat "$folder/updates/install.log"; echo "It was not started again."; exit 1; }
    sleep 1
done
sleep 10 # and keeps running
pgrep -f "$app/Contents/MacOS" >/dev/null || { echo "It ended again."; exit 1; }
cat "$folder/updates/install.log"
codesign --verify --deep --strict "$app"
[ "$(ls "$folder/Program Folder")" = "LoomPixel.app" ] || { ls "$folder/Program Folder"; exit 1; }
echo "Updated from $before to $(version)."
[ "$before" != "$(version)" ]
