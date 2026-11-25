"""Check the single-MCU build wrapper and its PlatformIO environment aliases.

Configuration parsing and mocked build orchestration are host checks, not
ESP32 firmware builds. No toolchain or network is needed.
"""
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("gm_fw_build", ROOT / "tools/build/build.py")
build = importlib.util.module_from_spec(spec)
spec.loader.exec_module(build)


class FirmwareBuildEnvs(unittest.TestCase):
    def test_envs_created_idempotently_and_refuse_foreign_file(self):
        with tempfile.TemporaryDirectory() as directory:
            fw = Path(directory)
            path = fw / "variants/esp32s3/germes.ini"
            build.ensure_firmware_envs(str(ROOT), str(fw))
            original = path.read_bytes()
            build.ensure_firmware_envs(str(ROOT), str(fw))
            self.assertEqual(path.read_bytes(), original)
            path.write_text("; unrelated configuration\n")
            with self.assertRaisesRegex(build.Fail, "чужой файл"):
                build.ensure_firmware_envs(str(ROOT), str(fw))
            self.assertEqual(path.read_text(), "; unrelated configuration\n")

    def test_platformio_resolves_derived_environment_settings(self):
        try:
            import platformio  # noqa: F401
        except ImportError:
            self.skipTest("PlatformIO not installed (configuration parse only)")
        with tempfile.TemporaryDirectory() as directory:
            fw = Path(directory)
            (fw / "platformio.ini").write_text('''[platformio]
extra_configs = variants/*/*.ini
[env:elecrow-adv-35-tft]
platform = espressif32
board = crowpanel
build_flags = -D CROW_SELECT=1
[env:elecrow-adv1-43-50-70-tft]
platform = espressif32
board = crowpanel
build_flags = -D CROW_SELECT=2
''')
            build.ensure_firmware_envs(str(ROOT), str(fw))
            result = subprocess.run([sys.executable, "-m", "platformio", "project", "config", "-d", str(fw),
                                     "--json-output"], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            sections = {name: dict(items) for name, items in json.loads(result.stdout)}
            for panel, env in build.ENVS.items():
                cfg = sections["env:" + env]
                self.assertEqual(cfg["board"], "crowpanel")
                self.assertIn("-D GERMES_PANEL_" + panel, cfg["build_flags"])
                self.assertIn("-D CROW_SELECT=" + ("1" if panel == "35" else "2"), cfg["build_flags"])

    def test_all_builds_get_panel_specific_fs_and_no_fs_skips_conversion(self):
        def execute(args):
            trace = []
            with mock.patch.object(build, "check_python"), mock.patch.object(build, "ensure_platformio"), \
                 mock.patch.object(build, "ensure_tree", return_value="fw"), \
                 mock.patch.object(build, "ensure_pillow", side_effect=lambda *_: trace.append(("pillow",))), \
                 mock.patch.object(build, "ensure_gamepack", side_effect=lambda root, fw, panel, source=None:
                                   trace.append(("maps", panel, source))), \
                 mock.patch.object(build, "build_one", side_effect=lambda root, fw, py, panel, with_fs:
                                   trace.append(("build", panel, with_fs)) or build.ENVS[panel]), \
                 mock.patch.object(build, "read_version", return_value="2.5.0"):
                self.assertEqual(build.main(args, root=str(ROOT)), 0)
            return trace
        self.assertEqual(execute(["--all", "--game", "my-maps"]), [
            ("pillow",), ("maps", "35", "my-maps"), ("build", "35", True),
            ("maps", "50", "my-maps"), ("build", "50", True),
            ("maps", "70", "my-maps"), ("build", "70", True)])
        self.assertEqual(execute(["--all", "--no-fs"]), [
            ("build", "35", False), ("build", "50", False), ("build", "70", False)])

    def test_overlay_boot_patch_targets_actual_custom_libdeps(self):
        calls = []
        def run(cmd, cwd):
            calls.append((cmd, cwd))
            return 0
        with mock.patch.object(build, "ensure_firmware_envs"), mock.patch.object(build, "run_stream", side_effect=run), \
             mock.patch.object(build, "overlay_ok", return_value=True), mock.patch.object(build, "check_overlay_panel"):
            build.ensure_overlay(str(ROOT), "firmware", "python", build.ENVS["50"])
        self.assertEqual(calls[0][0][-2:], ["-e", build.ENVS["50"]])
        self.assertEqual(calls[1][0][-4:], ["--panel", "50", "--env", build.ENVS["50"]])


if __name__ == "__main__":
    unittest.main()
