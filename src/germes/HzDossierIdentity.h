#pragma once
// Stable dossier identity wire contract. Presentation labels are deliberately
// absent from this payload: profiles may rename them independently.
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace HzDossierIdentity {
constexpr const char *kPrefix = "GM:DOSSIER2:";
constexpr size_t kPrefixSize = sizeof("GM:DOSSIER2:") - 1;
constexpr size_t kKeyMax = 63;
constexpr size_t kCallsignMax = 39;
constexpr size_t kPayloadMax = 220;

struct Beacon {
    char rankId[kKeyMax + 1] = {};
    char groupId[kKeyMax + 1] = {};
    uint32_t epoch = 0;
    char callsign[kCallsignMax + 1] = {};
};

inline bool validKey(const char *s, size_t n)
{
    if (!s || n == 0 || n > kKeyMax) return false;
    for (size_t i = 0; i < n; ++i) {
        const char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '.' || c == '_' || c == '-')) return false;
    }
    return true;
}

inline bool parseUnsigned(const char *begin, const char *end, uint32_t &out)
{
    if (!begin || !end || begin >= end) return false;
    uint32_t value = 0;
    for (const char *p = begin; p < end; ++p) {
        if (*p < '0' || *p > '9') return false;
        const uint32_t digit = static_cast<uint32_t>(*p - '0');
        if (value > (UINT32_MAX - digit) / 10u) return false;
        value = value * 10u + digit;
    }
    out = value;
    return true;
}

// Decode only the new stable-key envelope. Legacy GM:DOSSIER is intentionally
// handled by the existing compatibility parser, not guessed here.
inline bool decode(const char *text, Beacon &out)
{
    if (!text || strncmp(text, kPrefix, kPrefixSize) != 0) return false;
    const size_t total = strlen(text);
    if (total <= kPrefixSize || total > kPayloadMax) return false;
    const char *rank = text + kPrefixSize;
    const char *rankEnd = strchr(rank, ':');
    if (!rankEnd || !validKey(rank, static_cast<size_t>(rankEnd - rank))) return false;
    const char *group = rankEnd + 1;
    const char *groupEnd = strchr(group, ':');
    if (!groupEnd || !validKey(group, static_cast<size_t>(groupEnd - group))) return false;
    const char *epoch = groupEnd + 1;
    const char *epochEnd = strchr(epoch, ':');
    if (!epochEnd) return false;
    uint32_t parsedEpoch = 0;
    if (!parseUnsigned(epoch, epochEnd, parsedEpoch)) return false;
    const char *call = epochEnd + 1;
    const size_t callLen = total - static_cast<size_t>(call - text);
    if (callLen == 0 || callLen > kCallsignMax) return false;
    for (size_t i = 0; i < callLen; ++i)
        if (call[i] == '\r' || call[i] == '\n' || call[i] == '\0') return false;
    Beacon candidate;
    memcpy(candidate.rankId, rank, static_cast<size_t>(rankEnd - rank));
    memcpy(candidate.groupId, group, static_cast<size_t>(groupEnd - group));
    candidate.epoch = parsedEpoch;
    memcpy(candidate.callsign, call, callLen);
    candidate.callsign[callLen] = '\0';
    out = candidate;
    return true;
}

inline bool encode(char *dst, size_t capacity, const char *rankId, const char *groupId,
                   uint32_t epoch, const char *callsign)
{
    if (!dst || capacity == 0 || !rankId || !groupId || !callsign) return false;
    const size_t rankLen = strlen(rankId), groupLen = strlen(groupId), callLen = strlen(callsign);
    if (!validKey(rankId, rankLen) || !validKey(groupId, groupLen) ||
        callLen == 0 || callLen > kCallsignMax) return false;
    for (size_t i = 0; i < callLen; ++i)
        if (callsign[i] == '\r' || callsign[i] == '\n') return false;
    const int written = snprintf(dst, capacity, "%s%s:%s:%lu:%s", kPrefix,
                                rankId, groupId, static_cast<unsigned long>(epoch), callsign);
    return written > 0 && static_cast<size_t>(written) < capacity &&
           static_cast<size_t>(written) <= kPayloadMax;
}
} // namespace HzDossierIdentity
