#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

SRC_PNG="${1:-$REPO_ROOT/packaging/macos/AppIcon.png}"
OUT_ICNS="${2:-$REPO_ROOT/packaging/macos/AppIcon.icns}"

TMP_DIR="$(mktemp -d)"
cleanup() {
    rm -rf "$TMP_DIR"
}
trap cleanup EXIT

if [[ $# -eq 0 ]]; then
    swift "$SCRIPT_DIR/render-app-icon.swift" "$SRC_PNG"
elif [[ ! -f "$SRC_PNG" ]]; then
    echo "Error: source icon PNG not found: $SRC_PNG" >&2
    exit 1
fi

ICONSET_DIR="$TMP_DIR/AppIcon.iconset"
mkdir -p "$ICONSET_DIR"

make_size() {
    local px="$1"
    local name="$2"
    sips -z "$px" "$px" "$SRC_PNG" --out "$ICONSET_DIR/$name" >/dev/null
}

make_size 16   "icon_16x16.png"
make_size 32   "icon_16x16@2x.png"
make_size 32   "icon_32x32.png"
make_size 64   "icon_32x32@2x.png"
make_size 128  "icon_128x128.png"
make_size 256  "icon_128x128@2x.png"
make_size 256  "icon_256x256.png"
make_size 512  "icon_256x256@2x.png"
make_size 512  "icon_512x512.png"
make_size 1024 "icon_512x512@2x.png"

mkdir -p "$(dirname "$OUT_ICNS")"
iconutil -c icns "$ICONSET_DIR" -o "$OUT_ICNS"
echo "Generated macOS icon: $OUT_ICNS"
