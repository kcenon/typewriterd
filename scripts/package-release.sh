#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

ARCH="universal"
DSP_ONLY=0
OUT_DIR="$REPO_ROOT/dist"

while [[ $# -gt 0 ]]; do
    case "$1" in
        --arch)
            if [[ $# -lt 2 ]]; then
                echo "Error: --arch requires universal or arm64" >&2
                exit 2
            fi
            ARCH="$2"
            shift 2
            ;;
        --dsp-only)
            DSP_ONLY=1
            shift
            ;;
        --output)
            if [[ $# -lt 2 ]]; then
                echo "Error: --output requires a directory path" >&2
                exit 2
            fi
            OUT_DIR="$2"
            shift 2
            ;;
        --help|-h)
            echo "Usage: $0 [--arch universal|arm64] [--dsp-only] [--output <dir>]"
            exit 0
            ;;
        *)
            echo "Unknown option: $1" >&2
            exit 2
            ;;
    esac
done

case "$ARCH" in
    universal)
        PRESET="macos-universal"
        HOST_ARCHS="arm64,x86_64"
        ;;
    arm64)
        PRESET="macos-release"
        HOST_ARCHS="arm64"
        ;;
    *)
        echo "Unsupported --arch value: $ARCH (expected universal or arm64)" >&2
        exit 2
        ;;
esac

VERSION="$(sed -n 's/^project(typewriterd VERSION \([0-9.]*\).*/\1/p' "$REPO_ROOT/CMakeLists.txt" | head -n 1)"
if [[ -z "$VERSION" ]]; then
    VERSION="0.1.0"
fi

cmake --preset "$PRESET" -S "$REPO_ROOT"
cmake --build --preset "$PRESET"

BUILT_APP="$REPO_ROOT/build/$PRESET/TypewriterDaemon.app"
if [[ ! -d "$BUILT_APP" ]]; then
    echo "Error: built app bundle not found at $BUILT_APP" >&2
    exit 1
fi

TMP_DIR="$(mktemp -d)"
cleanup() {
    rm -rf "$TMP_DIR"
}
trap cleanup EXIT

STAGED_ROOT="$TMP_DIR/stage"
STAGED_APP="$STAGED_ROOT/TypewriterDaemon.app"
mkdir -p "$STAGED_ROOT" "$OUT_DIR"
ditto "$BUILT_APP" "$STAGED_APP"

if [[ "$DSP_ONLY" -eq 0 ]]; then
    PACK_DST="$STAGED_APP/Contents/Resources/packs/buckling"
    USER_PACK="$HOME/.config/typewriterd/packs/buckling"
    if [[ -f "$USER_PACK/pack.json" && -f "$USER_PACK/LICENSE" ]]; then
        mkdir -p "$PACK_DST"
        ditto "$USER_PACK" "$PACK_DST"
    else
        "$SCRIPT_DIR/install-buckling-pack.sh" "$PACK_DST"
    fi

    cat > "$STAGED_APP/Contents/Resources/THIRD_PARTY_LICENSES.txt" <<'EOF'
TypewriterDaemon Third-Party Notices

1. IBM Model M Buckling Spring WAV Samples (Contents/Resources/packs/buckling/)
   Upstream source: https://github.com/zevv/bucklespring
   License: GNU General Public License, version 2 (GPL-2.0)
   See Contents/Resources/packs/buckling/LICENSE for full license text.
EOF
fi

"$SCRIPT_DIR/sign-bundle.sh" "$STAGED_APP"

echo "Verifying binary architectures and linked libraries..."
for bin in "$STAGED_APP/Contents/MacOS/typewriterd" "$STAGED_APP/Contents/MacOS/typewriterctl"; do
    lipo -info "$bin"
    if [[ "$ARCH" == "universal" ]]; then
        LIPO_OUT="$(lipo -info "$bin")"
        if [[ "$LIPO_OUT" != *"arm64"* || "$LIPO_OUT" != *"x86_64"* ]]; then
            echo "Error: $bin is not universal arm64+x86_64: $LIPO_OUT" >&2
            exit 1
        fi
    fi
    BAD_LIBS="$(otool -L "$bin" | awk '/^[[:space:]]+\// {print $1}' \
        | grep -vE '^(/System/Library/Frameworks/|/usr/lib/)' || true)"
    if [[ -n "$BAD_LIBS" ]]; then
        echo "Error: $bin links non-system dynamic libraries:" >&2
        echo "$BAD_LIBS" >&2
        exit 1
    fi
done

BASE_NAME="TypewriterDaemon-${VERSION}-macos-${ARCH}"
ZIP_PATH="$OUT_DIR/${BASE_NAME}.zip"
DMG_PATH="$OUT_DIR/${BASE_NAME}.dmg"
PKG_PATH="$OUT_DIR/${BASE_NAME}.pkg"

# 1. ZIP archive
rm -f "$ZIP_PATH"
ditto -c -k --keepParent "$STAGED_APP" "$ZIP_PATH"

# 2. DMG image
DMG_STAGE="$TMP_DIR/dmg"
mkdir -p "$DMG_STAGE"
ditto "$STAGED_APP" "$DMG_STAGE/TypewriterDaemon.app"
ln -s /Applications "$DMG_STAGE/Applications"
cat > "$DMG_STAGE/README.txt" <<'EOF'
TypewriterDaemon (Buckling Spring Keystroke Audio Daemon)
==========================================================

English:
1. Drag TypewriterDaemon.app into Applications.
2. Launch TypewriterDaemon.app (appears in the top menu bar).
3. Grant Input Monitoring permission in:
   System Settings > Privacy & Security > Input Monitoring
4. Optional CLI helper:
   /Applications/TypewriterDaemon.app/Contents/MacOS/typewriterctl status
5. Toggle "Launch at Login" from the menu bar icon.

Korean:
1. TypewriterDaemon.app을 Applications 폴더로 드래그하세요.
2. TypewriterDaemon.app을 실행하면 상단 메뉴바에 아이콘이 나타납니다.
3. 시스템 설정 > 개인정보 보호 및 보안 > 입력 모니터링에서 권한을 허용하세요.
4. 재시작 또는 상태 확인 CLI:
   /Applications/TypewriterDaemon.app/Contents/MacOS/typewriterctl status
5. 메뉴바 아이콘에서 "Launch at Login"을 켜면 로그인 시 자동 실행됩니다.
EOF

rm -f "$DMG_PATH"
hdiutil create -volname "TypewriterDaemon" \
    -srcfolder "$DMG_STAGE" \
    -ov -format UDZO \
    "$DMG_PATH" >/dev/null

if [[ -n "${SIGN_IDENTITY:-}" && "${SIGN_IDENTITY}" != "-" ]]; then
    codesign --force --sign "$SIGN_IDENTITY" --timestamp "$DMG_PATH"
fi
hdiutil verify "$DMG_PATH" >/dev/null

# 3. PKG installer
PKG_WORK="$TMP_DIR/pkg"
PKG_ROOT="$PKG_WORK/root"
COMP_PLIST="$PKG_WORK/components.plist"
COMP_PKG="$PKG_WORK/TypewriterDaemon-component.pkg"
DIST_XML="$PKG_WORK/distribution.xml"
mkdir -p "$PKG_ROOT"
ditto "$STAGED_APP" "$PKG_ROOT/TypewriterDaemon.app"

pkgbuild --analyze --root "$PKG_ROOT" "$COMP_PLIST" >/dev/null
/usr/libexec/PlistBuddy -c "Set :0:BundleIsRelocatable false" "$COMP_PLIST" 2>/dev/null \
    || /usr/libexec/PlistBuddy -c "Add :0:BundleIsRelocatable bool false" "$COMP_PLIST"

pkgbuild --root "$PKG_ROOT" \
    --component-plist "$COMP_PLIST" \
    --install-location /Applications \
    --scripts "$REPO_ROOT/packaging/macos/pkg-scripts" \
    --identifier "com.kcenon.typewriterd.pkg" \
    --version "$VERSION" \
    "$COMP_PKG" >/dev/null

sed -e "s|@VERSION@|$VERSION|g" \
    -e "s|@HOST_ARCHS@|$HOST_ARCHS|g" \
    "$REPO_ROOT/packaging/macos/distribution.xml.in" > "$DIST_XML"

rm -f "$PKG_PATH"
PROD_ARGS=(
    --distribution "$DIST_XML"
    --package-path "$PKG_WORK"
)
if [[ -n "${INSTALLER_SIGN_IDENTITY:-}" ]]; then
    PROD_ARGS+=(--sign "$INSTALLER_SIGN_IDENTITY")
fi
productbuild "${PROD_ARGS[@]}" "$PKG_PATH" >/dev/null

# Optional Apple notarization
if [[ -n "${NOTARY_PROFILE:-}" && -n "${SIGN_IDENTITY:-}" && "${SIGN_IDENTITY}" != "-" ]]; then
    echo "Submitting DMG and PKG for notarization with profile: $NOTARY_PROFILE"
    xcrun notarytool submit "$DMG_PATH" --keychain-profile "$NOTARY_PROFILE" --wait
    xcrun stapler staple "$DMG_PATH"
    xcrun notarytool submit "$PKG_PATH" --keychain-profile "$NOTARY_PROFILE" --wait
    xcrun stapler staple "$PKG_PATH"
fi

# 4. SHA-256 checksums
(
    cd "$OUT_DIR"
    shasum -a 256 \
        "$(basename "$DMG_PATH")" \
        "$(basename "$PKG_PATH")" \
        "$(basename "$ZIP_PATH")" > SHA256SUMS.txt
)

echo
echo "Release packages created in $OUT_DIR:"
ls -lh "$DMG_PATH" "$PKG_PATH" "$ZIP_PATH" "$OUT_DIR/SHA256SUMS.txt"
