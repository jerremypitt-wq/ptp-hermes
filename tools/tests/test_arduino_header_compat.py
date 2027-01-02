"""Compile the actual UI header with the ESP32 Arduino macro namespace.

ESP32 Arduino 3.3.11 defines DISPLAY before HorizonUI.h is parsed. These
host doubles exercise that collision; they do not replace a firmware build.
"""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SETUP = ROOT / "src/horizon/HorizonSetupUI.cpp"


class ArduinoHeaderCompatibility(unittest.TestCase):
    def test_ui_header_and_all_settings_selectors_with_display_macro(self):
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ unavailable")
        # Compile every selector actually used by the implementation as well as
        # the header, so stale SetSel::DISPLAY references also fail this test.
        selectors = sorted(set(re.findall(r"\bSetSel::([A-Za-z_][A-Za-z_0-9]*)",
                                          SETUP.read_text(encoding="utf-8"))))
        self.assertTrue(selectors)
        references = "\n".join(f"constexpr auto sel{i} = HorizonUI::SetSel::{name};"
                               for i, name in enumerate(selectors))
        with tempfile.TemporaryDirectory(prefix="gm-arduino-header-") as directory:
            tmp = Path(directory)
            (tmp / "Arduino.h").write_text(
                "#pragma once\n#define DISPLAY 0x1\n#define SERIAL 0x0\n"
                "#define INPUT 0x01\n#define OUTPUT 0x03\n", encoding="utf-8")
            (tmp / "lvgl.h").write_text(
                "#pragma once\nstruct lv_obj_t;\nstruct lv_event_t;\nstruct lv_image_dsc_t {};\n", encoding="utf-8")
            source = tmp / "test.cpp"
            source.write_text(
                '#include "horizon/HorizonUI.h"\n'
                '#if !defined(DISPLAY) || DISPLAY != 0x1\n#error Arduino DISPLAY must remain available\n#endif\n'
                + references + "\nint main() {}\n", encoding="utf-8")
            for panel in ("35", "50", "70"):
                with self.subTest(panel=panel):
                    result = subprocess.run(
                        [cxx, "-std=c++17", "-DARDUINO_ARCH_ESP32", f"-DHORIZON_PANEL_{panel}",
                         "-I", str(tmp), "-I", str(ROOT / "src"), "-fsyntax-only", str(source)],
                        text=True, capture_output=True)
                    self.assertEqual(result.returncode, 0, result.stderr[:12000])


if __name__ == "__main__":
    unittest.main()
