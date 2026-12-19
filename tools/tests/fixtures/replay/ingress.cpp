// Verifier is a scripted double: NO cryptography or wire format here.
#include "horizon/HzNativeIngress.h"
#include <cassert>
#include <cstring>
using Gate = HzNativeIngress<2>;
using R = Gate::Result;
struct Verifier : IHzNativePacketVerifier {
    HzNativeOpenedPacket scripted;
    bool accept = false;
    unsigned calls = 0;
    const uint8_t *original = nullptr;
    Gate *reenter = nullptr;
    bool open(const uint8_t *frame, size_t size, HzNativeOpenedPacket &out) noexcept override {
        ++calls;
        assert(size > 0 && size <= 255 && frame != original && frame[0] == 7);
        out = scripted;
        if (reenter) {
            HzNativeOpenedPacket nested;
            assert(reenter->receive(frame, size, nested) == R::Busy);
            Gate::Provision p;
            assert(!reenter->provision(90, 99, p));
        }
        return accept;
    }
};
static void cleared(const HzNativeOpenedPacket &p) {
    assert(!p.source && !p.destination && !p.session && !p.sequence && !p.size);
    for (auto b : p.bytes) assert(b == 0);
}
int main() {
    Verifier verifier;
    verifier.scripted.source = 42;
    verifier.scripted.destination = 1;
    verifier.scripted.session = 99;
    verifier.scripted.sequence = 1;
    verifier.scripted.size = 2;
    verifier.scripted.bytes.fill(0xab);
    Gate gate(1, verifier);
    Gate::Provision provision;
    assert(gate.provision(42, 99, provision));
    assert(provision == Gate::Provision::Added);
    uint8_t raw[255] = {7};
    verifier.original = raw;
    HzNativeOpenedPacket out;
    for (size_t bad : {size_t{0}, size_t{256}, SIZE_MAX}) {
        out = verifier.scripted;
        assert(gate.receive(raw, bad, out) == R::InvalidInput);
        cleared(out);
    }
    assert(gate.receive(nullptr, 1, out) == R::InvalidInput);
    assert(!verifier.calls);
    Gate invalid(0, verifier);
    assert(invalid.receive(raw, 1, out) == R::InvalidLocalNode);
    assert(!verifier.calls);
    assert(!invalid.provision(42, 99, provision));
    // Forged high sequence must not poison the actual window.
    verifier.scripted.sequence = UINT64_MAX;
    assert(gate.receive(raw, 255, out) == R::AuthenticationFailed);
    cleared(out);
    verifier.accept = true;
    verifier.scripted.sequence = 1;
    verifier.reenter = &gate;
    assert(gate.receive(raw, 255, out) == R::Accepted);
    assert(out.size == 2 && out.bytes[0] == 0xab && out.sequence == 1);
    for (size_t i = 2; i < 255; ++i) assert(out.bytes[i] == 0);
    assert(gate.receive(raw, 1, out) == R::ReplayRejected);
    cleared(out);
    verifier.reenter = nullptr;
    verifier.scripted.sequence = 2;
    verifier.scripted.destination = 2;
    assert(gate.receive(raw, 1, out) == R::WrongDestination);
    cleared(out);
    verifier.scripted.destination = 1;
    verifier.scripted.size = 256;
    assert(gate.receive(raw, 1, out) == R::InvalidOpenedPacket);
    cleared(out);
    verifier.scripted.size = 255;
    verifier.scripted.session = 100;
    assert(gate.receive(raw, 1, out) == R::ReplayRejected);
    verifier.scripted.session = 99;
    verifier.scripted.source = 90;
    assert(gate.receive(raw, 1, out) == R::ReplayRejected);
    verifier.scripted.source = 0;
    assert(gate.receive(raw, 1, out) == R::InvalidOpenedPacket);
    verifier.scripted.source = 42;
    assert(gate.receive(raw, 1, out) == R::Accepted); // rejections did not consume #2
    verifier.scripted.sequence = 3;
    out.bytes[0] = 7;
    assert(gate.receive(out.bytes.data(), 1, out) == R::Accepted); // alias-safe
    verifier.accept = false;
    assert(gate.receive(raw, 1, out) == R::AuthenticationFailed);
    cleared(out); // no stale success/plaintext on failure
    verifier.accept = true;
    // Entire supported plaintext range, each on a new transport sequence.
    for (size_t n = 0; n <= 255; ++n) {
        verifier.scripted.sequence = 4+n;
        verifier.scripted.size = n;
        assert(gate.receive(raw, 1, out) == R::Accepted);
        assert(out.size == n);
        for (size_t i = 0; i < 255; ++i) assert(out.bytes[i] == (i < n ? 0xab : 0));
    }
}
