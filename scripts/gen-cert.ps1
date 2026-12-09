# gen-cert.ps1 - make a self-signed TLS certificate for the QuicKVM server on Windows.
#
# Why the certificate store? vcpkg builds MsQuic on Windows with Schannel, the Windows
# TLS stack. That build rejects PEM files (QUIC_CREDENTIAL_TYPE_CERTIFICATE_FILE) and
# PKCS#12 blobs (it returns QUIC_STATUS_NOT_SUPPORTED). What Schannel does support is
# a certificate that lives in a Windows certificate store, found by its SHA-1
# "thumbprint" (QUIC_CREDENTIAL_TYPE_CERTIFICATE_HASH_STORE).
#
# So this script creates the cert in the current user's "My" store (no admin needed)
# and saves its thumbprint to certs\server.thumbprint, which the server reads by default.
#
# Usage:  powershell -ExecutionPolicy Bypass -File scripts\gen-cert.ps1
# Remove: Remove-Item Cert:\CurrentUser\My\<thumbprint> -DeleteKey

$ErrorActionPreference = "Stop"
$outDir = Join-Path $PSScriptRoot "..\certs"
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

$cert = New-SelfSignedCertificate `
    -Subject "CN=quickvm" -DnsName "quickvm", "localhost" `
    -KeyAlgorithm RSA -KeyLength 2048 -HashAlgorithm SHA256 `
    -NotAfter (Get-Date).AddYears(2) `
    -CertStoreLocation "Cert:\CurrentUser\My"

$thumbFile = [System.IO.Path]::GetFullPath((Join-Path $outDir "server.thumbprint"))
[System.IO.File]::WriteAllText($thumbFile, $cert.Thumbprint)

Write-Host "Created cert in Cert:\CurrentUser\My"
Write-Host "Thumbprint (SHA-1): $($cert.Thumbprint)  -> saved to $thumbFile"
