"""Actual map navigation and form methods executed with host UI/radio doubles."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/build/tests"))
from test_persisted_files_runtime import FS_STUB  # noqa: E402

SOURCE = (ROOT / "src/horizon/HorizonMapUI.cpp").read_text(encoding="utf-8")


def function(name):
    start = SOURCE.index(name + "(")
    start = SOURCE.rfind("\n", 0, start) + 1
    return SOURCE[start:SOURCE.index("\n}\n", start) + 3]


PRELUDE = r'''#include "PortduinoFS.h"
#include "horizon/HorizonMap.h"
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#define ILOG_INFO(...) ((void)0)
#define ILOG_ERROR(...) ((void)0)
fs::FS PortduinoFS;
struct lv_obj_t { bool valid = true, clickable = false; std::string text; unsigned choice = 0; };
bool lv_obj_is_valid(lv_obj_t *o) { return o && o->valid; }
constexpr int LV_OBJ_FLAG_CLICKABLE = 1;
void lv_obj_add_flag(lv_obj_t *o, int) { o->clickable = true; }
const char *lv_textarea_get_text(lv_obj_t *o) { return o->text.c_str(); }
unsigned lv_dropdown_get_selected(lv_obj_t *o) { return o->choice; }
struct HorizonConfig {
    uint8_t rank = 3, generalCh = 0, groupCh = 1;
    enum { kPermPoiCreateGlobal = 1, kPermPoiEditAny = 2 };
    unsigned permissions = kPermPoiCreateGlobal | kPermPoiEditAny;
    bool hasRankPermission(uint8_t, unsigned flag) const { return (permissions & flag) != 0; }
    char callsign[40] = "Author";
    static HorizonConfig &instance() { static HorizonConfig cfg; return cfg; }
};
namespace HorizonProfileRuntime {
uint8_t characterPermissionRank() { return HorizonConfig::instance().rank; }
}
static bool dark=false;
bool horizonPanelAsleep() {return dark;}
struct GmMapUi {
    char popupId[28] = "";
    GmPoi openedPoint;
    uint8_t tab = 0, formDestFirst = 0;
    bool fType[5] = {true, true, true, true, true}, fShared = true, fPriv = true;
    int mapW = 480, mapH = 320, viewW = 480, viewH = 320;
    float ox = 0, oy = 0, scale = 1;
    char selId[28] = "", pulseId[28] = "", formEditId[28] = "";
    uint32_t pulseStartedMs = 0;
    GmArea shape;
    bool drawing = false;
    lv_obj_t *kind = nullptr;
    int formX = 0, formY = 0;
    bool formDraft = false;
    lv_obj_t *formName = nullptr, *formComment = nullptr, *formType = nullptr;
    uint8_t formTypeIds[HZ_POI_COUNT] = {0, 1, 2, 3, 4};
    lv_obj_t *formVis = nullptr, *formDest = nullptr;
};
void clampView(GmMapUi *) {}
bool renderView(GmMapUi *) { return true; }
uint32_t nowMs() { return 1234; }
struct HorizonView {
    GmMapStore map;
    uint32_t node = 99, seq = 0;
    int broadcasts = 0, direct = 0, deletes = 0;
    GmPoi last;
    GmMapStore &getMapStore() { return map; }
    uint32_t getMyNodeNum() const { return node; }
    uint8_t mapDmChannel(uint32_t) const { return 2; }
    bool mapAllocId(char *id, size_t cap) { snprintf(id, cap, "%u-%u", node, ++seq); return true; }
    bool mapCommitLocal(GmPoi &p, bool own) { return map.commitPoint(p,own); }
    bool mapSendPoint(const GmPoi &p) { ++broadcasts; last = p; return true; }
    bool mapSendPointDm(const GmPoi &p, uint32_t) { ++direct; last = p; return true; }
    bool mapSendDelete(const char *, uint8_t) { ++deletes; return true; }
    bool mapSendDeleteDm(const char *, uint32_t) { ++deletes; return true; }
};
class HorizonUI {
public:
    enum class Screen { CHAT, MAP, LOCK };
    Screen current = Screen::CHAT;
    HorizonView *view;
    GmMapUi storage, *mapUi = &storage;
    char pendingMapId[28] = "", toastMapId[28] = "";
    bool pendingMapDirect = false, toastMapDirect = false, toastHasTarget = false;
    lv_obj_t toastObject, *toastBtn = &toastObject;
    uint32_t mapPickPeer = 0;
    int shows = 0, builds = 0;
    bool refreshAfterSleep=false, mapNetDirty=false;
    void mapOnNetUpdate();
    void mapClosePopup(){mapUi->popupId[0]=0;}
    std::string message;
    explicit HorizonUI(HorizonView *v) : view(v) {}
    void toast(const char *fmt, ...) { message = fmt; toastHasTarget = false; toastMapId[0] = 0; }
    bool mapSelectTab(uint8_t id) {
        if (!view->map.hasTab(id)) { toast("Вкладка карты недоступна"); return false; }
        mapUi->tab = id; return true;
    }
    void showMap() { current = Screen::MAP; ++shows; }
    void mapRefreshMarkers() {++builds;}
    void mapPlaceTag() {}
    void mapPulseTick(uint32_t) {}
    void onMapPoint(const char *, const char *, bool preferDirect = false);
    void mapOpenPoint(const char *, bool preferDirect = false);
    void mapSaveForm();
};
'''

MAIN = r'''
int main() {
    PortduinoFS.seed("/gmmap/tabs.csv", "0|Ground\n3|Floor\n");
    HorizonView view; view.map.loadAll();
    HorizonUI ui(&view);
    GmPoi net; strcpy(net.id, "42-7"); net.name = "Roof"; net.sender = "Other";
    net.tab = 3; net.x = 500; net.y = 600; net.shared = true;
    view.map.upsertNet(net);
    // Incoming DM link must wait for the personal copy even if broadcast exists.
    ui.mapOpenPoint("42-7", true);
    assert(ui.current == HorizonUI::Screen::MAP && ui.pendingMapDirect);
    assert(!strcmp(ui.pendingMapId, "42-7") && ui.message == "Точка ещё принимается");
    ui.onMapPoint("42-7", "Public");
    assert(!strcmp(ui.pendingMapId, "42-7") && ui.toastHasTarget);
    GmPoi copy = net; strcpy(copy.id, "99-1"); strcpy(copy.sourceId, "42-7");
    copy.shared = false;
    assert(view.map.addMy(copy));
    ui.onMapPoint("99-1", "Private");
    assert(!ui.pendingMapId[0] && ui.mapUi->tab == 3);
    assert(!strcmp(ui.mapUi->selId, "99-1") && !strcmp(ui.mapUi->pulseId, "99-1"));
    {
        HorizonUI sleeper(&view);
        sleeper.current=HorizonUI::Screen::MAP;
        sleeper.storage.tab=3;
        dark=true;
        for(int i=0;i<50;++i) {
            sleeper.mapOnNetUpdate();
            sleeper.onMapPoint("42-7","Roof");
        }
        assert(!sleeper.builds && sleeper.message.empty() && sleeper.mapNetDirty);
        dark=false;
        sleeper.refreshAfterSleep=true;
        sleeper.mapOnNetUpdate();
        assert(!sleeper.builds);
        sleeper.refreshAfterSleep=false;
        sleeper.mapOnNetUpdate();
        assert(sleeper.builds==1 && !sleeper.mapNetDirty);
        // Keep the DM navigation request, never jump to the public namesake.
        strcpy(sleeper.pendingMapId,"42-7"); sleeper.pendingMapDirect=true;
        dark=true;
        sleeper.mapOnNetUpdate();
        sleeper.onMapPoint("99-1","Private");
        assert(sleeper.shows==0 && sleeper.pendingMapDirect);
        dark=false;
        sleeper.mapOnNetUpdate();
        assert(sleeper.shows==1 && !strcmp(sleeper.mapUi->selId,"99-1"));
        assert(!sleeper.pendingMapId[0] && !sleeper.mapNetDirty);
    }
    // An unavailable tab cannot silently open another map.
    GmPoi unknown = net; strcpy(unknown.id, "42-8"); unknown.tab = 77;
    view.map.upsertNet(unknown);
    int before = ui.shows;
    ui.mapOpenPoint("42-8");
    assert(ui.shows == before && ui.mapUi->tab == 3 && ui.message == "Вкладка карты недоступна");
    view.map.removeEverywhere("99-1");
    ui.mapOpenPoint("42-7", true);
    assert(ui.message == "Точка удалена");
    ui.current = HorizonUI::Screen::LOCK;
    before = ui.shows;
    ui.mapOpenPoint("42-8"); ui.onMapPoint("42-8", "Hidden");
    assert(ui.shows == before && ui.current == HorizonUI::Screen::LOCK);

    // Save a private point on tab 3, and share a separate point in a DM.
    ui.current = HorizonUI::Screen::MAP;
    lv_obj_t name, comment, typ, vis, dest;
    name.text = "Local"; comment.text = "note";
    vis.choice = 1; typ.choice = 2;
    ui.storage.formName = &name; ui.storage.formComment = &comment; ui.storage.formType = &typ;
    ui.storage.formVis = &vis; ui.storage.formDest = &dest;
    ui.storage.tab = 3; ui.storage.formX = 120; ui.storage.formY = 220;
    // 99-1 was deleted, so advance the fake allocator to avoid reusing it.
    view.seq = 1;
    lv_obj_t kind; kind.choice = 1;
    ui.storage.kind = &kind;
    ui.mapSaveForm();
    assert(view.seq == 1 && !view.map.find("99-2"));
    const char *vertices = "200,220;200,350";
    assert(ui.storage.shape.parse(vertices, vertices+strlen(vertices),120,220));
    ui.mapSaveForm();
    kind.choice = 0;
    const GmPoi *local = view.map.find("99-2");
    assert(local && local->area.count == 3 && local->tab == 3 && !local->shared && local->type == 2);
    assert(view.broadcasts == 0 && view.direct == 0);
    name.text = "Shared"; vis.choice = 2; ui.mapPickPeer = 55;
    ui.storage.formTypeIds[2] = 4; // Two inactive codes before the selected option.
    ui.mapSaveForm();
    const GmPoi *shared = view.map.find("99-3");
    assert(shared && shared->type == 4 && shared->tab == 3 && shared->shared && shared->dmPeer == 55 && shared->ch == 2);
    assert(view.direct == 1 && view.broadcasts == 0 && view.last.tab == 3);
    // Imported copies cannot be made public, even if the widget is manipulated.
    GmPoi imported = net; strcpy(imported.id, "99-4"); strcpy(imported.sourceId, "42-9");
    imported.shared = false; imported.sender = "Original";
    assert(view.map.addMy(imported));
    strcpy(ui.storage.formEditId, "99-4"); name.text = "Edited"; vis.choice = 0;
    ui.mapSaveForm();
    imported = *view.map.find("99-4");
    assert(!imported.shared && imported.tab == 3 && imported.sender == "Original");
    assert(view.broadcasts == 0 && view.direct == 1);
    // Master edits another author's point in the network pool, never as a new point.
    strcpy(ui.storage.formEditId, "42-7");
    name.text = net.name; comment.text = net.comment; typ.choice = net.type;
    ui.storage.formX = net.x; ui.storage.formY = net.y;
    ui.storage.openedPoint = net;
    vis.choice = 0; dest.choice = 0;
    ui.mapSaveForm();
    assert(!view.broadcasts && !view.deletes && !view.map.isMine(net.id));
    name.text = "Update";
    auto &config = HorizonConfig::instance();
    config.permissions = HorizonConfig::kPermPoiCreateGlobal;
    ui.mapSaveForm();
    assert(!view.broadcasts && view.map.find(net.id)->name=="Roof");
    config.permissions = HorizonConfig::kPermPoiEditAny;
    for (unsigned scope : {1u,2u}) {
        vis.choice = scope;
        ui.mapSaveForm();
        assert(!view.broadcasts && view.direct==1 && view.map.find(net.id)->name=="Roof");
    }
    vis.choice = 0; dest.choice = 1;
    ui.mapSaveForm();
    assert(!view.broadcasts);
    dest.choice = 0;
    PortduinoFS.writeLimits["/gmmap/net.tmp"]=5;
    ui.mapSaveForm();
    assert(!view.broadcasts && view.map.find(net.id)->name=="Roof");
    PortduinoFS.writeLimits.clear();
    PortduinoFS.failRename.insert("/gmmap/net.tmp");
    ui.mapSaveForm();
    assert(!view.broadcasts && view.map.find(net.id)->name=="Roof");
    PortduinoFS.failRename.clear();
    ui.mapSaveForm();
    assert(view.broadcasts==1 && !view.deletes && !view.map.isMine(net.id));
    assert(view.last.sender=="Other" && view.last.name=="Update" && view.last.tab==3);
    assert(view.map.find(net.id)->name=="Update");
    name.text = "Stale"; ui.mapSaveForm();
    assert(view.broadcasts==1 && view.map.find(net.id)->name=="Update");
    ui.storage.openedPoint=*view.map.find(net.id);
    int saves=PortduinoFS.opens["/gmmap/net.tmp"];
    name.text="Update"; ui.mapSaveForm();
    assert(view.broadcasts==1 && PortduinoFS.opens["/gmmap/net.tmp"]==saves);
    GmMapStore reboot;
    reboot.loadAll();
    assert(reboot.find(net.id)->name=="Update" && !reboot.isMine(net.id));
    view.broadcasts=0;
    // Low ranks cannot broadcast on a group channel equal to the general one.
    ui.storage.formEditId[0] = 0; HorizonConfig::instance().permissions = 0; ui.storage.formDestFirst = 1;
    HorizonConfig::instance().groupCh = HorizonConfig::instance().generalCh;
    before = ui.shows; ui.mapSaveForm();
    assert(ui.shows == before && view.broadcasts == 0 && ui.message == "Нет права создавать общие точки");
}
'''


class NavigationRuntime(unittest.TestCase):
    def test_navigation_and_form_against_real_store(self):
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ not installed")
        methods = [function(n) for n in ("mapFormDestination", "HorizonUI::mapOnNetUpdate", "HorizonUI::onMapPoint",
                                          "HorizonUI::mapOpenPoint", "HorizonUI::mapSaveForm")]
        with tempfile.TemporaryDirectory(prefix="gm-map-nav-") as directory:
            tmp = Path(directory)
            (tmp / "PortduinoFS.h").write_text(FS_STUB, encoding="utf-8")
            (tmp / "util").mkdir()
            (tmp / "util/ILog.h").write_text('#pragma once\n#define ILOG_INFO(...) ((void)0)\n#define ILOG_ERROR(...) ((void)0)\n')
            (tmp / "main.cpp").write_text(PRELUDE + "\n".join(methods) + MAIN, encoding="utf-8")
            binary = tmp / "test"
            cmd = [cxx, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-DARCH_PORTDUINO", "-I", str(tmp),
                   "-I", str(ROOT / "src"), str(ROOT / "src/horizon/HorizonMap.cpp"), str(tmp / "main.cpp"), "-o", str(binary)]
            built = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == "__main__":
    unittest.main()
