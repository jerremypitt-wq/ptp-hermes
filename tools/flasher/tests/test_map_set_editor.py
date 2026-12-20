"""Multi-map editor projects, ZIP export and simulated LittleFS installation."""
import copy
import io
import json
import struct
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

from PIL import Image
from littlefs import LittleFS, UserContext

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
import data_update  # noqa: E402
import editor_data  # noqa: E402
import flasher  # noqa: E402
import package  # noqa: E402

SIZE = 0x360000
OFFSET = 0xC90000
PART = struct.pack("<HBBII16sI", 0x50AA, 1, 0x82, OFFSET, SIZE,
                   b"spiffs" + b"\0" * 10, 0) + b"\xff" * (4096 - 32)


def jpg(color=(56, 92, 128), size=(480, 320)):
    buffer = io.BytesIO()
    Image.new("RGB", size, color).save(buffer, format="JPEG")
    return buffer.getvalue()


def point(name="Point", x=100, y=100):
    return {"x": x, "y": y, "type": 1, "name": name, "sender": "Мастер", "comment": ""}


def image_with(files):
    context = UserContext(SIZE)
    fs = LittleFS(context=context, mount=False, block_size=4096, block_count=SIZE // 4096,
                  read_size=16, prog_size=16, cache_size=512, lookahead_size=128)
    fs.format()
    fs.mount()
    for path, body in files.items():
        fs.makedirs(path.rsplit("/", 1)[0] or "/", exist_ok=True)
        with fs.open(path, "wb") as f:
            f.write(body)
    fs.unmount()
    return bytes(context.buffer)


def sample_set():
    base = editor_data.MapProject(jpg(), [point("Ground")])
    result = editor_data.MapSetProject(base, "Земля", panel="35")
    result.set_next_point_id(100)
    result.add_tab(3, "Первый этаж", editor_data.MapProject(jpg((32, 66, 99)), [point("Floor")]), preview=True)
    result.add_point(3, point("Door", x=479, y=319))
    return result


class MapSetTests(unittest.TestCase):
    def test_zone_scale_roundtrip_and_partial_update(self):
        project = sample_set()
        with self.assertRaisesRegex(ValueError, "масштаб"):
            project.add_point(3, dict(point(), radius_m=50))
        project.tab(3).width_m = 1000
        for radius in (0, 65536, -1, True, 1.1):
            with self.assertRaises(ValueError):
                project.add_point(3, dict(point(), radius_m=radius))
        project.add_point(3, dict(point(), radius_m=50))
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            project.snapshot().save(root / "zone.hzmap")
            restored = editor_data.MapSetProject.load(root / "zone.hzmap")
            self.assertEqual(restored.tab(3).width_m, 1000)
            self.assertEqual(restored.tab(0).width_m, 0)
            self.assertEqual(restored.tab(3).project.points[-1]["radius_m"], 50)
            manifest = editor_data.prepare_package(restored, OFFSET, SIZE, "spiffs", root)
            metadata = (root / "tabs.csv").read_bytes()
            self.assertEqual(data_update.parse_scales(metadata), {3: 1000})
            rows = (root / "pois.csv").read_bytes()
            self.assertTrue(rows.rstrip().endswith(b"|3|R1:50"))
            with self.assertRaises(ValueError):
                data_update.parse_points(rows, {0, 3}, {0: 10})
            for extra in (b"S1:3|7", b"S1:2|10", b"S1:0|0", b"S1:0|1000001"):
                with self.assertRaises(ValueError):
                    data_update.parse_tabs(metadata + extra)
            original = image_with({"/gmmap/tabs.csv": b"0|Ground\n3|Floor\n"})
            for partial in ({"map"}, {"points"}):
                with self.assertRaisesRegex(ValueError, "Масштаб"):
                    data_update.patch_image(original, SIZE, root, partial, manifest)
            updated = data_update.patch_image(original, SIZE, root, {"map", "points"}, manifest)
            data_update.patch_image(updated, SIZE, root, {"points"}, manifest)

    def test_catalog_roundtrip_and_install(self):
        project = sample_set()
        names = [None, "Штаб", "Вход", "Парк", "Дом"]
        project.replace_types(names)
        for invalid in ([None]*5, [None, None, "A", "B", "C"],
                        [None, "Штаб", "штаб", None, None], [None, "A|B", None, None, None]):
            with self.assertRaises(ValueError):
                project.replace_types(invalid)
        self.assertEqual(project.types, names)
        snapshot = project.snapshot()
        project.replace_types(["Старт", *names[1:]])
        self.assertEqual(snapshot.types, names)
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            path = root / "custom.hzmap"
            snapshot.save(path)
            restored = editor_data.MapSetProject.load(path)
            self.assertEqual(restored.types, names)
            self.assertEqual(restored.tab(3).project.points[0]["type"], 1)
            part = root / "partitions.bin"
            part.write_bytes(PART)
            zpath = root / "data.zip"
            editor_data.export_project(restored, part, zpath)
            with package.ZipPackage(str(zpath)) as pack:
                self.assertTrue(pack.ok, pack.error)
                original = image_with({"/gmmap/tabs.csv": b"0|Ground\n"})
                for partial in ({"points"}, {"map"}):
                    with self.assertRaisesRegex(ValueError, "Справочник"):
                        data_update.patch_image(original, SIZE, pack.pkgdir, partial, pack.manifest)
                patched = data_update.patch_image(original, SIZE, pack.pkgdir, {"map","points"}, pack.manifest)
                fs, _ = data_update.mount_existing(patched, SIZE)
                try:
                    with fs.open("/gmmap/tabs.csv", "rb") as file:
                        self.assertEqual(data_update.parse_types(file.read()), names)
                finally:
                    fs.unmount()
        with self.assertRaises(ValueError):
            data_update.parse_tabs(b"0|Map\nT1:0|Name\n")

    def test_ids_stay_stable_across_deletion_save_and_reload(self):
        project = sample_set()
        self.assertEqual(project.tab(0).point_ids, [1])
        self.assertEqual(project.tab(3).point_ids, [100, 101])
        project.remove_point(3, 0)
        self.assertEqual(project.tab(3).point_ids, [101])
        project.add_point(0, point("New"))
        self.assertEqual(project.tab(0).point_ids, [1, 102])
        project.remove_tab(3)
        with self.assertRaisesRegex(ValueError, "новым"):
            project.add_tab(3, "Повтор", editor_data.MapProject(jpg()))
        with self.assertRaisesRegex(ValueError, "удалять нельзя"):
            project.remove_tab(0)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "set.hzmap"
            project.save(path)
            restored = editor_data.MapSetProject.load(path)
            self.assertEqual(restored.used_tab_ids, {0, 3})
            self.assertEqual(restored.tab(0).point_ids, [1, 102])
            self.assertEqual(restored.next_point_id, 103)
            restored.add_tab(77, "Крыша", editor_data.MapProject(jpg()))
            restored.add_point(77, point("Top"))
            self.assertEqual(restored.tab(77).point_ids, [103])
            snapshot = restored.snapshot()
            restored.tab(0).project.points[0]["name"] = "Изменено"
            self.assertEqual(snapshot.tab(0).project.points[0]["name"], "Ground")
            self.assertEqual(snapshot.panel, "35")

    def test_read_legacy_project_and_check_controls_and_limits(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "legacy.hzmap"
            old = editor_data.MapProject(jpg(), [point("Old"), point("Old2")])
            old.save(path)
            project = editor_data.MapSetProject.load(path)
            self.assertEqual(project.tab(0).point_ids, [1, 2])
            self.assertEqual(project.tab(0).project.points, old.points)
            self.assertTrue(project.tab(0).preview)
            self.assertEqual(project.next_point_id, 3)
            project.save(path)
            self.assertEqual(editor_data.MapSetProject.load(path).tab(0).point_ids, [1, 2])
        with self.assertRaises(ValueError):
            editor_data.validate_point({**point(), "comment": "x\x00y"}, 480, 320)
        with self.assertRaises(ValueError):
            project.set_next_point_id(1)
        for tab in (1, 2, 3):
            project.add_tab(tab, f"Layer {tab}", editor_data.MapProject(jpg()))
        with self.assertRaises(ValueError):
            project.add_tab(4, "Too many", editor_data.MapProject(jpg()))
        for _ in range(48):
            project.add_point(1, point())
        with self.assertRaisesRegex(ValueError, "50"):
            project.add_point(2, point())

    def test_rejects_malformed_and_duplicate_archive_content(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "project.hzmap"
            sample_set().save(path)
            with zipfile.ZipFile(path) as z:
                files = {name: z.read(name) for name in z.namelist()}
            original = json.loads(files["project.json"])
            for mutate in (
                lambda data: data.update(panel=[]),
                lambda data: data.update(next_point_id=1),
                lambda data: data["tabs"][1].update(id=0),
                lambda data: data["tabs"][1].update(preview="yes"),
                lambda data: data["tabs"][1]["points"][0].update(id=1),
                lambda data: data["tabs"][1].update(name="bad\u0000name"),
            ):
                raw = copy.deepcopy(original)
                mutate(raw)
                with zipfile.ZipFile(path, "w") as z:
                    for name, body in files.items():
                        z.writestr(name, json.dumps(raw).encode() if name == "project.json" else body)
                with self.subTest(raw=raw), self.assertRaises(ValueError):
                    editor_data.MapSetProject.load(path)
            with zipfile.ZipFile(path, "w") as z:
                for name, body in files.items():
                    z.writestr(name, body)
                z.writestr("../unexpected", b"no")
            with self.assertRaises(ValueError):
                editor_data.MapSetProject.load(path)

    def test_georeference_validation_limits_and_duplicate_rejection(self):
        valid = {"name": "Entrance", "x": 12, "y": 24, "lat": 52.52, "lon": 13.405}
        self.assertEqual(editor_data.validate_anchors([valid], 480, 320), [valid])
        invalid = (
            {**valid, "x": 480},
            {**valid, "lat": 91},
            {**valid, "lon": float("nan")},
            {**valid, "name": "bad|name"},
        )
        for anchor in invalid:
            with self.subTest(anchor=anchor), self.assertRaises(ValueError):
                editor_data.validate_anchors([anchor], 480, 320)
        duplicate_pixel = {**valid, "name": "Second", "lat": 52.53, "lon": 13.406}
        duplicate_geo = {**valid, "name": "Second", "x": 13, "y": 25}
        with self.assertRaises(ValueError):
            editor_data.validate_anchors([valid, duplicate_pixel], 480, 320)
        with self.assertRaises(ValueError):
            editor_data.validate_anchors([valid, duplicate_geo], 480, 320)
        with self.assertRaises(ValueError):
            editor_data.validate_anchors([valid] * 21, 480, 320)

    def test_import_horizon_legacy_multimap_with_anchors(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "horizon-legacy.hzmap"
            anchor = {"name": "Вход", "x": 120, "y": 80, "lat": 52.52, "lon": 13.405}
            manifest = {
                "format": 2,
                "next_id": 6,
                "tabs": [
                    {"id": 0, "name": "Карта", "points": [point("A")], "anchors": [anchor]},
                    {"id": 4, "name": "Второй этаж", "points": [point("B", 200, 150)]},
                ],
            }
            with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as z:
                z.writestr("project.json", json.dumps(manifest, ensure_ascii=False))
                z.writestr("map0.jpg", jpg())
                z.writestr("map4.jpg", jpg((32, 66, 99)))
            imported = editor_data.MapSetProject.load(path)
            self.assertEqual([tab.id for tab in imported.tabs], [0, 4])
            self.assertEqual(imported.used_tab_ids, set(range(6)))
            self.assertEqual(imported.tab(0).point_ids, [1])
            self.assertEqual(imported.tab(4).point_ids, [2])
            self.assertEqual(imported.next_point_id, 3)
            self.assertEqual(imported.tab(0).anchors, [anchor])
            self.assertEqual(imported.tab(4).anchors, [])
            canonical = Path(tmp) / "canonical.hzmap"
            imported.save(canonical)
            restored = editor_data.MapSetProject.load(canonical)
            self.assertEqual(restored.tab(0).anchors, [anchor])
            self.assertEqual(restored.tab(4).point_ids, [2])
            # Desktop-only anchors must not leak into PDA deployment artifacts.
            out = Path(tmp) / "package"
            editor_data.prepare_package(restored, OFFSET, SIZE, "spiffs", out)
            self.assertNotIn("anchors", (out / "pois.csv").read_text(encoding="utf-8"))

    def test_import_hermes_v2_archive_without_losing_stable_ids(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "hermes-v2.hzmap"
            source = sample_set()
            with tempfile.TemporaryDirectory() as nested:
                source.save(Path(nested) / "source.hzmap")
                with zipfile.ZipFile(Path(nested) / "source.hzmap") as src:
                    files = {name: src.read(name) for name in src.namelist()}
            raw = json.loads(files["project.json"])
            raw["format"] = 2
            for tab in raw["tabs"]:
                tab.pop("anchors", None)
            files["project.json"] = json.dumps(raw, ensure_ascii=False).encode("utf-8")
            with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as z:
                for name, body in files.items():
                    z.writestr(name, body)
            restored = editor_data.MapSetProject.load(path)
            self.assertEqual(restored.tab(0).point_ids, [1])
            self.assertEqual(restored.tab(3).point_ids, [100, 101])
            self.assertEqual(restored.panel, "35")
            self.assertEqual(restored.tab(3).anchors, [])

    def test_installed_maps_are_recognized(self):
        import map_capacity
        with tempfile.TemporaryDirectory() as tmp:
            a, b = Path(tmp)/"a", Path(tmp)/"b"
            a.write_bytes(image_with({"/gmmap/map.rgb565": b"old"}))
            b.write_bytes(image_with({"/gmmap/map.rgb565": b"new", "/gmmap/map3_preview.rgb565": b"px",
                                      "/gmmap/tabs.csv": b"layout", "/gmmap/pois.csv": b"points",
                                      "/private/map.rgb565": b"unrelated", "/gmmap/my.csv": b"my points"}))
            result = map_capacity.compare_snapshots(a, b)
            self.assertCountEqual([row["category"] for row in result["changed_files"]],
                                  ["map", "preview", "map_metadata", "map_metadata", "other", "other"])
            self.assertNotIn("private", str(result))

    def test_category_delta_and_reserve_are_independent(self):
        import map_capacity
        old = image_with({"/horizon.profile.a": b"a" * 200, "/wallet.a": b"old"})
        new = image_with({"/horizon.profile.a": b"a" * 200, "/horizon.profile.b": b"a" * 200,
                          "/wallet.log.0000000a": b"x" * 90, "/horizon.idx": b"index",
                          "/messages/private.log": b"secret" * 900, "/horizon.msg.tmp": b"tmp"})
        with tempfile.TemporaryDirectory() as folder:
            a, b = Path(folder)/"a", Path(folder)/"b"
            a.write_bytes(old)
            b.write_bytes(new)
            report = map_capacity.inspect_backup(b, previous=a)
            totals = report["comparison"]["category_delta_bytes"]
            self.assertEqual(totals, {"profile": 200, "wallet": 87, "history_index": 5,
                                      "transport_history": 5400, "possible_backup": 3})
            self.assertEqual(sum(totals.values()), report["comparison"]["delta"]["file_bytes"])
            current = report["before"]
            self.assertEqual(current["duplicate_payload_bytes"], 200)
            self.assertEqual(current["headroom_blocks"] * current["block_bytes"],
                             current["free_bytes"] - 65536)
            self.assertNotIn("private", str(report))
            self.assertNotIn("secret", str(report))
            self.assertEqual((a.read_bytes(), b.read_bytes()), (old, new))

    def test_backup_comparison_and_history_privacy(self):
        import map_capacity
        record = b"M" + struct.pack("<H", 20) + bytes(14) + b"secret"
        before = image_with({"/horizon.msg": record, "/private": b"old",
                             "/map.rgb565": b"abc", "/gone": b"gone"})
        after = image_with({"/horizon.msg": record + record[:-1], "/private": b"new",
                            "/map.rgb565": b"abc", "/map_preview.rgb565": bytes(4096)})
        with tempfile.TemporaryDirectory() as folder:
            a, b = Path(folder)/"a", Path(folder)/"b"
            a.write_bytes(before)
            b.write_bytes(after)
            result = map_capacity.compare_snapshots(a, b)
            self.assertEqual(len(result["changed_files"]), 4)
            self.assertEqual(result["delta"]["file_bytes"], 4096 + len(record) - 1 - 4)
            self.assertIn("preview", str(result))
            self.assertNotIn("private", str(result))
            self.assertNotIn("secret", str(result))
            self.assertIn("/private", str(map_capacity.compare_snapshots(a, b, True)))
            self.assertEqual(map_capacity.inventory(before)["history"]["valid_records"], 1)
            self.assertEqual(map_capacity.inventory(after)["history"],
                             {"status": "invalid_record", "valid_records": 1, "offset": len(record)})
            self.assertEqual((a.read_bytes(), b.read_bytes()), (before, after))

    def test_offline_settings_never_report_values(self):
        import map_capacity
        valid = b"masterPin=73156289\nuserPin=9264\nlockEnabled=1\nfavorites=1234abcd\n"
        import zlib
        body = valid + b"hzEnd=1\n"
        checked = b"hzConfig1=%08x\n" % zlib.crc32(body) + body
        for settings, expected in [
            (checked, "structure_checked"),
            (checked.replace(b"9264", b"9265"), "invalid_checksum"),
            (valid, "structure_checked"),
            (valid.replace(b"9264", b"").replace(b"=1\n", b"=0\n"), "structure_checked"),
            (valid[:-1], "invalid_framing"),
            (valid.split(b"favorites")[0], "incomplete_or_legacy"),
            (valid + b"lockEnabled=0\n", "duplicate_key"),
            (valid.replace(b"9264", b""), "invalid_lock_fields"),
            (valid.replace(b"73156289", b"bad"), "invalid_lock_fields"),
            (valid.replace(b"1234abcd", b"1234"), "invalid_favorites"),
            (valid * 400, "oversized"),
        ]:
            with self.subTest(expected=expected):
                report = map_capacity.inventory(image_with({"/horizon.cfg": settings}))
                self.assertEqual(report["config_status"], expected)
                for secret in ("73156289", "9264", "1234abcd"):
                    self.assertNotIn(secret, str(report))

    def test_offline_capacity_compares_two_maps_without_mutating_backup(self):
        import map_capacity
        project = editor_data.MapSetProject(editor_data.MapProject(jpg(size=(960, 640))), "Base", panel="35")
        project.tab(0).preview = True
        project.add_tab(1, "Floor", editor_data.MapProject(jpg((15, 99, 120), size=(960, 640))), preview=True)
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            part, archive, backup = root / "part.bin", root / "maps.zip", root / "backup.bin"
            part.write_bytes(PART)
            editor_data.export_project(project, part, archive)
            raw = image_with({"/chats/private": b"private", "/chats/file.bak": b"private"})
            backup.write_bytes(raw)
            result = map_capacity.inspect_backup(backup, archive)
            self.assertNotIn("private", str(result))
            self.assertEqual(backup.read_bytes(), raw)
            self.assertEqual(len(result["before"]["files"]), 2)
            self.assertTrue(all(f["same_content_group"] == 1 for f in result["before"]["files"]))
            self.assertEqual(result["after"]["reserve_bytes"], 65536)
            self.assertGreaterEqual(result["after"]["free_bytes"], 65536)
            self.assertIn("/chats/private", str(map_capacity.inventory(raw, True)))
            self.assertNotIn("private", str(map_capacity.inventory(raw)))
            crowded = image_with({"/chats/old": b"x" * 650000})
            backup.write_bytes(crowded)
            self.assertIn("rejected", map_capacity.inspect_backup(backup, archive))
            self.assertEqual(backup.read_bytes(), crowded)
            previous = root / "previous.bin"
            previous.write_bytes(raw)
            report = map_capacity.inspect_backup(backup, archive, previous=previous)
            self.assertEqual(report["comparison"]["simulation"], "previous_only")
            self.assertIn("rejected", report)
            self.assertEqual(result["after"], report["previous"]["after"])
            self.assertNotIn("private", str(report))
            reverse = map_capacity.inspect_backup(previous, archive, previous=backup)
            self.assertEqual(reverse["comparison"]["simulation"], "current_only")
            self.assertEqual((previous.read_bytes(), backup.read_bytes()), (raw, crowded))
            same = map_capacity.inspect_backup(previous, archive, previous=previous)
            self.assertEqual(same["comparison"]["simulation"], "both")
            self.assertEqual(same["comparison"]["after_delta"]["free_bytes"], 0)

    def test_zip_export_and_selective_littlefs_update(self):
        project = sample_set()
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            part = tmp / "partitions.bin"
            part.write_bytes(PART)
            zpath = tmp / "data.zip"
            editor_data.export_project(project, part, zpath)
            with package.ZipPackage(str(zpath)) as pack:
                self.assertTrue(pack.ok, pack.error)
                self.assertIn("2.5.0", pack.summary())
                files = pack.manifest["files"]
                self.assertEqual(set(files), {"tabs.csv", "pois.csv", "map.rgb565", "map3.rgb565", "map3_preview.rgb565"})
                self.assertEqual(files["map3_preview.rgb565"]["size"], 480 * 320 * 2)
                self.assertEqual(editor_data.estimate_image_bytes(project),
                                 sum(meta["size"] for name, meta in files.items() if name.endswith(".rgb565")))
                rows = (Path(pack.pkgdir) / "pois.csv").read_text(encoding="utf-8").splitlines()
                self.assertTrue(rows[0].startswith("B001|") and len(rows[0].split("|")) == 7)
                self.assertTrue(rows[1].startswith("B100|") and rows[1].endswith("|3"))
                self.assertTrue(rows[2].startswith("B101|") and rows[2].endswith("|3"))
                original = image_with({"/gmmap/my.csv": b"personal", "/gmmap/net.csv": b"received",
                                       "/gmmap/del.csv": b"B123\n", "/chat/history": b"private",
                                       "/gmmap/tabs.csv": b"0|Ground\n4|Removed\n",
                                       "/gmmap/map4.rgb565": b"removed",
                                       "/gmmap/map4_preview.rgb565": b"removed preview"})
                patched = data_update.patch_image(original, SIZE, pack.pkgdir, {"map", "points"}, pack.manifest)
                fs, _ = data_update.mount_existing(patched, SIZE)
                try:
                    for name, data in (("/gmmap/my.csv", b"personal"), ("/gmmap/net.csv", b"received"),
                                       ("/gmmap/del.csv", b"B123\n"), ("/chat/history", b"private")):
                        with fs.open(name, "rb") as f:
                            self.assertEqual(f.read(), data)
                    self.assertNotIn("map4.rgb565", fs.listdir("/gmmap"))
                    self.assertNotIn("map4_preview.rgb565", fs.listdir("/gmmap"))
                    with fs.open("/gmmap/tabs.csv", "rb") as f:
                        self.assertEqual(data_update.parse_tabs(f.read()), {0: "Земля", 3: "Первый этаж"})
                finally:
                    fs.unmount()

    def test_invalid_partition_keeps_previous_zip(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            old = tmp / "data.zip"
            old.write_bytes(b"previous")
            bad = tmp / "bad.bin"
            bad.write_bytes(b"not partitions")
            with self.assertRaises((ValueError, OSError)):
                editor_data.export_project(sample_set(), bad, old)
            self.assertEqual(old.read_bytes(), b"previous")

    def test_one_click_multimap_simulated_device(self):
        project = sample_set()
        original = image_with({"/gmmap/my.csv": b"my points", "/gmmap/net.csv": b"net points",
                               "/gmmap/dm_del.csv": b"42-2\n", "/chat.log": b"chat"})
        flash = bytearray(original)
        calls = []
        old_run = flasher.run_esptool

        def mock(argv):
            cmd = "read-flash" if "read-flash" in argv else "write-flash"
            calls.append(cmd)
            args = argv[argv.index(cmd) + 1:]
            if cmd == "read-flash":
                off, size, path = int(args[0], 0), int(args[1], 0), args[2]
                Path(path).write_bytes(PART if off == 0x8000 else flash[:size])
            else:
                self.assertEqual(int(args[0], 0), OFFSET)
                flash[:] = Path(args[1]).read_bytes()
            return 0, None

        flasher.run_esptool = mock
        try:
            with tempfile.TemporaryDirectory() as tmp:
                backup = editor_data.upload_project(project, "COM8", 921600, backup_dir=tmp)
                self.assertEqual(Path(backup).read_bytes(), original)
            self.assertEqual(calls, ["read-flash", "read-flash", "read-flash", "write-flash", "read-flash"])
            fs, _ = data_update.mount_existing(bytes(flash), SIZE)
            try:
                for path, content in (("/gmmap/my.csv", b"my points"), ("/gmmap/net.csv", b"net points"),
                                      ("/gmmap/dm_del.csv", b"42-2\n"), ("/chat.log", b"chat")):
                    with fs.open(path, "rb") as f:
                        self.assertEqual(f.read(), content)
                with fs.open("/gmmap/pois.csv", "rb") as f:
                    self.assertIn(b"B100|", f.read())
                self.assertIn("map3_preview.rgb565", fs.listdir("/gmmap"))
            finally:
                fs.unmount()
        finally:
            flasher.run_esptool = old_run


if __name__ == "__main__":
    unittest.main()
