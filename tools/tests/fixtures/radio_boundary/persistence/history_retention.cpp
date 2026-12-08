// Настоящий GermesStore и Meshtastic-адаптер на host; две настоящие
// реализации NodeStore проверяются в pinned matrix. FS, LogMessage и
// ViewController — doubles. Это НЕ проверка флеша, радио или шифрования.
#include "PortduinoFS.h"
#include "germes/GermesStore.h"
#include "germes/GermesMeshtasticRadio.h"
#include "germes/GermesMeshtasticRx.h"
#include "germes/GermesGroupContacts.h"
#include "util/ILog.h"
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <string>

// This harness intentionally tests the built-in profile fallback. The real
// filesystem-backed runtime is covered by firmware builds and bundle parser tests.
namespace HzDossierProfileRuntime {
bool loaded() { return false; }
bool rankIndexForKey(const char *, uint8_t &) { return false; }
const char *rankId(uint8_t) { return nullptr; }
bool groupIndexForKey(const char *, uint8_t &) { return false; }
const char *groupId(uint8_t) { return nullptr; }
}

fs::FS PortduinoFS;
constexpr const char *kMessages = "/germes.msg";
constexpr size_t messagePayloadSize = 233;
constexpr const char *kDossierBeaconPrefix = "GM:DOSSIER:";
constexpr size_t kDossierBeaconPrefixLen = sizeof("GM:DOSSIER:") - 1;
// The extracted production callback uses the explicit retired-format name.
constexpr const char *kLegacyDossierPrefix = kDossierBeaconPrefix;
constexpr size_t kLegacyDossierPrefixLen = kDossierBeaconPrefixLen;
constexpr const char *kDossier2BeaconPrefix = "GM:DOSSIER2:";
constexpr size_t kDossier2BeaconPrefixLen = sizeof("GM:DOSSIER2:") - 1;
constexpr const char *kPoiPrefix = "GM:POI:";
constexpr size_t kPoiPrefixLen = sizeof("GM:POI:") - 1;
constexpr const char *kPoi2Prefix = "GM:POI2:";
constexpr size_t kPoi2PrefixLen = sizeof("GM:POI2:") - 1;
constexpr const char *kPoiDelPrefix = "GM:POID:";
constexpr size_t kPoiDelPrefixLen = sizeof("GM:POID:") - 1;

// Минимальный LogMessage с теми полями, которые читает настоящий callback.
// Сериализатор/десериализатор контроллера в этом тесте НЕ моделируются.
struct LogMessage {
    size_t _size = 0;
    uint32_t from = 0, to = 0;
    uint8_t ch = 0;
    time_t time = 0;
    uint8_t bytes[messagePayloadSize]{};
};
struct GermesConfig {
    uint32_t dmsClearedAt = 0;
    static GermesConfig &instance() { static GermesConfig value; return value; }
};
class MeshtasticView {
  public:
    bool restored = false;
    void notifyMessagesRestored() { restored = true; }
};
struct GermesSound {
    enum Tone { DIRECT, MESSAGE };
    unsigned plays = 0;
    Tone last = MESSAGE;
    static GermesSound &instance() { static GermesSound sound; return sound; }
    void play(Tone tone) { ++plays; last = tone; }
};
struct GermesUI {
    unsigned messages = 0;
    void onMessage(uint32_t, uint32_t, uint8_t, const char *, uint32_t) { ++messages; }
};
// Настоящие методы вида вставляются ниже; контроллер, ОС и UI остаются doubles.
class GermesView : public MeshtasticView, public IHzRadioRx {
  public:
    GermesStore store;
    GermesGroupContacts groupContacts;
    IHzNodeWriter *nodeWriter = nullptr;
    const IHzNodeSource *nodeSource = nullptr;
    GermesUI *ui = nullptr;
    uint32_t ownNode = 1, curtime = 10000, now = 2000200;
    bool msgsDirty = false, nodesDirty = false, nodeAdmissionBlocked_ = false;
    bool findNode(uint32_t id, HzNodeInfo &out) const { return nodeSource && nodeSource->findNode(id, out); }
    uint32_t getActTime() const { return now; }
    void pushOwnerFromDossier() {}
    void handleDossierBeacon(uint32_t, const char *, bool) { assert(false); }
    void handlePoiDelete(uint32_t, uint32_t, uint8_t, const char *, bool) { assert(false); }
    void handlePoiBeacon(uint32_t, uint32_t, uint8_t, const char *, bool) { assert(false); }
    void newMessage(uint32_t, uint32_t, uint8_t, const char *, uint32_t &, bool restore = false);
    void restoreMessage(const LogMessage &msg);
    void notifyMessagesRestored();
    void onRadioText(HzRxText &) override;
    HzNodeWriteResult onRadioNode(const HzRxNodeUpdate &) override;
    void onRadioHeard(uint32_t) override;
    bool onRadioPrivatePayload(const HzRxPrivatePayload &) override { return false; }
    void onRadioNodeRemoved(uint32_t) override {}
    void onRadioPosition(const HzRxPosition &) override {}
    void onRadioMetrics(const HzRxDeviceMetrics &) override {}
    void onRadioSignal(uint32_t, int32_t, float) override {}
    void onRadioHops(uint32_t, uint8_t) override {}
};
// @ACTUAL_RESTORE_METHODS@

class RecordingController : public GmMeshtasticController {
  public:
    bool usePkc = false;
    unsigned textCalls = 0;
    void sendTextMessage(uint32_t, uint8_t, uint8_t, uint32_t, uint32_t, bool pkc, const char *) override
    { ++textCalls; usePkc = pkc; }
};

static void fill(RecordingController &adapter)
{
    static const char name[] = "Peer";
    static const uint8_t key[32] = {1, 2, 3, 4}; // фиктивный непроверенный ключ
    HzRxNodeUpdate event;
    event.channel = 1;
    event.user.longName = {name, sizeof(name) - 1};
    event.user.hardwareModel = 1;
    event.user.publicKey = {key, sizeof(key)};
    for (uint32_t id = 1; id <= MAX_NUM_NODES_VIEW; ++id) {
        event.node = id;
        event.lastHeard = id;
        assert(adapter.upsertNode(event, 1, 10000, nullptr, nullptr) == HzNodeWriteResult::Inserted);
    }
    assert(adapter.nodeCount() == MAX_NUM_NODES_VIEW);
}

static void callback(void *context, uint32_t) { ++*static_cast<unsigned *>(context); }

static void assertBlocked(RecordingController &adapter, uint32_t own = 1, uint32_t incoming = 1000)
{
    unsigned callbacks = 0;
    HzRxNodeUpdate event;
    event.node = incoming;
    event.mode = HzNodeUpdateMode::NoUserSnapshot;
    assert(adapter.upsertNode(event, own, 10000, &callbacks, callback) == HzNodeWriteResult::Full);
    assert(callbacks == 0 && adapter.nodeCount() == MAX_NUM_NODES_VIEW);
    HzNodeInfo found;
    assert(!adapter.findNode(incoming, found));
    for (uint32_t id = 1; id <= MAX_NUM_NODES_VIEW; ++id)
        assert(adapter.findNode(id, found));
}

static bool localLogContains(uint32_t from, uint32_t to)
{
    const auto file = PortduinoFS.files.find(kMessages);
    if (file == PortduinoFS.files.end()) return false;
    const auto &s = *file->second;
    size_t pos = 0;
    while (pos + 3 <= s.size()) {
        const auto *p = reinterpret_cast<const uint8_t *>(s.data() + pos);
        const size_t len = p[1] | (static_cast<size_t>(p[2]) << 8);
        if (p[0] != 'M' || len < 14 || pos + 3 + len > s.size()) return false;
        auto id = [](const uint8_t *x) {
            return static_cast<uint32_t>(x[0]) | (static_cast<uint32_t>(x[1]) << 8) |
                   (static_cast<uint32_t>(x[2]) << 16) | (static_cast<uint32_t>(x[3]) << 24);
        };
        if (id(p + 3) == from && id(p + 7) == to) return true;
        pos += 3 + len;
    }
    return false;
}

static LogMessage restored(uint32_t from, uint32_t to, uint32_t timestamp, const char *text)
{
    LogMessage msg;
    msg.from = from; msg.to = to; msg.time = timestamp; msg.ch = 1;
    msg._size = std::strlen(text);
    assert(msg._size < messagePayloadSize);
    std::memcpy(msg.bytes, text, msg._size);
    return msg;
}

static void testFullThenIncomingMessage()
{
    PortduinoFS.reset();
    GermesConfig::instance().dmsClearedAt = 0;
    RecordingController adapter;
    fill(adapter);
    GermesView view;
    view.store.setMyNode(1);
    view.nodeWriter = &adapter;
    view.nodeSource = &adapter;
    GermesUI ui;
    view.ui = &ui;
    const unsigned soundsBefore = GermesSound::instance().plays;

    // Имитируем порядок двух вызовов контроллера: настоящая RX-конверсия
    // nodeinfo, затем реальный callback текста. Сам транспорт не запускаем.
    meshtastic_User peer = meshtastic_User_init_default;
    std::strcpy(peer.long_name, "Late peer");
    peer.hw_model = static_cast<meshtastic_HardwareModel>(1);
    assert(GmMeshtasticRx::userSnapshot(view, 1001, 1, 20, peer) == HzNodeWriteResult::Full);
    assert(view.nodeAdmissionBlocked_ && view.nodesDirty);
    HzNodeInfo node;
    assert(!adapter.findNode(1001, node));
    uint32_t timestamp = 0;
    view.newMessage(1001, 1, 1, "message from late peer", timestamp);
    const GermesConvo *chat = view.store.findDmConvo(1001);
    assert(chat && !chat->messages.empty() && chat->messages.back().text == "message from late peer");
    assert(!chat->messages.back().outgoing && localLogContains(1001, 1));
    assert(timestamp == view.now && view.msgsDirty && ui.messages == 1);
    assert(GermesSound::instance().plays == soundsBefore + 1 && GermesSound::instance().last == GermesSound::DIRECT);
    assertBlocked(adapter, 1, 1001); // отсутствующая nodeinfo не удаляет старые записи
}

static void testMoreThanTwentyAndReload()
{
    PortduinoFS.reset();
    GermesStore live;
    live.setMyNode(1);
    for (uint32_t peer = 2; peer < 32; ++peer)
        live.addMessage(1, peer, 1, 2000000 + peer, "private history", false);
    live.addMessage(9, UINT32_MAX, 0, 2000100, "channel history", false);
    assert(live.dmList().size() == GermesStore::kMaxDmConvos && !live.findDmConvo(2));
    assert(localLogContains(1, 2)); // в RAM уже нет, в собственном журнале есть
    const std::string before = *PortduinoFS.files[kMessages];

    RecordingController adapter;
    fill(adapter);
    assertBlocked(adapter);
    assert(adapter.sendDirectText(2, {1, 3, 0, 0}, "before reload") == HzTxResult::Unknown && adapter.usePkc);

    // Новый GermesStore/адаптер моделируют перезагрузку; NodeStore сам не
    // сохраняется, и в этом сценарии nodeinfo всех 250 узлов пришли заново.
    GermesStore reloaded;
    reloaded.setMyNode(1);
    reloaded.loadMessages();
    assert(reloaded.dmList().size() == GermesStore::kMaxDmConvos && !reloaded.findDmConvo(2));
    assert(*PortduinoFS.files[kMessages] == before && localLogContains(1, 2));
    RecordingController afterReboot;
    fill(afterReboot);
    assertBlocked(afterReboot, 1, 1001);
    assert(afterReboot.sendDirectText(2, {1, 3, 0, 0}, "after reload") == HzTxResult::Unknown && afterReboot.usePkc);
    // История не загружает записи узлов: если nodeinfo собеседника пришла
    // только после заполнения кэша, новая запись также будет отклонена.
    reloaded.addMessage(1, 1001, 1, 2000200, "peer not yet in cache", false, kHzSendOk, 0, false);
    assert(reloaded.findDmConvo(1001));
    assertBlocked(afterReboot, 1, 1001);
}

static void testHistoryCompactionDoesNotOpenEviction()
{
    PortduinoFS.reset();
    GermesStore live;
    live.setMyNode(1);
    const std::string longText(230, 'x');
    for (uint32_t peer = 2; peer < 32; ++peer) {
        for (uint32_t n = 0; n < 20; ++n)
            live.addMessage(1, peer, 1, 2000000 + peer * 20 + n, longText.c_str(), false);
    }
    assert(PortduinoFS.files[kMessages]->size() > 96 * 1024 && localLogContains(1, 2));
    GermesStore reloaded;
    reloaded.setMyNode(1);
    reloaded.loadMessages(); // чтение не сокращает дисковый архив
    assert(!reloaded.findDmConvo(2));
    RecordingController adapter;
    fill(adapter);
    assertBlocked(adapter); // независимо от того, сохранился ли старый текст
}

static void testLateOwnId()
{
    PortduinoFS.reset();
    GermesStore store;
    store.addMessage(1, 2, 1, 2000000, "sent before own ID known", false);
    assert(store.findDmConvo(1) && !store.findDmConvo(2));
    RecordingController adapter;
    fill(adapter);
    assertBlocked(adapter, 0); // собственный ID ещё неизвестен
    store.setMyNode(1);
    assert(!store.findDmConvo(1) && store.findDmConvo(2));
    assert(store.findDmConvo(2)->messages[0].outgoing);
    assertBlocked(adapter, 1, 1001);
    // Даже новый номер, поздно признанный собственным, при полном кэше
    // не вытесняет другое место: его запись может не попасть в кэш.
    assertBlocked(adapter, 1002, 1002);
}

static void testSimulatedControllerRestoreAndClears()
{
    PortduinoFS.reset();
    GermesConfig::instance().dmsClearedAt = 0;
    GermesView view;
    view.store.setMyNode(1);
    RecordingController adapter;
    fill(adapter);
    assertBlocked(adapter); // nodeinfo раньше восстановления журнала
    // Имитируем окончание реплея без записей (в том числе возможный сбой
    // LogRotate): один notify не превращает отсутствие сообщений в доказательство.
    GermesView incomplete;
    incomplete.notifyMessagesRestored();
    assert(incomplete.restored && incomplete.msgsDirty && !incomplete.store.findDmConvo(2));
    assertBlocked(adapter, 1, 1005);

    view.restoreMessage(restored(2, 1, 2000001, "from controller log"));
    assert(view.store.findDmConvo(2) && view.store.findDmConvo(2)->messages[0].text == "from controller log");
    view.notifyMessagesRestored();
    assert(view.restored && view.msgsDirty);
    assertBlocked(adapter, 1, 1001); // само уведомление не подтверждает полноту
    GermesConvo &single = view.store.dmConvo(2);
    view.store.clearConvo(single);
    assert(view.store.findDmConvo(2) && view.store.findDmConvo(2)->messages.empty());
    assertBlocked(adapter, 1, 1006); // очистка одного диалога не снимает защиту кэша

    GermesConfig::instance().dmsClearedAt = 2000001; // как после очистки личек UI
    view.store.clearAllDms();
    assert(!view.store.findDmConvo(2));
    view.restoreMessage(restored(2, 1, 2000001, "old")); // настоящая отсечка restoreMessage
    assert(!view.store.findDmConvo(2));
    view.restoreMessage(restored(3, 1, 2000002, "new"));
    assert(view.store.findDmConvo(3));
    assertBlocked(adapter, 1, 1002); // очистка истории сама не разрешает вытеснение
    view.store.clearAll();
    assert(!view.store.findDmConvo(3));
    assertBlocked(adapter, 1, 1003);

    // Явное удаление узла — отдельная операция, не автоматическое вытеснение;
    // при нём тестовый признак ключа исчезает, история не меняется.
    view.store.addMessage(3, 1, 1, 2000003, "kept history", false);
    assert(adapter.removeNode(3));
    assert(view.store.findDmConvo(3) && view.store.findDmConvo(3)->messages[0].text == "kept history");
    unsigned callbacks = 0;
    HzRxNodeUpdate replacement;
    replacement.node = 1004; replacement.mode = HzNodeUpdateMode::NoUserSnapshot;
    assert(adapter.upsertNode(replacement, 1, 10000, &callbacks, callback) == HzNodeWriteResult::Inserted);
    assert(callbacks == 0 && adapter.nodeCount() == MAX_NUM_NODES_VIEW);
}

static void testStorageErrorsStayClosed()
{
    PortduinoFS.reset();
    GermesStore first;
    first.setMyNode(1);
    first.addMessage(1, 2, 1, 2000000, "saved", false);
    const std::string complete = *PortduinoFS.files[kMessages];
    assert(!complete.empty());

    // Ошибка открытия неотличима для существующего загрузчика от отсутствия
    // файла: пустой RAM-каталог не разрешает вытеснение.
    PortduinoFS.failOpenReads.insert(kMessages);
    GermesStore openError;
    openError.setMyNode(1); openError.loadMessages();
    assert(!openError.findDmConvo(2) && *PortduinoFS.files[kMessages] == complete);
    RecordingController unavailable;
    fill(unavailable);
    assertBlocked(unavailable);
    PortduinoFS.failOpenReads.clear();

    // Очистка в памяти с отказом записи может оставить старый журнал на
    // диске. Защита не выводит «нет диалога» из пустого RAM-каталога.
    PortduinoFS.failOpenWrites.insert("/germes.msg.tmp");
    assert(!first.clearAllDms());
    assert(first.findDmConvo(2) && *PortduinoFS.files[kMessages] == complete);
    PortduinoFS.failOpenWrites.clear();
    GermesStore returned;
    returned.setMyNode(1); returned.loadMessages();
    assert(returned.findDmConvo(2));
    assertBlocked(unavailable, 1, 1001);

    // Короткое чтение не должно переписывать оригинал.
    PortduinoFS.failReadAfter[kMessages] = 4;
    GermesStore shortRead;
    shortRead.setMyNode(1); shortRead.loadMessages();
    assert(!shortRead.findDmConvo(2));
    assert(shortRead.messageSaveFailed() && *PortduinoFS.files[kMessages] == complete);
    assertBlocked(unavailable, 1, 1002);

    // Ошибка записи: сообщение остаётся в RAM, но после моделируемой
    // перезагрузки его может не быть. Защита не зависит от успеха записи.
    PortduinoFS.reset();
    PortduinoFS.failOpenWrites.insert(kMessages);
    GermesStore writeError;
    writeError.setMyNode(1);
    writeError.addMessage(1, 2, 1, 2000000, "unsaved", false);
    assert(writeError.findDmConvo(2) && !PortduinoFS.files.count(kMessages));
    GermesStore rebooted;
    rebooted.setMyNode(1); rebooted.loadMessages();
    assert(!rebooted.findDmConvo(2));
    RecordingController afterError;
    fill(afterError);
    assertBlocked(afterError);

    PortduinoFS.reset();
    PortduinoFS.failWriteAfter[kMessages] = 5;
    GermesStore partialWrite;
    partialWrite.setMyNode(1);
    partialWrite.addMessage(1, 2, 1, 2000000, "short write", false);
    assert(PortduinoFS.files[kMessages]->size() == 5);
    PortduinoFS.failWriteAfter.clear();
    GermesStore corrupt;
    corrupt.setMyNode(1); corrupt.loadMessages();
    assert(!corrupt.findDmConvo(2));
    assertBlocked(afterError, 1, 1001);
}

int main()
{
    testFullThenIncomingMessage();
    testMoreThanTwentyAndReload();
    testHistoryCompactionDoesNotOpenEviction();
    testLateOwnId();
    testSimulatedControllerRestoreAndClears();
    testStorageErrorsStayClosed();
}
