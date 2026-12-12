// Deterministic host simulation of the independent relay scheduler. The test
// explicitly supplies trusted-looking metadata and bytes; it does NOT implement
// authentication, encryption, a wire format, radio timing, or physical RF.
#include "horizon/HzMeshRelay.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <type_traits>

using Relay = HzMeshRelayCore;
static_assert(!std::is_destructible<Relay>::value, "do not delete the non-virtual base pointer");
static_assert(std::is_destructible<HzMeshRelay<1, 1>>::value, "concrete relay must be destructible");
static_assert(!std::is_copy_constructible<HzMeshRelay<1, 1>>::value, "borrowed views must remain stable");
static_assert(!std::is_move_constructible<HzMeshRelay<1, 1>>::value, "borrowed views must remain stable");

static HzRelayFrame frame(uint32_t source, uint32_t destination, uint32_t packetId,
                          uint8_t hops, uint8_t limit, const uint8_t *bytes, size_t size, bool relay = true)
{
    HzRelayFrame result;
    result.header.source = source;
    result.header.destination = destination;
    result.header.packetId = packetId;
    result.header.hops = hops;
    result.header.hopLimit = limit;
    result.header.relayAllowed = relay;
    result.bytes = bytes;
    result.size = size;
    return result;
}

static void invalid_and_boundaries()
{
    uint8_t bytes[255];
    for (size_t i = 0; i < sizeof(bytes); ++i) bytes[i] = static_cast<uint8_t>(i);
    HzMeshRelay<2, 4> relay(42);
    assert(relay.configured() && relay.capacity() == 2);
    auto good = frame(1, UINT32_MAX, 0, 0, 3, bytes, sizeof(bytes));
    auto bad = good;
    bad.header.source = 0;
    assert(relay.receiveAuthenticated(bad, 999, 0) == Relay::Admission::Invalid);
    bad.header.source = UINT32_MAX;
    assert(relay.receiveAuthenticated(bad, 999, 0) == Relay::Admission::Invalid);
    bad = good; bad.header.destination = 0;
    assert(relay.receiveAuthenticated(bad, 999, 0) == Relay::Admission::Invalid);
    bad = good; bad.header.hopLimit = 8;
    assert(relay.receiveAuthenticated(bad, 999, 0) == Relay::Admission::Invalid);
    bad = good; bad.header.hops = 4;
    assert(relay.receiveAuthenticated(bad, 999, 0) == Relay::Admission::Invalid);
    bad = good; bad.bytes = nullptr;
    assert(relay.receiveAuthenticated(bad, 999, 0) == Relay::Admission::Invalid);
    bad = good; bad.size = 0;
    assert(relay.receiveAuthenticated(bad, 999, 0) == Relay::Admission::Invalid);
    bad.size = 256; // the 255-byte range is NOT read for an invalid size
    assert(relay.receiveAuthenticated(bad, 999, 0) == Relay::Admission::Invalid);
    assert(relay.receiveAuthenticated(good, 999, 251) == Relay::Admission::Invalid);
    HzRelayOffer out;
    assert(relay.poll(0, out) == Relay::Poll::Empty); // invalid inputs did not advance time

    bad = good; bad.header.source = 42;
    assert(relay.receiveAuthenticated(bad, 0, 0) == Relay::Admission::Self);
    bad = good; bad.header.relayAllowed = false;
    assert(relay.receiveAuthenticated(bad, 0, 0) == Relay::Admission::NotRelayable);
    bad = good; bad.header.hops = bad.header.hopLimit;
    assert(relay.receiveAuthenticated(bad, 0, 0) == Relay::Admission::HopLimit);
    assert(relay.queued() == 0 && relay.remembered() == 0);

    assert(relay.receiveAuthenticated(good, 0, 250) == Relay::Admission::Queued);
    bytes[0] = 99; bytes[254] = 99; // the scheduler owns an independent copy
    assert(relay.poll(299, out) == Relay::Poll::Waiting && !out.bytes && !out.ticket);
    assert(relay.poll(300, out) == Relay::Poll::Ready);
    assert(out.header.source == 1 && out.header.destination == UINT32_MAX && out.header.packetId == 0);
    assert(out.header.hopLimit == 3 && out.header.hops == 1 && out.header.relayAllowed);
    assert(out.size == 255 && out.bytes[0] == 0 && out.bytes[254] == 254);
    assert(relay.finish(out.ticket, Relay::Outcome::Accepted, 300) == Relay::Finish::Done);
    assert(relay.queued() == 0 && relay.remembered() == 1);

    HzMeshRelay<0, 1> disabledQueue(42);
    assert(disabledQueue.receiveAuthenticated(good, 0, 0) == Relay::Admission::Full);
    assert(disabledQueue.remembered() == 0);
    HzMeshRelay<1, 1> invalidLocal(0), broadcastLocal(UINT32_MAX);
    assert(!invalidLocal.configured() && !broadcastLocal.configured());
    assert(invalidLocal.receiveAuthenticated(good, 0, 0) == Relay::Admission::InvalidConfiguration);
    assert(broadcastLocal.poll(0, out) == Relay::Poll::InvalidConfiguration);
}

static void schedule_and_completion()
{
    const uint8_t bytes[] = {1, 2, 3};
    HzMeshRelay<3, 4> relay(9);
    auto a = frame(1, 8, 1, 0, 3, bytes, sizeof(bytes));
    auto b = frame(1, 8, 2, 0, 3, bytes, sizeof(bytes));
    auto c = frame(1, 8, 3, 0, 3, bytes, sizeof(bytes));
    assert(relay.receiveAuthenticated(a, 1000, 0) == Relay::Admission::Queued);
    assert(relay.receiveAuthenticated(b, 1000, 250) == Relay::Admission::Queued);
    HzRelayOffer first, other;
    assert(relay.poll(1049, first) == Relay::Poll::Waiting);
    assert(relay.poll(1050, first) == Relay::Poll::Ready && first.header.packetId == 1);
    const uint64_t firstTicket = first.ticket;
    assert(relay.poll(1050, other) == Relay::Poll::InFlight);
    assert(other.ticket == firstTicket && other.bytes == first.bytes && other.size == first.size);
    assert(relay.poll(1049, first) == Relay::Poll::ClockError && first.ticket == 0);
    assert(relay.poll(1050, first) == Relay::Poll::InFlight && first.ticket == firstTicket);
    assert(relay.finish(firstTicket + 1, Relay::Outcome::Accepted, 9999) == Relay::Finish::BadTicket);
    assert(relay.finish(firstTicket, static_cast<Relay::Outcome>(255), 9999) == Relay::Finish::BadOutcome);
    assert(relay.finish(firstTicket, Relay::Outcome::Accepted, 1049) == Relay::Finish::ClockError);
    assert(relay.queued() == 2 && first.bytes[1] == 2);
    assert(relay.finish(firstTicket, Relay::Outcome::Accepted, 1051) == Relay::Finish::Done);
    assert(relay.finish(firstTicket, Relay::Outcome::Accepted, 1051) == Relay::Finish::BadTicket);
    assert(relay.receiveAuthenticated(a, 1052, 0) == Relay::Admission::Duplicate);
    assert(relay.poll(3050, other) == Relay::Poll::Waiting);
    assert(relay.poll(3051, other) == Relay::Poll::Ready && other.header.packetId == 2);
    const uint64_t busyTicket = other.ticket;
    assert(relay.finish(busyTicket, Relay::Outcome::Busy, 3051) == Relay::Finish::Done);
    assert(relay.queued() == 1);
    assert(relay.poll(3100, other) == Relay::Poll::Waiting);
    assert(relay.poll(3101, other) == Relay::Poll::Ready && other.ticket != busyTicket);
    assert(relay.finish(busyTicket, Relay::Outcome::Rejected, 3101) == Relay::Finish::BadTicket);
    assert(relay.finish(other.ticket, Relay::Outcome::Rejected, 3101) == Relay::Finish::Done);
    assert(relay.receiveAuthenticated(b, 3102, 0) == Relay::Admission::Queued); // definitely not sent
    assert(relay.poll(3151, other) == Relay::Poll::Waiting);
    assert(relay.poll(3152, other) == Relay::Poll::Ready);
    assert(relay.finish(other.ticket, Relay::Outcome::Uncertain, 3152) == Relay::Finish::Done);
    assert(relay.receiveAuthenticated(b, 3152, 0) == Relay::Admission::Duplicate);
    assert(relay.receiveAuthenticated(c, 3152, 0) == Relay::Admission::Queued);
    assert(relay.poll(5151, other) == Relay::Poll::Waiting); // uncertain consumes the gap
    assert(relay.poll(5152, other) == Relay::Poll::Ready);
    assert(relay.finish(other.ticket, Relay::Outcome::Accepted, 5152) == Relay::Finish::Done);
    assert(relay.poll(5151, other) == Relay::Poll::ClockError);
}

static void capacity_and_order()
{
    const uint8_t bytes[] = {7};
    HzMeshRelay<3, 2> relay(99);
    auto a = frame(1, 9, 11, 0, 3, bytes, 1);
    auto b = frame(1, 9, 12, 0, 3, bytes, 1);
    auto c = frame(1, 9, 13, 0, 3, bytes, 1);
    auto d = frame(1, 9, 14, 0, 3, bytes, 1);
    assert(relay.receiveAuthenticated(a, 0, 250) == Relay::Admission::Queued);
    assert(relay.receiveAuthenticated(b, 0, 0) == Relay::Admission::Queued);
    assert(relay.receiveAuthenticated(c, 0, 0) == Relay::Admission::Queued);
    assert(relay.remembered() == 2 && relay.queued() == 3);
    // a's seen entry was evicted, but the pending queue still protects it.
    assert(relay.receiveAuthenticated(a, 0, 0) == Relay::Admission::Duplicate);
    assert(relay.receiveAuthenticated(d, 0, 0) == Relay::Admission::Full);
    assert(relay.remembered() == 2);
    HzRelayOffer out;
    assert(relay.poll(50, out) == Relay::Poll::Ready && out.header.packetId == 12);
    assert(relay.finish(out.ticket, Relay::Outcome::Rejected, 50) == Relay::Finish::Done);
    assert(relay.receiveAuthenticated(d, 50, 0) == Relay::Admission::Queued);
    assert(relay.receiveAuthenticated(b, 50, 0) == Relay::Admission::Full); // rejection forgot b
    // Oldest eligible, not necessarily oldest enqueued: c is ready before a.
    assert(relay.poll(100, out) == Relay::Poll::Ready && out.header.packetId == 13);
    assert(relay.finish(out.ticket, Relay::Outcome::Accepted, 100) == Relay::Finish::Done);
    assert(relay.poll(2099, out) == Relay::Poll::Waiting);
    assert(relay.poll(2100, out) == Relay::Poll::Ready && out.header.packetId == 11);
    assert(relay.finish(out.ticket, Relay::Outcome::Accepted, 2100) == Relay::Finish::Done);
    assert(relay.receiveAuthenticated(a, 2100, 0) == Relay::Admission::Duplicate); // refreshed at hand-off
}

static void cache_eviction_and_global_busy()
{
    const uint8_t bytes[] = {1};
    auto a = frame(1, 8, 1, 0, 3, bytes, 1);
    auto b = frame(1, 8, 2, 0, 3, bytes, 1);
    auto c = frame(1, 8, 3, 0, 3, bytes, 1);
    HzMeshRelay<2, 2> relay(9);
    assert(relay.receiveAuthenticated(a, 0, 0) == Relay::Admission::Queued);
    assert(relay.receiveAuthenticated(b, 0, 0) == Relay::Admission::Queued);
    HzRelayOffer offer;
    assert(relay.poll(50, offer) == Relay::Poll::Ready && offer.header.packetId == 1);
    assert(relay.finish(offer.ticket, Relay::Outcome::Busy, 50) == Relay::Finish::Done);
    assert(relay.poll(99, offer) == Relay::Poll::Waiting); // b is ready, but the radio is globally busy
    assert(relay.poll(100, offer) == Relay::Poll::Ready && offer.header.packetId == 1);
    assert(relay.finish(offer.ticket, Relay::Outcome::Accepted, 100) == Relay::Finish::Done);
    assert(relay.poll(2100, offer) == Relay::Poll::Ready && offer.header.packetId == 2);
    assert(relay.finish(offer.ticket, Relay::Outcome::Accepted, 2100) == Relay::Finish::Done);
    assert(relay.receiveAuthenticated(c, 2100, 0) == Relay::Admission::Queued);
    assert(relay.poll(4100, offer) == Relay::Poll::Ready && offer.header.packetId == 3);
    assert(relay.finish(offer.ticket, Relay::Outcome::Accepted, 4100) == Relay::Finish::Done);
    assert(relay.receiveAuthenticated(b, 4100, 0) == Relay::Admission::Duplicate);
    // Old IDs eventually leave the bounded cache. This is NOT replay defence.
    assert(relay.receiveAuthenticated(a, 4100, 0) == Relay::Admission::Queued);
    HzMeshRelay<1, 2> rebooted(9);
    assert(rebooted.receiveAuthenticated(b, 0, 0) == Relay::Admission::Queued); // RAM history is gone
}

static void clocks_and_borrowing()
{
    const uint8_t bytes[] = {9, 8, 7, 6};
    auto a = frame(2, 3, 10, 0, 2, bytes, sizeof(bytes));
    HzMeshRelay<2, 2> relay(1);
    assert(relay.receiveAuthenticated(a, 100, 0) == Relay::Admission::Queued);
    auto b = a; b.header.packetId = 11;
    assert(relay.receiveAuthenticated(b, 99, 0) == Relay::Admission::ClockError);
    HzRelayOffer first, second;
    assert(relay.poll(150, first) == Relay::Poll::Ready);
    // Admitting another packet may use the borrowed input; the first offer
    // stays valid until completion and the new entry copies it independently.
    b.bytes = first.bytes; b.size = first.size;
    assert(relay.receiveAuthenticated(b, 150, 0) == Relay::Admission::Queued);
    assert(first.bytes[0] == 9 && first.bytes[3] == 6);
    assert(relay.finish(first.ticket, Relay::Outcome::Rejected, 150) == Relay::Finish::Done);
    assert(relay.poll(200, second) == Relay::Poll::Ready);
    assert(second.size == 4 && std::memcmp(second.bytes, bytes, 4) == 0);
    assert(relay.finish(second.ticket, Relay::Outcome::Accepted, 200) == Relay::Finish::Done);

    // uint64 arithmetic uses elapsed times, not overflowing deadline addition.
    const uint64_t max = std::numeric_limits<uint64_t>::max();
    HzMeshRelay<2, 2> edge(1);
    assert(edge.receiveAuthenticated(a, max - 100, 0) == Relay::Admission::Queued);
    assert(edge.poll(max - 51, first) == Relay::Poll::Waiting);
    assert(edge.poll(max - 50, first) == Relay::Poll::Ready);
    assert(edge.finish(first.ticket, Relay::Outcome::Accepted, max - 50) == Relay::Finish::Done);
    b.bytes = bytes;
    assert(edge.receiveAuthenticated(b, max - 49, 0) == Relay::Admission::Queued);
    assert(edge.poll(max, first) == Relay::Poll::Waiting);
    assert(edge.poll(0, first) == Relay::Poll::ClockError); // no implicit wrap/reset
}

static void three_hop_simulation()
{
    const uint8_t original[] = {0x80, 0x00, 0xff, 0x17, 0x42};
    // Node 1 originates. 2 and 3 are relays; 4 is the target. This is NOT
    // cryptography, a packet parser, an ACK or actual application delivery.
    HzMeshRelay<4, 8> node1(1), node2(2), node3(3), node4(4);
    auto input = frame(1, 4, 77, 0, 2, original, sizeof(original));
    assert(node2.receiveAuthenticated(input, 0, 0) == Relay::Admission::Queued);
    HzRelayOffer offer;
    assert(node2.poll(49, offer) == Relay::Poll::Waiting);
    assert(node2.poll(50, offer) == Relay::Poll::Ready && offer.header.hops == 1);
    std::array<uint8_t, 255> air{};
    std::copy(offer.bytes, offer.bytes + offer.size, air.begin());
    const auto hop1 = frame(offer.header.source, offer.header.destination, offer.header.packetId,
                            offer.header.hops, offer.header.hopLimit, air.data(), offer.size);
    assert(node2.finish(offer.ticket, Relay::Outcome::Accepted, 50) == Relay::Finish::Done);
    assert(node1.receiveAuthenticated(hop1, 50, 0) == Relay::Admission::Self);
    assert(node3.receiveAuthenticated(hop1, 50, 0) == Relay::Admission::Queued);
    assert(node3.poll(100, offer) == Relay::Poll::Ready && offer.header.hops == 2);
    assert(offer.size == sizeof(original) && std::memcmp(offer.bytes, original, sizeof(original)) == 0);
    std::copy(offer.bytes, offer.bytes + offer.size, air.begin());
    const auto hop2 = frame(offer.header.source, offer.header.destination, offer.header.packetId,
                            offer.header.hops, offer.header.hopLimit, air.data(), offer.size);
    assert(node3.finish(offer.ticket, Relay::Outcome::Accepted, 100) == Relay::Finish::Done);
    assert(node4.receiveAuthenticated(hop2, 100, 0) == Relay::Admission::HopLimit);
    assert(node2.receiveAuthenticated(hop2, 100, 0) == Relay::Admission::HopLimit);
    // A second copy with remaining hops is suppressed by node 2's cache.
    assert(node2.receiveAuthenticated(hop1, 100, 0) == Relay::Admission::Duplicate);
    assert(node2.poll(5000, offer) == Relay::Poll::Empty);
    assert(node3.poll(5000, offer) == Relay::Poll::Empty);
    assert(node4.poll(5000, offer) == Relay::Poll::Empty);

    // Seeing a copy already at the hop limit does not suppress a later copy
    // of the same key arriving by a shorter path.
    HzMeshRelay<1, 2> shorter(5);
    assert(shorter.receiveAuthenticated(hop2, 100, 0) == Relay::Admission::HopLimit);
    assert(shorter.receiveAuthenticated(hop1, 100, 0) == Relay::Admission::Queued);
}

static uint32_t randomWord(uint32_t &state)
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

static void deterministic_stress()
{
    HzMeshRelay<8, 16> relay(99);
    std::array<uint8_t, 255> bytes{};
    for (size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<uint8_t>(i ^ 0xA5);
    uint32_t random = 0x7123abcd;
    uint64_t now = 0, lastHandOff = 0, lastTicket = 0;
    bool hadHandOff = false;
    for (int i = 0; i < 50000; ++i) {
        now += randomWord(random) % 251;
        auto f = frame(1 + randomWord(random) % 9, UINT32_MAX, randomWord(random) % 64,
                       randomWord(random) % 9, randomWord(random) % 9, bytes.data(),
                       (randomWord(random) & 1) ? bytes.size() : 3, (randomWord(random) & 7) != 0);
        const auto admission = relay.receiveAuthenticated(f, now, randomWord(random) % 261);
        if (admission == Relay::Admission::Queued) {
            assert(f.header.hops < f.header.hopLimit && f.header.hopLimit <= 7 && f.header.relayAllowed);
        }
        assert(relay.queued() <= 8 && relay.remembered() <= 16);
        HzRelayOffer out;
        const auto polled = relay.poll(now, out);
        if (polled == Relay::Poll::Ready) {
            assert(out.bytes && out.size >= 1 && out.size <= 255 && out.ticket > lastTicket);
            assert(out.header.hops > 0 && out.header.hops <= out.header.hopLimit && out.header.hopLimit <= 7);
            assert(std::memcmp(out.bytes, bytes.data(), out.size) == 0);
            const auto outcome = static_cast<Relay::Outcome>(randomWord(random) % 4);
            if (outcome == Relay::Outcome::Accepted || outcome == Relay::Outcome::Uncertain) {
                if (hadHandOff) assert(now - lastHandOff >= Relay::kRelayGapMs);
                lastHandOff = now;
                hadHandOff = true;
            }
            lastTicket = out.ticket;
            assert(relay.finish(out.ticket, outcome, now) == Relay::Finish::Done);
            assert(relay.finish(out.ticket, outcome, now) == Relay::Finish::BadTicket);
        } else {
            assert(polled == Relay::Poll::Waiting || polled == Relay::Poll::Empty);
        }
    }
    assert(hadHandOff);
}

int main()
{
    invalid_and_boundaries();
    schedule_and_completion();
    capacity_and_order();
    cache_eviction_and_global_busy();
    clocks_and_borrowing();
    three_hop_simulation();
    deterministic_stress();
    std::printf("Independent relay: 4 simulated nodes, 2 relays; no radio or security\n");
    std::printf("8-queue/256-seen object on host: %zu bytes\n", sizeof(HzMeshRelay<8, 256>));
}
