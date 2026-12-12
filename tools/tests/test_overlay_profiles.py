"""Firmware overlay must bake the selected board profile into every TU.

Uses the actual overlay plus the host preprocessor; this is not an ESP build.
"""
from pathlib import Path
import gzip
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
OVERLAY = ROOT / "fw/overlay.py"
PIN = "f77bb709cd83449467520d14344308c63690b624"


class FirmwareOverlayProfiles(unittest.TestCase):
    def test_7_inch_is_not_selectable_and_default_is_safe_35(self):
        with tempfile.TemporaryDirectory(prefix="gm-overlay-disabled-") as directory:
            rejected = subprocess.run(
                [sys.executable, str(OVERLAY), "--fw", directory, "--panel", "70", "--no-bootpatch"],
                text=True, capture_output=True,
            )
            self.assertNotEqual(rejected.returncode, 0)
            self.assertIn("invalid choice", rejected.stderr)
            self.assertIn("--panel {35,50}", rejected.stderr)

            defaulted = subprocess.run(
                [sys.executable, str(OVERLAY), "--fw", directory, "--no-bootpatch"],
                text=True, capture_output=True,
            )
            self.assertNotEqual(defaulted.returncode, 0)  # temporary tree is intentionally incomplete
            self.assertIn("безопасный профиль по умолчанию: 35", defaulted.stdout)
            self.assertIn("Панель: CrowPanel Advance 3.5", defaulted.stdout)

            mismatched = subprocess.run(
                [sys.executable, str(OVERLAY), "--fw", directory, "--panel", "35",
                 "--env", "elecrow-adv1-43-50-70-tft", "--no-bootpatch"],
                text=True, capture_output=True,
            )
            self.assertNotEqual(mismatched.returncode, 0)
            self.assertIn("общий RGB env Meshtastic допустим только для панели 5.0", mismatched.stderr)

    def test_each_board_and_conflicting_flags(self):
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ not available")
        with tempfile.TemporaryDirectory(prefix="gm-overlay-") as directory:
            fw = Path(directory)
            (fw / "src/graphics").mkdir(parents=True)
            (fw / "src/graphics/tftSetup.cpp").write_text("// upstream\n")
            fixtures = ROOT / "tools/tests/fixtures/overlay"
            (fw / "src/FSCommon.h").write_bytes((fixtures / "FSCommon.h").read_bytes())
            (fw / "src/mesh").mkdir()
            (fw / "src/modules").mkdir()
            pki = ROOT / "tools/tests/fixtures/meshtastic_pki"
            (fw / "src/mesh/NodeDB.cpp").write_bytes(gzip.decompress((fixtures / "NodeDB.cpp.gz").read_bytes()))
            (fw / "src/mesh/CryptoEngine.cpp").write_bytes(gzip.decompress((pki / "CryptoEngine.cpp.gz").read_bytes()))
            (fw / "src/modules/TextMessageModule.cpp").write_bytes(gzip.decompress((pki / "TextMessageModule.cpp.gz").read_bytes()))
            for name in ("NodeDBLegacyMigration.cpp", "WarmNodeStore.cpp", "WarmNodeStore.h", "NodeDB.h",
                         "mesh-pb-constants.cpp", "mesh-pb-constants.h"):
                shutil.copyfile(fixtures / name, fw / "src/mesh" / name)
            for name in ("SafeFile.cpp", "SafeFile.h", "FSCommon.cpp"):
                shutil.copyfile(fixtures / name, fw / "src" / name)
            generated = fw / "src/mesh/generated/meshtastic"
            generated.mkdir(parents=True)
            with tarfile.open(fixtures / "proto_test_sources.tar.gz", "r:gz") as archive:
                for name in ("deviceonly.pb.h", "deviceonly.pb.cpp", "deviceonly_legacy.pb.h", "deviceonly_legacy.pb.cpp"):
                    (generated / name).write_bytes(archive.extractfile("meshtastic/" + name).read())
            (fw / "platformio.ini").write_text(PIN)
            for panel in ("35", "50"):
                result = subprocess.run([sys.executable, str(OVERLAY), "--fw", str(fw),
                                         "--panel", panel, "--no-bootpatch"],
                                        text=True, capture_output=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                hdr = fw / "src/horizon/horizon_target.h"
                target = hdr.read_text(encoding="utf-8")
                self.assertNotIn("// @HORIZON_OVERLAY_PANEL@", target)
                config = (fw / "src/horizon/config.h").read_text(encoding="utf-8")
                self.assertIn("class LGFX_ELECROW_ADV_" + panel, config)
                # Адаптеры и нейтральные контракты должны попасть в дерево
                # каждой панели. Экспериментальные кэш, журнал и RX-слой тоже
                # копируются, но текущим видом/радио не используются.
                for name in ("IHzRadioTx.h", "IHzRadioRx.h", "IHzNodeSource.h", "IHzNodeWriter.h", "HorizonTimeSync.h",
                             "HorizonMeshtasticRadio.h", "HorizonMeshtasticRadio.cpp",
                             "HorizonMeshtasticRx.h", "HorizonMeshtasticRx.cpp",
                             "HzMemoryNodeCache.h", "HzMemoryNodeCache.cpp",
                             "HzNodeRetentionAdvisor.h", "HzNodeRetentionAdvisor.cpp",
                             "HzPeerJournal.h", "HzPeerJournal.cpp", "HorizonNodeDBGuard.h", "HorizonNodeDBSave.h",
                             "HorizonAtomicFile.h", "HorizonStorageFault.h", "HorizonStorageFault.cpp",
                             "HzSx1262Rx.h", "HzSx1262Rx.cpp", "HzSx1262ResourceGuard.h",
                             "HzSx1262ResourceGuard.cpp", "HzSx1262RadioLibRx.h", "HzSx1262RadioLibRx.cpp"):
                    self.assertEqual((fw / "src/horizon" / name).read_bytes(),
                                     (ROOT / "src/horizon" / name).read_bytes(), name)
                source = (f'#include "{hdr.as_posix()}"\n'
                          f'#if !defined(HORIZON_PACKET_LINK) || !defined(HORIZON_PANEL_{panel})\n#error wrong profile\n#endif\n'
                          f'#if HORIZON_PANEL_RGB != {int(panel != "35")}\n#error wrong display family\n#endif\n')
                preprocessed = subprocess.run([cxx, "-std=c++17", "-E", "-x", "c++", "-"], input=source,
                                              text=True, capture_output=True)
                self.assertEqual(preprocessed.returncode, 0, preprocessed.stderr)
                wrong = "50" if panel == "35" else "35"
                conflict = subprocess.run([cxx, "-std=c++17", "-DHORIZON_PANEL_" + wrong, "-E", "-x", "c++", "-"],
                                          input=source, text=True, capture_output=True)
                self.assertNotEqual(conflict.returncode, 0)
                rgb_conflict = subprocess.run([cxx, "-std=c++17", "-DHORIZON_PANEL_RGB=" + str(int(panel == "35")),
                                               "-E", "-x", "c++", "-"], input=source, text=True, capture_output=True)
                self.assertNotEqual(rgb_conflict.returncode, 0)
            self.assertIn("FSCom.begin(false)", (fw / "src/FSCommon.h").read_text())
            self.assertTrue((fw / "src/FSCommon.h.stock-horizon").is_file())
            self.assertIn("HorizonStorageFault::noteRadioSaveFailure", (fw / "src/mesh/NodeDB.cpp").read_text())
            self.assertTrue((fw / "src/mesh/NodeDB.cpp.stock-horizon").is_file())
            self.assertNotIn('printBytes("Attempt encrypt with shared_key', (fw / "src/mesh/CryptoEngine.cpp").read_text())
            self.assertNotIn('msg=%.*s', (fw / "src/modules/TextMessageModule.cpp").read_text())
            self.assertTrue((fw / "src/mesh/CryptoEngine.cpp.stock-horizon").is_file())
            self.assertTrue((fw / "src/modules/TextMessageModule.cpp.stock-horizon").is_file())


if __name__ == "__main__":
    unittest.main()
