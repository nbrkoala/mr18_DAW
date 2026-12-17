#!/usr/bin/env bash
# Publica um release no GitHub: build, pacote, update.json do updater, tag e release.
#
# Pré-requisitos (uma vez):
#   gh auth login
#   git remote add origin git@github.com:<usuario>/mr18-daw.git   (ou MR18_GITHUB_REPO)
#
# Uso: bash scripts/publish-github.sh 0.9.0
set -euo pipefail

VERSION="${1:?uso: publish-github.sh <versão> (ex.: 0.9.0)}"
NOTES="${2:-MR18 DAW $VERSION}"   # notas do manifesto (aparecem no diálogo de atualização)
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

REPO="${MR18_GITHUB_REPO:-nbrkoala/mr18_DAW}"

cd "$ROOT"

echo "== Build =="
cmake --build build-universal --config Release

echo "== Pacote =="
VERSION="$VERSION" bash scripts/package-macos-test.sh

DIST="$ROOT/dist-test"
SRC_ZIP="$DIST/MR18-DAW-$VERSION-teste.zip"
SRC_DMG="$DIST/MR18-DAW-$VERSION-teste.dmg"
if [[ ! -f "$SRC_ZIP" ]]; then
    echo "Pacote não encontrado: $SRC_ZIP" >&2
    exit 1
fi

# Nomes limpos para o release (sem "-teste").
REL="$ROOT/dist-release"
rm -rf "$REL"
mkdir -p "$REL"
ZIP="$REL/MR18-DAW-$VERSION.zip"
DMG="$REL/MR18-DAW-$VERSION.dmg"
cp "$SRC_ZIP" "$ZIP"
if [[ -f "$SRC_DMG" ]]; then cp "$SRC_DMG" "$DMG"; fi

SHA="$(shasum -a 256 "$ZIP" | awk '{print $1}')"
SIZE="$(stat -f%z "$ZIP")"

# Manifesto lido pelo app (canal estável: releases/latest/download/update.json).
python3 - "$VERSION" "$REPO" "$SHA" "$SIZE" "$NOTES" > "$REL/update.json" <<'PY'
import json, sys
version, repo, sha, size, notes = sys.argv[1:6]
print(json.dumps({
    "version": version,
    "minMacOS": "11.0",
    "url": f"https://github.com/{repo}/releases/download/v{version}/MR18-DAW-{version}.zip",
    "sha256": sha,
    "size": int(size),
    "notes": notes,
}, ensure_ascii=False, indent=2))
PY

(
    cd "$REL"
    shasum -a 256 "MR18-DAW-$VERSION.zip" > SHA256SUMS.txt
    shasum -a 256 -c SHA256SUMS.txt
)

echo "== Commit + tag =="
git add -A
git commit -m "Release $VERSION" || true
git tag "v$VERSION"
git push origin "$(git symbolic-ref --short HEAD)" --tags

echo "== GitHub Release =="
ASSETS=("$REL/update.json" "$ZIP" "$REL/SHA256SUMS.txt")
if [[ -f "$DMG" ]]; then ASSETS+=("$DMG"); fi

gh release create "v$VERSION" "${ASSETS[@]}" \
    --repo "$REPO" \
    --title "MR18 DAW $VERSION" \
    --notes "MR18 DAW $VERSION"

echo "Publicado: https://github.com/$REPO/releases/tag/v$VERSION"
echo "Manifesto: https://github.com/$REPO/releases/latest/download/update.json"
