#include "horizon/HzReplayWindow.h"
#include <cassert>
#include <set>
#include <type_traits>
using Window = HzReplayWindow<3>;
using R = Window::Result;
using P = Window::Provision;
static_assert(!std::is_copy_constructible<Window>::value, "one owner");
static_assert(!std::is_move_constructible<Window>::value, "stable state");
static uint64_t rng = 0x8675691;
static uint64_t random64() { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }
int main()
{
    Window w;
    assert(w.provision(0, 1) == P::InvalidBinding);
    assert(w.provision(UINT32_MAX, 1) == P::InvalidBinding);
    assert(w.provision(1, 0) == P::InvalidBinding);
    assert(w.peerCount() == 0);
    assert(w.acceptVerified(1, 1, 0) == R::InvalidSequence);
    assert(w.acceptVerified(1, 1, 1) == R::UnknownPeer);
    assert(w.provision(1, 9) == P::Added);
    assert(w.acceptVerified(1, 10, UINT64_MAX) == R::WrongSession);
    assert(w.acceptVerified(1, 9, 65) == R::Accepted);
    assert(w.acceptVerified(1, 9, 2) == R::Accepted); // age 63
    assert(w.acceptVerified(1, 9, 1) == R::TooOld); // age 64
    assert(w.acceptVerified(1, 9, 2) == R::Duplicate);
    assert(w.provision(1, 9) == P::AlreadyBound);
    assert(w.provision(1, 10) == P::SessionConflict);
    assert(w.acceptVerified(1, 9, 65) == R::Duplicate); // no reset
    assert(w.acceptVerified(1, 9, 129) == R::Accepted); // shift exactly 64
    assert(w.acceptVerified(1, 9, UINT64_MAX) == R::Accepted);
    assert(w.acceptVerified(1, 9, UINT64_MAX - 63) == R::Accepted);
    assert(w.acceptVerified(1, 9, UINT64_MAX - 64) == R::TooOld);
    assert(w.acceptVerified(1, 9, UINT64_MAX) == R::Duplicate);
    assert(w.acceptVerified(1, 9, 0) == R::InvalidSequence); // no wrap
    assert(w.provision(2, 9) == P::Added); // same session different peer
    assert(w.provision(3, 8) == P::Added);
    assert(w.provision(4, 7) == P::Full);
    assert(w.acceptVerified(2, 9, 65) == R::Accepted);
    assert(w.acceptVerified(1, 9, UINT64_MAX) == R::Duplicate);
    assert(w.peerCount() == 3);

    // Independent reference model: unbounded set of accepted sequence numbers,
    // comparing the mathematical distance to the greatest accepted sequence.
    // Sessions never rotate in this model; no authentication is simulated.
    Window modelled;
    uint64_t highest[3] = {};
    std::set<uint64_t> accepted[3];
    for (unsigned i = 0; i < 3; ++i)
        assert(modelled.provision(i+1, i+10) == P::Added);
    for (unsigned step = 0; step < 200000; ++step) {
        unsigned i = random64() % 3;
        uint64_t n;
        switch (random64() % 5) {
        case 0: n = highest[i] + 1 + random64() % 100; break;
        case 1: n = highest[i] > 80 ? highest[i] - random64() % 80 : 1; break;
        case 2: n = highest[i]; break;
        case 3: n = 0; break;
        default: n = 1 + random64() % 1000; break;
        }
        // Invalid sender/session traffic cannot shift any peer's state.
        assert(modelled.acceptVerified(500, 10, UINT64_MAX) == R::UnknownPeer);
        assert(modelled.acceptVerified(i+1, 777, UINT64_MAX) == R::WrongSession);
        const R expected = !n ? R::InvalidSequence :
            (n <= highest[i] && highest[i] - n >= 64) ? R::TooOld :
            accepted[i].count(n) ? R::Duplicate : R::Accepted;
        assert(modelled.acceptVerified(i+1, i+10, n) == expected);
        if (expected == R::Accepted) {
            accepted[i].insert(n);
            if (n > highest[i]) highest[i] = n;
        }
        assert(modelled.provision(i+1, i+10) == P::AlreadyBound);
    }
    // Explicit negative control: reconstruction really DOES lose protection.
    // This is why fresh authorization/session after restart is mandatory.
    Window restarted;
    assert(restarted.provision(2, 9) == P::Added);
    assert(restarted.acceptVerified(2, 9, 65) == R::Accepted);
}
