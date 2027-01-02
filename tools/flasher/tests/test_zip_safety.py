"""ZIP extraction is bounded and safe under both POSIX and Windows rules."""
import stat
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
import package  # noqa: E402


class ZipSafety(unittest.TestCase):
    def test_unsafe_names_and_collisions_rejected_before_extraction(self):
        cases = [
            ["../escape"], ["/absolute"], ["C:/drive/file"], ["dir\\file"],
            ["dir/../escape"], ["dir/file:stream"], ["dir/foo?bar"],
            ["dir/name."], ["dir/name "], ["dir/CON.txt"], ["dir/nul"],
            ["dir/COM1.log"], ["dir/lpt².csv"], ["dir/\x01bad"],
            ["folder/File", "FOLDER/file"], ["folder//x", "folder/x"],
        ]
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for i, names in enumerate(cases):
                archive = root / f"bad{i}.zip"
                dest = root / f"out{i}"
                dest.mkdir()
                with zipfile.ZipFile(archive, "w") as zf:
                    for name in names:
                        # ZipInfo(name) normalizes backslashes on Windows while
                        # creating the test archive. Preserve the raw member
                        # name to exercise malicious archives on both hosts.
                        info = zipfile.ZipInfo()
                        info.filename = info.orig_filename = name
                        zf.writestr(info, b"bad")
                with zipfile.ZipFile(archive) as zf, self.subTest(names=names):
                    self.assertEqual([item.orig_filename for item in zf.infolist()], names)
                    with self.assertRaisesRegex(ValueError, "опасный путь"):
                        package.safe_extract(zf, dest)
                self.assertEqual(list(dest.iterdir()), [], names)

    def test_symlink_and_oversized_archive_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            dest = root / "out"
            dest.mkdir()
            link = zipfile.ZipInfo("link")
            link.create_system = 3
            link.external_attr = (stat.S_IFLNK | 0o777) << 16
            archive = root / "link.zip"
            with zipfile.ZipFile(archive, "w") as zf:
                zf.writestr(link, "../../outside")
            with zipfile.ZipFile(archive) as zf, self.assertRaises(ValueError):
                package.safe_extract(zf, dest)
            archive = root / "many.zip"
            with zipfile.ZipFile(archive, "w") as zf:
                for i in range(513):
                    zf.writestr(str(i), "")
            with zipfile.ZipFile(archive) as zf, self.assertRaisesRegex(ValueError, "слишком большой"):
                package.safe_extract(zf, dest)
            self.assertEqual(list(dest.iterdir()), [])

    def test_valid_nested_package_extracts(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            archive = root / "ok.zip"
            with zipfile.ZipFile(archive, "w") as zf:
                zf.writestr("horizon-2.5.0-70in/data.json", "{}")
                zf.writestr("horizon-2.5.0-70in/карта.csv", "data")
            with zipfile.ZipFile(archive) as zf:
                package.safe_extract(zf, root / "out")
            self.assertEqual((root / "out/horizon-2.5.0-70in/карта.csv").read_text(), "data")


if __name__ == "__main__":
    unittest.main()
