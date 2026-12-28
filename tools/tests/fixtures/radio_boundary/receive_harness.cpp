#include "horizon/HzNodeActivity.h"
// Настоящие методы HorizonView вставляются тестом между каркасом и main.
// Нет реального контроллера, файловой системы, шифрования или радио.
#include "horizon/HzWalletPresence.h"
#include "horizon/HzWalletKeyExchange.h"
#include "horizon/HorizonMeshtasticRx.h"
#include "horizon/HorizonTimeSync.h"
#include "horizon/HzDossierIdentity.h"
#include "horizon/HzPendingTextAuth.h"
#include "horizon/IHzNodeWriter.h"
#include "horizon/IHzRadioTx.h"
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#define ILOG_INFO(...) ((void)0)
#define ILOG_DEBUG(...) ((void)0)
#define ILOG_WARN(...) do { if (false) std::printf(__VA_ARGS__); } while (0)
static uint32_t millis() { return 1000; }
constexpr size_t messagePayloadSize = 233;
constexpr int c_max_channels = 8;
constexpr uint8_t kHzSendOk = 0;
constexpr uint32_t kTimeSyncMinEpoch = 1704067200u, kTimeSyncMaxEpoch = 2082758400u;
constexpr const char *kDossierBeaconPrefix = "GM:DOSSIER2:";
constexpr size_t kDossierBeaconPrefixLen = sizeof("GM:DOSSIER2:") - 1;
constexpr const char *kLegacyDossierPrefix = "GM:DOSSIER:";
constexpr size_t kLegacyDossierPrefixLen = sizeof("GM:DOSSIER:") - 1;
constexpr const char *kPoiPrefix = "GM:POI:";
constexpr size_t kPoiPrefixLen = sizeof("GM:POI:") - 1;
constexpr const char *kPoi2Prefix = "GM:POI2:";
constexpr size_t kPoi2PrefixLen = sizeof("GM:POI2:") - 1;
constexpr const char *kAreaPrefix = "GM:POIA:";
constexpr size_t kAreaPrefixLen = sizeof("GM:POIA:") - 1;
constexpr const char *kPoiDelPrefix = "GM:POID:";
constexpr size_t kPoiDelPrefixLen = sizeof("GM:POID:") - 1;

struct LogMessage {
    uint32_t from = 0, to = 0, time = 0;
    uint8_t ch = 0;
    size_t _size = 0;
    uint8_t bytes[messagePayloadSize]{};
};
struct HorizonConfig {
    uint32_t dmsClearedAt = 0;
    bool walletEnabled = false;
    bool walletAcceptPayments = true;
    uint8_t generalCh = 0;
    static HorizonConfig &instance() { static HorizonConfig cfg; return cfg; }
};

struct HorizonSound {
    enum Tone { DIRECT, MESSAGE };
    std::vector<Tone> played;
    static HorizonSound &instance() { static HorizonSound sound; return sound; }
    void play(Tone tone) { played.push_back(tone); }
};
struct HorizonUI {
    int messages = 0, toasts = 0;
    uint32_t from = 0, to = 0, time = 0;
    uint8_t channel = 0;
    std::string text;
    void onMessage(uint32_t f, uint32_t t, uint8_t ch, const char *s, uint32_t ts)
    {
        ++messages; from = f; to = t; channel = ch; text = s; time = ts;
    }
    template <typename... Args> void toast(const char *, Args...) { ++toasts; }
    static void fmtDate(uint32_t, char *dst, size_t cap) { std::snprintf(dst, cap, "date"); }
    static void fmtTime(uint32_t, char *dst, size_t cap) { std::snprintf(dst, cap, "time"); }
};
struct SavedMessage {
    uint32_t from, to, timestamp;
    uint8_t channel, status;
    std::string text;
    bool unread, persist;
};
struct HorizonDossierInfo {
    std::string callsign;
    uint8_t rank = 0, group = 0;
    uint32_t timestamp = 0;
    std::string rankId, groupId;
    bool hasStableKeys = false;
};
struct FakeStore {
    bool lastRestored = false;
    std::vector<SavedMessage> messages;
    std::map<uint32_t, HorizonDossierInfo> dossiers;
    void addMessage(uint32_t from, uint32_t to, uint8_t ch, uint32_t ts, const char *text,
                    bool unread, uint8_t status, uint32_t request, bool persist)
    {
        assert(request == 0);
        messages.push_back({from, to, ts, ch, status, text, unread, persist});
    }
    void upsertDossierStable(uint32_t id, const char *callsign, const char *rankId, const char *groupId, uint32_t timestamp, bool restored) {
        lastRestored = restored;
        auto &d = dossiers[id];
        d.callsign = callsign;
        d.rankId = rankId;
        d.groupId = groupId;
        d.timestamp = timestamp;
        d.hasStableKeys = true;
    }
    const HorizonDossierInfo *findDossier(uint32_t id) const {
        auto it = dossiers.find(id);
        return it == dossiers.end() ? nullptr : &it->second;
    }
    void upsertDossier(uint32_t id, const char *callsign, uint8_t rank, uint8_t group, uint32_t timestamp) {
        auto &d = dossiers[id];
        d.callsign = callsign;
        d.rank = rank;
        d.group = group;
        d.timestamp = timestamp;
        d.rankId.clear();
        d.groupId.clear();
        d.hasStableKeys = false;
    }
};
struct NodePosition {
    bool known = false;
    int32_t latitude = 0, longitude = 0, altitude = 0;
    uint32_t satellites = 0, precision = 0;
};
struct StoredNode {
    NodePosition pos;
    int32_t rssi = 0;
    float snr = 0;
    int8_t hops = -1;
    uint32_t lastHeard = 0, battery = 0;
    float voltage = 0;
};
struct FakeNodes : IHzNodeWriter {
    std::map<uint32_t, StoredNode> entries;
    HzNodeWriteResult upsertNode(const HzRxNodeUpdate &, uint32_t, uint32_t, void *, BeforeEvict) override {
        return HzNodeWriteResult::Unavailable;
    }
    void updatePosition(const HzRxPosition &p) override {
        if (entries.count(p.node) && (p.latitude || p.longitude))
            entries[p.node].pos = {true, p.latitude, p.longitude, p.altitude, p.satellites, p.precision};
    }
    void updateMetrics(const HzRxDeviceMetrics &m) override {
        if (!entries.count(m.node)) return;
        if (m.hasBatteryLevel) entries[m.node].battery = m.batteryLevel;
        if (m.hasVoltage) entries[m.node].voltage = m.voltage;
    }
    void updateSignal(uint32_t id, int32_t rssi, float snr) override {
        if (entries.count(id)) { entries[id].rssi = rssi; entries[id].snr = snr; entries[id].hops = 0; }
    }
    void updateHops(uint32_t id, uint8_t hops) override { if (entries.count(id)) entries[id].hops = static_cast<int8_t>(hops); }
    void updateLastHeard(uint32_t id, uint32_t now) override { if (entries.count(id)) entries[id].lastHeard = now; }
    bool removeNode(uint32_t id) override { return entries.erase(id) != 0; }
};
struct FakeGroups {
    int calls = 0;
    bool observe(uint32_t, uint8_t, bool decoded) { ++calls; return decoded; }
};
struct FakeNodeDB {
    bool copyPublicKeyAuthoritative(uint32_t, meshtastic_NodeInfoLite_public_key_t &out) const {
        out.size = 32;
        for (size_t i = 0; i < 32; ++i) out.bytes[i] = static_cast<uint8_t>(i + 1);
        return true;
    }
    bool isVerifiedSignerForKey(uint32_t node, const uint8_t *key) const { return node == 42 && key[0] == 1; }
};
struct MeshtasticView {
    int basePackets = 0;
    FakeNodeDB fakeNodeDB;
    FakeNodeDB *nodeDB = &fakeNodeDB;
    void packetReceived(const meshtastic_MeshPacket &) { ++basePackets; }
};
class HorizonView : public MeshtasticView, public IHzRadioRx {
public:
    HorizonUI *ui = nullptr;
    FakeStore store;
    FakeNodes nodeStore;
    IHzNodeWriter *nodeWriter = &nodeStore;
    FakeGroups groupContacts;
    HzPendingTextAuth pendingTextAuth;
    uint32_t clockPositionNode=0;
    uint32_t ownNode = 7, now = kTimeSyncMinEpoch, curtime = 321;
    int battery = -1;
    bool radioBatteryValid = false;
    bool nodesDirty = false, msgsDirty = false, timeStale = false;
    int packetsNoted = 0, configsSynced = 0, persisted = 0, timeSets = 0;
    IHzRadioTx *radioTx = nullptr;
    bool radioConnected() const { return false; }
    uint8_t nodeHopLimit(uint32_t) const { return 1; }
    int announcements = 0, poi = 0, deletes = 0;
    bool notify = false;
    uint32_t eventFrom = 0, eventTo = 0;
    uint8_t eventCh = 0;
    uint32_t getActTime() const { return now; }
    HzNodeActivity nodeActivity() const {return {now, 900};}
    void setActTime(uint32_t t) { now = t; }
    void setManualTime(uint32_t t) { now = t; ++timeSets; }
    void persistTime() { ++persisted; }
    const char *displayName(uint32_t) const { return "peer"; }
    void syncGroupContacts() { ++configsSynced; }
    void notePacketTools(const meshtastic_MeshPacket &) { ++packetsNoted; }
    int walletAnnouncements = 0;
    void announceDossier(bool includeWallet) { ++announcements; if (includeWallet) ++walletAnnouncements; }
    void recordLiveContact(uint32_t, uint8_t, const HzDossierIdentity::Beacon &);
    void handleDossierBeacon(uint32_t from, uint8_t, const char *, bool canReply);
    void handlePoiBeacon(uint32_t from, uint32_t to, uint8_t ch, const char *, bool canNotify)
    { ++poi; eventFrom = from; eventTo = to; eventCh = ch; notify = canNotify; }
    void handlePoiDelete(uint32_t from, uint32_t to, uint8_t, const char *, bool canNotify)
    { ++deletes; eventFrom = from; eventTo = to; notify = canNotify; }
    bool consumedPrivate_ = false;
    void packetReceived(const meshtastic_MeshPacket &);
    void newMessage(uint32_t, uint32_t, uint8_t, const char *, uint32_t &, bool restore = false);
    void restoreMessage(const LogMessage &);
    void updatePosition(uint32_t, int32_t, int32_t, int32_t, uint32_t, uint32_t);
    void updateSignalStrength(uint32_t, int32_t, float);
    void updateHopsAway(uint32_t, uint8_t);
    void updateLastHeard(uint32_t);
    void onRadioText(HzRxText &) override;
    HzWallet::RecipientDirectory walletRecipients;
    uint32_t walletDiscoveryReplyAt = 0;
    bool handleContactDiscovery(const HzRxPrivatePayload &) { return false; }
    bool onRadioPrivatePayload(const HzRxPrivatePayload &) override;
    bool handleWalletPayload(const HzRxPrivatePayload &p) {
        return p.size == 4 && p.bytes[0] == 1;
    }
    unsigned admissions=0;
    uint8_t heardChannel=0xff;
    HzNodeWriteResult onRadioNode(const HzRxNodeUpdate &update) override {
        assert(update.onlyIfMissing && update.mode==HzNodeUpdateMode::NoUserSnapshot);
        ++admissions;
        heardChannel=update.channel;
        nodeStore.entries[update.node].lastHeard=getActTime();
        return HzNodeWriteResult::Inserted;
    }
    void onRadioNodeRemoved(uint32_t) override {}
    void onRadioPosition(const HzRxPosition &) override;
    void onRadioMetrics(const HzRxDeviceMetrics &) override;
    void onRadioSignal(uint32_t, int32_t, float) override;
    void onRadioHops(uint32_t, uint8_t) override;
    void onRadioHeard(uint32_t) override;
    bool handleTimeSync(const meshtastic_MeshPacket &);
    bool handleTimeSyncPayload(uint32_t, const uint8_t *, size_t);
};

// @ACTUAL_METHODS@

int main()
{
    {
        HorizonView recipient;
        uint8_t bytes[HzWallet::kPresenceWireSize]{};
        HzWallet::encodePresence(bytes, 22, true);
        auto &cfg = HorizonConfig::instance();
        uint8_t query[HzWallet::kKeyQuerySize]{};
        HzWallet::encodeKeyQuery(query, recipient.ownNode);
        auto &mail = HzWallet::keyAnnouncement();
        int calls = 0;
        auto publish = [&](uint8_t channel) { assert(channel == cfg.generalCh); ++calls; return true; };
        assert(recipient.onRadioPrivatePayload({99, UINT32_MAX, cfg.generalCh, query, sizeof(query), false}));
        mail.poll(1, publish);
        cfg.walletEnabled = true;
        assert(recipient.onRadioPrivatePayload({99, UINT32_MAX, uint8_t(cfg.generalCh+1), query, sizeof(query), false}));
        assert(recipient.onRadioPrivatePayload({recipient.ownNode, UINT32_MAX, cfg.generalCh, query, sizeof(query), false}));
        assert(!recipient.onRadioPrivatePayload({99, UINT32_MAX, cfg.generalCh, query, sizeof(query)-1, false}));
        HzWallet::encodeKeyQuery(query, 77);
        assert(!recipient.onRadioPrivatePayload({99, UINT32_MAX, cfg.generalCh, query, sizeof(query), false}));
        mail.poll(2, publish);
        assert(calls == 0);
        HzWallet::encodeKeyQuery(query, recipient.ownNode);
        for (int i=0; i<10000; ++i) {
            assert(recipient.onRadioPrivatePayload({99, UINT32_MAX, cfg.generalCh, query, sizeof(query), false}));
            mail.poll(3+i, publish);
        }
        assert(calls == 1 && !recipient.walletRecipients.contains(99, 22, millis()));
        mail.poll(60003, publish);
        assert(calls == 2);
        // A new request survives both a pending network reset and an expired
        // request on the same slot. Neither can bypass the NodeInfo floor.
        mail.request(cfg.generalCh);
        mail.poll(60004, publish);
        mail.forgetNetwork();
        mail.request(cfg.generalCh);
        mail.poll(60005, publish);
        assert(calls == 2);
        mail.poll(120003, publish);
        assert(calls == 3);
        mail.request(cfg.generalCh);
        mail.poll(120004, publish);
        mail.request(cfg.generalCh);
        mail.poll(205004, publish);
        assert(calls == 4);
        mail.request(cfg.generalCh);
        mail.forgetNetwork();
        mail.poll(300000, publish);
        assert(calls == 4);
        // A fresh request in the last millisecond of the prior window
        // survives until at least one rate-limited attempt is possible.
        mail.request(cfg.generalCh);
        auto fail = [](uint8_t) {return false;};
        mail.poll(310000, fail);
        mail.poll(390000, fail);
        mail.request(cfg.generalCh);
        mail.poll(394999, publish);
        assert(calls == 4);
        mail.poll(395000, publish);
        assert(calls == 5);
        assert(recipient.onRadioPrivatePayload({99, UINT32_MAX, cfg.generalCh, bytes, sizeof(bytes), false}));
        assert(recipient.walletRecipients.contains(99, 22, millis()) && recipient.walletDiscoveryReplyAt);
        assert(recipient.onRadioPrivatePayload({98, UINT32_MAX, uint8_t(cfg.generalCh + 1), bytes, sizeof(bytes), false}));
        assert(!recipient.walletRecipients.contains(98, 22, millis()));
        assert(!recipient.onRadioPrivatePayload({98, recipient.ownNode, cfg.generalCh, bytes, sizeof(bytes), true}));
        HzWallet::encodePresence(bytes, 0, false);
        assert(recipient.onRadioPrivatePayload({99, UINT32_MAX, cfg.generalCh, bytes, sizeof(bytes), false}));
        assert(!recipient.walletRecipients.contains(99, 22, millis()));
        cfg.walletEnabled = false;
    }

    constexpr uint32_t all = 0xFFFFFFFFu;
    HorizonView view;
    HorizonUI ui;
    view.ui = &ui;
    auto &sound = HorizonSound::instance();
    meshtastic_MeshPacket packet;
    packet.from = 42; packet.to = all; packet.channel = 3;
    packet.which_payload_variant = meshtastic_MeshPacket_decoded_tag;
    packet.decoded.portnum = meshtastic_PortNum_TEXT_MESSAGE_APP;

    // Реальный контроллер сначала вызывает packetReceived, затем newMessage.
    // Packet callback не должен повторно создавать текст/звук/историю.
    view.packetReceived(packet);
    assert(view.basePackets == 1 && view.packetsNoted == 1 && view.store.messages.empty());
    uint32_t timestamp = 0;
    view.newMessage(42, all, 3, "hello", timestamp);
    assert(timestamp == view.now && view.store.messages.size() == 1);
    const auto &first = view.store.messages.back();
    assert(first.from == 42 && first.to == all && first.channel == 3 && first.timestamp == view.now);
    assert(first.text == "hello" && first.status == kHzSendOk && first.unread && first.persist);
    assert(ui.messages == 1 && ui.text == "hello" && ui.time == timestamp);
    assert(sound.played.size() == 1 && sound.played.back() == HorizonSound::MESSAGE);
    assert(view.msgsDirty);

    // Нейтральное событие можно передать независимо от protobuf; его метка
    // тоже должна быть скорректирована и возвращена источнику.
    IHzRadioRx &rx = view;
    HzRxText dm{43, view.ownNode, 2, "personal", 1, false, {}};
    rx.onRadioText(dm);
    assert(dm.timestamp == view.now && view.store.messages.size() == 2);
    assert(sound.played.size() == 2 && sound.played.back() == HorizonSound::DIRECT);
    timestamp = view.now + 5;
    view.newMessage(view.ownNode, all, 0, "echo", timestamp);
    assert(timestamp == view.now + 5 && sound.played.size() == 2 && ui.messages == 3);
    timestamp = 12;
    view.newMessage(42, all, 0, nullptr, timestamp);
    assert(timestamp == 12 && view.store.messages.size() == 3 && ui.messages == 3);

    {
        HorizonView cold;
        cold.now = 0;
        cold.timeStale = true;
        auto invalid=packet;
        invalid.rx_time=UINT32_MAX;
        cold.packetReceived(invalid);
        assert(!cold.now && !cold.persisted);
        uint32_t when = 1800000000;
        const char *beacon = "GM:DOSSIER2:rank.1:group.hermes.2:1800000000:Old";
        cold.newMessage(42, all, 1, beacon, when, true);
        assert(cold.store.findDossier(42) && cold.store.lastRestored && !cold.admissions);
        HorizonView first;
        first.newMessage(42, all, 3, beacon, when, false);
        assert(first.admissions==1 && first.heardChannel==3 && first.nodeStore.entries.count(42));
        first.newMessage(42, all, 3, "GM:DOSSIER2:rank.1:bad/name:1800000000:X", when, false);
        first.newMessage(UINT32_MAX, all, 3, beacon, when, false);
        assert(first.admissions==1);
        assert(!cold.now && cold.timeStale && !cold.persisted && !cold.announcements);
        cold.newMessage(42, all, 1, "GM:DOSSIER2:rank.1:group.hermes.2:4294967295:Old", when, false);
        assert(!cold.now && !cold.persisted);
        cold.nodeStore.entries[42]={};
        cold.newMessage(42, all, 1, beacon, when, false);
        assert(cold.nodeStore.entries[42].lastHeard==1800000000);
        assert(cold.now == 1800000000 && !cold.timeStale && cold.persisted == 1);
    }
    // Stable-key service frames are consumed on broadcast and DM; replay is silent.
    timestamp = 44;
    view.newMessage(42, all, 1, "GM:DOSSIER2:rank.1:group.hermes.2:0:A", timestamp);
    assert(view.store.findDossier(42) && view.store.findDossier(42)->callsign == "A" &&
           view.store.findDossier(42)->rankId == "rank.1" &&
           view.store.findDossier(42)->groupId == "group.hermes.2" &&
           view.announcements == 1 && timestamp == 44);
    view.newMessage(42, all, 1, "GM:DOSSIER2:rank.3:group.hermes.9:0:Replay", timestamp, true);
    assert(view.store.lastRestored && view.store.findDossier(42)->callsign == "Replay" && view.store.findDossier(42)->rankId == "rank.3" &&
           view.announcements == 1 && sound.played.size() == 2);
    // Unknown but syntactically valid IDs are preserved, not remapped to rank/group zero.
    view.newMessage(43, all, 1, "GM:DOSSIER2:rank.future:group.horizon.2:0:OtherProfile", timestamp);
    view.newMessage(44, all, 1, "GM:DOSSIER2:rank.1:bad/key:0:invalid", timestamp);
    view.newMessage(0, all, 1, "GM:DOSSIER2:rank.1:group.hermes.2:0:invalid", timestamp);
    view.newMessage(view.ownNode, all, 1, "GM:DOSSIER2:rank.1:group.hermes.2:0:self", timestamp);
    view.newMessage(45, all, 1, "GM:DOSSIER:1:2:0:retired", timestamp);
    assert(view.store.dossiers.size() == 2 && view.announcements == 2);
    assert(view.store.findDossier(43)->rankId == "rank.future" &&
           view.store.findDossier(43)->groupId == "group.horizon.2");
    view.newMessage(42, view.ownNode, 1, "GM:DOSSIER2:rank.1:group.hermes.2:0:A", timestamp);
    assert(view.announcements == 3 && view.walletAnnouncements == 2);
    assert(view.store.dossiers.size() == 2 && view.store.messages.size() == 3 &&
           sound.played.size() == 2 && sound.played.back() == HorizonSound::DIRECT);
    view.newMessage(42, all, 4, "GM:POI:x", timestamp);
    assert(view.poi == 1 && view.notify && view.eventFrom == 42 && view.eventTo == all && view.eventCh == 4);
    view.newMessage(42, view.ownNode, 4, "GM:POI2:x", timestamp, true);
    assert(view.poi == 2 && !view.notify && view.eventTo == view.ownNode);
    view.newMessage(42, all, 4, "GM:POID:x", timestamp);
    assert(view.deletes == 1 && view.notify && view.store.messages.size() == 3);
    view.newMessage(42, all, 4, "GM:POID:x", timestamp, true);
    assert(view.deletes == 2 && !view.notify && view.store.messages.size() == 3);

    // История: старые лички отсекаются, общий канал восстанавливается тихо.
    LogMessage log; log.from = 42; log.to = view.ownNode; log.ch = 1; log.time = 100;
    std::memcpy(log.bytes, "old", 3); log._size = 3;
    HorizonConfig::instance().dmsClearedAt = 100;
    view.restoreMessage(log);
    assert(view.store.messages.size() == 3);
    log.to = all;
    view.restoreMessage(log);
    assert(view.store.messages.size() == 4 && view.store.messages.back().text == "old");
    assert(!view.store.messages.back().unread && !view.store.messages.back().persist && ui.messages == 3);
    log.to = view.ownNode; log.time = 101;
    view.restoreMessage(log);
    assert(view.store.messages.size() == 5 && !view.store.messages.back().unread && ui.messages == 3);
    std::memset(log.bytes, 'z', sizeof(log.bytes)); log._size = sizeof(log.bytes) + 7;
    log.to = all;
    view.restoreMessage(log);
    assert(view.store.messages.back().text.size() == messagePayloadSize);
    assert(sound.played.size() == 2);

    // Существующий GMT1: корректная нагрузка обрабатывается один раз,
    // не попадает в чат и не проходит в базовый packetReceived.
    packet.decoded.portnum = meshtastic_PortNum_PRIVATE_APP;
    packet.decoded.payload.size = HzTimeSync::kSize;
    HzTimeSync::encode(kTimeSyncMinEpoch + 500, packet.decoded.payload.bytes);
    const auto before = view.store.messages.size();
    view.packetReceived(packet);
    assert(view.consumedPrivate_);
    assert(view.timeSets == 1 && view.now == kTimeSyncMinEpoch + 500 && view.basePackets == 1);
    assert(view.packetsNoted == 2 && view.store.messages.size() == before && ui.toasts == 1);
    packet.decoded.payload.bytes[0] = 'X';
    view.packetReceived(packet);
    assert(!view.consumedPrivate_);
    assert(view.timeSets == 1 && view.basePackets == 2 && view.packetsNoted == 3);
    packet.which_payload_variant = meshtastic_MeshPacket_encrypted_tag;
    view.packetReceived(packet);
    assert(view.timeSets == 1 && view.basePackets == 3 && view.packetsNoted == 4);
    HzRxPrivatePayload nullData{42, all, 1, nullptr, 8};
    assert(!rx.onRadioPrivatePayload(nullData) && view.timeSets == 1);

    // Wallet PRIVATE_APP is accepted only with the profile switch and a
    // PKI decrypt key matches the sender identity verified by NodeDB.
    HorizonConfig::instance().walletEnabled = true;
    packet.which_payload_variant = meshtastic_MeshPacket_decoded_tag;
    packet.decoded.portnum = meshtastic_PortNum_PRIVATE_APP;
    packet.from = 42; packet.to = view.ownNode;
    packet.pki_encrypted = true; packet.xeddsa_signed = false;
    packet.public_key.size = 32; packet.public_key.bytes[0] = 1;
    packet.decoded.payload.size = 4;
    packet.decoded.payload.bytes[0] = 1; packet.decoded.payload.bytes[1] = 2;
    packet.decoded.payload.bytes[2] = 3; packet.decoded.payload.bytes[3] = 4;
#ifdef HORIZON_ENABLE_MESHTASTIC_AUTH_CONTEXT
    assert(view.handleTimeSync(packet));
    packet.public_key.bytes[0] = 2;
    assert(!view.handleTimeSync(packet));
    packet.public_key.bytes[0] = 1;
    packet.pki_encrypted = false;
    assert(!view.handleTimeSync(packet));
#else
    assert(!view.handleTimeSync(packet)); // no verified auth context => fail closed
#endif
    packet.pki_encrypted = true;
    HorizonConfig::instance().walletEnabled = false;
    assert(!view.handleTimeSync(packet));
    HorizonConfig::instance().walletEnabled = true;

    // Метки узлов, координаты, RSSI и число хопов передаются по нейтральным
    // событиям, но текущий NodeStore по-прежнему владеет данными.
    view.nodeStore.entries[42] = StoredNode{};
    view.updatePosition(42, 123, -456, 78, 9, 10);
    auto &n = view.nodeStore.entries.at(42);
    assert(n.pos.known && n.pos.latitude == 123 && n.pos.longitude == -456 && n.pos.altitude == 78 &&
           n.pos.satellites == 9 && n.pos.precision == 10);
    rx.onRadioPosition({42, 124, -457, -1, 3, 5});
    assert(n.pos.latitude == 124 && n.pos.altitude == -1);
    meshtastic_DeviceMetrics metrics;
    metrics.has_battery_level = true; metrics.battery_level = 47;
    metrics.has_voltage = true; metrics.voltage = 3.8f;
    GmMeshtasticRx::deviceMetrics(rx, 42, metrics);
    assert(n.battery == 47 && n.voltage == 3.8f && view.battery == -1);
    view.nodeStore.entries[view.ownNode] = StoredNode{};
    metrics.battery_level = 0;
    GmMeshtasticRx::deviceMetrics(rx, view.ownNode, metrics);
    assert(view.battery == 0 && view.nodeStore.entries.at(view.ownNode).battery == 0);
    metrics.battery_level = 101;
    GmMeshtasticRx::deviceMetrics(rx, view.ownNode, metrics);
    assert(view.battery == 0 && !view.radioBatteryValid); // retain the last value but hide a stale estimate
    metrics.battery_level = 47;
    GmMeshtasticRx::deviceMetrics(rx, view.ownNode, metrics);
    assert(view.battery == 47 && view.radioBatteryValid);
    metrics.has_battery_level = false;
    metrics.battery_level = 101; // scalar packet-link adapter marks this as no SOC
    metrics.has_voltage = false; metrics.voltage = 0;
    GmMeshtasticRx::deviceMetrics(rx, view.ownNode, metrics);
    assert(view.battery == 47 && !view.radioBatteryValid);
    view.nodesDirty = false;
    view.updateSignalStrength(42, -91, -8.5f);
    assert(view.nodesDirty && n.rssi == -91 && n.snr == -8.5f && n.hops == 0);
    view.nodesDirty = false;
    view.updateHopsAway(42, 3);
    assert(view.nodesDirty && n.hops == 3);
    view.nodesDirty = false;
    view.updateLastHeard(42);
    assert(view.nodesDirty && n.lastHeard == view.now);
    view.now = 0; view.curtime = 777;
    rx.onRadioHeard(42);
    assert(n.lastHeard == 777);
    view.updateSignalStrength(999, -30, 1.0f);
    view.updatePosition(999, 1, 1, 0, 0, 0);
    view.updateLastHeard(999);
    assert(view.nodeStore.entries.count(999) == 0);
}
