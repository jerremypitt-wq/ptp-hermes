"""Exercise the vendored NodeStore allocator with and without C++ exceptions.

The pinned ESP32 SDK config disables C++ exceptions; application compiler
flags can differ. Host doubles do not test target memory pressure or resets.
"""
import os
from pathlib import Path
import shutil
import signal
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

HARNESS = r'''
#include <cassert>
#include <cstdlib>
#include <limits>
#include <new>
#include <string>
#include "graphics/common/NodeStore.h"
static bool fail_alloc = false;
void *lv_malloc(size_t n) { return fail_alloc ? nullptr : std::malloc(n); }
void lv_free(void *p) { std::free(p); }
int main(int argc, char **argv) {
    NodeStoreAllocator<int> alloc;
    int *p = alloc.allocate(3);
    assert(p);
    p[0] = 42;
    assert(p[0] == 42);
    alloc.deallocate(p, 3);
    if (argc < 2) return 0;
    fail_alloc = true;
#ifdef EXCEPTIONS_ENABLED
    try {
#endif
        if (std::string(argv[1]) == "overflow")
            alloc.allocate(std::numeric_limits<size_t>::max() / sizeof(int) + 1);
        else
            alloc.allocate(1);
#ifdef EXCEPTIONS_ENABLED
    } catch (const std::bad_alloc &) {
        return 0;
    }
#endif
    return 7; // A failed allocation must never be returned as a usable pointer.
}
'''


class NodeStoreAllocatorCompatibility(unittest.TestCase):
    def test_allocator_with_and_without_exceptions(self):
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ unavailable")
        with tempfile.TemporaryDirectory(prefix="gm-nodestore-") as directory:
            tmp = Path(directory)
            (tmp / "lvgl.h").write_text(
                "#pragma once\n#include <stddef.h>\nvoid *lv_malloc(size_t);\nvoid lv_free(void *);\n",
                encoding="utf-8")
            (tmp / "meshtastic").mkdir()
            (tmp / "meshtastic/mesh.pb.h").write_text(
                "#pragma once\nenum meshtastic_HardwareModel { meshtastic_HardwareModel_UNSET };\n"
                "enum meshtastic_Config_DeviceConfig_Role { meshtastic_Config_DeviceConfig_Role_CLIENT };\n"
                "struct meshtastic_User;\n", encoding="utf-8")
            (tmp / "meshtastic/telemetry.pb.h").write_text(
                "#pragma once\nstruct meshtastic_DeviceMetrics;\nstruct meshtastic_EnvironmentMetrics;\n"
                "struct meshtastic_AirQualityMetrics;\nstruct meshtastic_PowerMetrics;\n", encoding="utf-8")
            source = tmp / "allocator.cpp"
            source.write_text(HARNESS, encoding="utf-8")
            for enabled in (False, True):
                with self.subTest(exceptions=enabled):
                    binary = tmp / ("exception" if enabled else "no-exception")
                    flags = ["-fexceptions", "-DEXCEPTIONS_ENABLED"] if enabled else ["-fno-exceptions"]
                    cmd = [cxx, "-std=c++17", *flags, "-I", str(tmp), "-I", str(ROOT / "fw/vendor"),
                           str(source), "-o", str(binary)]
                    result = subprocess.run(cmd, text=True, capture_output=True)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    for mode in (None, "failure", "overflow"):
                        args = [str(binary)] + ([mode] if mode else [])
                        run = subprocess.run(args, cwd=tmp, capture_output=True)
                        if enabled or mode is None:
                            self.assertEqual(run.returncode, 0, run.stderr)
                        else:
                            self.assertNotIn(run.returncode, (0, 7), "failed allocation returned normally")
                            if os.name == "posix":
                                self.assertEqual(run.returncode, -signal.SIGABRT, run.stderr)


if __name__ == "__main__":
    unittest.main()
