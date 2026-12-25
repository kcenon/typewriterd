#!/usr/bin/env bash
set -euo pipefail

CERT_CN="${1:-TypewriterDaemon Local}"
KEYCHAIN_PATH="${KEYCHAIN_PATH:-$HOME/Library/Keychains/login.keychain-db}"

if [[ ! -f "$KEYCHAIN_PATH" && -f "$HOME/Library/Keychains/login.keychain" ]]; then
    KEYCHAIN_PATH="$HOME/Library/Keychains/login.keychain"
fi

EXISTING_HASH="$(security find-identity -v -p codesigning "$KEYCHAIN_PATH" 2>/dev/null | awk -v cn="$CERT_CN" 'index($0, cn) > 0 {print $2; exit}' || true)"
if [[ -n "$EXISTING_HASH" ]]; then
    echo "Found existing trusted Code Signing identity: $CERT_CN ($EXISTING_HASH)"
    echo "Rebuild and sign with: SIGN_IDENTITY=\"$CERT_CN\" ./scripts/install-agent.sh"
    exit 0
fi

ANY_TYPEWRITER_HASH="$(security find-identity -v -p codesigning "$KEYCHAIN_PATH" 2>/dev/null | awk '/TypewriterDaemon/{print $2; exit}' || true)"
if [[ -n "$ANY_TYPEWRITER_HASH" ]]; then
    echo "Found existing trusted TypewriterDaemon signing identity ($ANY_TYPEWRITER_HASH)."
    echo "scripts/sign-bundle.sh will auto-detect it automatically."
    exit 0
fi

WORK_DIR="$(mktemp -d)"
trap 'rm -rf "$WORK_DIR"' EXIT

OPENSSL_BIN="/usr/bin/openssl"
if [[ ! -x "$OPENSSL_BIN" ]]; then
    OPENSSL_BIN="$(command -v openssl)"
fi

cat > "$WORK_DIR/openssl.cnf" <<EOF
[req]
distinguished_name = req_dn
x509_extensions = codesign_ext
prompt = no

[req_dn]
CN = $CERT_CN

[codesign_ext]
basicConstraints = critical, CA:FALSE
keyUsage = critical, digitalSignature
extendedKeyUsage = critical, codeSigning
subjectKeyIdentifier = hash
EOF

"$OPENSSL_BIN" req -x509 -newkey rsa:2048 -nodes -days 3650 \
    -config "$WORK_DIR/openssl.cnf" \
    -keyout "$WORK_DIR/key.pem" \
    -out "$WORK_DIR/cert.pem" \
    >/dev/null 2>&1

P12_PASS="$("$OPENSSL_BIN" rand -hex 16)"
"$OPENSSL_BIN" pkcs12 -export \
    -inkey "$WORK_DIR/key.pem" \
    -in "$WORK_DIR/cert.pem" \
    -out "$WORK_DIR/identity.p12" \
    -passout "pass:$P12_PASS"

echo "Importing Code Signing identity '$CERT_CN' into $KEYCHAIN_PATH..."
security import "$WORK_DIR/identity.p12" \
    -k "$KEYCHAIN_PATH" \
    -f pkcs12 \
    -P "$P12_PASS" \
    -T /usr/bin/codesign

echo "Trusting '$CERT_CN' for macOS code signing (you may see a Keychain confirmation prompt)..."
if ! security add-trusted-cert -r trustRoot -p codeSign -k "$KEYCHAIN_PATH" "$WORK_DIR/cert.pem"; then
    echo "Warning: automated trust step did not complete." >&2
    echo "Open Keychain Access, double-click '$CERT_CN' in 'login', and set Code Signing to 'Always Trust'." >&2
    exit 1
fi

VERIFIED_HASH="$(security find-identity -v -p codesigning "$KEYCHAIN_PATH" 2>/dev/null | awk -v cn="$CERT_CN" 'index($0, cn) > 0 {print $2; exit}' || true)"
if [[ -z "$VERIFIED_HASH" ]]; then
    echo "Certificate imported, but not yet listed as a valid code-signing identity." >&2
    echo "Check Keychain Access -> login -> '$CERT_CN' trust settings." >&2
    exit 1
fi

echo "Ready: $CERT_CN ($VERIFIED_HASH)"
echo "Install with persistent CDHash signing:"
echo "  ./scripts/install-agent.sh"
