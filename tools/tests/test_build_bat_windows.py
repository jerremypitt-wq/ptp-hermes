"""Exercise build.bat under real Windows CMD without building firmware.

A temporary fake py.exe uses this test's Python and a build.py shim imports the
real menu/orchestrator with its PlatformIO/network operations mocked. Nothing
is installed, cloned, compiled or written to the real firmware tree.
"""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

# ScriptMaker from pip's vendored distlib turns this into a genuine py.exe,
# rather than a .cmd file (invoking a .cmd without CALL would replace build.bat).
LAUNCHER = r'''#!python
import os
import runpy
import sys

args = sys.argv[1:]
if args and args[0] == "-3.13":
    args.pop(0)
    if os.environ.get("TEST_LAUNCHER_NO_313"):
        sys.exit(1)
if args == ["--version"]:
    if os.environ.get("TEST_LAUNCHER_NO_PYTHON"):
        sys.exit(1)
    print("Python test launcher")
    sys.exit(0)
if not args:
    sys.exit(1)
sys.argv = args
runpy.run_path(args[0], run_name="__main__")
'''

BUILD_SHIM = r'''import importlib.util
import json
import os
import sys
from unittest import mock

spec = importlib.util.spec_from_file_location("real_build_for_cmd", os.environ["TEST_REAL_BUILD"])
build = importlib.util.module_from_spec(spec)
spec.loader.exec_module(build)
trace = []

def convert(root, fw, panel, source=None):
    trace.append(["maps", panel, source])

def compile_panel(root, fw, py, panel, with_fs):
    trace.append(["build", panel, with_fs])
    if os.environ.get("TEST_BUILD_FAIL"):
        raise build.Fail("simulated build failure")
    return build.ENVS[panel]

def run_package(cmd, cwd):
    if os.path.basename(cmd[1]) != "package.py" or cwd != os.getcwd():
        raise AssertionError("unexpected package command or cwd")
    trace.append(["package", cmd[2:]])
    return 1 if os.environ.get("TEST_PACKAGE_FAIL") else 0

with mock.patch.object(build, "check_python"), \
     mock.patch.object(build, "ensure_platformio"), \
     mock.patch.object(build, "ensure_tree", return_value="fake-firmware"), \
     mock.patch.object(build, "ensure_pillow"), \
     mock.patch.object(build, "ensure_gamepack", side_effect=convert), \
     mock.patch.object(build, "build_one", side_effect=compile_panel), \
     mock.patch.object(build, "run_stream", side_effect=run_package), \
     mock.patch.object(build, "read_version", return_value="2.5.0"):
    try:
        code = build.main(root=os.getcwd())
    except SystemExit as e:
        code = e.code
    print("TEST_BUILD_TRACE=" + json.dumps(trace, ensure_ascii=True))
    sys.exit(code)
'''

PACKAGE_SHIM = r'''import importlib.util
import json
import os
import sys
from unittest import mock

spec = importlib.util.spec_from_file_location("real_package_for_cmd", os.environ["TEST_REAL_PACKAGE"])
package = importlib.util.module_from_spec(spec)
spec.loader.exec_module(package)
trace = []

def package_one(args, build, root, ver, panel):
    trace.append(["package_one", panel, args.no_fs, args.unique, args.force])
    return 0

with mock.patch.object(package, "package_one", side_effect=package_one):
    try:
        code = package.main(root=os.getcwd())
    except SystemExit as e:
        code = e.code
    print("TEST_MANUAL_TRACE=" + json.dumps(trace, ensure_ascii=True))
    sys.exit(code)
'''


@unittest.skipUnless(os.name == "nt", "requires Windows CMD")
class WindowsBuildBatTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from pip._vendor.distlib.scripts import ScriptMaker

        cls.tmp = tempfile.TemporaryDirectory(prefix="germes cmd ")
        tmp = Path(cls.tmp.name)
        cls.repo = tmp / "test repository with spaces"
        cls.repo.mkdir()
        shutil.copyfile(ROOT / "build.bat", cls.repo / "build.bat")
        shutil.copyfile(ROOT / "package.bat", cls.repo / "package.bat")
        scripts = tmp / "stub source"
        scripts.mkdir()
        (scripts / "py").write_text(LAUNCHER, encoding="utf-8")
        maker = ScriptMaker(str(scripts), str(cls.repo))
        maker.clobber = True
        maker.make("py")
        if not (cls.repo / "py.exe").is_file():
            raise RuntimeError("test launcher py.exe was not generated")
        build_shim = cls.repo / "tools" / "build" / "build.py"
        build_shim.parent.mkdir(parents=True)
        build_shim.write_text(BUILD_SHIM, encoding="utf-8")
        (build_shim.parent / "package.py").write_text(PACKAGE_SHIM, encoding="utf-8")

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def invoke(self, args=(), user_input="", extra_env=None, script="build.bat"):
        env = os.environ.copy()
        env.update({
            "PYTHONUTF8": "1",
            "PYTHONIOENCODING": "utf-8",
            "GERMES_ENV": "elecrow-adv-70-germes",
            "TEST_REAL_BUILD": str(ROOT / "tools/build/build.py"),
            "TEST_REAL_PACKAGE": str(ROOT / "tools/build/package.py"),
            "PATH": str(self.repo) + os.pathsep + env.get("PATH", ""),
        })
        env.update(extra_env or {})
        command = "call " + script
        if args:
            command += " " + subprocess.list2cmdline(list(args))
        result = subprocess.run(command, shell=True, cwd=self.repo, env=env,
                                input=user_input, text=True, encoding="utf-8",
                                errors="replace", capture_output=True, timeout=30)
        trace = None
        for line in result.stdout.splitlines():
            if line.startswith(("TEST_BUILD_TRACE=", "TEST_MANUAL_TRACE=")):
                trace = json.loads(line.partition("=")[2])
        return result, trace

    def assert_success(self, result):
        self.assertEqual(result.returncode, 0, f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}")

    def test_menu_choices_from_real_cmd(self):
        for choice, panels in (("1", ["35"]), ("2", ["50"]), ("3", ["35", "50"])):
            with self.subTest(choice=choice):
                result, trace = self.invoke(user_input=choice + "\n")
                self.assert_success(result)
                self.assertIn("Какую аппаратную цель Horizon OS", result.stdout)
                self.assertEqual(trace, [entry for panel in panels for entry in (
                    ["maps", panel, None], ["build", panel, True])]
                    + [["package", ["--panel", panel, "--unique"]] for panel in panels])
                self.assertIn("СБОРКА И УПАКОВКА ГОТОВЫ", result.stdout)

    def test_invalid_input_retry_cancel_and_end_of_input(self):
        result, trace = self.invoke(user_input="bad\n2\n")
        self.assert_success(result)
        self.assertIn("Неверный выбор", result.stdout)
        self.assertEqual(trace, [["maps", "50", None], ["build", "50", True],
                                 ["package", ["--panel", "50", "--unique"]]])
        for user_input in ("0\n", ""):
            with self.subTest(user_input=user_input):
                result, trace = self.invoke(user_input=user_input)
                self.assertNotEqual(result.returncode, 0)
                self.assertEqual(trace, [])
                self.assertIn("Сборка не запущена", result.stdout)
                self.assertNotIn("СБОРКА И УПАКОВКА ГОТОВЫ", result.stdout)

    def test_explicit_selectors_skip_menu_and_preserve_quoted_options(self):
        cases = [
            (("35", "--game", "map directory with spaces"),
             [["maps", "35", "map directory with spaces"], ["build", "35", True]],
             [["--panel", "35", "--unique"]]),
            (("50", "--no-fs"), [["build", "50", False]], [["--panel", "50", "--unique", "--no-fs"]]),
            (("--panel", "50"), [["maps", "50", None], ["build", "50", True]], [["--panel", "50", "--unique"]]),
            (("--env", "elecrow-adv-35-germes"),
             [["maps", "35", None], ["build", "35", True]], [["--panel", "35", "--unique"]]),
            (("--all", "--no-fs"), [["build", p, False] for p in ("35", "50")],
             [["--panel", p, "--unique", "--no-fs"] for p in ("35", "50")]),
        ]
        for args, expected, packages in cases:
            with self.subTest(args=args):
                result, trace = self.invoke(args)
                self.assert_success(result)
                self.assertNotIn("Какую аппаратную цель Horizon OS", result.stdout)
                self.assertEqual(trace, expected + [["package", pkg] for pkg in packages])
                self.assertIn("СБОРКА И УПАКОВКА ГОТОВЫ", result.stdout)

    def test_extra_options_without_panel_still_prompt(self):
        result, trace = self.invoke(("--game", "map directory"), "3\n")
        self.assert_success(result)
        self.assertEqual(trace, [["maps", "35", "map directory"], ["build", "35", True],
                                 ["maps", "50", "map directory"], ["build", "50", True],
                                 ["package", ["--panel", "35", "--unique"]],
                                 ["package", ["--panel", "50", "--unique"]]])
        self.assertIn("СБОРКА И УПАКОВКА ГОТОВЫ", result.stdout)

    def test_help_failure_and_launcher_fallback(self):
        result, trace = self.invoke(("--help",))
        self.assert_success(result)
        self.assertEqual(trace, [])
        self.assertNotIn("Какую аппаратную цель Horizon OS", result.stdout)
        self.assertNotIn("ШАГ 1 ГОТОВ", result.stdout)

        result, trace = self.invoke(("--panel", "35"), extra_env={"TEST_BUILD_FAIL": "1"})
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(trace[-1], ["build", "35", True])
        self.assertIn("СБОРКА ИЛИ УПАКОВКА НЕ УДАЛАСЬ", result.stdout)
        self.assertNotIn("СБОРКА И УПАКОВКА ГОТОВЫ", result.stdout)

        result, trace = self.invoke(("--panel", "50"), extra_env={"TEST_PACKAGE_FAIL": "1"})
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(trace[-1], ["package", ["--panel", "50", "--unique"]])
        self.assertIn("прошивка собрана, но упаковка панели 50 не удалась", result.stdout)
        self.assertIn("СБОРКА ИЛИ УПАКОВКА НЕ УДАЛАСЬ", result.stdout)

        result, trace = self.invoke(("--panel", "50"), extra_env={"TEST_LAUNCHER_NO_313": "1"})
        self.assert_success(result)
        self.assertEqual(trace[-1], ["package", ["--panel", "50", "--unique"]])
        result, trace = self.invoke(extra_env={"TEST_LAUNCHER_NO_313": "1",
                                               "TEST_LAUNCHER_NO_PYTHON": "1"})
        self.assertNotEqual(result.returncode, 0)
        self.assertIsNone(trace)
        self.assertIn("Не найден Python", result.stdout)

    def test_seven_inch_target_is_rejected(self):
        result, trace = self.invoke(("--panel", "70"))
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(trace, [])
        self.assertIn("invalid choice", result.stderr.lower())

    def test_manual_package_shortcut_preserves_no_fs_and_other_flags(self):
        result, trace = self.invoke(("35", "--no-fs", "--unique"), script="package.bat")
        self.assert_success(result)
        self.assertEqual(trace, [["package_one", "35", True, True, False]])
        result, trace = self.invoke(("--panel", "50", "--force"), script="package.bat")
        self.assert_success(result)
        self.assertEqual(trace, [["package_one", "50", False, False, True]])


if __name__ == "__main__":
    unittest.main()
