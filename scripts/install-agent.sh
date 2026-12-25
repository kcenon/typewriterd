#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

BUILD_DIR="${1:-$REPO_ROOT/build/macos-release}"
SRC_BUNDLE="$BUILD_DIR/TypewriterDaemon.app"
SRC_CTL="$BUILD_DIR/typewriterctl"

if [[ ! -d "$SRC_BUNDLE" || ! -x "$SRC_CTL" ]]; then
    echo "Error: build artifacts not found in $BUILD_DIR" >&2
    echo "Build first: cmake --preset macos-release && cmake --build --preset macos-release" >&2
    exit 1
fi

"$SCRIPT_DIR/sign-bundle.sh" "$SRC_BUNDLE"

INSTALL_APP_DIR="$HOME/Applications"
INSTALL_APP_PATH="$INSTALL_APP_DIR/TypewriterDaemon.app"
INSTALL_BIN_DIR="$HOME/.local/bin"
LAUNCH_AGENTS_DIR="$HOME/Library/LaunchAgents"
PLIST_PATH="$LAUNCH_AGENTS_DIR/com.kcenon.typewriterd.plist"
LOG_DIR="$HOME/Library/Logs/typewriterd"
CONFIG_DIR="$HOME/.config/typewriterd"

mkdir -p "$INSTALL_APP_DIR" "$INSTALL_BIN_DIR" "$LAUNCH_AGENTS_DIR" "$LOG_DIR" "$CONFIG_DIR/packs"

if [[ ! -f "$CONFIG_DIR/packs/buckling/pack.json" ]]; then
    "$SCRIPT_DIR/install-buckling-pack.sh" "$CONFIG_DIR/packs/buckling" \
        || echo "Warning: failed to download Model M pack; continuing with built-in buckling-dsp fallback"
fi

rm -rf "$INSTALL_APP_PATH"
ditto "$SRC_BUNDLE" "$INSTALL_APP_PATH"
touch "$INSTALL_APP_PATH"
install -m 0755 "$SRC_CTL" "$INSTALL_BIN_DIR/typewriterctl"

sed -e "s|@INSTALL_APP_PATH@|$INSTALL_APP_PATH|g" \
    -e "s|@HOME_DIR@|$HOME|g" \
    "$REPO_ROOT/packaging/macos/com.kcenon.typewriterd.plist.in" > "$PLIST_PATH"

UID_NUM="$(id -u)"
launchctl bootout "gui/$UID_NUM/com.kcenon.typewriterd" 2>/dev/null || true
for _ in $(seq 1 50); do
    if ! launchctl print "gui/$UID_NUM/com.kcenon.typewriterd" >/dev/null 2>&1; then
        break
    fi
    sleep 0.1
done
pkill -f '/Applications/TypewriterDaemon.app/Contents/MacOS/typewriterd' 2>/dev/null || true
sleep 0.2
launchctl bootstrap "gui/$UID_NUM" "$PLIST_PATH"

echo "Installed TypewriterDaemon.app -> $INSTALL_APP_PATH"
echo "Installed typewriterctl        -> $INSTALL_BIN_DIR/typewriterctl"
echo "Loaded LaunchAgent             -> $PLIST_PATH"
echo
echo "Checking Input Monitoring permission:"
"$INSTALL_APP_PATH/Contents/MacOS/typewriterd" --check-permissions || true
echo
echo "If input_monitoring_cg=not_granted, enable TypewriterDaemon.app in:"
echo "  System Settings > Privacy & Security > Input Monitoring"
echo "Then restart the agent:"
echo "  launchctl kickstart -k gui/$UID_NUM/com.kcenon.typewriterd"
