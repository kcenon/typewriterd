#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
CASK_OUT="${1:-$REPO_ROOT/packaging/homebrew/typewriterdaemon.rb}"

VERSION="$(sed -n 's/^project(typewriterd VERSION \([0-9.]*\).*/\1/p' "$REPO_ROOT/CMakeLists.txt" | head -n 1)"
if [[ -z "$VERSION" ]]; then
    VERSION="0.2.0"
fi

DMG_NAME="TypewriterDaemon-${VERSION}-macos-universal.dmg"
SHA_LINE=":no_check"
SUMS_FILE="$REPO_ROOT/dist/SHA256SUMS.txt"
DMG_FILE="$REPO_ROOT/dist/$DMG_NAME"

if [[ -f "$SUMS_FILE" ]]; then
    PARSED="$(awk -v tgt="$DMG_NAME" '$2 == tgt {print $1; exit}' "$SUMS_FILE")"
    if [[ -n "$PARSED" ]]; then
        SHA_LINE="\"$PARSED\""
    fi
elif [[ -f "$DMG_FILE" ]]; then
    PARSED="$(shasum -a 256 "$DMG_FILE" | awk '{print $1}')"
    if [[ -n "$PARSED" ]]; then
        SHA_LINE="\"$PARSED\""
    fi
fi

mkdir -p "$(dirname "$CASK_OUT")"
cat > "$CASK_OUT" <<EOF
cask "typewriterdaemon" do
  version "$VERSION"
  sha256 $SHA_LINE

  url "https://github.com/kcenon/typewriterd/releases/download/v#{version}/TypewriterDaemon-#{version}-macos-universal.dmg"
  name "TypewriterDaemon"
  desc "Low-latency privacy-preserving mechanical keyboard and typewriter sound daemon"
  homepage "https://github.com/kcenon/typewriterd"

  depends_on macos: ">= :ventura"

  app "TypewriterDaemon.app"
  binary "#{appdir}/TypewriterDaemon.app/Contents/MacOS/typewriterctl"

  caveats <<~EOS
    If macOS shows an unverified-developer prompt for an unsigned release, clear quarantine once:
      xattr -dr com.apple.quarantine #{appdir}/TypewriterDaemon.app

    Grant Input Monitoring permission in:
      System Settings > Privacy & Security > Input Monitoring
  EOS

  zap trash: [
    "~/Library/Application Support/typewriterd",
    "~/Library/Logs/typewriterd",
    "~/.config/typewriterd",
  ]
end
EOF

echo "Generated Homebrew Cask: $CASK_OUT (version=$VERSION, sha256=$SHA_LINE)"
