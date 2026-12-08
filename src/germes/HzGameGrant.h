#pragma once

#include <stddef.h>
#include <stdint.h>

// Canonical organizer-signed grant v1. The wire representation is binary;
// all integers are big-endian and the final 64 bytes are raw ECDSA r || s.
namespace HzGameGrant {

constexpr uint8_t kVersion = 1;
constexpr size_t kGameIdSize = 16;
constexpr size_t kKeyIdSize = 32;
constexpr size_t kFingerprintSize = 32;
constexpr size_t kSignatureSize = 64;
constexpr size_t kMaxStableIdSize = 24;
constexpr size_t kMaxCapabilities = 3;
constexpr size_t kMaxWireSize = 219;

enum Capability : uint8_t {
    ChatAnnouncementsSend = 1,
    MapPoiPublishGlobal = 2,
    MapPoiDeleteAny = 3,
};

struct Grant {
    uint8_t gameId[kGameIdSize]{};
    uint8_t issuerKeyId[kKeyIdSize]{};
    uint32_t subjectNodeId = 0;
    uint8_t subjectFingerprint[kFingerprintSize]{};
    uint32_t serial = 0;
    uint32_t issuedAt = 0;
    uint32_t expiresAt = 0;
    char rankId[kMaxStableIdSize + 1]{};
    char groupId[kMaxStableIdSize + 1]{};
    uint8_t capabilities[kMaxCapabilities]{};
    uint8_t capabilityCount = 0;
    const uint8_t *signedBytes = nullptr;
    size_t signedSize = 0;
    uint8_t signature[kSignatureSize]{};
};

enum class Error : uint8_t {
    None,
    InvalidArgument,
    TooLarge,
    BadMagic,
    UnsupportedVersion,
    Truncated,
    InvalidField,
    UnknownCapability,
    NonCanonical,
    SignatureRejected,
    WrongGame,
    WrongSubject,
    WrongIssuer,
    NotYetValid,
    Expired,
};

using SignatureVerifier = bool (*)(void *context, const uint8_t publicKey65[65],
                                   const uint8_t *message, size_t messageSize,
                                   const uint8_t signature64[64]);
using PublicKeyIdCalculator = bool (*)(const uint8_t publicKey65[65], uint8_t out32[32]);

bool decode(const uint8_t *wire, size_t wireSize, Grant &out, Error *error = nullptr);
bool verify(const Grant &grant, const uint8_t issuerPublicKey65[65],
            const uint8_t expectedGameId[16], uint32_t expectedNodeId,
            const uint8_t expectedSubjectFingerprint[32], uint32_t trustedNow,
            SignatureVerifier verifier, PublicKeyIdCalculator keyIdCalculator,
            void *verifierContext = nullptr, Error *error = nullptr);

const char *errorName(Error error);

} // namespace HzGameGrant
