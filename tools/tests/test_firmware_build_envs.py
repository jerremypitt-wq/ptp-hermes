"""Check the single-MCU build wrapper and its PlatformIO environment aliases.

Configuration parsing and mocked build orchestration are host checks, not
ESP32 firmware builds. No toolchain or network is needed.
"""
import importlib.util
import json
import shlex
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
            path = fw / "variants/esp32s3/horizon.ini"
            build.ensure_firmware_envs(str(ROOT), str(fw))
            original = path.read_bytes()
            build.ensure_firmware_envs(str(ROOT), str(fw))
            self.assertEqual(path.read_bytes(), original)
            path.write_bytes(original + b"\n; previous managed revision\n")
            build.ensure_firmware_envs(str(ROOT), str(fw))
            self.assertEqual(path.read_bytes(), original)
            path.write_text("; unrelated configuration\n")
            with self.assertRaisesRegex(build.Fail, "чужой файл"):
                build.ensure_firmware_envs(str(ROOT), str(fw))
            self.assertEqual(path.read_text(), "; unrelated configuration\n")

    def test_hybrid_flags_are_normalized_before_idf_clears_unflags(self):
        import runpy
        configure = runpy.run_path(str(ROOT / 'src/horizon/horizon_build_flags.py'))['configure']
        class Board(dict):
            def update(self, path, value):
                self[path] = value
        class Env(dict):
            def GetProjectOption(self, key):
                return self[key]
            def Replace(self, **kw):
                self.update(kw)
            def GetProjectConfig(self):
                return self
            def BoardConfig(self):
                return self["board_config"]
            def set(self, section, option, value):
                self[section + '.' + option] = value
        for panel in ('50', '70'):
            arena = 2048 if panel == '50' else 3072
            env = Env(PIOENV='elecrow-adv-' + panel + '-horizon',
                      build_flags=['-D CROW_SELECT=2', '-D RAM_SIZE=6144', '-D RAM_SIZE=' + str(arena),
                                   '-D HAS_SDCARD', '-D USE_PIN_BUZZER', '-D HORIZON_PANEL_' + panel, '-D LOG_DEBUG_INC=\"DebugConfiguration.h\"'],
                      board_config=Board({"build.extra_flags": [
                          "-DBOARD_HAS_PSRAM", "-DARDUINO_USB_CDC_ON_BOOT=0", "-DARDUINO_USB_MODE=1",
                      ]}))
            configure(env)
            flags = env['BUILD_FLAGS']
            self.assertNotIn('6144', flags)
            self.assertNotIn('HAS_SDCARD', flags)
            self.assertNotIn('USE_PIN_BUZZER', flags)
            self.assertEqual(flags.count('RAM_SIZE=' + str(arena)), 1)
            self.assertIn('LOG_DEBUG_INC=', flags)
            self.assertNotIn('ARDUINO_USB_CDC_ON_BOOT', flags)
            self.assertEqual(flags, env['env:' + env['PIOENV'] + '.build_flags'])
            env['build_flags'] = flags
            configure(env)  # safe when the hybrid build re-enters
            board_flags = " ".join(env["board_config"]["build.extra_flags"]) if panel == "70" else env["board_config"]["build.extra_flags"]
            self.assertEqual(board_flags.count("ARDUINO_USB_CDC_ON_BOOT"), 1)
            self.assertIn("ARDUINO_USB_CDC_ON_BOOT=" + ("1" if panel == "50" else "0"), board_flags)
            self.assertIn("ARDUINO_USB_MODE=1", board_flags)
            env['build_flags'] = flags + '\n-D RAM_SIZE=4096'
            with self.assertRaises(RuntimeError):
                configure(env)
        env = Env(PIOENV='elecrow-adv-35-horizon')
        configure(env)
        self.assertNotIn('BUILD_FLAGS', env)

    def test_platformio_resolves_derived_environment_settings(self):
        try:
            import platformio  # noqa: F401
        except ImportError:
            self.skipTest("PlatformIO not installed (configuration parse only)")
        with tempfile.TemporaryDirectory() as directory:
            fw = Path(directory)
            (fw / "platformio.ini").write_text('''[platformio]
extra_configs = variants/*/*.ini
[esp32s3_base]
lib_deps = core-test
[device-ui_base]
lib_deps = ui-test
[arduino_base]
lib_deps = lovyan03/LovyanGFX@1.2.28
extra_scripts = pre:stock.py
build_unflags = -std=gnu++11
[env:elecrow-adv-35-tft]
extends = arduino_base
platform = espressif32
board = crowpanel
build_flags = -D CROW_SELECT=1
[env:elecrow-adv1-43-50-70-tft]
extends = arduino_base
platform = espressif32
board = crowpanel
custom_sdkconfig = CONFIG_TEST=y
build_flags = -D CROW_SELECT=2
  -D RAM_SIZE=6144
''')
            build.ensure_firmware_envs(str(ROOT), str(fw))
            result = subprocess.run([sys.executable, "-m", "platformio", "project", "config", "-d", str(fw),
                                     "--json-output"], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            sections = {name: dict(items) for name, items in json.loads(result.stdout)}
            for panel, env in build.ENVS.items():
                cfg = sections["env:" + env]
                self.assertEqual(cfg["board"], "crowpanel")
                # Keep the Meshtastic 2.8.1 CrowPanel dependency set. Only the
                # source of the last package changes, on both active boards.
                self.assertEqual(cfg["lib_deps"], [
                    "core-test", "ui-test",
                    "https://github.com/meshtastic/ESP8266Audio/archive/343024632ee78d6216907b2353fc943a62422d80.zip",
                    "earlephilhower/ESP8266SAM@1.1.0", "hideakitai/TCA9534@0.1.1",
                    "https://github.com/lovyan03/LovyanGFX/archive/45dc36beb61f67dfd33a19954a1227acb02cad25.zip",
                ])
                self.assertIn("-D HORIZON_PANEL_" + panel, cfg["build_flags"])
                self.assertIn("-D CROW_SELECT=" + ("1" if panel == "35" else "2"), cfg["build_flags"])
                if panel != "35":
                    self.assertIn("-std=gnu++11", cfg["build_unflags"])
                    self.assertIn("-DRAM_SIZE=6144", cfg["build_unflags"])
                    self._check_effective_rgb_flags(cfg, panel)

    def _check_effective_rgb_flags(self, cfg, panel):
        # Use the actual PlatformIO/SCons transformations, not a handwritten
        # tokenizer: separated -U RAM_SIZE was accepted by config parsing but
        # emitted a bare -U and a bogus RAM_SIZE library at compile time.
        try:
            from SCons.Script import Environment
            from platformio.builder.tools import piobuild
        except ImportError:
            self.skipTest("SCons not installed (effective compiler flags)")
        broken = Environment()
        piobuild.generate(broken)
        broken.ProcessFlags("-D RAM_SIZE=6144 -U RAM_SIZE -D RAM_SIZE=3072")
        self.assertIn("-U", shlex.split(broken.subst("$_CPPDEFFLAGS")))
        self.assertTrue(any(str(lib).endswith("RAM_SIZE") for lib in broken.get("LIBS", [])))
        env = Environment()
        piobuild.generate(env)
        env.ProcessFlags("-std=gnu++11 " + "\n".join(cfg["build_flags"]))
        env.ProcessUnFlags(cfg["build_unflags"])
        defines = env.get("CPPDEFINES", [])
        self.assertEqual([d for d in defines if isinstance(d, (tuple, list)) and d[0] == "RAM_SIZE"],
                         [("RAM_SIZE", 2048 if panel == "50" else 3072)])
        self.assertIn("HORIZON_PANEL_" + panel, defines)
        self.assertFalse(env.get("LIBS"))
        self.assertNotIn("-std=gnu++11", env.get("CXXFLAGS", []))
        flags = shlex.split(env.subst("$_CPPDEFFLAGS"))
        self.assertFalse(any(flag.startswith("-U") for flag in flags))
        result = subprocess.run(["g++", "-std=c++17", "-Werror", *flags, "-x", "c++", "-fsyntax-only", "-"],
                                input="static_assert(RAM_SIZE == " + ("2048" if panel == "50" else "3072") + ");\nstatic_assert(HORIZON_PANEL_" + panel + " == 1);\n",
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)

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
            ("maps", "50", "my-maps"), ("build", "50", True)])
        self.assertEqual(execute(["--all", "--no-fs"]), [
            ("build", "35", False), ("build", "50", False)])

    def test_only_35_and_50_are_exposed_by_build_wrapper(self):
        self.assertEqual(build.PANEL_ORDER, ("35", "50"))
        self.assertEqual(set(build.ENVS), {"35", "50"})
        self.assertEqual(build.ENV, build.ENVS["35"])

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
