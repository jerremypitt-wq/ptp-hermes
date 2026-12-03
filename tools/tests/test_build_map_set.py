"""Multi-map source integration with the firmware build staging directory."""
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("gm_build", ROOT / "tools/build/build.py")
build = importlib.util.module_from_spec(spec)
spec.loader.exec_module(build)


class BuildMapSet(unittest.TestCase):
    def test_stage_set_without_stale_maps_or_touching_user_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source, fw = root / "game", root / "firmware"
            source.mkdir()
            for name in ("a.jpg", "b.jpg"):
                Image.new("RGB", (480, 320), (40, 50, 60)).save(source / name, "JPEG")
            (source / "points.txt").write_text("4. КП, Штаб, x10, y20, Мастер, текст\n", encoding="utf-8")
            info = {"tabs": [{"id": 0, "name": "Земля", "map": "a.jpg", "points": "points.txt"},
                             {"id": 3, "name": "Этаж", "map": "b.jpg", "preview": True}]}
            (source / "maps.json").write_text(json.dumps(info, ensure_ascii=False), encoding="utf-8")
            out = fw / "data/gmmap"
            out.mkdir(parents=True)
            (out / "map99.rgb565").write_bytes(b"stale")
            (out / "map_preview.rgb565").write_bytes(b"stale-preview")
            (out / "my.csv").write_bytes(b"personal")
            build.ensure_gamepack(str(root), str(fw), "35", source="game")
            self.assertEqual({p.name for p in out.iterdir()},
                             {"map.rgb565", "map3.rgb565", "map3_preview.rgb565", "tabs.csv", "pois.csv", "my.csv"})
            self.assertEqual((out / "my.csv").read_bytes(), b"personal")
            self.assertEqual((out / "map3_preview.rgb565").stat().st_size, 480 * 320 * 2)
            self.assertTrue((out / "pois.csv").read_text().startswith("B004|"))
            before = {p.name: p.read_bytes() for p in out.iterdir()}
            info["tabs"][1]["id"] = 0  # invalid source must leave output unchanged
            (source / "maps.json").write_text(json.dumps(info), encoding="utf-8")
            with self.assertRaises(build.Fail):
                build.ensure_gamepack(str(root), str(fw), "35", source="game")
            self.assertEqual({p.name: p.read_bytes() for p in out.iterdir()}, before)

    def test_cli_help_exposes_source(self):
        p = subprocess.run([sys.executable, str(ROOT / "tools/build/build.py"), "--help"],
                           capture_output=True, text=True)
        self.assertEqual(p.returncode, 0)
        self.assertIn("--game", p.stdout)


if __name__ == "__main__":
    unittest.main()
