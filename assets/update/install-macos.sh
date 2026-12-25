# Replaces the program by the one in a disk image, after it has ended, and starts it
# again. Arguments: process id, disk image, path of the .app
pid=$1; image=$2; app=$3
exec >"$(dirname "$image")/install.log" 2>&1

waited=0
while kill -0 "$pid" 2>/dev/null; do
    [ "$waited" -ge 600 ] && { echo "The program is still running."; exit 1; }
    sleep 0.2; waited=$((waited + 1))
done

mount=$(mktemp -d) || exit 1
new="$app.new"; old="$app.old"
if hdiutil attach -quiet -nobrowse -readonly -mountpoint "$mount" "$image"; then
    rm -rf "$new"
    # A complete and undamaged copy lies next to the old one before that is touched.
    if ditto "$mount/LoomPixel.app" "$new" && codesign --verify --deep --strict "$new"; then
        rm -rf "$old"
        if mv "$app" "$old"; then
            if mv "$new" "$app"; then
                rm -rf "$old"; echo "Installed."
            else
                mv "$old" "$app"
            fi
        fi
    fi
    rm -rf "$new"
    hdiutil detach -quiet "$mount"
fi
rmdir "$mount"
open "$app"
