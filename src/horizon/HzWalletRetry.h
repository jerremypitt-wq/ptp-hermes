#pragma once
#include "horizon/HzWalletWire.h"

namespace HzWallet {
// Volatile pacing only. Eviction or reboot may shorten a delay, but never
// settles, rejects or releases a transaction. The ledger remains authoritative.
class RetryWindow {
    struct Slot {
        TxId id{};
        uint32_t sent = 0;
        uint32_t wait = 0;
        Message phase{};
    };
    Slot slots_[16]{};

    static Message recoveryPhase(Message message)
    {
        return message == Message::Commit ? Message::StatusQuery : message;
    }

  public:
    bool due(const WirePacket &packet, uint32_t now) const
    {
        for (const auto &s : slots_)
            if (s.wait && sameId(s.id, packet.id) && s.phase == recoveryPhase(packet.type))
                return uint32_t(now - s.sent) >= s.wait;
        return true;
    }

    void attempted(const WirePacket &packet, uint32_t now, bool queued)
    {
        const auto phase = recoveryPhase(packet.type);
        if (phase != Message::Prepare && phase != Message::StatusQuery &&
            phase != Message::Ready && phase != Message::Receipt) return;
        Slot *slot = &slots_[0];
        for (auto &s : slots_) {
            if (s.wait && sameId(s.id, packet.id)) {
                slot = &s;
                break;
            }
            if (!s.wait || (slot->wait && uint32_t(now - s.sent) > uint32_t(now - slot->sent)))
                slot = &s;
        }
        // Defer recovery after a direct send to give transport retries time.
        // On refusal give the queue more time to drain. Do not retry in a burst.
        const bool repeat = slot->wait && sameId(slot->id, packet.id) && slot->phase == phase;
        uint32_t delay = repeat ? slot->wait * 2u : 15000u;
        if (!queued && delay < 30000u) delay = 30000u;
        *slot = {packet.id, now, delay > 120000u ? 120000u : delay, phase};
    }
};
} // namespace HzWallet
