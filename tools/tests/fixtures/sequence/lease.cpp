// Persistent store DOUBLE; not a filesystem/power-loss hardware test.
#include "horizon/HzSequenceLease.h"
#include <cassert>
#include <set>
#include <type_traits>
using S = HzSequenceLease;
using A = IHzSequenceLeaseStore::Advance;
struct Store : IHzSequenceLeaseStore {
    uint64_t high = 0;
    bool readOk = true;
    A result = A::Committed;
    bool commitOnError = false;
    unsigned reads = 0, writes = 0;
    bool readHighWater(uint32_t source, uint64_t session, uint64_t &out) noexcept override {
        assert(source == 42 && session == 99);
        ++reads; out = high; return readOk;
    }
    A advance(uint32_t source, uint64_t session, uint64_t expected, uint64_t desired) noexcept override {
        assert(source == 42 && session == 99 && desired > expected);
        ++writes;
        if (expected != high) return A::Conflict;
        if (result == A::Committed || commitOnError) high = desired;
        return result;
    }
};
static_assert(!std::is_copy_constructible<S>::value, "no duplicate allocator state");
static_assert(!std::is_move_constructible<S>::value, "stable store owner");
int main() {
    Store store;
    S cold(store);
    uint64_t n = 777;
    assert(cold.next(n) == S::Next::NotStarted && n == 0);
    assert(cold.begin(0, 99, 4) == S::Start::InvalidBinding);
    assert(cold.begin(UINT32_MAX, 99, 4) == S::Start::InvalidBinding);
    assert(cold.begin(42, 0, 4) == S::Start::InvalidBinding);
    assert(cold.begin(42, 99, 0) == S::Start::InvalidLeaseSize);
    assert(!store.reads && !store.writes);
    assert(cold.begin(42, 99, 4) == S::Start::Ready);
    assert(cold.next(n) == S::Next::Issued && n == 1 && store.high == 4);
    assert(cold.begin(42, 99, 1) == S::Start::AlreadyStarted);
    assert(cold.next(n) == S::Next::Issued && n == 2 && store.writes == 1);
    // Restart burns unused 3 and 4, not just numbers returned to the caller.
    S restarted(store);
    assert(restarted.begin(42, 99, 4) == S::Start::Ready);
    assert(restarted.next(n) == S::Next::Issued && n == 5 && store.high == 8);
    // Live allocators may finish their disjoint cached ranges. Once exhausted,
    // an obsolete expected high-water fails closed instead of reusing a range.
    assert(cold.next(n) == S::Next::Issued && n == 3);
    assert(cold.next(n) == S::Next::Issued && n == 4);
    assert(cold.next(n) == S::Next::StoreConflict && n == 0);
    assert(cold.next(n) == S::Next::Fault && n == 0);
    for (bool persisted : {false, true}) {
        Store failing;
        S failed(failing);
        assert(failed.begin(42, 99, 8) == S::Start::Ready);
        failing.result = A::Error;
        failing.commitOnError = persisted;
        assert(failed.next(n) == S::Next::StoreError && n == 0);
        assert(failed.state() == S::State::Fault);
        failing.result = A::Committed;
        assert(failed.next(n) == S::Next::Fault && n == 0);
        S retry(failing);
        assert(retry.begin(42, 99, 8) == S::Start::Ready);
        assert(retry.next(n) == S::Next::Issued && n == (persisted ? 9u : 1u));
    }
    Store unreadable;
    unreadable.readOk = false;
    S failedRead(unreadable);
    assert(failedRead.begin(42, 99, 1) == S::Start::StoreError);
    assert(failedRead.next(n) == S::Next::Fault && n == 0);
    assert(failedRead.begin(42, 99, 1) == S::Start::AlreadyStarted);
    // Terminal boundary, saturating final lease, then no integer wrap.
    Store terminal;
    terminal.high = UINT64_MAX - 2;
    S last(terminal);
    assert(last.begin(42, 99, UINT32_MAX) == S::Start::Ready);
    assert(last.next(n) == S::Next::Issued && n == UINT64_MAX - 1);
    assert(last.next(n) == S::Next::Issued && n == UINT64_MAX);
    assert(last.state() == S::State::Exhausted);
    assert(last.next(n) == S::Next::Exhausted && n == 0);
    S exhausted(terminal);
    assert(exhausted.begin(42, 99, 1) == S::Start::Exhausted);
    assert(exhausted.next(n) == S::Next::Exhausted && n == 0);

    // Repeated simulated process loss: a new allocator reads durable high,
    // optionally emits only a prefix of the lease, then loses all RAM state.
    Store durable;
    std::set<uint64_t> issued;
    uint64_t rng = 123;
    for (unsigned round = 0; round < 10000; ++round) {
        rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
        const unsigned batch = 1 + rng % 64;
        S process(durable);
        const uint64_t oldHigh = durable.high;
        assert(process.begin(42, 99, batch) == S::Start::Ready);
        for (unsigned i = 0; i < rng % 40; ++i) {
            assert(process.next(n) == S::Next::Issued);
            assert(n > oldHigh && n <= durable.high);
            assert(issued.insert(n).second);
        }
    }
    // Negative control: a lying/rolled-back backend defeats this component.
    Store rolledBack;
    { S first(rolledBack); assert(first.begin(42, 99, 8) == S::Start::Ready);
      assert(first.next(n) == S::Next::Issued && n == 1); }
    rolledBack.high = 0;
    S unsafe(rolledBack);
    assert(unsafe.begin(42, 99, 8) == S::Start::Ready);
    assert(unsafe.next(n) == S::Next::Issued && n == 1); // deliberately demonstrates reuse
}
