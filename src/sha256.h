// sha256.h - SHA-256 (FIPS 180-4), used to fingerprint the server's certificate.
// Small and dependency-free, so pinning works the same with Schannel and OpenSSL builds.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

std::array<uint8_t, 32> sha256(const uint8_t* data, size_t len);

// Uppercase hex, no separators: "BA7816BF..."
std::string toHex(const uint8_t* data, size_t len);

// Normalizes a fingerprint the user typed: drops ':' ' ' '-' and uppercases.
std::string normalizeFingerprint(const std::string& text);
