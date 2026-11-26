"""Offline checks against the exact pinned Meshtastic source and host doubles.

These tests exercise the real overlay CLI, including rejected changes and
reversion, and the patched saveToDisk body with simulated power/filesystem
results. They are not an ESP firmware build, physical flash or power-cut test.
"""
from pathlib import Path
import gzip
import hashlib
import importlib.util
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
FIXTURES = ROOT / "tools/tests/fixtures/overlay"
OVERLAY = ROOT / "fw/overlay.py"

spec = importlib.util.spec_from_file_location("germes_overlay_storage_test", OVERLAY)
overlay = importlib.util.module_from_spec(spec)
spec.loader.exec_module(overlay)
STOCK_NODEDB = gzip.decompress((FIXTURES / "NodeDB.cpp.gz").read_bytes())
STOCK_FS = (FIXTURES / "FSCommon.h").read_bytes().replace(b"\r\n", b"\n")


def function(source, signature):
    start = source.index(signature)
    return source[start:source.index("\n}\n", start) + 3]


def make_fw(root, crlf=False):
    root = Path(root)
    (root / "src/graphics").mkdir(parents=True)
    (root / "src/mesh").mkdir()
    (root / "src/graphics/tftSetup.cpp").write_bytes(b"// original tft\n")
    ending = lambda data: data.replace(b"\n", b"\r\n") if crlf else data
    (root / "src/FSCommon.h").write_bytes(ending(STOCK_FS))
    (root / "src/mesh/NodeDB.cpp").write_bytes(ending(STOCK_NODEDB))
    for relative in overlay.WRITE_DEPENDENCIES:
        data = (FIXTURES / Path(relative).name).read_bytes().replace(b"\r\n", b"\n")
        (root / relative).write_bytes(ending(data))
    (root / "platformio.ini").write_text("device-ui #" + overlay.DEVICEUI_PIN + "\n", encoding="utf-8")
    return root


def snapshot(root):
    result = {}
    for path in sorted(root.rglob("*")):
        name = path.relative_to(root).as_posix()
        if path.is_symlink():
            result[name] = ("symlink", os.readlink(path))
        elif path.is_file():
            result[name] = ("file", path.read_bytes())
        elif path.is_dir():
            result[name] = ("dir",)
    return result


def run_overlay(root, *flags):
    return subprocess.run([sys.executable, str(OVERLAY), "--fw", str(root), "--panel", "35",
                           "--no-bootpatch", *flags], capture_output=True, text=True)


class OverlayStorage(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory(prefix="gm-storage-overlay-")
        self.fw = make_fw(Path(self.directory.name) / "fw")
        self.fs = self.fw / "src/FSCommon.h"
        self.node = self.fw / "src/mesh/NodeDB.cpp"
        self.fs_backup = Path(str(self.fs) + ".stock-germes")
        self.node_backup = Path(str(self.node) + ".stock-germes")

    def tearDown(self):
        self.directory.cleanup()

    def apply(self, *flags):
        result = run_overlay(self.fw, *flags)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result

    def reject_without_changes(self, *flags):
        before = snapshot(self.fw)
        result = run_overlay(self.fw, *flags)
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(snapshot(self.fw), before, result.stdout + result.stderr)
        return result

    def test_fixture_is_real_pin_and_exact_patch_preserves_manual_reset(self):
        self.assertEqual(hashlib.sha256(STOCK_FS).hexdigest(), overlay.FS_SHA256)
        self.assertEqual(hashlib.sha256(STOCK_NODEDB).hexdigest(), overlay.NODEDB_SHA256)
        self.assertEqual(STOCK_NODEDB.count(overlay.NODEDB_FORMAT_OLD), 1)
        self.assertEqual(STOCK_NODEDB.count(b"const bool formatted = fsFormat();"), 1)
        for relative, digest in overlay.WRITE_DEPENDENCIES.items():
            self.assertEqual(hashlib.sha256((self.fw / relative).read_bytes()).hexdigest(), digest)
        before = snapshot(self.fw)
        self.apply("--dry-run")
        self.assertEqual(snapshot(self.fw), before)
        self.apply()
        self.assertEqual(self.fs_backup.read_bytes(), STOCK_FS)
        self.assertEqual(self.node_backup.read_bytes(), STOCK_NODEDB)
        patched = self.node.read_text(encoding="utf-8")
        original = STOCK_NODEDB.decode("utf-8")
        for signature in ("bool NodeDB::factoryReset(", "void NodeDB::resetNodes("):
            self.assertEqual(function(original, signature), function(patched, signature), signature)
        save = function(patched, "bool NodeDB::saveToDisk(int saveWhat)")
        self.assertNotIn("fsFormat(", save)
        self.assertIn("filesystemStillReadable()", save)
        self.assertIn("GermesStorageFault::noteRadioSaveFailure()", save)
        node_save = function(patched, "bool NodeDB::saveNodeDatabaseToDisk()")
        proto_save = function(patched, "bool NodeDB::saveProto(")
        self.assertIn(overlay.NODEDB_WRITE_SAFE.decode(), node_save)
        self.assertIn(overlay.NODEDB_PROTO_SAFE.decode(), proto_save)
        self.assertIn(overlay.FS_SAFE, self.fs.read_bytes())
        # The whole checked file, not only a snippet, round-trips to the pin.
        self.assertEqual(overlay.replace_checked(self.node.read_bytes(), overlay.NODEDB_PATCHES, reverse=True), STOCK_NODEDB)
        stable = (self.fs.read_bytes(), self.node.read_bytes(), self.fs_backup.read_bytes(), self.node_backup.read_bytes())
        self.apply()
        self.assertEqual(stable, (self.fs.read_bytes(), self.node.read_bytes(), self.fs_backup.read_bytes(), self.node_backup.read_bytes()))
        applied = snapshot(self.fw)
        self.apply("--revert", "--dry-run")
        self.assertEqual(snapshot(self.fw), applied)
        self.apply("--revert")
        self.assertEqual(snapshot(self.fw), before)
        self.apply()  # a clean revert can be applied again

    def test_windows_crlf_and_previous_fs_only_overlay(self):
        with tempfile.TemporaryDirectory(prefix="gm-overlay-crlf-") as directory:
            fw = make_fw(Path(directory) / "fw", crlf=True)
            fs = fw / "src/FSCommon.h"
            node = fw / "src/mesh/NodeDB.cpp"
            original_fs, original_node = fs.read_bytes(), node.read_bytes()
            # Simulate a user upgrading the previous version of this overlay.
            Path(str(fs) + ".stock-germes").write_bytes(original_fs)
            fs.write_bytes(original_fs.replace(overlay.FS_OLD, overlay.FS_SAFE))
            result = run_overlay(fw)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertNotIn(b"\n", node.read_bytes().replace(b"\r\n", b""))
            self.assertEqual(Path(str(node) + ".stock-germes").read_bytes(), original_node)
            result = run_overlay(fw, "--revert")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertEqual(fs.read_bytes(), original_fs)
            self.assertEqual(node.read_bytes(), original_node)

    def test_unexpected_source_cannot_be_forced_and_no_copy_occurs(self):
        # A new format call outside the expected function is also rejected.
        self.node.write_bytes(STOCK_NODEDB + b"\nvoid unexpected() { fsFormat(); }\n")
        result = self.reject_without_changes("--force")
        self.assertIn("NodeDB.cpp", result.stderr)
        self.assertFalse((self.fw / "src/germes").exists())
        self.node.write_bytes(STOCK_NODEDB)
        self.fs.write_bytes(STOCK_FS.replace(overlay.FS_OLD, overlay.FS_OLD + b"\n" + overlay.FS_OLD))
        result = self.reject_without_changes("--force", "--dry-run")
        self.assertIn("FSCommon.h", result.stderr)

    def test_mixed_line_endings_are_rejected(self):
        self.node.write_bytes(STOCK_NODEDB.replace(b"\n", b"\r\n", 1))
        self.reject_without_changes()

    def test_changed_write_dependencies_fail_closed_even_with_force(self):
        for relative in overlay.WRITE_DEPENDENCIES:
            with self.subTest(path=relative), tempfile.TemporaryDirectory(prefix="gm-overlay-dep-") as directory:
                fw = make_fw(Path(directory) / "fw")
                dependency = fw / relative
                dependency.write_bytes(dependency.read_bytes() + b"\n// unrelated local change\n")
                before = snapshot(fw)
                result = run_overlay(fw, "--force")
                self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertEqual(snapshot(fw), before)
                self.assertIn(Path(relative).name, result.stderr)

    def test_modified_managed_source_stops_apply_and_revert(self):
        self.apply()
        self.node.write_bytes(self.node.read_bytes() + b"\n// local work\n")
        self.reject_without_changes("--force")
        self.reject_without_changes("--revert")

    def test_bad_backup_or_missing_patched_backup_is_never_overwritten(self):
        for which in ("fs-bad", "node-bad", "fs-missing", "node-missing"):
            with self.subTest(which=which), tempfile.TemporaryDirectory(prefix="gm-overlay-backup-") as directory:
                fw = make_fw(Path(directory) / "fw")
                self.assertEqual(run_overlay(fw).returncode, 0)
                target = fw / ("src/FSCommon.h.stock-germes" if which.startswith("fs") else "src/mesh/NodeDB.cpp.stock-germes")
                if which.endswith("bad"):
                    target.write_bytes(b"local user data, not a stock backup\n")
                else:
                    target.unlink()
                before = snapshot(fw)
                for flags in (("--force",), ("--revert",)):
                    result = run_overlay(fw, *flags)
                    self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertEqual(snapshot(fw), before)

    def test_foreign_backup_on_stock_tree_is_rejected(self):
        self.node_backup.write_bytes(b"do not overwrite")
        self.reject_without_changes()
        self.reject_without_changes("--revert")

    def test_symlink_to_managed_file_or_backup_is_rejected(self):
        with tempfile.TemporaryDirectory(prefix="gm-overlay-link-") as directory:
            outside = Path(directory) / "outside"
            outside.write_bytes(b"outside contents")
            try:
                self.node_backup.symlink_to(outside)
            except (OSError, NotImplementedError):
                self.skipTest("symlinks unavailable")
            self.reject_without_changes()
            self.assertEqual(outside.read_bytes(), b"outside contents")

    def test_failed_atomic_replace_keeps_source_and_backup_revertible(self):
        initial = snapshot(self.fw)
        # Injection is confined to this subprocess; production has no bypass flag.
        script = '''
import importlib.util, os, sys
p, fw, blocked = sys.argv[1:]
s = importlib.util.spec_from_file_location("overlay_injected", p)
m = importlib.util.module_from_spec(s); s.loader.exec_module(m)
replace = os.replace
def fail(source, target):
    if target.endswith(blocked):
        raise OSError("injected replace failure")
    return replace(source, target)
m.os.replace = fail
sys.argv = [p, "--fw", fw, "--panel", "35", "--no-bootpatch"]
try: m.main()
except (OSError, ValueError) as e:
    print(e, file=sys.stderr); sys.exit(2)
'''
        for blocked in ("FSCommon.h", "NodeDB.cpp"):
            with self.subTest(blocked=blocked), tempfile.TemporaryDirectory(prefix="gm-overlay-write-") as directory:
                fw = make_fw(Path(directory) / "fw")
                before = snapshot(fw)
                result = subprocess.run([sys.executable, "-c", script, str(OVERLAY), str(fw), blocked],
                                        capture_output=True, text=True)
                self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn("injected replace failure", result.stderr)
                target = fw / ("src/FSCommon.h" if blocked == "FSCommon.h" else "src/mesh/NodeDB.cpp")
                stock = STOCK_FS if blocked == "FSCommon.h" else STOCK_NODEDB
                self.assertEqual(target.read_bytes(), stock)
                self.assertEqual(Path(str(target) + ".stock-germes").read_bytes(), stock)
                self.assertFalse(list(fw.rglob(".germes-overlay-*")))
                reverted = run_overlay(fw, "--revert")
                self.assertEqual(reverted.returncode, 0, reverted.stdout + reverted.stderr)
                self.assertEqual(snapshot(fw), before)
        self.assertEqual(snapshot(self.fw), initial)

    def test_missing_managed_file_can_be_restored_from_verified_backup(self):
        self.apply()
        self.node.unlink()
        self.apply("--revert")
        self.assertEqual(self.node.read_bytes(), STOCK_NODEDB)
        self.assertFalse(self.node_backup.exists())

    def test_fs_begin_argument_on_esp_shaped_double(self):
        if sys.platform.startswith("win"):
            self.skipTest("C++ host doubles run in Linux CI; CLI checks run on Windows")
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ unavailable")
        self.apply()
        tmp = Path(self.directory.name) / "mount"
        (tmp / "stub").mkdir(parents=True)
        (tmp / "stock").mkdir()
        (tmp / "stock/FSCommon.h").write_bytes(STOCK_FS)
        (tmp / "stub/configuration.h").write_text(
            "#pragma once\n#include <stddef.h>\n#include <stdint.h>\nstruct meshtastic_FileInfo {};\n", encoding="utf-8")
        shutil.copyfile(FIXTURES / "fs_mount_harness.cpp", tmp / "fs_mount_harness.cpp")
        (tmp / "stub/LittleFS.h").write_text(
            "#pragma once\nstruct FakeFS { int mountCalls=0, autoFormatCalls=0; "
            "bool begin(bool flag) { ++mountCalls; if (flag) ++autoFormatCalls; return false; } };\n"
            "inline FakeFS LittleFS;\n", encoding="utf-8")
        for header_dir, expect in ((self.fw / "src", 0), (tmp / "stock", 1)):
            with self.subTest(expect_autoformat=expect):
                binary = tmp / f"mount-{expect}"
                result = subprocess.run([cxx, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-D",
                                         f"EXPECT_AUTOFORMAT={expect}", "-I", str(header_dir), "-I", str(tmp / "stub"),
                                         str(tmp / "fs_mount_harness.cpp"), "-o", str(binary)],
                                        capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                result = subprocess.run([str(binary)], capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_pinned_safefile_and_saveproto_against_fake_fs(self):
        if sys.platform.startswith("win"):
            self.skipTest("C++ host doubles run in Linux CI; CLI checks run on Windows")
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ unavailable")
        self.apply()
        tmp = Path(self.directory.name) / "safefile"
        tmp.mkdir()
        for name in ("SafeFile.cpp", "SafeFile.h"):
            shutil.copyfile(FIXTURES / name, tmp / name)
        original = STOCK_NODEDB.decode("utf-8")
        patched = self.node.read_text(encoding="utf-8")
        signature = "bool NodeDB::saveProto("
        old_save = function(original, signature).replace(signature, "bool NodeDB::stockSaveProto(", 1)
        new_save = function(patched, signature)
        writecb = function((FIXTURES / "mesh-pb-constants.cpp").read_text(encoding="utf-8"), "bool writecb(")
        template = (FIXTURES / "safe_file_host/harness.cpp").read_text(encoding="utf-8")
        for marker in ("// @PINNED_WRITECB@", "// @STOCK_SAVE_PROTO@", "// @PATCHED_SAVE_PROTO@"):
            self.assertEqual(template.count(marker), 1)
        source = (template.replace("// @PINNED_WRITECB@", writecb)
                  .replace("// @STOCK_SAVE_PROTO@", old_save)
                  .replace("// @PATCHED_SAVE_PROTO@", new_save))
        (tmp / "harness.cpp").write_text(source, encoding="utf-8")
        binary = tmp / "safefile-test"
        flags = ["-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror"]
        if os.environ.get("GERMES_STORAGE_SANITIZE") == "1":
            flags += ["-O1", "-g", "-fno-pie", "-no-pie", "-fno-omit-frame-pointer", "-fsanitize=address,undefined"]
        result = subprocess.run([cxx, *flags, "-I", str(tmp), "-I", str(FIXTURES / "safe_file_host"),
                                 "-I", str(ROOT / "src"), str(tmp / "SafeFile.cpp"), str(tmp / "harness.cpp"),
                                 "-o", str(binary)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        result = subprocess.run([str(binary)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_patched_save_function_on_host_doubles(self):
        if sys.platform.startswith("win"):
            self.skipTest("C++ host doubles run in Linux CI; CLI checks run on Windows")
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ unavailable")
        self.apply()
        patched = self.node.read_text(encoding="utf-8")
        save = function(patched, "bool NodeDB::saveToDisk(int saveWhat)")
        template = (FIXTURES / "save_to_disk_harness.cpp").read_text(encoding="utf-8")
        substitutions = {
            "// @PATCHED_SAVE_TO_DISK@": save,
            "// @PATCHED_NODE_SAVE_SNIPPET@": overlay.NODEDB_WRITE_SAFE.decode("utf-8"),
            "// @PATCHED_NODE_POWER_SNIPPET@": overlay.NODEDB_WRITE_POWER_SAFE.decode("utf-8"),
        }
        for marker, body in substitutions.items():
            self.assertEqual(template.count(marker), 1)
            template = template.replace(marker, body)
        source = Path(self.directory.name) / "save.cpp"
        binary = Path(self.directory.name) / "save"
        source.write_text(template, encoding="utf-8")
        flags = ["-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror", "-pthread"]
        if os.environ.get("GERMES_STORAGE_SANITIZE") == "1":
            flags += ["-O1", "-g", "-fno-pie", "-no-pie", "-fno-omit-frame-pointer", "-fsanitize=address,undefined"]
        result = subprocess.run([cxx, *flags, "-I", str(ROOT / "src"), str(source),
                                 str(ROOT / "src/germes/GermesStorageFault.cpp"), "-o", str(binary)],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for case in ("success", "retry1", "retry2", "readable", "unreadable", "power-start", "power-zero-mask",
                     "power-retry1", "power-retry2", "power-final", "direct-failure", "direct-success",
                     "direct-power", "atomic-flag"):
            with self.subTest(case=case):
                result = subprocess.run([str(binary), case], capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
