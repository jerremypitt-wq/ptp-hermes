// Host-only calculator and accounting simulation. No RF, modem, crypto,
// regional-law validation, or production backend is involved.
#include "horizon/HzLoRaAirtime.h"
#include "horizon/HzTxAirtimeBudget.h"
#include "horizon/HzMeshRelay.h"

#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <limits>
#include <type_traits>

using Budget = HzTxAirtimeBudgetCore;
static_assert(!std::is_destructible<Budget>::value, "do not delete a non-virtual base pointer");
static_assert(std::is_destructible<HzTxAirtimeBudget<1>>::value, "concrete object must be destructible");
static_assert(!std::is_copy_constructible<HzTxAirtimeBudget<1>>::value, "do not duplicate accounting state");
static_assert(!std::is_move_constructible<HzTxAirtimeBudget<1>>::value, "do not duplicate accounting state");

static HzLoRaAirtimeParams params(uint32_t bw, uint8_t sf, uint8_t coding, uint16_t preamble,
                                  bool implicit = false, bool crc = true, bool ldro = false)
{
    HzLoRaAirtimeParams p;
    p.bandwidthHz = bw;
    p.spreadingFactor = sf;
    p.codingRateDenominator = coding;
    p.preambleSymbols = preamble;
    p.header = implicit ? HzLoRaAirtimeParams::Header::Implicit : HzLoRaAirtimeParams::Header::Explicit;
    p.crc = crc ? HzLoRaAirtimeParams::Switch::On : HzLoRaAirtimeParams::Switch::Off;
    p.lowDataRateOptimize = ldro ? HzLoRaAirtimeParams::Switch::On : HzLoRaAirtimeParams::Switch::Off;
    return p;
}

static void calculator_examples_and_invalid()
{
    uint64_t us = 99;
    auto p = params(125000, 7, 5, 8);
    assert(HzLoRaAirtime::estimateUs(p, 20, us) && us == 56576);
    p = params(125000, 12, 5, 8, false, true, true);
    assert(HzLoRaAirtime::estimateUs(p, 20, us) && us == 1318912);
    p = params(250000, 11, 5, 8);
    assert(HzLoRaAirtime::estimateUs(p, 10, us) && us == 247808);
    assert(HzLoRaAirtime::estimateUs(p, 50, us) && us == 575488);
    assert(HzLoRaAirtime::estimateUs(p, 120, us) && us == 1067008);
    assert(!HzLoRaAirtime::estimateUs(p, 0, us) && us == 0);
    assert(!HzLoRaAirtime::estimateUs(p, 256, us) && us == 0);
    assert(!HzLoRaAirtime::estimateUs(p, std::numeric_limits<size_t>::max(), us) && us == 0);
    auto bad = p; bad.bandwidthHz = 125001;
    assert(!HzLoRaAirtime::estimateUs(bad, 10, us) && us == 0);
    bad = p; bad.bandwidthHz = 0;
    assert(!HzLoRaAirtime::estimateUs(bad, 10, us) && us == 0);
    bad = p; bad.spreadingFactor = 6;
    assert(!HzLoRaAirtime::estimateUs(bad, 10, us) && us == 0);
    bad.spreadingFactor = 13;
    assert(!HzLoRaAirtime::estimateUs(bad, 10, us) && us == 0);
    bad = p; bad.codingRateDenominator = 4;
    assert(!HzLoRaAirtime::estimateUs(bad, 10, us) && us == 0);
    bad.codingRateDenominator = 9;
    assert(!HzLoRaAirtime::estimateUs(bad, 10, us) && us == 0);
    bad = p; bad.preambleSymbols = 0;
    assert(!HzLoRaAirtime::estimateUs(bad, 10, us) && us == 0);
    bad = p; bad.header = HzLoRaAirtimeParams::Header::Unspecified;
    assert(!HzLoRaAirtime::estimateUs(bad, 10, us) && us == 0);
    bad.header = static_cast<HzLoRaAirtimeParams::Header>(255);
    assert(!HzLoRaAirtime::estimateUs(bad, 10, us) && us == 0);
    bad = p; bad.crc = HzLoRaAirtimeParams::Switch::Unspecified;
    assert(!HzLoRaAirtime::estimateUs(bad, 10, us) && us == 0);
    bad.crc = static_cast<HzLoRaAirtimeParams::Switch>(255);
    assert(!HzLoRaAirtime::estimateUs(bad, 10, us) && us == 0);
    bad = p; bad.lowDataRateOptimize = HzLoRaAirtimeParams::Switch::Unspecified;
    assert(!HzLoRaAirtime::estimateUs(bad, 10, us) && us == 0);
    bad.lowDataRateOptimize = static_cast<HzLoRaAirtimeParams::Switch>(255);
    assert(!HzLoRaAirtime::estimateUs(bad, 10, us) && us == 0);
    bad = HzLoRaAirtimeParams{};
    assert(!HzLoRaAirtime::estimateUs(bad, 10, us) && us == 0);
}

static void accounting_and_failure_states()
{
    HzTxAirtimeBudget<2> ledger(1000, 100);
    uint64_t ticket = 99, temp = 99;
    assert(ledger.configured() && !ledger.started());
    assert(ledger.request(0, 60, ticket) == Budget::Request::NotStarted && ticket == 0);
    assert(ledger.begin(10) == Budget::Start::Started);
    assert(ledger.begin(UINT64_MAX) == Budget::Start::AlreadyStarted);
    assert(ledger.request(1009, 60, ticket) == Budget::Request::Cooling && !ticket);
    assert(ledger.request(1008, 60, ticket) == Budget::Request::ClockError && !ticket);
    assert(ledger.request(9999, 0, ticket) == Budget::Request::InvalidBound);
    assert(ledger.request(9999, 101, ticket) == Budget::Request::InvalidBound);
    assert(ledger.request(1010, 60, ticket) == Budget::Request::Granted && ticket == 1);
    assert(ledger.inFlight() && ledger.activeTicket() == ticket && ledger.reservedUs() == 60);
    assert(ledger.request(1011, 1, temp) == Budget::Request::InFlight && temp == 0);
    assert(ledger.activeTicket() == ticket); // recover an overwritten output variable
    assert(ledger.finish(ticket + 1, Budget::Outcome::Emitted, 50, 9999) == Budget::Finish::BadTicket);
    assert(ledger.finish(ticket, static_cast<Budget::Outcome>(255), 50, 9999) == Budget::Finish::BadOutcome);
    assert(ledger.finish(ticket, Budget::Outcome::Emitted, 0, 9999) == Budget::Finish::BadMeasurement);
    assert(ledger.finish(ticket, Budget::Outcome::NoEmission, 1, 9999) == Budget::Finish::BadMeasurement);
    assert(ledger.finish(ticket, Budget::Outcome::Emitted, 50, 1010) == Budget::Finish::ClockError);
    assert(ledger.inFlight() && ledger.recordedUs() == 0);
    assert(ledger.finish(ticket, Budget::Outcome::Emitted, 50, 1011) == Budget::Finish::Done);
    assert(!ledger.inFlight() && !ledger.activeTicket() && !ledger.reservedUs());
    assert(ledger.recordedUs() == 60 && ledger.eventCount() == 1); // charge the WHOLE bound
    assert(ledger.finish(ticket, Budget::Outcome::NoEmission, 0, 1011) == Budget::Finish::BadTicket);
    assert(ledger.request(1011, 41, temp) == Budget::Request::BudgetExceeded && !temp);
    assert(ledger.request(1011, 40, temp) == Budget::Request::Granted && temp > ticket);
    assert(ledger.finish(temp, Budget::Outcome::NoEmission, 0, 1011) == Budget::Finish::Done);
    assert(ledger.recordedUs() == 60 && ledger.eventCount() == 1);
    assert(ledger.request(1011, 40, temp) == Budget::Request::Granted);
    assert(ledger.finish(temp, Budget::Outcome::UncertainStopped, 40, 1012) == Budget::Finish::Done);
    assert(ledger.recordedUs() == 100 && ledger.eventCount() == 2);
    assert(ledger.request(2010, 1, temp) == Budget::Request::LedgerFull);
    assert(ledger.request(2011, 60, temp) == Budget::Request::Granted); // first expires exactly here
    assert(ledger.recordedUs() == 40 && ledger.eventCount() == 1);
    assert(ledger.finish(temp, Budget::Outcome::NoEmission, 0, 2011) == Budget::Finish::Done);
    assert(ledger.request(2012, 100, temp) == Budget::Request::Granted); // second now expires
    assert(ledger.finish(temp, Budget::Outcome::Emitted, 100, 2012) == Budget::Finish::Done);
    assert(ledger.request(3011, 1, temp) == Budget::Request::BudgetExceeded);
    assert(ledger.request(3012, 100, temp) == Budget::Request::Granted);
    assert(ledger.finish(temp, Budget::Outcome::NoEmission, 0, 3012) == Budget::Finish::Done);

    HzTxAirtimeBudget<1> zeroWindow(0, 1), zeroLimit(10, 0), excessive(10, 11);
    assert(!zeroWindow.configured() && !zeroLimit.configured() && !excessive.configured());
    assert(zeroWindow.begin(0) == Budget::Start::InvalidConfiguration);
    assert(zeroLimit.request(0, 1, temp) == Budget::Request::InvalidConfiguration && !temp);
    assert(excessive.finish(1, Budget::Outcome::NoEmission, 0, 0) == Budget::Finish::InvalidConfiguration);

    HzTxAirtimeBudget<1> full(100, 100);
    assert(full.begin(0) == Budget::Start::Started);
    assert(full.request(100, 1, ticket) == Budget::Request::Granted);
    assert(full.finish(ticket, Budget::Outcome::Emitted, 1, 100) == Budget::Finish::Done);
    assert(full.request(101, 1, ticket) == Budget::Request::LedgerFull); // no silent eviction
    assert(full.eventCount() == 1 && full.recordedUs() == 1);
    assert(full.request(200, 1, ticket) == Budget::Request::Granted);
    assert(full.finish(ticket, Budget::Outcome::NoEmission, 0, 200) == Budget::Finish::Done);

    HzTxAirtimeBudget<1> overrun(100, 100);
    assert(overrun.begin(0) == Budget::Start::Started);
    assert(overrun.request(100, 40, ticket) == Budget::Request::Granted);
    assert(overrun.finish(ticket, Budget::Outcome::Emitted, 41, 100) == Budget::Finish::Overrun);
    assert(overrun.faulted() && !overrun.inFlight() && !overrun.reservedUs());
    assert(overrun.request(9999, 1, temp) == Budget::Request::Fault && !temp);
    assert(overrun.finish(ticket, Budget::Outcome::NoEmission, 0, 9999) == Budget::Finish::Fault);
    assert(overrun.begin(9999) == Budget::Start::AlreadyStarted); // cannot erase a fault
    HzTxAirtimeBudget<1> reconstructed(100, 100);
    assert(reconstructed.begin(100) == Budget::Start::Started); // only after RF stopped and callbacks fenced
    assert(reconstructed.request(199, 1, temp) == Budget::Request::Cooling);
    assert(reconstructed.request(200, 1, temp) == Budget::Request::Granted);
    assert(reconstructed.finish(temp, Budget::Outcome::NoEmission, 0, 200) == Budget::Finish::Done);

    const uint64_t max = std::numeric_limits<uint64_t>::max();
    HzTxAirtimeBudget<1> edge(1000, 100);
    assert(edge.begin(max - 1000) == Budget::Start::Started);
    assert(edge.request(max - 1, 1, ticket) == Budget::Request::Cooling);
    assert(edge.request(max, 1, ticket) == Budget::Request::Granted);
    assert(edge.finish(ticket, Budget::Outcome::Emitted, 1, max) == Budget::Finish::Done);
    assert(edge.request(0, 1, ticket) == Budget::Request::ClockError); // never silently wrap
    HzTxAirtimeBudget<2> extreme(max, max);
    assert(extreme.begin(0) == Budget::Start::Started);
    assert(extreme.request(max - 1, max, ticket) == Budget::Request::Cooling);
    assert(extreme.request(max, max, ticket) == Budget::Request::Granted);
    assert(extreme.finish(ticket, Budget::Outcome::Emitted, max, max) == Budget::Finish::Done);
    assert(extreme.recordedUs() == max && extreme.eventCount() == 1);
    assert(extreme.request(max, 1, ticket) == Budget::Request::BudgetExceeded);
}

static void simulated_relay_and_local_share_a_budget()
{
    uint64_t theoretical = 0;
    auto p = params(250000, 11, 5, 8);
    assert(HzLoRaAirtime::estimateUs(p, 50, theoretical) && theoretical == 575488);
    // Fictional 10-second / 1-second policy, NOT a regional rule. This uses
    // theoretical airtime without a hardware margin solely in this simulation.
    HzTxAirtimeBudget<4> budget(10000000, 1000000);
    assert(budget.begin(0) == Budget::Start::Started);
    HzMeshRelay<2, 4> relay(2);
    std::array<uint8_t, 50> bytes{};
    HzRelayFrame f;
    f.header.source = 1; f.header.destination = 3; f.header.packetId = 9;
    f.header.hopLimit = 2; f.header.relayAllowed = true;
    f.bytes = bytes.data(); f.size = bytes.size();
    assert(relay.receiveAuthenticated(f, 0, 0) == HzMeshRelayCore::Admission::Queued);
    HzRelayOffer offer;
    uint64_t t = 0, other = 0;
    assert(relay.poll(50, offer) == HzMeshRelayCore::Poll::Ready);
    assert(budget.request(50000, theoretical, t) == Budget::Request::Cooling);
    // The synthetic backend has NOT sent anything: retain relay for retry.
    assert(relay.finish(offer.ticket, HzMeshRelayCore::Outcome::Busy, 50) == HzMeshRelayCore::Finish::Done);
    assert(relay.poll(10000, offer) == HzMeshRelayCore::Poll::Ready);
    assert(budget.request(10000000, theoretical, t) == Budget::Request::Granted);
    // Backend copied the data and accepted the relay, but RF completion has
    // not yet occurred: the global budget must remain reserved.
    assert(relay.finish(offer.ticket, HzMeshRelayCore::Outcome::Accepted, 10000) == HzMeshRelayCore::Finish::Done);
    assert(budget.request(10000001, 100000, other) == Budget::Request::InFlight && !other);
    assert(budget.finish(t, Budget::Outcome::Emitted, theoretical, 10575488) == Budget::Finish::Done);
    // A local-origin packet competes with the same budget, independently of
    // the relay-only 2-second hand-off gap. This is still only a host model.
    assert(budget.request(10575488, 500000, other) == Budget::Request::BudgetExceeded);
    assert(budget.request(10575488, 100000, other) == Budget::Request::Granted);
    assert(budget.finish(other, Budget::Outcome::UncertainStopped, 100000, 10675488) == Budget::Finish::Done);
    assert(budget.recordedUs() == 675488);
    assert(budget.request(20575487, 400000, other) == Budget::Request::BudgetExceeded);
    assert(budget.request(20575488, 400000, other) == Budget::Request::Granted);
    assert(budget.finish(other, Budget::Outcome::NoEmission, 0, 20575488) == Budget::Finish::Done);
}

struct Audit { uint64_t end, upper; };
static uint32_t randomWord(uint32_t &state)
{
    state ^= state << 13; state ^= state >> 17; state ^= state << 5;
    return state;
}

static void randomized_budget_invariant()
{
    std::array<unsigned, 11> results{};
    unsigned sent = 0, noEmission = 0, uncertain = 0;
    for (uint32_t seed = 1; seed <= 8; ++seed) {
        uint32_t random = 0x12345678u + seed;
        HzTxAirtimeBudget<4> budget(1000, 300);
        assert(budget.begin(0) == Budget::Start::Started);
        std::deque<Audit> audit;
        uint64_t now = 0, active = 0, bound = 0;
        for (unsigned i = 0; i < 25000; ++i) {
            now += randomWord(random) % 121;
            if (active && randomWord(random) % 4 == 0) {
                const unsigned choice = randomWord(random) % 3;
                const auto outcome = static_cast<Budget::Outcome>(choice);
                const uint64_t measured = outcome == Budget::Outcome::NoEmission ? 0 : bound;
                assert(budget.finish(active, outcome, measured, now) == Budget::Finish::Done);
                if (outcome != Budget::Outcome::NoEmission) audit.push_back({now, bound});
                if (outcome == Budget::Outcome::Emitted) ++sent;
                else if (outcome == Budget::Outcome::NoEmission) ++noEmission;
                else ++uncertain;
                active = 0; bound = 0;
            } else {
                const uint64_t requested = 1 + randomWord(random) % 120;
                uint64_t ticket = UINT64_MAX;
                const auto result = budget.request(now, requested, ticket);
                ++results[static_cast<unsigned>(result)];
                if (active) {
                    assert(result == Budget::Request::InFlight && !ticket);
                    assert(budget.activeTicket() == active && budget.reservedUs() == bound);
                } else if (now < 1000) {
                    assert(result == Budget::Request::Cooling && !ticket);
                } else {
                    while (!audit.empty() && now - audit.front().end >= 1000) audit.pop_front();
                    uint64_t sum = 0;
                    for (const auto &event : audit) sum += event.upper;
                    assert(audit.size() == budget.eventCount() && sum == budget.recordedUs());
                    if (audit.size() == 4) {
                        assert(result == Budget::Request::LedgerFull && !ticket);
                    } else if (sum + requested > 300) {
                        assert(result == Budget::Request::BudgetExceeded && !ticket);
                    } else {
                        assert(result == Budget::Request::Granted && ticket);
                        active = ticket;
                        bound = requested;
                    }
                }
            }
        }
    }
    assert(results[static_cast<unsigned>(Budget::Request::Granted)] > 10);
    assert(results[static_cast<unsigned>(Budget::Request::InFlight)] > 10);
    assert(results[static_cast<unsigned>(Budget::Request::Cooling)] > 0);
    assert(results[static_cast<unsigned>(Budget::Request::LedgerFull)] > 10);
    assert(results[static_cast<unsigned>(Budget::Request::BudgetExceeded)] > 10);
    assert(sent > 10 && noEmission > 10 && uncertain > 10);
}

static void emit_vectors()
{
    const unsigned lengths[] = {1, 2, 3, 4, 9, 10, 20, 31, 50, 64, 120, 128, 199, 254, 255};
    for (uint32_t bandwidth : {125000u, 250000u, 500000u})
        for (uint8_t sf = 7; sf <= 12; ++sf)
            for (uint8_t coding = 5; coding <= 8; ++coding)
                for (uint16_t preamble : {uint16_t(1), uint16_t(8), uint16_t(12), uint16_t(65535)})
                    for (unsigned flags = 0; flags < 8; ++flags)
                        for (unsigned length : lengths) {
                            auto p = params(bandwidth, sf, coding, preamble, flags & 1, flags & 2, flags & 4);
                            uint64_t us = 0;
                            assert(HzLoRaAirtime::estimateUs(p, length, us));
                            std::printf("%u %u %u %u %u %u %llu\n", bandwidth, sf, coding, preamble, flags,
                                        length, static_cast<unsigned long long>(us));
                        }
}

int main(int argc, char **argv)
{
    if (argc == 2 && std::strcmp(argv[1], "--vectors") == 0) {
        emit_vectors();
        return 0;
    }
    assert(argc == 1);
    calculator_examples_and_invalid();
    accounting_and_failure_states();
    simulated_relay_and_local_share_a_budget();
    randomized_budget_invariant();
    std::puts("200000 simulated airtime-accounting actions across 8 seeds; no radio");
}
