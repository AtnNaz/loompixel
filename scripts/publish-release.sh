#!/bin/sh
# Publishes the version of CMakeLists.txt as a release on GitHub, from where installed
# programs update themselves. Uses the gh sign-in of this computer and the packages
# that CI has built and tested from exactly this commit.
#
#     publish-release.sh              shows what would be published
#     publish-release.sh --publish    does it
set -eu
cd "$(dirname "$0")/.."
version=$(sed -n 's/^ *VERSION \([0-9.]*\)$/\1/p' CMakeLists.txt | head -1)
commit=$(git rev-parse HEAD)
fail() { echo "$*" >&2; exit 1; }

[ -z "$(git status --porcelain)" ] || fail "There are changes that are not committed."
git fetch -q origin main
[ "$commit" = "$(git rev-parse origin/main)" ] || fail "This commit is not the one on GitHub."
! gh release view "v$version" >/dev/null 2>&1 || fail "Version $version is published already."
run=$(gh run list --workflow ci.yml --commit "$commit" --status success --limit 1 --json databaseId --jq '.[].databaseId')
[ -n "$run" ] || fail "CI has not finished this commit successfully."

folder=$(mktemp -d)
trap 'rm -rf "$folder"' EXIT
gh run download "$run" --dir "$folder/ci"
mkdir "$folder/files"
find "$folder/ci" -type f \( -name "LoomPixel-$version-*.msi" -o -name "LoomPixel-$version-*.dmg" -o -name '*.deb' -o -name '*.rpm' -o -name '*.AppImage' \) \
    -exec mv {} "$folder/files" \;
[ -f "$folder/files/LoomPixel-$version-windows-x64.msi" ] || fail "The Windows package is missing."
awk -v v="$version" '/^## /{on = ($2 == v); next} on' CHANGELOG.md > "$folder/notes.md"
[ -s "$folder/notes.md" ] || fail "CHANGELOG.md says nothing about $version."

echo "Version $version, commit $commit, CI run $run:"
ls -l "$folder/files"
cat "$folder/notes.md"
if [ "${1:-}" = "--publish" ]; then
    gh release create "v$version" --target "$commit" --title "LoomPixel $version" --notes-file "$folder/notes.md" "$folder"/files/*
else
    echo "Nothing was published. Add --publish to do it."
fi
