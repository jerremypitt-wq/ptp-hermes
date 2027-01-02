#include "horizon/HzTxAirtimeBudget.h"

#include <limits>

HzTxAirtimeBudgetCore::HzTxAirtimeBudgetCore(HzTxAirtimeBudgetDetail::Event *events, size_t capacity,
                                             uint64_t windowUs, uint64_t limitUs)
    : events_(events), capacity_(capacity), windowUs_(windowUs), limitUs_(limitUs),
      configured_(events && capacity > 0 && capacity <= kMaxEntries && windowUs > 0 && limitUs > 0 && limitUs <= windowUs)
{
}

bool HzTxAirtimeBudgetCore::observe(uint64_t nowUs)
{
    if (nowUs < lastNowUs_)
        return false;
    lastNowUs_ = nowUs;
    return true;
}

void HzTxAirtimeBudgetCore::prune(uint64_t nowUs)
{
    // The whole event remains charged for a full window AFTER it ended. Thus
    // a partially overlapping earlier attempt is never undercounted.
    while (count_ > 0 && nowUs - events_[head_].endedUs >= windowUs_) {
        recordedUs_ -= events_[head_].reservedUs;
        events_[head_] = HzTxAirtimeBudgetDetail::Event{};
        head_ = (head_ + 1) % capacity_;
        --count_;
    }
}

HzTxAirtimeBudgetCore::Start HzTxAirtimeBudgetCore::begin(uint64_t nowUs)
{
    if (!configured_)
        return Start::InvalidConfiguration;
    if (started_)
        return Start::AlreadyStarted;
    started_ = true;
    startedUs_ = lastNowUs_ = nowUs;
    return Start::Started;
}

HzTxAirtimeBudgetCore::Request HzTxAirtimeBudgetCore::request(uint64_t nowUs, uint64_t upperUs, uint64_t &ticket)
{
    ticket = 0;
    if (!configured_)
        return Request::InvalidConfiguration;
    if (!started_)
        return Request::NotStarted;
    if (faulted_)
        return Request::Fault;
    if (upperUs == 0 || upperUs > limitUs_)
        return Request::InvalidBound;
    if (!observe(nowUs))
        return Request::ClockError;
    if (activeTicket_)
        return Request::InFlight;
    if (nowUs - startedUs_ < windowUs_)
        return Request::Cooling;
    prune(nowUs);
    if (count_ == capacity_)
        return Request::LedgerFull;
    // Subtraction avoids overflow, even for a very large policy window.
    if (upperUs > limitUs_ - recordedUs_)
        return Request::BudgetExceeded;
    if (nextTicket_ == std::numeric_limits<uint64_t>::max())
        return Request::TokenExhausted;
    reservedUs_ = upperUs;
    activeTicket_ = ++nextTicket_;
    ticket = activeTicket_;
    return Request::Granted;
}

HzTxAirtimeBudgetCore::Finish HzTxAirtimeBudgetCore::finish(uint64_t ticket, Outcome outcome,
                                                            uint64_t observedUpperUs, uint64_t nowUs)
{
    if (!configured_)
        return Finish::InvalidConfiguration;
    if (faulted_)
        return Finish::Fault;
    if (activeTicket_ == 0 || ticket == 0 || ticket != activeTicket_)
        return Finish::BadTicket;
    if (outcome != Outcome::NoEmission && outcome != Outcome::Emitted && outcome != Outcome::UncertainStopped)
        return Finish::BadOutcome;
    if ((outcome == Outcome::NoEmission && observedUpperUs != 0) ||
        (outcome != Outcome::NoEmission && observedUpperUs == 0))
        return Finish::BadMeasurement;
    if (!observe(nowUs))
        return Finish::ClockError;

    if (observedUpperUs > reservedUs_) {
        // The past violation cannot be repaired by accounting. Refuse all
        // further grants until the owner has addressed the cause and reset
        // through a fresh full quiet period.
        faulted_ = true;
        activeTicket_ = reservedUs_ = 0;
        return Finish::Overrun;
    }
    if (outcome != Outcome::NoEmission) {
        // A slot and the full amount were reserved by request(); a single
        // owner cannot add another event while this grant is in flight.
        const size_t tail = (head_ + count_) % capacity_;
        events_[tail] = {nowUs, reservedUs_};
        ++count_;
        recordedUs_ += reservedUs_;
    }
    activeTicket_ = reservedUs_ = 0;
    return Finish::Done;
}
