"""Execute the actual receive/view callbacks with a simulated Meshtastic radio.

Tests one callback sequence, timestamps, replay, the actual dossier parser,
map dispatch, GMT1 and node observations. Map handlers here are doubles; map
storage and fragments are exercised separately by test_map_radio_runtime.py.
This is not a firmware build, actual encryption, radio or hardware test.
"""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
FIXTURES = ROOT / "tools/tests/fixtures/radio_boundary"
SOURCE = (ROOT / "src/horizon/HorizonView.cpp").read_text(encoding="utf-8")


def function(name):
    start = SOURCE.index(name + "(")
    start = SOURCE.rfind("\n", 0, start) + 1
    return SOURCE[start:SOURCE.index("\n}\n", start) + 3]


class ReceiveRuntime(unittest.TestCase):
    def test_actual_receive_paths_across_current_profiles(self):
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ unavailable")
        names = ("HorizonView::packetReceived", "HorizonView::newMessage", "HorizonView::onRadioText",
                 "HorizonView::restoreMessage", "HorizonView::handleTimeSync", "HorizonView::onRadioPrivatePayload",
                 "HorizonView::handleTimeSyncPayload", "HorizonView::recordLiveContact", "HorizonView::handleDossierBeacon", "HorizonView::updatePosition",
                 "HorizonView::onRadioPosition", "HorizonView::onRadioMetrics",
                 "HorizonView::updateSignalStrength", "HorizonView::onRadioSignal", "HorizonView::updateHopsAway",
                 "HorizonView::onRadioHops", "HorizonView::updateLastHeard", "HorizonView::onRadioHeard")
        methods = "\n".join(function(name) for name in names)
        template = (FIXTURES / "receive_harness.cpp").read_text(encoding="utf-8")
        self.assertEqual(template.count("// @ACTUAL_METHODS@"), 1)
        with tempfile.TemporaryDirectory(prefix="gm-receive-") as directory:
            tmp = Path(directory)
            source = tmp / "test.cpp"
            source.write_text(template.replace("// @ACTUAL_METHODS@", methods), encoding="utf-8")
            for panel in ("35", "50"):
                for firmware in (False, True):
                    with self.subTest(panel=panel, firmware=firmware):
                        binary = tmp / f"rx-{panel}-{int(firmware)}"
                        cmd = [cxx, "-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror",
                               "-DARDUINO_ARCH_ESP32", f"-DHORIZON_PANEL_{panel}",
                               *(["-DHORIZON_PACKET_LINK", "-DHORIZON_ENABLE_MESHTASTIC_AUTH_CONTEXT"] if firmware else ["-DARCH_ESP32"]),
                               "-I", str(FIXTURES), "-I", str(ROOT / "src"),
                               str(ROOT / "src/horizon/HorizonMeshtasticRx.cpp"), str(source), "-o", str(binary)]
                        built = subprocess.run(cmd, capture_output=True, text=True)
                        self.assertEqual(built.returncode, 0, built.stderr)
                        result = subprocess.run([str(binary)], capture_output=True, text=True)
                        self.assertEqual(result.returncode, 0, result.stderr)

    def test_adapter_forwards_fields_and_guards_decoded_payload(self):
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ unavailable")
        with tempfile.TemporaryDirectory(prefix="gm-rx-adapter-") as directory:
            for panel in ("35", "50"):
                for firmware in (False, True):
                    with self.subTest(panel=panel, firmware=firmware):
                        binary = Path(directory) / f"adapter-{panel}-{int(firmware)}"
                        cmd = [cxx, "-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror",
                               "-DARDUINO_ARCH_ESP32", f"-DHORIZON_PANEL_{panel}",
                               "-DHORIZON_PACKET_LINK" if firmware else "-DARCH_ESP32",
                               "-I", str(FIXTURES), "-I", str(ROOT / "src"),
                               str(ROOT / "src/horizon/HorizonMeshtasticRx.cpp"),
                               str(FIXTURES / "receive_adapter.cpp"), "-o", str(binary)]
                        built = subprocess.run(cmd, capture_output=True, text=True)
                        self.assertEqual(built.returncode, 0, built.stderr)
                        result = subprocess.run([str(binary)], capture_output=True, text=True)
                        self.assertEqual(result.returncode, 0, result.stderr)

    def test_boundary_and_ui_do_not_depend_on_noderecord(self):
        for name in ("IHzRadioRx.h", "IHzNodeSource.h"):
            header = (ROOT / "src/horizon" / name).read_text(encoding="utf-8")
            self.assertNotIn("meshtastic_", header)
            self.assertNotIn('"graphics/', header)
        for name in ("HorizonChatUI.cpp", "HorizonToolsUI.cpp", "HorizonUI.cpp"):
            ui = (ROOT / "src/horizon" / name).read_text(encoding="utf-8")
            self.assertNotIn("NodeRecord", ui)
            self.assertNotIn("getNodes()", ui)
        packet = function("HorizonView::packetReceived")
        self.assertNotIn("onRadioText(", packet)
        self.assertNotIn("newMessage(", packet)
        self.assertIn("MeshtasticView::packetReceived(p)", packet)
        self.assertIn("nodeSource = adapter", SOURCE)


if __name__ == "__main__":
    unittest.main()
