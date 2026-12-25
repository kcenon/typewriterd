#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 1 ]]; then
    echo "Usage: $0 <path-to-TypewriterDaemon.app>" >&2
    exit 2
fi

BUNDLE="$1"
if [[ ! -d "$BUNDLE" ]]; then
    echo "Error: bundle not found: $BUNDLE" >&2
    exit 1
fi

BUNDLE_ID="com.kcenon.typewriterd"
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

echo "Signing $BUNDLE with identity: $IDENTITY (identifier: $BUNDLE_ID)"
codesign --force --deep --sign "$IDENTITY" --identifier "$BUNDLE_ID" "$BUNDLE"
codesign --verify --deep --strict "$BUNDLE"
echo "Code signature verified: $BUNDLE"
