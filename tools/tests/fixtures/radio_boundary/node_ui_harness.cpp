// Реальные методы вида и отбор контактов вставляются хост-тестом ниже.
#include "horizon/IHzNodeSource.h"
#include "horizon/HzNodeActivity.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>
#include <set>
#include <vector>

static time_t fakeEpoch = 2000000;
static unsigned clockReads=0;
static time_t fakeTime(time_t *out) { ++clockReads; if (out) *out = fakeEpoch; return fakeEpoch; }
#define time fakeTime

struct HorizonDossierInfo { char callsign[32]{}; };
struct FakeStore {
    std::map<uint32_t, HorizonDossierInfo> entries;
    const HorizonDossierInfo *findDossier(uint32_t id) const {
        auto it = entries.find(id);
        return it == entries.end() ? nullptr : &it->second;
    }
};
struct FakeSource : IHzNodeSource {
    mutable unsigned lookups=0;
    std::map<uint32_t, HzNodeInfo> entries;
    bool findNode(uint32_t id, HzNodeInfo &out) const override {
        ++lookups;
        auto it = entries.find(id);
        if (it == entries.end()) { out = HzNodeInfo{}; return false; }
        out = it->second; return true;
    }
    size_t nodeCount() const override { return entries.size(); }
    void visitNodes(const void *ctx, Visitor visitor) const override {
        if (visitor) for (const auto &e : entries) visitor(ctx, e.second);
    }
};
struct HorizonConfig {
    std::set<uint32_t> favorites;
    static HorizonConfig &instance() { static HorizonConfig config; return config; }
    bool isFavorite(uint32_t id) const { return favorites.count(id) != 0; }
};
class HorizonView {
public:
    const IHzNodeSource *nodeSource = nullptr;
    uint32_t ownNode = 1, actTime = 0;
    FakeStore store;
    FakeStore &getStore(){return store;}
    bool gotLoRa = false;
    struct { uint32_t hop_limit = 0; } lora;
    std::set<uint32_t> group;
    uint32_t getMyNodeNum() const { return ownNode; }
    uint32_t getActTime() const { return actTime; }
    bool isGroupContact(uint32_t id) const { return group.count(id) != 0; }
    // @SOURCE_ACCESSORS@
    const char *nodeLongName(uint32_t) const;
    const char *nodeShortName(uint32_t) const;
    const char *displayName(uint32_t) const;
    HzNodeActivity nodeActivity() const;
    uint32_t onlineCount() const;
    uint32_t nodeCount() const;
    uint8_t nodeChannel(uint32_t) const;
    uint8_t nodeHopLimit(uint32_t) const;
};
struct Row { uint32_t id, lh; bool fav; };
class HorizonUI {
public:
    HorizonView *view = nullptr;
    HzContactRefresh contactsRefresh;
    uint8_t contactsFilter = 0;
    unsigned favoriteCount = 0;
    std::vector<Row> filtered() {
        favoriteCount = 0;
        std::vector<Row> rows;
        HorizonConfig &cfg = HorizonConfig::instance();
        // @CONTACT_LOOP@
        // @CONTACT_SORT@
        return rows;
    }
};

// @ACTUAL_METHODS@

static HzNodeInfo node(uint32_t id, uint32_t lh, bool user, bool hardware,
                       const char *longName, const char *shortName = "")
{
    HzNodeInfo out;
    out.id = id; out.lastHeard = lh; out.hasUser = user; out.hasContactName = user && hardware && longName[0];
    out.longName = longName; out.shortName = shortName;
    return out;
}
static void expect(const std::vector<Row> &rows, std::initializer_list<uint32_t> ids)
{
    assert(rows.size() == ids.size());
    size_t i = 0;
    for (uint32_t id : ids) assert(rows[i++].id == id);
}

int main()
{
    FakeSource source;
    source.entries[1] = node(1, fakeEpoch - 1, true, true, "Self");
    source.entries[2] = node(2, fakeEpoch - 10, true, true, "Alpha", "A");
    source.entries[3] = node(3, fakeEpoch - 5, false, false, "synthetic");
    source.entries[4] = node(4, fakeEpoch - 1300, true, true, "Old");
    source.entries[5] = node(5, fakeEpoch - 2000, true, true, "Old non-favorite");
    source.entries[6] = node(6, fakeEpoch - 550, true, false, "", "FAV");
    source.entries[7] = node(7, fakeEpoch + 1, true, true, "Future");
    source.entries[8] = node(8, fakeEpoch - 1, true, true, "", "short");
    source.entries[2].channel = 4;
    source.entries[2].hopsAway = 2;
    HorizonView view; view.nodeSource = &source; view.group = {2, 4};
    HorizonConfig::instance().favorites = {1, 4, 6, 999};
    HorizonUI ui; ui.view = &view;

    {
        FakeSource busy;
        HorizonView dashboard;
        dashboard.nodeSource=&busy;
        for(uint32_t n=2; n<=251; ++n) busy.entries[n]=node(n,fakeEpoch-1,true,true,"peer");
        clockReads=0;
        for(int i=0;i<60;++i)assert(dashboard.onlineCount()==250);
        std::fprintf(stderr,"250 nodes x 60: lookups=%u clock=%u\n",busy.lookups,clockReads);
        assert(!busy.lookups && clockReads<=60);
        // Both received snapshots and new packets remain fresh when game time moves.
        dashboard.actTime=fakeEpoch+3600;
        assert(dashboard.onlineCount()==250 && dashboard.nodeActivity().now==fakeEpoch);
        dashboard.actTime=fakeEpoch-3600;
        assert(dashboard.onlineCount()==250 && dashboard.nodeActivity().now==fakeEpoch);
    }
    {
        FakeSource justJoined;
        HorizonView a;
        a.nodeSource=&justJoined;
        HorizonUI list;
        list.view=&a;
        justJoined.entries[42]=node(42,fakeEpoch,true,false,"Meshtastic 002a");
        expect(list.filtered(),{});
        std::strcpy(a.store.entries[42].callsign,"Beta");
        expect(list.filtered(),{42}); // valid dossier precedes radio model
        justJoined.entries[42].lastHeard=0;
        expect(list.filtered(),{}); // history alone is not presence
        justJoined.entries[42]=node(42,fakeEpoch,true,true,"Beta");
        list.contactsFilter=1;
        fakeEpoch+=901; // next regular announcement can still be queued
        expect(list.filtered(),{42});
        fakeEpoch-=901;
    }
    clockReads=0;
    // Список строится по настоящему коду UI: избранные первыми, остальные
    // с данными радио или позывным и активностью за 20 минут; далее фильтры.
    expect(ui.filtered(), {6, 4, 2});
    ui.contactsFilter = 1; expect(ui.filtered(), {6, 2});
    ui.contactsFilter = 2; expect(ui.filtered(), {4, 2});
    assert(ui.favoriteCount == 2); // independent of current filter and absent IDs
    ui.contactsFilter = 3; expect(ui.filtered(), {6, 4});
    assert(ui.favoriteCount == 2);
    HorizonConfig::instance().favorites.clear();
    expect(ui.filtered(), {});
    assert(ui.favoriteCount == 0);
    assert(view.nodeCount() == 8 && view.onlineCount() == 4);
    assert(!source.lookups && clockReads<=6); // узлы 2,3,6,8
    assert(!view.nodeActivity().heardWithin(source.entries[7].lastHeard,600)); // отметка в будущем не считается свежей
    assert(std::strcmp(view.nodeLongName(2), "Alpha") == 0);
    assert(std::strcmp(view.nodeShortName(2), "A") == 0);
    assert(std::strcmp(view.nodeLongName(3), "?") == 0);
    assert(std::strcmp(view.displayName(3), "!0003") == 0);
    assert(std::strcmp(view.displayName(8), "short") == 0);
    std::strcpy(view.store.entries[2].callsign, "Dossier");
    assert(std::strcmp(view.displayName(2), "Dossier") == 0);
    assert(view.nodeChannel(2) == 4 && view.nodeChannel(123) == 0);
    assert(view.nodeHopLimit(2) == 3 && view.nodeHopLimit(123) == 3);
    view.gotLoRa = true; view.lora.hop_limit = 5;
    assert(view.nodeHopLimit(2) == 3 && view.nodeHopLimit(123) == 5);
    view.lora.hop_limit = 0;
    assert(view.nodeHopLimit(123) == 3);

    // Age changes independently from membership, including a card kept
    // open long after the contact leaves the fresh list.
    for(const uint32_t age: {0u,89u,90u,119u,120u,3599u,3600u,86399u,86400u}) {
        HzContactRefresh text;
        const uint32_t heard=2000000;
        text.reset(heard+age);
        text.watchText(heard);
        uint32_t unit=age<3600?60:age<86400?3600:86400;
        const auto boundary=heard+(age<90?90:(age/unit+1)*unit);
        assert(!text.due(boundary-1) && text.due(boundary));
    }
    // A list remains open in radio silence. Future, twenty-minute boundary,
    // expiration, favorite retention and a backward time correction.
    ui.contactsFilter=1;
    const auto base=fakeEpoch; fakeEpoch=0;
    view.actTime=base;
    expect(ui.filtered(),{2});
    assert(!ui.contactsRefresh.due(view.actTime));
    ++view.actTime;
    assert(ui.contactsRefresh.due(view.actTime));
    expect(ui.filtered(),{7,2});
    view.actTime=base+1189;
    assert(!ui.contactsRefresh.due(view.actTime));
    assert(ui.contactsRefresh.due(++view.actTime));
    expect(ui.filtered(),{7});
    assert(ui.contactsRefresh.due(base));
    ui.contactsFilter=3;
    HorizonConfig::instance().favorites={7};
    expect(ui.filtered(),{7});
    assert(!ui.contactsRefresh.due(base+1200));
    assert(ui.contactsRefresh.due(base+1201));
    view.actTime=base+1201;
    expect(ui.filtered(),{7});
    assert(!ui.contactsRefresh.due(base+1202));
    fakeEpoch = 0; view.actTime = 0;
    assert(view.nodeActivity().heardWithin(source.entries[4].lastHeard,1)); // прежний fallback при невыставленных часах
    source.entries[4].lastHeard = 0;
    assert(!view.nodeActivity().heardWithin(source.entries[4].lastHeard,1));
    view.nodeSource = nullptr;
    HzNodeInfo out; out.id = 123;
    assert(!view.findNode(2, out) && out.id == 0 && view.nodeCount() == 0 && view.onlineCount() == 0);
    assert(view.nodeChannel(2) == 0 && std::strcmp(view.displayName(3), "!0003") == 0);
}
