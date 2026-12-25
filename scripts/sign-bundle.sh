#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 1 ]]; then
    echo "Usage: $0 <path-to-TypewriterDaemon.app>" >&2
    exit 2
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

BUNDLE="$1"
if [[ ! -d "$BUNDLE" ]]; then
    echo "Error: bundle not found: $BUNDLE" >&2
    exit 1
fi

BUNDLE_ID="com.kcenon.typewriterd"
ENTITLEMENTS="$REPO_ROOT/packaging/macos/entitlements.plist"
IDENTITY="${SIGN_IDENTITY:-}"

if [[ -z "$IDENTITY" ]]; then
    DETECTED="$(security find-identity -v -p codesigning 2>/dev/null \
        | awk '/TypewriterDaemon/{print $2; exit}')"
    if [[ -z "$DETECTED" ]]; then
        DETECTED="$(security find-identity -v -p codesigning 2>/dev/null \
            | awk '/^[[:space:]]*[0-9]+\)/{print $2; exit}')"
    fi
    if [[ -n "$DETECTED" ]]; then
        IDENTITY="$DETECTED"
    else
        IDENTITY="-"
    fi
fi

SIGN_ARGS=(--force --sign "$IDENTITY")
if [[ "$IDENTITY" != "-" ]]; then
    SIGN_ARGS+=(--options runtime --timestamp)
    if [[ -f "$ENTITLEMENTS" ]]; then
        SIGN_ARGS+=(--entitlements "$ENTITLEMENTS")
    fi
fi

echo "Signing $BUNDLE with identity: $IDENTITY (identifier: $BUNDLE_ID)"
if [[ -f "$BUNDLE/Contents/MacOS/typewriterctl" ]]; then
    codesign "${SIGN_ARGS[@]}" --identifier "${BUNDLE_ID}.ctl" "$BUNDLE/Contents/MacOS/typewriterctl"
fi
codesign "${SIGN_ARGS[@]}" --identifier "$BUNDLE_ID" "$BUNDLE"
codesign --verify --deep --strict "$BUNDLE"
echo "Code signature verified: $BUNDLE"
