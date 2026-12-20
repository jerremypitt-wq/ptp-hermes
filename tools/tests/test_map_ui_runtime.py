"""Execute real map rendering and transactional tab selection with host doubles.

This does not simulate LVGL's layout, touch hardware, PSRAM or the ESP filesystem.
"""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/build/tests"))
from test_persisted_files_runtime import FS_STUB  # noqa: E402

MAP_UI = (ROOT / "src/horizon/HorizonMapUI.cpp").read_text(encoding="utf-8")
CORE_UI = (ROOT / "src/horizon/HorizonUI.cpp").read_text(encoding="utf-8")


def function(src, name):
    start = src.index(name + "(")
    start = src.rfind("\n", 0, start) + 1
    return src[start:src.index("\n}\n", start) + 3]


def structs():
    start = MAP_UI.index("struct GmMapMarker {")
    end = MAP_UI.index("\nnamespace {\n// Индекс списка", start)
    return MAP_UI[start:end]


COMMON = r'''#include "PortduinoFS.h"
#include "horizon/HorizonMap.h"
#include <cassert>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#define ILOG_INFO(...) ((void)0)
#define ILOG_ERROR(...) ((void)0)
bool failNextAlloc = false;
void *testAlloc(size_t n) { if (failNextAlloc) { failNextAlloc = false; return nullptr; } return malloc(n); }
#define HZMAP_ALLOC(n) testAlloc(n)
fs::FS PortduinoFS;
static fs::FS &mapFs = PortduinoFS;
constexpr int kMinMapUnit = 160, kMaxMapUnit = 320, kOldMapW = 480, kOldMapH = 320;
constexpr int kPrevMapW = 800, kPrevMapH = 480;
struct lv_obj_t { bool valid = true, hidden = false; int x = 0, y = 0, w = 0, h = 0; };
constexpr int LV_OBJ_FLAG_HIDDEN = 1;
void lv_obj_add_flag(lv_obj_t *o, int) { o->hidden = true; }
void lv_obj_remove_flag(lv_obj_t *o, int) { o->hidden = false; }
void lv_obj_set_pos(lv_obj_t *o, int x, int y) { o->x = x; o->y = y; }
void lv_obj_set_size(lv_obj_t *o, int w, int h) { o->w = w; o->h = h; }
struct lv_image_dsc_t { int unused = 0; };
bool lv_obj_is_valid(lv_obj_t *o) { return o && o->valid; }
void lv_obj_invalidate(lv_obj_t *) {}
uint32_t millis() { return 1000; }
'''

DECLS = r'''
struct HorizonView {
    GmMapStore map;
    GmMapStore &getMapStore() { return map; }
};
class HorizonUI {
public:
    HorizonView *view;
    GmMapUi *mapUi = nullptr;
    std::string message;
    explicit HorizonUI(HorizonView *v) : view(v) {}
    void toast(const char *fmt, ...) { message = fmt; }
    bool mapSelectTab(uint8_t id);
};
'''

MAIN = r'''
static std::string image(size_t pixels, uint16_t color) {
    std::vector<uint16_t> data(pixels, color);
    return std::string(reinterpret_cast<char *>(data.data()), data.size() * 2);
}
int main() {
    {
        GmMapUi viewport;
        viewport.mapW = 1001; viewport.mapH = 601; viewport.viewW = 480; viewport.viewH = 320;
        viewport.ox = 300; viewport.oy = 200;
        lv_obj_t dot, ring;
        viewport.dots.push_back({&dot, 500, 500, &ring, 50.0f});
        moveMarkers(&viewport);
        assert(ring.w == 100 && ring.h == 100 && ring.x == 150 && ring.y == 50);
        viewport.scale = 2;
        moveMarkers(&viewport);
        assert(ring.w == 200 && ring.h == 200 && ring.x == 300 && ring.y == 100);
        viewport.ox = 530;
        moveMarkers(&viewport);
        assert(dot.hidden && !ring.hidden && ring.x == -160);
        viewport.ox = 560;
        moveMarkers(&viewport);
        assert(dot.hidden && ring.hidden);
    }
    PortduinoFS.seed("/gmmap/tabs.csv", "0|Ground\n3|Upper\n");
    PortduinoFS.seed("/gmmap/map.rgb565", image(480 * 320, 0x1111));
    PortduinoFS.seed("/gmmap/map3.rgb565", image(480 * 320, 0x3456));
    HorizonView view; view.map.loadAll();
    HorizonUI ui(&view);
    GmMapUi m; ui.mapUi = &m; m.tab = 0; m.mapReady = true; m.frameReady = true;
    m.mapW = 480; m.mapH = 320; m.viewW = 480; m.viewH = 320; m.scale = 1;
    m.viewBuf = static_cast<uint8_t *>(malloc(480 * 320 * 2));
    m.mapBuf = static_cast<uint8_t *>(malloc(16));
    memset(m.viewBuf, 0xa5, 480 * 320 * 2);
    uint8_t *frame = m.viewBuf, *cache = m.mapBuf;
    lv_obj_t live; m.img = &live;
    assert(!ui.mapSelectTab(200));
    assert(m.viewBuf == frame && m.mapBuf == cache && m.tab == 0);
    // A valid-size file may still fail during the full-file preflight.
    PortduinoFS.failReads.insert("/gmmap/map3.rgb565");
    assert(!ui.mapSelectTab(3));
    PortduinoFS.failReads.clear();
    failNextAlloc = true;
    assert(!ui.mapSelectTab(3));
    // Preflight succeeds, but opening the stream for the new frame fails.
    PortduinoFS.failFromOpen["/gmmap/map3.rgb565"] = PortduinoFS.opens["/gmmap/map3.rgb565"] + 2;
    assert(!ui.mapSelectTab(3));
    PortduinoFS.failFromOpen.clear();
    assert(m.tab == 0 && m.viewBuf == frame && m.mapBuf == cache && m.img == &live);
    assert(frame[0] == 0xa5 && frame[480 * 320 * 2 - 1] == 0xa5 && m.frameReady);
    assert(ui.mapSelectTab(3));
    assert(m.tab == 3 && m.mapReady && m.frameReady && m.img == &live && m.viewBuf == frame);
    assert(m.mapBuf == nullptr && reinterpret_cast<uint16_t *>(frame)[0] == 0x3456);
    assert(reinterpret_cast<uint16_t *>(frame)[480 * 320 - 1] == 0x3456);
    assert(ui.mapSelectTab(0));
    assert(m.tab == 0 && m.viewBuf == frame && reinterpret_cast<uint16_t *>(frame)[0] == 0x1111);
    free(m.mapBuf); free(m.previewBuf); free(m.viewBuf);

    // Preview is 5:3 but represents a 3:2 map: X/Y must scale separately.
    GmMapUi raster; lv_obj_t obj; raster.img = &obj;
    raster.mapW = 960; raster.mapH = 640; raster.previewW = 800; raster.previewH = 480;
    raster.viewW = 800; raster.viewH = 480; raster.scale = 800.0f / 960.0f; raster.oy = 32;
    std::vector<uint16_t> preview(800 * 480), out(800 * 480);
    for (int y = 0; y < 480; ++y) for (int x = 0; x < 800; ++x)
        preview[y * 800 + x] = static_cast<uint16_t>((y << 6) | (x / 16));
    raster.previewBuf = reinterpret_cast<uint8_t *>(preview.data());
    raster.viewBuf = reinterpret_cast<uint8_t *>(out.data());
    assert(renderView(&raster));
    for (int y : {0, 100, 239, 479}) for (int x : {0, 123, 400, 799}) {
        int ey = static_cast<int>((raster.oy + y / raster.scale) * 480.0f / 640.0f);
        int ex = static_cast<int>((raster.ox + x / raster.scale) * 800.0f / 960.0f);
        uint16_t px = out[y * 800 + x];
        assert((px >> 6) == ey && (px & 63) == ex / 16);
    }
}
'''


class MapUiRuntime(unittest.TestCase):
    def test_real_tab_selection_and_raster(self):
        compiler = shutil.which("g++")
        if not compiler:
            self.skipTest("g++ not installed")
        sources = [function(MAP_UI, n) for n in ("rndPx", "moveMarkers", "readMapFile", "clampView", "renderView", "HorizonUI::mapSelectTab")]
        with tempfile.TemporaryDirectory(prefix="gm-map-ui-") as directory:
            tmp = Path(directory)
            (tmp / "PortduinoFS.h").write_text(FS_STUB, encoding="utf-8")
            (tmp / "util").mkdir()
            (tmp / "util/ILog.h").write_text('#pragma once\n#define ILOG_INFO(...) ((void)0)\n#define ILOG_ERROR(...) ((void)0)\n')
            (tmp / "main.cpp").write_text(COMMON + structs() + DECLS + "\n".join(sources) + MAIN, encoding="utf-8")
            binary = tmp / "test"
            cmd = [compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-DARCH_PORTDUINO", "-I", str(tmp),
                   "-I", str(ROOT / "src"), str(ROOT / "src/horizon/HorizonMap.cpp"), str(tmp / "main.cpp"), "-o", str(binary)]
            built = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stderr)

    def test_cleanup_and_lock_are_wired(self):
        clear = function(CORE_UI, "HorizonUI::clearScreen")
        self.assertLess(clear.index("lv_obj_delete(old)"), clear.index("mapCleanup()"))
        toast = function(CORE_UI, "HorizonUI::toast")
        self.assertIn("current == Screen::LOCK", toast)
        self.assertIn("gvsnprintf(buf, sizeof(buf), fmt, ap)", toast)
        self.assertIn("(lv_label_set_text)(toastLabel, buf)", toast)
        self.assertIn("current == Screen::LOCK", function(CORE_UI, "HorizonUI::onMessage"))


if __name__ == "__main__":
    unittest.main()
