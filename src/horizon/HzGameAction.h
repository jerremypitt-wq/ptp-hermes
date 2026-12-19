#pragma once
#include "HzGameGrantP256.h"
#include "IHzRadioRx.h"

namespace HzGameGrant {
inline bool readHex(const char *text, uint8_t *bytes, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        uint8_t value = 0;
        for (size_t j = 0; j < 2; ++j) {
            const char c = *text++;
            if (c >= '0' && c <= '9') value = uint8_t(value * 16 + c - '0');
            else if (c >= 'a' && c <= 'f') value = uint8_t(value * 16 + c - 'a' + 10);
            else return false;
        }
        bytes[i] = value;
    }
    return true;
}

// The callback must atomically match the current signed serial, compare the
// per-operation sequence and durably advance it. No execution before success.
// The returned payload borrows the synchronous receive buffer.
template <typename Consume>
const char *authorizeText(const HzRxText &rx, uint8_t channel, Capability expected,
                          const Context &installed, const PinnedP256 &anchor,
                          const uint8_t *grant, size_t size, const Consume &consume)
{
    const auto &auth = rx.transportAuth;
    if (rx.restored || rx.to != UINT32_MAX || rx.channel != channel || rx.from != installed.node ||
        !rx.text || !auth.signatureVerified || auth.portnum != 1 || !auth.senderPublicKey ||
        auth.senderPublicKeySize != 32 || !nonzero(auth.senderPublicKey, 32) || !installed.lastSerial)
        return nullptr;
    uint8_t fingerprint[32];
    if (mbedtls_sha256(auth.senderPublicKey, 32, fingerprint, 0) ||
        memcmp(fingerprint, installed.fingerprint, sizeof(fingerprint)))
        return nullptr;
    // HZC1:<game 32>:<serial 16>:<op 2>:<sequence 16>:<payload>
    const char *s = rx.text;
    if (strlen(s) <= 75 || memcmp(s, "HZC1:", 5) || s[37] != ':' || s[54] != ':' ||
        s[57] != ':' || s[74] != ':')
        return nullptr;
    uint8_t game[16], serial[8], op, seq[8];
    if (!readHex(s + 5, game, 16) || memcmp(game, installed.game, 16) ||
        !readHex(s + 38, serial, 8) || number(serial, 8) != installed.lastSerial ||
        !readHex(s + 55, &op, 1) || op != uint8_t(expected) || !op || op > 8 || (op & (op - 1)) ||
        !readHex(s + 58, seq, 8) || !number(seq, 8))
        return nullptr;
    Context ctx = installed;
    ctx.lastSerial = 0; // verify the installed record, then require exact serial equality
    Record active;
    if (!candidate(grant, size, ctx, anchor, active) || active.revoked ||
        active.serial != installed.lastSerial || !(active.permissions & op))
        return nullptr;
    return consume(installed, expected, number(seq, 8)) ? s + 75 : nullptr;
}
} // namespace HzGameGrant
