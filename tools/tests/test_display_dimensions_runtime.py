"""Check the actual view factory's driver dimensions using host doubles.

This does not validate LVGL, the physical panel, or the ESP firmware build.
"""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SOURCE = (ROOT / "src/horizon/HorizonView.cpp").read_text(encoding="utf-8")


def view_factory():
    start = SOURCE.index("HorizonView &HorizonView::instance(void)")
    return SOURCE[start:SOURCE.index("\n}\n", start) + 3]


HARNESS = r'''
#include "horizon/HorizonBoard.h"
#include <cassert>
#include <cstdint>
#include "Wire.h"
#define ILOG_INFO(...) ((void)0)
TwoWire Wire, Wire1;
namespace HorizonI2cBus { bool begin(){return true;} }
namespace HorizonPanelCtrl {
int16_t width() { return HorizonBoard::nativeWidth(); }
int16_t height() { return HorizonBoard::nativeHeight(); }
}
struct HorizonConfig {
    int orientation = 0, lang = 0, loads = 0;
    void load() { ++loads; }
    static HorizonConfig &instance() { static HorizonConfig cfg; return cfg; }
};
struct HorizonLang {
    enum Lang { RUSSIAN = 0 };
    static void set(Lang) {}
};
struct DisplayDriver { uint16_t width, height; };
DisplayDriver *horizonCreateDisplayDriver(uint16_t width, uint16_t height) {
    return new DisplayDriver{width, height};
}
struct HorizonView {
    static HorizonView *gui;
    static HorizonView &instance();
    DisplayDriver *driver;
    HorizonView(void *, DisplayDriver *d) : driver(d) {}
    ~HorizonView() { delete driver; }
};
HorizonView *HorizonView::gui = nullptr;
'''

MAIN = r'''
int main() {
    auto &cfg = HorizonConfig::instance();
    for (int orientation = 0; orientation <= 1; ++orientation) {
        cfg.orientation = orientation;
        auto &view = HorizonView::instance();
        assert(&view == &HorizonView::instance());
        assert(cfg.loads == orientation + 1);
#if HORIZON_PANEL_RGB
        // Even a saved portrait preference from another device is ignored.
        assert(view.driver->width == 800 && view.driver->height == 480);
#else
        assert(view.driver->width == (orientation ? 320 : 480));
        assert(view.driver->height == (orientation ? 480 : 320));
#endif
        delete HorizonView::gui;
        HorizonView::gui = nullptr;
    }
}
'''

WIRE = r'''#pragma once
#include <cstdint>
struct TwoWire {
    bool begin(int, int, int) { return true; }
    void end() {}
    void beginTransmission(uint8_t) {}
    int endTransmission() { return 0; }
};
extern TwoWire Wire, Wire1;
'''


class DisplayDimensions(unittest.TestCase):
    def test_35_menu_metrics_match_both_orientations(self):
        board = (ROOT / "src/horizon/HorizonBoard.cpp").read_text(encoding="utf-8")
        ui = (ROOT / "src/horizon/HorizonUI.cpp").read_text(encoding="utf-8")
        self.assertIn("m.menuCols = (w > h) ? 4 : 2;", board)
        self.assertIn("m.menuRows = (w > h) ? 2 : 4;", board)
        self.assertIn("const int cols = m.menuCols;", ui)
        self.assertIn("if (m.menuCols == 2)", ui)
        self.assertNotIn("isPortrait() ? m.menuRows : m.menuCols", ui)

    def test_wide_status_bar_groups_size_to_their_contents(self):
        ui = (ROOT / "src/horizon/HorizonUI.cpp").read_text(encoding="utf-8")
        status = ui.split("HorizonUI::addStatusBar(", 1)[1].split("void HorizonUI::refreshStatus", 1)[0]
        self.assertIn("lv_obj_set_size(g, LV_SIZE_CONTENT, LV_SIZE_CONTENT);", status)
        self.assertIn("stBattIcon = HorizonTheme::icon(gb, HorizonIcon::Battery", status)
        self.assertIn("stBatt = lv_label_create(gb);", status)

    def test_compact_settings_reserve_footer_space(self):
        ui = (ROOT / "src/horizon/HorizonSetupUI.cpp").read_text(encoding="utf-8")
        header = (ROOT / "src/horizon/HorizonUI.h").read_text(encoding="utf-8")
        self.assertIn("setBody(bool reserveFooter = false)", header)
        self.assertIn("reserveFooter ? 56 : 2", ui)
        for name in ("buildSetChannelDetail", "buildSetDevice", "buildSetBattery", "buildSetPin"):
            start = ui.index(f"void HorizonUI::{name}(void)")
            end = ui.find("\nvoid HorizonUI::", start + 1)
            body = ui[start:end if end >= 0 else len(ui)]
            self.assertIn("setBody(true)", body, name)

    def test_custom_channel_psk_is_preserved_by_default(self):
        ui = (ROOT / "src/horizon/HorizonSetupUI.cpp").read_text(encoding="utf-8")
        self.assertIn('strcat(opts, "Не менять (текущий)")', ui)
        self.assertIn("return kSimpleKeyCount; // пользовательский PSK: по умолчанию не менять", ui)
        self.assertIn("if (key == kSimpleKeyCount)", ui)
        self.assertIn("key = 0xFF", ui)

    def test_time_apply_reopens_section_instead_of_appending_duplicate_widgets(self):
        ui = (ROOT / "src/horizon/HorizonSetupUI.cpp").read_text(encoding="utf-8")
        start = ui.index("void HorizonUI::cbTimeApply(lv_event_t *e)")
        end = ui.find("\\nvoid HorizonUI::", start + 1)
        callback = ui[start:end]
        self.assertIn("self->settingsOpen(SetSel::TIME);", callback)
        self.assertNotIn("self->buildSetTime();", callback)

    def test_view_factory_dimensions_for_each_panel_and_orientation(self):
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ unavailable")
        with tempfile.TemporaryDirectory(prefix="gm-view-dimensions-") as directory:
            tmp = Path(directory)
            (tmp / "Wire.h").write_text(WIRE, encoding="utf-8")
            (tmp / "util").mkdir()
            (tmp / "util/ILog.h").write_text("#pragma once\n#define ILOG_INFO(...) ((void)0)\n#define ILOG_ERROR(...) ((void)0)\n", encoding="utf-8")
            source = tmp / "test.cpp"
            source.write_text(HARNESS + view_factory() + MAIN, encoding="utf-8")
            for panel in ("35", "50", "70"):
                with self.subTest(panel=panel):
                    binary = tmp / ("view" + panel)
                    cmd = [cxx, "-std=c++17", f"-DHORIZON_PANEL_{panel}",
                           "-I", str(tmp), "-I", str(ROOT / "src"), str(source),
                           str(ROOT / "src/horizon/HorizonBoard.cpp"), "-o", str(binary)]
                    compiled = subprocess.run(cmd, text=True, capture_output=True)
                    self.assertEqual(compiled.returncode, 0, compiled.stderr)
                    run = subprocess.run([str(binary)], text=True, capture_output=True)
                    self.assertEqual(run.returncode, 0, run.stderr)


if __name__ == "__main__":
    unittest.main()
