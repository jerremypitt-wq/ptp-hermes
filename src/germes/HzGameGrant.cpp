#include "germes_target.h"
#include "germes/HzGameGrant.h"
#include <string.h>

namespace HzGameGrant {
namespace {
constexpr uint8_t kMagic[4] = {'H', 'Z', 'G', 'A'};

void setError(Error *out, Error value)
{
    if (out)
        *out = value;
}

bool allZero(const uint8_t *data, size_t size)
{
    uint8_t combined = 0;
    for (size_t i = 0; i < size; ++i)
        combined |= data[i];
    return combined == 0;
}

uint32_t readU32(const uint8_t *p)
{
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

bool stableId(const uint8_t *data, size_t size)
{
    if (!data || size == 0 || size > kMaxStableIdSize || data[0] == '.' || data[size - 1] == '.')
        return false;
    for (size_t i = 0; i < size; ++i) {
        const uint8_t c = data[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '.' || c == '_' || c == '-'))
            return false;
    }
    return true;
}

bool knownCapability(uint8_t value)
{
    return value == ChatAnnouncementsSend || value == MapPoiPublishGlobal || value == MapPoiDeleteAny;
}

bool readStableId(const uint8_t *&cursor, const uint8_t *end, char *out, size_t capacity,
                  bool optional)
{
    if (cursor >= end)
        return false;
    const size_t size = *cursor++;
    if (size == 0 && optional) {
        out[0] = '\0';
        return true;
    }
    if (size == 0 || size >= capacity || static_cast<size_t>(end - cursor) < size ||
        !stableId(cursor, size))
        return false;
    memcpy(out, cursor, size);
    out[size] = '\0';
    cursor += size;
    return true;
}
} // namespace

bool decode(const uint8_t *wire, size_t wireSize, Grant &out, Error *error)
{
    out = Grant{};
    setError(error, Error::InvalidArgument);
    if (!wire)
        return false;
    if (wireSize > kMaxWireSize) {
        setError(error, Error::TooLarge);
        return false;
    }
    constexpr size_t kFixedBeforeIds = 4 + 1 + 16 + 32 + 4 + 32 + 4 + 4 + 4;
    if (wireSize < kFixedBeforeIds + 1 + 1 + 1 + 1 + kSignatureSize) {
        setError(error, Error::Truncated);
        return false;
    }
    if (memcmp(wire, kMagic, sizeof(kMagic)) != 0) {
        setError(error, Error::BadMagic);
        return false;
    }
    if (wire[4] != kVersion) {
        setError(error, Error::UnsupportedVersion);
        return false;
    }

    const uint8_t *cursor = wire + 5;
    const uint8_t *end = wire + wireSize - kSignatureSize;
    memcpy(out.gameId, cursor, sizeof(out.gameId)); cursor += sizeof(out.gameId);
    memcpy(out.issuerKeyId, cursor, sizeof(out.issuerKeyId)); cursor += sizeof(out.issuerKeyId);
    out.subjectNodeId = readU32(cursor); cursor += 4;
    memcpy(out.subjectFingerprint, cursor, sizeof(out.subjectFingerprint)); cursor += sizeof(out.subjectFingerprint);
    out.serial = readU32(cursor); cursor += 4;
    out.issuedAt = readU32(cursor); cursor += 4;
    out.expiresAt = readU32(cursor); cursor += 4;

    if (!readStableId(cursor, end, out.rankId, sizeof(out.rankId), false) ||
        !readStableId(cursor, end, out.groupId, sizeof(out.groupId), true) ||
        cursor >= end) {
        setError(error, Error::InvalidField);
        return false;
    }
    out.capabilityCount = *cursor++;
    if (out.capabilityCount == 0 || out.capabilityCount > kMaxCapabilities) {
        setError(error, Error::InvalidField);
        return false;
    }
    const size_t remainingCapabilities = static_cast<size_t>(end - cursor);
    if (remainingCapabilities < out.capabilityCount) {
        setError(error, Error::Truncated);
        return false;
    }
    if (remainingCapabilities > out.capabilityCount) {
        setError(error, Error::NonCanonical);
        return false;
    }
    uint8_t previous = 0;
    for (size_t i = 0; i < out.capabilityCount; ++i) {
        const uint8_t capability = *cursor++;
        if (!knownCapability(capability)) {
            setError(error, Error::UnknownCapability);
            return false;
        }
        if (capability <= previous) {
            setError(error, Error::NonCanonical);
            return false;
        }
        previous = capability;
        out.capabilities[i] = capability;
    }

    if (cursor != end || allZero(out.gameId, sizeof(out.gameId)) ||
        allZero(out.issuerKeyId, sizeof(out.issuerKeyId)) || out.subjectNodeId == 0 ||
        allZero(out.subjectFingerprint, sizeof(out.subjectFingerprint)) || out.serial == 0 ||
        out.issuedAt == 0 || out.expiresAt <= out.issuedAt) {
        setError(error, Error::InvalidField);
        return false;
    }

    out.signedBytes = wire;
    out.signedSize = static_cast<size_t>(end - wire);
    memcpy(out.signature, end, sizeof(out.signature));
    setError(error, Error::None);
    return true;
}

bool verify(const Grant &grant, const uint8_t issuerPublicKey65[65],
            const uint8_t expectedGameId[16], uint32_t expectedNodeId,
            const uint8_t expectedSubjectFingerprint[32], uint32_t trustedNow,
            SignatureVerifier verifier, PublicKeyIdCalculator keyIdCalculator,
            void *verifierContext, Error *error)
{
    setError(error, Error::InvalidArgument);
    if (!issuerPublicKey65 || !expectedGameId || !expectedSubjectFingerprint || !verifier ||
        !keyIdCalculator || !grant.signedBytes || !grant.signedSize) {
        return false;
    }
    if (memcmp(grant.gameId, expectedGameId, kGameIdSize) != 0) {
        setError(error, Error::WrongGame);
        return false;
    }
    if (grant.subjectNodeId != expectedNodeId ||
        memcmp(grant.subjectFingerprint, expectedSubjectFingerprint, kFingerprintSize) != 0) {
        setError(error, Error::WrongSubject);
        return false;
    }
    uint8_t calculatedKeyId[kKeyIdSize]{};
    if (!keyIdCalculator(issuerPublicKey65, calculatedKeyId) ||
        memcmp(grant.issuerKeyId, calculatedKeyId, sizeof(calculatedKeyId)) != 0) {
        setError(error, Error::WrongIssuer);
        return false;
    }
    if (trustedNow == 0 || trustedNow < grant.issuedAt) {
        setError(error, Error::NotYetValid);
        return false;
    }
    if (trustedNow >= grant.expiresAt) {
        setError(error, Error::Expired);
        return false;
    }
    if (!verifier(verifierContext, issuerPublicKey65, grant.signedBytes, grant.signedSize, grant.signature)) {
        setError(error, Error::SignatureRejected);
        return false;
    }
    setError(error, Error::None);
    return true;
}

const char *errorName(Error error)
{
    switch (error) {
    case Error::None: return "none";
    case Error::InvalidArgument: return "invalid argument";
    case Error::TooLarge: return "grant too large";
    case Error::BadMagic: return "bad magic";
    case Error::UnsupportedVersion: return "unsupported version";
    case Error::Truncated: return "truncated grant";
    case Error::InvalidField: return "invalid field";
    case Error::UnknownCapability: return "unknown capability";
    case Error::NonCanonical: return "non-canonical encoding";
    case Error::SignatureRejected: return "signature rejected";
    case Error::WrongGame: return "wrong game";
    case Error::WrongSubject: return "wrong subject";
    case Error::WrongIssuer: return "wrong issuer";
    case Error::NotYetValid: return "not yet valid";
    case Error::Expired: return "expired";
    }
    return "unknown";
}
} // namespace HzGameGrant
