#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Собрать ZIP карт/стартовых точек без прошивки для HorizonFlasher.

Старый каталог map.jpg + pois.txt и набор с maps.json поддерживаются одним
конвертером. Размер берётся из настоящей таблицы разделов целевой прошивки.
"""
import argparse
import hashlib
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "build"))
import poi_pack  # noqa: E402
import data_update  # noqa: E402


def main(argv=None):
    ap = argparse.ArgumentParser(description="ZIP обновления карт и точек без прошивки")
    ap.add_argument("--partitions", required=True, help="partitions.bin от прошивки ПДА")
    ap.add_argument("--source", "--game", dest="source", required=True,
                    help="папка с map.jpg + pois.txt или maps.json")
    ap.add_argument("--out", required=True, help="имя выходного ZIP")
    ap.add_argument("--poi-coordinates", default="480x320", help="координаты точек: 480x320, map или WxH")
    ap.add_argument("--panel", choices=sorted(poi_pack.PANEL_PREVIEW), default="70",
                    help="размер обзора под панель 35/50/70")
    ap.add_argument("--no-preview", action="store_true", help="не включать обзоры карт")
    args = ap.parse_args(argv)
    try:
        offset, size, label = data_update.read_data_partition(args.partitions)
    except (OSError, ValueError) as e:
        ap.error(f"в partitions.bin нет подходящего раздела LittleFS: {e}")
    with tempfile.TemporaryDirectory(prefix="gm-pack-") as tmp:
        cmd = ["--source", args.source, "--out", tmp, "--poi-coordinates", args.poi_coordinates,
               "--panel", args.panel]
        if args.no_preview:
            cmd.append("--no-preview")
        if poi_pack.main(cmd):
            return 1
        files = {}
        for path in sorted(Path(tmp).iterdir()):
            if path.is_file():
                body = path.read_bytes()
                files[path.name] = {"sha256": hashlib.sha256(body).hexdigest(), "size": len(body)}
        manifest = {"kind": "map-data", "chip": "esp32s3", "name": Path(args.out).stem,
                    "fs_offset": offset, "fs_size": size, "fs_label": label.lower(), "files": files}
        try:
            out = data_update.export_data_zip(manifest, tmp, args.out)
        except (ValueError, OSError) as e:
            print(f"ОШИБКА: {e}")
            return 1
    print(f"Готов пакет данных: {out} (раздел {offset:#x}, {size} Б). "
          "Место с существующими файлами проверяется при установке.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
