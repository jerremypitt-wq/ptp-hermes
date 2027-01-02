"""Offline checks of the experimental LoRa formula and airtime ledger.

The rational reference and synthetic traffic are NOT a radio, cryptographic,
firmware, legal-compliance or hardware test. Set HORIZON_AIRTIME_SANITIZE=1
for ASAN/UBSAN on a supported Linux host.
"""
from fractions import Fraction
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
AIRTIME = ROOT / "src/horizon/HzLoRaAirtime.cpp"
BUDGET = ROOT / "src/horizon/HzTxAirtimeBudget.cpp"
RELAY = ROOT / "src/horizon/HzMeshRelay.cpp"
HARNESS = ROOT / "tools/tests/fixtures/native_airtime/airtime_harness.cpp"
SANITIZE = os.environ.get("HORIZON_AIRTIME_SANITIZE") == "1"


def poison_platform_headers(root):
    for name in ("Arduino.h", "FS.h", "LittleFS.h", "FSCommon.h", "lvgl.h", "RadioLib.h",
                 "meshtastic/mesh.pb.h", "graphics/common/NodeStore.h", "graphics/common/ViewController.h"):
        path = root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text('#error "airtime core must be independent of platform and radio"\n', encoding="utf-8")
    return root


def ceil_fraction(number):
    return -(-number.numerator // number.denominator)


def lora_reference(bandwidth, sf, coding, preamble, flags, length):
    # An independent rational form of the standard SF7..12 LoRa packet-time
    # equation. Explicit/implicit header, CRC and LDRO are actual inputs, not
    # inferred radio settings. No rounding to milliseconds or float error.
    implicit, crc, ldro = bool(flags & 1), bool(flags & 2), bool(flags & 4)
    bits = 8 * length - 4 * sf + 28 + 16 * crc - 20 * implicit
    groups = max(0, ceil_fraction(Fraction(bits, 4 * (sf - 2 * ldro))))
    symbols = Fraction(preamble + 8 + groups * coding) + Fraction(17, 4)
    return ceil_fraction(symbols * Fraction((1 << sf) * 1_000_000, bandwidth))


class NativeAirtimeRuntime(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.cxx = shutil.which("g++")
        if not cls.cxx:
            raise unittest.SkipTest("g++ unavailable")
        cls.temp = tempfile.TemporaryDirectory(prefix="gm-airtime-")
        cls.root = Path(cls.temp.name)
        cls.poison = poison_platform_headers(cls.root / "poison")
        cls.binary = cls.root / "airtime"
        flags = ["-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror", "-O1"]
        if SANITIZE:
            flags += ["-g", "-fno-pie", "-no-pie", "-fno-omit-frame-pointer", "-fsanitize=address,undefined"]
        command = [cls.cxx, *flags, "-I", str(cls.poison), "-I", str(ROOT / "src"),
                   str(AIRTIME), str(BUDGET), str(RELAY), str(HARNESS), "-o", str(cls.binary)]
        result = subprocess.run(command, capture_output=True, text=True)
        if result.returncode:
            cls.temp.cleanup()
            raise AssertionError(result.stdout + result.stderr)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def run_binary(self, *args):
        env = os.environ.copy()
        if SANITIZE:
            env["ASAN_OPTIONS"] = "detect_leaks=1:halt_on_error=1"
            env["UBSAN_OPTIONS"] = "halt_on_error=1"
        result = subprocess.run([str(self.binary), *args], capture_output=True, text=True, env=env)
        self.assertEqual(result.returncode, 0, result.stdout[-2000:] + result.stderr)
        return result.stdout

    def test_budget_rollover_failures_and_composition(self):
        output = self.run_binary()
        self.assertIn("200000 simulated airtime-accounting actions across 8 seeds; no radio", output)

    def test_fractional_reference_matrix(self):
        rows = self.run_binary("--vectors").splitlines()
        self.assertEqual(len(rows), 3 * 6 * 4 * 4 * 8 * 15)
        for row in rows:
            bandwidth, sf, coding, preamble, flags, length, actual = map(int, row.split())
            expected = lora_reference(bandwidth, sf, coding, preamble, flags, length)
            self.assertEqual(actual, expected, row)

    def test_no_heap_symbols_and_static_capacity_limits(self):
        nm = shutil.which("nm")
        if not nm:
            self.skipTest("nm unavailable")
        for source in (AIRTIME, BUDGET):
            with self.subTest(source=source.name):
                obj = self.root / (source.stem + ".o")
                result = subprocess.run([self.cxx, "-std=c++17", "-fno-exceptions", "-fno-rtti",
                                         "-I", str(self.poison), "-I", str(ROOT / "src"), "-c", str(source),
                                         "-o", str(obj)], capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stderr)
                result = subprocess.run([nm, "-C", "-u", str(obj)], capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stderr)
                for forbidden in ("operator new", "malloc", "calloc", "realloc", "aligned_alloc"):
                    self.assertNotIn(forbidden, result.stdout)
        for capacity in (0, 129):
            with self.subTest(capacity=capacity):
                source = self.root / "invalid_capacity.cpp"
                source.write_text('#include "horizon/HzTxAirtimeBudget.h"\n'
                                  f'static_assert(sizeof(HzTxAirtimeBudget<{capacity}>) > 0, "instantiate");\n',
                                  encoding="utf-8")
                result = subprocess.run([self.cxx, "-std=c++17", "-I", str(ROOT / "src"), "-fsyntax-only",
                                         str(source)], capture_output=True, text=True)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("airtime budget capacity must be 1..128", result.stderr)

    def test_pinned_reference_rejects_changed_source(self):
        wrong = self.root / "not-pinned.cpp"
        wrong.write_text("not the expected RadioLib source\n", encoding="utf-8")
        result = subprocess.run([sys.executable, str(ROOT / "tools/tests/check_airtime_radiolib.py"), str(wrong)],
                                capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("unexpected RadioLib source checksum", result.stderr + result.stdout)

    def test_not_connected_to_current_radio_or_ui(self):
        for name in ("src/main.cpp", "src/horizon/HorizonView.cpp", "src/horizon/HorizonView.h",
                     "src/horizon/HorizonMeshtasticRadio.cpp", "src/horizon/HorizonMeshtasticRx.cpp"):
            content = (ROOT / name).read_text(encoding="utf-8")
            for identifier in ("HzLoRaAirtime", "HzTxAirtimeBudget"):
                self.assertNotIn(identifier, content, name)


if __name__ == "__main__":
    unittest.main()
