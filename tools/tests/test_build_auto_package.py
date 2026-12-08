"""Exercise automatic packaging with synthetic build files, not ESP firmware.

The real build orchestrator and package.py run in a temporary copy of the
relevant tools. PlatformIO is mocked; package.py/make_package.py and ZIP
validation are real. The synthetic littlefs.bin is not a real filesystem.
"""
import contextlib
import importlib.util
import io
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
import zipfile

ROOT = Path(__file__).resolve().parents[2]
VERSION = "9.9.9"
FILES = (
    "tools/build/build.py",
    "tools/build/package.py",
    "tools/flasher/make_package.py",
    "tools/flasher/flasher.py",
    "tools/flasher/partition_table.py",
)


class AutoPackageTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix="germes auto package ")
        self.root = Path(self.tmp.name) / "repository with spaces"
        self.root.mkdir()
        for relative in FILES:
            dst = self.root / relative
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(ROOT / relative, dst)
        header = self.root / "src/germes/GermesStrings.h"
        header.parent.mkdir(parents=True)
        header.write_text(f'constexpr const char *kFirmwareVersion = "{VERSION}";\n', encoding="utf-8")
        spec = importlib.util.spec_from_file_location("gm_auto_build", self.root / "tools/build/build.py")
        self.build = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.build)
        self.trace = []

    def tearDown(self):
        self.tmp.cleanup()

    def fake_compile(self, root, fw, py, panel, with_fs):
        """Write a valid partition table and identifiable placeholder images."""
        self.trace.append(("build", panel, with_fs))
        out = self.root / "firmware-hz/.pio/build" / self.build.ENVS[panel]
        out.mkdir(parents=True, exist_ok=True)
        fs_size = 0x4000
        record = struct.pack("<HBBII16sI", 0x50AA, 1, 0x82, 0xC90000, fs_size,
                             b"littlefs" + b"\0" * 8, 0)
        (out / "partitions.bin").write_bytes(record + b"\xff" * (0x1000 - len(record)))
        (out / "bootloader.bin").write_bytes(b"B" * 256)
        (out / "boot_app0.bin").write_bytes(b"A" * 0x2000)
        (out / "firmware.bin").write_bytes(("firmware-" + panel).encode() * 64)
        # Even --no-fs leaves a stale image in the build directory. The
        # automatic no-FS package must never include this file.
        (out / "littlefs.bin").write_bytes((panel.encode() * (fs_size // 2)))
        (out / "hz_fw_version.txt").write_text(VERSION + "\n", encoding="utf-8")
        return self.build.ENVS[panel]

    def run_build(self, args, answers=(), compile_fn=None):
        output = io.StringIO()
        build = self.build
        with contextlib.ExitStack() as stack:
            stack.enter_context(contextlib.redirect_stdout(output))
            prompt = stack.enter_context(mock.patch("builtins.input", side_effect=list(answers)))
            stack.enter_context(mock.patch.object(build, "check_python"))
            stack.enter_context(mock.patch.object(build, "ensure_platformio"))
            stack.enter_context(mock.patch.object(build, "ensure_tree", return_value="synthetic-firmware"))
            stack.enter_context(mock.patch.object(build, "ensure_pillow"))
            stack.enter_context(mock.patch.object(build, "ensure_gamepack",
                                                 side_effect=lambda root, fw, panel, source=None:
                                                     self.trace.append(("maps", panel, source))))
            stack.enter_context(mock.patch.object(build, "build_one", side_effect=compile_fn or self.fake_compile))
            # Wrap rather than replace the subprocess: package.py really runs.
            runner = stack.enter_context(mock.patch.object(build, "run_stream", wraps=build.run_stream))
            code = build.main(args, root=str(self.root))
        return code, output.getvalue(), runner.call_args_list, prompt.call_count

    def inspect_zip(self, filename, panel, with_fs):
        archive = self.root / filename
        self.assertTrue(archive.is_file(), f"missing {archive}")
        folder = filename[:-4]
        with zipfile.ZipFile(archive) as zf:
            manifest = json.loads(zf.read(f"{folder}/flash.json"))
            self.assertEqual(manifest["panel"], panel)
            self.assertEqual(manifest["fw_version"], VERSION)
            self.assertEqual(zf.read(f"{folder}/firmware.bin"),
                             ("firmware-" + panel).encode() * 64)
            names = zf.namelist()
            fs_entries = [p for p in manifest["parts"] if p.get("tag") == "fs"]
            self.assertEqual(bool(fs_entries), with_fs)
            self.assertEqual(f"{folder}/littlefs.bin" in names, with_fs)
            if with_fs:
                self.assertEqual(zf.read(f"{folder}/littlefs.bin"), panel.encode() * (0x4000 // 2))

    def test_selected_panel_is_packaged_and_unselected_stale_build_is_ignored(self):
        # A stale 7-inch build from an older checkout must never be selected.
        stale = self.root / "firmware-hz/.pio/build/elecrow-adv-70-germes"
        stale.mkdir(parents=True)
        (stale / "firmware.bin").write_bytes(b"stale 7-inch image")
        code, output, calls, prompts = self.run_build(["--choose", "--package"], ["2"])
        self.assertEqual((code, prompts), (0, 1), output)
        self.assertEqual(self.trace, [("maps", "50", None), ("build", "50", True)])
        self.assertEqual(calls[0].args[0][2:], ["--panel", "50", "--unique"])
        self.assertEqual(calls[0].kwargs["cwd"], str(self.root))
        self.inspect_zip(f"horizon-os-{VERSION}-50in.zip", "50", True)
        self.assertFalse((self.root / f"horizon-os-{VERSION}-70in.zip").exists())
        self.assertIn("СБОРКА И УПАКОВКА ГОТОВЫ", output)

    def test_all_panels_get_separate_packages_after_every_build_succeeds(self):
        code, output, calls, _ = self.run_build(["--choose", "--package", "--game", "map set"], ["3"])
        self.assertEqual(code, 0, output)
        self.assertEqual(self.trace, [entry for p in ("35", "50") for entry in (
            ("maps", p, "map set"), ("build", p, True))])
        self.assertEqual([call.args[0][2:] for call in calls],
                         [["--panel", p, "--unique"] for p in ("35", "50")])
        for panel in ("35", "50"):
            self.inspect_zip(f"horizon-os-{VERSION}-{panel}in.zip", panel, True)

    def test_no_fs_creates_marked_package_without_stale_filesystem(self):
        code, output, calls, _ = self.run_build(["--choose", "--package", "--no-fs"], ["1"])
        self.assertEqual(code, 0, output)
        self.assertEqual(self.trace, [("build", "35", False)])
        self.assertEqual(calls[0].args[0][2:], ["--panel", "35", "--unique", "--no-fs"])
        self.assertIn("Пакет будет без ФС", output)
        self.inspect_zip(f"horizon-os-{VERSION}-35in-no-fs.zip", "35", False)
        self.assertFalse((self.root / f"horizon-os-{VERSION}-35in.zip").exists())

        # Manual short syntax must retain --no-fs and --unique too.
        cmd = [sys.executable, str(self.root / "tools/build/package.py"), "35", "--no-fs", "--unique"]
        result = subprocess.run(cmd, cwd=self.root, capture_output=True, text=True,
                                encoding="utf-8", errors="replace", timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.inspect_zip(f"horizon-os-{VERSION}-35in-no-fs-2.zip", "35", False)

    def test_all_no_fs_packages_exclude_every_stale_filesystem(self):
        code, output, calls, _ = self.run_build(["--all", "--package", "--no-fs"])
        self.assertEqual(code, 0, output)
        self.assertEqual(self.trace, [("build", p, False) for p in ("35", "50")])
        self.assertEqual([call.args[0][2:] for call in calls],
                         [["--panel", p, "--unique", "--no-fs"] for p in ("35", "50")])
        for panel in ("35", "50"):
            self.inspect_zip(f"horizon-os-{VERSION}-{panel}in-no-fs.zip", panel, False)

    def test_manual_packager_rejects_dormant_7_inch_target_and_env(self):
        for selector in (["--panel", "70"], ["70"], ["--env", "elecrow-adv-70-germes"]):
            result = subprocess.run(
                [sys.executable, str(self.root / "tools/build/package.py"), *selector],
                cwd=self.root, capture_output=True, text=True,
                encoding="utf-8", errors="replace", timeout=10)
            self.assertNotEqual(result.returncode, 0, selector)
            self.assertFalse(list(self.root.glob("horizon-os-*.zip")))

    def test_previous_archive_and_directory_are_not_overwritten_on_rebuild(self):
        base = self.root / f"horizon-os-{VERSION}-35in"
        old_zip = Path(str(base) + ".zip")
        old_zip.write_bytes(b"old archive")  # zip exists even though its directory was removed
        old_dir = self.root / (base.name + "-2")
        old_dir.mkdir()
        (old_dir / "keep.txt").write_text("keep", encoding="utf-8")
        code, output, _, _ = self.run_build(["--panel", "35", "--package"])
        self.assertEqual(code, 0, output)
        self.assertEqual(old_zip.read_bytes(), b"old archive")
        self.assertEqual((old_dir / "keep.txt").read_text(), "keep")
        self.inspect_zip(base.name + "-3.zip", "35", True)
        code, output, _, _ = self.run_build(["35", "--package"])
        self.assertEqual(code, 0, output)
        self.inspect_zip(base.name + "-4.zip", "35", True)
        self.assertEqual(old_zip.read_bytes(), b"old archive")
        self.inspect_zip(base.name + "-3.zip", "35", True)

    def test_concurrent_unique_packages_reserve_different_names(self):
        self.fake_compile(str(self.root), "fw", sys.executable, "35", True)
        cmd = [sys.executable, str(self.root / "tools/build/package.py"),
               "--panel", "35", "--unique"]
        env = dict(os.environ, PYTHONIOENCODING="utf-8", PYTHONUTF8="1")
        processes = [subprocess.Popen(cmd, cwd=self.root, stdout=subprocess.PIPE,
                                      stderr=subprocess.PIPE, text=True, encoding="utf-8", env=env)
                     for _ in range(2)]
        for proc in processes:
            out, err = proc.communicate(timeout=30)
            self.assertEqual(proc.returncode, 0, out + err)
        self.inspect_zip(f"horizon-os-{VERSION}-35in.zip", "35", True)
        self.inspect_zip(f"horizon-os-{VERSION}-35in-2.zip", "35", True)

    def test_failed_build_never_invokes_packaging_even_after_an_earlier_success(self):
        def fail_second(root, fw, py, panel, with_fs):
            if panel == "50":
                self.trace.append(("build", panel, with_fs))
                raise self.build.Fail("simulated build failure")
            return self.fake_compile(root, fw, py, panel, with_fs)
        code, output, calls, _ = self.run_build(["--all", "--package"], compile_fn=fail_second)
        self.assertNotEqual(code, 0)
        self.assertEqual(calls, [])
        self.assertNotIn(("build", "70", True), self.trace)
        self.assertFalse(list(self.root.glob("*.zip")))
        self.assertIn("simulated build failure", output)

    def test_all_does_not_silently_skip_a_missing_built_panel(self):
        def remove_second(root, fw, py, panel, with_fs):
            env = self.fake_compile(root, fw, py, panel, with_fs)
            if panel == "50":
                shutil.rmtree(self.root / "firmware-hz/.pio/build" / self.build.ENVS["50"])
            return env
        code, output, calls, _ = self.run_build(["--all", "--package"], compile_fn=remove_second)
        self.assertNotEqual(code, 0)
        self.assertEqual([call.args[0][2:] for call in calls],
                         [["--panel", "35", "--unique"], ["--panel", "50", "--unique"]])
        self.inspect_zip(f"horizon-os-{VERSION}-35in.zip", "35", True)
        self.assertFalse((self.root / f"horizon-os-{VERSION}-70in.zip").exists())
        self.assertIn("упаковка панели 50 не удалась", output)

    def test_package_failure_returns_error_and_preserves_successful_build(self):
        def invalid_table(root, fw, py, panel, with_fs):
            env = self.fake_compile(root, fw, py, panel, with_fs)
            path = self.root / "firmware-hz/.pio/build" / env / "partitions.bin"
            path.write_bytes(b"not a valid partition table")
            return env
        code, output, calls, _ = self.run_build(["--panel", "35", "--package"], compile_fn=invalid_table)
        self.assertNotEqual(code, 0)
        self.assertEqual(len(calls), 1)
        self.assertIn("прошивка собрана, но упаковка панели 35 не удалась", output)
        self.assertNotIn("СБОРКА И УПАКОВКА ГОТОВЫ", output)
        self.assertFalse((self.root / f"horizon-os-{VERSION}-35in.zip").exists())
        self.assertFalse((self.root / f"horizon-os-{VERSION}-35in").exists())
        self.assertTrue((self.root / "firmware-hz/.pio/build" / self.build.ENVS["35"] / "firmware.bin").exists())

    def test_cancellation_and_build_only_do_not_run_packager(self):
        code, output, calls, _ = self.run_build(["--choose", "--package"], [EOFError()])
        self.assertNotEqual(code, 0)
        self.assertEqual(calls, [])
        self.assertEqual(self.trace, [])
        self.assertIn("Сборка не запущена", output)
        code, output, calls, _ = self.run_build(["--panel", "35"])
        self.assertEqual(code, 0, output)
        self.assertEqual(calls, [])
        self.assertIn("package.bat --panel 35", output)
        self.assertFalse(list(self.root.glob("*.zip")))

    def test_manual_package_preserves_existing_zip_unless_force_is_explicit(self):
        self.fake_compile(str(self.root), "fw", sys.executable, "35", True)
        old_zip = self.root / f"horizon-os-{VERSION}-35in.zip"
        old_zip.write_bytes(b"keep old zip")
        cmd = [sys.executable, str(self.root / "tools/build/package.py"), "--panel", "35"]
        result = subprocess.run(cmd, cwd=self.root, text=True, capture_output=True,
                                encoding="utf-8", errors="replace", timeout=30)
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(old_zip.read_bytes(), b"keep old zip")
        self.assertFalse((self.root / f"horizon-os-{VERSION}-35in").exists())
        result = subprocess.run(cmd + ["--force"], cwd=self.root, text=True, capture_output=True,
                                encoding="utf-8", errors="replace", timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.inspect_zip(f"horizon-os-{VERSION}-35in.zip", "35", True)


if __name__ == "__main__":
    unittest.main()
