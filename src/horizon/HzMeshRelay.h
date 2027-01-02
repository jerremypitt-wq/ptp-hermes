#pragma once

#include <array>
#include <stddef.h>
#include <stdint.h>

// Internal metadata, NOT an on-air format. The eventual authenticated codec
// must bind immutable fields to the actual bytes and define how mutable relay
// metadata is protected. An advertised source/ID does not prove identity.
struct HzRelayHeader {
    uint32_t source = 0;
    uint32_t destination = 0;
    uint32_t packetId = 0;
    uint8_t hopLimit = 0;
    uint8_t hops = 0;
    bool relayAllowed = false;
};

struct HzRelayFrame {
    HzRelayHeader header;
    const uint8_t *bytes = nullptr;
    size_t size = 0;
};

struct HzRelayOffer {
    // Metadata is internal, NOT a serialized frame. A future codec must
    // construct the actual on-air bytes from this incremented header and the
    // unchanged opaque blob, and define protection for both.
    HzRelayHeader header;
    const uint8_t *bytes = nullptr; // borrowed until successful finish()
    size_t size = 0;
    uint64_t ticket = 0;
};

namespace HzMeshRelayDetail {
struct Key {
    uint32_t source = 0;
    uint32_t packetId = 0;
};
struct Entry {
    HzRelayHeader header;
    std::array<uint8_t, 255> bytes{};
    size_t size = 0;
    uint64_t readySince = 0;
    uint16_t waitMs = 0;
};
template <size_t QueueCapacity, size_t SeenCapacity> struct Storage {
    std::array<Entry, QueueCapacity> queue{};
    std::array<Key, SeenCapacity> seen{};
};
} // namespace HzMeshRelayDetail

// Experimental single-owner relay scheduler. Not connected to any radio,
// firmware UI, wire codec or crypto. No heap, OS, Meshtastic or file system.
//
// SECURITY PRECONDITION: receiveAuthenticated() is only a name/contract, NOT
// an authentication operation. Before calling it, the eventual backend must
// validate length/version, authenticate the frame and immutable metadata,
// enforce replay/peer policy, and supply an independent 0..250 ms jitter.
// It must not relay anything if verification or key provisioning is missing.
// The bounded RAM duplicate cache is neither authentication nor replay defence.
//
// Time comes from a monotonic uint64 millisecond clock for this instance;
// rollback is rejected. It is not wall time. The caller must handle resets,
// sleep and concurrent callbacks. Reconstruct the object when identity/network
// epoch changes; cancel old driver callbacks before destroying it. The RAM
// duplicate history is lost on reconstruction. Methods are not thread-safe.
// Queued entries have no TTL or priority, no best-path update, and no secure
// erasure guarantee. The 2 s gap governs relay hand-offs only, not on-air
// time, regulatory duty cycle, local-origin traffic, LBT or the radio's later
// internal scheduling.
class HzMeshRelayCore
{
  public:
    static constexpr size_t kMaxQueue = 16;
    static constexpr size_t kMaxSeen = 256;
    static constexpr size_t kMaxBytes = 255; // experimental buffer, not a wire specification
    static constexpr uint16_t kMinJitterMs = 50;
    static constexpr uint16_t kJitterSpanMs = 250;
    static constexpr uint16_t kBusyBackoffMs = 50;
    static constexpr uint16_t kRelayGapMs = 2000;
    static constexpr uint8_t kMaxHops = 7;

    enum class Admission : uint8_t {
        Queued, Duplicate, NotRelayable, HopLimit, Self, Full, Invalid, ClockError, InvalidConfiguration
    };
    enum class Poll : uint8_t { Ready, Empty, Waiting, InFlight, ClockError, TokenExhausted, InvalidConfiguration };
    // Accepted: the backend took ownership. Busy/Rejected: definitely NOT
    // accepted. Uncertain: may have been accepted/transmitted; treat it like
    // Accepted for duplicate suppression and the gap. None means delivery.
    enum class Outcome : uint8_t { Accepted, Busy, Rejected, Uncertain };
    enum class Finish : uint8_t { Done, BadTicket, BadOutcome, ClockError, InvalidConfiguration };

    HzMeshRelayCore(const HzMeshRelayCore &) = delete;
    HzMeshRelayCore &operator=(const HzMeshRelayCore &) = delete;
    HzMeshRelayCore(HzMeshRelayCore &&) = delete;
    HzMeshRelayCore &operator=(HzMeshRelayCore &&) = delete;

    bool configured() const { return configured_; }
    size_t queued() const { return count_; }
    size_t remembered() const { return seenCount_; }
    size_t capacity() const { return queueCapacity_; }

    // Copies nonempty bytes before returning; caller owns the readable input
    // range until then. Jitter offset is supplied by the caller, inclusive
    // 0..250 ms; a full queue does not record a new duplicate key. IDs 0 and
    // broadcast are invalid as a source/local ID, destination 0 is invalid.
    // Destination is opaque to this scheduler: app delivery is separate.
    Admission receiveAuthenticated(const HzRelayFrame &frame, uint64_t nowMs, uint16_t jitterOffsetMs);

    // At most one outstanding offer. The returned bytes belong to the object
    // and are valid until a successful finish() or destruction. A second poll
    // returns InFlight with the same ticket/view, not a new transmission;
    // stale/unknown tickets cannot finish a later offer. Other non-Ready polls
    // clear the output. The backend must copy/use bytes before finish(), and
    // must not treat Ready as an RF transmission, ACK, or delivery. A backend
    // that never finishes an offer stops this queue; a timeout can be called
    // Uncertain only after preventing any later unaccounted radio transmission.
    Poll poll(uint64_t nowMs, HzRelayOffer &offer);
    Finish finish(uint64_t ticket, Outcome outcome, uint64_t nowMs);

  protected:
    HzMeshRelayCore(uint32_t localNode, HzMeshRelayDetail::Entry *queue, size_t queueCapacity,
                    HzMeshRelayDetail::Key *seen, size_t seenCapacity);
    // Not polymorphically owned: prevent deleting a derived instance via this
    // non-virtual base pointer. The concrete template remains destructible.
    ~HzMeshRelayCore() = default;

  private:
    bool observe(uint64_t nowMs);
    bool hasKey(const HzMeshRelayDetail::Key &key) const;
    void forget(const HzMeshRelayDetail::Key &key);
    void remember(const HzMeshRelayDetail::Key &key);
    void removeQueue(size_t index);

    const uint32_t localNode_;
    HzMeshRelayDetail::Entry *const queue_;
    const size_t queueCapacity_;
    HzMeshRelayDetail::Key *const seen_;
    const size_t seenCapacity_;
    const bool configured_;
    size_t count_ = 0, seenCount_ = 0, inFlightIndex_ = 0;
    uint64_t lastNow_ = 0, lastTx_ = 0, lastBusy_ = 0, nextTicket_ = 0, activeTicket_ = 0;
    bool hasNow_ = false, hasTx_ = false, hasBusy_ = false, inFlight_ = false;
};

// Capacity is an experimental memory bound, not a network-capacity claim.
// Large instances should not be put on an ESP task stack without measuring it.
template <size_t QueueCapacity = 8, size_t SeenCapacity = 256>
class HzMeshRelay final : private HzMeshRelayDetail::Storage<QueueCapacity, SeenCapacity>, public HzMeshRelayCore
{
    static_assert(QueueCapacity <= kMaxQueue, "relay queue exceeds experimental limit");
    static_assert(SeenCapacity > 0 && SeenCapacity <= kMaxSeen, "relay seen capacity must be 1..256");
    using Storage = HzMeshRelayDetail::Storage<QueueCapacity, SeenCapacity>;

  public:
    explicit HzMeshRelay(uint32_t localNode)
        : Storage(), HzMeshRelayCore(localNode, this->queue.data(), QueueCapacity, this->seen.data(), SeenCapacity) {}
};
