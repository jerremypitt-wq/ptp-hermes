#pragma once
#include <stdint.h>

// Snapshot the same clock for an entire list and use it for new receptions.
struct HzNodeActivity {
    // Normal announcements are 15 minutes apart. Leave five minutes
    // for a busy channel without adding transmissions. Last second inclusive.
    static constexpr uint32_t lastOnlineSecond = 20u * 60u - 1;
    uint32_t now;
    uint32_t onlineWindow;

    bool heardWithin(uint32_t heard, uint32_t seconds) const {
        // Preserve the clockless fallback until a reference becomes available.
        return heard && (!now || (heard <= now && now - heard <= seconds));
    }
    bool online(uint32_t heard) const { return heardWithin(heard, onlineWindow); }
};

// The list may change solely because a contact ages out, with no RX event.
// Track just the first change. No extra task, timer or node traversal.
struct HzContactRefresh {
    uint32_t listedAt = 0, next = 0;
    void reset(uint32_t now) { listedAt = now; next = 0; }
    void watch(uint32_t heard, uint32_t window) {
        if (!listedAt || !heard) return;
        const uint64_t change = heard > listedAt ? heard : uint64_t(heard) + window + 1;
        if (change > listedAt && change <= UINT32_MAX && (!next || change < next))
            next = uint32_t(change);
    }
    // Boundaries match fmtLastHeard. A text change never rebuilds buttons.
    void watchText(uint32_t heard) {
        if (!listedAt || !heard) return;
        const uint32_t age = heard > listedAt ? 0 : listedAt - heard;
        const uint32_t unit = age < 3600 ? 60 : age < 86400 ? 3600 : 86400;
        watch(heard, age < 90 ? 89 : age - age % unit + unit - 1);
    }
    bool due(uint32_t now) const {
        return (!listedAt && now) || now < listedAt || (next && now >= next);
    }
};
