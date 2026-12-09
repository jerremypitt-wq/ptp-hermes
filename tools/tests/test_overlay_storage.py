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
import tarfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
FIXTURES = ROOT / "tools/tests/fixtures/overlay"
OVERLAY = ROOT / "fw/overlay.py"

spec = importlib.util.spec_from_file_location("horizon_overlay_storage_test", OVERLAY)
overlay = importlib.util.module_from_spec(spec)
spec.loader.exec_module(overlay)
STOCK_NODEDB = gzip.decompress((FIXTURES / "NodeDB.cpp.gz").read_bytes())
STOCK_FS = (FIXTURES / "FSCommon.h").read_bytes().replace(b"\r\n", b"\n")
PKI_FIXTURES = ROOT / "tools/tests/fixtures/meshtastic_pki"
STOCK_CRYPTO = gzip.decompress((PKI_FIXTURES / "CryptoEngine.cpp.gz").read_bytes())
STOCK_TEXT_MODULE = gzip.decompress((PKI_FIXTURES / "TextMessageModule.cpp.gz").read_bytes())
PROTO_NAMES = ("deviceonly.pb.h", "deviceonly.pb.cpp", "deviceonly_legacy.pb.h", "deviceonly_legacy.pb.cpp")
with tarfile.open(FIXTURES / "proto_test_sources.tar.gz", "r:gz") as archive:
    STOCK_PROTO = {name: archive.extractfile("meshtastic/" + name).read() for name in PROTO_NAMES}


def function(source, signature):
    start = source.index(signature)
    return source[start:source.index("\n}\n", start) + 3]


def make_fw(root, crlf=False):
    root = Path(root)
    (root / "src/graphics").mkdir(parents=True)
    (root / "src/mesh").mkdir()
    (root / "src/modules").mkdir()
    (root / "src/graphics/tftSetup.cpp").write_bytes(b"// original tft\n")
    ending = lambda data: data.replace(b"\n", b"\r\n") if crlf else data
    (root / "src/FSCommon.h").write_bytes(ending(STOCK_FS))
    (root / "src/mesh/NodeDB.cpp").write_bytes(ending(STOCK_NODEDB))
    (root / "src/mesh/CryptoEngine.cpp").write_bytes(ending(STOCK_CRYPTO))
    (root / "src/modules/TextMessageModule.cpp").write_bytes(ending(STOCK_TEXT_MODULE))
    for name in ("NodeDBLegacyMigration.cpp", "WarmNodeStore.cpp"):
        (root / "src/mesh" / name).write_bytes(ending((FIXTURES / name).read_bytes().replace(b"\r\n", b"\n")))
    for relative in overlay.WRITE_DEPENDENCIES:
        name = Path(relative).name
        data = STOCK_PROTO[name] if "/generated/meshtastic/" in relative else (FIXTURES / name).read_bytes()
        data = data.replace(b"\r\n", b"\n")
        (root / relative).parent.mkdir(parents=True, exist_ok=True)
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
        self.legacy = self.fw / "src/mesh/NodeDBLegacyMigration.cpp"
        self.warm = self.fw / "src/mesh/WarmNodeStore.cpp"
        self.crypto = self.fw / "src/mesh/CryptoEngine.cpp"
        self.text_module = self.fw / "src/modules/TextMessageModule.cpp"
        self.fs_backup = Path(str(self.fs) + ".stock-horizon")
        self.node_backup = Path(str(self.node) + ".stock-horizon")
        self.legacy_backup = Path(str(self.legacy) + ".stock-horizon")
        self.warm_backup = Path(str(self.warm) + ".stock-horizon")
        self.crypto_backup = Path(str(self.crypto) + ".stock-horizon")
        self.text_backup = Path(str(self.text_module) + ".stock-horizon")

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
        stock_legacy = self.legacy.read_bytes()
        stock_warm = self.warm.read_bytes()
        self.assertEqual(hashlib.sha256(stock_legacy).hexdigest(), overlay.LEGACY_SHA256)
        self.assertEqual(hashlib.sha256(stock_warm).hexdigest(), overlay.WARM_SHA256)
        self.assertEqual(hashlib.sha256(STOCK_CRYPTO).hexdigest(), overlay.CRYPTO_SHA256)
        self.assertEqual(hashlib.sha256(STOCK_TEXT_MODULE).hexdigest(), overlay.TEXT_MODULE_SHA256)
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
        self.assertEqual(self.legacy_backup.read_bytes(), stock_legacy)
        self.assertEqual(self.warm_backup.read_bytes(), stock_warm)
        self.assertEqual(self.crypto_backup.read_bytes(), STOCK_CRYPTO)
        self.assertEqual(self.text_backup.read_bytes(), STOCK_TEXT_MODULE)
        # Exact reversible replacements only: no change to crypto calls,
        # message delivery, persistence or unrelated diagnostics.
        self.assertEqual(overlay.replace_checked(self.crypto.read_bytes(), overlay.CRYPTO_PATCHES, reverse=True), STOCK_CRYPTO)
        self.assertEqual(overlay.replace_checked(self.text_module.read_bytes(), overlay.TEXT_MODULE_PATCHES, reverse=True),
                         STOCK_TEXT_MODULE)
        self.assertNotIn(b'printBytes("Attempt encrypt with shared_key', self.crypto.read_bytes())
        self.assertNotIn(b'printBytes("Attempt decrypt with shared_key', self.crypto.read_bytes())
        self.assertNotIn(b'msg=%.*s', self.text_module.read_bytes())
        self.assertEqual(overlay.replace_checked(self.legacy.read_bytes(), overlay.LEGACY_PATCHES, reverse=True), stock_legacy)
        self.assertEqual(overlay.replace_checked(self.warm.read_bytes(), overlay.WARM_PATCHES, reverse=True), stock_warm)
        patched = self.node.read_text(encoding="utf-8")
        original = STOCK_NODEDB.decode("utf-8")
        for signature in ("bool NodeDB::factoryReset(", "void NodeDB::resetNodes("):
            self.assertEqual(function(original, signature), function(patched, signature), signature)
        save = function(patched, "bool NodeDB::saveToDisk(int saveWhat)")
        self.assertNotIn("fsFormat(", save)
        self.assertIn("filesystemStillReadable()", save)
        self.assertIn("HorizonStorageFault::noteRadioSaveFailure()", save)
        node_save = function(patched, "bool NodeDB::saveNodeDatabaseToDisk()")
        proto_save = function(patched, "bool NodeDB::saveProto(")
        self.assertIn(overlay.NODEDB_SIZE_SAFE.decode(), node_save)
        self.assertIn(overlay.NODEDB_WARM_COMMIT_SAFE.decode(), node_save)
        self.assertIn(overlay.NODEDB_SAVE_GATE_SAFE.decode(), node_save)
        self.assertIn(overlay.NODEDB_PROTO_SAFE.decode(), proto_save)
        load = function(patched, "void NodeDB::loadFromDisk()")
        constructor = function(patched, "NodeDB::NodeDB()")
        self.assertIn(overlay.NODEDB_AUTO_RESET_SAFE.decode(), load)
        self.assertNotIn('rmDir("/prefs")', load)
        self.assertIn(overlay.NODEDB_BOOT_SAVE_SAFE.decode(), constructor)
        self.assertLess(constructor.index("nodeDBSelfCare();"), constructor.index("horizonNodeDBGate.finishBoot();"))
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

    def test_boot_clamp_runs_after_channel_index_is_ready(self):
        patched = overlay.replace_checked(STOCK_NODEDB, overlay.NODEDB_PATCHES)
        load = function(patched.decode(), 'void NodeDB::loadFromDisk()')
        reset = function(patched.decode(), 'void NodeDB::resetRadioConfig(')
        self.assertNotIn('RadioInterface::clampConfigLora', load)
        self.assertEqual(reset.count('RadioInterface::clampConfigLora'), 1)
        self.assertLess(reset.index('channels.onConfigChanged()'), reset.index('RadioInterface::clampConfigLora'))
        # Upgrade an installed 2.8.5 overlay with a verified original backup.
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'NodeDB.cpp'
            path.write_bytes(overlay.replace_checked(STOCK_NODEDB, overlay.NODEDB_PREVIOUS_BOOT_PATCHES))
            Path(str(path) + '.stock-horizon').write_bytes(STOCK_NODEDB)
            item = overlay.prepare_managed(str(path), overlay.NODEDB_SHA256, overlay.NODEDB_PATCHES,
                                           previous=(overlay.NODEDB_PREVIOUS_BOOT_PATCHES,))
            overlay.apply_managed(item, False)
            self.assertEqual(path.read_bytes(), patched)

    def test_explicit_motion_config_dependency(self):
        original=gzip.decompress((FIXTURES/'MotionSensor.cpp.gz').read_bytes())
        self.assertEqual(hashlib.sha256(original).hexdigest(),overlay.MOTION_SHA256)
        with tempfile.TemporaryDirectory() as d:
            fw=make_fw(Path(d)/'fw')
            motion=fw/'src/motion/MotionSensor.cpp'
            motion.parent.mkdir(parents=True)
            motion.write_bytes(original)
            result=run_overlay(fw)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            self.assertIn(b'#include "mesh/NodeDB.h"',motion.read_bytes())
            result=run_overlay(fw,'--revert')
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            self.assertEqual(motion.read_bytes(),original)

    def test_compile_guards_reject_unsupported_firmware_modes(self):
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ unavailable")
        # Preprocess the exact overlay conditionals without their includes.
        node = overlay.NODEDB_GUARD_INCLUDE_SAFE.decode()
        node = node[node.index("#if !defined(ARCH_ESP32)"):node.index('#include "horizon/HorizonNodeDBGuard.h"')]
        warm = overlay.WARM_INCLUDE_SAFE.decode()
        warm = warm[warm.index("#if !defined(ARCH_ESP32)"):warm.index('#include "horizon/HorizonNodeDBGuard.h"')]
        cases = (([], False, False), (["-DARCH_ESP32"], False, False),
                 (["-DFSCom=LittleFS"], False, False), (["-DARCH_ESP32", "-DFSCom=LittleFS"], True, True),
                 (["-DARCH_ESP32", "-DFSCom=LittleFS", "-DMESHTASTIC_ENCRYPTED_STORAGE"], False, True),
                 (["-DARCH_ESP32", "-DFSCom=LittleFS", "-DFACTORY_INSTALL"], False, True))
        for flags, node_ok, warm_ok in cases:
            for name, block, expected in (("node", node, node_ok), ("warm", warm, warm_ok)):
                with self.subTest(flags=flags, guard=name):
                    result = subprocess.run([cxx, "-E", "-x", "c++", *flags, "-"], input=block,
                                            capture_output=True, text=True)
                    self.assertEqual(result.returncode == 0, expected, result.stderr)

    def test_windows_crlf_and_previous_fs_only_overlay(self):
        with tempfile.TemporaryDirectory(prefix="gm-overlay-crlf-") as directory:
            fw = make_fw(Path(directory) / "fw", crlf=True)
            fs = fw / "src/FSCommon.h"
            node = fw / "src/mesh/NodeDB.cpp"
            warm = fw / "src/mesh/WarmNodeStore.cpp"
            legacy = fw / "src/mesh/NodeDBLegacyMigration.cpp"
            crypto = fw / "src/mesh/CryptoEngine.cpp"
            text_module = fw / "src/modules/TextMessageModule.cpp"
            original_fs, original_node = fs.read_bytes(), node.read_bytes()
            original_warm, original_legacy = warm.read_bytes(), legacy.read_bytes()
            original_crypto, original_text = crypto.read_bytes(), text_module.read_bytes()
            # Simulate a user upgrading the previous version of this overlay.
            Path(str(fs) + ".stock-horizon").write_bytes(original_fs)
            fs.write_bytes(original_fs.replace(overlay.FS_OLD, overlay.FS_SAFE))
            result = run_overlay(fw)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            for source in (node, warm, legacy, crypto, text_module):
                self.assertNotIn(b"\n", source.read_bytes().replace(b"\r\n", b""))
            self.assertEqual(Path(str(node) + ".stock-horizon").read_bytes(), original_node)
            self.assertEqual(Path(str(warm) + ".stock-horizon").read_bytes(), original_warm)
            self.assertEqual(Path(str(legacy) + ".stock-horizon").read_bytes(), original_legacy)
            self.assertEqual(Path(str(crypto) + ".stock-horizon").read_bytes(), original_crypto)
            self.assertEqual(Path(str(text_module) + ".stock-horizon").read_bytes(), original_text)
            result = run_overlay(fw, "--revert")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertEqual(fs.read_bytes(), original_fs)
            self.assertEqual(node.read_bytes(), original_node)
            self.assertEqual(warm.read_bytes(), original_warm)
            self.assertEqual(legacy.read_bytes(), original_legacy)
            self.assertEqual(crypto.read_bytes(), original_crypto)
            self.assertEqual(text_module.read_bytes(), original_text)

    def test_previous_nodedb_patch_upgrade_and_revert_require_stock_backup(self):
        # Exact LF result from the published 9105d6e overlay, not merely a
        # previous patch reconstructed with accidentally changed constants.
        prior_guard = overlay.replace_checked(STOCK_NODEDB, overlay.NODEDB_LOAD_GUARD_PATCHES)
        self.assertEqual(hashlib.sha256(prior_guard).hexdigest(),
                         "0823fefaa22f3b72501921c8514e84166892e49272f9ef2e47a7261473ad2aa3")
        for label, patches in (("early", overlay.NODEDB_PREVIOUS_PATCHES), ("load-guard", overlay.NODEDB_LOAD_GUARD_PATCHES)):
            for crlf in (False, True):
                with self.subTest(version=label, crlf=crlf), tempfile.TemporaryDirectory(prefix="gm-overlay-upgrade-") as directory:
                    fw = make_fw(Path(directory) / "fw", crlf=crlf)
                    node = fw / "src/mesh/NodeDB.cpp"
                    backup = Path(str(node) + ".stock-horizon")
                    stock = node.read_bytes()
                    normalized, newline = overlay.normalized_source(stock, str(node))
                    previous = overlay.replace_checked(normalized, patches).replace(b"\n", newline)
                    node.write_bytes(previous)
                    before = snapshot(fw)
                    # No verified stock backup means no safe upgrade, even with --force.
                    result = run_overlay(fw, "--force")
                    self.assertNotEqual(result.returncode, 0)
                    self.assertEqual(snapshot(fw), before)
                    backup.write_bytes(stock)
                    result = run_overlay(fw)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    new, _ = overlay.normalized_source(node.read_bytes(), str(node))
                    self.assertEqual(overlay.replace_checked(new, overlay.NODEDB_PATCHES, reverse=True), STOCK_NODEDB)
                    self.assertEqual(backup.read_bytes(), stock)
                    result = run_overlay(fw, "--revert")
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertEqual(node.read_bytes(), stock)
                    self.assertFalse(backup.exists())
                    # Reverting the previous version directly must also work.
                    node.write_bytes(previous)
                    backup.write_bytes(stock)
                    result = run_overlay(fw, "--revert")
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertEqual(node.read_bytes(), stock)

    def test_unexpected_source_cannot_be_forced_and_no_copy_occurs(self):
        # A new format call outside the expected function is also rejected.
        self.node.write_bytes(STOCK_NODEDB + b"\nvoid unexpected() { fsFormat(); }\n")
        result = self.reject_without_changes("--force")
        self.assertIn("NodeDB.cpp", result.stderr)
        self.assertFalse((self.fw / "src/horizon").exists())
        self.node.write_bytes(STOCK_NODEDB)
        self.fs.write_bytes(STOCK_FS.replace(overlay.FS_OLD, overlay.FS_OLD + b"\n" + overlay.FS_OLD))
        result = self.reject_without_changes("--force", "--dry-run")
        self.assertIn("FSCommon.h", result.stderr)
        self.fs.write_bytes(STOCK_FS)
        stock_legacy = self.legacy.read_bytes()
        self.legacy.write_bytes(stock_legacy + b"\n// local migration change\n")
        result = self.reject_without_changes("--force")
        self.assertIn("NodeDBLegacyMigration.cpp", result.stderr)
        self.legacy.write_bytes(stock_legacy)
        stock_warm = self.warm.read_bytes()
        self.warm.write_bytes(stock_warm + b"\n// local warm-store change\n")
        result = self.reject_without_changes("--force")
        self.assertIn("WarmNodeStore.cpp", result.stderr)
        self.warm.write_bytes(stock_warm)
        for target in (self.crypto, self.text_module):
            stock = target.read_bytes()
            target.write_bytes(stock + b"\n// local change\n")
            for flags in (("--force",), ("--force", "--dry-run"), ("--revert",)):
                result = self.reject_without_changes(*flags)
                self.assertIn(target.name, result.stderr)
            target.write_bytes(stock)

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
        for which in ("fs-bad", "node-bad", "legacy-bad", "warm-bad", "crypto-bad", "text-bad",
                      "fs-missing", "node-missing", "legacy-missing", "warm-missing", "crypto-missing", "text-missing"):
            with self.subTest(which=which), tempfile.TemporaryDirectory(prefix="gm-overlay-backup-") as directory:
                fw = make_fw(Path(directory) / "fw")
                self.assertEqual(run_overlay(fw).returncode, 0)
                target = fw / {"fs": "src/FSCommon.h.stock-horizon", "node": "src/mesh/NodeDB.cpp.stock-horizon",
                               "legacy": "src/mesh/NodeDBLegacyMigration.cpp.stock-horizon",
                               "warm": "src/mesh/WarmNodeStore.cpp.stock-horizon",
                               "crypto": "src/mesh/CryptoEngine.cpp.stock-horizon",
                               "text": "src/modules/TextMessageModule.cpp.stock-horizon"}[which.split("-")[0]]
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
        for crlf in (False, True):
            for blocked in ("FSCommon.h", "NodeDB.cpp", "NodeDBLegacyMigration.cpp", "WarmNodeStore.cpp",
                            "CryptoEngine.cpp", "TextMessageModule.cpp"):
                with self.subTest(blocked=blocked, crlf=crlf), tempfile.TemporaryDirectory(prefix="gm-overlay-write-") as directory:
                    fw = make_fw(Path(directory) / "fw", crlf=crlf)
                    before = snapshot(fw)
                    result = subprocess.run([sys.executable, "-c", script, str(OVERLAY), str(fw), blocked],
                                            capture_output=True, text=True)
                    self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertIn("injected replace failure", result.stderr)
                    if blocked == "FSCommon.h":
                        relative = "src/FSCommon.h"
                    elif blocked == "TextMessageModule.cpp":
                        relative = "src/modules/" + blocked
                    else:
                        relative = "src/mesh/" + blocked
                    target = fw / relative
                    stock = before[relative][1]  # exact input bytes, independent of checkout line endings
                    self.assertEqual(target.read_bytes(), stock)
                    self.assertEqual(Path(str(target) + ".stock-horizon").read_bytes(), stock)
                    self.assertFalse(list(fw.rglob(".horizon-overlay-*")))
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
        if os.environ.get("HORIZON_STORAGE_SANITIZE") == "1":
            flags += ["-O1", "-g", "-fno-pie", "-no-pie", "-fno-omit-frame-pointer", "-fsanitize=address,undefined"]
        result = subprocess.run([cxx, *flags, "-I", str(tmp), "-I", str(FIXTURES / "safe_file_host"),
                                 "-I", str(ROOT / "src"), str(tmp / "SafeFile.cpp"), str(tmp / "harness.cpp"),
                                 "-o", str(binary)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        result = subprocess.run([str(binary)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_pinned_warm_load_and_atomic_write_on_host_doubles(self):
        if sys.platform.startswith("win"):
            self.skipTest("C++ host doubles run in Linux CI; CLI checks run on Windows")
        cxx, cc = shutil.which("g++"), shutil.which("gcc")
        if not cxx or not cc:
            self.skipTest("gcc/g++ unavailable")
        self.apply()
        tmp = Path(self.directory.name) / "warm"
        tmp.mkdir()
        for name in ("SafeFile.cpp", "SafeFile.h"):
            shutil.copyfile(FIXTURES / name, tmp / name)
        warm = self.warm.read_text(encoding="utf-8")
        header = (FIXTURES / "WarmNodeStore.h").read_text(encoding="utf-8")
        entries = header[header.index("struct WarmNodeEntry {"):header.index("// Gated on NRF52840_XXAA:")]
        on_disk = warm[warm.index("struct WarmStoreHeader {"):warm.index("#ifdef FSCom\nstatic const char *warmFileName")]
        # The pinned source contains separate nRF and file methods; extract the
        # actual patched ESP/file body, not the unrelated nRF implementation.
        file_part = warm[warm.index("// ---- File persistence:"):]
        template = (FIXTURES / "warm_host/harness.cpp").read_text(encoding="utf-8")
        parts = {
            "// @PINNED_WARM_ENTRY_DEFINITIONS@": entries,
            "// @PINNED_WARM_HEADER_DEFINITIONS@": on_disk,
            "// @PATCHED_WARM_FILE_STATE@": overlay.WARM_FILE_SAFE.decode(),
            "// @PINNED_PACK_ENTRIES@": function(file_part, "static uint16_t packEntries("),
            "// @PATCHED_WARM_LOAD@": function(file_part, "void WarmNodeStore::load()"),
            "// @PATCHED_WARM_SAVE@": function(file_part, "bool WarmNodeStore::save()"),
            "// @PINNED_WARM_SAVE_IF_DIRTY@": function(warm, "bool WarmNodeStore::saveIfDirty()"),
        }
        for marker, body in parts.items():
            self.assertEqual(template.count(marker), 1, marker)
            template = template.replace(marker, body)
        source = tmp / "harness.cpp"
        source.write_text(template, encoding="utf-8")
        crc_source = FIXTURES / "warm_host/ErriezCRC32.c"
        self.assertEqual(hashlib.sha256(crc_source.read_bytes().replace(b"\r\n", b"\n")).hexdigest(),
                         "62d9707843293244d681299eba51803a330223f0fde35022b4f567690e926050")
        self.assertEqual(hashlib.sha256((crc_source.parent / "ErriezCRC32.h").read_bytes().replace(b"\r\n", b"\n")).hexdigest(),
                         "7831a70b7759d5e0e3eca9c2b5e218f0d9e82b189a0c37cb9c94a4dd6a736ed5")
        flags = ["-O1", "-g", "-fno-pie", "-fno-omit-frame-pointer", "-fsanitize=address,undefined"] \
            if os.environ.get("HORIZON_STORAGE_SANITIZE") == "1" else []
        obj = tmp / "crc.o"
        result = subprocess.run([cc, "-std=c11", *flags, "-c", str(crc_source), "-o", str(obj)],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        binary = tmp / "warm-test"
        cxxflags = ["-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror"]
        if flags:
            cxxflags += ["-no-pie"]
        result = subprocess.run([cxx, *cxxflags, *flags, "-I", str(tmp), "-I", str(FIXTURES / "warm_host"),
                                 "-I", str(ROOT / "src"), str(tmp / "SafeFile.cpp"), str(source), str(obj),
                                 str(ROOT / "src/horizon/HorizonStorageFault.cpp"), "-Wl,--wrap=stat", "-o", str(binary)],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        cases = ("fresh", "valid", "empty-valid", "legacy-v1", "legacy-v2", "no-mount", "root-open-fail",
                 "root-not-directory", "stat-error", "open-error", "directory", "size-error", "header-truncated",
                 "header-short-read", "entries-short-read", "allocation-error", "bad-magic", "bad-reserved",
                 "bad-entry-size", "over-cap", "empty-crc", "bad-crc", "trailing", "zero-node", "broadcast-node",
                 "duplicate-node", "write-header-short", "write-body-short", "write-open-fail", "write-stale-remove-fail",
                 "write-rename-fail", "write-readback-fail", "write-read-open-fail", "write-read-short",
                 "write-bad-temp-size", "write-temp-directory", "write-power-fail", "xor-collision")
        for case in cases:
            with self.subTest(case=case):
                result = subprocess.run([str(binary), case], capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_patched_radio_retention_and_boot_identity_on_host_doubles(self):
        if sys.platform.startswith("win"):
            self.skipTest("C++ host doubles run in Linux CI; CLI checks run on Windows")
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ unavailable")
        self.apply()
        tmp = Path(self.directory.name) / "retention"
        tmp.mkdir()
        archive = FIXTURES / "proto_test_sources.tar.gz"
        self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(),
                         "c4522ebc9ab0ad07f568f6fb613c328eee4c183d32bf68d6bd47b9f2b8a58dbc")
        with tarfile.open(archive, "r:gz") as source:
            for member in source.getmembers():
                self.assertTrue(member.isdir() or member.isfile())
                self.assertFalse(Path(member.name).is_absolute())
                self.assertNotIn("..", Path(member.name).parts)
            source.extractall(tmp)
        patched = self.node.read_text(encoding="utf-8")
        header = (FIXTURES / "WarmNodeStore.h").read_text(encoding="utf-8")
        entries = header[header.index("struct WarmNodeEntry {"):header.index("// Gated on NRF52840_XXAA:")]
        template = (FIXTURES / "retention_host.cpp").read_text(encoding="utf-8")
        parts = {
            "// @PINNED_WARM_ENTRY_DEFINITIONS@": entries,
            "// @PATCHED_IS_FULL@": function(patched, "bool NodeDB::isFull()"),
            "// @PATCHED_GET_MESH_NODE@": function(patched, "meshtastic_NodeInfoLite *NodeDB::getMeshNode("),
            "// @PATCHED_GET_OR_CREATE@": function(patched, "meshtastic_NodeInfoLite *NodeDB::getOrCreateMeshNode("),
            "// @PATCHED_CLEANUP@": function(patched, "void NodeDB::cleanupMeshDB()"),
            "// @PATCHED_SELFCARE@": function(patched, "void NodeDB::nodeDBSelfCare()"),
            "// @PATCHED_REMOVE@": function(patched, "void NodeDB::removeNodeByNum("),
            "// @PATCHED_IDENTITY@": function(patched, "bool NodeDB::createNewIdentity()"),
            "// @PATCHED_CONTACT@": function(patched, "void NodeDB::addFromContact("),
            "// @PATCHED_UPDATE_USER@": function(patched, "bool NodeDB::updateUser("),
            "// @PATCHED_COMMIT_REMOTE_KEY@": function(patched, "void NodeDB::commitRemoteKey("),
        }
        for marker, body in parts.items():
            self.assertEqual(template.count(marker), 1, marker)
            template = template.replace(marker, body)
        source = tmp / "retention.cpp"
        source.write_text(template, encoding="utf-8")
        flags = ["-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror",
                 "-Wno-missing-field-initializers", "-Wno-sign-compare", "-Wno-unused-parameter"]
        if os.environ.get("HORIZON_STORAGE_SANITIZE") == "1":
            flags += ["-O1", "-g", "-fno-pie", "-no-pie", "-fno-omit-frame-pointer", "-fsanitize=address,undefined"]
        # Compile both with and without the upstream optional warm tier.
        for warm in (0, 4):
            binary = tmp / f"retention-{warm}"
            result = subprocess.run([cxx, *flags, f"-DWARM_NODE_COUNT={warm}", "-I", str(tmp / "nanopb"),
                                     "-I", str(FIXTURES / "warm_host"), "-I", str(ROOT / "src"), "-I", str(tmp),
                                     str(source), str(ROOT / "src/horizon/HorizonStorageFault.cpp"), "-o", str(binary)],
                                    capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            cases = ["cleanup", "full", "low-memory", "space", "invalid-inbound", "self-full", "self-over", "self-key-mismatch",
                     "self-key-missing", "self-key-partial", "self-key-zero", "self-invalid-no-row", "self-unprovisioned",
                     "self-keyless", "self-present", "self-space", "identity-old", "identity-new-collision", "fresh-identity"]
            if warm:
                cases.extend(["warm-hit", "identity-old-warm", "identity-new-warm", "self-warm-match", "self-warm-keyless",
                              "self-warm-mismatch", "self-warm-owner-missing", "self-warm-owner-zero"])
            for case in cases:
                with self.subTest(warm=warm, case=case):
                    result = subprocess.run([str(binary), case], capture_output=True, text=True)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_pinned_protobuf_node_load_and_migration_on_host_doubles(self):
        if sys.platform.startswith("win"):
            self.skipTest("C++ host doubles run in Linux CI; CLI checks run on Windows")
        cxx, cc = shutil.which("g++"), shutil.which("gcc")
        if not cxx or not cc:
            self.skipTest("gcc/g++ unavailable")
        self.apply()
        tmp = Path(self.directory.name) / "node-load"
        tmp.mkdir()
        archive = FIXTURES / "proto_test_sources.tar.gz"
        self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(),
                         "c4522ebc9ab0ad07f568f6fb613c328eee4c183d32bf68d6bd47b9f2b8a58dbc")
        # This is a checked-in, hashed fixture, not an archive from the device.
        with tarfile.open(archive, "r:gz") as source:
            for member in source.getmembers():
                self.assertTrue(member.isdir() or member.isfile())
                self.assertFalse(Path(member.name).is_absolute())
                self.assertNotIn("..", Path(member.name).parts)
            source.extractall(tmp)
        patched = self.node.read_text(encoding="utf-8")
        legacy = (self.fw / "src/mesh/NodeDBLegacyMigration.cpp").read_text(encoding="utf-8")
        decision_start = patched.index(overlay.NODEDB_LOAD_DECISION_SAFE.decode())
        decision_end = patched.index("    // Left UNTRIMMED on purpose:", decision_start)
        template = (FIXTURES / "load_host/harness.cpp").read_text(encoding="utf-8")
        pieces = {
            "// @PINNED_READCB@": function((FIXTURES / "mesh-pb-constants.cpp").read_text(encoding="utf-8"), "bool readcb("),
            "// @PATCHED_CURRENT_CALLBACK@": function(patched, "bool meshtastic_NodeDatabase_callback("),
            "// @PATCHED_LEGACY_CALLBACK@": function(legacy, "bool meshtastic_NodeDatabase_Legacy_callback("),
            "// @PINNED_ARM_TARGETS@": function(patched, "void NodeDB::armNodeDatabaseDecodeTargets()"),
            "// @PINNED_DISARM_TARGETS@": function(patched, "void NodeDB::disarmNodeDatabaseDecodeTargets()"),
            "// @PATCHED_LOAD_PROTO@": function(patched, "LoadFileResult NodeDB::loadProto("),
            "// @PATCHED_MIGRATION@": function(legacy, "bool NodeDB::migrateLegacyNodeDatabase()"),
            "// @PATCHED_AUTO_RESET_CHECK@": overlay.NODEDB_AUTO_RESET_SAFE.decode(),
            "// @PATCHED_LOAD_DECISION@": patched[decision_start:decision_end],
            "// @PATCHED_WARM_LOAD_GATE@": overlay.NODEDB_WARM_LOAD_SAFE.decode(),
            "// @PATCHED_SAVE_GATE@": overlay.NODEDB_SAVE_GATE_SAFE.decode(),
            "// @PATCHED_BOOT_SAVE@": overlay.NODEDB_BOOT_SAVE_SAFE.decode(),
        }
        for marker, body in pieces.items():
            self.assertEqual(template.count(marker), 1, marker)
            template = template.replace(marker, body)
        harness = tmp / "harness.cpp"
        harness.write_text(template, encoding="utf-8")
        flags = ["-DPB_ENABLE_MALLOC=1", "-DPB_VALIDATE_UTF8=1"]
        if os.environ.get("HORIZON_STORAGE_SANITIZE") == "1":
            flags += ["-O1", "-g", "-fno-pie", "-fno-omit-frame-pointer", "-fsanitize=address,undefined"]
        objects = []
        for name in ("pb_common", "pb_decode", "pb_encode"):
            obj = tmp / (name + ".o")
            result = subprocess.run([cc, "-std=c11", *flags, "-I", str(tmp / "nanopb"),
                                     "-c", str(tmp / "nanopb" / (name + ".c")), "-o", str(obj)],
                                    capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            objects.append(str(obj))
        binary = tmp / "node-load-test"
        cxxflags = ["-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror",
                    "-Wno-missing-field-initializers", "-Wno-sign-compare"]
        if os.environ.get("HORIZON_STORAGE_SANITIZE") == "1":
            cxxflags += ["-no-pie"]
        result = subprocess.run([cxx, *cxxflags, *flags, "-I", str(FIXTURES / "load_host"),
                                 "-I", str(ROOT / "src"), "-I", str(tmp), "-I", str(tmp / "nanopb"),
                                 str(harness), str(ROOT / "src/horizon/HorizonStorageFault.cpp"),
                                 *map(str, sorted((tmp / "meshtastic").glob("*.cpp"))), *objects,
                                 "-Wl,--wrap=stat", "-o", str(binary)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        cases = ("presence", "fresh", "gate-sticky", "valid", "deferred", "no-mount", "legacy-only",
                 "legacy-plus-current", "legacy-stat-error", "node-stat-error", "open-error", "directory",
                 "zero-size", "empty", "too-large", "short-read", "unknown-skip-read-fail", "nested-node",
                 "nested-position", "nested-telemetry", "nested-status", "nested-environment", "old-version",
                 "future-version", "missing-version", "modern-over-cap", "legacy", "legacy-full",
                 "legacy-open-fail", "legacy-over-cap", "legacy-nested", "warm-load-error", "modern-padding",
                 "modern-zero-node", "modern-broadcast", "modern-partial-key", "modern-zero-key", "modern-duplicate",
                 "legacy-rich", "legacy-zero-node", "legacy-broadcast", "legacy-partial-key", "legacy-zero-key",
                 "legacy-duplicate")
        for case in cases:
            with self.subTest(case=case):
                result = subprocess.run([str(binary), case], capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

        # Exercise the actual checked NodeDB writer with the same real nanopb
        # and NodeDB callback, including paired XOR-preserving corruption.
        verified = (FIXTURES / "verified_host.cpp").read_text(encoding="utf-8")
        marker = "// @PATCHED_CURRENT_CALLBACK@"
        self.assertEqual(verified.count(marker), 1)
        verified = verified.replace(marker, function(patched, "bool meshtastic_NodeDatabase_callback("))
        verified_source = tmp / "verified.cpp"
        verified_source.write_text(verified, encoding="utf-8")
        verified_binary = tmp / "node-verified-test"
        result = subprocess.run([cxx, *cxxflags, *flags, "-I", str(tmp / "nanopb"),
                                 "-I", str(FIXTURES / "warm_host"), "-I", str(ROOT / "src"), "-I", str(tmp),
                                 str(verified_source), *map(str, sorted((tmp / "meshtastic").glob("*.cpp"))),
                                 *objects, "-o", str(verified_binary)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        verified_cases = ("success", "write-short", "write-open-fail", "read-open-fail", "stale-remove-fail",
                          "rename-fail", "read-short", "read-corrupt", "bad-size", "directory", "xor-collision",
                          "trailing", "changing-message", "size-too-small", "size-too-large", "null-path",
                          "null-descriptor", "null-message")
        for case in verified_cases:
            with self.subTest(verified=case):
                result = subprocess.run([str(verified_binary), case], capture_output=True, text=True)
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
            "// @PATCHED_NODE_SAVE_SNIPPET@": overlay.NODEDB_SIZE_SAFE.decode("utf-8"),
            "// @PATCHED_WARM_COMMIT@": overlay.NODEDB_WARM_COMMIT_SAFE.decode("utf-8"),
            "// @PATCHED_NODE_POWER_SNIPPET@": overlay.NODEDB_WRITE_POWER_SAFE.decode("utf-8"),
        }
        for marker, body in substitutions.items():
            self.assertEqual(template.count(marker), 1)
            template = template.replace(marker, body)
        source = Path(self.directory.name) / "save.cpp"
        binary = Path(self.directory.name) / "save"
        source.write_text(template, encoding="utf-8")
        flags = ["-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror", "-pthread"]
        if os.environ.get("HORIZON_STORAGE_SANITIZE") == "1":
            flags += ["-O1", "-g", "-fno-pie", "-no-pie", "-fno-omit-frame-pointer", "-fsanitize=address,undefined"]
        result = subprocess.run([cxx, *flags, "-I", str(ROOT / "src"), str(source),
                                 str(ROOT / "src/horizon/HorizonStorageFault.cpp"), "-o", str(binary)],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for case in ("success", "retry1", "retry2", "readable", "unreadable", "power-start", "power-zero-mask",
                     "power-retry1", "power-retry2", "power-final", "direct-failure", "direct-success",
                     "direct-power", "direct-size-failure", "direct-warm-failure", "atomic-flag"):
            with self.subTest(case=case):
                result = subprocess.run([str(binary), case], capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_complete_node_save_order_and_early_returns_on_host_doubles(self):
        if sys.platform.startswith("win"):
            self.skipTest("C++ host doubles run in Linux CI; CLI checks run on Windows")
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ unavailable")
        self.apply()
        patched = self.node.read_text(encoding="utf-8")
        body = function(patched, "bool NodeDB::saveNodeDatabaseToDisk()")
        template = (FIXTURES / "save_node_full_harness.cpp").read_text(encoding="utf-8")
        marker = "// @PATCHED_FULL_NODE_SAVE@"
        self.assertEqual(template.count(marker), 1)
        source = Path(self.directory.name) / "save-node-full.cpp"
        binary = Path(self.directory.name) / "save-node-full"
        source.write_text(template.replace(marker, body), encoding="utf-8")
        flags = ["-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror"]
        if os.environ.get("HORIZON_STORAGE_SANITIZE") == "1":
            flags += ["-O1", "-g", "-fno-pie", "-no-pie", "-fno-omit-frame-pointer", "-fsanitize=address,undefined"]
        result = subprocess.run([cxx, *flags, "-I", str(ROOT / "src"), str(source),
                                 str(ROOT / "src/horizon/HorizonStorageFault.cpp"), "-o", str(binary)],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for case in ("success", "licensed", "no-key", "xmodem", "deferred", "denied", "power", "size",
                     "hot-failure", "warm-failure"):
            with self.subTest(case=case):
                result = subprocess.run([str(binary), case], capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
