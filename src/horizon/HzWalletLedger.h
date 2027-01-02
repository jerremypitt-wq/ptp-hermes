#pragma once
// Horizon wallet transaction core, W2. This is a policy/state-machine seam,
// NOT yet wired to LittleFS, Meshtastic packets, PIN verification or LVGL.
// A production backend must commit the complete candidate atomically and durably.
#include <array>
#include <utility>
#include <vector>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace HzWallet {
static constexpr size_t kIdBytes = 16;
static constexpr size_t kLegacyTransactions = 32;
static constexpr size_t kWalletQuotaBytes = 128 * 1024;
static constexpr size_t kCommentBytes = 64;
using Comment = std::array<char, kCommentBytes>;
static constexpr size_t kArchiveChargeBytes = 61;
static constexpr size_t kSnapshotEntryBytes = 33;
static constexpr size_t kSnapshotOverheadBytes = 52;
static constexpr size_t kRadioNodeSnapshotBytes = 4;
static constexpr size_t kCommentSnapshotOverhead = 4;
static constexpr size_t kCommentSnapshotRecord = 2 + kCommentBytes;
static constexpr size_t kTimeSnapshotRecord = 2 + sizeof(uint32_t);

static constexpr uint64_t kLegacyEconomy = 1;
static constexpr uint64_t kMaxBalance = UINT64_C(0x7fffffffffffffff);

// A canonical, NUL-terminated UTF-8 field. Reject controls and partial code points.
inline bool validComment(const Comment &comment) noexcept {
    size_t i = 0;
    while (i < comment.size()) {
        const auto first = uint8_t(comment[i++]);
        if (!first) {
            while (i < comment.size())
                if (comment[i++]) return false;
            return true;
        }
        if (first < 0x20 || first == 0x7f) return false;
        if (first < 0x80) continue;
        if (first < 0xc2 || first > 0xf4) return false;
        const size_t extra = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
        if (i + extra >= comment.size()) return false;
        const auto second = uint8_t(comment[i]);
        if ((first == 0xe0 && second < 0xa0) || (first == 0xed && second >= 0xa0) ||
            (first == 0xf0 && second < 0x90) || (first == 0xf4 && second >= 0x90)) return false;
        for (size_t j = 0; j < extra; ++j)
            if ((uint8_t(comment[i++]) & 0xc0) != 0x80) return false;
    }
    return false;
}

struct TxId { uint8_t bytes[kIdBytes]{}; };
inline bool sameId(const TxId &a, const TxId &b) {
    return memcmp(a.bytes, b.bytes, kIdBytes) == 0;
}
enum class Phase : uint8_t { Empty, Prepared, Ready, Committed, Settled, Rejected, Granted, EventReset, EventCarry, ProfileBalance, Probing };
struct Entry {
    TxId id{};
    uint32_t sender = 0;
    uint32_t receiver = 0;
    uint64_t amount = 0;
    Phase phase = Phase::Empty;
    uint64_t economy = kLegacyEconomy;
    Comment comment{};
    uint32_t completedAt = 0;
};
inline bool eventMarker(Phase phase) noexcept {
    return phase == Phase::EventReset || phase == Phase::EventCarry;
}
inline bool terminal(Phase phase) noexcept {
    return phase == Phase::Settled || phase == Phase::Rejected || phase == Phase::Granted || eventMarker(phase) || phase == Phase::ProfileBalance;
}
struct State {
    uint32_t owner = 0;
    uint64_t balance = 0; // includes reserved outgoing until sender receipt
    uint64_t sequence = 0;
    uint64_t economy = kLegacyEconomy;
    uint32_t archived = 0;
    // UI only. Protocol replay checks always search the complete archive.
    uint32_t historyStart = 0;
    uint32_t visibleArchiveCount() const noexcept { return archived - historyStart; }
    uint64_t device = 0;
    // The historical owner keys ledger/archive entries. A confirmed mesh
    // address may change without changing that owner or the physical device.
    uint32_t radioNode = 0;
    uint32_t archivedCommentBytes = 0;
    std::vector<Entry> entries = std::vector<Entry>(kLegacyTransactions);

    uint32_t activeRadioNode() const noexcept { return radioNode ? radioNode : owner; }
    bool hasPendingTransfers() const noexcept {
        for (const Entry &entry : entries)
            if (entry.phase != Phase::Empty && !terminal(entry.phase)) return true;
        return false;
    }
};
inline bool needsCurrentSnapshot(const State &state) noexcept {
    if (state.historyStart) return true;
    for (const Entry &entry : state.entries)
        if (entry.completedAt || entry.phase == Phase::Probing) return true;
    return false;
}
inline size_t snapshotSize(const State &state) noexcept {
    size_t comments = 0;
    size_t times = 0;
    for (const Entry &entry : state.entries) {
        comments += entry.comment[0] != 0;
        times += entry.completedAt != 0;
    }
    const bool current = needsCurrentSnapshot(state);
    return (state.historyStart ? 4 : 0) + kSnapshotOverheadBytes + state.entries.size() * kSnapshotEntryBytes +
           (state.radioNode || current ? kRadioNodeSnapshotBytes : 0) +
           (comments || state.archivedCommentBytes || state.radioNode || current ? kCommentSnapshotOverhead : 0) +
           comments * kCommentSnapshotRecord + (current ? 2 + times * kTimeSnapshotRecord : 0);
}

inline bool fitsWalletQuota(const State &state, size_t additionalBytes = 0) noexcept {
    // Two rollback generations and the in-progress replacement may coexist.
    return uint64_t(state.archived) * kArchiveChargeBytes + state.archivedCommentBytes +
           3 * snapshotSize(state) + additionalBytes <= kWalletQuotaBytes;
}

enum class Write : uint8_t { Durable, Indeterminate };
enum class ArchiveRead : uint8_t { Found, Missing, Fault };
enum class ArchiveWrite : uint8_t { Durable, Full, Fault };
class DurableState {
public:
    virtual ~DurableState() = default;
    // MUST atomically replace the complete state, including sequence and dedupe.
    virtual Write commit(const State &candidate) noexcept = 0;
    virtual ArchiveRead readArchive(uint32_t, uint32_t, Entry &) const noexcept { return ArchiveRead::Fault; }
    virtual bool canArchive(uint32_t) const noexcept { return false; }
    virtual bool canGrow() const noexcept { return false; }
    virtual ArchiveWrite archive(uint32_t, uint32_t, const Entry &) noexcept { return ArchiveWrite::Full; }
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
        state_ = state;
        pending_ = state_.hasPendingTransfers();
        ready_ = true;
        fault_ = false;
        return true;
    }
    bool ready() const noexcept { return ready_ && !fault_; }
    void invalidate() noexcept { ready_ = false; }
    const State &state() const noexcept { return state_; }
    // Derived only from the loaded or durably committed snapshot. Never
    // use an idle hint to skip loading a faulted ledger or rebinding a node.
    bool hasPendingTransfers() const noexcept { return pending_; }
    Result setRadioNode(uint32_t node) noexcept {
        if (!ready() || !state_.device || !node || node == UINT32_MAX) return Result::Invalid;
        if (state_.activeRadioNode() == node) return Result::Duplicate;
        if (state_.hasPendingTransfers()) return Result::NotReady;
        State candidate = state_;
        candidate.radioNode = node == state_.owner ? 0 : node;
        if (!fitsWalletQuota(candidate)) return Result::Full;
        return persist(std::move(candidate));
    }
    uint64_t reserved() const noexcept {
        uint64_t total = 0;
        for (const auto &e : state_.entries)
            if (e.phase == Phase::Prepared || e.phase == Phase::Ready || e.phase == Phase::Probing) {
                if (e.sender == state_.owner && e.amount <= kMaxBalance - total) total += e.amount;
                else if (e.sender == state_.owner) return kMaxBalance;
            }
        return total;
    }
    uint64_t available() const noexcept {
        const uint64_t r = reserved();
        return r > state_.balance ? 0 : state_.balance - r;
    }
    bool canReceiveNewPayment(bool withComment = false) const noexcept {
        if (!incomingCapacity()) return false;
        const size_t extra = withComment ? 3 * (kCommentSnapshotRecord + kCommentSnapshotOverhead) : 0;
        if (freeSlot() >= 0) return !withComment || fitsWalletQuota(state_, extra);
        const int archived = terminalSlot();
        if (archived >= 0)
            return store_.canArchive(state_.archived) &&
                   fitsWalletQuota(state_, extra + kArchiveChargeBytes +
                                            (state_.entries[archived].comment[0] ? kCommentBytes : 0));
        return store_.canGrow() && fitsWalletQuota(state_, extra + 3 * kSnapshotEntryBytes);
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
    ArchiveRead archivedEntry(const TxId &id, Entry &entry) const noexcept {
        for (uint32_t n = state_.archived; n > 0; --n) {
            if (store_.readArchive(state_.owner, n - 1, entry) != ArchiveRead::Found)
                return ArchiveRead::Fault;
            if (sameId(entry.id, id)) return ArchiveRead::Found;
        }
        return ArchiveRead::Missing;
    }
    ArchiveRead history(uint32_t index, Entry &out) const noexcept {
        if (!ready()) return ArchiveRead::Fault;
        if (index >= state_.archived) return ArchiveRead::Missing;
        return store_.readArchive(state_.owner, index, out);
    }
    Result clearHistory() noexcept {
        if (!ready() || state_.hasPendingTransfers()) return Result::NotReady;
        State next = state_;
        // Write only beyond the committed tail. Interrupted writes are invisible
        // until a single verified snapshot publishes both archive and boundary.
        for (auto &entry : next.entries) {
            if (entry.phase == Phase::Empty) continue;
            ++next.archived;
            if (entry.comment[0]) next.archivedCommentBytes += kCommentBytes;
        }
        if (next.archived == state_.historyStart) return Result::Ok;
        next.historyStart = next.archived;
        const auto count = next.archived;
        next.entries.assign(kLegacyTransactions, Entry{});
        if (!fitsWalletQuota(next) || (count > state_.archived && !store_.canArchive(count - 1)))
            return Result::Full;
        uint32_t index = state_.archived;
        for (auto entry : state_.entries) {
            if (entry.phase == Phase::Empty) continue;
            entry.economy = state_.economy;
            const auto written = store_.archive(state_.owner, index++, entry);
            if (written == ArchiveWrite::Full) return Result::Full;
            if (written != ArchiveWrite::Durable) return Result::StorageUncertain;
        }
        return persist(std::move(next));
    }
    Result prepareOutgoing(const TxId &id, uint32_t receiver, uint64_t amount, const Comment &comment = {},
                           bool awaitProbe = false) noexcept {
        if (!ready()) return Result::NotReady;
        if (!validId(id) || !receiver || receiver == state_.owner || receiver == state_.activeRadioNode() ||
            !amount || amount > kMaxBalance || !validComment(comment))
            return Result::Invalid;
        int idx = find(id);
        if (idx >= 0) return match(state_.entries[idx], state_.owner, receiver, amount) && state_.entries[idx].comment == comment
            ? Result::Duplicate : Result::Conflict;
        Entry archived{};
        const auto old = archivedEntry(id, archived);
        if (old == ArchiveRead::Fault) return Result::StorageUncertain;
        if (old == ArchiveRead::Found)
            return archived.phase != Phase::Granted && match(archived, state_.owner, receiver, amount) && archived.comment == comment
                ? Result::Duplicate : Result::Conflict;
        if (amount > available()) return Result::Insufficient;
        return insert(Entry{id, state_.owner, receiver, amount,
                            awaitProbe ? Phase::Probing : Phase::Prepared, state_.economy, comment});
    }
    Result confirmProbe(const TxId &id) noexcept {
        if (!ready()) return Result::NotReady;
        const int i = find(id);
        if (i < 0 || state_.entries[i].phase != Phase::Probing) return Result::NotReady;
        State candidate = state_;
        candidate.entries[i].phase = Phase::Prepared;
        return persist(std::move(candidate));
    }
    Result cancelProbes() noexcept {
        if (!ready()) return Result::NotReady;
        bool pending = false;
        for (const Entry &entry : state_.entries)
            pending |= entry.phase == Phase::Probing;
        if (!pending) return Result::Ok;
        State candidate = state_;
        for (Entry &entry : candidate.entries)
            if (entry.phase == Phase::Probing) entry.phase = Phase::Rejected;
        return persist(std::move(candidate));
    }
    // Called only after a validated PREPARE was durably stored by receiver.
    Result markReady(const TxId &id) noexcept {
        if (!ready()) return Result::NotReady;
        int i = find(id); if (i < 0) return Result::NotReady;
        Entry &e = state_.entries[i];
        if (e.sender != state_.owner) return Result::Invalid;
        if (e.phase == Phase::Ready || e.phase == Phase::Settled) return Result::Duplicate;
        if (e.phase != Phase::Prepared) return Result::NotReady;
        State c = state_; c.entries[i].phase = Phase::Ready; return persist(std::move(c));
    }
    // A replay must get its terminal response even with new payments disabled.
    // Return the archived record from this same checked lookup to the protocol.
    Result acceptPrepare(const TxId &id, uint32_t sender, uint64_t amount, const Comment &comment = {},
                         Entry *replay = nullptr, bool acceptNew = true) noexcept {
        if (replay) *replay = {};
        if (!ready()) return Result::NotReady;
        if (!validId(id) || !sender || sender == state_.owner || !amount || amount > kMaxBalance || !validComment(comment))
            return Result::Invalid;
        int i = find(id);
        if (i >= 0) return state_.entries[i].phase != Phase::Granted &&
            match(state_.entries[i], sender, state_.owner, amount) && state_.entries[i].comment == comment
            ? Result::Duplicate : Result::Conflict;
        Entry archived{};
        const auto old = archivedEntry(id, archived);
        if (old == ArchiveRead::Fault) return Result::StorageUncertain;
        if (old == ArchiveRead::Found) {
            if (replay) *replay = archived;
            return archived.phase != Phase::Granted && match(archived, sender, state_.owner, amount) && archived.comment == comment
                ? Result::Duplicate : Result::Conflict;
        }
        if (!acceptNew) return Result::NotReady;
        if (amount > incomingCapacity()) return Result::Overflow;
        return insert(Entry{id, sender, state_.owner, amount, Phase::Prepared, state_.economy, comment});
    }
    // Credit and dedupe are one durable change. A duplicate cannot add money twice.
    Result acceptCommit(const TxId &id) noexcept {
        if (!ready()) return Result::NotReady;
        int i = find(id); if (i < 0) return Result::NotReady;
        const Entry &e = state_.entries[i];
        if (e.receiver != state_.owner) return Result::Invalid;
        if (e.phase == Phase::Committed || e.phase == Phase::Settled) return Result::Duplicate;
        if (e.phase != Phase::Prepared || e.amount > kMaxBalance - state_.balance)
            return e.phase != Phase::Prepared ? Result::NotReady : Result::Overflow;
        State c = state_; c.balance += e.amount; c.entries[i].phase = Phase::Committed;
        return persist(std::move(c)); // credit and dedupe commit together
    }
    // Sender receipt: debit and settled marker are one durable operation.
    Result settleReceipt(const TxId &id, uint32_t completedAt = 0) noexcept {
        if (!ready()) return Result::NotReady;
        int i = find(id); if (i < 0) return Result::NotReady;
        const Entry &e = state_.entries[i];
        if (e.sender != state_.owner) return Result::Invalid;
        if (e.phase == Phase::Settled) return Result::Duplicate;
        if (e.phase != Phase::Ready || e.amount > state_.balance) return Result::NotReady;
        State c = state_; c.balance -= e.amount; c.entries[i].phase = Phase::Settled;
        c.entries[i].completedAt = completedAt;
        return persist(std::move(c));
    }
    Result acknowledgeIncoming(const TxId &id, uint32_t completedAt = 0) noexcept {
        if (!ready()) return Result::NotReady;
        int i = find(id); if (i < 0) return Result::NotReady;
        const Entry &e = state_.entries[i];
        if (e.receiver != state_.owner) return Result::Invalid;
        if (e.phase == Phase::Settled) return Result::Duplicate;
        if (e.phase != Phase::Committed) return Result::NotReady;
        State c = state_; c.entries[i].phase = Phase::Settled;
        c.entries[i].completedAt = completedAt;
        return persist(std::move(c));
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
        return persist(std::move(c)); // release reservation but retain the dedupe record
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
        Entry archived{};
        const auto old = archivedEntry(id, archived);
        if (old == ArchiveRead::Fault) return Result::StorageUncertain;
        if (old == ArchiveRead::Found)
            return archived.phase == Phase::Granted && match(archived, issuer, state_.owner, amount)
                ? Result::Duplicate : Result::Conflict;
        if (amount > incomingCapacity()) return Result::Overflow;
        return insert(Entry{id, issuer, state_.owner, amount, Phase::Granted}, amount);
    }
    Result checkProfileBalance(const TxId &id, uint64_t amount) const noexcept {
        if (!ready()) return Result::NotReady;
        if (!validId(id) || amount > kMaxBalance) return Result::Invalid;
        if (find(id) >= 0) return Result::Conflict;
        Entry existing{};
        const auto previous = archivedEntry(id, existing);
        if (previous == ArchiveRead::Fault) return Result::StorageUncertain;
        if (previous == ArchiveRead::Found)
            return existing.phase == Phase::ProfileBalance && existing.amount == amount
                ? Result::Duplicate : Result::Conflict;
        if (state_.hasPendingTransfers()) return Result::NotReady;
        if (!canAddHistory()) return Result::Full;
        return Result::Ok;
    }
    Result replaceProfileBalance(const TxId &id, uint64_t amount) noexcept {
        const auto status = checkProfileBalance(id, amount);
        if (status != Result::Ok) return status;
        State candidate = state_;
        const Entry marker{id, state_.owner, state_.owner, amount, Phase::ProfileBalance, state_.economy};
        const auto written = store_.archive(state_.owner, candidate.archived, marker);
        if (written == ArchiveWrite::Full) return Result::Full;
        if (written != ArchiveWrite::Durable) return Result::StorageUncertain;
        ++candidate.archived;
        candidate.balance = amount;
        return persist(std::move(candidate));
    }
    Result beginEvent(const TxId &id, uint32_t issuer, uint64_t economy, bool carry) noexcept {
        if (!ready()) return Result::NotReady;
        if (!validId(id) || !issuer || economy <= kLegacyEconomy) return Result::Invalid;
        const Phase change = carry ? Phase::EventCarry : Phase::EventReset;
        Entry existing{};
        const auto old = archivedEntry(id, existing);
        if (old == ArchiveRead::Fault) return Result::StorageUncertain;
        if (old == ArchiveRead::Found)
            return existing.phase == change && existing.economy == economy && existing.sender == issuer
                ? Result::Duplicate : Result::Conflict;
        if (economy == state_.economy || find(id) >= 0) return Result::Conflict;
        uint32_t required = 1;
        for (const Entry &entry : state_.entries) {
            if (entry.phase == Phase::Empty) continue;
            if (!terminal(entry.phase)) return Result::NotReady;
            ++required;
        }
        // Scan before writing to exclude reuse of a previous event identifier.
        for (uint32_t i = 0; i < state_.archived; ++i) {
            if (history(i, existing) != ArchiveRead::Found) return Result::StorageUncertain;
            if (existing.economy == economy) return Result::Conflict;
        }
        size_t commentCharge = 0;
        for (const Entry &entry : state_.entries)
            if (entry.comment[0]) commentCharge += kCommentBytes;
        if (!fitsWalletQuota(state_, required * kArchiveChargeBytes + commentCharge) ||
            !store_.canArchive(state_.archived + required - 1)) return Result::Full;
        State candidate = state_;
        for (Entry &entry : candidate.entries) {
            if (entry.phase == Phase::Empty) continue;
            entry.economy = state_.economy;
            if (store_.archive(state_.owner, candidate.archived, entry) != ArchiveWrite::Durable)
                return Result::StorageUncertain;
            ++candidate.archived;
            if (entry.comment[0]) candidate.archivedCommentBytes += kCommentBytes;
            entry = {};
        }
        const Entry marker{id, issuer, state_.owner, state_.balance, change, economy};
        if (store_.archive(state_.owner, candidate.archived, marker) != ArchiveWrite::Durable)
            return Result::StorageUncertain;
        ++candidate.archived;
        candidate.entries.resize(kLegacyTransactions);
        candidate.economy = economy;
        if (!carry) candidate.balance = 0;
        return persist(std::move(candidate));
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
        return persist(std::move(candidate));
    }
private:
    static bool validId(const TxId &id) noexcept {
        uint8_t v = 0; for (uint8_t b : id.bytes) v |= b; return v != 0;
    }
    static bool match(const Entry &e, uint32_t s, uint32_t r, uint64_t a) noexcept {
        return e.sender == s && e.receiver == r && e.amount == a;
    }
    int find(const TxId &id) const noexcept {
        for (size_t i=0;i<state_.entries.size();++i)
            if (state_.entries[i].phase != Phase::Empty && sameId(state_.entries[i].id,id))
                return static_cast<int>(i);
        return -1;
    }
    int freeSlot() const noexcept {
        for (size_t i=0;i<state_.entries.size();++i)
            if (state_.entries[i].phase == Phase::Empty) return static_cast<int>(i);
        return -1;
    }
    int terminalSlot() const noexcept {
        for (size_t i = 0; i < state_.entries.size(); ++i)
            if (terminal(state_.entries[i].phase)) return static_cast<int>(i);
        return -1;
    }
    bool canAddHistory() const noexcept {
        return fitsWalletQuota(state_, kArchiveChargeBytes) && store_.canArchive(state_.archived);
    }
    Result insert(const Entry &entry, uint64_t credit = 0) noexcept {
        State candidate = state_;
        int i = freeSlot();
        Entry archived{};
        if (i < 0) {
            i = terminalSlot();
            if (i >= 0) {
                if (!store_.canArchive(state_.archived)) return Result::Full;
                archived = state_.entries[i];
                archived.economy = state_.economy;
                if (archived.comment[0]) candidate.archivedCommentBytes += kCommentBytes;
                ++candidate.archived;
            } else {
                if (!store_.canGrow()) return Result::Full;
                i = static_cast<int>(candidate.entries.size());
                candidate.entries.push_back({});
            }
        }
        candidate.entries[i] = entry;
        candidate.balance += credit;
        if (!fitsWalletQuota(candidate)) return Result::Full;
        if (archived.phase != Phase::Empty) {
            const auto result = store_.archive(state_.owner, state_.archived, archived);
            if (result == ArchiveWrite::Full) return Result::Full;
            if (result != ArchiveWrite::Durable) return Result::StorageUncertain;
        }
        return persist(std::move(candidate));
    }
    Result persist(State next) noexcept {
        if (state_.sequence == UINT64_MAX) { fault_ = true; return Result::StorageUncertain; }
        next.sequence = state_.sequence + 1;
        if (store_.commit(next) != Write::Durable) {
            fault_ = true; return Result::StorageUncertain;
        }
        state_ = std::move(next);
        pending_ = state_.hasPendingTransfers();
        return Result::Ok;
    }
    DurableState &store_;
    State state_{};
    bool pending_ = false;
    bool ready_ = false;
    bool fault_ = false;
};
} // namespace HzWallet
