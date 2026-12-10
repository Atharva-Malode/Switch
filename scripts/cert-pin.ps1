# cert-pin.ps1 - print the server certificate's SHA-256 fingerprint ("pin") on Windows.
#
# The Mac client checks the server against this fingerprint (certificate pinning),
# so a man-in-the-middle with a different certificate is refused. Copy the value to
# the Mac as certs/server.pin (or pass it with --pin).
#
# Usage:  powershell -ExecutionPolicy Bypass -File scripts\cert-pin.ps1
# Also writes it to certs\server.pin here, so `quickvm demo` on this PC uses it too.

$ErrorActionPreference = "Stop"
$certDir = Join-Path $PSScriptRoot "..\certs"
$thumb = (Get-Content (Join-Path $certDir "server.thumbprint") -Raw).Trim()
$cert = Get-Item "Cert:\CurrentUser\My\$thumb"

# SHA-256 over the certificate's DER bytes: exactly what the client hashes.
$sha = [System.Security.Cryptography.SHA256]::Create()
$pin = ($sha.ComputeHash($cert.RawData) | ForEach-Object { $_.ToString("X2") }) -join ""

$pinFile = [System.IO.Path]::GetFullPath((Join-Path $certDir "server.pin"))
[System.IO.File]::WriteAllText($pinFile, $pin)
Write-Host "Server certificate SHA-256 (pin): $pin"
Write-Host "Saved to $pinFile"
Write-Host ""
Write-Host "On the Mac, in the project folder:"
Write-Host "  mkdir -p certs && echo $pin > certs/server.pin"
