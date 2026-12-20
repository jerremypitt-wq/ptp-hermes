"""Run actual HorizonView send/time methods against a simulated IHzRadioTx.

The extracted methods use a fake view, clock, store and transport; there is no
ESP32, real device-ui, filesystem, encryption or radio in this host test.
"""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SOURCE = (ROOT / "src/horizon/HorizonView.cpp").read_text(encoding="utf-8")
HARNESS = ROOT / "tools/tests/fixtures/radio_boundary/view_harness.cpp"


def function(name):
    start = SOURCE.index(name + "(")
    start = SOURCE.rfind("\n", 0, start) + 1
    return SOURCE[start:SOURCE.index("\n}\n", start) + 3]


class RadioViewRuntime(unittest.TestCase):
    def test_real_view_methods_against_simulated_transport(self):
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ is not installed")
        names = ("truncate230", "HorizonView::clearTransportHistory", "HorizonView::sendChannelRaw",
                 "HorizonView::sendChannelMessage", "HorizonView::broadcastTimeSync", "HorizonView::handleTimeSync",
                 "HorizonView::onRadioPrivatePayload", "HorizonView::handleTimeSyncPayload", "HorizonView::mapSendDmRaw",
                 "HorizonView::sendDirectMessage", "HorizonView::handleTextDelivery", "HorizonView::expirePendingTexts",
                 "HorizonView::postWalletNotice")
        methods = "\n".join(function(name) for name in names)
        template = HARNESS.read_text(encoding="utf-8")
        self.assertEqual(template.count("// @ACTUAL_METHODS@"), 1)
        with tempfile.TemporaryDirectory(prefix="gm-radio-view-") as directory:
            src = Path(directory) / "main.cpp"
            binary = Path(directory) / "test"
            src.write_text(template.replace("// @ACTUAL_METHODS@", methods), encoding="utf-8")
            built = subprocess.run([cxx, "-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror",
                                    "-I", str(HARNESS.parent), "-I", str(ROOT / "src"),
                                    str(ROOT / "src/horizon/HorizonMeshtasticRx.cpp"), str(src), "-o", str(binary)],
                                   capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == "__main__":
    unittest.main()
