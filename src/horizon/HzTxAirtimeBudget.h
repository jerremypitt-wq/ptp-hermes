#pragma once

#include <array>
#include <stddef.h>
#include <stdint.h>

namespace HzTxAirtimeBudgetDetail {
struct Event {
    uint64_t endedUs = 0;
    uint64_t reservedUs = 0;
};
template <size_t Capacity> struct Storage {
    std::array<Event, Capacity> events{};
};
} // namespace HzTxAirtimeBudgetDetail

// Experimental, single-owner rolling airtime accounting; not connected to a
// radio or the existing application. No heap, OS, filesystem or Meshtastic.
// This component is NOT a claim of legal compliance. The caller must choose a
// policy after independently determining local requirements, frequency, power,
// channel access, sub-band and all relevant limits. Other constraints can be
// stricter or use a different time window. There is no automatic RF shutdown.
//
// Preconditions for the accounting invariant:
// - ONE coordinator accounts for EVERY transmission on the governed resource,
//   including local text, relays, retries, ACKs and other firmware/radios. No
//   untracked transmitter or competing instance may use it.
// - begin() is called only after any earlier/pending emission is confirmed
//   stopped; all old callbacks must be fenced. It enforces a full quiet
//   window, including after reboot/reconstruction or policy changes.
// - Time is a continuous monotonic uint64 microsecond clock and does not
//   advance faster than real elapsed time in a way that could expire entries
//   early. The backend must account for clock error, sleep, resets and wrap.
// - The caller supplies a conservative upper bound for the COMPLETE physical
//   transmission before RF starts. It must include every encoded byte and any
//   measured safety margin. The theoretical LoRa estimate alone is not proof
//   of an upper bound. Driver/configuration/radio mismatch defeats accounting.
// - A grant lasts until the radio is confirmed stopped. The completion time is
//   no earlier than the actual last RF emission; no later queued transmission
//   is possible. If that cannot be guaranteed, keep the reservation active and
//   keep the transmitter disabled: do not call finish() as if it were stopped.
//
// Each completed/uncertain attempt consumes its ENTIRE reserved bound until a
// full window after completion; no early eviction is allowed. This deliberately
// overcounts any partial overlap with a rolling window. One outstanding grant
// blocks all other grants. Entries, history and tickets are in RAM only. All
// methods are synchronous and not thread-safe. This is not a replay/crypto,
// packet-delivery or channel-busy mechanism.
class HzTxAirtimeBudgetCore
{
  public:
    static constexpr size_t kMaxEntries = 128;

    enum class Start : uint8_t { Started, AlreadyStarted, InvalidConfiguration };
    enum class Request : uint8_t {
        Granted, NotStarted, Cooling, InFlight, BudgetExceeded, LedgerFull,
        InvalidBound, ClockError, TokenExhausted, Fault, InvalidConfiguration
    };
    // NoEmission requires proof the attempt did not emit at all. Emitted and
    // UncertainStopped both charge the full reservation. For an uncertain
    // outcome there may have been at most one emission within that bound and
    // the radio must be stopped so it cannot emit later.
    enum class Outcome : uint8_t { NoEmission, Emitted, UncertainStopped };
    enum class Finish : uint8_t {
        Done, BadTicket, BadOutcome, BadMeasurement, ClockError, Overrun, Fault, InvalidConfiguration
    };

    HzTxAirtimeBudgetCore(const HzTxAirtimeBudgetCore &) = delete;
    HzTxAirtimeBudgetCore &operator=(const HzTxAirtimeBudgetCore &) = delete;
    HzTxAirtimeBudgetCore(HzTxAirtimeBudgetCore &&) = delete;
    HzTxAirtimeBudgetCore &operator=(HzTxAirtimeBudgetCore &&) = delete;

    bool configured() const { return configured_; }
    bool started() const { return started_; }
    bool faulted() const { return faulted_; }
    bool inFlight() const { return activeTicket_ != 0; }
    // Recover the one existing reservation, not permission for a new attempt.
    // Both values become zero on finish; tickets can repeat after reconstruction.
    uint64_t activeTicket() const { return activeTicket_; }
    uint64_t reservedUs() const { return reservedUs_; }
    uint64_t windowUs() const { return windowUs_; }
    uint64_t limitUs() const { return limitUs_; }
    // A conservative snapshot, possibly including expired entries until the
    // next valid request() prunes them. It does NOT include an active grant.
    uint64_t recordedUs() const { return recordedUs_; }
    size_t eventCount() const { return count_; }

    // Only once per instance; zero is a valid timestamp. Repeated begin must
    // not erase history or restart the quiet period.
    Start begin(uint64_t nowUs);

    // Clears ticket on every non-Granted result. A grant reserves upperUs;
    // 0 or an amount greater than the entire limit is InvalidBound. A full
    // ledger fails closed instead of dropping old events. Invalid arguments,
    // invalid tickets/outcomes and clock rollback do not advance the clock.
    Request request(uint64_t nowUs, uint64_t upperUs, uint64_t &ticket);

    // observedUpperUs is 0 ONLY for NoEmission; otherwise it is a conservative
    // upper bound on the just-stopped attempt. If it exceeds the reservation,
    // Overrun latches Fault and no further grant is possible. This cannot undo
    // an already excessive transmission. Correct the cause, confirm silence,
    // fence callbacks and reconstruct before another full quiet window.
    // Wrong tickets, invalid enum, invalid measurement or clock rollback keep
    // the original reservation intact for a later valid completion.
    Finish finish(uint64_t ticket, Outcome outcome, uint64_t observedUpperUs, uint64_t nowUs);

  protected:
    HzTxAirtimeBudgetCore(HzTxAirtimeBudgetDetail::Event *events, size_t capacity,
                          uint64_t windowUs, uint64_t limitUs);
    ~HzTxAirtimeBudgetCore() = default;

  private:
    bool observe(uint64_t nowUs);
    void prune(uint64_t nowUs);

    HzTxAirtimeBudgetDetail::Event *const events_;
    const size_t capacity_;
    const uint64_t windowUs_, limitUs_;
    const bool configured_;
    size_t head_ = 0, count_ = 0;
    uint64_t recordedUs_ = 0, lastNowUs_ = 0, startedUs_ = 0;
    uint64_t nextTicket_ = 0, activeTicket_ = 0, reservedUs_ = 0;
    bool started_ = false, faulted_ = false;
};

// The capacity is a bound on accounting entries, not on network size. Place
// large instances outside an ESP task stack and measure real memory use.
template <size_t Capacity>
class HzTxAirtimeBudget final : private HzTxAirtimeBudgetDetail::Storage<Capacity>, public HzTxAirtimeBudgetCore
{
    static_assert(Capacity > 0 && Capacity <= kMaxEntries, "airtime budget capacity must be 1..128");
    using Storage = HzTxAirtimeBudgetDetail::Storage<Capacity>;

  public:
    // No policy defaults are provided: values are experimental, must be
    // explicitly chosen, and must satisfy 0 < limitUs <= windowUs.
    HzTxAirtimeBudget(uint64_t windowUs, uint64_t limitUs)
        : Storage(), HzTxAirtimeBudgetCore(this->events.data(), Capacity, windowUs, limitUs) {}
};
