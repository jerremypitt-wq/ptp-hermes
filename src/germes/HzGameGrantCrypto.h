#pragma once

#include "germes/HzGameGrant.h"

namespace HzGameGrantCrypto {

// SHA-256 of the canonical SEC1 uncompressed P-256 public key (65 bytes).
bool publicKeyId(const uint8_t publicKey65[65], uint8_t out32[32]);

// Verify raw fixed-width ECDSA signature r || s over SHA-256(message).
// Rejects non-canonical high-S signatures to keep one wire representation.
bool verifyP256(void *context, const uint8_t publicKey65[65],
                const uint8_t *message, size_t messageSize,
                const uint8_t signature64[64]);

} // namespace HzGameGrantCrypto
