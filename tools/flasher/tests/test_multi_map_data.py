"""Multi-map packages against real littlefs-python; flash bus is simulated."""
import copy
import hashlib
import json
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

from littlefs import LittleFS, UserContext
from PIL import Image

HERE = Path(__file__).resolve().parents[1]
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))
import data_update  # noqa: E402
import flasher  # noqa: E402
import package  # noqa: E402

SIZE = 0x360000
OFFSET = 0xC90000
PART = struct.pack("<HBBII16sI", 0x50AA, 1, 0x82, OFFSET, SIZE,
                   b"spiffs" + b"\0" * 10, 0) + b"\xff" * (4096 - 32)


def make_fs(files):
    ctx = UserContext(SIZE)
    fs = LittleFS(context=ctx, mount=False, block_size=4096, block_count=SIZE // 4096,
                  read_size=16, prog_size=16, cache_size=512, lookahead_size=128)
    fs.format()
    fs.mount()
    try:
        for path, body in files.items():
            parent = path.rsplit("/", 1)[0] or "/"
            fs.makedirs(parent, exist_ok=True)
            with fs.open(path, "wb") as f:
                f.write(body)
    finally:
        fs.unmount()
    return bytes(ctx.buffer)


class MultiMapDataTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix="gm-multimap-test-")
        cls.root = Path(cls.temp.name)
        cls.source = cls.root / "source"
        cls.source.mkdir()
        for name, color in (("a.jpg", (80, 50, 30)), ("b.jpg", (20, 90, 30)), ("c.jpg", (20, 30, 90))):
            Image.new("RGB", (480, 320), color).save(cls.source / name, format="JPEG")
        (cls.source / "a.txt").write_text("12. КП, Наземная, x10, y20, Автор, Точка A\n", encoding="utf-8")
        (cls.source / "b.txt").write_text("3. Техника, Этаж, x479, y319, Автор, Точка B\n", encoding="utf-8")
        (cls.source / "c.txt").write_text("77. КП, Крыша, x20, y30, Автор, Точка C\n", encoding="utf-8")
        cls.spec = {"version": 1, "tabs": [
            {"id": 77, "name": "Крыша", "map": "c.jpg", "points": "c.txt"},
            {"id": 0, "name": "Земля", "map": "a.jpg", "points": "a.txt"},
            {"id": 3, "name": "Этаж", "map": "b.jpg", "points": "b.txt", "preview": True},
        ]}
        (cls.source / "maps.json").write_text(json.dumps(cls.spec, ensure_ascii=False), encoding="utf-8")
        cls.partition = cls.root / "partitions.bin"
        cls.partition.write_bytes(PART)
        cls.zip = cls.root / "package.zip"
        run = subprocess.run([sys.executable, str(HERE / "make_data_package.py"),
                              "--partitions", str(cls.partition), "--source", str(cls.source),
                              "--out", str(cls.zip)], capture_output=True, text=True)
        if run.returncode:
            raise RuntimeError(run.stdout + run.stderr)
        cls.pack = package.ZipPackage(str(cls.zip))
        if not cls.pack.ok:
            raise RuntimeError(cls.pack.error)
        cls.m = cls.pack.manifest
        cls.pkgdir = Path(cls.pack.pkgdir)
        cls.personal = {"/gmmap/my.csv": b"personal points", "/gmmap/net.csv": b"received points",
                        "/gmmap/del.csv": b"B999\n", "/gmmap/dm_del.csv": b"123-4\n",
                        "/gmmap/map199.rgb565": b"unlisted map must stay",
                        "/other/file": b"private chat", "/settings.txt": b"settings"}
        cls.original = make_fs({**cls.personal, "/gmmap/map.rgb565": b"old-map",
                                "/gmmap/map_preview.rgb565": b"outdated-overview",
                                "/gmmap/pois.csv": b"old points"})

    @classmethod
    def tearDownClass(cls):
        cls.pack.close()
        cls.temp.cleanup()

    def test_package_format_stable_ids_and_zip(self):
        self.assertEqual(set(self.m["files"]), {"tabs.csv", "pois.csv", "map.rgb565", "map3.rgb565",
                                                "map3_preview.rgb565", "map77.rgb565"})
        self.assertEqual(data_update.read_tabs(self.pkgdir / "tabs.csv"), {0: "Земля", 77: "Крыша", 3: "Этаж"})
        lines = (self.pkgdir / "pois.csv").read_text(encoding="utf-8").splitlines()
        self.assertTrue(lines[0].startswith("B012|1|") and len(lines[0].split("|")) == 7)
        self.assertTrue(lines[1].startswith("B077|1|") and lines[1].endswith("|77"))
        self.assertTrue(lines[2].startswith("B003|4|") and lines[2].endswith("|3"))
        self.assertEqual(data_update.read_points(self.pkgdir / "pois.csv", {0, 3, 77}), {0, 3, 77})
        self.assertEqual(self.m["files"]["map3_preview.rgb565"]["size"], 800 * 480 * 2)
        data_update.check_package_fits(self.m, self.pkgdir)

    def test_install_preserves_user_data_and_obsolete_previews(self):
        image = data_update.patch_image(self.original, SIZE, self.pkgdir, {"map", "points"}, self.m)
        fs, _ = data_update.mount_existing(image, SIZE)
        try:
            for path, value in self.personal.items():
                with fs.open(path, "rb") as f:
                    self.assertEqual(f.read(), value, path)
            self.assertNotIn("map_preview.rgb565", fs.listdir("/gmmap"))
            for name, info in self.m["files"].items():
                with fs.open("/gmmap/" + name, "rb") as f:
                    self.assertEqual(hashlib.sha256(f.read()).hexdigest(), info["sha256"])
            self.assertGreaterEqual(fs.block_count - fs.used_block_count, data_update.MIN_FREE_BLOCKS)
        finally:
            fs.unmount()

        # Map-only changes no points; undeclared files are not deleted.
        image = data_update.patch_image(self.original, SIZE, self.pkgdir, {"map"}, self.m)
        fs, _ = data_update.mount_existing(image, SIZE)
        try:
            with fs.open("/gmmap/pois.csv", "rb") as f:
                self.assertEqual(f.read(), b"old points")
            with fs.open("/gmmap/map199.rgb565", "rb") as f:
                self.assertEqual(f.read(), self.personal["/gmmap/map199.rgb565"])
        finally:
            fs.unmount()

    def test_points_only_requires_matching_installed_maps(self):
        with self.assertRaisesRegex(ValueError, "вкладки|карта"):
            data_update.patch_image(self.original, SIZE, self.pkgdir, {"points"}, self.m)
        installed = data_update.patch_image(self.original, SIZE, self.pkgdir, {"map"}, self.m)
        updated = data_update.patch_image(installed, SIZE, self.pkgdir, {"points"}, self.m)
        fs, _ = data_update.mount_existing(updated, SIZE)
        try:
            with fs.open("/gmmap/pois.csv", "rb") as f:
                self.assertEqual(f.read(), (self.pkgdir / "pois.csv").read_bytes())
        finally:
            fs.unmount()
        # Same IDs but altered map data is not sufficient for points-only.
        fs, ctx = data_update.mount_existing(installed, SIZE)
        try:
            with fs.open("/gmmap/map3.rgb565", "wb") as f:
                f.write(b"wrong image")
        finally:
            fs.unmount()
        with self.assertRaisesRegex(ValueError, "отличается"):
            data_update.patch_image(bytes(ctx.buffer), SIZE, self.pkgdir, {"points"}, self.m)

    def test_validation_rejects_bad_ids_paths_and_fields(self):
        for body in (b"0|Ground\n0|Duplicate\n", b"0|Ground\n256|Overflow\n",
                     b"0|Ground\n3|Bad\x00name\n", b"3|No zero\n", b"0|Ground\n03|Bad ID\n"):
            with self.subTest(body=body), self.assertRaises(ValueError):
                data_update.parse_tabs(body)
        for body in (b"B001|9|Bad|0|0|A|\n", b"B001|0|Bad|1001|0|A|\n",
                     b"B001|0|Bad|0|0|A||4\n", b"B001|0|Bad|0|0|A|\nB001|0|Again|0|0|A|\n",
                     b"B001|0|Bad|0|0|A|hidden\x00text\n"):
            with self.subTest(body=body), self.assertRaises(ValueError):
                data_update.parse_points(body, {0, 3, 77})
        bad = copy.deepcopy(self.m)
        bad["files"]["../my.csv"] = bad["files"]["pois.csv"]
        with self.assertRaises(ValueError):
            data_update.validate_manifest(bad, self.pkgdir)
        bad = copy.deepcopy(self.m)
        bad["fs_size"] = True
        with self.assertRaises(ValueError):
            data_update.validate_manifest(bad, self.pkgdir)

    def test_source_errors_do_not_overwrite_existing_zip(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            source = root / "src"
            source.mkdir()
            for name in ("a.jpg", "b.jpg", "a.txt", "b.txt"):
                (source / name).write_bytes((self.source / name).read_bytes())
            # Duplicate point number across tabs, even though the tabs differ.
            (source / "b.txt").write_text("12. КП, Дубликат, x0, y0, Автор, X\n", encoding="utf-8")
            spec = {"tabs": [self.spec["tabs"][1], self.spec["tabs"][2]]}
            (source / "maps.json").write_text(json.dumps(spec, ensure_ascii=False), encoding="utf-8")
            out = root / "out.zip"
            out.write_bytes(b"existing output")
            result = subprocess.run([sys.executable, str(HERE / "make_data_package.py"),
                                     "--partitions", str(self.partition), "--source", str(source),
                                     "--out", str(out)], capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("повтор", result.stdout)
            self.assertEqual(out.read_bytes(), b"existing output")

    def test_full_device_image_fails_before_flash_write_and_keeps_backup(self):
        crowded = make_fs({**self.personal, "/gmmap/map.rgb565": b"old-map",
                           "/chats/filler": b"x" * 2_550_000})
        calls = []
        old = flasher.run_esptool

        def mock(argv):
            calls.append(argv)
            self.assertNotIn("write-flash", argv)
            idx = argv.index("read-flash")
            offset, dest = int(argv[idx + 1], 0), Path(argv[idx + 3])
            dest.write_bytes(PART if offset == 0x8000 else crowded)
            return 0, None

        flasher.run_esptool = mock
        try:
            backup_dir = self.root / "crowded-backup"
            with self.assertRaisesRegex(RuntimeError, "мест|помещается"):
                data_update.update_device(self.m, self.pkgdir, {"map", "points"}, "COM1", 115200,
                                          backup_dir=backup_dir)
            self.assertEqual(len(calls), 2)
            backups = list(backup_dir.glob("*.bin"))
            self.assertEqual(len(backups), 1)
            self.assertEqual(backups[0].read_bytes(), crowded)
        finally:
            flasher.run_esptool = old

    def test_pack_rejects_sets_larger_than_actual_partition(self):
        # Valid per-file dimensions and IDs, but four 960x640 maps exceed the
        # real partition before filesystem overhead; no ZIP gets created.
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            spec = {"tabs": []}
            for tab in range(4):
                name = f"m{tab}.jpg"
                Image.new("RGB", (960, 640), (tab * 20, 40, 50)).save(root / name, "JPEG")
                spec["tabs"].append({"id": tab, "name": f"Map {tab}", "map": name})
            (root / "maps.json").write_text(json.dumps(spec), encoding="utf-8")
            out = root / "too-large.zip"
            result = subprocess.run([sys.executable, str(HERE / "make_data_package.py"),
                                     "--partitions", str(self.partition), "--source", str(root),
                                     "--out", str(out)], capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertFalse(out.exists())
            self.assertIn("больше раздела", result.stdout)


if __name__ == "__main__":
    unittest.main()
