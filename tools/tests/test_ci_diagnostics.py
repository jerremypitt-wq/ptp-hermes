"""Ensure build annotations preserve the first error even after cascades."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import textwrap
import unittest

ROOT = Path(__file__).resolve().parents[2]


class FirmwareCiDiagnostics(unittest.TestCase):
    def test_first_compiler_error_is_not_replaced_by_cascade_tail(self):
        workflow = (ROOT / ".github/workflows/horizon-firmware-build.yml").read_text(encoding="utf-8")
        match = re.search(r"<<'PY'\n(.*?)\n\s*PY\s*\n", workflow, re.S)
        self.assertIsNotNone(match, "missing diagnostic Python heredoc")
        code = textwrap.dedent(match.group(1))
        with tempfile.TemporaryDirectory(prefix="gm-ci-log-") as directory:
            tmp = Path(directory)
            script, log = tmp / "diagnostic.py", tmp / "build.log"
            script.write_text(code, encoding="utf-8")
            lines = ["header", "unit.cpp:123:9: error: FIRST_ROOT_CAUSE", "context"]
            lines.extend(f"unit.cpp:{i}: error: cascade {i}" for i in range(500))
            lines.extend(["*** [target.o] Error 1", "ОШИБКА: сборка остановлена"])  # final summary
            log.write_text("\n".join(lines), encoding="utf-8")
            result = subprocess.run([sys.executable, str(script), str(log)], text=True,
                                    capture_output=True, encoding="utf-8")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("::error title=First compiler errors::", result.stdout)
        self.assertIn("FIRST_ROOT_CAUSE", result.stdout)
        self.assertIn("::error title=Firmware build failed::", result.stdout)
        self.assertIn("сборка остановлена", result.stdout)


if __name__ == "__main__":
    unittest.main()
