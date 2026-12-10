#pragma once

#include <cstring>
#include "HzWalletWire.h"

namespace HzWallet {

constexpr uint32_t kPresenceLifetimeMs = 20 * 60 * 1000;
constexpr size_t kPresenceCapacity = 64;
constexpr size_t kPresenceWireSize = 14;
constexpr uint8_t kPresenceMagic[] = {'H', 'Z', 'W', 'P', 1};

inline void encodePresence(uint8_t (&bytes)[kPresenceWireSize], uint64_t economy, bool request)
{
    memcpy(bytes, kPresenceMagic, sizeof(kPresenceMagic));
    bytes[sizeof(kPresenceMagic)] = request ? 1 : 0;
    wirePut64(bytes + sizeof(kPresenceMagic) + 1, economy);
}

inline bool decodePresence(const uint8_t *bytes, size_t size, uint64_t &economy, bool &request)
{
    if (!bytes || size != kPresenceWireSize || memcmp(bytes, kPresenceMagic, sizeof(kPresenceMagic)))
        return false;
    if (bytes[sizeof(kPresenceMagic)] > 1) return false;
    request = bytes[sizeof(kPresenceMagic)] != 0;
    economy = wireGet64(bytes + sizeof(kPresenceMagic) + 1);
    return true;
}

class RecipientDirectory
{
public:
    void observe(uint32_t node, uint64_t economy, uint32_t now)
    {
        if (!node || node == UINT32_MAX) return;
        Entry *slot = &entries_[0];
        for (auto &entry : entries_) {
            if (entry.node == node) {
                slot = &entry;
                break;
            }
            if (!entry.node || (slot->node && now - entry.seen > now - slot->seen))
                slot = &entry;
        }
        if (economy || slot->node == node)
            *slot = economy ? Entry{node, now, economy} : Entry{};
    }

    bool contains(uint32_t node, uint64_t economy, uint32_t now) const
    {
        if (!node || !economy) return false;
        for (const auto &entry : entries_)
            if (entry.node == node)
                return entry.economy == economy && now - entry.seen < kPresenceLifetimeMs;
        return false;
    }

    template <typename Visitor>
    void visit(uint64_t economy, uint32_t now, const Visitor &visitor) const
    {
        if (!economy) return;
        for (const auto &entry : entries_)
            if (entry.node && entry.economy == economy && now - entry.seen < kPresenceLifetimeMs)
                visitor(entry.node);
    }

private:
    struct Entry {
        uint32_t node = 0;
        uint32_t seen = 0;
        uint64_t economy = 0;
    };
    Entry entries_[kPresenceCapacity]{};
};

} // namespace HzWallet
