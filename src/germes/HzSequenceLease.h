#pragma once
#include <stdint.h>

// Experimental durable-store CONTRACT, no production implementation exists.
// Key is an independently authorized source/session; input cannot create it.
// readHighWater must fail for absent/corrupt/rolled-back/unknown bindings, not
// silently initialize them. A successful read returns the last reserved number
// (0 means a separately initialized binding which has never reserved numbers).
// advance must atomically compare-and-persist expected -> desired, exclusively
// reserving (expected, desired] BEFORE returning Committed. Every successful
// reservation survives power loss/reboot; rollback, backup restore, factory
// reset and storage clones must not re-enable the same identity/session.
// All writers must use the same linearizable store. A mutex in RAM alone is
// insufficient. Error may mean committed or not: callers must burn the attempt.
class IHzSequenceLeaseStore {
  public:
    enum class Advance : uint8_t { Committed, Conflict, Error };
    virtual ~IHzSequenceLeaseStore() = default;
    virtual bool readHighWater(uint32_t source, uint64_t session, uint64_t &value) noexcept = 0;
    virtual Advance advance(uint32_t source, uint64_t session, uint64_t expected,
                            uint64_t desired) noexcept = 0;
};

// Independent sequence lease allocator. NOT a nonce codec, cryptography,
// session authorization or reliable storage. No radio/heap/Meshtastic/OS.
// A trustworthy persistent backend is REQUIRED before using output for actual
// packets. No such backend is implemented here. The lease size trades writes
// for gaps after restart; gaps are intentional, number reuse is forbidden.
//
// Single serialized owner, not thread/ISR safe. Store callbacks must not
// re-enter this object. Lease numbers are burned when returned, regardless of
// encryption/send/delivery failure. Never retry sealing different bytes under
// the same sequence. No reset/rebind/reclaim API. Sequence exhaustion requires
// a newly authorized session and independently safe key/nonce lifecycle.
class HzSequenceLease {
  public:
    enum class State : uint8_t { Cold, Ready, Exhausted, Fault };
    enum class Start : uint8_t { Ready, Exhausted, InvalidBinding, InvalidLeaseSize, AlreadyStarted, StoreError };
    enum class Next : uint8_t { Issued, NotStarted, Exhausted, Fault, StoreConflict, StoreError };

    explicit HzSequenceLease(IHzSequenceLeaseStore &store) : store_(store) {}
    HzSequenceLease(const HzSequenceLease &) = delete;
    HzSequenceLease &operator=(const HzSequenceLease &) = delete;
    HzSequenceLease(HzSequenceLease &&) = delete;
    HzSequenceLease &operator=(HzSequenceLease &&) = delete;

    Start begin(uint32_t source, uint64_t session, uint32_t leaseSize)
    {
        if (state_ != State::Cold) return Start::AlreadyStarted;
        if (!source || source == UINT32_MAX || !session) return Start::InvalidBinding;
        if (!leaseSize) return Start::InvalidLeaseSize;
        // Fault before calling storage: even failed/uncertain initialization
        // cannot be retried through this instance as if no read happened.
        state_ = State::Fault;
        uint64_t high = 0;
        if (!store_.readHighWater(source, session, high)) return Start::StoreError;
        source_ = source;
        session_ = session;
        leaseSize_ = leaseSize;
        high_ = high;
        state_ = high == UINT64_MAX ? State::Exhausted : State::Ready;
        return state_ == State::Ready ? Start::Ready : Start::Exhausted;
    }

    Next next(uint64_t &sequence)
    {
        sequence = 0;
        if (state_ == State::Cold) return Next::NotStarted;
        if (state_ == State::Fault) return Next::Fault;
        if (state_ == State::Exhausted) return Next::Exhausted;
        if (!remaining_) {
            const uint64_t space = UINT64_MAX - high_;
            const uint64_t count = space < leaseSize_ ? space : leaseSize_;
            // high_ cannot be MAX in Ready without remaining numbers.
            const uint64_t desired = high_ + count;
            state_ = State::Fault;
            const auto result = store_.advance(source_, session_, high_, desired);
            if (result == IHzSequenceLeaseStore::Advance::Conflict) return Next::StoreConflict;
            if (result != IHzSequenceLeaseStore::Advance::Committed) return Next::StoreError;
            cursor_ = high_;
            high_ = desired;
            remaining_ = count;
            state_ = State::Ready;
        }
        // cursor_ is less than high_ while remaining_ is nonzero, so no wrap.
        sequence = ++cursor_;
        --remaining_;
        if (!remaining_ && high_ == UINT64_MAX) state_ = State::Exhausted;
        return Next::Issued;
    }

    State state() const { return state_; }

  private:
    IHzSequenceLeaseStore &store_;
    State state_ = State::Cold;
    uint32_t source_ = 0;
    uint64_t session_ = 0;
    uint32_t leaseSize_ = 0;
    uint64_t high_ = 0;
    uint64_t cursor_ = 0;
    uint64_t remaining_ = 0;
};
