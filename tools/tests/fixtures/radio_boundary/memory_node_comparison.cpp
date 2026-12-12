// Сравнение общей части поведения экспериментального RAM-кэша и адаптера
// Meshtastic. В pinned matrix используются обе реальные реализации NodeStore,
// контроллер/платформа — doubles. Отличия проверяются явно; это не миграция.
#include "horizon/HorizonMeshtasticRadio.h"
#include "horizon/HzMemoryNodeCache.h"
#include "horizon/HzNodeRetentionAdvisor.h"
#include <cassert>
#include <cstdint>
#include <cstring>

class Recorder : public GmMeshtasticController {
public:
    NodeStore &testNodes() { return meshtasticNodes(); }
};

static void sameVisible(const IHzNodeSource &left, const IHzNodeSource &right, uint32_t id)
{
    HzNodeInfo a, b;
    assert(left.findNode(id, a) && right.findNode(id, b));
    assert(a.id == b.id && a.lastHeard == b.lastHeard && a.channel == b.channel && a.hopsAway == b.hopsAway);
    assert(a.hasUser == b.hasUser && a.hasContactName == b.hasContactName && a.hasSignal == b.hasSignal);
    assert(a.rssi == b.rssi && a.snr == b.snr);
    if (a.hasUser) {
        assert(std::strcmp(a.longName, b.longName) == 0 && std::strcmp(a.shortName, b.shortName) == 0);
    }
}

static uint32_t keyHash(const uint8_t *bytes, size_t size)
{
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < size; ++i) { hash ^= bytes[i]; hash *= 16777619u; }
    return hash;
}

static HzNodeRetention::LocalObservation localRetention(const void *, uint32_t id)
{
    using namespace HzNodeRetention;
    if (id == 2)
        return {Protection::Protected, true, 900}; // локальный тестовый чат
    return {Protection::ExplicitlyUnprotected, true, 400};
}

static void compareReadOnlyRetentionAdvice()
{
    Recorder legacy;
    HzMemoryNodeCache<4> memory;
    const uint32_t ids[] = {1, 4, 3, 2}; // у двух реализаций разный порядок обхода
    for (uint32_t id : ids) {
        HzRxNodeUpdate e;
        e.node = id; e.mode = HzNodeUpdateMode::NoUserSnapshot; e.lastHeard = id;
        assert(legacy.upsertNode(e, 1, 1000, nullptr, nullptr) == HzNodeWriteResult::Inserted);
        assert(memory.upsertNode(e, 1, 1000, nullptr, nullptr) == HzNodeWriteResult::Inserted);
    }
    HzNodeRetention::Request request;
    request.capacity = 4; request.ownNode = 1; request.incomingNode = 9; request.minimumIdleSeconds = 100;
    request.localProtectionComplete = true; request.localIdleReliable = true; request.inspect = localRetention;
    const auto a = HzNodeRetention::suggest(legacy, request);
    const auto b = HzNodeRetention::suggest(memory, request);
    assert(a.status == HzNodeRetention::Status::Suggested && b.status == HzNodeRetention::Status::Suggested);
    assert(a.node == 3 && b.node == 3 && a.localIdleSeconds == 400 && b.localIdleSeconds == 400);
    assert(legacy.nodeCount() == 4 && memory.nodeCount() == 4);
    HzNodeInfo node;
    assert(legacy.findNode(2, node) && memory.findNode(2, node));
    assert(legacy.findNode(3, node) && memory.findNode(3, node)); // совет ничего не удалил
}

int main()
{
    compareReadOnlyRetentionAdvice();
    Recorder legacy;
    HzMemoryNodeCache<4> memory;
    IHzNodeWriter &a = legacy, &b = memory;
    const IHzNodeSource &sourceA = legacy, &sourceB = memory;
    const char idText[] = "!abcd", longName[] = "Alpha", shortName[] = "A1";
    const uint8_t hardware[] = {1, 2, 3, 4, 5, 6}, key[] = {9, 0, 4};
    HzRxNodeUpdate event;
    event.node = 22; event.channel = 3; event.lastHeard = 111; event.viaGateway = true;
    event.user.id = {idText, sizeof(idText) - 1};
    event.user.longName = {longName, sizeof(longName) - 1};
    event.user.shortName = {shortName, sizeof(shortName) - 1};
    event.user.hardwareAddress = {hardware, sizeof(hardware)};
    event.user.hardwareModel = 7; event.user.role = 3; event.user.licensed = true;
    event.user.publicKey = {key, sizeof(key)};
    event.user.hasUnmessageable = true; event.user.unmessageable = true;
    assert(a.upsertNode(event, 1, 500, nullptr, nullptr) == HzNodeWriteResult::Inserted);
    assert(b.upsertNode(event, 1, 500, nullptr, nullptr) == HzNodeWriteResult::Inserted);
    sameVisible(sourceA, sourceB, 22);
    const NodeRecord *legacyRecord = legacy.testNodes().find(22);
    HzMemoryNodeSnapshot local;
    assert(legacyRecord && memory.copyNode(22, local));
    assert(local.hasKeyHint == legacyRecord->hasKey && local.viaGateway == legacyRecord->viaMqtt);
    assert(local.user.hardwareModel == static_cast<int32_t>(legacyRecord->user.hw_model) &&
           local.user.role == static_cast<int32_t>(legacyRecord->user.role) && local.user.licensed == legacyRecord->user.is_licensed);
    assert(local.user.hardwareAddressSize == sizeof(legacyRecord->user.macaddr) &&
           std::memcmp(local.user.hardwareAddress, legacyRecord->user.macaddr, sizeof(legacyRecord->user.macaddr)) == 0);
    assert(local.user.advertisedPublicKeySize == legacyRecord->user.publicKeySize &&
           keyHash(local.user.advertisedPublicKey, local.user.advertisedPublicKeySize) == legacyRecord->user.publicKeyHash);
    assert((local.user.hasUnmessageable && local.user.unmessageable) == legacyRecord->unmessagable);

    event.mode = HzNodeUpdateMode::UserOnly; event.channel = 255; event.lastHeard = 999; event.viaGateway = false;
    event.user.longName = {"Bravo", 5};
    assert(a.upsertNode(event, 1, 500, nullptr, nullptr) == HzNodeWriteResult::Updated);
    assert(b.upsertNode(event, 1, 500, nullptr, nullptr) == HzNodeWriteResult::Updated);
    sameVisible(sourceA, sourceB, 22);
    assert(memory.copyNode(22, local) && local.lastHeard == 111 && local.channel == 3 && local.viaGateway);

    a.updateSignal(22, -99, -2.5f); b.updateSignal(22, -99, -2.5f);
    sameVisible(sourceA, sourceB, 22);
    a.updateHops(22, 2); b.updateHops(22, 2);
    sameVisible(sourceA, sourceB, 22);
    a.updateLastHeard(22, 700); b.updateLastHeard(22, 700);
    sameVisible(sourceA, sourceB, 22);
    HzRxDeviceMetrics metrics; metrics.node = 22; metrics.hasBatteryLevel = true; metrics.batteryLevel = 0;
    metrics.hasVoltage = true; metrics.voltage = 3.8f;
    a.updateMetrics(metrics); b.updateMetrics(metrics);
    metrics.hasBatteryLevel = false; metrics.voltage = 4.0f;
    a.updateMetrics(metrics); b.updateMetrics(metrics);
    legacyRecord = legacy.testNodes().find(22);
    assert(memory.copyNode(22, local) && legacyRecord && local.metrics.hasBatteryLevel && local.metrics.hasVoltage);
    assert(local.metrics.batteryLevel == legacyRecord->deviceMetrics.battery_level &&
           local.metrics.voltage == legacyRecord->deviceMetrics.voltage);
    a.updatePosition({22, 100, -200, 30, 4, 5}); b.updatePosition({22, 100, -200, 30, 4, 5});
    assert(memory.copyNode(22, local) && local.position.known && legacyRecord->position.known &&
           local.position.latitude == legacyRecord->position.latitude && local.position.longitude == legacyRecord->position.longitude);

    HzRxNodeUpdate unknown;
    unknown.node = 22; unknown.mode = HzNodeUpdateMode::NoUserSnapshot; unknown.channel = 7;
    unknown.lastHeard = 999; unknown.user.role = 3; unknown.hasKey = true;
    assert(a.upsertNode(unknown, 1, 500, nullptr, nullptr) == HzNodeWriteResult::Updated);
    assert(b.upsertNode(unknown, 1, 500, nullptr, nullptr) == HzNodeWriteResult::Updated);
    sameVisible(sourceA, sourceB, 22); // synthetic label is intentionally not compared without a user
    HzNodeInfo x, y;
    assert(sourceA.findNode(22, x) && sourceB.findNode(22, y) && !x.hasUser && !y.hasUser);
    assert(std::strncmp(x.longName, "Meshtastic ", 11) == 0 && y.longName[0] == '\0');
    assert(memory.copyNode(22, local) && local.channel == 3 && local.lastHeard == 700 && local.hasKeyHint);

    // Ограничения и политика пока РАЗЛИЧАЮТСЯ: ничего не переключать на этот
    // кэш до отдельной проверки UX, лимитов, эвикции и данных.
    a.updatePosition({22, 0, 0, 777, 8, 9}); b.updatePosition({22, 0, 0, 777, 8, 9});
    assert(memory.copyNode(22, local) && local.position.latitude == 0 && legacyRecord->position.latitude == 100);
    a.updateHops(22, 255); b.updateHops(22, 255);
    assert(sourceA.findNode(22, x) && sourceB.findNode(22, y) && x.hopsAway == -1 && y.hopsAway == 2);
    event.node = 33; event.mode = HzNodeUpdateMode::UserSnapshot; event.channel = 0;
    event.user.hardwareModel = 0; event.user.longName = {"Visible", 7};
    assert(a.upsertNode(event, 1, 500, nullptr, nullptr) == HzNodeWriteResult::Inserted);
    assert(b.upsertNode(event, 1, 500, nullptr, nullptr) == HzNodeWriteResult::Inserted);
    assert(sourceA.findNode(33, x) && sourceB.findNode(33, y) && !x.hasContactName && y.hasContactName);
    char tooLong[40]; std::memset(tooLong, 'x', sizeof(tooLong));
    event.user.longName = {tooLong, sizeof(tooLong)};
    assert(a.upsertNode(event, 1, 500, nullptr, nullptr) == HzNodeWriteResult::Updated); // legacy усечёт
    assert(b.upsertNode(event, 1, 500, nullptr, nullptr) == HzNodeWriteResult::Invalid); // cache не усечёт
    assert(sourceA.findNode(33, x) && sourceB.findNode(33, y));
    assert(std::strlen(x.longName) == 39 && std::strcmp(y.longName, "Visible") == 0);
}
