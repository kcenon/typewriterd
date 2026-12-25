#!/usr/bin/env bash
set -euo pipefail

UID_NUM="$(id -u)"
PLIST_PATH="$HOME/Library/LaunchAgents/com.kcenon.typewriterd.plist"
INSTALL_APP_PATH="$HOME/Applications/TypewriterDaemon.app"
INSTALL_CTL_PATH="$HOME/.local/bin/typewriterctl"

launchctl bootout "gui/$UID_NUM/com.kcenon.typewriterd" 2>/dev/null || true
rm -f "$PLIST_PATH" "$INSTALL_CTL_PATH"
rm -rf "$INSTALL_APP_PATH"

echo "Unloaded and removed com.kcenon.typewriterd LaunchAgent, app bundle, and typewriterctl."
