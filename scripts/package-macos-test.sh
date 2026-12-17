#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT/build-universal}"
DIST_DIR="${DIST_DIR:-$ROOT/dist-test}"
VERSION="${VERSION:-0.8.1}"
NAME="MR18-DAW-${VERSION}-teste"
APPBUILD="$BUILD_DIR/MR18Daw_artefacts/Release/MR18 DAW.app"
STAGE="$DIST_DIR/dmg-stage"
ZIPSTAGE="$DIST_DIR/zip-stage"
DMG="$DIST_DIR/$NAME.dmg"
ZIP="$DIST_DIR/$NAME.zip"

if [[ ! -d "$APPBUILD" ]]; then
    echo "App não encontrado: $APPBUILD" >&2
    exit 1
fi

mkdir -p "$DIST_DIR"
rm -rf "$STAGE" "$ZIPSTAGE"
mkdir -p "$STAGE" "$ZIPSTAGE"

ditto "$APPBUILD" "$STAGE/MR18 DAW.app"
ln -s /Applications "$STAGE/Applications"
xattr -cr "$STAGE/MR18 DAW.app"
codesign --force --deep --sign - "$STAGE/MR18 DAW.app"
codesign --verify --deep --strict "$STAGE/MR18 DAW.app"

ditto "$STAGE/MR18 DAW.app" "$ZIPSTAGE/MR18 DAW.app"

rm -f "$DMG" "$ZIP" "$DIST_DIR/SHA256SUMS.txt"

# O ditto ocasionalmente grava CRC errado em arquivos grandes (os dados ficam
# corretos, mas `unzip -t` acusa). Regrava e retesta até o ZIP ficar válido.
for attempt in 1 2 3; do
    ditto -c -k --sequesterRsrc --keepParent "$ZIPSTAGE/MR18 DAW.app" "$ZIP"
    if unzip -t "$ZIP" >/dev/null 2>&1; then break; fi
    echo "ZIP com CRC inválido (tentativa $attempt): regravando..." >&2
done
unzip -t "$ZIP" >/dev/null

hdiutil create -volname "MR18 DAW $VERSION (teste)" \
    -srcfolder "$STAGE" -ov -format UDZO "$DMG"
rm -rf "$ZIPSTAGE"

# Verificação real do pacote: extrai com ditto (é assim que o updater instala)
# e confere a assinatura do app extraído.
VERIFY_DIR="$DIST_DIR/zip-verify"
rm -rf "$VERIFY_DIR"
mkdir -p "$VERIFY_DIR"
ditto -x -k "$ZIP" "$VERIFY_DIR"
codesign --verify --deep --strict "$VERIFY_DIR/MR18 DAW.app"
rm -rf "$VERIFY_DIR"

(
    cd "$DIST_DIR"
    shasum -a 256 "$NAME.dmg" "$NAME.zip" > SHA256SUMS.txt
    shasum -a 256 -c SHA256SUMS.txt
)

unzip -t "$ZIP"
hdiutil verify "$DMG"

ARCHS="$(lipo -info "$STAGE/MR18 DAW.app/Contents/MacOS/MR18 DAW")"
echo "$ARCHS"
case "$ARCHS" in
    *x86_64*arm64*|*arm64*x86_64*) ;;
    *) echo "Universal x86_64 + arm64 required" >&2; exit 1 ;;
esac

VTOOL="$(vtool -show-build "$STAGE/MR18 DAW.app/Contents/MacOS/MR18 DAW")"
echo "$VTOOL"
echo "$VTOOL" | grep -E 'minos 11\.0' >/dev/null
codesign -dv --verbose=4 "$STAGE/MR18 DAW.app" 2>&1 | head -30
