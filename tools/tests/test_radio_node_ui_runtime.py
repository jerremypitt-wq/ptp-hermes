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
    def test_contacts_and_view_queries_use_neutral_node_source(self):
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ unavailable")
        first = HEADER.index("    bool findNode(uint32_t id, HzNodeInfo &out) const")
        accessors = HEADER[first:HEADER.index("    HorizonUI *getUI(", first)]
        start = CHAT.index("void HorizonUI::rebuildContactsList(")
        loop_start = CHAT.index("    view->forEachNode(", start)
        loop = CHAT[loop_start:CHAT.index("\n    });", loop_start) + len("\n    });")]
        sort_start = CHAT.index("    std::sort(rows.begin()", loop_start)
        sort = CHAT[sort_start:CHAT.index("\n    });", sort_start) + len("\n    });")]
        names = ("HorizonView::nodeLongName", "HorizonView::nodeShortName", "HorizonView::displayName",
                 "HorizonView::isNodeHeardWithin", "HorizonView::isNodeOnline", "HorizonView::onlineCount",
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
