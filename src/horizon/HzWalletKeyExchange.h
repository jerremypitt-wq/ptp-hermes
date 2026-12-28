#pragma once
#include <atomic>
#include <stdint.h>

namespace HzWallet {
// UI requests publication of OUR normal NodeInfo. No key material or packet
// pointers cross tasks. Only the mesh loop may call NodeInfoModule.
class KeyAnnouncement {
    static constexpr uint32_t kForget = 1u << 31;
    std::atomic<uint32_t> requested_{0};
    uint32_t started_ = 0, last_ = 0;
    uint16_t pending_ = 0;
    bool attempted_ = false, sent_ = false;

  public:
    // Latest UI event wins. Every request replaces the old channel and
    // renews the publication window without resetting the rate limit.
    void request(uint8_t channel) { requested_.store(1u + channel); }
    void forgetNetwork() { requested_.store(kForget); }

    template <class Publish>
    void poll(uint32_t now, Publish publish)
    {
        // An idle loop needs only a load. Only the mesh task mutates pending_.
        const auto request = requested_.load() ? requested_.exchange(0) : 0u;
        if (request == kForget) {
            pending_ = 0;
            return;
        }
        if (request) {
            pending_ = request;
            started_ = now;
        }
        if (!pending_) return;
        if (uint32_t(now - started_) >= 85000u) {
            pending_ = 0;
            return;
        }
        if (attempted_ && uint32_t(now - last_) < (sent_ ? 60000u : 5000u)) return;
        last_ = now;
        attempted_ = true;
        sent_ = publish(static_cast<uint8_t>(pending_ - 1));
        if (sent_) pending_ = 0;
    }
};

inline KeyAnnouncement &keyAnnouncement()
{
    static KeyAnnouncement mailbox;
    return mailbox;
}
} // namespace HzWallet
