#pragma once
// Offline game policy codec. Never use a packet-supplied key as a trust anchor.
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace HzGameGrant {
constexpr size_t Header = 116, Signature = 64, MaxPacket = Header + 126 + Signature;
enum class Capability : uint8_t { Announce = 1, Publish = 2, EditAny = 4, DeleteAny = 8 };
struct Record {
    uint64_t serial = 0, issued = 0, expires = 0;
    uint8_t permissions = 0;
    bool revoked = false;
    char rank[64]{}, group[64]{};
};
struct Context {
    uint8_t game[16]{};
    uint32_t node = 0;
    uint8_t fingerprint[32]{}; // obtained from the independently verified sender
    uint64_t lastSerial = 0, trustedNow = 0;
};
inline uint64_t number(const uint8_t *p, size_t count)
{
    uint64_t n = 0;
    while (count--) n = (n << 8) | *p++;
    return n;
}
inline bool nonzero(const uint8_t *p, size_t count)
{
    while (count--) if (*p++) return true;
    return false;
}
inline bool key(const uint8_t *p, size_t count)
{
    if (!count || count > 63) return false;
    while (count--) {
        const uint8_t c = *p++;
        if (!(('a' <= c && c <= 'z') || ('0' <= c && c <= '9') || c == '.' || c == '_' || c == '-'))
            return false;
    }
    return true;
}
// Verifier must check both keyId and the signature against the pinned anchor.
// Result is a candidate only. Persist serial and state together before use.
template <typename Verifier>
bool candidate(const uint8_t *p, size_t size, const Context &ctx, const Verifier &verify, Record &out)
{
    out = {};
    if (!p || size < Header + Signature || size > MaxPacket || memcmp(p, "HZG1", 4) ||
        (p[4] != 1 && p[4] != 2) || !ctx.trustedNow || !ctx.node || ctx.node == UINT32_MAX ||
        !nonzero(ctx.game, 16) || !nonzero(ctx.fingerprint, 32) || memcmp(p + 5, ctx.game, 16) ||
        number(p + 53, 4) != ctx.node || memcmp(p + 57, ctx.fingerprint, 32))
        return false;
    const size_t rank = p[114], group = p[115];
    if (size != Header + rank + group + Signature) return false;
    const uint64_t serial = number(p + 89, 8), issued = number(p + 97, 8), expires = number(p + 105, 8);
    if (serial <= ctx.lastSerial || !issued || issued > ctx.trustedNow || (p[113] & 0xf0))
        return false;
    if (p[4] == 2) {
        if (rank || group || expires || p[113]) return false;
    } else if (expires <= ctx.trustedNow || !key(p + Header, rank) || !key(p + Header + rank, group))
        return false;
    if (!verify(p, size - Signature, p + 21, p + size - Signature)) return false;
    out.serial = serial;
    out.issued = issued;
    out.expires = expires;
    out.permissions = p[113];
    out.revoked = p[4] == 2;
    memcpy(out.rank, p + Header, rank);
    memcpy(out.group, p + Header + rank, group);
    return true;
}
} // namespace HzGameGrant
