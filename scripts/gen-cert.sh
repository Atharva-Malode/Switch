#!/bin/sh
# gen-cert.sh - make a self-signed TLS certificate for QuicKVM on macOS/Linux.
#
# Output: certs/cert.pem + certs/key.pem. The macOS build of MsQuic uses OpenSSL
# (quictls), which loads PEM files directly (QUIC_CREDENTIAL_TYPE_CERTIFICATE_FILE).
# The Windows server uses a cert from the Windows store instead: see gen-cert.ps1.
set -e
cd "$(dirname "$0")/.."
mkdir -p certs

openssl req -x509 -newkey rsa:2048 -sha256 -nodes -days 730 \
    -subj "/CN=quickvm" \
    -keyout certs/key.pem -out certs/cert.pem

echo "Wrote certs/cert.pem and certs/key.pem"
