"""Panel selection and build orchestration without PlatformIO or hardware."""
import contextlib
import importlib.util
import io
from pathlib import Path
import subprocess
import sys
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("gm_menu_build", ROOT / "tools/build/build.py")
build = importlib.util.module_from_spec(spec)
spec.loader.exec_module(build)


def run_build(args, answers=(), default_env=None):
    """Run the actual parser/menu but stub every potentially expensive action."""
    trace = []
    output = io.StringIO()
    with contextlib.ExitStack() as stack:
        stack.enter_context(contextlib.redirect_stdout(output))
        inputs = stack.enter_context(mock.patch("builtins.input", side_effect=list(answers)))
        if default_env is not None:
            stack.enter_context(mock.patch.object(build, "ENV", default_env))
        stack.enter_context(mock.patch.object(build, "check_python",
                                             side_effect=lambda: trace.append(("check",))))
        stack.enter_context(mock.patch.object(build, "ensure_platformio"))
        stack.enter_context(mock.patch.object(build, "ensure_tree", return_value="fw"))
        stack.enter_context(mock.patch.object(build, "ensure_pillow"))
        stack.enter_context(mock.patch.object(
            build, "ensure_gamepack",
            side_effect=lambda root, fw, panel, source=None: trace.append(("maps", panel, source))))
        stack.enter_context(mock.patch.object(
            build, "build_one",
            side_effect=lambda root, fw, py, panel, with_fs:
                trace.append(("build", panel, with_fs)) or build.ENVS[panel]))
        stack.enter_context(mock.patch.object(build, "read_version", return_value="2.5.0"))
        code = build.main(args, root=str(ROOT))
    return code, trace, output.getvalue(), inputs.call_count


class BuildMenuTests(unittest.TestCase):
    def test_menu_options_build_exactly_the_requested_panels_and_show_package_command(self):
        options = {
            "1": (["35"], "--panel 35"),
            "2": (["50"], "--panel 50"),
            "3": (["35", "50"], "--all"),
        }
        for answer, (panels, package_args) in options.items():
            with self.subTest(answer=answer):
                # The interactive choice must override a different HORIZON_ENV.
                code, trace, output, calls = run_build(
                    ["--choose"], [answer], default_env=build.ENVS["50"])
                self.assertEqual(code, 0)
                self.assertEqual(calls, 1)
                self.assertEqual(trace, [("check",)] + [entry for panel in panels for entry in (
                    ("maps", panel, None), ("build", panel, True))])
                if len(panels) == 1:
                    self.assertIn(f"package.bat {package_args}", output)
                else:
                    for panel in panels:
                        self.assertIn(f"package.bat --panel {panel}", output)
                self.assertNotIn("7.0", output)

    def test_invalid_or_empty_choice_reprompts_and_never_defaults_to_seven(self):
        code, trace, output, calls = run_build(["--choose"], ["", "wrong", " 2 "])
        self.assertEqual(code, 0)
        self.assertEqual(calls, 3)
        self.assertEqual(output.count("Неверный выбор"), 2)
        self.assertEqual(trace, [("check",), ("maps", "50", None), ("build", "50", True)])
        self.assertIn("package.bat --panel 50", output)

    def test_cancel_eof_or_interrupt_stops_before_installation_and_build(self):
        for answers in (["0"], [EOFError()], [KeyboardInterrupt()], ["wrong", EOFError()]):
            with self.subTest(answers=answers):
                code, trace, output, _ = run_build(["--choose"], answers)
                self.assertNotEqual(code, 0)
                self.assertEqual(trace, [])
                self.assertIn("Сборка не запущена", output)
                self.assertNotIn("package.bat", output)

    def test_explicit_selectors_bypass_menu_and_keep_other_arguments(self):
        cases = [
            (["--choose", "--panel", "35"], ["35"], True, None),
            (["--choose", "--env", build.ENVS["50"], "--no-fs"], ["50"], False, None),
            (["--choose", "--all", "--game", "map set/Карта"], ["35", "50"], True,
             "map set/Карта"),
            (["--choose", "35", "--game", "map set/Карта"], ["35"], True, "map set/Карта"),
            (["--choose", "50", "--no-fs"], ["50"], False, None),
        ]
        for args, panels, with_fs, source in cases:
            with self.subTest(args=args):
                code, trace, output, calls = run_build(args)
                self.assertEqual(code, 0)
                self.assertEqual(calls, 0)
                expected = [("check",)]
                for panel in panels:
                    if with_fs:
                        expected.append(("maps", panel, source))
                    expected.append(("build", panel, with_fs))
                self.assertEqual(trace, expected)
                for panel in panels:
                    package_command = f"package.bat --panel {panel}"
                    self.assertIn(package_command, output)
                    if not with_fs:
                        self.assertIn(package_command + " --no-fs", output)
                    else:
                        self.assertNotIn(package_command + " --no-fs", output)
                if not with_fs:
                    self.assertIn("--no-fs не обновляет образ ФС", output)

    def test_non_selector_options_still_ask_and_are_forwarded(self):
        code, trace, output, calls = run_build(
            ["--choose", "--game", "map directory"], ["1"])
        self.assertEqual(code, 0)
        self.assertEqual(calls, 1)
        self.assertEqual(trace, [("check",), ("maps", "35", "map directory"), ("build", "35", True)])
        self.assertIn("package.bat --panel 35", output)
        code, trace, _, calls = run_build(["--choose", "--no-fs"], ["3"])
        self.assertEqual((code, calls), (0, 1))
        self.assertEqual(trace, [("check",), ("build", "35", False),
                                 ("build", "50", False)])

    def test_direct_build_without_choose_preserves_previous_environment_default(self):
        for env, panel in ((build.ENVS["35"], "35"), (build.ENVS["50"], "50")):
            with self.subTest(env=env):
                code, trace, output, calls = run_build([], default_env=env)
                self.assertEqual((code, calls), (0, 0))
                self.assertEqual(trace[-1], ("build", panel, True))
                self.assertIn(f"package.bat --panel {panel}", output)

    def test_dormant_7_inch_environment_is_rejected_before_build(self):
        code, trace, output, calls = run_build([], default_env="elecrow-adv-70-horizon")
        self.assertEqual(code, 1)
        self.assertEqual(trace, [])
        self.assertEqual(calls, 0)
        self.assertIn("7.0 временно отключена", output)

    def test_conflicting_selectors_fail_before_prompt_or_work(self):
        for args in (["--choose", "--all", "--panel", "35"],
                     ["--choose", "35", "--all"],
                     ["--choose", "50", "--env", build.ENVS["35"]],
                     ["--choose", "35", "--panel", "50"]):
            with self.subTest(args=args):
                code, trace, output, calls = run_build(args)
                self.assertNotEqual(code, 0)
                self.assertEqual(trace, [])
                self.assertEqual(calls, 0)
                self.assertIn("ОШИБКА", output)

    def test_help_never_prompts_or_starts_a_build(self):
        result = subprocess.run([sys.executable, str(ROOT / "tools/build/build.py"),
                                 "--choose", "--help"], input="", text=True,
                                capture_output=True, encoding="utf-8", timeout=10)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("--choose", result.stdout)
        self.assertIn("--panel", result.stdout)
        self.assertNotIn("Какую прошивку", result.stdout)


if __name__ == "__main__":
    unittest.main()
