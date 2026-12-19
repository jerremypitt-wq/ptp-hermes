#pragma once

#include <array>
#include <stddef.h>
#include <stdint.h>

// Experimental RAM replay filter, NOT authentication, a wire format, or a
// persistent security boundary. No Meshtastic/platform/heap dependencies.
//
// SECURITY CONTRACT (not enforced cryptographically here):
// - provision only independently authorized peer/session bindings. A session
//   must be fresh across ALL receiver restarts/reconstruction; never reuse a
//   session whose replay state was lost. A packet cannot authorize a session.
// - BEFORE acceptVerified(), authenticate the complete packet and bind peer,
//   session and sequence to its bytes. Never call on raw RX/CRC alone.
// - one serialized owner must cover all ingress paths for the same identities.
//   No concurrent/ISR calls. Acceptance commits immediately, before delivery:
//   downstream failure must NOT undo it; retries need a new sequence number.
// - sequence numbers are 1..UINT64_MAX, never wrap. Exhaustion needs a newly
//   authorized session and fencing of all callbacks using the old instance.
//
// There is deliberately no reset, remove, eviction, session rollover, or time
// expiry API. An authenticated peer cannot evict another peer. Reconstruction
// loses ALL replay state; firmware must not reopen reception with old sessions.
// Unseen out-of-order packets within the 64-sequence window are accepted once.
// A large AUTHENTICATED jump expires older packets; arrival order is not a
// delivery guarantee. Application operation IDs/idempotence are separate.
template <size_t Capacity> class HzReplayWindow
{
    static_assert(Capacity > 0 && Capacity <= 128, "bounded replay peer capacity required");
  public:
    enum class Provision : uint8_t { Added, AlreadyBound, InvalidBinding, SessionConflict, Full };
    enum class Result : uint8_t { Accepted, Duplicate, TooOld, UnknownPeer, WrongSession, InvalidSequence };
    static constexpr size_t kWindow = 64;

    HzReplayWindow() = default;
    HzReplayWindow(const HzReplayWindow &) = delete;
    HzReplayWindow &operator=(const HzReplayWindow &) = delete;
    HzReplayWindow(HzReplayWindow &&) = delete;
    HzReplayWindow &operator=(HzReplayWindow &&) = delete;

    Provision provision(uint32_t peer, uint64_t session)
    {
        if (!peer || peer == UINT32_MAX || !session)
            return Provision::InvalidBinding;
        for (size_t i = 0; i < count_; ++i) {
            if (entries_[i].peer == peer)
                return entries_[i].session == session ? Provision::AlreadyBound : Provision::SessionConflict;
        }
        if (count_ == Capacity)
            return Provision::Full;
        entries_[count_++] = Entry{peer, session, 0, 0};
        return Provision::Added;
    }

    // Rejected calls never advance the window or allocate a binding. Sequence
    // validation precedes lookup, so invalid sequence wins over UnknownPeer.
    Result acceptVerified(uint32_t peer, uint64_t session, uint64_t sequence)
    {
        if (!sequence)
            return Result::InvalidSequence;
        for (size_t i = 0; i < count_; ++i) {
            Entry &e = entries_[i];
            if (e.peer != peer)
                continue;
            if (e.session != session)
                return Result::WrongSession;
            if (sequence > e.highest) {
                const uint64_t advance = sequence - e.highest;
                e.seen = advance >= kWindow ? uint64_t{1} : (e.seen << advance) | uint64_t{1};
                e.highest = sequence;
                return Result::Accepted;
            }
            const uint64_t age = e.highest - sequence;
            if (age >= kWindow)
                return Result::TooOld;
            const uint64_t bit = uint64_t{1} << age;
            if (e.seen & bit)
                return Result::Duplicate;
            e.seen |= bit;
            return Result::Accepted;
        }
        return Result::UnknownPeer;
    }

    size_t peerCount() const { return count_; }

  private:
    struct Entry {
        uint32_t peer = 0;
        uint64_t session = 0;
        uint64_t highest = 0;
        uint64_t seen = 0;
    };
    std::array<Entry, Capacity> entries_{};
    size_t count_ = 0;
};
