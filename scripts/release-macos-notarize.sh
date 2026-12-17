#!/usr/bin/env bash
set -euo pipefail

# Release assinado + notarizado. Requer Developer ID + perfil `notarytool`.
# Não usar ad-hoc para release público. `APP_PATH`, `DEVELOPER_ID`, `NOTARY_PROFILE`.

APP_PATH="${APP_PATH:?Set APP_PATH=/path/MR18 DAW.app}"
DEVELOPER_ID="${DEVELOPER_ID:?Set DEVELOPER_ID=Developer ID Application: Name (TEAMID)}"
NOTARY_PROFILE="${NOTARY_PROFILE:?Set NOTARY_PROFILE=keychain-profile}"
OUT_DIR="${OUT_DIR:-dist-release}"
VERSION="${VERSION:-0.8.4}"
NAME="MR18-DAW-${VERSION}"

mkdir -p "$OUT_DIR"

xattr -cr "$APP_PATH"
codesign --force --deep --options runtime --timestamp --sign "$DEVELOPER_ID" "$APP_PATH"
codesign --verify --deep --strict --verbose=2 "$APP_PATH"

# `codesign` assina .app; notarização precisa submeter arquivo. ZIP temporário.
TMP_ZIP="$(mktemp -u).zip"
ditto -c -k --sequesterRsrc --keepParent "$APP_PATH" "$TMP_ZIP"
xcrun notarytool submit "$TMP_ZIP" --keychain-profile "$NOTARY_PROFILE" --wait
rm -f "$TMP_ZIP"

xcrun stapler staple "$APP_PATH"
xcrun stapler validate "$APP_PATH"
spctl -a -t exec -vv "$APP_PATH"

# Pacote final stapled. DMG stage com Applications; DMG também notarizado.
DMG_STAGE="$(mktemp -d)"
ditto "$APP_PATH" "$DMG_STAGE/MR18 DAW.app"
ln -s /Applications "$DMG_STAGE/Applications"

ditto -c -k --sequesterRsrc --keepParent "$APP_PATH" "$OUT_DIR/$NAME.zip"

DMG="$OUT_DIR/$NAME.dmg"
hdiutil create -volname "MR18 DAW $VERSION" -srcfolder "$DMG_STAGE" -ov -format UDZO "$DMG"
rm -rf "$DMG_STAGE"

xcrun notarytool submit "$DMG" --keychain-profile "$NOTARY_PROFILE" --wait
xcrun stapler staple "$DMG"
xcrun stapler validate "$DMG"

(
    cd "$OUT_DIR"
    shasum -a 256 "$NAME.dmg" "$NAME.zip" > "$NAME-SHA256SUMS.txt"
    shasum -a 256 -c "$NAME-SHA256SUMS.txt"
)
