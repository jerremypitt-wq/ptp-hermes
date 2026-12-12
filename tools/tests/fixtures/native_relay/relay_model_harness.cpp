// Differential state-machine test: a deliberately simple host-only model
// uses dynamic containers and compares every result, byte and counter with the
// bounded production scheduler. It does not model authentication or radio.
#include "horizon/HzMeshRelay.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <limits>
#include <utility>
#include <vector>

using Relay = HzMeshRelayCore;
using Key = std::pair<uint32_t, uint32_t>;

struct Record {
    HzRelayHeader header;
    std::vector<uint8_t> bytes;
    uint64_t entered;
    uint16_t wait;
};

struct ModelOffer {
    HzRelayHeader header{};
    std::vector<uint8_t> bytes;
    uint64_t ticket = 0;
};

class Model {
  public:
    explicit Model(uint32_t local) : local_(local) {}
    size_t queued() const { return queue_.size(); }
    size_t remembered() const { return seen_.size(); }
    uint64_t activeTicket() const { return active_; }

    Relay::Admission receive(const HzRelayFrame &f, uint64_t time, uint16_t offset)
    {
        const auto &h = f.header;
        if (h.source == 0 || h.source == UINT32_MAX || h.destination == 0 || h.hopLimit > 7 ||
            h.hops > h.hopLimit || !f.bytes || f.size == 0 || f.size > 255 || offset > 250)
            return Relay::Admission::Invalid;
        if (!clock(time)) return Relay::Admission::ClockError;
        if (h.source == local_) return Relay::Admission::Self;
        if (!h.relayAllowed) return Relay::Admission::NotRelayable;
        if (h.hops == h.hopLimit) return Relay::Admission::HopLimit;
        const Key key(h.source, h.packetId);
        for (const auto &record : queue_)
            if (Key(record.header.source, record.header.packetId) == key) return Relay::Admission::Duplicate;
        if (std::find(seen_.begin(), seen_.end(), key) != seen_.end()) return Relay::Admission::Duplicate;
        if (queue_.size() == 4) return Relay::Admission::Full;
        queue_.push_back({h, std::vector<uint8_t>(f.bytes, f.bytes + f.size), time,
                          static_cast<uint16_t>(50 + offset)});
        remember(key);
        return Relay::Admission::Queued;
    }

    Relay::Poll poll(uint64_t time, ModelOffer &offer)
    {
        offer = ModelOffer{};
        if (!clock(time)) return Relay::Poll::ClockError;
        if (active_) {
            populate(offer, flight_, active_);
            return Relay::Poll::InFlight;
        }
        if (queue_.empty()) return Relay::Poll::Empty;
        if ((hasTx_ && time - tx_ < 2000) || (hasBusy_ && time - busy_ < 50)) return Relay::Poll::Waiting;
        size_t index = 0;
        while (index < queue_.size() && time - queue_[index].entered < queue_[index].wait) ++index;
        if (index == queue_.size()) return Relay::Poll::Waiting;
        if (serial_ == std::numeric_limits<uint64_t>::max()) return Relay::Poll::TokenExhausted;
        flight_ = index;
        active_ = ++serial_;
        populate(offer, flight_, active_);
        return Relay::Poll::Ready;
    }

    Relay::Finish finish(uint64_t ticket, Relay::Outcome outcome, uint64_t time)
    {
        if (!active_ || ticket == 0 || ticket != active_) return Relay::Finish::BadTicket;
        if (outcome != Relay::Outcome::Accepted && outcome != Relay::Outcome::Busy &&
            outcome != Relay::Outcome::Rejected && outcome != Relay::Outcome::Uncertain)
            return Relay::Finish::BadOutcome;
        if (!clock(time)) return Relay::Finish::ClockError;
        Record &record = queue_[flight_];
        const Key key(record.header.source, record.header.packetId);
        if (outcome == Relay::Outcome::Busy) {
            record.entered = time;
            record.wait = 50;
            busy_ = time;
            hasBusy_ = true;
        } else {
            if (outcome == Relay::Outcome::Rejected) {
                forget(key);
            } else {
                remember(key);
                tx_ = time;
                hasTx_ = true;
            }
            queue_.erase(queue_.begin() + static_cast<std::ptrdiff_t>(flight_));
        }
        active_ = 0;
        return Relay::Finish::Done;
    }

  private:
    bool clock(uint64_t time)
    {
        if (hasTime_ && time < time_) return false;
        time_ = time;
        hasTime_ = true;
        return true;
    }
    void forget(const Key &key)
    {
        auto it = std::find(seen_.begin(), seen_.end(), key);
        if (it != seen_.end()) seen_.erase(it);
    }
    void remember(const Key &key)
    {
        forget(key);
        seen_.push_back(key);
        if (seen_.size() > 7) seen_.pop_front();
    }
    void populate(ModelOffer &offer, size_t index, uint64_t ticket) const
    {
        offer.header = queue_[index].header;
        ++offer.header.hops;
        offer.bytes = queue_[index].bytes;
        offer.ticket = ticket;
    }
    const uint32_t local_;
    std::deque<Record> queue_;
    std::deque<Key> seen_;
    size_t flight_ = 0;
    uint64_t time_ = 0, tx_ = 0, busy_ = 0, serial_ = 0, active_ = 0;
    bool hasTime_ = false, hasTx_ = false, hasBusy_ = false;
};

static uint32_t next(uint32_t &state)
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

static bool sameHeader(const HzRelayHeader &a, const HzRelayHeader &b)
{
    return a.source == b.source && a.destination == b.destination && a.packetId == b.packetId &&
           a.hops == b.hops && a.hopLimit == b.hopLimit && a.relayAllowed == b.relayAllowed;
}

static void compareOffer(const HzRelayOffer &real, const ModelOffer &model, Relay::Poll result)
{
    if (result == Relay::Poll::Ready || result == Relay::Poll::InFlight) {
        assert(real.bytes && real.ticket == model.ticket && real.size == model.bytes.size());
        assert(sameHeader(real.header, model.header));
        assert(std::equal(model.bytes.begin(), model.bytes.end(), real.bytes));
    } else {
        assert(real.bytes == nullptr && real.size == 0 && real.ticket == 0);
        assert(sameHeader(real.header, HzRelayHeader{}));
    }
}

int main()
{
    std::array<unsigned, 9> admissions{};
    std::array<unsigned, 7> polls{};
    std::array<unsigned, 5> finishes{};
    std::array<unsigned, 4> completed{};
    for (uint32_t seed = 1; seed <= 8; ++seed) {
        uint32_t rng = seed * 0x9e3779b9u;
        HzMeshRelay<4, 7> real(99);
        Model model(99);
        uint64_t wall = 0, lastOffered = 0;
        const uint8_t *borrowed = nullptr;
        for (unsigned step = 0; step < 25000; ++step) {
            wall += next(rng) % 251;
            uint64_t now = wall;
            if ((next(rng) % 17) == 0 && wall > 1000) now = wall - 1000; // inject rollback
            const unsigned action = next(rng) % 100;
            if (action < 60) {
                std::array<uint8_t, 256> payload{};
                for (size_t i = 0; i < payload.size(); ++i)
                    payload[i] = static_cast<uint8_t>(step + i * 37 + seed);
                HzRelayFrame frame;
                frame.header.source = 1 + next(rng) % 4;
                frame.header.destination = (next(rng) & 1) ? UINT32_MAX : 99;
                frame.header.packetId = next(rng) % 6;
                frame.header.hopLimit = 1 + next(rng) % 7;
                frame.header.hops = next(rng) % frame.header.hopLimit;
                frame.header.relayAllowed = true;
                frame.bytes = payload.data();
                frame.size = (next(rng) & 1) ? 1 : 255;
                uint16_t jitter = next(rng) % 251;
                if ((next(rng) % 5) == 0) {
                    switch (next(rng) % 11) {
                    case 0: frame.header.source = 0; break;
                    case 1: frame.header.source = UINT32_MAX; break;
                    case 2: frame.header.source = 99; break;
                    case 3: frame.header.destination = 0; break;
                    case 4: frame.header.hopLimit = 8; break;
                    case 5: frame.header.hops = frame.header.hopLimit + 1; break;
                    case 6: frame.header.hops = frame.header.hopLimit; break;
                    case 7: frame.header.relayAllowed = false; break;
                    case 8: frame.bytes = nullptr; break;
                    case 9: frame.size = (next(rng) & 1) ? 0 : 256; break;
                    case 10: jitter = 251; break;
                    }
                }
                const auto expected = model.receive(frame, now, jitter);
                const auto actual = real.receiveAuthenticated(frame, now, jitter);
                assert(actual == expected);
                ++admissions[static_cast<unsigned>(actual)];
            } else if (action < 82) {
                HzRelayOffer actual;
                ModelOffer expected;
                const auto expectedResult = model.poll(now, expected);
                const auto actualResult = real.poll(now, actual);
                assert(actualResult == expectedResult);
                compareOffer(actual, expected, actualResult);
                ++polls[static_cast<unsigned>(actualResult)];
                if (actualResult == Relay::Poll::Ready) {
                    assert(!borrowed && actual.ticket > lastOffered);
                    lastOffered = actual.ticket;
                    borrowed = actual.bytes;
                } else if (actualResult == Relay::Poll::InFlight) {
                    assert(borrowed == actual.bytes && lastOffered == actual.ticket);
                }
            } else {
                uint64_t ticket = model.activeTicket();
                switch (next(rng) % 6) {
                case 0: ticket = 0; break;
                case 1: ticket = ticket ? ticket + 1 : lastOffered; break;
                case 2: ticket = lastOffered > 0 ? lastOffered - 1 : 0; break;
                default: break;
                }
                const unsigned kind = next(rng) % 5;
                const auto outcome = static_cast<Relay::Outcome>(kind);
                const auto expected = model.finish(ticket, outcome, now);
                const auto actual = real.finish(ticket, outcome, now);
                assert(actual == expected);
                ++finishes[static_cast<unsigned>(actual)];
                if (actual == Relay::Finish::Done) {
                    assert(borrowed && kind < 4);
                    ++completed[kind];
                    borrowed = nullptr;
                }
            }
            assert(real.queued() == model.queued() && real.remembered() == model.remembered());
        }
    }
    for (unsigned i = 0; i < 8; ++i) assert(admissions[i] > 0); // all except invalid configuration
    for (unsigned i = 0; i < 5; ++i) assert(polls[i] > 0); // ready, empty, waiting, in-flight, clock
    for (unsigned i = 0; i < 4; ++i) assert(finishes[i] > 0); // done, bad ticket/outcome, clock
    for (unsigned count : completed) assert(count > 10); // all four outcomes
    std::puts("200000 differential scheduler operations across 8 seeds");
}
