#pragma once
#include "horizon/HzWalletWire.h"
#include "horizon/HzWalletFlight.h"

namespace HzWallet {
// DeviceUI processes QueueStatus and view callbacks on its event loop.
// This hint only paces optional work. It cannot change a payment outcome.
class QueuePressure {
    uint32_t observed_ = 0;
    bool low_ = false;
  public:
    void observe(uint32_t now, unsigned freeSlots, unsigned capacity) noexcept {
        if (!capacity || freeSlots > capacity) return;
        observed_ = now;
        low_ = freeSlots <= (capacity >= 4 ? 1u : 0u);
    }
    bool defer(uint32_t now) noexcept {
        // QueueStatus is lossy. Never keep a stale busy flag indefinitely.
        if (low_ && uint32_t(now - observed_) >= 5000u) low_ = false;
        return low_;
    }
};
inline QueuePressure &queuePressure() {
    static QueuePressure pressure;
    return pressure;
}

// Volatile pacing only. Eviction or reboot may shorten a delay, but never
// settles, rejects or releases a transaction. The ledger remains authoritative.
class RetryWindow {
    struct Slot {
        TxId id{};
        uint32_t receiver = 0;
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
            if (s.wait && s.receiver == packet.receiver && sameId(s.id, packet.id) && s.phase == recoveryPhase(packet.type))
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
            if (s.wait && s.receiver == packet.receiver && sameId(s.id, packet.id)) {
                slot = &s;
                break;
            }
            if (!s.wait || (slot->wait && uint32_t(now - s.sent) > uint32_t(now - slot->sent)))
                slot = &s;
        }
        // Defer recovery after a direct send to give transport retries time.
        // On refusal give the queue more time to drain. Do not retry in a burst.
        const bool repeat = slot->wait && slot->receiver == packet.receiver && sameId(slot->id, packet.id) && slot->phase == phase;
        uint32_t delay = repeat ? slot->wait * 2u : 15000u;
        if (!queued && delay < 30000u) delay = 30000u;
        // Spread synchronized retries across two recovery ticks. Keep the
        // upper bound and never shorten the transport grace period.
        uint32_t mix = packet.receiver ^ packet.sender ^ now;
        for (auto byte : packet.id.bytes) mix = (mix ^ byte) * 16777619u;
        if (packet.receiver && delay < 120000u) delay += mix % 10000u;
        *slot = {packet.id, packet.receiver, now, delay > 120000u ? 120000u : delay, phase};
    }
};
} // namespace HzWallet
