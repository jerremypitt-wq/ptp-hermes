#include "horizon/HzNodeActivity.h"
// Методы HorizonView подставляются непосредственно из исходника. Исполняются
// настоящий адаптер и (в matrix) обе настоящие реализации NodeStore; радио,
// контроллер, файловая система и железо здесь не участвуют.
#include "horizon/HorizonMeshtasticRadio.h"
#include "horizon/HorizonMeshtasticRx.h"
#include "horizon/HorizonGroupContacts.h"
#include "horizon/HzWalletPresence.h"
#include "horizon/HzDossierBeaconGate.h"
#include "horizon/HzContactDiscovery.h"
#include "horizon/HzWalletKeyExchange.h"
#include "horizon/HorizonStore.h"
#include "horizon/HzMemoryNodeCache.h"
#include "horizon/HzNodeRetentionAdvisor.h"
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#define ILOG_INFO(...) ((void)0)
#define ILOG_WARN(...) ((void)0)
#define HZ_NO_LINK "no link"

struct HorizonConfig {
    bool meshOwnerManaged = false;
    std::vector<uint32_t> favorites;
    unsigned saves=0;
    bool saveOk=true;
    bool save(){++saves;return saveOk;}
    char callsign[32]{};
    std::string longName = "Dossier owner", shortName = "DOS";
    static HorizonConfig &instance() { static HorizonConfig cfg; return cfg; }
    std::string meshLongName(const char *) const { return longName; }
    std::string meshShortName() const { return shortName; }
};
namespace HorizonProfileRuntime {
const char *characterGroupTag() { return nullptr; }
}
struct HorizonUI {
    unsigned toasts = 0;
    std::string lastToast;
    void toast(const char *text) { ++toasts; lastToast = text ? text : ""; }
};
struct RecordingController : GmMeshtasticController {
    uint32_t blockedNode = 0;
    bool removeNode(uint32_t node) override {
        return node != blockedNode && GmMeshtasticController::removeNode(node);
    }
    unsigned ownerCalls = 0, resetCalls = 0, textCalls = 0;
    bool ownerResult = false, resetResult = false, lastFactory = true, lastPkc = false;
    uint32_t ownerNode = 0, resetNode = 0;
    size_t sizeAtReset = 0;
    meshtastic_User owner{};
    NodeStore &testNodes() { return meshtasticNodes(); }
    bool sendConfig(const meshtastic_User &user, uint32_t node) override {
        ++ownerCalls; owner = user; ownerNode = node; return ownerResult;
    }
    bool requestReset(bool factory, uint32_t node) override {
        ++resetCalls; lastFactory = factory; resetNode = node;
        sizeAtReset = nodeCount();
        return resetResult;
    }
    void sendTextMessage(uint32_t, uint8_t, uint8_t, uint32_t, uint32_t, bool pkc, const char *) override {
        ++textCalls; lastPkc = pkc;
    }
};

class HorizonView : public IHzRadioRx {
public:
    // Keep the test clock local to the extracted methods. Arduino.h can
    // already supply a global millis() in the pinned-header build.
    static uint32_t millis() { return 100; }
    enum eRole { roleThree = 3, unknown = 15 };
    RecordingController adapter;
    // Только тестовый доступ к базе внутри контроллера: реальные методы
    // HorizonView работают с ней исключительно через нейтральные интерфейсы.
    NodeStore &nodeStore = adapter.testNodes();
    ViewController *controller = &adapter;
    IHzRadioTx *radioTx = &adapter;
    const IHzNodeSource *nodeSource = &adapter;
    IHzNodeWriter *nodeWriter = &adapter;
    HorizonGroupContacts groupContacts;
    HzWallet::RecipientDirectory walletRecipients;
    struct { bool requested=false; } poiRefresh;
    std::vector<int> poiRx_;
    void cancelNetworkProbe() {}
    void cancelRadioTools() {}
    void discardRadioCaches(bool networkChanged = true);
    uint32_t walletDiscoveryReplyAt=0, lastWalletDiscoveryMs=0;
    bool walletDiscoveryRequested=false, advertisedWallet=false;
    HzContactDiscovery contactDiscovery;
    HzDossierBeaconGate walletPresenceGate;
    HorizonStore store; // реальные методы dmConvo/findDmConvo, без ФС
    HorizonUI *ui = nullptr;
    uint32_t ownNode = 7, curtime = 1234, now = 2000000;
    int battery = -1;
    bool radioBatteryValid = false;
    bool nodesDirty = false, connected = true, ownerPushed = false;
    bool nodeAdmissionBlocked_ = false;

    bool nodeAdmissionBlocked() const { return nodeAdmissionBlocked_; }
    bool radioConnected() const { return connected && ownNode != 0; }
    uint32_t getActTime() const { return now; }
    HzNodeActivity nodeActivity() const {return {now, 900};}
    bool findNode(uint32_t id, HzNodeInfo &out) const {
        if (nodeSource) return nodeSource->findNode(id, out);
        out = HzNodeInfo{}; return false;
    }
    template <typename Visitor> void forEachNode(const Visitor &visitor) const {
        if (nodeSource) nodeSource->visitNodes(&visitor, [](const void *context, const HzNodeInfo &node) {
            (*static_cast<const Visitor *>(context))(node);
        });
    }
    void onRadioText(HzRxText &) override {}
    bool onRadioPrivatePayload(const HzRxPrivatePayload &) override { return false; }
    HzNodeWriteResult onRadioNode(const HzRxNodeUpdate &) override;
    void onRadioNodeRemoved(uint32_t) override;
    void onRadioPosition(const HzRxPosition &) override;
    void onRadioMetrics(const HzRxDeviceMetrics &) override;
    void onRadioSignal(uint32_t, int32_t, float) override;
    void onRadioHops(uint32_t, uint8_t) override;
    void onRadioHeard(uint32_t) override;
    void addOrUpdateNode(uint32_t, uint8_t, uint32_t, eRole, bool, bool);
    void addOrUpdateNode(uint32_t, uint8_t, uint32_t, const meshtastic_User &);
    void updateNode(uint32_t, uint8_t, const meshtastic_User &);
    void updatePosition(uint32_t, int32_t, int32_t, int32_t, uint32_t, uint32_t);
#ifdef HORIZON_PACKET_LINK
    void updateMetrics(uint32_t, uint32_t, float, float, float);
#endif
    void updateMetrics(uint32_t, const meshtastic_DeviceMetrics &);
    void updateSignalStrength(uint32_t, int32_t, float);
    void updateHopsAway(uint32_t, uint8_t);
    void updateLastHeard(uint32_t);
    void removeNode(uint32_t);
#ifndef HORIZON_PACKET_LINK
    bool hasKnownNodeForPacket(uint32_t) const;
#endif
    HzDossierBeaconGate ownerSyncGate;
    uint8_t ownerSyncAttempts=0;
    void cancelDossierOwner();
    void syncDossierOwner();
    void flushDossierOwner(uint32_t);
    void pushOwnerFromDossier();
    void resetNodeDb();
    bool factoryResetNode();
};

// @ACTUAL_METHODS@
// @ACTUAL_STORE_METHODS@

static uint32_t keyHash(const uint8_t *data, size_t size)
{
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < size; ++i) { hash ^= data[i]; hash *= 16777619u; }
    return hash;
}

static meshtastic_User user(const char *name = "Alpha")
{
    meshtastic_User u = meshtastic_User_init_default;
    std::strcpy(u.id, "!11223344");
    std::snprintf(u.long_name, sizeof(u.long_name), "%s", name);
    std::strcpy(u.short_name, "A1");
    for (unsigned i = 0; i < sizeof(u.macaddr); ++i) u.macaddr[i] = static_cast<uint8_t>(i + 10);
    u.hw_model = static_cast<meshtastic_HardwareModel>(1);
    u.role = static_cast<meshtastic_Config_DeviceConfig_Role>(3);
    u.is_licensed = true;
    u.public_key.size = 3; u.public_key.bytes[0] = 9; u.public_key.bytes[1] = 0; u.public_key.bytes[2] = 4;
    u.has_is_unmessagable = true; u.is_unmessagable = true;
    return u;
}

static void resetConfig() { HorizonConfig::instance() = HorizonConfig{}; }

// Одноячеечный тестовый двойник нейтральной базы: проверяет только маршрутизацию
// событий и BeforeEvict. Он намеренно не реализует защиту истории, НЕ является
// Native-бэкендом и не должен использоваться в приложении. В настоящем
// HorizonView переключателя пока нет.
class ProbeNodes : public IHzNodeSource, public IHzNodeWriter {
public:
    bool present = false;
    HzNodeInfo entry;
    std::string name;
    unsigned upserts = 0, positions = 0, metrics = 0, evictions = 0;
    HzRxPosition lastPosition{};
    HzRxDeviceMetrics lastMetrics{};

    bool findNode(uint32_t id, HzNodeInfo &out) const override {
        out = HzNodeInfo{};
        if (!present || entry.id != id) return false;
        out = entry; out.longName = name.c_str(); return true;
    }
    size_t nodeCount() const override { return present ? 1 : 0; }
    void visitNodes(const void *context, Visitor visitor) const override {
        HzNodeInfo out;
        if (visitor && present && findNode(entry.id, out)) visitor(context, out);
    }
    HzNodeWriteResult upsertNode(const HzRxNodeUpdate &update, uint32_t localNode, uint32_t now,
                                 void *context, BeforeEvict beforeEvict) override {
        if (!update.user.longName.data && update.user.longName.size) return HzNodeWriteResult::Invalid;
        const bool exists = present && entry.id == update.node;
        if (exists && update.onlyIfMissing) return HzNodeWriteResult::Unchanged;
        if (present && !exists) {
            if (entry.id == localNode) return HzNodeWriteResult::Full;
            if (beforeEvict) beforeEvict(context, entry.id);
            ++evictions;
        }
        name = update.user.longName.data ? std::string(update.user.longName.data, update.user.longName.size) : "";
        entry = HzNodeInfo{}; entry.id = update.node; entry.channel = update.channel;
        entry.lastHeard = update.lastHeard ? update.lastHeard : now;
        entry.hasUser = update.mode != HzNodeUpdateMode::NoUserSnapshot;
        entry.hasContactName = entry.hasUser && !name.empty();
        present = true; ++upserts;
        return exists ? HzNodeWriteResult::Updated : HzNodeWriteResult::Inserted;
    }
    void updatePosition(const HzRxPosition &value) override {
        if (present && value.node == entry.id) { lastPosition = value; ++positions; }
    }
    void updateMetrics(const HzRxDeviceMetrics &value) override {
        if (present && value.node == entry.id) { lastMetrics = value; ++metrics; }
    }
    void updateSignal(uint32_t id, int32_t rssi, float snr) override {
        if (present && id == entry.id) { entry.rssi = rssi; entry.snr = snr; entry.hasSignal = true; }
    }
    void updateHops(uint32_t id, uint8_t hops) override {
        if (present && id == entry.id) entry.hopsAway = static_cast<int8_t>(hops);
    }
    void updateLastHeard(uint32_t id, uint32_t timestamp) override {
        if (present && id == entry.id) entry.lastHeard = timestamp;
    }
    bool removeNode(uint32_t id) override {
        if (!present || entry.id != id) return false;
        present = false; return true;
    }
};

static void testNeutralBackendRouting()
{
    HorizonView view;
    ProbeNodes probe;
    view.nodeSource = &probe; view.nodeWriter = &probe; // только в двойнике вида
    const char name[] = "Neutral peer";
    HzRxNodeUpdate update;
    update.node = 22; update.channel = 4; update.lastHeard = 123;
    update.user.longName = {name, sizeof(name) - 1};
    assert(view.onRadioNode(update) == HzNodeWriteResult::Inserted && view.nodesDirty);
    HzNodeInfo out;
    assert(view.findNode(22, out) && std::strcmp(out.longName, name) == 0 && probe.upserts == 1);
    unsigned visited = 0;
    view.forEachNode([&](const HzNodeInfo &node) { assert(node.id == 22); ++visited; });
    assert(visited == 1);

    // Синтетическая заглушка не меняет запись и только освежает время.
    update.onlyIfMissing = true; update.user.longName = {"overwrite", 9};
    assert(view.onRadioNode(update) == HzNodeWriteResult::Unchanged && probe.upserts == 1);
    assert(view.findNode(22, out) && out.lastHeard == view.now && std::strcmp(out.longName, name) == 0);
    view.onRadioPosition({22, 12, 34, 56, 7, 8});
    HzRxDeviceMetrics m; m.node = 22; m.hasVoltage = true; m.voltage = 3.8f;
    view.onRadioMetrics(m);
    assert(probe.positions == 1 && probe.lastPosition.longitude == 34 && probe.metrics == 1 &&
           probe.lastMetrics.hasVoltage && probe.lastMetrics.voltage == 3.8f);
    view.onRadioSignal(22, -99, -2.5f);
    view.onRadioHops(22, 2);
    assert(view.findNode(22, out) && out.hasSignal && out.rssi == -99 && out.hopsAway == 2);

    // Callback перед вытеснением очищает связанные контакты и у другого writer.
    const uint8_t key[] = {1};
    view.groupContacts.configure(true, 1, "team", 1, key, sizeof(key));
    assert(view.groupContacts.observe(22, 1, true));
    update.onlyIfMissing = false; update.node = 23;
    assert(view.onRadioNode(update) == HzNodeWriteResult::Inserted && probe.evictions == 1);
    assert(!view.groupContacts.contains(22) && !view.findNode(22, out) && view.findNode(23, out));
    view.onRadioNodeRemoved(23);
    assert(!view.findNode(23, out) && probe.nodeCount() == 0);
}

static void testMemoryCacheWithViewCallbacks()
{
    resetConfig();
    HorizonView view;
    HzMemoryNodeCache<2> memory;
    // Только в host-двойнике вида: реальный конструктор по-прежнему
    // подключает Meshtastic, а тест НЕ переключает или проверяет радио.
    view.nodeSource = &memory; view.nodeWriter = &memory;
    HzRxNodeUpdate own;
    own.node = view.ownNode; own.mode = HzNodeUpdateMode::NoUserSnapshot;
    assert(view.onRadioNode(own) == HzNodeWriteResult::Inserted);
    HzRxNodeUpdate peer;
    peer.node = 22; peer.channel = 1; peer.user.longName = {"Player", 6};
    assert(view.onRadioNode(peer) == HzNodeWriteResult::Inserted);
    HzNodeInfo out;
    assert(view.findNode(22, out) && out.hasContactName && std::strcmp(out.longName, "Player") == 0);
    peer.onlyIfMissing = true; peer.user.longName = {"Ignored", 7};
    assert(view.onRadioNode(peer) == HzNodeWriteResult::Unchanged);
    assert(view.findNode(22, out) && out.lastHeard == view.now && std::strcmp(out.longName, "Player") == 0);
    view.onRadioPosition({22, 10, 20, 30, 4, 5});
    HzRxDeviceMetrics metrics; metrics.node = 22; metrics.hasBatteryLevel = true; metrics.batteryLevel = 0;
    view.onRadioMetrics(metrics);
    HzMemoryNodeSnapshot detail;
    assert(memory.copyNode(22, detail) && detail.position.known && detail.position.latitude == 10 &&
           detail.metrics.hasBatteryLevel && detail.metrics.batteryLevel == 0);
    const uint8_t key[] = {1};
    view.groupContacts.configure(true, 1, "team", 1, key, sizeof(key));
    assert(view.groupContacts.observe(22, 1, true));
    peer.onlyIfMissing = false; peer.node = 23;
    view.nodesDirty = false;
    assert(view.onRadioNode(peer) == HzNodeWriteResult::Full && view.nodesDirty && view.nodeAdmissionBlocked());
    view.nodesDirty = false;
    assert(view.onRadioNode(peer) == HzNodeWriteResult::Full && !view.nodesDirty); // без спама
    assert(view.groupContacts.contains(22) && memory.nodeCount() == 2 && !view.findNode(23, out));
    view.resetNodeDb(); // реальный метод вида: сначала удалить чужие ID, затем запрос контроллеру-double
    assert(memory.nodeCount() == 1 && view.findNode(view.ownNode, out) && !view.findNode(22, out));
    assert(!view.groupContacts.contains(22) && view.adapter.resetCalls == 1 && view.nodesDirty);
    assert(view.nodeAdmissionBlocked()); // очистка не доказывает повтор потерянных nodeinfo
}

static void testMemoryCacheCannotAuthorizeOwnerUpdate()
{
    // Только host-двойник: подмена базы здесь проверяет защиту и НЕ включает
    // кэш в прошивке. Никакого настоящего set_owner или перезагрузки нет.
    resetConfig();
    std::strcpy(HorizonConfig::instance().callsign, "DOS");
    const char factoryName[] = "Meshtastic 0007";
    HzRxNodeUpdate own;
    own.node = 7; own.mode = HzNodeUpdateMode::UserOnly;
    own.user.longName = {factoryName, sizeof(factoryName) - 1};
    own.user.hardwareModel = 0; // Meshtastic UNSET

    HorizonView legacy;
    assert(legacy.onRadioNode(own) == HzNodeWriteResult::Inserted);
    assert(!legacy.ownerPushed && legacy.adapter.ownerCalls == 0);

    HorizonView experimental;
    HzMemoryNodeCache<1> memory;
    experimental.nodeSource = &memory; experimental.nodeWriter = &memory;
    assert(experimental.onRadioNode(own) == HzNodeWriteResult::Inserted);
    HzNodeInfo visible;
    assert(experimental.findNode(7, visible) && visible.hasContactName); // UI-критерий отличается
    assert(!experimental.ownerPushed && experimental.adapter.ownerCalls == 0);
    // Даже если UI-кэш заявляет известную модель, пустая база передатчика не
    // разрешает автоматический запрос. Прежний hasContactName бы его пропустил.
    own.user.hardwareModel = 7;
    assert(experimental.onRadioNode(own) == HzNodeWriteResult::Updated);
    assert(!experimental.ownerPushed && experimental.adapter.ownerCalls == 0);

    HzRxNodeUpdate transport = own;
    transport.user.hardwareModel = 0;
    assert(experimental.adapter.upsertNode(transport, 7, 1, nullptr, nullptr) == HzNodeWriteResult::Inserted);
    assert(experimental.onRadioNode(own) == HzNodeWriteResult::Unchanged);
    assert(!experimental.ownerPushed && experimental.adapter.ownerCalls == 0);
    // Решение идёт из базы самого передатчика, не из отображаемого имени.
    transport.user.hardwareModel = 7; transport.user.longName = {"Already named", 13};
    assert(experimental.adapter.upsertNode(transport, 7, 1, nullptr, nullptr) == HzNodeWriteResult::Updated);
    assert(experimental.onRadioNode(own) == HzNodeWriteResult::Unchanged);
    assert(experimental.ownerPushed && experimental.adapter.ownerCalls == 0);

    HorizonView eligible;
    HzMemoryNodeCache<1> otherMemory;
    eligible.nodeSource = &otherMemory; eligible.nodeWriter = &otherMemory;
    own.user.licensed = true;
    assert(eligible.adapter.upsertNode(own, 7, 1, nullptr, nullptr) == HzNodeWriteResult::Inserted);
    HzRxNodeUpdate differentUi = own;
    differentUi.user.hardwareModel = 0; differentUi.user.longName = {"UI only", 7};
    assert(eligible.onRadioNode(differentUi) == HzNodeWriteResult::Inserted);
    assert(eligible.ownerPushed && eligible.adapter.ownerCalls == 1 &&
           static_cast<int>(eligible.adapter.owner.hw_model) == 7 && eligible.adapter.owner.is_licensed);
}

static void testAutomaticOwnerTransportPolicy()
{
    RecordingController radio;
    IHzRadioTx &tx = radio;
    IHzNodeWriter &writer = radio;
    assert(tx.autoOwnerState(0) == HzAutoOwnerState::NotReady);
    assert(tx.autoOwnerState(UINT32_MAX) == HzAutoOwnerState::NotReady);
    assert(tx.autoOwnerState(7) == HzAutoOwnerState::NotReady);
    assert(tx.tryAutoOwnerNames(7, "New owner", "NEW") == HzAutoOwnerState::NotReady && radio.ownerCalls == 0);

    HzRxNodeUpdate update;
    update.node = 7; update.mode = HzNodeUpdateMode::NoUserSnapshot;
    assert(writer.upsertNode(update, 7, 1, nullptr, nullptr) == HzNodeWriteResult::Inserted);
    assert(tx.autoOwnerState(7) == HzAutoOwnerState::NotReady); // синтетическая запись без пользователя
    update.mode = HzNodeUpdateMode::UserSnapshot;
    update.user.longName = {"Meshtastic 0007", 15}; update.user.hardwareModel = 0;
    assert(writer.upsertNode(update, 7, 1, nullptr, nullptr) == HzNodeWriteResult::Updated);
    assert(tx.autoOwnerState(7) == HzAutoOwnerState::NotReady); // UNSET
    update.user.hardwareModel = 7; update.user.longName = {"", 0};
    assert(writer.upsertNode(update, 7, 1, nullptr, nullptr) == HzNodeWriteResult::Updated);
    assert(tx.autoOwnerState(7) == HzAutoOwnerState::NotReady); // пустое имя
    update.user.longName = {"Meshtastic", 10};
    assert(writer.upsertNode(update, 7, 1, nullptr, nullptr) == HzNodeWriteResult::Updated);
    assert(tx.autoOwnerState(7) == HzAutoOwnerState::AlreadyNamed); // пробел обязателен
    assert(tx.tryAutoOwnerNames(7, "New owner", "NEW") == HzAutoOwnerState::AlreadyNamed);
    assert(radio.ownerCalls == 0);
    update.user.longName = {"Meshtastic 0007", 15}; update.user.licensed = true;
    assert(writer.upsertNode(update, 7, 1, nullptr, nullptr) == HzNodeWriteResult::Updated);
    assert(tx.autoOwnerState(7) == HzAutoOwnerState::FactoryDefault);
    assert(tx.tryAutoOwnerNames(7, nullptr, "NEW") == HzAutoOwnerState::NotReady);
    assert(tx.tryAutoOwnerNames(7, "New owner", nullptr) == HzAutoOwnerState::NotReady);
    assert(tx.tryAutoOwnerNames(7, "", "NEW") == HzAutoOwnerState::NotReady);
    assert(tx.tryAutoOwnerNames(7, "New owner", "") == HzAutoOwnerState::NotReady);
    // Старое хранилище допускает такие ID, но автоматический set_owner — нет.
    HzRxNodeUpdate invalidId = update;
    invalidId.node = 0;
    assert(writer.upsertNode(invalidId, 7, 1, nullptr, nullptr) == HzNodeWriteResult::Inserted);
    invalidId.node = UINT32_MAX;
    assert(writer.upsertNode(invalidId, 7, 1, nullptr, nullptr) == HzNodeWriteResult::Inserted);
    assert(tx.autoOwnerState(0) == HzAutoOwnerState::NotReady && tx.autoOwnerState(UINT32_MAX) == HzAutoOwnerState::NotReady);
    assert(tx.tryAutoOwnerNames(0, "New owner", "NEW") == HzAutoOwnerState::NotReady);
    assert(tx.tryAutoOwnerNames(UINT32_MAX, "New owner", "NEW") == HzAutoOwnerState::NotReady);
    assert(radio.ownerCalls == 0);
    // sendConfig возвращает false: вызов не является ACK и не меняет кэш.
    assert(tx.tryAutoOwnerNames(7, "New owner", "NEW") == HzAutoOwnerState::FactoryDefault);
    assert(radio.ownerCalls == 1 && radio.ownerNode == 7 && static_cast<int>(radio.owner.hw_model) == 7 &&
           radio.owner.is_licensed && std::strcmp(radio.owner.long_name, "New owner") == 0);
    assert(tx.autoOwnerState(7) == HzAutoOwnerState::FactoryDefault);

    // Состояние могло измениться после предварительного запроса. Повторная
    // проверка не посылает команду для переименованного или удалённого узла.
    update.user.longName = {"Already named", 13};
    assert(writer.upsertNode(update, 7, 1, nullptr, nullptr) == HzNodeWriteResult::Updated);
    assert(tx.tryAutoOwnerNames(7, "New owner", "NEW") == HzAutoOwnerState::AlreadyNamed && radio.ownerCalls == 1);
    assert(writer.removeNode(7));
    assert(tx.tryAutoOwnerNames(7, "New owner", "NEW") == HzAutoOwnerState::NotReady && radio.ownerCalls == 1);

    // Даже неверный виртуальный предварительный ответ подкласса не должен
    // заставить базовую реализацию отправить настройки без собственной записи.
    struct MisleadingController : RecordingController {
        HzAutoOwnerState autoOwnerState(uint32_t) const override { return HzAutoOwnerState::FactoryDefault; }
    } misleading;
    IHzRadioTx &misleadingTx = misleading;
    assert(misleadingTx.autoOwnerState(7) == HzAutoOwnerState::FactoryDefault);
    assert(misleadingTx.tryAutoOwnerNames(7, "New owner", "NEW") == HzAutoOwnerState::NotReady);
    assert(misleading.ownerCalls == 0);
}

// Бэкенд, который реализовал ручные операции, но не включал автоматику.
class NoAutomaticRadio : public IHzRadioTx {
public:
    unsigned manualCalls = 0;
    HzTxResult sendChannelText(const HzTextOptions &, const char *) override { return HzTxResult::Rejected; }
    HzTxResult sendDirectText(uint32_t, const HzTextOptions &, const char *) override { return HzTxResult::Rejected; }
    bool broadcastTime(uint8_t, uint8_t, uint32_t) override { return false; }
    bool clearMessageHistory() override { return true; }
    bool configureOwnerNames(uint32_t, const char *, const char *) override { ++manualCalls; return false; }
};

class ChangingAutoRadio : public NoAutomaticRadio {
public:
    HzAutoOwnerState state = HzAutoOwnerState::FactoryDefault, result = HzAutoOwnerState::NotReady;
    unsigned attempts = 0;
    mutable unsigned inspections = 0;
    HzAutoOwnerState autoOwnerState(uint32_t) const override { ++inspections; return state; }
    HzAutoOwnerState tryAutoOwnerNames(uint32_t, const char *, const char *) override { ++attempts; return result; }
};

static void testAutomaticOwnerViewFailClosed()
{
    resetConfig();
    std::strcpy(HorizonConfig::instance().callsign, "DOS");
    HzRxNodeUpdate own;
    own.node = 7; own.user.hardwareModel = 7; own.user.longName = {"Meshtastic 0007", 15};
    HorizonView view;
    NoAutomaticRadio noAuto;
    view.radioTx = &noAuto;
    assert(view.onRadioNode(own) == HzNodeWriteResult::Inserted);
    assert(!view.ownerPushed && noAuto.manualCalls == 0);
    assert(noAuto.tryAutoOwnerNames(7, "Name", "N") == HzAutoOwnerState::NotReady && noAuto.manualCalls == 0);
    HorizonConfig::instance().meshOwnerManaged=true;
    view.syncDossierOwner(); // explicit dossier provisioning remains separate
    HorizonConfig::instance().meshOwnerManaged=false;
    assert(noAuto.manualCalls == 1);

    ChangingAutoRadio changed;
    view.radioTx = &changed;
    changed.state = static_cast<HzAutoOwnerState>(255);
    view.pushOwnerFromDossier();
    assert(!view.ownerPushed && changed.attempts == 0); // неизвестное состояние закрыто
    changed.state = HzAutoOwnerState::FactoryDefault;
    view.pushOwnerFromDossier();
    assert(!view.ownerPushed && changed.attempts == 1); // запись исчезла при повторной проверке
    changed.result = static_cast<HzAutoOwnerState>(255);
    view.pushOwnerFromDossier();
    assert(!view.ownerPushed && changed.attempts == 2); // неизвестный результат закрыт
    changed.result = HzAutoOwnerState::AlreadyNamed;
    view.pushOwnerFromDossier();
    assert(view.ownerPushed && changed.attempts == 3 && changed.manualCalls == 0);

    ChangingAutoRadio noQuery;
    HorizonView noCallsign;
    noCallsign.radioTx = &noQuery;
    HorizonConfig::instance().callsign[0] = '\0';
    assert(noCallsign.onRadioNode(own) == HzNodeWriteResult::Inserted);
    assert(!noCallsign.ownerPushed && noQuery.inspections == 0 && noQuery.attempts == 0);
    std::strcpy(HorizonConfig::instance().callsign, "DOS");
    HorizonView noOwn;
    noOwn.radioTx = &noQuery; noOwn.ownNode = 0;
    noOwn.pushOwnerFromDossier();
    assert(!noOwn.ownerPushed && noQuery.inspections == 0 && noQuery.attempts == 0);
    HorizonView noTx;
    noTx.radioTx = nullptr;
    noTx.pushOwnerFromDossier();
    assert(!noTx.ownerPushed);
}

static void testUserAndObservations()
{
    resetConfig();
    RecordingController empty;
    assert(empty.nodeCount() == 0 && !empty.removeNode(1));
    assert(!empty.configureOwnerNames(1, nullptr, "b"));
    assert(!empty.configureOwnerNames(1, "a", nullptr) && empty.ownerCalls == 0);
    empty.updatePosition({1, 1, 2, 3, 4, 5});
    empty.updateMetrics(HzRxDeviceMetrics{});
    assert(empty.nodeCount() == 0); // частичные сведения не создают запись
    HzRxNodeUpdate blank;
    blank.node = 1; blank.mode = HzNodeUpdateMode::NoUserSnapshot;
    assert(empty.upsertNode(blank, 7, 1, nullptr, nullptr) == HzNodeWriteResult::Inserted);
    HzNodeInfo found;
    assert(empty.findNode(1, found) && empty.removeNode(1) && empty.nodeCount() == 0);

    HorizonView unavailable;
    unavailable.nodeWriter = nullptr;
    assert(unavailable.onRadioNode(blank) == HzNodeWriteResult::Unavailable);
    assert(!unavailable.nodesDirty && unavailable.nodeSource->nodeCount() == 0);

    HorizonView v;
    v.addOrUpdateNode(42, 3, 10, HorizonView::roleThree, true, true);
    const NodeRecord *r = v.nodeStore.find(42);
    assert(r && !r->hasUser && r->hasKey && r->viaMqtt && r->channel == 3 && r->lastHeard == 10);
    assert(static_cast<int>(r->user.role) == 3 && std::strncmp(r->user.long_name, "Meshtastic ", 11) == 0);
    assert(v.nodesDirty);
#ifndef HORIZON_PACKET_LINK
    assert(v.hasKnownNodeForPacket(42) && !v.hasKnownNodeForPacket(999));
#endif
    meshtastic_User u = user();
    v.nodesDirty = false;
    v.updateNode(42, 255, u); // сохраняет прежние время и viaMqtt, не меняет канал 255
    r = v.nodeStore.find(42);
    assert(v.nodesDirty && r && r->hasUser && r->hasKey && r->unmessagable && r->viaMqtt);
    assert(r->lastHeard == 10 && r->channel == 3);
    assert(std::strcmp(r->user.id, u.id) == 0 && std::strcmp(r->user.long_name, "Alpha") == 0);
    assert(std::strcmp(r->user.short_name, "A1") == 0 && std::memcmp(r->user.macaddr, u.macaddr, 6) == 0);
    assert(r->user.hw_model == u.hw_model && r->user.role == u.role && r->user.is_licensed);
    assert(r->user.publicKeySize == 3 && r->user.publicKeyHash == keyHash(u.public_key.bytes, 3));
    u.has_is_unmessagable = false; // значение без признака не активирует запрет
    v.updateNode(42, 255, u);
    assert(!v.nodeStore.find(42)->unmessagable);
    u.has_is_unmessagable = true;
    v.updateNode(42, 255, u);
    assert(v.nodeStore.find(42)->unmessagable);
    const HzTextOptions opt{0, 3, 0, 0};
    assert(v.radioTx->sendDirectText(42, opt, "partial") == HzTxResult::Rejected && v.adapter.textCalls == 0);
    u.public_key.size = 32; // только размер, не проверенная принадлежность ключа
    v.updateNode(42, 255, u);
    assert(v.radioTx->sendDirectText(42, opt, "key") == HzTxResult::Unknown && v.adapter.lastPkc &&
           v.adapter.textCalls == 1);
    v.nodeStore.markBadKey(42);
    v.updateNode(42, 255, u);
    assert(v.nodeStore.find(42)->hasBadKey); // тот же ключ не снимает ошибку
    assert(v.radioTx->sendDirectText(42, opt, "bad") == HzTxResult::Rejected && v.adapter.textCalls == 1);
    u.public_key.bytes[1] = 8;
    v.updateNode(42, 255, u);
    assert(!v.nodeStore.find(42)->hasBadKey && v.nodeStore.find(42)->lastHeard == 10);
    assert(v.radioTx->sendDirectText(42, opt, "new") == HzTxResult::Unknown && v.adapter.lastPkc &&
           v.adapter.textCalls == 2);
    v.nodeStore.updateLastHeard(42, 0);
    v.updateNode(42, 255, u);
    assert(v.nodeStore.find(42)->lastHeard == v.now && v.nodeStore.find(42)->viaMqtt);

    // Полный снимок в старом API передаёт viaMqtt=false и заданное время.
    v.addOrUpdateNode(42, 5, 700, u);
    r = v.nodeStore.find(42);
    assert(r->channel == 5 && r->lastHeard == 700 && !r->viaMqtt);
    v.addOrUpdateNode(42, 6, 0, u);
    assert(v.nodeStore.find(42)->lastHeard == v.now && v.nodeStore.find(42)->channel == 6);

    meshtastic_User synthetic = user("Meshtastic 002a");
    synthetic.hw_model = meshtastic_HardwareModel_UNSET;
    synthetic.public_key.size = 0;
    v.nodesDirty = false;
    v.addOrUpdateNode(42, 1, 3, synthetic); // заглушка из packetReceived
    r = v.nodeStore.find(42);
    assert(v.nodesDirty && r->hasUser && r->hasKey && r->channel == 6 && r->lastHeard == v.now);
    assert(std::strcmp(r->user.long_name, "Alpha") == 0);
    HzRxNodeUpdate directGuard;
    directGuard.node = 42; directGuard.onlyIfMissing = true;
    assert(v.nodeWriter->upsertNode(directGuard, v.ownNode, v.curtime, nullptr, nullptr) ==
           HzNodeWriteResult::Unchanged);
    assert(v.nodeStore.find(42)->hasKey && v.nodeStore.find(42)->lastHeard == v.now &&
           std::strcmp(v.nodeStore.find(42)->user.long_name, "Alpha") == 0);
    HzRxNodeUpdate first;
    first.onlyIfMissing=true; first.mode=HzNodeUpdateMode::NoUserSnapshot;
    first.node=42;first.channel=1;
    assert(v.onRadioNode(first)==HzNodeWriteResult::Unchanged);
    assert(v.nodeStore.find(42)->hasKey && v.nodeStore.find(42)->channel==6 &&
           !strcmp(v.nodeStore.find(42)->user.long_name,"Alpha"));
    first.node=92;
    assert(v.onRadioNode(first)==HzNodeWriteResult::Inserted);
    assert(v.nodeStore.find(92)->lastHeard==v.now && v.nodeStore.find(92)->channel==1);
    v.removeNode(92);
    v.addOrUpdateNode(91, 255, 0, synthetic);
    r = v.nodeStore.find(91);
    assert(r && r->hasUser && r->channel == 0 && r->lastHeard == v.now);
    // Даже данные без NUL ограничены длиной исходных полей и назначения.
    meshtastic_User unterminated{};
    std::memset(unterminated.id, 'I', sizeof(unterminated.id));
    std::memset(unterminated.long_name, 'L', sizeof(unterminated.long_name));
    std::memset(unterminated.short_name, 'S', sizeof(unterminated.short_name));
    v.addOrUpdateNode(92, 1, 1, unterminated);
    r = v.nodeStore.find(92);
    assert(r && std::strlen(r->user.id) == sizeof(r->user.id) - 1 &&
           std::strlen(r->user.long_name) == sizeof(r->user.long_name) - 1 &&
           std::strlen(r->user.short_name) == sizeof(r->user.short_name) - 1);
    // updateNode не применяет гард заглушки: это отдельный старый callback.
    v.updateNode(42, 255, synthetic);
    assert(std::strcmp(v.nodeStore.find(42)->user.long_name, "Meshtastic 002a") == 0);
    assert(v.nodeStore.find(42)->lastHeard == v.now);

    // Явный no-user NodeInfo сохраняет прежнее поведение upsertUnknown:
    // он может заменить user, но существующие канал и lastHeard остаются.
    v.addOrUpdateNode(43, 2, 77, HorizonView::unknown, true, true);
    assert(static_cast<int>(v.nodeStore.find(43)->user.role) == 15);
    v.updateNode(43, 255, u);
    v.addOrUpdateNode(43, 7, 999, HorizonView::unknown, false, false);
    r = v.nodeStore.find(43);
    assert(r && !r->hasUser && !r->hasKey && !r->viaMqtt && r->channel == 2 && r->lastHeard == 77);

    // Позиция с нулевыми координатами игнорируется, отсутствующий узел не создаётся.
    v.updatePosition(42, 12, -34, 56, 7, 8);
    assert(v.nodeStore.find(42)->position.known && v.nodeStore.find(42)->position.latitude == 12);
    v.updatePosition(42, 0, 0, 999, 9, 9);
    assert(v.nodeStore.find(42)->position.altitude == 56);
    v.onRadioPosition({42, -100, 200, -9, 4, 5});
    r = v.nodeStore.find(42);
    assert(r->position.latitude == -100 && r->position.longitude == 200 && r->position.altitude == -9 &&
           r->position.satellites == 4 && r->position.precision == 5);
    v.updatePosition(500, 1, 1, 0, 0, 0);
    assert(!v.nodeStore.find(500));

    meshtastic_DeviceMetrics m{};
    m.has_battery_level = true; m.battery_level = 50;
    m.has_voltage = true; m.voltage = 3.8f;
    m.has_channel_utilization = true; m.channel_utilization = 12.0f;
    m.has_air_util_tx = true; m.air_util_tx = 2.5f;
    v.nodesDirty = false;
    v.updateMetrics(42, m);
    r = v.nodeStore.find(42);
    assert(!v.nodesDirty && r->hasDeviceMetrics && r->deviceMetrics.battery_level == 50 &&
           r->deviceMetrics.voltage == 3.8f && r->deviceMetrics.channel_utilization == 12.0f &&
           r->deviceMetrics.air_util_tx == 2.5f);
    meshtastic_DeviceMetrics partial{};
    partial.has_voltage = true; partial.voltage = 4.1f;
    v.updateMetrics(42, partial);
    r = v.nodeStore.find(42);
    assert(r->deviceMetrics.battery_level == 50 && r->deviceMetrics.voltage == 4.1f &&
           r->deviceMetrics.channel_utilization == 12.0f && r->deviceMetrics.air_util_tx == 2.5f);
    partial.has_battery_level = true; partial.battery_level = 0;
    v.updateMetrics(v.ownNode, partial); // батарея UI обновляется даже без записи ownNode
    assert(v.battery == 0 && !v.nodeStore.find(v.ownNode));
    partial.battery_level = 101;
    v.updateMetrics(v.ownNode, partial);
    assert(v.battery == 0 && !v.radioBatteryValid);
#ifdef HORIZON_PACKET_LINK
    // Плоский API не передаёт признаки: 0 и >100 здесь не считаются процентом.
    v.addOrUpdateNode(v.ownNode, 0, 10, HorizonView::unknown, false, false);
    v.updateMetrics(v.ownNode, 0, 3.7f, 8.0f, 1.0f);
    assert(v.battery == 0 && v.nodeStore.find(v.ownNode)->deviceMetrics.voltage == 3.7f);
    v.updateMetrics(v.ownNode, 101, 3.9f, 9.0f, 2.0f);
    assert(v.battery == 0 && !v.radioBatteryValid);
    v.updateMetrics(v.ownNode, 100, 4.0f, 10.0f, 3.0f);
    assert(v.battery == 100 && v.radioBatteryValid && v.nodeStore.find(v.ownNode)->deviceMetrics.battery_level == 100);
    v.updateMetrics(v.ownNode, 101, 0.0f, 11.0f, 3.0f);
    assert(v.battery == 100 && !v.radioBatteryValid);
    assert(v.nodeStore.find(v.ownNode)->deviceMetrics.voltage == 4.0f);
#endif
    v.nodesDirty = false;
    v.updateSignalStrength(42, -100, -8.5f);
    r = v.nodeStore.find(42);
    assert(v.nodesDirty && r->rssi == -100 && r->snr == -8.5f && r->hopsAway == 0 &&
           r->signalDisplay == NodeSignalDisplayKind::Rssi);
    v.nodesDirty = false;
    v.updateHopsAway(42, 3);
    assert(v.nodesDirty && v.nodeStore.find(42)->hopsAway == 3 &&
           v.nodeStore.find(42)->signalDisplay == NodeSignalDisplayKind::Hops);
    v.nodesDirty = false;
    v.updateLastHeard(42);
    assert(v.nodesDirty && v.nodeStore.find(42)->lastHeard == v.now);
    v.now = 0; v.curtime = 321;
    v.addOrUpdateNode(91, 2, 0, u);
    assert(v.nodeStore.find(91)->lastHeard == v.curtime);
    v.onRadioHeard(42);
    assert(v.nodeStore.find(42)->lastHeard == 321);
    v.nodesDirty = false;
    v.onRadioHeard(999);
    assert(v.nodesDirty && !v.nodeStore.find(999));

    const uint8_t key[] = {1};
    v.groupContacts.configure(true, 1, "team", 1, key, sizeof(key));
    assert(v.groupContacts.observe(42, 1, true));
    v.nodesDirty = false;
    v.walletRecipients.observe(42, 7, 100);
    v.removeNode(42);
    assert(!v.walletRecipients.contains(42, 7, 101));
    assert(v.nodesDirty && !v.nodeStore.find(42) && !v.groupContacts.contains(42));
    v.nodesDirty = false;
    v.onRadioNodeRemoved(999);
    assert(v.nodesDirty && !v.nodeStore.find(999));
}

struct EvictionContext { NodeStore *store; uint32_t expected; unsigned calls = 0; };
static void checkBeforeEvict(void *context, uint32_t node)
{
    auto &c = *static_cast<EvictionContext *>(context);
    assert(node == c.expected && c.store->find(node) && c.store->size() == MAX_NUM_NODES_VIEW);
    ++c.calls;
}

static void fill(HorizonView &v)
{
    v.ownNode = 1; v.curtime = 50000;
    for (uint32_t id = 1; id <= MAX_NUM_NODES_VIEW; ++id)
        v.addOrUpdateNode(id, 2, id, HorizonView::unknown, false, false);
    assert(v.nodeStore.size() == MAX_NUM_NODES_VIEW && v.nodeStore.find(1));
}

static void testCapacityAndOrdering()
{
    resetConfig();
    HorizonView v;
    fill(v);
    // Раньше NodeStore сам выбирал эту жертву; без подтверждённой полной
    // истории теперь нельзя считать безопасным даже узел без RAM-диалога.
    const uint32_t victim = v.nodeStore.selectPurgeCandidate(999, v.ownNode, v.curtime);
    assert(victim && victim != v.ownNode);
    const uint8_t key[] = {1};
    v.groupContacts.configure(true, 1, "team", 1, key, sizeof(key));
    assert(v.groupContacts.observe(victim, 1, true));
    v.nodesDirty = false;
    v.addOrUpdateNode(999, 3, 99, user());
    assert(v.nodesDirty && v.nodeAdmissionBlocked() && v.nodeStore.size() == MAX_NUM_NODES_VIEW);
    assert(!v.nodeStore.find(999) && v.groupContacts.contains(victim));
    for (uint32_t id = 1; id <= MAX_NUM_NODES_VIEW; ++id) assert(v.nodeStore.find(id));
    v.nodesDirty = false;
    v.addOrUpdateNode(1000, 3, 99, user());
    assert(!v.nodesDirty && v.nodeAdmissionBlocked()); // первый Full уже показан, без спама
    // Существующие записи по-прежнему обновляются, даже если кэш полон.
    v.addOrUpdateNode(victim, 3, 99, user("Updated"));
    assert(v.nodesDirty && v.nodeStore.find(victim)->hasUser &&
           std::strcmp(v.nodeStore.find(victim)->user.long_name, "Updated") == 0);

    HorizonView direct;
    fill(direct);
    auto &writer = *direct.nodeWriter;
    uint32_t chosen = direct.nodeStore.selectPurgeCandidate(1000, direct.ownNode, direct.curtime);
    assert(chosen);
    EvictionContext ctx{&direct.nodeStore, chosen};
    HzRxNodeUpdate invalid;
    invalid.node = 1000;
    uint8_t oversized[33]{};
    invalid.user.publicKey = {oversized, sizeof(oversized)};
    assert(writer.upsertNode(invalid, direct.ownNode, direct.curtime, &ctx, checkBeforeEvict) ==
           HzNodeWriteResult::Invalid);
    assert(ctx.calls == 0 && direct.nodeStore.find(chosen) && direct.nodeStore.size() == MAX_NUM_NODES_VIEW);
    // Так же проверяем повреждённый размер на реальном пути protobuf callback.
    meshtastic_User broken = user();
    broken.public_key.size = sizeof(broken.public_key.bytes) + 1;
    direct.nodesDirty = false;
    direct.addOrUpdateNode(1000, 1, 10, broken);
    assert(!direct.nodesDirty && !direct.nodeAdmissionBlocked() && direct.nodeStore.find(chosen));
    invalid.user.publicKey = {nullptr, 1};
    assert(writer.upsertNode(invalid, direct.ownNode, direct.curtime, &ctx, checkBeforeEvict) ==
           HzNodeWriteResult::Invalid);
    invalid.user.publicKey = {};
    invalid.user.hardwareAddress = {oversized, 7};
    assert(writer.upsertNode(invalid, direct.ownNode, direct.curtime, &ctx, checkBeforeEvict) ==
           HzNodeWriteResult::Invalid);
    invalid.user.hardwareAddress = {};
    invalid.user.longName = {nullptr, 1};
    assert(writer.upsertNode(invalid, direct.ownNode, direct.curtime, &ctx, checkBeforeEvict) ==
           HzNodeWriteResult::Invalid);
    invalid.user.longName = {};
    invalid.user.role = 16;
    invalid.mode = HzNodeUpdateMode::NoUserSnapshot;
    assert(writer.upsertNode(invalid, direct.ownNode, direct.curtime, &ctx, checkBeforeEvict) ==
           HzNodeWriteResult::Invalid);
    invalid.mode = HzNodeUpdateMode::UserSnapshot;
    invalid.user.role = -1;
    assert(writer.upsertNode(invalid, direct.ownNode, direct.curtime, &ctx, checkBeforeEvict) ==
           HzNodeWriteResult::Invalid);
    invalid.user.role = 3; invalid.user.hardwareModel = 256;
    assert(writer.upsertNode(invalid, direct.ownNode, direct.curtime, &ctx, checkBeforeEvict) ==
           HzNodeWriteResult::Invalid);
    invalid.mode = static_cast<HzNodeUpdateMode>(255);
    assert(writer.upsertNode(invalid, direct.ownNode, direct.curtime, &ctx, checkBeforeEvict) ==
           HzNodeWriteResult::Invalid);
    assert(ctx.calls == 0 && direct.nodeStore.find(chosen));

    // Даже когда поля события заимствуют память старой записи, Full ничего не
    // удаляет и не вызывает callback; явно освободив место, можно добавить.
    const NodeRecord *borrowed = direct.nodeStore.find(chosen);
    std::string expectedName = borrowed->user.long_name;
    HzRxNodeUpdate event;
    event.node = 1000; event.channel = 3; event.lastHeard = 123;
    event.user.longName = {borrowed->user.long_name, std::strlen(borrowed->user.long_name)};
    event.user.shortName = {borrowed->user.short_name, std::strlen(borrowed->user.short_name)};
    assert(writer.upsertNode(event, direct.ownNode, direct.curtime, &ctx, checkBeforeEvict) ==
           HzNodeWriteResult::Full);
    assert(ctx.calls == 0 && direct.nodeStore.find(chosen) && direct.nodeStore.size() == MAX_NUM_NODES_VIEW);
    event.user.longName = {expectedName.c_str(), expectedName.size()};
    event.user.shortName = {};
    assert(writer.removeNode(chosen)); // явное удаление отдельно от upsert
    assert(writer.upsertNode(event, direct.ownNode, direct.curtime, &ctx, checkBeforeEvict) ==
           HzNodeWriteResult::Inserted);
    assert(ctx.calls == 0 && !direct.nodeStore.find(chosen) && direct.nodeStore.size() == MAX_NUM_NODES_VIEW);
    assert(std::strcmp(direct.nodeStore.find(1000)->user.long_name, expectedName.c_str()) == 0);

    HorizonView full;
    fill(full);
    for (uint32_t id = 1; id <= MAX_NUM_NODES_VIEW; ++id) full.nodeStore.setActiveChat(id, true);
    full.nodesDirty = false;
    HzRxNodeUpdate incoming;
    incoming.node = 2000; incoming.mode = HzNodeUpdateMode::NoUserSnapshot;
    assert(full.onRadioNode(incoming) == HzNodeWriteResult::Full);
    assert(full.nodesDirty && full.nodeAdmissionBlocked() && !full.nodeStore.find(2000));
    incoming.node = 2;
    assert(full.onRadioNode(incoming) != HzNodeWriteResult::Full && full.nodeStore.size() == MAX_NUM_NODES_VIEW);
    // Включая неопределённый собственный ID: пока история не полна,
    // безопаснее отклонить поступивший номер, чем удалить любую запись.
    full.ownNode = 0;
    incoming.node = 3000;
    assert(full.onRadioNode(incoming) == HzNodeWriteResult::Full && full.nodeStore.find(1));
    full.ownNode = 3000;
    assert(full.onRadioNode(incoming) == HzNodeWriteResult::Full && !full.nodeStore.find(3000));
}

static HzNodeRetention::LocalObservation inspectTestDm(const void *context, uint32_t id)
{
    const auto &history = *static_cast<const HorizonStore *>(context);
    using namespace HzNodeRetention;
    return history.findDmConvo(id) ? LocalObservation{Protection::Protected, true, 300}
                                   : LocalObservation{Protection::ExplicitlyUnprotected, true, 300};
}

static void fillNamedPeers(HorizonView &view)
{
    view.ownNode = 1; view.curtime = 50000;
    meshtastic_User peer = user("Peer");
    peer.is_unmessagable = false;
    peer.public_key.size = sizeof(peer.public_key.bytes); // фиктивные 32 байта, не подтверждённый ключ
    for (size_t i = 0; i < sizeof(peer.public_key.bytes); ++i)
        peer.public_key.bytes[i] = static_cast<uint8_t>(i + 1);
    for (uint32_t id = 1; id <= MAX_NUM_NODES_VIEW; ++id)
        view.addOrUpdateNode(id, 2, id, peer);
    assert(view.nodeStore.size() == MAX_NUM_NODES_VIEW);
}

static void testAllDmProtectedAtCapacity()
{
    // Реальные dmConvo/findDmConvo и обе реальные базы в pinned matrix;
    // сами сообщения и контроллер здесь тестовые, ФС/шифрования нет.
    resetConfig();
    HorizonView view;
    fillNamedPeers(view);
    const uint32_t peer = view.nodeStore.selectPurgeCandidate(1000, view.ownNode, view.curtime);
    assert(peer && peer != view.ownNode);
    HorizonConvo &conversation = view.store.dmConvo(peer);
    HorizonMessage message; message.text = "history";
    conversation.messages.push_back(message);
    conversation.lastActivity = 1;
    assert(view.store.findDmConvo(peer) && !view.nodeStore.find(peer)->hasActiveChat);

    // Ложное утверждение о полноте RAM-каталога работает лишь до выталкивания
    // истории: оценщик остаётся экспериментом и к upsert не подключён.
    HzNodeRetention::Request request;
    request.capacity = MAX_NUM_NODES_VIEW; request.ownNode = view.ownNode; request.incomingNode = 1000;
    request.localProtectionComplete = true; request.localIdleReliable = true;
    request.context = &view.store; request.inspect = inspectTestDm;
    const auto advice = HzNodeRetention::suggest(view.adapter, request);
    assert(advice.status == HzNodeRetention::Status::Suggested && advice.node != peer);
    const HzTextOptions options{2, 3, 123, 456};
    assert(view.adapter.sendDirectText(peer, options, "before") == HzTxResult::Unknown && view.adapter.lastPkc);
    HzRxNodeUpdate incoming;
    incoming.node = 1000; incoming.mode = HzNodeUpdateMode::NoUserSnapshot;
    assert(view.onRadioNode(incoming) == HzNodeWriteResult::Full && view.nodeAdmissionBlocked());
    assert(view.nodeStore.find(peer) && view.store.findDmConvo(peer) &&
           view.store.findDmConvo(peer)->messages[0].text == "history");
    assert(view.adapter.sendDirectText(peer, options, "after") == HzTxResult::Unknown && view.adapter.lastPkc);

    // Более 20 прочитанных личек: старый диалог исчезает из RAM, но даже
    // после закрытия/вытеснения истории из RAM запись узла не удаляется.
    unsigned added = 0;
    for (uint32_t id = 2; added < 25; ++id) {
        if (id == peer) continue;
        HorizonConvo &newer = view.store.dmConvo(id);
        newer.messages.push_back(message);
        newer.lastActivity = 100 + id;
        ++added;
    }
    assert(!view.store.findDmConvo(peer));
    incoming.node = 1001;
    assert(view.onRadioNode(incoming) == HzNodeWriteResult::Full);
    assert(view.nodeStore.find(peer) && view.nodeStore.size() == MAX_NUM_NODES_VIEW);
    assert(view.adapter.sendDirectText(peer, options, "still protected") == HzTxResult::Unknown && view.adapter.lastPkc);
    // usePkc в двойнике не доказывает ни реального шифрования, ни сохранности
    // или принадлежности ключа на радио.
}

static void testAdvisorWithSimulatedDmDirectory()
{
    // Только учебная композиция: настоящее приложение ещё не передаёт
    // оценщику полную защиту/часы и не удаляет по его совету.
    HzMemoryNodeCache<3> cache;
    for (uint32_t id = 1; id <= 3; ++id) {
        HzRxNodeUpdate update;
        update.node = id; update.mode = HzNodeUpdateMode::NoUserSnapshot;
        assert(cache.upsertNode(update, 1, 10, nullptr, nullptr) == HzNodeWriteResult::Inserted);
    }
    HorizonStore history;
    history.dmConvo(2);
    HzNodeRetention::Request request;
    request.capacity = 3; request.ownNode = 1; request.incomingNode = 9; request.minimumIdleSeconds = 100;
    request.localProtectionComplete = true; request.localIdleReliable = true; // только состояние этого теста
    request.context = &history; request.inspect = inspectTestDm;
    const auto advice = HzNodeRetention::suggest(cache, request);
    assert(advice.status == HzNodeRetention::Status::Suggested && advice.node == 3);
    history.dmConvo(3);
    assert(HzNodeRetention::suggest(cache, request).status == HzNodeRetention::Status::NoCandidate);
    HzRxNodeUpdate incoming;
    incoming.node = 9; incoming.mode = HzNodeUpdateMode::NoUserSnapshot;
    assert(cache.upsertNode(incoming, 1, 10, nullptr, nullptr) == HzNodeWriteResult::Full && cache.nodeCount() == 3);
}

static void testOwnerAndReset()
{
    resetConfig();
    HorizonConfig &cfg = HorizonConfig::instance();
    std::strcpy(cfg.callsign, "DOS");
    cfg.longName = std::string(60, 'L'); cfg.shortName = "SHORTENED";
    HorizonView v;
    auto self = user("Meshtastic 0007");
    v.addOrUpdateNode(v.ownNode, 2, 100, self);
    assert(v.ownerPushed && v.adapter.ownerCalls == 1 && v.adapter.ownerNode == v.ownNode);
    const meshtastic_User &out = v.adapter.owner;
    assert(std::strlen(out.long_name) == sizeof(out.long_name) - 1 && std::strlen(out.short_name) == sizeof(out.short_name) - 1);
    assert(out.hw_model == self.hw_model && out.is_licensed == self.is_licensed);
#ifdef HORIZON_PACKET_LINK
    assert(strcmp(out.id, "HZ-DOSSIER") == 0);
#else
    assert(out.id[0] == '\0');
#endif
    assert(out.public_key.size == 0 && !out.has_is_unmessagable);
    assert(v.nodeStore.find(v.ownNode)->hasKey && std::strcmp(v.nodeStore.find(v.ownNode)->user.long_name,
                                                             "Meshtastic 0007") == 0);
    v.updateNode(v.ownNode, 255, self);
    assert(v.adapter.ownerCalls == 1); // даже если sendConfig вернул false, как в старом пути

    HorizonView named;
    named.addOrUpdateNode(named.ownNode, 0, 1, user("Already named"));
    assert(named.ownerPushed && named.adapter.ownerCalls == 0);
    HorizonView unknown;
    auto stub = user("Meshtastic 0007"); stub.hw_model = meshtastic_HardwareModel_UNSET;
    unknown.addOrUpdateNode(unknown.ownNode, 0, 1, stub);
    assert(!unknown.ownerPushed && unknown.adapter.ownerCalls == 0);

    HorizonUI offlineUi;
    HorizonView offlineDefault;
    offlineDefault.connected = false; offlineDefault.ui = &offlineUi;
    offlineDefault.addOrUpdateNode(offlineDefault.ownNode, 0, 1, self);
    assert(offlineDefault.ownerPushed && offlineDefault.adapter.ownerCalls == 0 && offlineUi.toasts == 1);
    offlineDefault.updateNode(offlineDefault.ownNode, 0, self);
    assert(offlineUi.toasts == 1); // прежняя единственная попытка за загрузку
    HorizonView offlineNamed;
    offlineNamed.connected = false; offlineNamed.ui = &offlineUi;
    offlineNamed.addOrUpdateNode(offlineNamed.ownNode, 0, 1, user("Already named"));
    assert(offlineNamed.ownerPushed && offlineNamed.adapter.ownerCalls == 0 && offlineUi.toasts == 1);
    HorizonView offlineUnknown;
    offlineUnknown.connected = false; offlineUnknown.ui = &offlineUi;
    offlineUnknown.addOrUpdateNode(offlineUnknown.ownNode, 0, 1, stub);
    assert(!offlineUnknown.ownerPushed && offlineUnknown.adapter.ownerCalls == 0 && offlineUi.toasts == 1);

    HorizonView missing;
    cfg.meshOwnerManaged=true;
    missing.syncDossierOwner();
    assert(!missing.adapter.ownerCalls && missing.ownerSyncGate.pending() &&
           !missing.nodeStore.find(missing.ownNode));
    missing.addOrUpdateNode(88, 0, 1, HorizonView::unknown, false, false);
    missing.resetNodeDb(); // собственной записи нет: новая заглушка не создаётся
    assert(missing.nodeStore.size() == 0 && missing.adapter.resetCalls == 1);
    HorizonUI ui; missing.ui = &ui; missing.connected = false;
    missing.syncDossierOwner();
    assert(!ui.toasts && !missing.adapter.ownerCalls && missing.ownerSyncGate.pending());
    missing.connected=true;
    missing.addOrUpdateNode(missing.ownNode,0,1,self);
    missing.flushDossierOwner(5100);
    assert(missing.adapter.ownerCalls==1 && missing.adapter.owner.hw_model==self.hw_model);
    HorizonView late;
    late.connected=false;
    late.syncDossierOwner();
    assert(late.ownerSyncGate.pending());
    cfg.meshOwnerManaged=false;
    late.contactDiscovery.requestResult(600,0,true);
    late.contactDiscovery.schedule(700,0,42,7,2);
    late.cancelDossierOwner();
    assert(!late.contactDiscovery.active());
    late.connected=true;
    late.addOrUpdateNode(late.ownNode,0,1,self);
    late.flushDossierOwner(5500);
    assert(!late.adapter.ownerCalls && !late.ownerSyncGate.pending());
    cfg.meshOwnerManaged=true;
    late.syncDossierOwner();
    assert(late.adapter.ownerCalls==1);
    cfg.meshOwnerManaged=false;

    v.addOrUpdateNode(22, 1, 10, user("peer"));
    v.addOrUpdateNode(23, 1, 11, HorizonView::unknown, false, true);
    v.nodeStore.markBadKey(v.ownNode);
    const uint8_t key[] = {1};
    v.groupContacts.configure(true, 1, "team", 1, key, sizeof(key));
    assert(v.groupContacts.observe(22, 1, true));
    HorizonUI resetUi;
    auto &resetCfg=HorizonConfig::instance();
    resetCfg.favorites={22,23,999};
    v.ui = &resetUi; v.connected = false; v.nodesDirty = false;
    v.resetNodeDb();
    assert(resetUi.lastToast == "no link" && v.adapter.resetCalls == 0 && !v.nodesDirty);
    assert(v.nodeStore.find(22) && v.nodeStore.find(23) && v.groupContacts.contains(22));

    // Клиент вернул отказ: локальное удаление уже случилось, но выдавать
    // пользователю неподтверждённый успех нельзя.
    assert(resetCfg.favorites.size()==3 && resetCfg.saves==0);
    v.connected=true;
    v.walletRecipients.observe(22, 7, 100);
    v.walletRecipients.observe(999, 7, 100); // no longer in the node cache
    v.nodeWriter=nullptr;
    v.resetNodeDb();
    v.nodeWriter=&v.adapter;
    v.controller=nullptr;
    v.resetNodeDb();
    v.controller=&v.adapter;
    v.nodeSource=nullptr;
    v.resetNodeDb();
    v.nodeSource=&v.adapter;
    assert(resetCfg.favorites.size()==3 && !resetCfg.saves && !v.adapter.resetCalls);
    assert(v.nodeStore.find(22) && v.walletRecipients.contains(22, 7, 101));
    resetCfg.saveOk=false;v.resetNodeDb();
    assert(resetCfg.favorites.size()==3 && resetCfg.saves==1 && !v.adapter.resetCalls && v.nodeStore.find(22));
    assert(v.walletRecipients.contains(22, 7, 101));
    resetCfg.saveOk=true;
    v.poiRefresh.requested=true;
    v.poiRx_.push_back(42);
    v.walletDiscoveryReplyAt=99;v.advertisedWallet=true;
    v.adapter.blockedNode=22;
    v.resetNodeDb();
    assert(v.nodeStore.find(22) && !v.nodeStore.find(23) && v.nodeStore.find(v.ownNode));
    assert(!v.walletRecipients.contains(22, 7, 101) && !v.walletRecipients.contains(999, 7, 101));
    assert(!v.adapter.resetCalls && v.nodesDirty && resetCfg.favorites.empty());
    assert(!v.poiRefresh.requested && v.poiRx_.empty() && !v.walletDiscoveryReplyAt && v.advertisedWallet);
    assert(resetUi.lastToast == "Не все узлы удалены. Повторите сброс");
    v.adapter.blockedNode=0;
    v.resetNodeDb();
    assert(resetCfg.favorites.empty() && resetCfg.saves==2);
    assert(v.nodesDirty && v.nodeStore.size() == 1 && v.nodeStore.find(v.ownNode));
    assert(v.nodeStore.find(v.ownNode)->hasKey && v.nodeStore.find(v.ownNode)->hasBadKey);
    assert(!v.nodeStore.find(22) && !v.nodeStore.find(23) && !v.groupContacts.contains(22));
    assert(v.adapter.resetCalls == 1 && !v.adapter.lastFactory && v.adapter.resetNode == v.ownNode &&
           v.adapter.sizeAtReset == 1); // сначала кэш, затем запрос в контроллер
    assert(resetUi.lastToast == "Узлы с экрана удалены. Запрос сброса не подтверждён.");

    v.addOrUpdateNode(22, 1, 10, user("peer"));
    v.adapter.resetResult = true;
    v.resetNodeDb();
    assert(!v.nodeStore.find(22) && v.adapter.resetCalls == 2);
    assert(resetCfg.saves==2);
    assert(resetUi.lastToast == "Сброс запрошен. Выполнение не подтверждено.");
    HorizonUI disconnectedUi;
    v.connected = false; v.ui = &disconnectedUi; v.nodesDirty = false;
    v.resetNodeDb();
    assert(disconnectedUi.toasts == 1 && disconnectedUi.lastToast == "no link" && v.adapter.resetCalls == 2 && !v.nodesDirty &&
           v.nodeStore.size() == 1);
}

int main()
{
    {
        HorizonView reset;
        reset.connected = false;
        assert(!reset.factoryResetNode() && !reset.adapter.resetCalls);
        reset.connected = true;
        assert(!reset.factoryResetNode() && reset.adapter.resetCalls == 1);
        reset.adapter.resetResult = true;
        assert(reset.factoryResetNode() && reset.adapter.resetCalls == 2);
        assert(reset.adapter.lastFactory && reset.adapter.resetNode == reset.ownNode);
    }
    testNeutralBackendRouting();
    testMemoryCacheWithViewCallbacks();
    testMemoryCacheCannotAuthorizeOwnerUpdate();
    testAutomaticOwnerTransportPolicy();
    testAutomaticOwnerViewFailClosed();
    testUserAndObservations();
    testCapacityAndOrdering();
    testAllDmProtectedAtCapacity();
    testAdvisorWithSimulatedDmDirectory();
    testOwnerAndReset();
}
