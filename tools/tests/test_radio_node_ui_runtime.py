"""Run the real contact filtering and node-view methods against a fake source.

No LVGL display, Meshtastic radio, NodeStore persistence or ESP32 is involved.
"""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
VIEW = (ROOT / "src/horizon/HorizonView.cpp").read_text(encoding="utf-8")
HEADER = (ROOT / "src/horizon/HorizonView.h").read_text(encoding="utf-8")
CHAT = (ROOT / "src/horizon/HorizonChatUI.cpp").read_text(encoding="utf-8")
FIXTURE = ROOT / "tools/tests/fixtures/radio_boundary/node_ui_harness.cpp"


def function(name):
    start = VIEW.index(name + "(")
    start = VIEW.rfind("\n", 0, start) + 1
    return VIEW[start:VIEW.index("\n}\n", start) + 3]


class NodeUIRuntime(unittest.TestCase):
    def test_live_age_in_contact_list_and_both_cards(self):
        core = (ROOT / 'src/horizon/HorizonUI.cpp').read_text(encoding="utf-8")
        ui = (ROOT / 'src/horizon/HorizonUI.h').read_text(encoding="utf-8")
        fields = ui[ui.index("    struct ContactRow {"):ui.index("    void showContactCard(")]
        def body(name):
            start = core.index('void HorizonUI::' + name + '(')
            return core[start:core.index('\n}', start) + 2]
        start = core.index('void setStatusText(')
        status_text = core[start:core.index('\n}', start) + 2]
        source = r"""
#include "horizon/HzNodeActivity.h"
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#define gsnprintf snprintf
#define gvsnprintf vsnprintf
const char *gmTr(const char *s){return s;}
struct lv_obj_t { std::string text; unsigned changes=0; };
const char *lv_label_get_text(lv_obj_t *label){return label->text.c_str();}
void lv_label_set_text(lv_obj_t *label,const char *text){label->text=text; ++label->changes;}
""" + status_text + r"""
struct HzNodeInfo {uint32_t lastHeard=2000000; bool hasSignal=true; float snr=-2;};
struct View {
    unsigned reads=0;
    bool present=true;
    HzNodeInfo info;
    bool findNode(uint32_t,HzNodeInfo &out){++reads;out=info;return present;}
};
enum class Screen {CONTACT_CARD,CONTACTS};
struct HorizonUI {
    View *view=nullptr;
    Screen current=Screen::CONTACTS;
    uint32_t cardNode=42;
    lv_obj_t *chatSub=nullptr;
    void fmtLastHeard(uint32_t,uint32_t,char *,size_t);
""" + fields + "};\n" + body("fmtLastHeard") + body("refreshContactTimes") + r"""
int main() {
    View view;
    HorizonUI ui;
    ui.view=&view;
    constexpr uint32_t t=2000000;
    lv_obj_t age, snr, row{"сейчас · SNR -2.0"}, header;
    ui.cardHeard=&age; ui.cardSnr=&snr; ui.chatSub=&header;
    ui.contactRows.push_back({42,t,false,true,-2,&row});
    ui.rowTextRefresh.reset(t); ui.rowTextRefresh.watchText(t);
    ui.refreshContactTimes({t,900},true);
    assert(age.text=="сейчас" && snr.text=="-2.0");
    for(unsigned i=1;i<90;++i) ui.refreshContactTimes({t+i,900},false);
    assert(view.reads==1 && row.changes==0);
    ui.refreshContactTimes({t+90,900},false);
    assert(age.text=="1 мин назад" && row.text=="1 мин назад · SNR -2.0" && header.text.empty());
    ui.contactRows.clear();
    ui.refreshContactTimes({t+601,900},false);
    assert(age.text=="10 мин назад" && row.changes==1);
    ui.current=Screen::CONTACT_CARD;
    ui.refreshContactTimes({t+900,900},true);
    assert(header.text=="0x0000002A · в сети");
    ui.refreshContactTimes({t+901,900},false);
    assert(header.text=="0x0000002A · 15 мин назад");
    view.info.lastHeard=t+902;
    ui.refreshContactTimes({t+902,900},true);
    assert(age.text=="сейчас" && header.text=="0x0000002A · в сети");
    view.present=false;
    ui.refreshContactTimes({t+903,900},true);
    assert(age.text=="не слышно" && snr.text=="—");
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'age'
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Wformat-security', '-Werror', '-I', str(ROOT/'src'),
                            '-x', 'c++', '-', '-o', str(exe)], input=source, text=True, check=True)
            subprocess.run([str(exe)], check=True)

    def test_contacts_and_view_queries_use_neutral_node_source(self):
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ unavailable")
        first = HEADER.index("    bool findNode(uint32_t id, HzNodeInfo &out) const")
        accessors = HEADER[first:HEADER.index("    HorizonUI *getUI(", first)]
        start = CHAT.index("void HorizonUI::rebuildContactsList(")
        loop_start = CHAT.index("    const auto activity = view->nodeActivity();", start)
        loop = CHAT[loop_start:CHAT.index("\n    });", loop_start) + len("\n    });")]
        sort_start = CHAT.index("    std::sort(rows.begin()", loop_start)
        sort = CHAT[sort_start:CHAT.index("\n    });", sort_start) + len("\n    });")]
        names = ("HorizonView::nodeLongName", "HorizonView::nodeShortName", "HorizonView::displayName",
                 "HorizonView::nodeActivity", "HorizonView::onlineCount",
                 "HorizonView::nodeCount", "HorizonView::nodeChannel", "HorizonView::nodeHopLimit")
        template = FIXTURE.read_text(encoding="utf-8")
        for marker in ("// @SOURCE_ACCESSORS@", "// @CONTACT_LOOP@", "// @CONTACT_SORT@", "// @ACTUAL_METHODS@"):
            self.assertEqual(template.count(marker), 1)
        source = (template.replace("// @SOURCE_ACCESSORS@", accessors)
                  .replace("// @CONTACT_LOOP@", loop)
                  .replace("// @CONTACT_SORT@", sort)
                  .replace("// @ACTUAL_METHODS@", "\n".join(function(name) for name in names)))
        with tempfile.TemporaryDirectory(prefix="gm-node-ui-") as directory:
            tmp = Path(directory)
            (tmp / "test.cpp").write_text(source, encoding="utf-8")
            built = subprocess.run([cxx, "-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror",
                                    "-I", str(ROOT / "src"), str(tmp / "test.cpp"), "-o", str(tmp / "test")],
                                   capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            result = subprocess.run([str(tmp / "test")], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == "__main__":
    unittest.main()
