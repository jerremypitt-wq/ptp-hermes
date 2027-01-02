"""Exercise the actual master-settings battery subtitle with host doubles.

This catches the UTF-8 buffer boundary; it is not an LVGL or device test.
"""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

HARNESS = r'''
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#define gsnprintf std::snprintf
#define LV_OPA_TRANSP 0
#define LV_PART_MAIN 0
#define LV_FLEX_FLOW_COLUMN 0
#define LV_EVENT_CLICKED 0
struct lv_obj_t {};
void lv_obj_set_style_bg_opa(lv_obj_t *, int, int) {}
void lv_obj_set_style_border_width(lv_obj_t *, int, int) {}
void lv_obj_set_flex_flow(lv_obj_t *, int) {}
void lv_obj_remove_event_cb(lv_obj_t *, void (*)(void *)) {}
void lv_obj_add_event_cb(lv_obj_t *, void (*)(void *), int, void *) {}
struct HorizonConfig {
    unsigned generalCh = 0, groupCh = 1, announceCh = 2;
    bool lockEnabled = false;
    static HorizonConfig &instance() { static HorizonConfig cfg; return cfg; }
};
struct HorizonView { int mv = 0; int batteryMv() const { return mv; } };
struct HorizonUI {
    enum class SetSel { MASTER };
    HorizonView *view;
    int current = 0;
    std::string batteryText;
    bool setTwoPane() { return true; }
    int screenFor(SetSel) { return 0; }
    void openSetScreen(SetSel, const char *, const char *) {}
    lv_obj_t *setBody() { static lv_obj_t obj; return &obj; }
    lv_obj_t *rowButton(lv_obj_t *, const char *, const char *subtitle, int id) {
        if (id == 6) batteryText = subtitle;
        return setBody();
    }
    static void cbRow(void *) {}
    static void cbMasterRow(void *) {}
    void buildSetMaster();
};
'''

MAIN = r'''
int main() {
    HorizonView view;
    HorizonUI ui{&view};
    ui.buildSetMaster();
    assert(ui.batteryText == "замер не найден");
    view.mv = 4120;
    ui.buildSetMaster();
    assert(ui.batteryText == "4.12 В");
}
'''


class MasterBatteryLabel(unittest.TestCase):
    def test_missing_and_present_measurement_fit_and_display(self):
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ unavailable")
        source = (ROOT / "src/horizon/HorizonSetupUI.cpp").read_text(encoding="utf-8")
        start = source.index("void HorizonUI::buildSetMaster(void)")
        method = source[start:source.index("\n}\n", start) + 3]
        # Check bytes, not Cyrillic character count. Injecting this assertion
        # into the actual function catches both a too-small strcpy destination
        # and a too-small string initializer at compilation time.
        declaration = re.search(r"\bchar\s+vbsub\[[^\]]+\](?:\s*=\s*[^;]+)?;", method)
        self.assertIsNotNone(declaration, "battery subtitle buffer not found")
        method = (method[:declaration.end()] +
                  '\nstatic_assert(sizeof(vbsub) >= sizeof("замер не найден"), "UTF-8 subtitle overflow");' +
                  method[declaration.end():])
        with tempfile.TemporaryDirectory(prefix="gm-battery-label-") as directory:
            tmp = Path(directory)
            code, binary = tmp / "test.cpp", tmp / "test"
            code.write_text(HARNESS + method + MAIN, encoding="utf-8")
            result = subprocess.run([cxx, "-std=c++17", "-O2", str(code), "-o", str(binary)],
                                    text=True, capture_output=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            run = subprocess.run([str(binary)], cwd=tmp, text=True, capture_output=True)
            self.assertEqual(run.returncode, 0, run.stderr)


if __name__ == "__main__":
    unittest.main()
