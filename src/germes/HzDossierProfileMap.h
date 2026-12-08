#pragma once
// Local presentation mapping for stable profile identities.
// Unknown group IDs are intentionally not translated to a numeric local group:
// numeric indices are profile-local and may represent unrelated factions.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "germes/HzDossierIdentity.h"
#include "germes/HzDossierProfileRuntime.h"

namespace HzDossierProfileMap {
inline bool rankKnown(const char *key, uint8_t &index)
{
    if (!key || !HzDossierIdentity::validKey(key, strlen(key))) return false;
    if (HzDossierProfileRuntime::loaded())
        return HzDossierProfileRuntime::rankIndexForKey(key, index);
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
    if (!out || capacity == 0) return false;
    if (HzDossierProfileRuntime::loaded()) {
        const char *profileId = HzDossierProfileRuntime::rankId(index);
        if (!profileId) return false;
        const int length = snprintf(out, capacity, "%s", profileId);
        return length > 0 && static_cast<size_t>(length) < capacity;
    }
    if (index >= 4) return false;
    const int n = snprintf(out, capacity, "rank.%u", (unsigned)index);
    return n > 0 && static_cast<size_t>(n) < capacity;
}

inline bool groupKey(uint8_t index, char *out, size_t capacity)
{
    if (!out || capacity == 0) return false;
    if (HzDossierProfileRuntime::loaded()) {
        const char *profileId = HzDossierProfileRuntime::groupId(index);
        if (!profileId) return false;
        const int length = snprintf(out, capacity, "%s", profileId);
        return length > 0 && static_cast<size_t>(length) < capacity;
    }
    if (index >= 10) return false;
    const int n = snprintf(out, capacity, "group.hermes.%u", (unsigned)index);
    return n > 0 && static_cast<size_t>(n) < capacity;
}

inline bool groupIndex(const char *key, uint8_t &index)
{
    if (!key || !HzDossierIdentity::validKey(key, strlen(key))) return false;
    if (HzDossierProfileRuntime::loaded())
        return HzDossierProfileRuntime::groupIndexForKey(key, index);
    static const char prefix[] = "group.hermes.";
    if (strncmp(key, prefix, sizeof(prefix) - 1) != 0) return false;
    const char *number = key + sizeof(prefix) - 1;
    if (!*number) return false;
    unsigned value = 0;
    for (const char *p = number; *p; ++p) {
        if (*p < '0' || *p > '9') return false;
        value = value * 10u + (unsigned)(*p - '0');
        if (value > 9) return false;
    }
    index = (uint8_t)value;
    return true;
}
} // namespace HzDossierProfileMap
