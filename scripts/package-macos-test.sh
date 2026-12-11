#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VERSION="${VERSION:-0.8.0}"
BUILD="${BUILD_DIR:-$ROOT/build-universal}"
DIST="${DIST_DIR:-$ROOT/dist-test}"
APPBUILD="$BUILD/MR18Daw_artefacts/Release/MR18 DAW.app"
STAGE="$DIST/dmg-stage"
NAME="MR18-DAW-${VERSION}-teste"

if [[ ! -d "$APPBUILD" ]]; then
    echo "App não encontrado: $APPBUILD" >&2
    exit 1
fi

mkdir -p "$DIST" "$STAGE"
rm -rf "$STAGE"
mkdir -p "$STAGE"
ditto "$APPBUILD" "$STAGE/MR18 DAW.app"
if [[ ! -e "$STAGE/Applications" ]]; then ln -s /Applications "$STAGE/Applications"; fi
xattr -cr "$STAGE/MR18 DAW.app"
codesign --force --deep --sign - "$STAGE/MR18 DAW.app"
codesign --verify --deep --strict "$STAGE/MR18 DAW.app"

rm -f "$DIST/$NAME.zip" "$DIST/$NAME.dmg"
ditto -c -k --sequesterRsrc --keepParent "$STAGE/MR18 DAW.app" "$DIST/$NAME.zip"

hdiutil create -volname "MR18 DAW $VERSION (teste)" \
    -srcfolder "$STAGE" -ov -format UDZO "$DIST/$NAME.dmg"

(
    cd "$DIST"
    shasum -a 256 "$NAME.dmg" "$NAME.zip" > "$NAME-SHA256SUMS.txt"
    shasum -a 256 -c "$NAME-SHA256SUMS.txt"
)
