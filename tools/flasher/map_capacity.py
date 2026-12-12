"""Offline inspection of LittleFS backups. No serial port or flash commands."""
import argparse
import hashlib
import json
from pathlib import Path

import data_update
from package import ZipPackage


def inventory(image, include_paths=False):
    size = len(image)
    block = data_update.BLOCK
    if not 4 * block <= size <= 0x1000000 or size % block:
        raise ValueError("Ожидается образ раздела LittleFS с целым числом блоков.")
    fs, _ = data_update.mount_existing(image, size)
    try:
        groups = {}
        entries = []
        for directory, _, names in fs.walk("/"):
            for name in sorted(names):
                path = directory.rstrip("/") + "/" + name
                digest = hashlib.sha256()
                count = 0
                with fs.open(path, "rb") as stream:
                    while chunk := stream.read(16384):
                        count += len(chunk)
                        digest.update(chunk)
                item = {"bytes": count}
                if include_paths:
                    item["path"] = path
                if name.lower().endswith((".tmp", ".bak", ".old")):
                    item["possible_backup"] = True
                if count:
                    groups.setdefault(digest.digest(), []).append(item)
                entries.append(item)
        duplicates = [items for items in groups.values() if len(items) > 1]
        for number, items in enumerate(duplicates, 1):
            for item in items:
                item["same_content_group"] = number
        used = fs.used_block_count
        return {"block_bytes": block, "total_bytes": size, "used_blocks": used,
                "free_bytes": size - used * block, "reserve_bytes": data_update.MIN_FREE_BLOCKS * block,
                "file_bytes": sum(item["bytes"] for item in entries), "files": entries}
    finally:
        fs.unmount()


def inspect_backup(filename, archive=None, include_paths=False):
    with Path(filename).open("rb") as source:
        image = source.read(0x1000000 + 1)
    report = {"before": inventory(image, include_paths)}
    if archive:
        with ZipPackage(archive) as package:
            if not package.ok:
                raise ValueError(package.error)
            m = package.manifest
            if m.get("kind") != "map-data" or m.get("fs_size") != len(image):
                raise ValueError("Нужен ZIP карт для раздела того же размера.")
            report["simulation"] = []
            try:
                result = data_update.patch_image(image, len(image), package.pkgdir, {"map", "points"},
                                                 manifest=m, progress=report["simulation"].append)
            except ValueError as error:
                report["rejected"] = str(error)
            else:
                report["after"] = inventory(result, include_paths)
    return report


def main():
    parser = argparse.ArgumentParser(description="Анализ копии LittleFS без записи на ПДА")
    parser.add_argument("backup")
    parser.add_argument("--maps", help="проверить замену карт из ZIP на копии")
    parser.add_argument("--paths", action="store_true", help="включить имена файлов только для локального анализа")
    args = parser.parse_args()
    try:
        report = inspect_backup(args.backup, args.maps, args.paths)
    except Exception as error:
        parser.error(str(error))
    print(json.dumps(report, ensure_ascii=False, indent=2))
    return 1 if "rejected" in report else 0


if __name__ == "__main__":
    raise SystemExit(main())
