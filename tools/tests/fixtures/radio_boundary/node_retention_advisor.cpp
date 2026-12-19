// Host-only tests for a read-only experimental suggestion. No cache eviction,
// radio, files, keys, authentication or concurrent callbacks are exercised.
#include "horizon/HzMemoryNodeCache.h"
#include "horizon/HzNodeRetentionAdvisor.h"
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <new>

using namespace HzNodeRetention;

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

struct LocalFacts {
    LocalObservation values[16]{};
    mutable unsigned calls = 0;
    mutable uint32_t seen = 0;
};

static LocalObservation inspect(const void *context, uint32_t id)
{
    const auto &facts = *static_cast<const LocalFacts *>(context);
    assert(id < 16);
    ++facts.calls;
    facts.seen |= 1u << id;
    return facts.values[id];
}

static Request request(const LocalFacts &facts, size_t capacity)
{
    Request r;
    r.capacity = capacity; r.ownNode = 1; r.incomingNode = 9; r.minimumIdleSeconds = 100;
    r.localProtectionComplete = true; r.localIdleReliable = true; r.context = &facts; r.inspect = inspect;
    return r;
}

static void status(const Advice &advice, Status expected)
{
    assert(advice.status == expected);
    if (expected != Status::Suggested)
        assert(advice.node == 0 && advice.localIdleSeconds == 0);
}

template <size_t N> static void insert(HzMemoryNodeCache<N> &cache, uint32_t id, uint32_t lastHeard)
{
    HzRxNodeUpdate update;
    update.node = id; update.mode = HzNodeUpdateMode::NoUserSnapshot; update.lastHeard = lastHeard;
    assert(cache.upsertNode(update, 1, 1, nullptr, nullptr) == HzNodeWriteResult::Inserted);
}

static void testPreconditions()
{
    LocalFacts facts;
    HzMemoryNodeCache<3> cache;
    Request r = request(facts, 3);
    Request bad = r; bad.ownNode = 0; status(suggest(cache, bad), Status::InvalidRequest);
    bad.ownNode = UINT32_MAX; status(suggest(cache, bad), Status::InvalidRequest);
    bad = r; bad.incomingNode = 0; status(suggest(cache, bad), Status::InvalidRequest);
    bad.incomingNode = UINT32_MAX; status(suggest(cache, bad), Status::InvalidRequest);
    bad.incomingNode = 1; status(suggest(cache, bad), Status::InvalidRequest);
    bad = r; bad.capacity = kMaximumNodes + 1; status(suggest(cache, bad), Status::InvalidRequest);
    status(suggest(cache, r), Status::SpaceAvailable);
    bad = r; bad.capacity = 0; status(suggest(cache, bad), Status::NoCandidate);
    assert(facts.calls == 0);

    insert(cache, 1, 10);
    insert(cache, 3, 1);
    insert(cache, 2, UINT32_MAX); // намеренно несопоставимые сетевые метки
    bad = r; bad.incomingNode = 2;
    bad.localProtectionComplete = false; bad.inspect = nullptr;
    status(suggest(cache, bad), Status::AlreadyPresent); // не предлагать удаление для обновления
    bad = r; bad.capacity = 2; status(suggest(cache, bad), Status::InvalidRequest);
    bad = r; bad.localProtectionComplete = false; status(suggest(cache, bad), Status::NotReady);
    bad = r; bad.localIdleReliable = false; status(suggest(cache, bad), Status::NotReady);
    bad = r; bad.inspect = nullptr; status(suggest(cache, bad), Status::NotReady);
    assert(facts.calls == 0);

    HzMemoryNodeCache<2> missingOwn;
    insert(missingOwn, 2, 1); insert(missingOwn, 3, 2);
    bad = request(facts, 2);
    status(suggest(missingOwn, bad), Status::NotReady);
    assert(facts.calls == 0);
}

static void testDeterministicAdviceWithoutMutation()
{
    HzMemoryNodeCache<3> cache;
    insert(cache, 1, 10); insert(cache, 3, 1); insert(cache, 2, UINT32_MAX);
    LocalFacts facts;
    Request r = request(facts, 3);
    const unsigned before = allocations;
    status(suggest(cache, r), Status::NoCandidate); // неизвестная защита
    assert(!(facts.seen & (1u << 1)) && !(facts.seen & (1u << 9)));
    facts.values[2] = {Protection::Protected, true, UINT32_MAX};
    facts.values[3] = {Protection::ExplicitlyUnprotected, false, UINT32_MAX};
    status(suggest(cache, r), Status::NoCandidate); // защищённый/неизвестный возраст
    facts.values[2] = {Protection::ExplicitlyUnprotected, true, 100};
    facts.values[3] = {Protection::ExplicitlyUnprotected, true, 80};
    auto result = suggest(cache, r);
    status(result, Status::Suggested);
    assert(result.node == 2 && result.localIdleSeconds == 100); // не используем чужой lastHeard
    r.minimumIdleSeconds = 101;
    status(suggest(cache, r), Status::NoCandidate);
    r.minimumIdleSeconds = 0;
    facts.values[3].localIdleSeconds = 100;
    result = suggest(cache, r);
    status(result, Status::Suggested);
    assert(result.node == 2); // равный возраст: меньший ID, несмотря на порядок 3,2
    facts.values[2].protection = static_cast<Protection>(255);
    result = suggest(cache, r);
    assert(result.status == Status::Suggested && result.node == 3); // неизвестный enum закрыт
    facts.values[3].protection = Protection::Protected;
    status(suggest(cache, r), Status::NoCandidate);
    facts.values[2] = {Protection::ExplicitlyUnprotected, true, 0};
    result = suggest(cache, r);
    assert(result.status == Status::Suggested && result.node == 2 && result.localIdleSeconds == 0);
    facts.values[2] = {Protection::ExplicitlyUnprotected, true, UINT32_MAX};
    r.minimumIdleSeconds = UINT32_MAX;
    result = suggest(cache, r);
    assert(result.status == Status::Suggested && result.node == 2 && result.localIdleSeconds == UINT32_MAX);

    // Совет не резервирует ID, не удаляет узел и становится устаревшим, если
    // локальная защита изменилась. Реальная вставка всё ещё вернёт Full.
    facts.values[2].protection = Protection::Protected;
    status(suggest(cache, r), Status::NoCandidate);
    HzRxNodeUpdate incoming;
    incoming.node = 9; incoming.mode = HzNodeUpdateMode::NoUserSnapshot;
    assert(cache.upsertNode(incoming, 1, 99, nullptr, nullptr) == HzNodeWriteResult::Full);
    HzNodeInfo item;
    assert(cache.nodeCount() == 3 && cache.findNode(1, item) && cache.findNode(2, item) && cache.findNode(3, item));
    assert(!cache.findNode(9, item) && allocations == before);
}

class BrokenSource : public IHzNodeSource {
public:
    uint32_t ids[4]{1, 2, 3, 4};
    size_t advertised = 3, actual = 3;
    bool selfFound = true, incomingFound = false;
    uint32_t selfId = 1, incomingId = 9, missingLookup = 0, wrongLookup = 0;
    bool changeCountAfterVisit = false, incomingAfterVisit = false;
    mutable bool visited = false;
    bool findNode(uint32_t id, HzNodeInfo &out) const override {
        out = HzNodeInfo{};
        if (id == 1) { if (!selfFound) return false; out.id = selfId; return true; }
        if (id == 9) {
            if (!incomingFound && !(visited && incomingAfterVisit)) return false;
            out.id = incomingId; return true;
        }
        if (id == missingLookup) return false;
        for (size_t i = 0; i < actual; ++i) {
            if (ids[i] == id) { out.id = id == wrongLookup ? id + 10 : id; return true; }
        }
        return false;
    }
    size_t nodeCount() const override { return advertised + (visited && changeCountAfterVisit ? 1 : 0); }
    void visitNodes(const void *context, Visitor visitor) const override {
        visited = true;
        for (size_t i = 0; i < actual; ++i) {
            HzNodeInfo node; node.id = ids[i];
            visitor(context, node);
        }
    }
};

static void testInconsistentSourceFailsClosed()
{
    LocalFacts facts;
    facts.values[2] = {Protection::ExplicitlyUnprotected, true, 300};
    facts.values[3] = {Protection::ExplicitlyUnprotected, true, 200};
    Request r = request(facts, 3);
    BrokenSource source;
    auto ok = suggest(source, r);
    assert(ok.status == Status::Suggested && ok.node == 2);
    source.visited = false; source.actual = 2;
    status(suggest(source, r), Status::InvalidSource); // недостающая запись
    source.visited = false; source.actual = 4;
    status(suggest(source, r), Status::InvalidSource); // лишняя запись
    source.visited = false; source.actual = 3; source.ids[0] = 0;
    status(suggest(source, r), Status::InvalidSource);
    source.visited = false; source.ids[0] = UINT32_MAX;
    status(suggest(source, r), Status::InvalidSource);
    source.visited = false; source.ids[0] = 9;
    status(suggest(source, r), Status::InvalidSource); // find сказал, что входящего нет
    source.visited = false; source.ids[0] = 1; source.ids[1] = 1;
    status(suggest(source, r), Status::InvalidSource); // повтор собственной записи
    source.visited = false; source.ids[1] = 2; source.ids[2] = 2;
    status(suggest(source, r), Status::InvalidSource); // повтор чужой записи
    source.visited = false; source.ids[0] = 2; source.ids[1] = 3; source.ids[2] = 4;
    status(suggest(source, r), Status::InvalidSource); // find видит self, обход не видит
    source.visited = false; source.ids[0] = 1; source.ids[1] = 2; source.ids[2] = 3;
    source.changeCountAfterVisit = true;
    status(suggest(source, r), Status::InvalidSource);
    source.visited = false; source.changeCountAfterVisit = false; source.missingLookup = 2;
    status(suggest(source, r), Status::InvalidSource); // в обходе есть, поиск не находит
    source.visited = false; source.missingLookup = 0; source.wrongLookup = 3;
    status(suggest(source, r), Status::InvalidSource); // поиск возвращает другой ID
    source.visited = false; source.wrongLookup = 0; source.incomingAfterVisit = true;
    status(suggest(source, r), Status::InvalidSource); // входящий возник во время обхода
    source.visited = false; source.incomingAfterVisit = false; source.selfId = 4;
    status(suggest(source, r), Status::InvalidSource);
    source.selfId = 1; source.incomingFound = true; source.incomingId = 4;
    status(suggest(source, r), Status::InvalidSource);
}

struct LargeFacts {
    LocalObservation values[kMaximumNodes + 1]{};
    mutable unsigned calls = 0;
};

static LocalObservation inspectLarge(const void *context, uint32_t id)
{
    const auto &facts = *static_cast<const LargeFacts *>(context);
    assert(id > 1 && id <= kMaximumNodes); // own/incoming не передаются
    ++facts.calls;
    return facts.values[id];
}

static uint32_t nextRandom(uint32_t &state)
{
    state = state * 1664525u + 1013904223u; // воспроизводимые, не криптостойкие тестовые данные
    return state >> 8;
}

static void testFullCapacityAgainstReference()
{
    const unsigned before = allocations;
    HzMemoryNodeCache<kMaximumNodes> forward, reverse;
    for (uint32_t id = 1; id <= kMaximumNodes; ++id) {
        insert(forward, id, id);                  // разный порядок и сетевое время
        insert(reverse, kMaximumNodes + 1 - id, UINT32_MAX - id);
    }
    LargeFacts facts;
    Request r;
    r.capacity = kMaximumNodes; r.ownNode = 1; r.incomingNode = kMaximumNodes + 1;
    r.localProtectionComplete = true; r.localIdleReliable = true; r.context = &facts; r.inspect = inspectLarge;
    uint32_t random = 0x12345678u;
    constexpr unsigned rounds = 150;
    for (unsigned round = 0; round < rounds; ++round) {
        r.minimumIdleSeconds = nextRandom(random) % 32;
        uint32_t expected = 0, expectedIdle = 0;
        for (uint32_t id = 2; id <= kMaximumNodes; ++id) {
            const uint32_t choice = nextRandom(random) % 4;
            auto &fact = facts.values[id];
            fact.protection = choice == 0 ? Protection::Unknown : choice == 1 ? Protection::Protected
                                                                            : Protection::ExplicitlyUnprotected;
            fact.hasLocalIdle = (nextRandom(random) % 4) != 0;
            fact.localIdleSeconds = nextRandom(random) % 32; // много равных возрастов
            if (fact.protection == Protection::ExplicitlyUnprotected && fact.hasLocalIdle &&
                fact.localIdleSeconds >= r.minimumIdleSeconds &&
                (!expected || fact.localIdleSeconds > expectedIdle ||
                 (fact.localIdleSeconds == expectedIdle && id < expected))) {
                expected = id;
                expectedIdle = fact.localIdleSeconds;
            }
        }
        const Advice a = suggest(forward, r), b = suggest(reverse, r);
        const Status result = expected ? Status::Suggested : Status::NoCandidate;
        status(a, result); status(b, result);
        assert(a.node == expected && b.node == expected &&
               a.localIdleSeconds == expectedIdle && b.localIdleSeconds == expectedIdle);
    }
    assert(facts.calls == rounds * (kMaximumNodes - 1) * 2);
    assert(forward.nodeCount() == kMaximumNodes && reverse.nodeCount() == kMaximumNodes);
    assert(allocations == before);
}

static LocalObservation inspectHighId(const void *, uint32_t id)
{
    return {Protection::ExplicitlyUnprotected, true, id == UINT32_MAX - 1 ? 10u : 1u};
}

static void testValidHighIds()
{
    HzMemoryNodeCache<3> cache;
    insert(cache, 1, 0); insert(cache, 2, 0); insert(cache, UINT32_MAX - 1, 0);
    Request r;
    r.capacity = 3; r.ownNode = 1; r.incomingNode = UINT32_MAX - 2;
    r.localProtectionComplete = true; r.localIdleReliable = true; r.inspect = inspectHighId;
    const Advice result = suggest(cache, r);
    assert(result.status == Status::Suggested && result.node == UINT32_MAX - 1 && result.localIdleSeconds == 10);
}

int main()
{
    testPreconditions();
    testDeterministicAdviceWithoutMutation();
    testInconsistentSourceFailsClosed();
    testFullCapacityAgainstReference();
    testValidHighIds();
}
