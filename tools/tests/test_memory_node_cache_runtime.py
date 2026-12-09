"""Test the experimental fixed-memory node cache, without enabling it.

The cache and read-only retention advisor have no radio, persistence, crypto,
Meshtastic, LVGL or platform requirements. A comparison harness uses a simulated
adapter; check_radio_real_headers.sh repeats it with real stores. Set
HORIZON_CACHE_SANITIZE=1 for ASAN/UBSAN when the toolchain supports them.
"""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
FIXTURES = ROOT / "tools/tests/fixtures/radio_boundary"
CACHE = ROOT / "src/horizon/HzMemoryNodeCache.cpp"
ADVISOR = ROOT / "src/horizon/HzNodeRetentionAdvisor.cpp"
ADAPTER = ROOT / "src/horizon/HorizonMeshtasticRadio.cpp"
SANITIZE = os.environ.get("HORIZON_CACHE_SANITIZE") == "1"


def flags():
    base = ["-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror"]
    if SANITIZE:
        base += ["-O1", "-g", "-fno-pie", "-no-pie", "-fno-omit-frame-pointer", "-fsanitize=address,undefined"]
    return base


def run_checked(test, cmd):
    built = subprocess.run(cmd, capture_output=True, text=True)
    test.assertEqual(built.returncode, 0, built.stdout + built.stderr)
    env = os.environ.copy()
    if SANITIZE:
        env["ASAN_OPTIONS"] = "detect_leaks=1:halt_on_error=1"
        env["UBSAN_OPTIONS"] = "halt_on_error=1"
    result = subprocess.run([cmd[-1]], capture_output=True, text=True, env=env)
    test.assertEqual(result.returncode, 0, result.stdout + result.stderr)


def poison_platform_headers(poison):
    for relative in ("meshtastic/mesh.pb.h", "meshtastic/telemetry.pb.h",
                     "graphics/common/NodeStore.h", "graphics/common/ViewController.h",
                     "Arduino.h", "lvgl.h", "FS.h"):
        path = poison / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text('#error "memory cache and advisor must be platform-independent"\n', encoding="utf-8")
    return poison


class MemoryNodeCacheRuntime(unittest.TestCase):
    def setUp(self):
        self.cxx = shutil.which("g++")
        if not self.cxx:
            self.skipTest("g++ unavailable")

    def test_pure_cache_without_platform_headers_or_heap(self):
        with tempfile.TemporaryDirectory(prefix="gm-memory-cache-") as directory:
            temp = Path(directory)
            # Fail the compile if an accidental platform/transport dependency
            # sneaks into either the public header or its implementation.
            poison = poison_platform_headers(temp / "poison")
            binary = temp / "cache"
            cmd = ([self.cxx] + flags() + ["-I", str(poison), "-I", str(ROOT / "src"), str(CACHE),
                                          str(FIXTURES / "memory_node_cache.cpp"), "-o", str(binary)])
            run_checked(self, cmd)

    def test_read_only_retention_advice_without_platform_dependencies(self):
        with tempfile.TemporaryDirectory(prefix="gm-retention-advisor-") as directory:
            temp = Path(directory)
            poison = poison_platform_headers(temp / "poison")
            binary = temp / "advisor"
            cmd = ([self.cxx] + flags() + ["-I", str(poison), "-I", str(ROOT / "src"), str(CACHE), str(ADVISOR),
                                          str(FIXTURES / "node_retention_advisor.cpp"), "-o", str(binary)])
            run_checked(self, cmd)

    def test_cache_object_has_no_allocation_symbols(self):
        nm = shutil.which("nm")
        if not nm:
            self.skipTest("nm unavailable")
        with tempfile.TemporaryDirectory(prefix="gm-cache-symbols-") as directory:
            for source in (CACHE, ADVISOR):
                with self.subTest(source=source.name):
                    obj = Path(directory) / f"{source.stem}.o"
                    command = [self.cxx, "-std=c++17", "-fno-exceptions", "-fno-rtti", "-I", str(ROOT / "src"),
                               "-c", str(source), "-o", str(obj)]
                    result = subprocess.run(command, capture_output=True, text=True)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    result = subprocess.run([nm, "-C", "-u", str(obj)], capture_output=True, text=True)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    # A virtual deleting destructor may reference operator delete,
                    # but operations themselves must not request allocations.
                    for forbidden in ("operator new", "malloc", "calloc", "realloc", "aligned_alloc"):
                        self.assertNotIn(forbidden, result.stdout)

    def test_selected_legacy_semantics_and_explicit_differences(self):
        with tempfile.TemporaryDirectory(prefix="gm-cache-comparison-") as directory:
            for panel in ("35", "50", "70"):
                for firmware in (False, True):
                    with self.subTest(panel=panel, firmware=firmware):
                        binary = Path(directory) / f"comparison-{panel}-{int(firmware)}"
                        cmd = ([self.cxx] + flags() + ["-DARDUINO_ARCH_ESP32", f"-DHORIZON_PANEL_{panel}",
                               "-DHORIZON_PACKET_LINK" if firmware else "-DARCH_ESP32",
                               "-I", str(FIXTURES), "-I", str(ROOT / "src"), str(ADAPTER), str(CACHE), str(ADVISOR),
                               str(FIXTURES / "memory_node_comparison.cpp"), "-o", str(binary)])
                        run_checked(self, cmd)

    def test_capacity_bound_and_no_runtime_switch(self):
        with tempfile.TemporaryDirectory(prefix="gm-cache-bound-") as directory:
            source = Path(directory) / "too-large.cpp"
            source.write_text('#include "horizon/HzMemoryNodeCache.h"\nHzMemoryNodeCache<251> tooLarge;\n',
                              encoding="utf-8")
            result = subprocess.run([self.cxx, "-std=c++17", "-fsyntax-only", "-I", str(ROOT / "src"), str(source)],
                                    capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0, "capacity 251 must not compile")
            self.assertIn("node cache capacity exceeds", result.stderr)
        view = (ROOT / "src/horizon/HorizonView.cpp").read_text(encoding="utf-8")
        header = (ROOT / "src/horizon/HorizonView.h").read_text(encoding="utf-8")
        transport = ADAPTER.read_text(encoding="utf-8") + ADAPTER.with_suffix(".h").read_text(encoding="utf-8")
        cache = CACHE.read_text(encoding="utf-8") + CACHE.with_suffix(".h").read_text(encoding="utf-8")
        production = view + header + transport
        self.assertNotIn("HzMemoryNodeCache", production)
        self.assertNotIn("HzNodeRetention", production + cache)
        self.assertIn("new GmMeshtasticController", view)


if __name__ == "__main__":
    unittest.main()
