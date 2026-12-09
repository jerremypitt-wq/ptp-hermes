#pragma once
// Horizon wallet transaction core, W2. This is a policy/state-machine seam,
// NOT yet wired to LittleFS, Meshtastic packets, PIN verification or LVGL.
// A production backend must commit the complete candidate atomically and durably.
#include <array>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace HzWallet {
static constexpr size_t kIdBytes = 16;
static constexpr size_t kMaxTransactions = 32; // fail closed; never evict dedupe IDs
static constexpr uint64_t kLegacyEconomy = 1;
static constexpr uint64_t kMaxBalance = UINT64_C(0x7fffffffffffffff);

struct TxId { uint8_t bytes[kIdBytes]{}; };
inline bool sameId(const TxId &a, const TxId &b) {
    return memcmp(a.bytes, b.bytes, kIdBytes) == 0;
}
enum class Phase : uint8_t { Empty, Prepared, Ready, Committed, Settled, Rejected, Granted };
struct Entry {
    TxId id{};
    uint32_t sender = 0;
    uint32_t receiver = 0;
    uint64_t amount = 0;
    Phase phase = Phase::Empty;
};
struct State {
    uint32_t owner = 0;
    uint64_t balance = 0; // includes reserved outgoing until sender receipt
    uint64_t sequence = 0;
    uint64_t economy = kLegacyEconomy;
    Entry entries[kMaxTransactions]{};
};
enum class Write : uint8_t { Durable, Indeterminate };
class DurableState {
public:
    virtual ~DurableState() = default;
    // MUST atomically replace the complete state, including sequence and dedupe.
    virtual Write commit(const State &candidate) noexcept = 0;
};
enum class Result : uint8_t {
    Ok, Duplicate, Conflict, Invalid, Insufficient, Full, NotReady, StorageUncertain, Overflow
};

class Ledger {
public:
    explicit Ledger(DurableState &store) : store_(store) {}
    // Caller loads and validates the durable snapshot before construction use.
    // No implicit zero-balance initialization is provided.
    bool load(const State &state) noexcept {
        if (!state.owner || !state.economy || state.balance > kMaxBalance) return false;
        state_ = state; ready_ = true; fault_ = false; return true;
    }
    bool ready() const noexcept { return ready_ && !fault_; }
    const State &state() const noexcept { return state_; }
    uint64_t reserved() const noexcept {
        uint64_t total = 0;
        for (const auto &e : state_.entries)
            if (e.phase == Phase::Prepared || e.phase == Phase::Ready) {
                if (e.sender == state_.owner && e.amount <= kMaxBalance - total) total += e.amount;
                else if (e.sender == state_.owner) return kMaxBalance;
            }
        return total;
    }
    uint64_t available() const noexcept {
        const uint64_t r = reserved();
        return r > state_.balance ? 0 : state_.balance - r;
    }
    bool canReceiveNewPayment() const noexcept {
        return incomingCapacity() > 0 && freeSlot() >= 0;
    }
    uint64_t incomingCapacity() const noexcept {
        if (!ready()) return 0;
        uint64_t capacity = kMaxBalance - state_.balance;
        for (const auto &pending : state_.entries) {
            if (pending.receiver != state_.owner || pending.phase != Phase::Prepared) continue;
            if (pending.amount > capacity) return 0;
            capacity -= pending.amount;
        }
        return capacity;
    }
    Result prepareOutgoing(const TxId &id, uint32_t receiver, uint64_t amount) noexcept {
        if (!ready()) return Result::NotReady;
        if (!validId(id) || !receiver || receiver == state_.owner || !amount || amount > kMaxBalance)
            return Result::Invalid;
        int idx = find(id);
        if (idx >= 0) return match(state_.entries[idx], state_.owner, receiver, amount)
            ? Result::Duplicate : Result::Conflict;
        if (amount > available()) return Result::Insufficient;
        idx = freeSlot(); if (idx < 0) return Result::Full;
        State c = state_; c.entries[idx] = Entry{id, state_.owner, receiver, amount, Phase::Prepared};
        return persist(c);
    }
    // Called only after a validated PREPARE was durably stored by receiver.
    Result markReady(const TxId &id) noexcept {
        if (!ready()) return Result::NotReady;
        int i = find(id); if (i < 0) return Result::NotReady;
        Entry &e = state_.entries[i];
        if (e.sender != state_.owner) return Result::Invalid;
        if (e.phase == Phase::Ready || e.phase == Phase::Settled) return Result::Duplicate;
        if (e.phase != Phase::Prepared) return Result::NotReady;
        State c = state_; c.entries[i].phase = Phase::Ready; return persist(c);
    }
    // Receiver's atomic credit + committed/dedupe record. Duplicate COMMIT
    // returns Duplicate and never adds money twice.
    Result acceptPrepare(const TxId &id, uint32_t sender, uint64_t amount) noexcept {
        if (!ready()) return Result::NotReady;
        if (!validId(id) || !sender || sender == state_.owner || !amount || amount > kMaxBalance)
            return Result::Invalid;
        int i = find(id);
        if (i >= 0) return state_.entries[i].phase != Phase::Granted &&
            match(state_.entries[i], sender, state_.owner, amount)
            ? Result::Duplicate : Result::Conflict;
        if (amount > incomingCapacity()) return Result::Overflow;
        i = freeSlot(); if (i < 0) return Result::Full;
        State c = state_; c.entries[i] = Entry{id, sender, state_.owner, amount, Phase::Prepared};
        return persist(c); // PREPARED only; credit is on COMMIT
    }
    Result acceptCommit(const TxId &id) noexcept {
        if (!ready()) return Result::NotReady;
        int i = find(id); if (i < 0) return Result::NotReady;
        const Entry &e = state_.entries[i];
        if (e.receiver != state_.owner) return Result::Invalid;
        if (e.phase == Phase::Committed || e.phase == Phase::Settled) return Result::Duplicate;
        if (e.phase != Phase::Prepared || e.amount > kMaxBalance - state_.balance)
            return e.phase != Phase::Prepared ? Result::NotReady : Result::Overflow;
        State c = state_; c.balance += e.amount; c.entries[i].phase = Phase::Committed;
        return persist(c); // credit and dedupe commit together
    }
    // Sender receipt: debit and settled marker are one durable operation.
    Result settleReceipt(const TxId &id) noexcept {
        if (!ready()) return Result::NotReady;
        int i = find(id); if (i < 0) return Result::NotReady;
        const Entry &e = state_.entries[i];
        if (e.sender != state_.owner) return Result::Invalid;
        if (e.phase == Phase::Settled) return Result::Duplicate;
        if (e.phase != Phase::Ready || e.amount > state_.balance) return Result::NotReady;
        State c = state_; c.balance -= e.amount; c.entries[i].phase = Phase::Settled;
        return persist(c);
    }
    Result acknowledgeIncoming(const TxId &id) noexcept {
        if (!ready()) return Result::NotReady;
        int i = find(id); if (i < 0) return Result::NotReady;
        const Entry &e = state_.entries[i];
        if (e.receiver != state_.owner) return Result::Invalid;
        if (e.phase == Phase::Settled) return Result::Duplicate;
        if (e.phase != Phase::Committed) return Result::NotReady;
        State c = state_; c.entries[i].phase = Phase::Settled;
        return persist(c);
    }
    Result rejectOutgoing(const TxId &id, uint32_t peer) noexcept {
        if (!ready()) return Result::NotReady;
        int i = find(id); if (i < 0) return Result::NotReady;
        const Entry &e = state_.entries[i];
        if (e.sender != state_.owner || e.receiver != peer) return Result::Invalid;
        if (e.phase == Phase::Rejected) return Result::Duplicate;
        // READY permits COMMIT to have reached the receiver. A generic REJECT
        // cannot prove that credit did not occur; retain the reservation.
        if (e.phase != Phase::Prepared) return Result::NotReady;
        State c = state_; c.entries[i].phase = Phase::Rejected;
        return persist(c); // release reservation but retain the dedupe record
    }
    Result creditGrant(const TxId &id, uint32_t issuer, uint64_t amount, uint64_t economy) noexcept {
        if (!ready()) return Result::NotReady;
        if (!validId(id) || !issuer || !amount || economy != state_.economy) return Result::Invalid;
        int i = find(id);
        if (i >= 0) {
            const Entry &existing = state_.entries[i];
            return existing.phase == Phase::Granted && match(existing, issuer, state_.owner, amount)
                ? Result::Duplicate : Result::Conflict;
        }
        if (amount > incomingCapacity()) return Result::Overflow;
        i = freeSlot();
        if (i < 0) return Result::Full;
        State candidate = state_;
        candidate.balance += amount;
        candidate.entries[i] = Entry{id, issuer, state_.owner, amount, Phase::Granted};
        return persist(candidate);
    }
    Result rejectIncoming(const TxId &id, uint32_t peer) noexcept {
        if (!ready()) return Result::NotReady;
        const int i = find(id);
        if (i < 0) return Result::NotReady;
        const Entry &entry = state_.entries[i];
        if (entry.receiver != state_.owner || entry.sender != peer) return Result::Invalid;
        if (entry.phase == Phase::Rejected) return Result::Duplicate;
        if (entry.phase != Phase::Prepared) return Result::NotReady;
        State candidate = state_;
        candidate.entries[i].phase = Phase::Rejected;
        return persist(candidate);
    }
private:
    static bool validId(const TxId &id) noexcept {
        uint8_t v = 0; for (uint8_t b : id.bytes) v |= b; return v != 0;
    }
    static bool match(const Entry &e, uint32_t s, uint32_t r, uint64_t a) noexcept {
        return e.sender == s && e.receiver == r && e.amount == a;
    }
    int find(const TxId &id) const noexcept {
        for (size_t i=0;i<kMaxTransactions;++i)
            if (state_.entries[i].phase != Phase::Empty && sameId(state_.entries[i].id,id))
                return static_cast<int>(i);
        return -1;
    }
    int freeSlot() const noexcept {
        for (size_t i=0;i<kMaxTransactions;++i)
            if (state_.entries[i].phase == Phase::Empty) return static_cast<int>(i);
        return -1;
    }
    Result persist(const State &candidate) noexcept {
        if (state_.sequence == UINT64_MAX) { fault_ = true; return Result::StorageUncertain; }
        State next = candidate; next.sequence = state_.sequence + 1;
        if (store_.commit(next) != Write::Durable) {
            fault_ = true; return Result::StorageUncertain;
        }
        state_ = next; return Result::Ok;
    }
    DurableState &store_;
    State state_{};
    bool ready_ = false;
    bool fault_ = false;
};
} // namespace HzWallet
