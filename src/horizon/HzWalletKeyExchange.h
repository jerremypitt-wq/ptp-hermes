#pragma once
#include "horizon/HzWalletFlight.h"
#include <atomic>
#include <stdint.h>

namespace HzWallet {
// UI requests publication of OUR normal NodeInfo. No key material or packet
// pointers cross tasks. Only the mesh loop may call NodeInfoModule.
class KeyAnnouncement {
    static constexpr uint32_t kForget = 1u << 31;
    std::atomic<uint32_t> requested_{0};
    std::atomic<uint32_t> probeRequest_{0};
    uint32_t started_ = 0, last_ = 0;
    uint16_t pending_ = 0, probePending_ = 0;
    bool attempted_ = false, sent_ = false;

  public:
    // Inbound HZKQ and durable recovery can outlive our own preflight.
    // Cancelling that preflight must not discard an independent reply.
    void request(uint8_t channel) { requested_.store(1u + channel); }
    void requestProbe(uint8_t channel) { probeRequest_.store(1u + channel); }
    void cancelProbe() { probeRequest_.store(kForget); }
    void forgetNetwork() { requested_.store(kForget); cancelProbe(); }

    template <class Publish>
    void poll(uint32_t now, Publish publish)
    {
        // Only the mesh task mutates the pending slots. An idle loop does
        // not touch the flight table or acquire its mutex.
        const auto request = requested_.load() ? requested_.exchange(0) : 0u;
        if (request == kForget) {
            pending_ = 0;
        } else if (request) {
            pending_ = request;
            started_ = now;
        }
        const auto probe = probeRequest_.load() ? probeRequest_.exchange(0) : 0u;
        if (probe) probePending_ = probe == kForget ? 0u : probe;
        if (pending_ && uint32_t(now - started_) >= 85000u) pending_ = 0;
        if (!pending_ && !probePending_) return;
        if (attempted_ && uint32_t(now - last_) < (sent_ ? 60000u : 5000u)) return;
        if (probePending_) {
            const auto window = flights().probe();
            // The radio may have started TX after poll's clock sample.
            if (window.peer && int32_t(now - window.since) < 0) return;
            if (!window.peer || window.expired(now)) probePending_ = 0;
        }
        const auto channel = pending_ ? pending_ : probePending_;
        if (!channel) return;
        last_ = now;
        attempted_ = true;
        sent_ = publish(static_cast<uint8_t>(channel - 1));
        if (sent_) {
            if (channel == pending_) pending_ = 0;
            if (channel == probePending_) probePending_ = 0;
        }
    }
};

inline KeyAnnouncement &keyAnnouncement()
{
    static KeyAnnouncement mailbox;
    return mailbox;
}
} // namespace HzWallet
