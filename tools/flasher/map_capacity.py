"""Offline inspection of LittleFS backups. No serial port or flash commands."""
import argparse
import hashlib
import json
import re
import tempfile
import zlib
from pathlib import Path

import data_update
from package import ZipPackage


def config_status(raw):
    """Check current writer's framing and lock fields. Never return file values."""
    if len(raw) > 16384:
        return "oversized"
    if not raw.endswith(b"\n") or b"\0" in raw:
        return "invalid_framing"
    if raw.startswith(b"hzConfig") or b"hzEnd=" in raw:
        header, _, body = raw.partition(b"\n")
        if (header != b"hzConfig1=%08x" % zlib.crc32(body)
                or not body.endswith(b"\nhzEnd=1\n")):
            return "invalid_checksum"
    fields = {}
    for line in raw[:-1].split(b"\n"):
        line = line.removesuffix(b"\r")
        key, sep, value = line.partition(b"=")
        if not sep or not key or b"\r" in line or len(line) >= 160:
            return "invalid_framing"
        if key in fields:
            return "duplicate_key"
        fields[key] = value
    if not {b"masterPin", b"userPin", b"lockEnabled", b"favorites"} <= fields.keys():
        return "incomplete_or_legacy"
    if (not re.fullmatch(rb"[0-9]{4,8}", fields[b"masterPin"])
            or fields[b"lockEnabled"] not in (b"0", b"1")
            or ((fields[b"userPin"] or fields[b"lockEnabled"] == b"1")
                and not re.fullmatch(rb"[0-9]{4}", fields[b"userPin"]))):
        return "invalid_lock_fields"
    if not re.fullmatch(rb"(?:[a-fA-F0-9]{8}(?:,[a-fA-F0-9]{8}){0,15})?", fields[b"favorites"]):
        return "invalid_favorites"
    return "structure_checked"


def archive_structure(stream, expected_bytes):
    """Match HorizonStore::readRecord without retaining any message text."""
    offset = count = 0
    while offset < expected_bytes:
        header = stream.read(3)
        size = int.from_bytes(header[1:], "little")
        if (len(header) != 3 or header[:1] != b"M" or not 14 <= size <= 14 + 233
                or offset + 3 + size > expected_bytes or len(stream.read(size)) != size):
            return {"status": "invalid_record", "valid_records": count, "offset": offset}
        offset += 3 + size
        count += 1
    return {"status": "structure_checked", "valid_records": count}


def compare_snapshots(previous, current, include_paths=False):
    """Deltas are current minus previous. Do not expose content hashes."""
    return inspect_backup(current, include_paths=include_paths, previous=previous)["comparison"]


def _delta(old, new):
    diff = {key: new[key] - old[key] for key in
            ("total_bytes", "file_bytes", "free_bytes", "used_blocks")}
    diff["allocation_overhead_bytes"] = (diff["used_blocks"] * data_update.BLOCK
                                         - diff["file_bytes"])
    return diff


def _category(path):
    if path.startswith("/hzmap/"):
        name = path[len("/hzmap/"):]
        if re.fullmatch(r"map(?:[1-9][0-9]{0,2})?(?:_preview)?\.rgb565", name):
            return "legacy_preview" if "_preview" in name else "legacy_map"
        if name in ("tabs.csv", "pois.csv", "my.csv", "net.csv", "del.csv", "dm_del.csv"):
            return "legacy_metadata"
    # Recognize packaged and legacy root resources, never arbitrary subfolders.
    resource = path.removeprefix("/gmmap/") if path.startswith("/gmmap/") else path.removeprefix("/")
    if re.fullmatch(r"map(?:[1-9][0-9]{0,2})?(?:_preview)?\.rgb565", resource):
        return "preview" if "_preview" in resource else "map"
    if resource in ("tabs.csv", "pois.csv"):
        return "map_metadata"
    if path.lower().endswith((".tmp", ".bak", ".old")):
        return "possible_backup"
    if path.startswith("/messages/"):
        return "transport_history"
    if re.fullmatch(r"/wallet\.(?:a|b|log\.[a-fA-F0-9]{8})", path):
        return "wallet"
    return {"/horizon.msg": "history", "/horizon.idx": "history_index",
            "/horizon.dos": "dossiers", "/horizon.cfg": "settings",
            "/horizon.profile.a": "profile", "/horizon.profile.b": "profile"}.get(path, "other")


def _compare(old, left, new, right, include_paths):
    diff = _delta(old, new)
    changes = []
    for path in sorted(left.keys() | right.keys()):
        if left.get(path) == right.get(path):
            continue
        category = _category(path)
        row = {"category": category,
               "previous_bytes": left[path][0] if path in left else None,
               "current_bytes": right[path][0] if path in right else None}
        if include_paths:
            row["path"] = path
        changes.append(row)
    categories = old["category_bytes"].keys() | new["category_bytes"].keys()
    totals = {key: new["category_bytes"].get(key, 0) - old["category_bytes"].get(key, 0)
              for key in sorted(categories)}
    return {"delta": diff, "changed_files": changes, "category_delta_bytes": totals,
            "same_partition_size": old["total_bytes"] == new["total_bytes"]}


def inventory(image, include_paths=False, *, _index=None):
    size = len(image)
    block = data_update.BLOCK
    if not 4 * block <= size <= 0x1000000 or size % block:
        raise ValueError("Ожидается образ раздела LittleFS с целым числом блоков.")
    fs, _ = data_update.mount_existing(image, size)
    try:
        config = "absent"
        history = {"status": "absent"}
        groups = {}
        entries = []
        totals = {}
        for directory, _, names in fs.walk("/"):
            for name in sorted(names):
                path = directory.rstrip("/") + "/" + name
                digest = hashlib.sha256()
                count = 0
                settings = bytearray() if path == "/horizon.cfg" else None
                with fs.open(path, "rb") as stream:
                    while chunk := stream.read(16384):
                        count += len(chunk)
                        digest.update(chunk)
                        if settings is not None:
                            settings.extend(chunk[:16385 - len(settings)])
                if count != fs.stat(path).size:
                    raise ValueError("Неполное чтение файла в образе LittleFS")
                if path == "/horizon.msg":
                    with fs.open(path, "rb") as stream:
                        history = archive_structure(stream, count)
                if _index is not None:
                    _index[path] = (count, digest.digest())
                if settings is not None:
                    config = config_status(bytes(settings))
                category = _category(path)
                totals[category] = totals.get(category, 0) + count
                item = {"bytes": count, "category": category}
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
        # Logical duplicate bytes cannot be treated as reclaimable blocks.
        duplicate_bytes = sum(items[0]["bytes"] * (len(items) - 1) for items in duplicates)
        used = fs.used_block_count
        return {"history": history, "config_status": config, "block_bytes": block, "total_bytes": size, "used_blocks": used,
                "free_bytes": size - used * block, "reserve_bytes": data_update.MIN_FREE_BLOCKS * block,
                "headroom_blocks": size // block - used - data_update.MIN_FREE_BLOCKS,
                "category_bytes": totals, "duplicate_payload_bytes": duplicate_bytes,
                "file_bytes": sum(totals.values()), "files": entries}
    finally:
        fs.unmount()


def _simulate(image, report, package, include_paths):
    manifest = package.manifest
    if manifest.get("kind") != "map-data" or manifest.get("fs_size") != len(image):
        raise ValueError("Нужен ZIP карт для раздела того же размера.")
    report["simulation"] = []
    try:
        result = data_update.patch_image(image, len(image), package.pkgdir, {"map", "points"},
                                         manifest=manifest, progress=report["simulation"].append)
    except ValueError as error:
        report["rejected"] = str(error)
    else:
        report["after"] = inventory(result, include_paths)


def _load(path):
    with Path(path).open("rb") as source:
        return source.read(0x1000000 + 1)


def inspect_backup(filename, archive=None, include_paths=False, *, previous=None):
    return inspect_images(_load(filename), archive, include_paths,
                          previous=_load(previous) if previous is not None else None)


def backup_report(filename, project=None):
    """Shareable totals only. Never forward paths, hashes, CSV values or arbitrary exceptions."""
    import editor_data

    image = _load(filename)
    before = inventory(image)
    used = before["used_blocks"] * before["block_bytes"]
    lines = [f'LittleFS · всего {len(image) // 1024} КиБ, занято {used // 1024} КиБ, '
             f'свободно {before["free_bytes"] // 1024} КиБ. Резерв {before["reserve_bytes"] // 1024} КиБ.',
             "", "Размеры файлов без округления до блоков"]
    labels = {"legacy_map": "Прежние карты (/hzmap)", "legacy_preview": "Прежние обзоры",
              "legacy_metadata": "Прежние точки и список вкладок", "map": "Карты (/gmmap и корень)",
              "preview": "Обзоры", "map_metadata": "Стартовые точки и вкладки",
              "wallet": "Кошелёк", "profile": "Профили", "settings": "Настройки",
              "history": "Сообщения", "history_index": "Индекс", "transport_history": "Радиообмен",
              "dossiers": "Досье", "possible_backup": "Временные файлы и копии"}
    for key, size in sorted(before["category_bytes"].items(), key=lambda pair: -pair[1]):
        count = sum(row["category"] == key for row in before["files"])
        lines.append(f'{labels.get(key, "Остальные файлы")} · {size} байт ({count})')
    lines.append(f'Метаданные и округление · {used - before["file_bytes"]} байт')
    if project is None:
        lines.extend(["", "Для пробной замены открой проект и повтори проверку."])
    else:
        panel = {"35": "3,5″", "50": "5″", "70": "7″"}.get(project.panel, "не определена")
        lines.extend(["", f"Пробная замена · панель {panel} · без записи на ПДА"])
        # A partition backup has no address. Supply a valid dummy offset only to the
        # in-memory package builder. A real upload always reads the device table again.
        with tempfile.TemporaryDirectory(prefix="hz-map-check-") as folder:
            try:
                manifest = editor_data.prepare_package(project, 0x10000, len(image), "littlefs", folder)
                data_update.plan_image(image, len(image), folder, {"map", "points"}, manifest,
                                       lines.append, replace_legacy=True)
            except data_update.CapacityError as error:
                lines.append(f"Проект не помещается. {error}")
            except ValueError:
                lines.append("Пробная замена не прошла проверку. Проверь проект и размер раздела.")
            else:
                lines.append("Проект помещается с сохранением резерва в этой копии.")
    return "\n".join(lines)


def inspect_images(image, archive=None, include_paths=False, *, previous=None):
    """Analyze verified images in memory without materializing another backup."""
    right = {}
    report = {"before": inventory(image, include_paths, _index=right)}
    if previous is not None:
        old = previous
        left = {}
        prior = {"before": inventory(old, include_paths, _index=left)}
        report["comparison"] = _compare(prior["before"], left, report["before"], right, include_paths)
    if archive:
        # Use the same extracted payload and the already inventoried bytes on both sides.
        with ZipPackage(archive) as package:
            if not package.ok:
                raise ValueError(package.error)
            _simulate(image, report, package, include_paths)
            if previous is not None:
                comparison = report["comparison"]
                if not comparison["same_partition_size"]:
                    comparison["simulation"] = "different_partition_size"
                else:
                    _simulate(old, prior, package, include_paths)
                    report["previous"] = prior
                    outcome = ("after" in prior, "after" in report)
                    comparison["simulation"] = {(True, True): "both", (False, False): "neither",
                                                (True, False): "previous_only", (False, True): "current_only"}[outcome]
                    if all(outcome):
                        comparison["after_delta"] = _delta(prior["after"], report["after"])
    return report


def main():
    parser = argparse.ArgumentParser(description="Анализ копии LittleFS без записи на ПДА")
    parser.add_argument("backup")
    parser.add_argument("--compare", metavar="PREVIOUS", help="сравнить с более ранней копией")
    parser.add_argument("--maps", help="проверить замену карт из ZIP на копии")
    parser.add_argument("--paths", action="store_true", help="включить имена файлов только для локального анализа")
    args = parser.parse_args()
    try:
        report = inspect_backup(args.backup, args.maps, args.paths, previous=args.compare)
    except Exception as error:
        parser.error(str(error))
    print(json.dumps(report, ensure_ascii=False, indent=2))
    return 1 if "rejected" in report else 0


if __name__ == "__main__":
    raise SystemExit(main())
