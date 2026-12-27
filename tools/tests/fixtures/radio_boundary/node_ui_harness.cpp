// Реальные методы вида и отбор контактов вставляются хост-тестом ниже.
#include "horizon/IHzNodeSource.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>
#include <set>
#include <vector>

static time_t fakeEpoch = 2000000;
static time_t fakeTime(time_t *out) { if (out) *out = fakeEpoch; return fakeEpoch; }
#define time fakeTime
constexpr uint32_t secs_until_offline = 900;

struct HorizonDossierInfo { char callsign[32]{}; };
struct FakeStore {
    std::map<uint32_t, HorizonDossierInfo> entries;
    const HorizonDossierInfo *findDossier(uint32_t id) const {
        auto it = entries.find(id);
        return it == entries.end() ? nullptr : &it->second;
    }
};
struct FakeSource : IHzNodeSource {
    std::map<uint32_t, HzNodeInfo> entries;
    bool findNode(uint32_t id, HzNodeInfo &out) const override {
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
    bool isNodeHeardWithin(uint32_t, uint32_t) const;
    bool isNodeOnline(uint32_t) const;
    uint32_t onlineCount() const;
    uint32_t nodeCount() const;
    uint8_t nodeChannel(uint32_t) const;
    uint8_t nodeHopLimit(uint32_t) const;
};
struct Row { uint32_t id, lh; bool fav; };
class HorizonUI {
public:
    HorizonView *view = nullptr;
    uint8_t contactsFilter = 0;
    unsigned favoriteCount = 0;
    std::vector<Row> filtered() {
        favoriteCount = 0;
        static const uint32_t kContactFreshSec = 10 * 60;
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
    source.entries[4] = node(4, fakeEpoch - 1000, true, true, "Old");
    source.entries[5] = node(5, fakeEpoch - 2000, true, true, "Old non-favorite");
    source.entries[6] = node(6, fakeEpoch - 550, true, false, "", "FAV");
    source.entries[7] = node(7, fakeEpoch + 1, true, true, "Future");
    source.entries[8] = node(8, fakeEpoch - 1, true, true, "", "short");
    source.entries[2].channel = 4;
    source.entries[2].hopsAway = 2;
    HorizonView view; view.nodeSource = &source; view.group = {2, 4};
    HorizonConfig::instance().favorites = {1, 4, 6, 999};
    HorizonUI ui; ui.view = &view;

    // Список строится по настоящему коду UI: избранные первыми, остальные
    // только с именем, моделью и активностью за 10 минут; далее фильтры.
    expect(ui.filtered(), {6, 4, 2});
    ui.contactsFilter = 1; expect(ui.filtered(), {6, 2});
    ui.contactsFilter = 2; expect(ui.filtered(), {4, 2});
    assert(ui.favoriteCount == 2); // independent of current filter and absent IDs
    ui.contactsFilter = 3; expect(ui.filtered(), {6, 4});
    assert(ui.favoriteCount == 2);
    HorizonConfig::instance().favorites.clear();
    expect(ui.filtered(), {});
    assert(ui.favoriteCount == 0);
    assert(view.nodeCount() == 8 && view.onlineCount() == 4); // узлы 2,3,6,8
    assert(!view.isNodeHeardWithin(7, 600)); // отметка в будущем не считается свежей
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

    fakeEpoch = 0; view.actTime = 0;
    assert(view.isNodeHeardWithin(4, 1)); // прежний fallback при невыставленных часах
    source.entries[4].lastHeard = 0;
    assert(!view.isNodeHeardWithin(4, 1));
    view.nodeSource = nullptr;
    HzNodeInfo out; out.id = 123;
    assert(!view.findNode(2, out) && out.id == 0 && view.nodeCount() == 0 && view.onlineCount() == 0);
    assert(view.nodeChannel(2) == 0 && std::strcmp(view.displayName(3), "!0003") == 0);
}
