"""Offline state-machine tests: synthetic RX backend, no radio or authentication.

Set HORIZON_SX1262_SANITIZE=1 for ASan/UBSan. The separate pinned RadioLib
simulation checks the actual adapter/API; neither test exercises hardware.
"""
from pathlib import Path
import configparser
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
CORE = ROOT / "src/horizon/HzSx1262Rx.cpp"
RESOURCES = ROOT / "src/horizon/HzSx1262ResourceGuard.cpp"
ADAPTER = ROOT / "src/horizon/HzSx1262RadioLibRx.cpp"
PROBE = ROOT / "src/horizon/HzNativeRxCompileProbe.cpp"
HARNESS = ROOT / "tools/tests/fixtures/native_sx1262_rx/rx_harness.cpp"
RESOURCE_HARNESS = ROOT / "tools/tests/fixtures/native_sx1262_rx/resource_harness.cpp"
SANITIZE = os.environ.get("HORIZON_SX1262_SANITIZE") == "1"


def poison(directory):
    for name in ("RadioLib.h", "Arduino.h", "SPI.h", "FS.h", "LittleFS.h", "lvgl.h", "meshtastic/mesh.pb.h"):
        path = directory / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text('#error "RX state machine cannot depend on platform, RadioLib or app"\n', encoding="utf-8")
    return directory


class NativeSx1262RxTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.cxx = shutil.which("g++")
        if not cls.cxx:
            raise unittest.SkipTest("g++ unavailable")
        cls.temp = tempfile.TemporaryDirectory(prefix="gm-sx1262-rx-")
        cls.directory = Path(cls.temp.name)
        cls.poison = poison(cls.directory / "poison")

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def compile(self, *args):
        return subprocess.run([self.cxx, "-std=c++17", "-fno-exceptions", "-fno-rtti",
                               "-I", str(self.poison), "-I", str(ROOT / "src"), *map(str, args)],
                              capture_output=True, text=True)

    def test_boundaries_fail_closed_and_model(self):
        binary = self.directory / "rx"
        flags = ["-DHORIZON_SX1262_RX_EXPERIMENT", "-Wall", "-Wextra", "-Werror", "-O1"]
        if SANITIZE:
            flags += ["-g", "-fno-pie", "-no-pie", "-fno-omit-frame-pointer", "-fsanitize=address,undefined"]
        result = self.compile(*flags, CORE, HARNESS, "-o", binary)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        env = os.environ.copy()
        if SANITIZE:
            env["ASAN_OPTIONS"] = "detect_leaks=1:halt_on_error=1"
            env["UBSAN_OPTIONS"] = "halt_on_error=1"
        result = subprocess.run([str(binary)], capture_output=True, text=True, env=env)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("200000 modelled RX operations across 8 seeds", result.stdout)
        self.assertIn("no authentication or hardware", result.stdout)

    def test_cooperative_resource_guard_and_reference_model(self):
        binary = self.directory / "resources"
        flags = ["-DHORIZON_SX1262_RX_EXPERIMENT", "-DHORIZON_SX1262_RESOURCE_TEST_ONLY",
                 "-Wall", "-Wextra", "-Werror", "-O1"]
        if SANITIZE:
            flags += ["-g", "-fno-pie", "-no-pie", "-fno-omit-frame-pointer", "-fsanitize=address,undefined"]
        result = self.compile(*flags, RESOURCES, RESOURCE_HARNESS, "-o", binary)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        env = os.environ.copy()
        if SANITIZE:
            env["ASAN_OPTIONS"] = "detect_leaks=1:halt_on_error=1"
            env["UBSAN_OPTIONS"] = "halt_on_error=1"
        result = subprocess.run([str(binary)], capture_output=True, text=True, env=env)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("200000 modelled cooperative resource operations across 8 seeds", result.stdout)
        self.assertIn("no hardware or ownership guarantee", result.stdout)

    def test_disabled_files_are_empty_and_core_has_no_heap_symbols(self):
        nm = shutil.which("nm")
        if not nm:
            self.skipTest("nm unavailable")
        for source in (CORE, RESOURCES, ADAPTER, PROBE):
            obj = self.directory / (source.stem + "_disabled.o")
            result = self.compile("-c", source, "-o", obj)
            self.assertEqual(result.returncode, 0, result.stderr)
            result = subprocess.run([nm, "-C", "--defined-only", str(obj)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertNotIn("HzSx1262", result.stdout)
            self.assertNotIn("HzExclusiveResources", result.stdout)
            self.assertNotIn("setup()", result.stdout)
        for source in (CORE, RESOURCES):
            obj = self.directory / (source.stem + "_enabled.o")
            result = self.compile("-DHORIZON_SX1262_RX_EXPERIMENT", "-c", source, "-o", obj)
            self.assertEqual(result.returncode, 0, result.stderr)
            result = subprocess.run([nm, "-C", "-u", str(obj)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            for name in ("operator new", "malloc", "calloc", "realloc", "aligned_alloc"):
                self.assertNotIn(name, result.stdout)

    def test_header_requires_opt_in_and_disallows_current_builds(self):
        src = self.directory / "include.cpp"
        for header in ("HzSx1262Rx.h", "HzSx1262ResourceGuard.h"):
            src.write_text(f'#include "horizon/{header}"\n', encoding="utf-8")
            result = self.compile("-fsyntax-only", src)
            self.assertNotEqual(result.returncode, 0, header)
            self.assertIn("must be enabled explicitly", result.stderr)
            for macro in ("HORIZON_UI", "HORIZON_PACKET_LINK", "HORIZON_NATIVE_PROBE"):
                with self.subTest(header=header, macro=macro):
                    result = self.compile("-DHORIZON_SX1262_RX_EXPERIMENT", f"-D{macro}", "-fsyntax-only", src)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn("cannot be combined with current firmware", result.stderr)
            result = self.compile("-DHORIZON_SX1262_RX_EXPERIMENT", "-fsyntax-only", src)
            self.assertEqual(result.returncode, 0, result.stderr)
        src.write_text('#include "horizon/HzSx1262ResourceGuard.h"\n', encoding="utf-8")
        for macro in ("ARDUINO=10819", "ARDUINO_ARCH_ESP32", "ESP_PLATFORM"):
            result = self.compile("-DHORIZON_SX1262_RX_EXPERIMENT", "-DHORIZON_SX1262_RESOURCE_TEST_ONLY",
                                  f"-D{macro}", "-fsyntax-only", src)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("Resource serial fault injection is host-only", result.stderr)

    def test_separate_compile_only_platformio_environment(self):
        config = configparser.ConfigParser(interpolation=None)
        config.read(ROOT / "native/platformio.ini", encoding="utf-8")
        self.assertEqual(config["platformio"]["default_envs"], "native-relay-probe")
        base = config["env"]
        self.assertIn("HORIZON_NATIVE_PROBE", base["build_flags"])
        self.assertNotIn("HzSx1262", base["build_src_filter"])
        rx = config["env:native-sx1262-rx-compile"]
        self.assertEqual(rx["lib_deps"],
                         "https://github.com/jgromes/RadioLib.git#510e00cfb05bbc3c2b7b524262785454944adb6e")
        flags = rx["build_flags"]
        for flag in ("HORIZON_SX1262_RX_EXPERIMENT", "HORIZON_NATIVE_RX_COMPILE_ONLY",
                     "RADIOLIB_STATIC_ONLY=1", "RADIOLIB_SPI_PARANOID=1"):
            self.assertIn(flag, flags)
        self.assertNotIn("HORIZON_NATIVE_PROBE", flags)
        self.assertNotIn("HORIZON_SX1262_RESOURCE_TEST_ONLY", flags)
        self.assertEqual(rx["build_src_filter"].split(), ["-<*>", "+<horizon/HzSx1262Rx.cpp>",
                         "+<horizon/HzSx1262ResourceGuard.cpp>", "+<horizon/HzSx1262RadioLibRx.cpp>",
                         "+<horizon/HzNativeRxCompileProbe.cpp>"])
        text = PROBE.read_text(encoding="utf-8")
        self.assertNotIn(".begin(", text.replace("Serial.begin(", ""))
        self.assertNotIn("HzSx1262RadioLibRx device", text)
        self.assertIn("DO NOT FLASH", text)

    def test_local_source_snapshot_has_the_documented_35_reset_risk(self):
        # This is a source consistency check, never a claim about the actual board.
        panel = (ROOT / "variants/elecrow-adv-35/config.h").read_text(encoding="utf-8")
        self.assertRegex(panel, r"cfg\.spi_host\s*=\s*SPI2_HOST\s*;")
        self.assertRegex(panel, r"cfg\.pin_rst\s*=\s*2\s*;")
        envs = configparser.ConfigParser(interpolation=None)
        envs.read(ROOT / "fw/horizon_envs.ini", encoding="utf-8")
        self.assertEqual(envs["env:elecrow-adv-35-horizon"]["extends"], "env:elecrow-adv-35-tft")
        for size in ("50", "70"):
            self.assertEqual(envs[f"env:elecrow-adv-{size}-horizon"]["extends"], "env:elecrow-adv1-43-50-70-tft")
        self.assertNotIn("HORIZON_SX1262_RX_EXPERIMENT", (ROOT / "fw/horizon_envs.ini").read_text())

    def test_not_integrated_with_current_application(self):
        for name in ("src/main.cpp", "src/horizon/HorizonView.cpp", "src/horizon/HorizonView.h",
                     "src/horizon/HorizonMeshtasticRadio.cpp", "src/horizon/HorizonMeshtasticRx.cpp",
                     "src/horizon/HzNativeProbe.cpp"):
            text = (ROOT / name).read_text(encoding="utf-8")
            self.assertNotIn("HzSx1262", text, name)
        # The adapter keeps the concrete chip and module private and contains
        # no TX/relay/codec calls. This is a boundary check, not a security proof.
        adapter = ADAPTER.read_text(encoding="utf-8")
        for forbidden in ("startTransmit(", "transmit(", "setTx(", "receiveAuthenticated(", "IHzRadioRx"):
            self.assertNotIn(forbidden, adapter)


if __name__ == "__main__":
    unittest.main()
