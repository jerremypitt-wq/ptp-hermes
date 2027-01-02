"""Exercise the real outgoing adapter and the legacy GMT1 codec on a host.

This is not a firmware build, a native HzMesh implementation or a radio test.
The device-ui/NodeStore stubs model the signatures of the two pinned variants.
"""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
FIXTURES = ROOT / "tools/tests/fixtures/radio_boundary"


class RadioBoundaryRuntime(unittest.TestCase):
    def test_actual_adapter_across_profiles_and_build_flavors(self):
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ is not installed")
        with tempfile.TemporaryDirectory(prefix="gm-radio-boundary-") as directory:
            for panel in ("35", "50", "70"):
                for firmware in (False, True):
                    with self.subTest(panel=panel, firmware=firmware):
                        binary = Path(directory) / f"radio-{panel}-{int(firmware)}"
                        cmd = [cxx, "-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror",
                               "-DARDUINO_ARCH_ESP32", f"-DHORIZON_PANEL_{panel}", "-I", str(FIXTURES),
                               "-I", str(ROOT / "src"), str(ROOT / "src/horizon/HorizonMeshtasticRadio.cpp"),
                               str(FIXTURES / "adapter.cpp"), "-o", str(binary)]
                        cmd.insert(6, "-DHORIZON_PACKET_LINK" if firmware else "-DARCH_ESP32")
                        built = subprocess.run(cmd, capture_output=True, text=True)
                        self.assertEqual(built.returncode, 0, built.stderr)
                        result = subprocess.run([str(binary)], capture_output=True, text=True)
                        self.assertEqual(result.returncode, 0, result.stderr)

    def test_view_routes_messages_through_the_boundary(self):
        source = (ROOT / "src/horizon/HorizonView.cpp").read_text(encoding="utf-8")
        header = (ROOT / "src/horizon/HorizonView.h").read_text(encoding="utf-8")
        settings = (ROOT / "src/horizon/HorizonSetupUI.cpp").read_text(encoding="utf-8")
        interface = (ROOT / "src/horizon/IHzRadioTx.h").read_text(encoding="utf-8")
        adapter_header = (ROOT / "src/horizon/HorizonMeshtasticRadio.h").read_text(encoding="utf-8")
        self.assertNotIn("bindNodeStore", source + adapter_header)
        self.assertIn("NodeStore nodes_", adapter_header)
        self.assertNotIn("NodeStore", header)
        self.assertIn("radioTx = adapter", source)
        self.assertEqual(source.count("radioTx->sendChannelText("), 1)
        self.assertEqual(source.count("radioTx->sendDirectText("), 2)
        self.assertEqual(source.count("radioTx->broadcastTime("), 1)
        self.assertNotIn("controller->sendTextMessage(", source)
        self.assertNotIn("getController(", header + settings)
        self.assertEqual(settings.count("clearTransportHistory()"), 2)
        self.assertIn('"Meshtastic · %s"', settings)
        self.assertNotIn('"Сеть HzMesh · язык: %s"', settings)
        self.assertNotIn("meshtastic_", interface)
        self.assertNotIn('"graphics/', interface)

    def test_private_chat_warning_stays_visible_instead_of_security_claim(self):
        chat = (ROOT / "src/horizon/HorizonChatUI.cpp").read_text(encoding="utf-8")
        ui = (ROOT / "src/horizon/HorizonUI.cpp").read_text(encoding="utf-8")
        build = chat[chat.index("void HorizonUI::buildChat(void)"):chat.index("// ---------------- навигация")]
        self.assertIn('gsnprintf(sub, sizeof(sub), "Защита не подтверждена")', build)
        self.assertIn("if (!chatIsChannel && chatSub)", build)
        self.assertIn("HorizonTheme::current().text", build)
        self.assertIn("view->channelIsLocked(chatCh)", build)  # lock is channel-only
        self.assertNotIn("lv_label_set_text(chatSub, buf)", ui)  # node refresh cannot overwrite warning

    def test_real_header_checks_follow_project_pins(self):
        script = (ROOT / "tools/tests/check_radio_real_headers.sh").read_text(encoding="utf-8")
        overlay = (ROOT / "fw/overlay.py").read_text(encoding="utf-8")
        firmware_ci = (ROOT / ".github/workflows/horizon-firmware-build.yml").read_text(encoding="utf-8")
        standalone = (ROOT / "platformio.ini").read_text(encoding="utf-8")
        patterns = (
            (overlay, r'DEVICEUI_PIN\s*=\s*"([0-9a-f]{40})"'),
            (firmware_ci, r'if \[ "\$revision" != \'([0-9a-f]{40})\' \]'),
            (standalone, r'device-ui#([0-9a-f]{40})'),
        )
        for text, pattern in patterns:
            match = re.search(pattern, text)
            self.assertIsNotNone(match, pattern)
            self.assertIn(match.group(1), script, f"header check is not using project pin {match.group(1)}")


if __name__ == "__main__":
    unittest.main()
