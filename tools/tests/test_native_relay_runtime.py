"""Offline tests for the independent relay scheduler (not a radio or codec).

Uses synthetic metadata and byte buffers, not authentication/encryption or
real RF. Set HORIZON_RELAY_SANITIZE=1 for ASAN/UBSAN on a supported host.
"""
from pathlib import Path
import configparser
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "src/horizon/HzMeshRelay.cpp"
HARNESS = ROOT / "tools/tests/fixtures/native_relay/relay_harness.cpp"
MODEL_HARNESS = ROOT / "tools/tests/fixtures/native_relay/relay_model_harness.cpp"
AIRTIME = ROOT / "src/horizon/HzLoRaAirtime.cpp"
AIRTIME_BUDGET = ROOT / "src/horizon/HzTxAirtimeBudget.cpp"
PROBE = ROOT / "src/horizon/HzNativeProbe.cpp"
PROBE_FIXTURES = ROOT / "tools/tests/fixtures/native_relay/probe"
SANITIZE = os.environ.get("HORIZON_RELAY_SANITIZE") == "1"


def poison_platform_headers(directory):
    for relative in ("Arduino.h", "FS.h", "LittleFS.h", "FSCommon.h", "lvgl.h", "RadioLib.h",
                     "meshtastic/mesh.pb.h", "graphics/common/NodeStore.h", "graphics/common/ViewController.h"):
        path = directory / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text('#error "relay core must remain independent of platform and radio"\n', encoding="utf-8")
    return directory


class NativeRelayRuntime(unittest.TestCase):
    def setUp(self):
        self.cxx = shutil.which("g++")
        if not self.cxx:
            self.skipTest("g++ unavailable")

    def test_scheduler_and_multinode_simulation(self):
        with tempfile.TemporaryDirectory(prefix="gm-native-relay-") as directory:
            root = Path(directory)
            poison = poison_platform_headers(root / "poison")
            binary = root / "relay"
            flags = ["-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror"]
            if SANITIZE:
                flags += ["-O1", "-g", "-fno-pie", "-no-pie", "-fno-omit-frame-pointer", "-fsanitize=address,undefined"]
            command = [self.cxx, *flags, "-I", str(poison), "-I", str(ROOT / "src"), str(SOURCE), str(HARNESS),
                       "-o", str(binary)]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            env = os.environ.copy()
            if SANITIZE:
                env["ASAN_OPTIONS"] = "detect_leaks=1:halt_on_error=1"
                env["UBSAN_OPTIONS"] = "halt_on_error=1"
            result = subprocess.run([str(binary)], capture_output=True, text=True, env=env)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("4 simulated nodes, 2 relays; no radio or security", result.stdout)
            self.assertIn("8-queue/256-seen object on host:", result.stdout)

    def test_differential_state_machine(self):
        with tempfile.TemporaryDirectory(prefix="gm-relay-model-") as directory:
            root = Path(directory)
            poison = poison_platform_headers(root / "poison")
            binary = root / "relay-model"
            flags = ["-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror", "-O1"]
            if SANITIZE:
                flags += ["-g", "-fno-pie", "-no-pie", "-fno-omit-frame-pointer", "-fsanitize=address,undefined"]
            result = subprocess.run([self.cxx, *flags, "-I", str(poison), "-I", str(ROOT / "src"), str(SOURCE),
                                     str(MODEL_HARNESS), "-o", str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            env = os.environ.copy()
            if SANITIZE:
                env["ASAN_OPTIONS"] = "detect_leaks=1:halt_on_error=1"
                env["UBSAN_OPTIONS"] = "halt_on_error=1"
            result = subprocess.run([str(binary)], capture_output=True, text=True, env=env)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("200000 differential scheduler operations across 8 seeds", result.stdout)

    def test_no_heap_symbols_and_compile_time_limits(self):
        nm = shutil.which("nm")
        if not nm:
            self.skipTest("nm unavailable")
        with tempfile.TemporaryDirectory(prefix="gm-relay-limits-") as directory:
            root = Path(directory)
            obj = root / "relay.o"
            command = [self.cxx, "-std=c++17", "-fno-exceptions", "-fno-rtti", "-I", str(ROOT / "src"),
                       "-c", str(SOURCE), "-o", str(obj)]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            symbols = subprocess.run([nm, "-C", "-u", str(obj)], capture_output=True, text=True)
            self.assertEqual(symbols.returncode, 0, symbols.stderr)
            for forbidden in ("operator new", "malloc", "calloc", "realloc", "aligned_alloc"):
                self.assertNotIn(forbidden, symbols.stdout)
            # Production builds do not define HORIZON_NATIVE_PROBE. The file
            # must compile without Arduino and must not define setup()/loop().
            poison = poison_platform_headers(root / "poison")
            disabled = root / "disabled.o"
            result = subprocess.run([self.cxx, "-std=c++17", "-I", str(poison), "-c", str(PROBE),
                                     "-o", str(disabled)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            symbols = subprocess.run([nm, "-C", "--defined-only", str(disabled)], capture_output=True, text=True)
            self.assertEqual(symbols.returncode, 0, symbols.stderr)
            self.assertNotIn("setup()", symbols.stdout)
            self.assertNotIn("loop()", symbols.stdout)
            for template, error in (("17, 256", "relay queue exceeds"), ("1, 0", "relay seen capacity"),
                                    ("1, 257", "relay seen capacity")):
                with self.subTest(template=template):
                    source = root / "bounds.cpp"
                    source.write_text('#include "horizon/HzMeshRelay.h"\n'
                                      f'static_assert(sizeof(HzMeshRelay<{template}>) > 0, "instantiate");\n',
                                      encoding="utf-8")
                    result = subprocess.run([self.cxx, "-std=c++17", "-I", str(ROOT / "src"), "-fsyntax-only",
                                             str(source)], capture_output=True, text=True)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn(error, result.stderr)

    def test_native_diagnostic_entry_on_host(self):
        with tempfile.TemporaryDirectory(prefix="gm-native-probe-") as directory:
            root = Path(directory)
            poison = poison_platform_headers(root / "poison")
            flags = ["-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror"]
            if SANITIZE:
                flags += ["-O1", "-g", "-fno-pie", "-no-pie", "-fno-omit-frame-pointer", "-fsanitize=address,undefined"]
            binary = root / "probe"
            command = [self.cxx, *flags, "-DHORIZON_NATIVE_PROBE", "-I", str(PROBE_FIXTURES),
                       "-I", str(poison), "-I", str(ROOT / "src"),
                       str(SOURCE), str(AIRTIME), str(AIRTIME_BUDGET), str(PROBE),
                       str(PROBE_FIXTURES / "probe_host.cpp"), "-o", str(binary)]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            for disallowed in ("HORIZON_UI", "HORIZON_PACKET_LINK"):
                with self.subTest(disallowed=disallowed):
                    result = subprocess.run([self.cxx, "-std=c++17", "-DHORIZON_NATIVE_PROBE", f"-D{disallowed}",
                                             "-I", str(PROBE_FIXTURES), "-I", str(ROOT / "src"),
                                             "-fsyntax-only", str(PROBE)], capture_output=True, text=True)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn("Native diagnostic probe must not be combined", result.stderr)

    def test_native_config_is_compile_only_and_excludes_the_application(self):
        config = configparser.ConfigParser(interpolation=None)
        config.read(ROOT / "native/platformio.ini", encoding="utf-8")
        self.assertEqual(config["platformio"]["src_dir"], "../src")
        base = config["env"]
        self.assertEqual(base["board"], "elecrow-adv-s3")
        self.assertEqual(base["framework"], "arduino")
        self.assertNotIn("lib_deps", base)
        filters = base["build_src_filter"].split()
        self.assertEqual(filters, ["-<*>", "+<horizon/HzMeshRelay.cpp>", "+<horizon/HzLoRaAirtime.cpp>",
                                   "+<horizon/HzTxAirtimeBudget.cpp>", "+<horizon/HzNativeProbe.cpp>"])
        self.assertEqual(config["platformio"]["default_envs"], "native-relay-probe")
        self.assertIn("env:native-relay-probe", config)
        self.assertIn("HORIZON_NATIVE_PROBE", base["build_flags"])

    def test_not_connected_to_existing_radio_or_ui(self):
        for relative in ("src/main.cpp", "src/horizon/HorizonView.cpp", "src/horizon/HorizonView.h",
                         "src/horizon/HorizonMeshtasticRadio.cpp", "src/horizon/HorizonMeshtasticRx.cpp"):
            path = ROOT / relative
            self.assertNotIn("HzMeshRelay", path.read_text(encoding="utf-8"), relative)


if __name__ == "__main__":
    unittest.main()
