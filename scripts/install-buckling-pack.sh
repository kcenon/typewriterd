#!/usr/bin/env bash
set -euo pipefail

TARGET_DIR="${1:-$HOME/.config/typewriterd/packs/buckling}"
UPSTREAM_URL="https://github.com/zevv/bucklespring/archive/refs/heads/master.tar.gz"

TMP_DIR="$(mktemp -d)"
cleanup() {
    rm -rf "$TMP_DIR"
}
trap cleanup EXIT

echo "Downloading IBM Model M buckling spring samples from zevv/bucklespring..."
curl -fsSL --retry 2 "$UPSTREAM_URL" -o "$TMP_DIR/bucklespring.tar.gz"
tar -xzf "$TMP_DIR/bucklespring.tar.gz" -C "$TMP_DIR"

SRC_ROOT="$(find "$TMP_DIR" -maxdepth 1 -type d -name 'bucklespring-*' | head -n 1)"
if [[ -z "$SRC_ROOT" || ! -d "$SRC_ROOT/wav" ]]; then
    echo "Error: failed to extract wav/ directory from upstream archive" >&2
    exit 1
fi

mkdir -p "$TARGET_DIR"
cp "$SRC_ROOT/LICENSE" "$TARGET_DIR/LICENSE"

REQUIRED_WAVS=(
    01-1.wav
    0e-0.wav 0e-1.wav
    0f-1.wav
    10-0.wav 10-1.wav 11-1.wav 12-0.wav 12-1.wav 13-1.wav 14-0.wav 14-1.wav
    15-1.wav 16-0.wav 16-1.wav 17-1.wav 18-1.wav 19-1.wav
    1c-0.wav 1c-1.wav
    1d-1.wav
    1e-0.wav 1e-1.wav 1f-1.wav 20-0.wav 20-1.wav 21-1.wav 22-0.wav 22-1.wav 23-1.wav
    2a-0.wav 2a-1.wav 2c-0.wav 2e-0.wav 30-0.wav
    36-0.wav 36-1.wav 38-1.wav
    39-0.wav 39-1.wav
    3a-1.wav 3b-1.wav 3c-1.wav 3d-1.wav 3e-1.wav 3f-1.wav 40-1.wav 41-1.wav 44-1.wav
    5b-1.wav 60-1.wav 61-1.wav 64-1.wav
    66-1.wav 67-1.wav 68-1.wav 69-1.wav 6a-1.wav 6b-1.wav 6c-1.wav 6d-1.wav 6f-1.wav
    7d-1.wav ff-1.wav
)

for f in "${REQUIRED_WAVS[@]}"; do
    if [[ ! -f "$SRC_ROOT/wav/$f" ]]; then
        echo "Error: missing expected upstream WAV: $f" >&2
        exit 1
    fi
    cp "$SRC_ROOT/wav/$f" "$TARGET_DIR/$f"
done

cat > "$TARGET_DIR/pack.json" <<'EOF'
{
  "name": "buckling",
  "normal": [
    "10-1.wav", "11-1.wav", "12-1.wav", "13-1.wav",
    "14-1.wav", "15-1.wav", "16-1.wav", "17-1.wav",
    "18-1.wav", "19-1.wav", "1e-1.wav", "1f-1.wav",
    "20-1.wav", "21-1.wav", "22-1.wav", "23-1.wav"
  ],
  "space": ["39-1.wav"],
  "return": ["1c-1.wav", "60-1.wav"],
  "backspace": ["0e-1.wav"],
  "forward_delete": ["6f-1.wav"],
  "tab": ["0f-1.wav"],
  "escape": ["01-1.wav"],
  "arrow": ["67-1.wav", "69-1.wav", "6a-1.wav", "6c-1.wav"],
  "navigation": ["66-1.wav", "68-1.wav", "6b-1.wav", "6d-1.wav"],
  "function_key": ["3b-1.wav", "3e-1.wav", "41-1.wav", "44-1.wav"],
  "modifier_shift": ["2a-1.wav", "36-1.wav"],
  "modifier_control": ["1d-1.wav", "61-1.wav"],
  "modifier_option": ["38-1.wav", "64-1.wav"],
  "modifier_command": ["7d-1.wav", "5b-1.wav"],
  "caps_lock": ["3a-1.wav"],
  "fn_globe": ["ff-1.wav"],
  "media_volume": ["3b-1.wav", "3c-1.wav"],
  "media_brightness": ["3d-1.wav", "3e-1.wav"],
  "media_playback": ["3f-1.wav", "40-1.wav"],
  "system_aux": ["ff-1.wav"],
  "key_up": [
    "10-0.wav", "12-0.wav", "14-0.wav", "16-0.wav", "1e-0.wav",
    "20-0.wav", "22-0.wav", "2c-0.wav", "2e-0.wav", "30-0.wav"
  ],
  "modifier_up": ["2a-0.wav", "36-0.wav", "39-0.wav", "1c-0.wav", "0e-0.wav"]
}
EOF

echo "Installed IBM Model M buckling spring pack (${#REQUIRED_WAVS[@]} WAVs) -> $TARGET_DIR"
echo "Upstream WAV samples are licensed under GPL-2.0 (see $TARGET_DIR/LICENSE)."
