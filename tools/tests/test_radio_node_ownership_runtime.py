"""Exercise the actual View constructor with a simulated base and controller.

The adapter is real; a double NodeStore is used offline. --generate supplies
exactly the same constructor harness to the pinned-header/real-NodeStore test.
This does not emulate real client callbacks, firmware or ESP32 hardware.
"""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
FIXTURES = ROOT / "tools/tests/fixtures/radio_boundary"
VIEW = (ROOT / "src/horizon/HorizonView.cpp").read_text(encoding="utf-8")


def harness():
    start = VIEW.index("HorizonView::HorizonView(")
    end = VIEW.index("\n}\n", start) + 3
    constructor = VIEW[start:end]
    template = (FIXTURES / "node_lifetime_harness.cpp").read_text(encoding="utf-8")
    if template.count("// @ACTUAL_CONSTRUCTOR@") != 1:
        raise ValueError("node lifetime harness must have exactly one insertion point")
    return template.replace("// @ACTUAL_CONSTRUCTOR@", constructor)


class NodeOwnershipRuntime(unittest.TestCase):
    def test_actual_constructor_and_owned_store_across_profiles(self):
        compiler = shutil.which("g++")
        if not compiler:
            self.skipTest("g++ unavailable")
        with tempfile.TemporaryDirectory(prefix="gm-node-owner-") as directory:
            temp = Path(directory)
            source = temp / "view-constructor.cpp"
            source.write_text(harness(), encoding="utf-8")
            for panel in ("35", "50", "70"):
                for firmware in (False, True):
                    with self.subTest(panel=panel, firmware=firmware):
                        binary = temp / f"ownership-{panel}-{int(firmware)}"
                        cmd = [compiler, "-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror",
                               "-DARDUINO_ARCH_ESP32", f"-DHORIZON_PANEL_{panel}",
                               "-DHORIZON_PACKET_LINK" if firmware else "-DARCH_ESP32",
                               "-I", str(FIXTURES), "-I", str(ROOT / "src"),
                               str(ROOT / "src/horizon/HorizonMeshtasticRadio.cpp"), str(source), "-o", str(binary)]
                        built = subprocess.run(cmd, capture_output=True, text=True)
                        self.assertEqual(built.returncode, 0, built.stderr)
                        run = subprocess.run([str(binary)], capture_output=True, text=True)
                        self.assertEqual(run.returncode, 0, run.stderr)

    def test_view_header_does_not_own_meshtastic_storage(self):
        header = (ROOT / "src/horizon/HorizonView.h").read_text(encoding="utf-8")
        adapter = (ROOT / "src/horizon/HorizonMeshtasticRadio.h").read_text(encoding="utf-8")
        self.assertNotIn("NodeStore", header)
        self.assertNotIn("NodeRecord", header)
        self.assertNotIn("bindNodeStore", VIEW + adapter)
        self.assertIn("NodeStore nodes_;", adapter)
        self.assertIn("radioTx = adapter;", VIEW)
        self.assertIn("nodeSource = adapter;", VIEW)
        self.assertIn("nodeWriter = adapter;", VIEW)


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--generate":
        Path(sys.argv[2]).write_text(harness(), encoding="utf-8")
    else:
        unittest.main()
