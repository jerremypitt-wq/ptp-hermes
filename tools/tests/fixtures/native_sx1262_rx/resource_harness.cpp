// Software-only cooperative resource model. These mappings are test inputs,
// NOT board profiles, hardware measurements, locks or permission to use RF.
#include "horizon/HzSx1262ResourceGuard.h"
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <type_traits>

using Registry = HzExclusiveResources;
using Claim = Registry::Claim;
using Key = HzResourceKey;
using RadioClaim = HzSx1262ResourceClaim;
using Plan = HzSx1262ResourcePlan;
using Acquire = Registry::Acquire;

#if !defined(HORIZON_SX1262_RESOURCE_TEST_ONLY)
#error "This host harness requires the test-only serial fault-injection seam"
#endif
struct HzResourceGuardTestAccess {
    static void setNextSerial(Registry &reg, uint32_t serial) {
        reg.nextSerial_ = serial;
        reg.serialExhausted_ = false;
    }
};

static_assert(!std::is_copy_constructible<Registry>::value && !std::is_move_constructible<Registry>::value, "registry identity");
static_assert(!std::is_copy_constructible<Claim>::value && !std::is_move_constructible<Claim>::value, "claim identity");
static_assert(!std::is_copy_constructible<RadioClaim>::value && !std::is_move_constructible<RadioClaim>::value, "radio identity");

static bool equal(Key a, Key b) { return a.kind == b.kind && a.id == b.id; }
static bool valid(Key key)
{
    return key.id != Key::kUnknown && (key.kind == Key::Kind::Gpio || key.kind == Key::Kind::SpiController ||
                                       key.kind == Key::Kind::PowerDomain);
}
static void noConflict(const Registry::Conflict &c) { assert(!c.found && c.key.kind == Key::Kind::Invalid && c.key.id == Key::kUnknown); }
static Registry::Conflict dirtyConflict() { return {true, Key::gpio(123)}; }

static Plan syntheticPlan()
{
    Plan p;
    p.cs = 0; p.dio1 = 1; p.reset = 2; p.busy = 46;
    p.sck = 10; p.miso = 9; p.mosi = 3; p.spiController = 3;
    // Synthetic logical IDs, not a conclusion about the physical power rail.
    p.powerDomain = 100; p.power = Plan::Power::GpioControlled; p.powerGpio = 45;
    p.inventory = Plan::Inventory::AssertedComplete;
    return p;
}

static void registryBoundaries()
{
    Registry reg, unrelated;
    Claim first, second, probe;
    auto conflict = dirtyConflict();
    auto k = Key::gpio(2);
    assert(reg.acquire(first, nullptr, 0, conflict) == Acquire::Invalid); noConflict(conflict);
    conflict = dirtyConflict();
    assert(reg.acquire(first, nullptr, 1, conflict) == Acquire::Invalid); noConflict(conflict);
    assert(reg.acquire(first, &k, SIZE_MAX, conflict) == Acquire::Invalid && !first.held()); noConflict(conflict);
    const std::array<Key, 2> duplicate{{k, k}};
    assert(reg.acquire(first, duplicate.data(), duplicate.size(), conflict) == Acquire::Invalid); noConflict(conflict);
    for (Key invalid : {Key{}, Key::gpio(Key::kUnknown), Key::spi(Key::kUnknown), Key::power(Key::kUnknown),
                        Key{static_cast<Key::Kind>(255), 2}}) {
        conflict = dirtyConflict();
        assert(reg.acquire(first, &invalid, 1, conflict) == Acquire::Invalid && !first.held()); noConflict(conflict);
    }

    // IDs with different kinds do not alias; their numeric values are not
    // interchangeable. Duplicate keys within one owner are invalid.
    const std::array<Key, 3> independent{{Key::gpio(2), Key::spi(2), Key::power(2)}};
    assert(reg.acquire(first, independent.data(), independent.size(), conflict) == Acquire::Acquired);
    assert(first.held()); noConflict(conflict);
    assert(!unrelated.release(first) && first.held());
    conflict = dirtyConflict();
    assert(unrelated.acquire(first, &k, 1, conflict) == Acquire::AlreadyHeld); noConflict(conflict);

    // A failure must not reserve any non-conflicting keys from the request.
    const std::array<Key, 3> partial{{Key::gpio(7), Key::gpio(2), Key::gpio(8)}};
    assert(reg.acquire(second, partial.data(), partial.size(), conflict) == Acquire::Conflict);
    assert(conflict.found && equal(conflict.key, Key::gpio(2)) && !second.held());
    const std::array<Key, 2> freeKeys{{Key::gpio(7), Key::gpio(8)}};
    assert(reg.acquire(probe, freeKeys.data(), freeKeys.size(), conflict) == Acquire::Acquired); noConflict(conflict);
    assert(reg.release(probe));
    assert(reg.release(first) && !first.held());
    assert(!reg.release(first));
    assert(reg.acquire(second, partial.data(), partial.size(), conflict) == Acquire::Acquired); noConflict(conflict);
    assert(reg.release(second));

    // The exact key and owner limits are usable; the next owner fails with no
    // partial reservation. Destroying a handle never silently releases a slot.
    Registry capacity;
    std::array<Claim, Registry::kMaxOwners> owners;
    std::array<Key, Registry::kMaxKeysPerOwner> keys;
    for (size_t i = 0; i < keys.size(); ++i) keys[i] = Key::gpio(static_cast<uint32_t>(i));
    assert(capacity.acquire(owners[0], keys.data(), keys.size(), conflict) == Acquire::Acquired);
    for (size_t i = 1; i < owners.size(); ++i) {
        const auto x = Key::power(static_cast<uint32_t>(i));
        assert(capacity.acquire(owners[i], &x, 1, conflict) == Acquire::Acquired);
    }
    const auto unique = Key::gpio(1000);
    assert(capacity.acquire(probe, &unique, 1, conflict) == Acquire::Full && !probe.held()); noConflict(conflict);
    assert(capacity.release(owners.back()));
    assert(capacity.acquire(probe, &unique, 1, conflict) == Acquire::Acquired);
    assert(capacity.release(probe));
    for (size_t i = 0; i + 1 < owners.size(); ++i) assert(capacity.release(owners[i]));

    Registry lost;
    { Claim abandoned; assert(lost.acquire(abandoned, &unique, 1, conflict) == Acquire::Acquired); }
    assert(lost.acquire(probe, &unique, 1, conflict) == Acquire::Conflict);
    assert(conflict.found && equal(conflict.key, unique));
}

static void serialExhaustion()
{
    Registry reg; Claim first, second, probe; Registry::Conflict conflict;
    HzResourceGuardTestAccess::setNextSerial(reg, UINT32_MAX - 1);
    const Key a = Key::gpio(40), b = Key::gpio(41), c = Key::gpio(42);
    assert(reg.acquire(first, &a, 1, conflict) == Acquire::Acquired);
    assert(reg.release(first));
    assert(reg.acquire(second, &b, 1, conflict) == Acquire::Acquired);
    assert(reg.acquire(probe, &b, 1, conflict) == Acquire::Conflict && equal(conflict.key, b));
    assert(reg.acquire(probe, &c, 1, conflict) == Acquire::SerialExhausted && !probe.held()); noConflict(conflict);
    assert(reg.release(second));
    assert(reg.acquire(first, &a, 1, conflict) == Acquire::SerialExhausted && !first.held()); noConflict(conflict);
}

static void radioPlanBoundaries()
{
    Registry reg;
    RadioClaim radio;
    auto conflict = dirtyConflict();
    assert(radio.acquire(reg, Plan{}, nullptr, 0, conflict) == Acquire::Invalid); noConflict(conflict);
    const auto p = syntheticPlan();
    uint32_t Plan::* fields[] = {&Plan::cs, &Plan::dio1, &Plan::reset, &Plan::busy,
                                       &Plan::sck, &Plan::miso, &Plan::mosi};
    // Every mandatory GPIO must exist and all pairs must be distinct.
    for (auto field : fields) {
        auto v = p;
        v.*field = Key::kUnknown;
        assert(radio.acquire(reg, v, nullptr, 0, conflict) == Acquire::Invalid); noConflict(conflict);
        for (auto other : fields) {
            if (field == other) continue;
            v = p; v.*field = v.*other;
            assert(radio.acquire(reg, v, nullptr, 0, conflict) == Acquire::Invalid); noConflict(conflict);
        }
        v = p; v.powerGpio = v.*field;
        assert(radio.acquire(reg, v, nullptr, 0, conflict) == Acquire::Invalid); noConflict(conflict);
    }
    auto v = p; v.spiController = Key::kUnknown;
    assert(radio.acquire(reg, v, nullptr, 0, conflict) == Acquire::Invalid);
    v = p; v.powerDomain = Key::kUnknown;
    assert(radio.acquire(reg, v, nullptr, 0, conflict) == Acquire::Invalid);
    v = p; v.power = static_cast<Plan::Power>(255);
    assert(radio.acquire(reg, v, nullptr, 0, conflict) == Acquire::Invalid);
    v = p; v.inventory = Plan::Inventory::Unspecified;
    assert(radio.acquire(reg, v, nullptr, 0, conflict) == Acquire::Invalid);
    v = p; v.inventory = static_cast<Plan::Inventory>(255);
    assert(radio.acquire(reg, v, nullptr, 0, conflict) == Acquire::Invalid);
    v = p; v.powerGpio = Key::kUnknown;
    assert(radio.acquire(reg, v, nullptr, 0, conflict) == Acquire::Invalid);
    v = p; v.power = Plan::Power::ExternallyManaged; // must not also supply a GPIO
    assert(radio.acquire(reg, v, nullptr, 0, conflict) == Acquire::Invalid);
    v.powerGpio = Key::kUnknown;
    assert(radio.acquire(reg, v, nullptr, 0, conflict) == Acquire::Acquired); noConflict(conflict);
    assert(radio.plan().cs == p.cs && radio.plan().power == Plan::Power::ExternallyManaged);
    auto changed = v; changed.cs = 17;
    assert(radio.acquire(reg, changed, nullptr, 0, conflict) == Acquire::AlreadyHeld);
    assert(radio.plan().cs == p.cs); noConflict(conflict);
    assert(radio.release(RadioClaim::SafeToRelease::Unspecified) == RadioClaim::Release::NotAcknowledged);
    assert(radio.release(static_cast<RadioClaim::SafeToRelease>(255)) == RadioClaim::Release::NotAcknowledged);
    assert(radio.release(RadioClaim::SafeToRelease::ExternallyMadeSafe) == RadioClaim::Release::Released);
    assert(radio.state() == RadioClaim::State::Empty && radio.plan().cs == Key::kUnknown);
    assert(radio.release(RadioClaim::SafeToRelease::ExternallyMadeSafe) == RadioClaim::Release::NotHeld);

    const std::array<Key, 8> extras{{Key::gpio(50), Key::gpio(51), Key::gpio(52), Key::gpio(53),
                                      Key::power(54), Key::spi(55), Key::gpio(56), Key::gpio(57)}};
    assert(radio.acquire(reg, p, nullptr, 1, conflict) == Acquire::Invalid);
    assert(radio.acquire(reg, p, extras.data(), SIZE_MAX, conflict) == Acquire::Invalid);
    // GPIO-controlled uses 10 keys, leaving six extras; 7 would overrun capacity.
    assert(radio.acquire(reg, p, extras.data(), 7, conflict) == Acquire::Invalid);
    auto dup = Key::gpio(p.reset);
    assert(radio.acquire(reg, p, &dup, 1, conflict) == Acquire::Invalid);
    Key invalid{};
    assert(radio.acquire(reg, p, &invalid, 1, conflict) == Acquire::Invalid);
    assert(radio.acquire(reg, p, extras.data(), 6, conflict) == Acquire::Acquired);
    Claim peer;
    assert(reg.acquire(peer, &extras[5], 1, conflict) == Acquire::Conflict);
    assert(conflict.found && equal(conflict.key, extras[5]));
    assert(radio.release(RadioClaim::SafeToRelease::ExternallyMadeSafe) == RadioClaim::Release::Released);
    // External supply consumes 9 keys, leaving seven extras.
    assert(radio.acquire(reg, v, extras.data(), 7, conflict) == Acquire::Acquired);
    assert(radio.release(RadioClaim::SafeToRelease::ExternallyMadeSafe) == RadioClaim::Release::Released);
}

static void conflictsFromSourceMappings()
{
    // 3.5-inch: values correspond to the source snapshot, but power-domain IDs
    // here are synthetic and SPI host mapping is conditional on the core version.
    // No complete set of owners or actual physical behavior is established.
    Registry reg;
    RadioClaim radio;
    Claim display, other;
    Registry::Conflict c;
    auto small = syntheticPlan();
    const std::array<Key, 6> lcd{{Key::spi(2), Key::gpio(42), Key::gpio(39), Key::gpio(41), Key::gpio(40), Key::gpio(2)}};
    assert(reg.acquire(display, lcd.data(), lcd.size(), c) == Acquire::Acquired);
    assert(radio.acquire(reg, small, nullptr, 0, c) == Acquire::Conflict);
    assert(c.found && equal(c.key, Key::gpio(2))); // RESET, not necessarily a shared SPI host
    assert(reg.release(display));
    assert(radio.acquire(reg, small, nullptr, 0, c) == Acquire::Acquired);
    assert(reg.acquire(display, lcd.data(), lcd.size(), c) == Acquire::Conflict);
    assert(c.found && equal(c.key, Key::gpio(2)));
    assert(radio.release(RadioClaim::SafeToRelease::ExternallyMadeSafe) == RadioClaim::Release::Released);

    // Same physical SPI controller is refused even with otherwise distinct pins.
    auto spiOnly = Key::spi(small.spiController);
    assert(reg.acquire(other, &spiOnly, 1, c) == Acquire::Acquired);
    assert(radio.acquire(reg, small, nullptr, 0, c) == Acquire::Conflict && equal(c.key, spiOnly));
    assert(reg.release(other));
    auto powerPin = Key::gpio(small.powerGpio);
    assert(reg.acquire(other, &powerPin, 1, c) == Acquire::Acquired);
    assert(radio.acquire(reg, small, nullptr, 0, c) == Acquire::Conflict && equal(c.key, powerPin));
    assert(reg.release(other));
    auto domain = Key::power(small.powerDomain);
    assert(reg.acquire(other, &domain, 1, c) == Acquire::Acquired);
    assert(radio.acquire(reg, small, nullptr, 0, c) == Acquire::Conflict && equal(c.key, domain));
    assert(reg.release(other));

    // 5/7-inch: a GPS owner conflicts with radio RESET/DIO1; the SD owner
    // conflicts with radio SPI signals/controller. These are separate tests,
    // not evidence GPS or SD is enabled on any particular device.
    auto large = small;
    large.dio1 = 20; large.reset = 19; large.busy = 2;
    large.sck = 5; large.miso = 4; large.mosi = 6; large.spiController = 2;
    large.power = Plan::Power::ExternallyManaged; large.powerGpio = Key::kUnknown;
    const std::array<Key, 2> gps{{Key::gpio(19), Key::gpio(20)}};
    const std::array<Key, 4> sd{{Key::gpio(5), Key::gpio(4), Key::gpio(6), Key::spi(2)}};
    assert(reg.acquire(other, gps.data(), gps.size(), c) == Acquire::Acquired);
    assert(radio.acquire(reg, large, nullptr, 0, c) == Acquire::Conflict);
    assert(c.found && c.key.kind == Key::Kind::Gpio && (c.key.id == 19 || c.key.id == 20));
    assert(reg.release(other));
    assert(reg.acquire(other, sd.data(), sd.size(), c) == Acquire::Acquired);
    assert(radio.acquire(reg, large, nullptr, 0, c) == Acquire::Conflict);
    assert(c.found && c.key.kind == Key::Kind::Gpio && (c.key.id == 5 || c.key.id == 4 || c.key.id == 6));
    assert(reg.release(other));
    assert(radio.acquire(reg, large, nullptr, 0, c) == Acquire::Acquired);
    assert(reg.acquire(other, gps.data(), gps.size(), c) == Acquire::Conflict);
    assert(reg.acquire(other, sd.data(), sd.size(), c) == Acquire::Conflict);
    assert(radio.release(RadioClaim::SafeToRelease::ExternallyMadeSafe) == RadioClaim::Release::Released);
}

static uint32_t random32(uint32_t &s) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }

// Independent linear reference model; repeated random acquisitions include bad
// IDs/duplicates, capacity failures, conflicts, retries, wrong-registry release
// and probes for partial writes. Counts report model operations, not hardware.
static void randomizedModel()
{
    constexpr size_t handles = 12;
    constexpr size_t stepsPerSeed = 25000;
    struct Expected { bool held = false; size_t count = 0; std::array<Key, Registry::kMaxKeysPerOwner> keys{}; };
    for (uint32_t seed = 1; seed <= 8; ++seed) {
        uint32_t rng = 0x9e3779b9U ^ seed;
        Registry reg, wrong;
        std::array<Claim, handles> claims;
        std::array<Expected, handles> model{};
        for (size_t step = 0; step < stepsPerSeed; ++step) {
            const size_t owner = random32(rng) % handles;
            if ((random32(rng) % 3) == 0) {
                if ((random32(rng) & 3U) == 0) {
                    assert(!wrong.release(claims[owner]));
                } else {
                    const bool expected = model[owner].held;
                    assert(reg.release(claims[owner]) == expected);
                    model[owner] = Expected{};
                }
                assert(claims[owner].held() == model[owner].held);
                continue;
            }
            std::array<Key, Registry::kMaxKeysPerOwner + 1> request{};
            size_t count = random32(rng) % (request.size() + 1);
            const bool null = (random32(rng) & 31U) == 0;
            for (size_t i = 0; i < count; ++i) {
                const auto choice = random32(rng) % 18;
                Key::Kind kind = choice == 0 ? Key::Kind::Invalid :
                                 choice == 1 ? static_cast<Key::Kind>(255) :
                                 static_cast<Key::Kind>(1 + random32(rng) % 3);
                const uint32_t id = (choice == 2) ? Key::kUnknown : random32(rng) % 32;
                request[i] = {kind, id};
                if (i && choice == 3) request[i] = request[random32(rng) % i];
            }
            Acquire expected = Acquire::Acquired;
            Key expectedConflict{};
            if (model[owner].held) {
                expected = Acquire::AlreadyHeld;
            } else if (null || count == 0 || count > Registry::kMaxKeysPerOwner) {
                expected = Acquire::Invalid;
            } else {
                for (size_t i = 0; i < count; ++i) {
                    if (!valid(request[i])) expected = Acquire::Invalid;
                    for (size_t j = 0; j < i; ++j)
                        if (equal(request[i], request[j])) expected = Acquire::Invalid;
                }
                if (expected == Acquire::Acquired) {
                    for (size_t i = 0; i < count && expected == Acquire::Acquired; ++i)
                        for (const auto &old : model)
                            if (old.held)
                                for (size_t j = 0; j < old.count; ++j)
                                    if (equal(request[i], old.keys[j])) {
                                        expected = Acquire::Conflict;
                                        expectedConflict = request[i];
                                        break;
                                    }
                    size_t used = 0;
                    for (const auto &old : model) if (old.held) ++used;
                    if (expected == Acquire::Acquired && used == Registry::kMaxOwners) expected = Acquire::Full;
                }
            }
            auto c = dirtyConflict();
            const auto actual = reg.acquire(claims[owner], null ? nullptr : request.data(), count, c);
            assert(actual == expected);
            if (expected == Acquire::Conflict) assert(c.found && equal(c.key, expectedConflict));
            else noConflict(c);
            if (actual == Acquire::Acquired) {
                model[owner].held = true; model[owner].count = count;
                for (size_t i = 0; i < count; ++i) model[owner].keys[i] = request[i];
            }
            assert(claims[owner].held() == model[owner].held);

            // A separately generated key is either blocked by a live owner or
            // is still fully available; failed multi-key claims cannot leak it.
            if ((step & 63U) == 0) {
                const Key probeKey = Key::gpio(random32(rng) % 32);
                bool occupied = false; size_t used = 0;
                for (const auto &old : model) {
                    if (!old.held) continue;
                    ++used;
                    for (size_t j = 0; j < old.count; ++j) occupied |= equal(probeKey, old.keys[j]);
                }
                Claim probe;
                const auto result = reg.acquire(probe, &probeKey, 1, c);
                assert(result == (occupied ? Acquire::Conflict : used == Registry::kMaxOwners ? Acquire::Full : Acquire::Acquired));
                if (result == Acquire::Acquired) assert(reg.release(probe));
                else assert(!probe.held());
            }
        }
        for (size_t i = 0; i < handles; ++i) {
            assert(claims[i].held() == model[i].held);
            assert(reg.release(claims[i]) == model[i].held);
        }
    }
}

int main()
{
    registryBoundaries(); serialExhaustion(); radioPlanBoundaries(); conflictsFromSourceMappings(); randomizedModel();
    std::puts("200000 modelled cooperative resource operations across 8 seeds; no hardware or ownership guarantee");
}
