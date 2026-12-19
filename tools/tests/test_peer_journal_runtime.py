"""Experimental native peer journal; not connected to firmware or radio.

Exercises actual C++ code with fault-injected slots and a POSIX-only host adapter.
Set HORIZON_PEER_SANITIZE=1 for ASAN/UBSAN. No ESP or LittleFS backend, hardware,
secure identity, message encryption or real power-cut test is provided here.
"""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "src/horizon/HzPeerJournal.cpp"
FIXTURES = ROOT / "tools/tests/fixtures/peer_journal"
SANITIZE = os.environ.get("HORIZON_PEER_SANITIZE") == "1"


def flags():
    result = ["-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror"]
    if SANITIZE:
        result += ["-O1", "-g", "-fno-pie", "-no-pie", "-fno-omit-frame-pointer", "-fsanitize=address,undefined"]
    return result


def compile_binary(test, cxx, binary, fixture, include=()):
    command = ([cxx] + flags() + list(include) + ["-I", str(ROOT / "src"), str(SOURCE),
                                                    str(FIXTURES / fixture), "-o", str(binary)])
    result = subprocess.run(command, capture_output=True, text=True)
    test.assertEqual(result.returncode, 0, result.stdout + result.stderr)


def run(test, command):
    env = os.environ.copy()
    if SANITIZE:
        env["ASAN_OPTIONS"] = "detect_leaks=1:halt_on_error=1"
        env["UBSAN_OPTIONS"] = "halt_on_error=1"
    result = subprocess.run([str(c) for c in command], capture_output=True, text=True, env=env)
    test.assertEqual(result.returncode, 0, result.stdout + result.stderr)
    return result.stdout


def poison_platform_headers(directory):
    for relative in ("Arduino.h", "FS.h", "LittleFS.h", "FSCommon.h", "lvgl.h", "RadioLib.h",
                     "meshtastic/mesh.pb.h", "graphics/common/NodeStore.h", "graphics/common/ViewController.h"):
        path = directory / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text('#error "peer journal must remain platform/transport-independent"\n', encoding="utf-8")
    return directory


class PeerJournalRuntime(unittest.TestCase):
    def setUp(self):
        self.cxx = shutil.which("g++")
        if not self.cxx:
            self.skipTest("g++ unavailable")

    def test_simulated_storage_and_faults(self):
        with tempfile.TemporaryDirectory(prefix="gm-peer-journal-") as directory:
            root = Path(directory)
            poison = poison_platform_headers(root / "poison")
            binary = root / "journal"
            compile_binary(self, self.cxx, binary, "peer_journal.cpp", ["-I", str(poison)])
            output = run(self, [binary])
            self.assertIn("simulated storage only", output)
            self.assertIn("250-entry journal object:", output)

    @unittest.skipUnless(sys.platform.startswith("linux"), "POSIX/Linux host adapter only")
    def test_real_host_files_survive_process_restarts_and_detect_corruption(self):
        with tempfile.TemporaryDirectory(prefix="gm-peer-posix-") as directory:
            root = Path(directory)
            data = root / "data"
            data.mkdir()
            binary = root / "journal-posix"
            compile_binary(self, self.cxx, binary, "posix_host.cpp")
            self.assertIn("created generation 2", run(self, [binary, data, "initialize"]))
            self.assertIn("generation 3", run(self, [binary, data, "resume"]))
            self.assertIn("two process restarts", run(self, [binary, data, "inspect"]))
            self.assertIn("not an empty journal", run(self, [binary, root / "missing", "unmounted"]))
            banks = [data / "slot-0.hzpj", data / "slot-1.hzpj"]
            latest = max(banks, key=lambda p: int.from_bytes(p.read_bytes()[8:16], "little"))
            damaged = bytearray(latest.read_bytes())
            damaged[-1] ^= 1
            latest.write_bytes(damaged)
            before = {p.name: p.read_bytes() for p in banks}
            self.assertIn("no rewrite", run(self, [binary, data, "corrupt"]))
            self.assertEqual(before, {p.name: p.read_bytes() for p in banks})
            self.assertEqual(sorted(p.name for p in data.iterdir()), sorted(before))

    def test_no_allocation_and_compile_time_capacity_bound(self):
        nm = shutil.which("nm")
        if not nm:
            self.skipTest("nm unavailable")
        with tempfile.TemporaryDirectory(prefix="gm-peer-symbols-") as directory:
            root = Path(directory)
            obj = root / "journal.o"
            result = subprocess.run([self.cxx, "-std=c++17", "-fno-exceptions", "-fno-rtti", "-I",
                                     str(ROOT / "src"), "-c", str(SOURCE), "-o", str(obj)],
                                    capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            symbols = subprocess.run([nm, "-C", "-u", str(obj)], capture_output=True, text=True)
            self.assertEqual(symbols.returncode, 0, symbols.stderr)
            for forbidden in ("operator new", "malloc", "calloc", "realloc", "aligned_alloc"):
                self.assertNotIn(forbidden, symbols.stdout)
            too_large = root / "capacity.cpp"
            too_large.write_text('#include "horizon/HzPeerJournal.h"\n'
                                 'static_assert(sizeof(HzPeerJournal<251>) > 0, "instantiate");\n', encoding="utf-8")
            result = subprocess.run([self.cxx, "-std=c++17", "-I", str(ROOT / "src"), "-fsyntax-only", str(too_large)],
                                    capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("peer journal capacity exceeds", result.stderr)

    def test_not_yet_connected_to_production(self):
        paths = [ROOT / "src/horizon/HorizonView.cpp", ROOT / "src/horizon/HorizonView.h",
                 ROOT / "src/horizon/HorizonMeshtasticRadio.cpp", ROOT / "src/horizon/HorizonMeshtasticRadio.h"]
        for path in paths:
            self.assertNotIn("HzPeerJournal", path.read_text(encoding="utf-8"), path.name)


if __name__ == "__main__":
    unittest.main()
