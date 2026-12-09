#pragma once
// Local presentation mapping for stable profile identities.
// Unknown group IDs are intentionally not translated to a numeric local group:
// numeric indices are profile-local and may represent unrelated factions.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "horizon/HzDossierIdentity.h"

namespace HzDossierProfileMap {
inline bool rankKnown(const char *key, uint8_t &index)
{
    if (!key || !HzDossierIdentity::validKey(key, strlen(key))) return false;
    for (uint8_t i = 0; i < 4; ++i) {
        char expected[16];
        snprintf(expected, sizeof(expected), "rank.%u", (unsigned)i);
        if (!strcmp(key, expected)) {
            index = i;
            return true;
        }
    }
    return false;
}

inline uint8_t rankIndex(const char *key)
{
    uint8_t index = 0;
    return rankKnown(key, index) ? index : 0;
}

inline bool rankKey(uint8_t index, char *out, size_t capacity)
{
    if (!out || capacity == 0 || index >= 4) return false;
    const int n = snprintf(out, capacity, "rank.%u", (unsigned)index);
    return n > 0 && static_cast<size_t>(n) < capacity;
}

inline bool groupKey(uint8_t index, char *out, size_t capacity)
{
    if (!out || capacity == 0 || index >= 10) return false;
    const int n = snprintf(out, capacity, "group.hermes.%u", (unsigned)index);
    return n > 0 && static_cast<size_t>(n) < capacity;
}

inline bool groupIndex(const char *key, uint8_t &index)
{
    if (!key || !HzDossierIdentity::validKey(key, strlen(key))) return false;
    for (uint8_t candidate = 0; candidate < 10; ++candidate) {
        char expected[sizeof("group.hermes.9")];
        if (groupKey(candidate, expected, sizeof(expected)) && !strcmp(key, expected)) {
            index = candidate;
            return true;
        }
    }
    return false;
}
} // namespace HzDossierProfileMap
