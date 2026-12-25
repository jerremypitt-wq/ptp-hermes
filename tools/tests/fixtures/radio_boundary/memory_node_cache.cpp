// Самостоятельный host-тест оперативного кэша. Это не радиостек, не ФС и не
// подтверждение сетевой ёмкости/криптографии. Используются реальные классы.
#include "horizon/HzMemoryNodeCache.h"
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>
#include <type_traits>

static unsigned allocations = 0;
void *operator new(std::size_t size)
{
    ++allocations;
    void *p = std::malloc(size ? size : 1);
    if (!p) std::abort();
    return p;
}
void *operator new[](std::size_t size) { return ::operator new(size); }
void operator delete(void *p) noexcept { std::free(p); }
void operator delete[](void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }
void operator delete[](void *p, std::size_t) noexcept { std::free(p); }

static_assert(!std::is_copy_constructible<HzMemoryNodeCache<3>>::value, "borrowed pointers require stable storage");
static_assert(!std::is_copy_assignable<HzMemoryNodeCache<3>>::value, "cache must not be copied");
static_assert(!std::is_move_constructible<HzMemoryNodeCache<3>>::value, "cache must not move");
static_assert(!std::is_move_assignable<HzMemoryNodeCache<3>>::value, "cache must not move");
static_assert(sizeof(HzMemoryNodeSnapshot) <= 192, "check the RAM budget before growing a record");

static HzRxNodeUpdate makeUser(uint32_t id, const char *name)
{
    static const char idText[] = "!1234";
    static const char shortName[] = "A1";
    static const uint8_t hardware[] = {1, 2, 3, 4, 5, 6};
    static const uint8_t key[] = {10, 0, 20, 30};
    HzRxNodeUpdate event;
    event.node = id; event.channel = 3; event.lastHeard = 100; event.viaGateway = true;
    event.user.id = {idText, sizeof(idText) - 1};
    event.user.longName = {name, std::strlen(name)};
    event.user.shortName = {shortName, sizeof(shortName) - 1};
    event.user.hardwareAddress = {hardware, sizeof(hardware)};
    event.user.hardwareModel = 7; event.user.role = 3; event.user.licensed = true;
    event.user.publicKey = {key, sizeof(key)};
    event.user.hasUnmessageable = true; event.user.unmessageable = true;
    return event;
}

static void testEmptyAndUserUpdates()
{
    HzMemoryNodeCache<0> zero;
    assert(zero.capacity() == 0 && zero.nodeCount() == 0);
    HzRxNodeUpdate update = makeUser(42, "Alpha");
    assert(zero.upsertNode(update, 1, 9, nullptr, nullptr) == HzNodeWriteResult::Full);
    HzMemoryNodeCache<3> cache, other;
    assert(cache.capacity() == 3 && cache.nodeCount() == 0);
    HzNodeInfo info; info.id = 99; info.longName = "old";
    assert(!cache.findNode(42, info) && info.id == 0 && info.longName[0] == '\0');
    HzMemoryNodeSnapshot snapshot; snapshot.id = 99;
    assert(!cache.copyNode(42, snapshot) && snapshot.id == 0 && snapshot.hopsAway == -1);
    cache.visitNodes(nullptr, nullptr);

    const unsigned before = allocations;
    assert(cache.upsertNode(update, 1, 9, nullptr, nullptr) == HzNodeWriteResult::Inserted);
    assert(cache.nodeCount() == 1 && other.nodeCount() == 0 && !other.findNode(42, info));
    assert(cache.findNode(42, info) && info.id == 42 && info.channel == 3 && info.lastHeard == 100);
    assert(info.hasUser && info.hasContactName && !info.hasSignal && info.hopsAway == -1);
    assert(std::strcmp(info.longName, "Alpha") == 0 && std::strcmp(info.shortName, "A1") == 0);
    assert(cache.copyNode(42, snapshot));
    assert(std::strcmp(snapshot.user.id, "!1234") == 0 && snapshot.user.hardwareModel == 7 && snapshot.user.role == 3);
    assert(snapshot.user.licensed && snapshot.user.hardwareAddressSize == 6 && snapshot.user.hardwareAddress[5] == 6);
    assert(snapshot.user.advertisedPublicKeySize == 4 && snapshot.user.advertisedPublicKey[1] == 0 && snapshot.hasKeyHint);
    assert(snapshot.user.hasUnmessageable && snapshot.user.unmessageable && snapshot.viaGateway);
    assert(cache.upsertNode(update, 1, 9, nullptr, nullptr) == HzNodeWriteResult::Unchanged);

    // Заимствованные строки могут снова прийти во writer. Он сначала их
    // копирует, и не хранит указатель на временный буфер вызывающего.
    assert(cache.findNode(42, info));
    update.user.longName = {info.longName, std::strlen(info.longName)};
    update.user.shortName = {info.shortName, std::strlen(info.shortName)};
    assert(cache.upsertNode(update, 1, 9, nullptr, nullptr) == HzNodeWriteResult::Unchanged);
    char mutableName[] = "Bravo";
    update.mode = HzNodeUpdateMode::UserOnly; update.channel = 255; update.lastHeard = 999; update.viaGateway = false;
    update.user.longName = {mutableName, sizeof(mutableName) - 1};
    assert(cache.upsertNode(update, 1, 777, nullptr, nullptr) == HzNodeWriteResult::Updated);
    mutableName[0] = 'X';
    assert(cache.copyNode(42, snapshot) && std::strcmp(snapshot.user.longName, "Bravo") == 0);
    assert(snapshot.channel == 3 && snapshot.lastHeard == 100 && snapshot.viaGateway);
    cache.updateLastHeard(42, 0);
    update.user.longName = {"Bravo", 5};
    assert(cache.upsertNode(update, 1, 777, nullptr, nullptr) == HzNodeWriteResult::Updated);
    assert(cache.copyNode(42, snapshot) && snapshot.lastHeard == 777 && snapshot.viaGateway);

    HzRxNodeUpdate unknown;
    unknown.node = 42; unknown.mode = HzNodeUpdateMode::NoUserSnapshot; unknown.channel = 7;
    unknown.lastHeard = 999; unknown.user.role = -9; unknown.hasKey = true; unknown.viaGateway = false;
    assert(cache.upsertNode(unknown, 1, 888, nullptr, nullptr) == HzNodeWriteResult::Updated);
    assert(cache.copyNode(42, snapshot) && !snapshot.hasUser && snapshot.user.role == -9 && snapshot.hasKeyHint);
    assert(snapshot.user.longName[0] == '\0' && snapshot.user.advertisedPublicKeySize == 0);
    assert(snapshot.channel == 3 && snapshot.lastHeard == 777 && !snapshot.viaGateway);
    assert(cache.findNode(42, info) && !info.hasUser && !info.hasContactName && info.longName[0] == '\0');
    assert(cache.upsertNode(unknown, 1, 888, nullptr, nullptr) == HzNodeWriteResult::Unchanged);
    assert(allocations == before); // никаких new внутри кэша и интерфейсов
}

static void countEviction(void *context, uint32_t) { ++*static_cast<unsigned *>(context); }

static void testValidationIsTransactional()
{
    HzMemoryNodeCache<2> cache;
    HzRxNodeUpdate original = makeUser(10, "original");
    assert(cache.upsertNode(original, 1, 10, nullptr, nullptr) == HzNodeWriteResult::Inserted);
    assert(cache.upsertNode(makeUser(11, "peer"), 1, 10, nullptr, nullptr) == HzNodeWriteResult::Inserted);
    unsigned evictions = 0;
    auto bad = makeUser(12, "third");
    char longText[40]; std::memset(longText, 'x', sizeof(longText));
    bad.user.longName = {longText, sizeof(longText)}; // 40 > 39 байт
    assert(cache.upsertNode(bad, 10, 10, &evictions, countEviction) == HzNodeWriteResult::Invalid);
    bad.user.longName = {"third", 5};
    assert(cache.upsertNode(bad, 10, 10, &evictions, countEviction) == HzNodeWriteResult::Full);
    assert(evictions == 0 && cache.nodeCount() == 2);
    HzNodeInfo out;
    assert(cache.findNode(10, out) && std::strcmp(out.longName, "original") == 0 && cache.findNode(11, out));
    assert(!cache.findNode(12, out));

    bad = original; bad.user.id = {nullptr, 1};
    assert(cache.upsertNode(bad, 1, 10, &evictions, countEviction) == HzNodeWriteResult::Invalid);
    bad = original; bad.user.publicKey = {nullptr, 1};
    assert(cache.upsertNode(bad, 1, 10, &evictions, countEviction) == HzNodeWriteResult::Invalid);
    bad = original; bad.user.hardwareAddress = {nullptr, 1};
    assert(cache.upsertNode(bad, 1, 10, &evictions, countEviction) == HzNodeWriteResult::Invalid);
    uint8_t key[33]{};
    bad = original; bad.user.publicKey = {key, sizeof(key)};
    assert(cache.upsertNode(bad, 1, 10, &evictions, countEviction) == HzNodeWriteResult::Invalid);
    uint8_t address[7]{};
    bad = original; bad.user.hardwareAddress = {address, sizeof(address)};
    assert(cache.upsertNode(bad, 1, 10, &evictions, countEviction) == HzNodeWriteResult::Invalid);
    const char embedded[] = {'a', '\0', 'b'};
    bad = original; bad.user.longName = {embedded, sizeof(embedded)};
    assert(cache.upsertNode(bad, 1, 10, &evictions, countEviction) == HzNodeWriteResult::Invalid);
    bad = original; bad.user.longName = {"x", SIZE_MAX};
    assert(cache.upsertNode(bad, 1, 10, &evictions, countEviction) == HzNodeWriteResult::Invalid);
    char idText[16]; std::memset(idText, 'i', sizeof(idText));
    bad = original; bad.user.id = {idText, sizeof(idText)};
    assert(cache.upsertNode(bad, 1, 10, &evictions, countEviction) == HzNodeWriteResult::Invalid);
    char shortText[5]; std::memset(shortText, 's', sizeof(shortText));
    bad = original; bad.user.shortName = {shortText, sizeof(shortText)};
    assert(cache.upsertNode(bad, 1, 10, &evictions, countEviction) == HzNodeWriteResult::Invalid);
    bad = original; bad.mode = static_cast<HzNodeUpdateMode>(255);
    assert(cache.upsertNode(bad, 1, 10, &evictions, countEviction) == HzNodeWriteResult::Invalid);
    bad = original; bad.node = 0;
    assert(cache.upsertNode(bad, 1, 10, &evictions, countEviction) == HzNodeWriteResult::Invalid);
    bad.node = UINT32_MAX;
    assert(cache.upsertNode(bad, 1, 10, &evictions, countEviction) == HzNodeWriteResult::Invalid);

    // onlyIfMissing не читает и не применяет поля существующей записи.
    bad = original; bad.onlyIfMissing = true; bad.user.longName = {nullptr, 42}; bad.channel = 7;
    assert(cache.upsertNode(bad, 1, 10, &evictions, countEviction) == HzNodeWriteResult::Unchanged);
    assert(cache.findNode(10, out) && out.channel == 3 && std::strcmp(out.longName, "original") == 0);
    assert(evictions == 0 && cache.nodeCount() == 2);

    // Граничные значения не усекаются: 39 байт имени и 32 байта ключа.
    bad = original; bad.user.longName = {longText, sizeof(longText) - 1}; bad.user.publicKey = {key, 32};
    bad.user.id = {idText, sizeof(idText) - 1}; bad.user.shortName = {shortText, sizeof(shortText) - 1};
    assert(cache.upsertNode(bad, 1, 10, nullptr, nullptr) == HzNodeWriteResult::Updated);
    HzMemoryNodeSnapshot copied;
    assert(cache.copyNode(10, copied) && std::strlen(copied.user.longName) == 39 &&
           std::strlen(copied.user.id) == 15 && std::strlen(copied.user.shortName) == 4 &&
           copied.user.advertisedPublicKeySize == 32);

    // UTF-8 передаётся побайтно без усечения; это не проверка корректности
    // произвольного текста и не обещание формата будущего радиопротокола.
    const char utf8[] = "Горизонт";
    bad = original; bad.user.longName = {utf8, sizeof(utf8) - 1}; bad.user.hardwareModel = 0;
    assert(cache.upsertNode(bad, 1, 10, nullptr, nullptr) == HzNodeWriteResult::Updated);
    assert(cache.findNode(10, out) && out.hasContactName && std::strcmp(out.longName, utf8) == 0);
}

static void testDefaultsAndPartialUser()
{
    HzMemoryNodeCache<3> cache;
    HzRxNodeUpdate user;
    user.node = 100; user.mode = HzNodeUpdateMode::UserOnly; user.channel = 255;
    user.lastHeard = 999; user.viaGateway = true; // UserOnly не применяет эти поля
    assert(cache.upsertNode(user, 7, 77, nullptr, nullptr) == HzNodeWriteResult::Inserted);
    HzMemoryNodeSnapshot out;
    assert(cache.copyNode(100, out) && out.hasUser && !out.hasKeyHint && out.lastHeard == 77 &&
           out.channel == 0 && !out.viaGateway && out.user.longName[0] == '\0');
    HzNodeInfo info;
    assert(cache.findNode(100, info) && !info.hasContactName && info.longName[0] == '\0');
    HzRxNodeUpdate unknown;
    unknown.node = 101; unknown.mode = HzNodeUpdateMode::NoUserSnapshot; unknown.channel = 254;
    unknown.hasKey = true; unknown.user.role = -3;
    unknown.user.longName = {nullptr, SIZE_MAX}; unknown.user.publicKey = {nullptr, 1}; // не используются
    assert(cache.upsertNode(unknown, 7, 88, nullptr, nullptr) == HzNodeWriteResult::Inserted);
    assert(cache.copyNode(101, out) && !out.hasUser && out.hasKeyHint && out.channel == 0 && out.lastHeard == 88 &&
           out.user.role == -3 && out.user.advertisedPublicKeySize == 0);
}

static void testObservationsAndIteration()
{
    HzMemoryNodeCache<4> cache;
    HzRxNodeUpdate user = makeUser(42, "Alpha");
    assert(cache.upsertNode(user, 1, 5, nullptr, nullptr) == HzNodeWriteResult::Inserted);
    auto peer = makeUser(43, "Beta");
    assert(cache.upsertNode(peer, 1, 5, nullptr, nullptr) == HzNodeWriteResult::Inserted);
    HzNodeInfo view;
    assert(cache.findNode(42, view));
    const char *borrowed = view.longName;
    cache.updatePosition({999, 1, 2, 3, 4, 5});
    cache.updatePosition({42, 0, 0, 56, 7, 8}); // нулевые координаты не отвергаются
    HzRxDeviceMetrics first; first.node = 42; first.hasBatteryLevel = true; first.batteryLevel = 0;
    first.hasVoltage = true; first.voltage = 3.5f;
    cache.updateMetrics(first);
    HzRxDeviceMetrics partial; partial.node = 42; partial.hasVoltage = true; partial.voltage = 4.0f;
    partial.hasAirUtilTx = true; partial.airUtilTx = 1.5f;
    cache.updateMetrics(partial);
    HzMemoryNodeSnapshot node;
    assert(cache.copyNode(42, node) && node.position.known && node.position.latitude == 0 && node.position.longitude == 0);
    assert(node.position.altitude == 56 && node.position.satellites == 7 && node.position.precision == 8);
    assert(node.metrics.hasBatteryLevel && node.metrics.batteryLevel == 0 && node.metrics.hasVoltage &&
           node.metrics.voltage == 4.0f && !node.metrics.hasChannelUtilization &&
           node.metrics.hasAirUtilTx && node.metrics.airUtilTx == 1.5f);
    cache.updateSignal(42, -120, -8.5f);
    assert(cache.findNode(42, view) && view.hasSignal && view.rssi == -120 && view.snr == -8.5f && view.hopsAway == 0);
    cache.updateHops(42, 2);
    cache.updateHops(42, 128); cache.updateHops(42, 255); // не помещаются в int8_t
    assert(cache.findNode(42, view) && view.hopsAway == 2);
    cache.updateLastHeard(42, 1234);
    assert(cache.findNode(42, view) && view.lastHeard == 1234);
    struct Count { unsigned n = 0; uint32_t sum = 0; } count;
    cache.visitNodes(&count, [](const void *p, const HzNodeInfo &item) {
        auto *value = static_cast<Count *>(const_cast<void *>(p));
        ++value->n; value->sum += item.id;
    });
    assert(count.n == 2 && count.sum == 85);
    assert(cache.removeNode(43) && !cache.removeNode(43) && cache.nodeCount() == 1);
    assert(cache.findNode(42, view) && view.longName == borrowed && std::strcmp(borrowed, "Alpha") == 0);
    assert(!cache.copyNode(43, node) && node.id == 0 && !node.position.known);
    HzMemoryNodeSnapshot independentCopy;
    assert(cache.copyNode(42, independentCopy));
    assert(cache.removeNode(42) && cache.nodeCount() == 0);
    assert(std::strcmp(independentCopy.user.longName, "Alpha") == 0 && independentCopy.position.known);
}

static void testFullCapacity()
{
    // В прошивке экземпляр пока не создаётся. Статическое размещение здесь
    // лишь избегает большого тестового объекта на стеке host-процесса.
    static HzMemoryNodeCache<250> cache;
    const unsigned before = allocations;
    unsigned evictions = 0;
    for (uint32_t id = 1; id <= 250; ++id) {
        HzRxNodeUpdate update;
        update.node = id; update.mode = HzNodeUpdateMode::NoUserSnapshot; update.lastHeard = id;
        assert(cache.upsertNode(update, 1, 1000, &evictions, countEviction) == HzNodeWriteResult::Inserted);
    }
    assert(cache.capacity() == 250 && cache.nodeCount() == 250);
    HzRxNodeUpdate extra; extra.node = 251; extra.mode = HzNodeUpdateMode::NoUserSnapshot;
    assert(cache.upsertNode(extra, 1, 1000, &evictions, countEviction) == HzNodeWriteResult::Full);
    HzNodeInfo info;
    assert(cache.findNode(1, info) && cache.findNode(250, info) && !cache.findNode(251, info));
    assert(evictions == 0);
    extra.node = 250; extra.viaGateway = true;
    assert(cache.upsertNode(extra, 1, 1000, &evictions, countEviction) == HzNodeWriteResult::Updated);
    assert(cache.removeNode(249));
    extra.node = 251;
    assert(cache.upsertNode(extra, 1, 1000, &evictions, countEviction) == HzNodeWriteResult::Inserted);
    assert(cache.nodeCount() == 250 && cache.findNode(251, info) && cache.findNode(1, info));
    assert(evictions == 0 && allocations == before);
}

static uint32_t nextRandom(uint32_t &state)
{
    state ^= state << 13; state ^= state >> 17; state ^= state << 5;
    return state;
}

static void testDeterministicMutationStress()
{
    HzMemoryNodeCache<8> cache;
    uint32_t expectedMask = 0, random = 0x7531aceu;
    const unsigned beforeAllocations = allocations;
    for (unsigned step = 0; step < 6000; ++step) {
        const uint32_t bits = nextRandom(random);
        const uint32_t id = bits % 12 + 1;
        const uint32_t mask = 1u << id;
        const bool existed = (expectedMask & mask) != 0;
        const unsigned op = (bits >> 8) % 7;
        if (op <= 1) {
            HzRxNodeUpdate update;
            update.node = id; update.channel = static_cast<uint8_t>((bits >> 16) % 10);
            update.lastHeard = step; update.viaGateway = (bits & 1) != 0;
            update.mode = op ? HzNodeUpdateMode::NoUserSnapshot : HzNodeUpdateMode::UserSnapshot;
            update.onlyIfMissing = (bits & 0x20000u) != 0;
            update.user.longName = {"peer", 4}; update.user.role = 3;
            const auto result = cache.upsertNode(update, 1, step + 100, nullptr, nullptr);
            if (existed && update.onlyIfMissing) {
                assert(result == HzNodeWriteResult::Unchanged);
            } else if (!existed && cache.nodeCount() == cache.capacity() && result == HzNodeWriteResult::Full) {
                assert((expectedMask & mask) == 0);
            } else if (!existed) {
                assert(result == HzNodeWriteResult::Inserted); expectedMask |= mask;
            } else {
                assert(result == HzNodeWriteResult::Updated || result == HzNodeWriteResult::Unchanged);
            }
        } else if (op == 2) {
            assert(cache.removeNode(id) == existed);
            expectedMask &= ~mask;
        } else if (op == 3) {
            HzRxNodeUpdate invalid; invalid.node = id; invalid.user.longName = {nullptr, 1};
            assert(cache.upsertNode(invalid, 1, step, nullptr, nullptr) == HzNodeWriteResult::Invalid);
        } else if (op == 4) {
            cache.updateLastHeard(id, step);
            cache.updateSignal(id, -100, -4.5f);
        } else if (op == 5) {
            cache.updatePosition({id, static_cast<int32_t>(step), -1, 2, 3, 4});
            HzRxDeviceMetrics metrics; metrics.node = id; metrics.hasBatteryLevel = true; metrics.batteryLevel = step % 101;
            cache.updateMetrics(metrics);
        } else {
            cache.updateHops(id, static_cast<uint8_t>(bits >> 24));
        }
        unsigned expectedCount = 0;
        for (uint32_t check = 1; check <= 12; ++check) {
            const bool wanted = (expectedMask & (1u << check)) != 0;
            HzNodeInfo info; HzMemoryNodeSnapshot full;
            assert(cache.findNode(check, info) == wanted && cache.copyNode(check, full) == wanted);
            if (!wanted) {
                assert(info.id == 0 && full.id == 0);
                continue;
            }
            ++expectedCount;
            assert(info.id == check && full.id == check && info.lastHeard == full.lastHeard &&
                   info.channel == full.channel && info.hopsAway == full.hopsAway && info.hasUser == full.hasUser &&
                   info.hasSignal == full.hasSignal && std::strcmp(info.longName, full.user.longName) == 0);
            assert(info.hasContactName == (full.hasUser && full.user.longName[0] != '\0'));
        }
        uint32_t seen = 0;
        struct Visit { uint32_t *mask; } context{&seen};
        cache.visitNodes(&context, [](const void *p, const HzNodeInfo &item) {
            const auto *state = static_cast<const Visit *>(p);
            assert(item.id >= 1 && item.id <= 12 && !(*state->mask & (1u << item.id)));
            *state->mask |= 1u << item.id;
        });
        assert(seen == expectedMask && cache.nodeCount() == expectedCount && expectedCount <= cache.capacity());
    }
    assert(allocations == beforeAllocations);
}

int main()
{
    testEmptyAndUserUpdates();
    testValidationIsTransactional();
    testDefaultsAndPartialUser();
    testObservationsAndIteration();
    testFullCapacity();
    testDeterministicMutationStress();
}
