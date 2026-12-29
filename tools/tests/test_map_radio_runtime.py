"""Run the actual map sender/receiver methods with a simulated radio and FS."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/build/tests"))
from test_persisted_files_runtime import FS_STUB  # noqa: E402

SOURCE = (ROOT / "src/horizon/HorizonView.cpp").read_text(encoding="utf-8")


def function(name):
    start = SOURCE.index(name + "(")
    start = SOURCE.rfind("\n", 0, start) + 1
    return SOURCE[start:SOURCE.index("\n}\n", start) + 3]


PRELUDE = r'''#include "PortduinoFS.h"
// On device Arduino.h can be included before the map API (e.g. tftSetup.cpp).
#define bit(b) (1UL << (b))
#include "horizon/HorizonMap.h"
#include "horizon/HzDossierBeaconGate.h"
#include "horizon/HzContactDiscovery.h"
#include "horizon/HzWalletKeyExchange.h"
#include "horizon/HorizonFileParsing.h"
#include "horizon/IHzRadioTx.h"
#include "horizon/HorizonMeshtasticRx.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#define ILOG_INFO(...) ((void)0)
#define ILOG_ERROR(...) ((void)0)
fs::FS PortduinoFS;
uint32_t clockMs = 1;
uint32_t millis() { return clockMs; }
constexpr const char *kDossierBeaconPrefix = "GM:DOSSIER2:";
constexpr size_t kDossierBeaconPrefixLen = sizeof("GM:DOSSIER2:") - 1;
constexpr const char *kLegacyDossierPrefix = "GM:DOSSIER:";
constexpr size_t kLegacyDossierPrefixLen = sizeof("GM:DOSSIER:") - 1;
constexpr uint8_t kHzSendOk = 0;
constexpr const char *kPoiPrefix = "GM:POI:";
constexpr size_t kPoiPrefixLen = sizeof("GM:POI:") - 1;
constexpr const char *kPoi2Prefix = "GM:POI2:";
constexpr size_t kPoi2PrefixLen = sizeof("GM:POI2:") - 1;
constexpr const char *kAreaPrefix = "GM:POIA:";
constexpr size_t kAreaPrefixLen = sizeof("GM:POIA:") - 1;
constexpr const char *kPoiDelPrefix = "GM:POID:";
constexpr size_t kPoiDelPrefixLen = sizeof("GM:POID:") - 1;
constexpr size_t kPoiChunkMax = 96;
constexpr uint8_t kPoiTotalMax = 8;
constexpr size_t kPoiRxMax = 4;
constexpr uint32_t kPoiRxTimeoutMs = 120000;
namespace HorizonStrings {
    constexpr uint8_t kRankOfficer = 2;
    constexpr uint8_t kRankCount = 4;
}
struct HorizonConfig {
    static constexpr uint8_t kPermAnnouncements = 1u << 0;
    static constexpr uint8_t kPermPoiCreateGlobal = 1u << 1;
    static constexpr uint8_t kPermPoiEditAny = 1u << 2;
    static constexpr uint8_t kPermPoiDeleteAny = 1u << 3;
    uint8_t rank = 3, generalCh = 0;
    uint8_t rankPermissions[4] = {0, 0, 3, 15};
    uint32_t meshNode = 0;
    uint16_t poiSeq = 0;
    bool hasRankPermission(uint8_t index, uint8_t permission) const {
        return index < 4 && (rankPermissions[index] & permission) == permission;
    }
    static HorizonConfig &instance() { static HorizonConfig cfg; return cfg; }
    bool writable = true;
    bool save() { return writable; }
};
struct HorizonDossierInfo { uint8_t rank = 0; bool hasStableKeys=true; std::string rankId="master"; };
namespace HzWallet {
struct Pressure { bool busy=false; bool defer(uint32_t) const {return busy;} };
Pressure &queuePressure(){static Pressure p;return p;}
}
namespace HorizonProfileRuntime {
uint8_t permissionRankForKey(const std::string &key){return key=="master" ? 3 : UINT8_MAX;}
uint8_t characterPermissionRank() { return HorizonConfig::instance().rank; }
}
constexpr int c_max_channels = 8;
enum { meshtastic_Channel_Role_DISABLED, meshtastic_Channel_Role_PRIMARY, meshtastic_Channel_Role_SECONDARY };
struct meshtastic_Channel {
    int index=0, role=meshtastic_Channel_Role_PRIMARY;
    bool has_settings=true;
    struct {
        unsigned id=0;
        char name[12]{};
        struct { size_t size=0; uint8_t bytes[32]{}; } psk;
    } settings;
};
struct HorizonChannelInfo {
    bool known=false, disabled=false, primary=false, hasKey=false;
    size_t pskLen=0;
    char name[12]{};
};
struct FakeStore {
    HorizonChannelInfo channels[c_max_channels];
    int messages = 0;
    uint32_t master=0, secondMaster=0;
    HorizonDossierInfo dossier;
    const HorizonDossierInfo *findDossier(uint32_t node) const {return (node==master || (secondMaster && node==secondMaster)) ? &dossier : nullptr;}
    void addMessage(uint32_t, uint32_t, uint8_t, uint32_t, const char *, bool, uint8_t, uint32_t, bool) { ++messages; }
};
struct FakeUI {
    int messages = 0, points = 0, changes = 0;
    unsigned partial=0;
    void toast(const char *s) {if (!strcmp(s,"Сверка точек не завершена")) ++partial;}
    void mapOnNetUpdate() { ++changes; }
    void onMapPoint(const char *, const char *) { ++points; }
    void onMessage(uint32_t, uint32_t, uint8_t, const char *, uint32_t) { ++messages; }
};
struct HorizonSound {
    enum Tone { DIRECT, MESSAGE };
    int plays = 0;
    static HorizonSound &instance() { static HorizonSound sound; return sound; }
    void play(Tone) { ++plays; }
};
class HorizonView : public IHzRadioRx {
public:
    uint32_t ownNode = 0;
    GmMapStore mapStore;
    FakeStore store;
    FakeUI *ui = nullptr;
    bool msgsDirty = false;
    uint32_t getActTime() const { return 1704067200; }
    int dossierBeacons = 0;
    uint32_t lastDossierFrom = 0;
    bool lastDossierCanReply = false;
    void handleDossierBeacon(uint32_t from, uint8_t, const char *, bool canReply) {
        ++dossierBeacons; lastDossierFrom = from; lastDossierCanReply = canReply;
    }
    void newMessage(uint32_t, uint32_t, uint8_t, const char *, uint32_t &, bool restore = false);
    void onRadioText(HzRxText &) override;
    bool onRadioPrivatePayload(const HzRxPrivatePayload &) override { return false; }
    HzNodeWriteResult onRadioNode(const HzRxNodeUpdate &) override { return HzNodeWriteResult::Unavailable; }
    void onRadioNodeRemoved(uint32_t) override {}
    void onRadioPosition(const HzRxPosition &) override {}
    void onRadioMetrics(const HzRxDeviceMetrics &) override {}
    void onRadioSignal(uint32_t, int32_t, float) override {}
    void onRadioHops(uint32_t, uint8_t) override {}
    void onRadioHeard(uint32_t) override {}
    bool connected = true;
    bool rejectBroadcast = false;
    int rejectAfter = -1;
    std::vector<std::string> sent;
    GmPoiRefresh poiRefresh;
    unsigned announcements = 0;
    void announceDossier(bool wallet) {assert(!wallet); ++announcements;}
    struct { void clear() {} } walletRecipients;
    void cancelNetworkProbe() {}
    void cancelRadioTools() {}
    void discardRadioCaches(bool networkChanged = true);
    uint32_t walletDiscoveryReplyAt=0, lastWalletDiscoveryMs=0;
    bool walletDiscoveryRequested=false, advertisedWallet=false;
    HzContactDiscovery contactDiscovery;
    HzDossierBeaconGate walletPresenceGate;
    meshtastic_Channel radioCh[c_max_channels];
    bool radioChKnown[c_max_channels]{true}, channelsDirty=false;
    void syncGroupContacts() {}
    void updateChannelConfig(const meshtastic_Channel &);
    bool mapRequestRefresh();
    bool mapCanPublish() const;
    bool mapPublishChanges();
    bool mapCommitLocal(GmPoi &,bool);
    bool mapDeletePoint(const char *);
    bool mapSendDelete(const char *, uint8_t);
    bool mapSendDeleteDm(const char *,uint32_t){return false;}
    uint32_t mapScope(uint8_t) const;
    bool mapTxReady(uint8_t) const;
    bool mapChannelReady(uint8_t) const;
    bool mapPeerCan(uint32_t,uint8_t) const;
    void mapSyncControl(uint32_t,uint8_t,const char *);
    bool gotLoRa=false;
    struct { bool tx_enabled=true; unsigned region=1; } lora;
    void mapRefreshTick(uint32_t);
    void mapQueueRefresh(uint8_t, uint32_t, uint32_t=0xffffff, bool=false);
    struct GmPoiRx {
        uint32_t from = 0;
        bool refresh = false;
        char id[28] = "";
        uint8_t total = 0, got = 0;
        uint32_t t0 = 0;
        uint8_t ch = 0;
        bool direct = false;
        GmPoi head;
        bool have[8] = {false};
        std::string chunks[8];
    };
    std::vector<GmPoiRx> poiRx_;
    bool radioConnected() const { return connected; }
    HzTxResult sendChannelRaw(uint8_t, const char *text) {
        if (rejectBroadcast || (rejectAfter >= 0 && sent.size() >= static_cast<size_t>(rejectAfter)))
            return HzTxResult::Rejected;
        sent.emplace_back(text);
        return HzTxResult::Unknown;
    }
    bool mapSendDmRaw(uint32_t, uint8_t, const char *text) { sent.emplace_back(text); return connected; }
    bool mapAllocId(char *, size_t);
    bool mapSendPoint(const GmPoi &, uint32_t to = 0xffffffffu, uint8_t *refreshPart = nullptr);
    void purgePoiRx(uint32_t);
    void handlePoiBeacon(uint32_t, uint32_t, uint8_t, const char *, bool);
    void handlePoiDelete(uint32_t, uint32_t, uint8_t, const char *, bool);
};
'''

MAIN = r'''
int main() {
    // Only the stable-key dossier envelope is accepted on broadcast and DM.
    // The retired numeric envelope is silently discarded.
    HorizonView dossierRx; dossierRx.ownNode = 99;
    FakeUI dossierUi; dossierRx.ui = &dossierUi;
    uint32_t dossierTime = 1704067200;
    const char *stableFrame = "GM:DOSSIER2:rank.1:group.hermes.3:1704067200:Callsign";
    auto deliverDossier = [&](uint32_t to, const char *text, bool restored = false) {
        HzRxText event{42, to, 1, text, dossierTime, restored, {}};
        dossierRx.onRadioText(event);
    };
    deliverDossier(0xFFFFFFFFu, stableFrame);
    assert(dossierRx.dossierBeacons == 1 && dossierRx.lastDossierFrom == 42);
    assert(dossierRx.lastDossierCanReply && dossierRx.store.messages == 0);
    deliverDossier(99, stableFrame);
    assert(dossierRx.dossierBeacons == 2 && dossierRx.lastDossierCanReply);
    assert(dossierRx.store.messages == 0 && dossierUi.messages == 0);
    deliverDossier(99, "GM:DOSSIER:1:3:Callsign");
    assert(dossierRx.dossierBeacons == 2 && dossierRx.store.messages == 0);
    assert(dossierUi.messages == 0 && HorizonSound::instance().plays == 0);
    deliverDossier(0xFFFFFFFFu, stableFrame, true);
    assert(dossierRx.dossierBeacons == 3 && !dossierRx.lastDossierCanReply);

    HorizonView tx; tx.ownNode = 42;
    char candidate[24] = "stale";
    HorizonConfig::instance().writable = false;
    assert(!tx.mapAllocId(candidate, sizeof(candidate)) && !candidate[0]);
    HorizonConfig::instance().writable = true;
    assert(tx.mapAllocId(candidate, sizeof(candidate)) && candidate[0]);
    GmPoi p; strcpy(p.id, "42-7"); p.type = 1; p.tab = 77; p.name = "Roof";
    p.sender = "Sender"; p.x = 200; p.y = 300; p.ch = 0; p.comment = std::string(150, 'x');
    tx.rejectBroadcast = true;
    assert(!tx.mapSendPoint(p) && tx.sent.empty());
    tx.rejectBroadcast = false;
    tx.rejectAfter = 1; // первая часть уже в очереди, вторая отклонена
    assert(!tx.mapSendPoint(p) && tx.sent.size() == 1);
    tx.sent.clear(); tx.rejectAfter = -1;
    const uint8_t savedRank = HorizonConfig::instance().rank;
    HorizonConfig::instance().rank = 0;
    GmPoi denied = p;
    denied.ch = HorizonConfig::instance().generalCh;
    assert(!tx.mapSendPoint(denied) && tx.sent.empty()); // no create permission on the common channel
    HorizonConfig::instance().rank = savedRank;
    assert(tx.mapSendPoint(p));
    assert(tx.sent.size() == 2);
    for (auto &part : tx.sent) assert(part.size() <= 220 && part.rfind("GM:POI2:", 0) == 0);
    HorizonView rx; rx.ownNode = 99;
    FakeUI rxUi; rx.ui = &rxUi;
    uint32_t time = 0;
    // The same source ID can arrive simultaneously over broadcast and DM.
    // Exercise the real callback -> neutral event -> real POI handler path.
    rx.newMessage(42, 0xffffffffu, 0, tx.sent[0].c_str(), time);
    rx.newMessage(42, 99, 1, tx.sent[0].c_str(), time);
    assert(rx.poiRx_.size() == 2 && rx.poiRx_[0].got == 1 && rx.poiRx_[1].got == 1);
    rx.newMessage(42, 99, 1, tx.sent[1].c_str(), time);
    rx.newMessage(42, 0xffffffffu, 0, tx.sent[1].c_str(), time);
    assert(rx.poiRx_.empty() && rxUi.points == 2 && rxUi.changes == 2);
    assert(rx.store.messages == 0 && rxUi.messages == 0 && HorizonSound::instance().plays == 0);
    const GmPoi *shared = rx.mapStore.find("42-7");
    const GmPoi *copy = rx.mapStore.findBySource("42-7");
    assert(shared && copy && shared->shared && !copy->shared);
    assert(shared->tab == 77 && copy->tab == 77 && shared->comment == p.comment && copy->comment == p.comment);
    std::string copyId = copy->id;
    rx.newMessage(42, 99, 1, "GM:POID:42-7|42|0", time); // DM cannot remove broadcast or copy
    assert(rx.mapStore.find("42-7") && rx.mapStore.find(copyId.c_str()) && rxUi.changes == 2);
    rx.newMessage(43, 0xffffffffu, 0, "GM:POID:42-7|43|0", time); // rank 0 cannot delete another node's shared point
    assert(rx.mapStore.find("42-7") && rxUi.changes == 2);
    rx.newMessage(43, 0xffffffffu, 0, "GM:POID:42-7|43|3", time);
    assert(rx.mapStore.find("42-7")); // a rank in the packet alone is insufficient
    rx.store.master=43;
    HorizonConfig::instance().rankPermissions[3]=HorizonConfig::kPermPoiEditAny;
    rx.newMessage(43, 0xffffffffu, 0, "GM:POID:42-7|43|3", time);
    assert(rx.mapStore.find("42-7")); // edit permission is independent of deletion
    HorizonConfig::instance().rankPermissions[3]=15;
    rx.newMessage(43, 0xffffffffu, 0, "GM:POID:42-7|43|3", time); // known rank has delete-any permission
    assert(!rx.mapStore.find("42-7") && rx.mapStore.find(copyId.c_str()) && rxUi.changes == 3);
    assert(rx.store.messages == 0 && rxUi.messages == 0 && HorizonSound::instance().plays == 0);
    assert(rx.mapStore.removeEverywhere(copyId.c_str()));
    assert(rx.mapStore.directDismissed("42-7"));
    for (auto &part : tx.sent) rx.handlePoiBeacon(42, 99, 1, part.c_str(), false);
    assert(!rx.mapStore.findBySource("42-7"));

    // Mixing chunks from different tabs/headers or a conflicting duplicate is rejected.
    HorizonView mixed; mixed.ownNode = 123;
    mixed.handlePoiBeacon(42, 0xffffffffu, 0, tx.sent[0].c_str(), false);
    std::string conflict = tx.sent[1];
    auto pos = conflict.find("|77|"); assert(pos != std::string::npos); conflict.replace(pos, 4, "|3|");
    mixed.handlePoiBeacon(42, 0xffffffffu, 0, conflict.c_str(), false);
    assert(!mixed.mapStore.find("42-7") && mixed.poiRx_[0].got == 1);
    mixed.handlePoiBeacon(42, 0xffffffffu, 0, tx.sent[1].c_str(), false);
    assert(mixed.mapStore.find("42-7")->tab == 77);
    mixed.handlePoiBeacon(42, 0xffffffffu, 0, "GM:POI2:42-9|1|1|0|X|0|0|A|0|C", false);
    mixed.handlePoiBeacon(42, 0xffffffffu, 1, "GM:POI2:42-9|1|1|0|X|4294967296|0|A|7|C", false);
    assert(!mixed.mapStore.find("42-9"));
    mixed.handlePoiBeacon(42, 0xffffffffu, 1, "GM:POI2:42-8|1|1|0|X|0|0|A|200|C", false);
    assert(mixed.mapStore.find("42-8")->tab == 200); // absent tab remains persisted
    // No uint32 wrapping, signs, whitespace or garbage in delete authorization.
    mixed.handlePoiDelete(42, 0xffffffffu, 0, "GM:POID:42-8|4294967338|0", false);
    mixed.handlePoiDelete(42, 0xffffffffu, 0, "GM:POID:42-8|+42|0", false);
    mixed.handlePoiDelete(42, 0xffffffffu, 0, "GM:POID:42-8|42|3\rforged", false);
    assert(mixed.mapStore.find("42-8"));
    mixed.handlePoiDelete(42, 0xffffffffu, 0, "GM:POID:42-8|42|3\\r\\n", false);
    assert(mixed.mapStore.find("42-8")); // self-claimed rank is never authority

    {
        HorizonView receiver; receiver.ownNode = 123;
        GmPoi zone = p; zone.tab = 0; zone.x = 10; zone.y = 10;
        const char *vertices = "400,10;500,100;400,300;250,200;10,300";
        assert(zone.area.parse(vertices, vertices+strlen(vertices), zone.x, zone.y));
        tx.sent.clear();
        assert(tx.mapSendPoint(zone) && tx.sent.size() >= 2);
        for (auto &part : tx.sent) {
            assert(part.size() <= 220 && part.rfind("GM:POIA:", 0) == 0);
            receiver.newMessage(42, 0xffffffffu, 0, part.c_str(), time);
        }
        auto stored = receiver.mapStore.find(zone.id);
        assert(stored && stored->area == zone.area && stored->tab == 0 && stored->comment == zone.comment);
        receiver.handlePoiBeacon(42, 0xffffffffu, 0, "GM:POIA:42-9|1|1|0|X|0|0|A|3|1001,1;0,7|Bad", false);
        receiver.handlePoiBeacon(42, 0xffffffffu, 0, "GM:POIA:42-9|1|1|0|X|0|0|A|3|0,0;0,1|Bad", false);
        receiver.handlePoiBeacon(42, 0xffffffffu, 0, "GM:POIA:42-9|2|1|0|X|0|0|A|3|10,1;4,4|A", false);
        receiver.handlePoiBeacon(42, 0xffffffffu, 0, "GM:POIA:42-9|2|2|0|X|0|0|A|3|20,1;4,4|B", false);
        assert(!receiver.mapStore.find("42-9"));
    }
    tx.sent.clear(); p.tab = 0; p.comment = "old";
    assert(tx.mapSendPoint(p));
    assert(tx.sent.size() == 1 && tx.sent[0].rfind("GM:POI:", 0) == 0);
    HorizonView old; old.ownNode = 123;
    old.handlePoiBeacon(42, 0xffffffffu, 1, tx.sent[0].c_str(), false);
    assert(old.mapStore.find("42-7") && old.mapStore.find("42-7")->tab == 0);
    {
        HorizonView author, editor, late;
        author.ownNode=42; editor.ownNode=43; late.ownNode=60;
        GmPoi point=p;
        point.name="Base"; point.comment=std::string(150,'a');
        assert(author.mapStore.addMy(point));
        editor.mapStore.upsertNet(point);
        auto changed=point; changed.name="Revised"; changed.sender="Other";
        assert(editor.mapSendPoint(changed) && editor.sent.size()==2);
        auto apply=[&](uint8_t ch, bool live, uint32_t to=0xffffffffu) {
            for(auto &msg:editor.sent) author.handlePoiBeacon(43,to,ch,msg.c_str(),live);
        };
        apply(0,true); // no dossier
        author.store.master=43;
        author.store.dossier.rankId="unknown";
        apply(0,true);
        author.store.dossier.rankId="master";
        apply(1,true); apply(0,false); apply(0,true,42);
        assert(author.mapStore.find(point.id)->name=="Base" && author.poiRx_.empty());
        apply(0,true);
        assert(author.mapStore.find(point.id)->name=="Revised");
        assert(author.mapStore.find(point.id)->sender=="Sender" && author.mapStore.net().empty());
        author.mapStore.findMut(point.id)->shared=false;
        apply(0,true);
        assert(!author.mapStore.find(point.id)->shared);
        author.mapStore.findMut(point.id)->shared=true;
        // Only explicit live requests. A cached public point can be served with its original ID.
        editor.sent.clear();
        GmPoi secret=point; strcpy(secret.id,"43-2"); secret.shared=false;
        assert(editor.mapStore.addMy(secret));
        secret.shared=true; strcpy(secret.id,"43-3");secret.dmPeer=60;
        assert(editor.mapStore.addMy(secret));
        strcpy(secret.id,"43-4");secret.dmPeer=0;secret.ch=1;
        assert(editor.mapStore.addMy(secret));
        assert(late.mapRequestRefresh() && !late.mapRequestRefresh() && late.sent.size()==1);
        const char *request=late.sent[0].c_str();
        auto before=editor.announcements;
        editor.handlePoiBeacon(42,0xffffffffu,0,request,true);
        assert(editor.poiRefresh.pending.empty() && editor.announcements==before);
        editor.handlePoiBeacon(60,0xffffffffu,0,request,false);
        editor.handlePoiBeacon(60,0xffffffffu,1,request,true);
        editor.handlePoiBeacon(60,43,0,request,true);
        assert(editor.poiRefresh.pending.empty());
        editor.handlePoiBeacon(60,0xffffffffu,0,request,true);
        assert(editor.poiRefresh.pending.size()==1 && editor.announcements==before+1);
        HzWallet::queuePressure().busy=true;
        editor.mapRefreshTick(clockMs+=6000);
        assert(editor.sent.empty());
        HzWallet::queuePressure().busy=false;
        editor.mapRefreshTick(clockMs+=2000);
        editor.mapRefreshTick(clockMs);
        assert(editor.sent.size()==1);
        editor.mapRefreshTick(clockMs+=2000);
        assert(editor.poiRefresh.pending.empty() && editor.sent.size()==2);
        late.store.master=43;
        for(auto &msg:editor.sent) {
            assert(msg.find("~42-7|")!=std::string::npos);
            late.handlePoiBeacon(43,0xffffffffu,0,msg.c_str(),true);
            author.handlePoiBeacon(43,0xffffffffu,0,msg.c_str(),true);
        }
        assert(late.mapStore.net().size()==1 && late.mapStore.find(point.id)->sameContent(point));
        assert(author.mapStore.find(point.id)->name=="Revised");
        editor.handlePoiBeacon(60,0xffffffffu,0,request,true);
        assert(editor.poiRefresh.pending.empty());
    }
    {
        // Full map, eight fragments per point, around millis() rollover.
        // The refresh must stop when drained, even with duplicate requests.
        clockMs=UINT32_MAX-20000;
        HorizonView owner, guest;
        owner.ownNode=7; guest.ownNode=8;
        GmPoi item;
        for (int j=0;j<14;++j) item.sender+="М";
        for (int j=0;j<20;++j) item.name+="я";
        for (int j=0;j<150;++j) item.comment+="🧭";
        const char *vertices="400,10;500,100;400,300;250,200;10,300";
        item.x=10; item.y=10;
        assert(item.area.parse(vertices,vertices+strlen(vertices),item.x,item.y));
        for (size_t i=1; i<=GmMapStore::kMaxShared; ++i) {
            snprintf(item.id,sizeof(item.id),"7-%u",unsigned(i));
            assert(owner.mapStore.addMy(item));
        }
        assert(guest.mapRequestRefresh());
        owner.handlePoiBeacon(8,0xffffffffu,0,guest.sent.front().c_str(),true);
        assert(owner.poiRefresh.pending.size()==50);
        for (int i=0;i<500 && !owner.poiRefresh.pending.empty();++i) {
            clockMs+=1750;
            HzWallet::queuePressure().busy=(i%10==0);
            auto before=owner.sent.size();
            owner.mapRefreshTick(clockMs);
            if (owner.sent.size()==before) continue;
            assert(!HzWallet::queuePressure().busy && owner.sent.size()==before+1);
            guest.handlePoiBeacon(7,0xffffffffu,0,owner.sent.back().c_str(),true);
        }
        HzWallet::queuePressure().busy=false;
        assert(owner.poiRefresh.pending.empty() && guest.mapStore.net().size()==50);
        assert(guest.mapStore.find("7-1")->sameContent(item));
        GmMapStore restored;
        restored.loadAll();
        assert(restored.net().size()==50 && restored.find("7-50")->sameContent(item));
        const auto frames=owner.sent.size();
        assert(frames==400);
        assert(guest.mapRequestRefresh() && guest.sent.size()==2);
        owner.handlePoiBeacon(8,0xffffffffu,0,guest.sent.back().c_str(),true);
        assert(owner.poiRefresh.pending.empty()); // identical, including a full pool
        assert(owner.mapRequestRefresh() && owner.sent.size()==frames+1);
        // No delayed work or fragment mixing after reset / network change.
        owner.handlePoiBeacon(8,0xffffffffu,0,guest.sent.front().c_str(),true);
        assert(!owner.poiRefresh.pending.empty());
        owner.poiRx_.emplace_back();
        owner.walletPresenceGate.requestForNetwork();
        owner.walletPresenceGate.noteAttempt(99,false);
        owner.walletDiscoveryReplyAt=234;
        owner.lastWalletDiscoveryMs=123;
        owner.walletDiscoveryRequested=true;
        owner.advertisedWallet=true;
        meshtastic_Channel channel;
        channel.settings.psk.size=1;
        channel.settings.psk.bytes[0]=1;
        owner.radioChKnown[0]=false;
        owner.updateChannelConfig(channel);
        owner.updateChannelConfig(channel);
        auto otherChannel=channel;
        otherChannel.index=1;
        owner.updateChannelConfig(otherChannel);
        otherChannel.settings.id=12;
        owner.updateChannelConfig(otherChannel);
        assert(!owner.poiRx_.empty() && !owner.poiRefresh.pending.empty());
        assert(owner.walletDiscoveryReplyAt==234 && owner.walletDiscoveryRequested);
        // A failed NodeInfo publication must not carry over to a new key.
        auto &keys=HzWallet::keyAnnouncement();
        keys.request(0);
        unsigned publishes=0;
        keys.poll(10,[&](uint8_t){++publishes;return false;});
        assert(publishes==1);
        channel.settings.psk.bytes[0]=2;
        owner.updateChannelConfig(channel);
        keys.poll(5010,[&](uint8_t){++publishes;return true;});
        assert(publishes==1);
        assert(!owner.walletDiscoveryReplyAt && !owner.walletDiscoveryRequested);
        assert(!owner.walletPresenceGate.pending());
        assert(!owner.lastWalletDiscoveryMs && !owner.advertisedWallet);
        guest.discardRadioCaches();
        assert(owner.poiRx_.empty() && owner.poiRefresh.pending.empty());
        assert(!guest.poiRefresh.receiving(clockMs,0));
        owner.mapRefreshTick(clockMs+=60000);
        assert(owner.sent.size()==frames+1);
    }
    {
        PortduinoFS = {};
        auto &cfg=HorizonConfig::instance();
        HorizonView master, late;
        master.ownNode=42;late.ownNode=60;
        GmPoi item;
        strcpy(item.id,"42-1");item.sender="A";item.name="Alpha";
        assert(master.mapCommitLocal(item,true));
        assert(item.revision==1 && item.editor==42);
        assert(late.mapStore.upsertNet(item)); // other panel, no shared file
        for(unsigned i=2;i<=50;++i){
            GmPoi filler=item;snprintf(filler.id,sizeof(filler.id),"42-%u",i);
            assert(late.mapStore.addMy(filler));
        }
        assert(late.mapRequestRefresh()); // no free slot until the delete is processed
        PortduinoFS.failRename.insert("/gmmap/my.tmp");
        assert(!master.mapDeletePoint(item.id) && master.mapStore.find(item.id) && master.sent.empty());
        PortduinoFS.failRename.clear();
        assert(master.mapDeletePoint(item.id) && !master.mapStore.find(item.id));
        GmMapStore reboot;
        reboot.loadAll();
        assert(reboot.retired(item.id,0,0) && !reboot.find(item.id));
        cfg.poiSeq=0;
        char fresh[28];
        assert(master.mapAllocId(fresh,sizeof(fresh)) && strcmp(fresh,item.id));
        master.sent.clear();
        strcpy(item.id,"42-51");item.name="New";
        assert(master.mapCommitLocal(item,true));
        master.handlePoiBeacon(60,UINT32_MAX,0,late.sent.front().c_str(),true);
        for(unsigned n=0;n<10;++n) master.mapRefreshTick(clockMs+=6000);
        assert(master.sent.size()==2 && master.sent.front().find("DEL2:")!=std::string::npos);
        auto &del=master.sent.front();
        PortduinoFS={}; // switch the file double to the receiving panel
        late.handlePoiBeacon(88,UINT32_MAX,0,del.c_str(),true); // unauthorized third party
        late.handlePoiBeacon(42,UINT32_MAX,1,del.c_str(),true);
        late.handlePoiBeacon(42,UINT32_MAX,0,del.c_str(),false);
        assert(late.mapStore.find("42-1"));
        for(auto &msg:master.sent) late.handlePoiBeacon(42,UINT32_MAX,0,msg.c_str(),true);
        assert(!late.mapStore.find("42-1") && late.mapStore.find("42-51"));
        auto writes=PortduinoFS.opens["/gmmap/my.tmp"]+PortduinoFS.opens["/gmmap/net.tmp"];
        late.handlePoiBeacon(42,UINT32_MAX,0,"GM:POI:42-1|1|1|0|Old|0|0|X|Old",true);
        for(auto &msg:master.sent) late.handlePoiBeacon(42,UINT32_MAX,0,msg.c_str(),true);
        assert(!late.mapStore.find("42-1") && writes==PortduinoFS.opens["/gmmap/my.tmp"]+PortduinoFS.opens["/gmmap/net.tmp"]);
        auto stale=master.sent.back();
        master.sent.clear();late.sent.clear();clockMs+=65000;
        item.name="Changed";item.comment=std::string(145,'q');
        assert(master.mapCommitLocal(item,true) && item.revision==2);
        cfg.rank=2;
        assert(!master.mapCanPublish() && !master.mapPublishChanges() && master.sent.empty());
        cfg.rank=3;
        assert(master.mapCanPublish() && master.mapPublishChanges() && !master.mapPublishChanges());
        assert(master.sent.size()==1);
        auto offer=master.sent.back();
        late.handlePoiBeacon(42,UINT32_MAX,0,offer.c_str(),true);
        assert(late.poiRefresh.wants.empty());
        late.store.master=42;
        late.handlePoiBeacon(42,UINT32_MAX,0,offer.c_str(),true);
        assert(!late.poiRefresh.wants.empty());
        late.mapRefreshTick(clockMs+=15000);
        assert(late.sent.size()==1);
        master.sent.clear();
        for(int i=0;i<5;++i)master.handlePoiBeacon(60,UINT32_MAX,0,late.sent.front().c_str(),true);
        for(int i=0;i<10;++i)master.mapRefreshTick(clockMs+=6000);
        assert(master.sent.size()==2);
        late.handlePoiBeacon(42,UINT32_MAX,0,master.sent[1].c_str(),true);
        assert(late.mapStore.find(item.id)->name=="New");
        late.handlePoiBeacon(42,UINT32_MAX,0,master.sent[0].c_str(),true);
        late.handlePoiBeacon(42,UINT32_MAX,0,stale.c_str(),true);
        assert(late.mapStore.find(item.id)->name=="Changed" && late.mapStore.find(item.id)->revision==2);
        GmMapStore restored;restored.loadAll();
        assert(restored.retired("42-1",0,0) && restored.find("42-51")->revision==2);
    }
    {
        // Deletion by another master while the author is away. Losing edit
        // or delete rights before transmission must not leak the operation.
        PortduinoFS={};
        HorizonView editor,author;
        auto &cfg=HorizonConfig::instance();
        editor.ownNode=43;author.ownNode=42;author.store.master=43;
        GmPoi point;
        strcpy(point.id,"42-9");point.name="test";point.sender="A";
        assert(author.mapCommitLocal(point,true));
        assert(editor.mapStore.upsertNet(point));
        cfg.rankPermissions[3]=7;
        assert(!editor.mapDeletePoint(point.id));
        cfg.rankPermissions[3]=15;
        assert(editor.mapDeletePoint(point.id));
        editor.sent.clear();
        assert(author.mapRequestRefresh());
        editor.handlePoiBeacon(42,UINT32_MAX,0,author.sent.back().c_str(),true);
        editor.mapRefreshTick(clockMs+=6000);
        assert(editor.sent.size()==1);
        const auto &del=editor.sent.back();
        cfg.rankPermissions[3]=7;
        author.handlePoiBeacon(43,UINT32_MAX,0,del.c_str(),true);
        assert(author.mapStore.find(point.id));
        cfg.rankPermissions[3]=15;
        author.handlePoiBeacon(43,UINT32_MAX,0,del.c_str(),true);
        assert(!author.mapStore.find(point.id) && author.mapStore.retired(point.id,0,0));
        HorizonView moved;moved.ownNode=42;
        strcpy(point.id,"42-10");
        assert(moved.mapCommitLocal(point,true));
        point.shared=false;
        assert(moved.mapCommitLocal(point,true));
        assert(strcmp(point.id,"42-10") && moved.mapStore.retired("42-10",0,0));
        assert(moved.mapStore.find(point.id) && !moved.mapStore.find(point.id)->shared);
        point.shared=true;
        assert(moved.mapCommitLocal(point,true) && point.revision==1);
        moved.radioChKnown[0]=true;
        moved.radioCh[0].role=meshtastic_Channel_Role_DISABLED;
        assert(!moved.mapRequestRefresh() && !moved.mapPublishChanges());
    }
    {
        // Two clients request disjoint changes during one response batch.
        PortduinoFS={};
        HorizonView owner,a,b; owner.ownNode=7;a.ownNode=8;b.ownNode=9;
        GmPoi item;item.name="A";item.sender="B";
        strcpy(item.id,"7-11");
        assert(owner.mapCommitLocal(item,true) && a.mapStore.upsertNet(item));
        strcpy(item.id,"7-12");
        assert(owner.mapCommitLocal(item,true) && b.mapStore.upsertNet(item));
        assert(a.mapRequestRefresh() && b.mapRequestRefresh());
        owner.handlePoiBeacon(8,UINT32_MAX,0,a.sent[0].c_str(),true);
        assert(owner.poiRefresh.pending.size()==1);
        for(int i=0;i<5;i++)owner.handlePoiBeacon(9,UINT32_MAX,0,b.sent[0].c_str(),true);
        assert(owner.poiRefresh.pending.size()==2);
        for(int n=0;n<5;n++)owner.mapRefreshTick(clockMs+=6000);
        assert(owner.sent.size()==2);
        for(auto &msg:owner.sent){
            a.handlePoiBeacon(7,UINT32_MAX,0,msg.c_str(),true);
            b.handlePoiBeacon(7,UINT32_MAX,0,msg.c_str(),true);
        }
        assert(a.mapStore.net().size()==2 && b.mapStore.net().size()==2);
    }
    {
        PortduinoFS={};
        HorizonView rx;rx.ownNode=9;
        const char *first="GM:POI:!1.7:7-1|2|1|0|Base|1|1|A|one";
        const char *last="GM:POI:!1.7:7-1|2|2|0|Base|1|1|A|two";
        rx.handlePoiBeacon(7,UINT32_MAX,0,first,true);
        assert(rx.poiRx_.size()==1);
        rx.handlePoiDelete(8,UINT32_MAX,0,"GM:POID:7-1|8|3",true);
        assert(!rx.mapStore.reserved("7-1"));
        rx.handlePoiDelete(7,UINT32_MAX,0,"GM:POID:7-1|7|0",true);
        rx.handlePoiBeacon(7,UINT32_MAX,0,last,true);
        assert(!rx.mapStore.find("7-1") && rx.mapStore.reserved("7-1"));
        HorizonView v;v.ownNode=7;
        GmPoi x;strcpy(x.id,"7-10");x.name="Test";x.sender="A";
        v.radioChKnown[0]=false;
        assert(!v.mapCommitLocal(x,true) && !v.mapRequestRefresh());
        v.radioChKnown[0]=true;
        assert(v.mapCommitLocal(x,true));
        v.radioChKnown[0]=false;
        assert(!v.mapDeletePoint(x.id) && v.mapStore.find(x.id));
        v.radioChKnown[0]=true;
        strcpy(x.id,"7-11");assert(v.mapCommitLocal(x,true));
        assert(v.mapPublishChanges());
        v.mapQueueRefresh(0,8,GmPoiSummary::bucketMask("7-10"),false);
        v.mapQueueRefresh(0,9,GmPoiSummary::bucketMask("7-11"),true);
        assert(v.poiRefresh.pending.size()==2);
    }
    {
        PortduinoFS={};
        HorizonView owner;owner.ownNode=7;
        GmPoi group;strcpy(group.id,"7-2");group.name="S";group.sender="A";group.ch=1;
        assert(owner.mapCommitLocal(group,true));
        GmMapStore restored;restored.loadAll();
        assert(!restored.find(group.id)->isGlobal(1)); // reassigning the slot cannot expose the group
        for(int i=1;i<=128;++i){
            std::string id="7-"+std::to_string(10+i);
            assert(owner.mapStore.retireGlobal(id.c_str(),0,0));
        }
        assert(!owner.mapStore.retireGlobal("7-999",0,0));
        restored.loadAll();
        assert(restored.removals().size()==128 && restored.retired("7-11",0,0));
        HorizonConfig::instance().poiSeq=65535;
        char fresh[28];assert(owner.mapAllocId(fresh,sizeof(fresh)) && !strcmp(fresh,"7-1"));
        GmPoi end;strcpy(end.id,"7-3");end.name="A";end.sender="B";end.revision=UINT32_MAX-1;end.editor=7;
        assert(owner.mapStore.addMy(end));
        end.name="C";
        assert(!owner.mapCommitLocal(end,true) && owner.mapStore.find("7-3")->name=="A");
    }
    {
        PortduinoFS={};
        HorizonView a,b,client;
        a.ownNode=7;b.ownNode=8;client.ownNode=9;client.store.master=7;client.store.secondMaster=8;
        assert(a.mapStore.retireGlobal("7-1",0,0));
        assert(b.mapStore.retireGlobal("8-2",0,0));
        assert(a.mapPublishChanges() && b.mapPublishChanges());
        client.handlePoiBeacon(7,UINT32_MAX,0,a.sent[0].c_str(),true);
        client.handlePoiBeacon(8,UINT32_MAX,0,b.sent[0].c_str(),true);
        assert(client.poiRefresh.wants.size()==2);
        for(int n=0;n<8;++n) client.mapRefreshTick(clockMs+=2000);
        assert(client.sent.size()==2);
        for(auto &msg:client.sent){
            a.handlePoiBeacon(9,UINT32_MAX,0,msg.c_str(),true);
            b.handlePoiBeacon(9,UINT32_MAX,0,msg.c_str(),true);
        }
        a.mapRefreshTick(clockMs+=6000);b.mapRefreshTick(clockMs);
        client.handlePoiBeacon(7,UINT32_MAX,0,a.sent.back().c_str(),true);
        client.handlePoiBeacon(8,UINT32_MAX,0,b.sent.back().c_str(),true);
        assert(client.mapStore.retired("7-1",0,0) && client.mapStore.retired("8-2",0,0));
    }
    {
        PortduinoFS={};
        HorizonView master,client;
        master.ownNode=7;client.ownNode=8;client.store.master=7;
        assert(master.mapStore.retireGlobal("7-8",0,0));
        assert(master.mapPublishChanges());
        FakeUI notice;
        client.ui=&notice;
        client.handlePoiBeacon(7,UINT32_MAX,0,master.sent.back().c_str(),true);
        client.rejectBroadcast=true;
        client.mapRefreshTick(clockMs+=11000);
        assert(client.poiRefresh.wants.size()==1 && client.poiRefresh.wants[0].attempts==1);
        client.mapRefreshTick(clockMs+=2000);
        client.mapRefreshTick(clockMs+=2000);
        assert(client.poiRefresh.wants.empty() && notice.partial==1);
        HorizonView relay;relay.ownNode=42;relay.store.master=7;
        assert(relay.mapStore.retireGlobal("7-8",0,0));
        relay.mapQueueRefresh(0,8);
        assert(relay.poiRefresh.pending.size()==1);
        relay.handlePoiBeacon(7,UINT32_MAX,0,"GM:POI:DEL2:7-8",true);
        assert(relay.poiRefresh.pending.empty());
    }
    // No partial send if the whole UTF-8 comment cannot fit within 8 parts.
    tx.sent.clear(); p.tab = 77; p.name.clear(); p.sender.clear(); p.comment.clear();
    for (int i = 0; i < 20; ++i) { p.name += "\xF0\x9F\x9A\x80"; p.sender += "\xF0\x9F\x9A\x80"; }
    for (int i = 0; i < 150; ++i) p.comment += "\xF0\x9F\x9A\x80";
    assert(!tx.mapSendPoint(p) && tx.sent.empty());
}
'''


class MapRadioRuntime(unittest.TestCase):
    def test_real_transmit_receive_and_storage(self):
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ not installed")
        methods = [function(name) for name in ("HorizonView::mapAllocId", "HorizonView::mapSendPoint",
                    "HorizonView::mapRequestRefresh","HorizonView::mapCanPublish","HorizonView::mapPublishChanges",
                    "HorizonView::mapScope","HorizonView::mapChannelReady","HorizonView::mapTxReady","HorizonView::mapCommitLocal","HorizonView::mapPeerCan",
                    "HorizonView::mapSendDelete","HorizonView::mapDeletePoint","HorizonView::mapSyncControl",
                    "HorizonView::discardRadioCaches", "HorizonView::updateChannelConfig",
                    "HorizonView::mapQueueRefresh", "HorizonView::mapRefreshTick",
                    "HorizonView::purgePoiRx", "HorizonView::handlePoiBeacon", "HorizonView::handlePoiDelete",
                    "HorizonView::newMessage", "HorizonView::onRadioText")]
        with tempfile.TemporaryDirectory(prefix="gm-radio-") as directory:
            tmp = Path(directory)
            (tmp / "PortduinoFS.h").write_text(FS_STUB, encoding="utf-8")
            (tmp / "util").mkdir()
            (tmp / "util/ILog.h").write_text('#pragma once\n#define ILOG_INFO(...) ((void)0)\n#define ILOG_ERROR(...) ((void)0)\n')
            (tmp / "main.cpp").write_text(PRELUDE + "\n".join(methods) + MAIN, encoding="utf-8")
            binary = tmp / "test"
            cmd = [cxx, "-std=c++17", "-Wall", "-Wextra", "-Wformat-security", "-Werror", "-DARCH_PORTDUINO", "-I", str(tmp),
                   "-I", str(ROOT / "tools/tests/fixtures/radio_boundary"), "-I", str(ROOT / "src"),
                   str(ROOT / "src/horizon/HorizonMap.cpp"), str(ROOT / "src/horizon/HorizonMeshtasticRx.cpp"),
                   str(tmp / "main.cpp"), "-o", str(binary)]
            built = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == "__main__":
    unittest.main()
