"""Guard the repository-wide Horizon naming migration against regressions."""
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]


class HorizonNamingTests(unittest.TestCase):
    def test_tracked_paths_and_utf8_sources_have_no_legacy_product_token(self):
        # Split the token so this guard does not itself contain the old name.
        legacy = "ger" + "mes"
        raw = subprocess.check_output(["git", "ls-files", "-z"], cwd=ROOT)
        paths = [Path(p.decode("utf-8")) for p in raw.split(b"\0") if p]
        for relative in paths:
            self.assertNotIn(legacy, relative.as_posix().lower(), str(relative))
            path = ROOT / relative
            if not path.is_file():
                continue
            try:
                content = path.read_text(encoding="utf-8")
            except UnicodeDecodeError:
                continue
            self.assertNotIn(legacy, content.lower(), str(relative))


if __name__ == "__main__":
    unittest.main()
