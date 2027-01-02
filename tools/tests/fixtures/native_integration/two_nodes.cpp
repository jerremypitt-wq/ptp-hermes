// Integration LAB ONLY. Registry tokens substitute for the entire wire/crypto.
// Anyone with a token can select a stored plaintext. NOT an authenticated codec.
#include "horizon/HzSequenceRecordStore.h"
#include "horizon/HzNativeIngress.h"
#include <cassert>
#include <cstring>
#include <vector>
#include <cstdio>

struct Disk : IHzAtomicSequenceRecord {
    HzSequenceRecord::Bytes bytes{};
    bool fail = false;
    unsigned writes = 0;
    Disk(uint32_t source, uint64_t session) { assert(HzSequenceRecord::encode(source, session, 0, bytes)); }
    bool read(uint8_t *out, size_t capacity, size_t &used) noexcept override {
        assert(capacity == bytes.size()); used = bytes.size();
        memcpy(out, bytes.data(), bytes.size()); return true;
    }
    Write replace(const uint8_t *in, size_t n) noexcept override {
        assert(n == bytes.size()); ++writes;
        // Simulate an uncertain write which in fact committed fully.
        memcpy(bytes.data(), in, n);
        return fail ? Write::Indeterminate : Write::Durable;
    }
};
struct LabMedium : IHzNativePacketVerifier {
    struct Item { HzNativeOpenedPacket packet; bool allowed; };
    std::vector<Item> records;
    bool open(const uint8_t *token, size_t size, HzNativeOpenedPacket &out) noexcept override {
        if (size != 2) return false;
        const size_t index = token[0] | (size_t(token[1]) << 8);
        if (!index || index > records.size()) return false;
        const auto &item = records[index-1];
        out = item.packet; // failed verifier can leave scratch; ingress must clear output
        return item.allowed;
    }
    std::array<uint8_t, 2> enqueue(const HzNativeOpenedPacket &p, bool allowed = true) {
        assert(records.size() < 65535);
        records.push_back({p, allowed});
        const size_t id = records.size();
        return {{uint8_t(id), uint8_t(id >> 8)}};
    }
};
struct Sender {
    uint32_t id;
    uint64_t session;
    HzSequenceRecordStore store;
    HzSequenceLease lease;
    Sender(uint32_t i, uint64_t s, Disk &disk) : id(i), session(s), store(disk), lease(store) {
        assert(lease.begin(id, session, 8) == HzSequenceLease::Start::Ready);
    }
    bool send(LabMedium &medium, uint32_t to, const char *text, std::array<uint8_t, 2> &token) {
        token = {};
        uint64_t sequence = 0;
        if (lease.next(sequence) != HzSequenceLease::Next::Issued) return false;
        HzNativeOpenedPacket packet;
        packet.source = id; packet.destination = to;
        packet.session = session; packet.sequence = sequence;
        packet.size = strlen(text);
        assert(packet.size <= packet.bytes.size());
        memcpy(packet.bytes.data(), text, packet.size);
        token = medium.enqueue(packet);
        return true;
    }
};
using Receiver = HzNativeIngress<2>;
using R = Receiver::Result;
static void authorize(Receiver &receiver, uint32_t peer, uint64_t session) {
    Receiver::Provision result;
    assert(receiver.provision(peer, session, result));
}
static void empty(const HzNativeOpenedPacket &p) {
    assert(p.size == 0 && p.sequence == 0 && p.source == 0);
    for (auto b : p.bytes) assert(b == 0);
}
int main() {
    LabMedium medium;
    Disk diskA(1, 100), diskB(2, 200);
    Receiver rxA(1, medium), rxB(2, medium);
    authorize(rxA, 2, 200); authorize(rxB, 1, 100);
    std::array<uint8_t, 2> first{}, second{}, token{};
    HzNativeOpenedPacket out;
    {
        Sender a(1, 100, diskA), b(2, 200, diskB);
        assert(a.send(medium, 2, "alpha", first));
        assert(rxB.receive(first.data(), first.size(), out) == R::Accepted);
        assert(out.source == 1 && out.sequence == 1 && out.size == 5);
        assert(!memcmp(out.bytes.data(), "alpha", 5));
        assert(rxB.receive(first.data(), first.size(), out) == R::ReplayRejected);
        empty(out);
        assert(b.send(medium, 1, "reply", token));
        assert(rxA.receive(token.data(), token.size(), out) == R::Accepted && out.source == 2);
        assert(a.send(medium, 2, "lost", token)); // dropped by medium, number still spent
        assert(a.send(medium, 2, "later", second));
        assert(a.send(medium, 2, "overtake", token));
        assert(rxB.receive(token.data(), token.size(), out) == R::Accepted && out.sequence == 4);
        assert(rxB.receive(second.data(), second.size(), out) == R::Accepted && out.sequence == 3);
        assert(rxB.receive(second.data(), second.size(), out) == R::ReplayRejected);
        // Wrong-destination check must not burn the corresponding receive number.
        assert(a.send(medium, 3, "not for B", token));
        assert(rxB.receive(token.data(), token.size(), out) == R::WrongDestination);
        empty(out);
        HzNativeOpenedPacket forged;
        forged.source = 1; forged.destination = 2; forged.session = 100;
        forged.sequence = UINT64_MAX;
        token = medium.enqueue(forged, false);
        assert(rxB.receive(token.data(), token.size(), out) == R::AuthenticationFailed);
        empty(out);
    }
    // Recreate transmitter over surviving record: numbers 6..8 are burned.
    Sender aRestarted(1, 100, diskA);
    assert(aRestarted.send(medium, 2, "after restart", token));
    assert(rxB.receive(token.data(), token.size(), out) == R::Accepted && out.sequence == 9);
    // Receiver reconstruction is CLOSED without explicit authorization.
    Receiver bRestarted(2, medium);
    assert(bRestarted.receive(first.data(), first.size(), out) == R::ReplayRejected);
    empty(out);
    // Negative control: blindly restoring the old binding re-admits the replay.
    authorize(bRestarted, 1, 100);
    assert(bRestarted.receive(first.data(), first.size(), out) == R::Accepted);
    // Fresh session in this LAB is administratively supplied, NOT negotiated.
    Disk freshDisk(1, 101);
    Sender freshA(1, 101, freshDisk);
    Receiver freshB(2, medium);
    authorize(freshB, 1, 101);
    assert(freshB.receive(first.data(), first.size(), out) == R::ReplayRejected);
    assert(freshA.send(medium, 2, "fresh session", token));
    assert(freshB.receive(token.data(), token.size(), out) == R::Accepted && out.session == 101);
    // Uncertain commit => no token/emission; reconstruction skips reserved range.
    Disk failedDisk(3, 300);
    {
        Sender failed(3, 300, failedDisk);
        failedDisk.fail = true;
        const size_t count = medium.records.size();
        assert(!failed.send(medium, 2, "must not leave", token));
        assert(!token[0] && !token[1] && medium.records.size() == count);
        assert(!failed.send(medium, 2, "no automatic retry", token));
    }
    failedDisk.fail = false;
    Sender recovered(3, 300, failedDisk);
    Receiver rxC(2, medium);
    authorize(rxC, 3, 300);
    assert(recovered.send(medium, 2, "skip uncertain lease", token));
    assert(rxC.receive(token.data(), token.size(), out) == R::Accepted && out.sequence == 9);
    puts("Native two-node LAB: PASS; FAKE verifier/medium/storage; NO CRYPTO OR RADIO");
}
