#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Обновление файлов LittleFS в проверенной копии образа, без форматирования ПДА.

Старые однокарточные пакеты остаются совместимыми. Пакет с tabs.csv задаёт
набор карт с постоянными ID. Замена изображений прежней прошивки в /hzmap
требует полного пакета, проверенной копии и отдельного подтверждения.
"""
import hashlib
import json
import os
import re
import tempfile
import zipfile
from datetime import datetime
from pathlib import Path

import flasher
from device_transport import EspToolTransport
from partition_table import BLOCK, read_data_partition

MIN_FREE_BLOCKS = 16  # 64 KiB для метаданных и дальнейшей работы ПДА


class MapPatchRejected(RuntimeError):
    """Map preparation stopped before any flash write."""

MAX_TABS = 4
MAX_POINTS = 50
# Публичная константа для старого редактора однокарточных проектов.
FILES = {"map": ("map.rgb565", "map_preview.rgb565"), "points": ("pois.csv",)}
PREVIEW_SIZES = (800 * 480 * 2, 480 * 320 * 2)


def map_name(tab, preview=False):
    suffix = "_preview" if preview else ""
    return f"map{tab if tab else ''}{suffix}.rgb565"


def _ascii_uint(text, maximum):
    return bool(text) and text.isascii() and text.isdigit() and len(text) <= 10 and int(text) <= maximum


def _clean_text(text, max_bytes, allow_empty=False):
    return (isinstance(text, str) and (allow_empty or bool(text.strip())) and
            len(text.encode("utf-8")) <= max_bytes and
            not any(ord(c) < 32 or ord(c) == 127 or c == "|" for c in text))


def validate_types(names):
    if (not isinstance(names, list) or len(names) != 5 or
            any(name is not None and (not _clean_text(name, 48) or name != name.strip() or
                len(name.splitlines()) != 1 or any(c in name for c in "\x85\u2028\u2029")) for name in names)):
        raise ValueError("Типы точек — пять кодов, название до 48 байт UTF-8 без разделителей")
    active = [name.casefold() for name in names if name is not None]
    if not active or len(active) != len(set(active)):
        raise ValueError("Нужен хотя бы один тип, названия должны различаться")
    return names


def parse_types(data):
    rows = [row for row in data.decode("utf-8").splitlines() if row.startswith("T1:")]
    if not rows:
        return None
    if len(rows) != 5 or any(not row.startswith(f"T1:{i}|") for i, row in enumerate(rows)):
        raise ValueError("Неполный справочник типов точек")
    return validate_types([row[5:] or None for row in rows])


def parse_tabs(data):
    """До четырёх вкладок с обязательным ID 0 и необязательный справочник T1."""
    if len(data) > MAX_TABS * 96 + 5 * 54:
        raise ValueError("tabs.csv слишком велик")
    try:
        lines = data.decode("utf-8").splitlines()
    except UnicodeError as e:
        raise ValueError(f"не прочитать tabs.csv: {e}") from e
    parse_types(data)
    tabs = {}
    for line in lines:
        if line.startswith("T1:"):
            continue
        parts = line.split("|")
        if (len(parts) != 2 or not _ascii_uint(parts[0], 255) or
                str(int(parts[0])) != parts[0] or not _clean_text(parts[1], 64)):
            raise ValueError("неверная строка tabs.csv")
        tab = int(parts[0])
        if tab in tabs:
            raise ValueError("повтор ID вкладки в tabs.csv")
        tabs[tab] = parts[1]
    if not 1 <= len(tabs) <= MAX_TABS or 0 not in tabs:
        raise ValueError("tabs.csv должен содержать ID 0 и не более четырёх вкладок")
    return tabs


def read_tabs(path):
    return parse_tabs(Path(path).read_bytes())


def validate_area(vertices, width, height, x, y):
    """A simple polygon. Its first vertex supplies the record's x/y for compatibility."""
    if not isinstance(vertices, list) or not 3 <= len(vertices) <= 6:
        raise ValueError("Для площади нужно от 3 до 6 вершин")
    for v in vertices:
        if (not isinstance(v, list) or len(v) != 2 or any(type(i) is not int for i in v)
                or not 0 <= v[0] < width or not 0 <= v[1] < height):
            raise ValueError("Вершина площади за границами карты")
    if vertices[0] != [x, y] or len(set(map(tuple, vertices))) != len(vertices):
        raise ValueError("Проверьте первую вершину и повторяющиеся координаты")

    def turn(a, b, c):
        return (b[0]-a[0])*(c[1]-a[1]) - (b[1]-a[1])*(c[0]-a[0])

    n = len(vertices)
    for i, a in enumerate(vertices):
        b = vertices[(i+1) % n]
        if not turn(a, b, vertices[(i+2) % n]):
            raise ValueError("Три соседние вершины лежат на одной прямой")
        for j in range(i+2, n):
            if i == 0 and j == n-1:
                continue
            c, d = vertices[j], vertices[(j+1) % n]
            if (turn(a,b,c)*turn(a,b,d) <= 0 and turn(c,d,a)*turn(c,d,b) <= 0 and
                    all(max(min(a[k],b[k]), min(c[k],d[k])) <= min(max(a[k],b[k]), max(c[k],d[k]))
                        for k in (0,1))):
                raise ValueError("Стороны площади пересекаются")
    return vertices


def parse_points(data, tab_ids):
    """Проверить запечённые точки и вернуть использованные ID вкладок."""
    if len(data) > MAX_POINTS * 1024:
        raise ValueError("pois.csv слишком велик")
    try:
        lines = data.decode("utf-8").splitlines()
    except UnicodeError as e:
        raise ValueError(f"не прочитать pois.csv: {e}") from e
    if len(lines) > MAX_POINTS:
        raise ValueError("не более 50 стартовых точек")
    ids, point_tabs = set(), set()
    for line in lines:
        f = line.split("|")
        if len(f) not in (7, 8, 9):
            raise ValueError("неверный формат стартовых точек")
        ident = f[0]
        match = re.fullmatch(r"B([0-9]{3,7})", ident)
        if (not match or int(match[1]) == 0 or f"B{int(match[1]):03d}" != ident or ident in ids or
                not _ascii_uint(f[1], 4) or not _ascii_uint(f[3], 1000) or not _ascii_uint(f[4], 1000) or
                not _clean_text(f[2], 128) or not _clean_text(f[5], 96) or not _clean_text(f[6], 768, True) or
                len(line.encode("utf-8")) > 1023):
            raise ValueError("неверная или повторная стартовая точка")
        tab = 0
        if len(f) >= 8:
            if not _ascii_uint(f[7], 255):
                raise ValueError("неверный ID вкладки точки")
            tab = int(f[7])
        if len(f) == 9:
            if not re.fullmatch(r"A1:[0-9]{1,4},[0-9]{1,4}(;[0-9]{1,4},[0-9]{1,4}){1,4}", f[8]):
                raise ValueError("Неверный формат площади")
            vertices = [[int(f[3]), int(f[4])]] + [list(map(int, v.split(","))) for v in f[8][3:].split(";")]
            validate_area(vertices, 1001, 1001, *vertices[0])
        if tab not in tab_ids:
            raise ValueError("стартовая точка ссылается на отсутствующую вкладку")
        ids.add(ident)
        point_tabs.add(tab)
    return point_tabs


def read_points(path, tab_ids):
    return parse_points(Path(path).read_bytes(), tab_ids)


def _valid_map_size(size):
    return any(size == 12 * k * k for k in range(160, 321))


def validate_manifest(m, pkgdir):
    if not isinstance(m, dict) or m.get("kind") != "map-data" or m.get("chip") != "esp32s3":
        raise ValueError("не пакет карты/точек для ESP32-S3")
    off, size = m.get("fs_offset"), m.get("fs_size")
    if (type(off) is not int or type(size) is not int or off < 0x10000 or size < BLOCK * 4 or
            off % BLOCK or size % BLOCK or off + size > 0x1000000):
        raise ValueError("неверные границы файловой системы")
    if m.get("fs_label", "spiffs") not in ("spiffs", "littlefs"):
        raise ValueError("неверная метка раздела файловой системы")
    files = m.get("files")
    if not isinstance(files, dict) or not {"map.rgb565", "pois.csv"} <= set(files) or len(files) > 10:
        raise ValueError("пакет должен содержать карту и точки")
    # Сначала допускаем только строго ограниченные имена в корне пакета: ни
    # пути, ни пользовательские файлы не могут попасть в список замены.
    for fn, spec in files.items():
        if (not isinstance(fn, str) or not re.fullmatch(r"(?:map(?:[1-9][0-9]{0,2})?(?:_preview)?\.rgb565|tabs\.csv|pois\.csv)", fn) or
                not isinstance(spec, dict) or type(spec.get("size")) is not int or not 0 <= spec["size"] <= size or
                not isinstance(spec.get("sha256"), str) or not re.fullmatch(r"[0-9a-f]{64}", spec["sha256"])):
            raise ValueError(f"неверное имя, размер или контрольная сумма файла {fn}")
        path = Path(pkgdir) / fn
        if not path.is_file() or path.stat().st_size != spec["size"]:
            raise ValueError(f"нет файла {fn} или неверный размер")
        if hashlib.sha256(path.read_bytes()).hexdigest() != spec["sha256"]:
            raise ValueError(f"не совпала контрольная сумма {fn}")
    if sum(spec["size"] for spec in files.values()) > size:
        raise ValueError("файлы пакета больше раздела LittleFS")

    tabs = read_tabs(Path(pkgdir) / "tabs.csv") if "tabs.csv" in files else {0: "Карта"}
    allowed = {"pois.csv"} | ({"tabs.csv"} if "tabs.csv" in files else set())
    for tab in tabs:
        raw, preview = map_name(tab), map_name(tab, True)
        allowed.add(raw)
        if raw not in files or not _valid_map_size(files[raw]["size"]):
            raise ValueError(f"нет карты вкладки {tab} или неверный размер карты")
        if preview in files:
            allowed.add(preview)
            if files[preview]["size"] not in PREVIEW_SIZES:
                raise ValueError(f"неверный размер обзора вкладки {tab}")
    if set(files) != allowed:
        raise ValueError("лишний файл или карта без соответствующей вкладки")
    points_path = Path(pkgdir) / "pois.csv"
    read_points(points_path, tabs)
    if "tabs.csv" in files:
        names = parse_types((Path(pkgdir) / "tabs.csv").read_bytes())
        if names and any(names[int(row.split("|")[1])] is None
                         for row in points_path.read_text(encoding="utf-8").splitlines()):
            raise ValueError("Стартовая точка ссылается на удалённый тип")
    return m


def mount_existing(image, size):
    # mount=False КРИТИЧНО: авто-mount по умолчанию форматирует при ошибке.
    from littlefs import LittleFS, UserContext
    ctx = UserContext(size)
    ctx.buffer[:] = image
    fs = LittleFS(context=ctx, mount=False, block_size=BLOCK, block_count=size // BLOCK,
                  read_size=16, prog_size=16, cache_size=512, lookahead_size=128)
    fs.mount()
    return fs, ctx


def snapshot_unselected(fs, replaced):
    saved = {}
    for directory, _dirs, files in fs.walk("/"):
        for name in files:
            path = directory.rstrip("/") + "/" + name
            if path not in replaced:
                with fs.open(path, "rb") as f:
                    saved[path] = hashlib.sha256(f.read()).digest()
    return saved


def _free_blocks(fs):
    return fs.block_count - fs.used_block_count


class CapacityError(ValueError):
    """Insufficient blocks, including the mandatory working reserve."""


def require_free_space(fs):
    available = _free_blocks(fs) * BLOCK // 1024
    required = MIN_FREE_BLOCKS * BLOCK // 1024
    if available < required:
        raise CapacityError(f"недостаточно места в LittleFS: после замены свободно {available} КиБ, "
                            f"требуется {required} КиБ резерва, не хватает {required - available} КиБ")


def check_package_fits(m, pkgdir):
    """Проверка упаковщика: свежая ФС ровно размера из partitions.bin.

    Это только нижняя оценка: фактические чаты и пользовательские файлы
    известны лишь после чтения ПДА, поэтому при обновлении проверка повторяется.
    Форматируется исключительно новый локальный буфер, никогда образ устройства.
    """
    from littlefs import LittleFS, UserContext
    from littlefs.errors import LittleFSError
    validate_manifest(m, pkgdir)
    size = m["fs_size"]
    fs = LittleFS(context=UserContext(size), mount=False, block_size=BLOCK, block_count=size // BLOCK,
                  read_size=16, prog_size=16, cache_size=512, lookahead_size=128)
    fs.format()
    fs.mount()
    try:
        fs.makedirs("/gmmap", exist_ok=True)
        for name in sorted(m["files"]):
            with fs.open("/gmmap/" + name, "wb") as f:
                f.write((Path(pkgdir) / name).read_bytes())
        require_free_space(fs)
    except LittleFSError as e:
        if e.code == LittleFSError.Error.LFS_ERR_NOSPC:
            raise ValueError("комплект не помещается в раздел LittleFS") from e
        raise
    finally:
        fs.unmount()


def export_data_zip(manifest, pkgdir, destination):
    """Проверить комплект и атомарно сохранить ZIP, не трогая прежний при ошибке."""
    check_package_fits(manifest, pkgdir)
    payload = {}
    for name, spec in manifest["files"].items():
        body = (Path(pkgdir) / name).read_bytes()
        if len(body) != spec["size"] or hashlib.sha256(body).hexdigest() != spec["sha256"]:
            raise ValueError(f"файл изменился после проверки: {name}")
        payload[name] = body
    out = Path(destination).resolve()
    out.parent.mkdir(parents=True, exist_ok=True)
    fd, staged = tempfile.mkstemp(prefix=".gm-data-", suffix=".tmp", dir=out.parent)
    os.close(fd)
    try:
        with zipfile.ZipFile(staged, "w", compression=zipfile.ZIP_DEFLATED) as zf:
            zf.writestr("data.json", json.dumps(manifest, ensure_ascii=False, indent=2))
            for name in sorted(payload):
                zf.writestr(name, payload[name])
        os.replace(staged, out)
    finally:
        if os.path.exists(staged):
            os.unlink(staged)
    return out


def _legacy_images(fs):
    """Only known image paths belonging to a valid old project. Never infer IDs by glob."""
    try:
        with fs.open("/hzmap/tabs.csv", "rb") as table:
            tabs = parse_tabs(table.read(1024))
    except FileNotFoundError:
        tabs = {0: "Карта"}  # Single-map builds had no table.
    except (ValueError, IsADirectoryError):
        return {}  # A damaged table cannot authorize removing anything.
    images = {}
    for tab in sorted(tabs):
        for preview in (False, True):
            path = "/hzmap/" + map_name(tab, preview)
            try:
                with fs.open(path, "rb") as image:
                    length = fs.stat(path).size
                    if not (length in PREVIEW_SIZES if preview else _valid_map_size(length)):
                        break
                    if len(image.read(length)) != length:
                        raise ValueError("Неполное чтение прежнего изображения карты")
            except (FileNotFoundError, IsADirectoryError):
                break
            images[path] = length
    return images


def patch_image(image, size, pkgdir, selected, manifest=None, progress=None, *, confirm_legacy=None):
    """Unattended callers always preserve the older firmware's resources."""
    result, legacy = plan_image(image, size, pkgdir, selected, manifest, progress,
                                replace_legacy=confirm_legacy is not None)
    if legacy:
        previews = sum(name.endswith("_preview.rgb565") for name in legacy)
        if confirm_legacy(len(legacy) - previews, previews, sum(legacy.values())) is not True:
            raise ValueError("Замена прежних карт отменена")
    return result


def plan_image(image, size, pkgdir, selected, manifest=None, progress=None, *, replace_legacy=False):
    """Build a checked in-memory candidate and return the exact old assets it would retire."""
    from littlefs.errors import LittleFSError
    selected = set(selected)
    if not selected or not selected <= set(FILES):
        raise ValueError("выбери карту и/или точки")
    if len(image) != size:
        raise ValueError("размер прочитанного образа неверен")
    if manifest is None:
        with open(Path(pkgdir) / "data.json", encoding="utf-8") as f:
            manifest = json.load(f)
    validate_manifest(manifest, pkgdir)
    if manifest["fs_size"] != size:
        raise ValueError("размер ФС не совпадает с пакетом")
    # Снять и повторно сверить байты ДО изменения образа (TOCTOU между
    # первоначальной проверкой ZIP и фактической записью в копию).
    payload = {}
    for name, spec in manifest["files"].items():
        body = (Path(pkgdir) / name).read_bytes()
        if len(body) != spec["size"] or hashlib.sha256(body).hexdigest() != spec["sha256"]:
            raise ValueError(f"файл изменился после проверки: {name}")
        payload[name] = body
    tabs = parse_tabs(payload["tabs.csv"]) if "tabs.csv" in payload else {0: "Карта"}
    target_names = ({name for name in payload if name != "pois.csv"} if "map" in selected else set())
    if "points" in selected:
        target_names.add("pois.csv")
    # Удалить только устаревшие обзоры тех карт, которые пакет заменяет.
    # Иначе обзор от прежней картинки может показывать неверную карту на 1x.
    obsolete = ({map_name(tab, True) for tab in tabs if map_name(tab, True) not in payload}
                if "map" in selected else set())
    fs, ctx = mount_existing(image, size)
    try:
        free_before = _free_blocks(fs) * BLOCK
        package_bytes = sum(len(payload[name]) for name in target_names)
        if progress:
            progress(f"LittleFS: всего {size // 1024} КиБ, занято {(size - free_before) // 1024} КиБ, "
                     f"свободно {free_before // 1024} КиБ. Пакет {package_bytes} байт. "
                     f"Обязательный резерв {MIN_FREE_BLOCKS * BLOCK // 1024} КиБ.")
        # Maps and points share type IDs. Never switch their meaning in a partial update.
        if len(selected) == 1 and ("tabs.csv" in payload or "points" in selected):
            try:
                with fs.open("/gmmap/tabs.csv", "rb") as installed:
                    previous_types = parse_types(installed.read())
            except FileNotFoundError:
                previous_types = None
            if previous_types != parse_types(payload.get("tabs.csv", b"")):
                raise ValueError("Справочник отличается. Загрузи карты и точки вместе")
        # Only known tabs can be removed, and only during a complete project update.
        if selected == {"map", "points"} and "tabs.csv" in payload:
            try:
                with fs.open("/gmmap/tabs.csv", "rb") as installed:
                    previous_tabs = parse_tabs(installed.read())
            except (FileNotFoundError, ValueError):
                previous_tabs = {}
            for removed in set(previous_tabs) - set(tabs):
                obsolete.update((map_name(removed), map_name(removed, True)))
        replaced = {"/gmmap/" + name for name in target_names | obsolete}
        legacy = {}
        if selected == {"map", "points"}:
            found = _legacy_images(fs)
            if found and progress:
                progress(f"Файлов изображений в /hzmap: {len(found)}, {sum(found.values())} байт. "
                         + ("Пробная замена в копии." if replace_legacy else "Сохраняются."))
            if replace_legacy:
                legacy = found
                replaced.update(legacy)
        preserved = snapshot_unselected(fs, replaced)
        # Старый однокарточный редактор не знает про точки других этажей.
        # Не позволяем ему молча стереть их общим pois.csv.
        if "points" in selected and "tabs.csv" not in payload:
            try:
                with fs.open("/gmmap/pois.csv", "rb") as f:
                    old_points = f.read().decode("utf-8")
            except FileNotFoundError:
                old_points = ""
            except UnicodeError as e:
                raise ValueError("не прочитать существующие стартовые точки; запись запрещена") from e
            for line in old_points.splitlines():
                fields = line.split("|")
                if len(fields) >= 8 and fields[7] != "0":
                    raise ValueError("однокарточный пакет стёр бы точки других вкладок; используй многокарточный пакет")
        # У многокарточного пакета отдельная загрузка точек допустима лишь на
        # те же карты: одного совпадения числового ID недостаточно.
        if "tabs.csv" in payload and selected == {"points"}:
            point_tabs = parse_points(payload["pois.csv"], tabs)
            try:
                with fs.open("/gmmap/tabs.csv", "rb") as f:
                    installed_tabs = parse_tabs(f.read())
            except FileNotFoundError:
                installed_tabs = {0: "Карта"}
            if not point_tabs <= set(installed_tabs):
                raise ValueError("нет нужной вкладки на ПДА: выбери также карты")
            for tab in point_tabs:
                try:
                    with fs.open("/gmmap/" + map_name(tab), "rb") as f:
                        digest = hashlib.sha256(f.read()).hexdigest()
                except FileNotFoundError as e:
                    raise ValueError(f"карта вкладки {tab} отсутствует: выбери также карты") from e
                if digest != manifest["files"][map_name(tab)]["sha256"]:
                    raise ValueError(f"карта вкладки {tab} отличается: выбери также карты")
        # Release all replaced resources in the backup copy before allocating new ones.
        for path in legacy:
            fs.remove(path)
        if legacy and progress:
            freed = _free_blocks(fs) - free_before // BLOCK
            progress(f"Освобождено в копии из /hzmap: {freed * BLOCK // 1024} КиБ ({freed} блоков).")
        fs.makedirs("/gmmap", exist_ok=True)
        for name in sorted(obsolete | target_names):
            try:
                fs.remove("/gmmap/" + name)
            except FileNotFoundError:
                pass
        expected = {}
        # Освобождать место от старой версии только внутри RAM-копии. Backup
        # уже сохранён, исходный байтовый образ и все прочие файлы нетронуты.
        for name in sorted(target_names):
            path = "/gmmap/" + name
            with fs.open(path, "wb") as f:
                f.write(payload[name])
            expected[name] = manifest["files"][name]["sha256"]
        if progress:
            remaining = _free_blocks(fs) * BLOCK // 1024
            reserve = MIN_FREE_BLOCKS * BLOCK // 1024
            progress(f"LittleFS после замены в копии: свободно {remaining} КиБ, резерв {reserve} КиБ, "
                     f"остаток сверх резерва {remaining - reserve:+d} КиБ.")
        require_free_space(fs)
        for name, digest in expected.items():
            with fs.open("/gmmap/" + name, "rb") as f:
                if hashlib.sha256(f.read()).hexdigest() != digest:
                    raise ValueError(f"проверка после замены не прошла: {name}")
    except LittleFSError as e:
        if e.code == LittleFSError.Error.LFS_ERR_NOSPC:
            raise CapacityError("недостаточно места в LittleFS; запись запрещена") from e
        raise
    finally:
        fs.unmount()
    result = bytes(ctx.buffer)
    checkfs, _ = mount_existing(result, size)
    try:
        require_free_space(checkfs)
        if legacy and set(checkfs.listdir("/hzmap")) & {Path(path).name for path in legacy}:
            raise ValueError("проверка замены прежних карт не прошла")
        if snapshot_unselected(checkfs, replaced) != preserved:
            raise ValueError("пользовательские файлы изменились; запись запрещена")
        for name, digest in expected.items():
            with checkfs.open("/gmmap/" + name, "rb") as f:
                if hashlib.sha256(f.read()).hexdigest() != digest:
                    raise ValueError(f"проверка нового образа не прошла: {name}")
        remaining = set(checkfs.listdir("/gmmap"))
        for name in obsolete:
            if name in remaining:
                raise ValueError(f"устаревший файл карты не удалён: {name}")
    finally:
        checkfs.unmount()
    return result, legacy


def _esptool(argv, stage, transport=None):
    if transport is not None:
        return transport.run_checked(argv, stage)
    code, err = flasher.run_esptool(argv)
    if err or code != 0:
        raise RuntimeError(f"{stage}: {err or 'esptool код ' + str(code)}")


def read_map_partition(transport, base, part):
    confirmed = transport.manifest.get("_reset_modes") == ("no-reset", "watchdog-reset")
    entries = flasher.read_device_table(base, str(part), transport.run, transport.port,
                                        transport.manifest.get("panel"), confirmed, transport.vid_hint)
    return flasher.find_data_partition(entries)


def _save_backup(destination, data):
    """Publish only a closed, synced and byte-checked copy, never replace a backup."""
    target = tempfile.NamedTemporaryFile(dir=destination.parent, prefix="hz-", suffix=".partial",
                                         delete=False)
    pending = Path(target.name)
    try:
        with target:
            if target.write(data) != len(data):
                raise OSError("Неполная запись резервной копии")
            target.flush()
            os.fsync(target.fileno())
        if pending.read_bytes() != data:
            raise OSError("Содержимое резервной копии отличается от исходного образа")
        if os.name == "nt":
            # Windows rename fails if the destination already exists.
            pending.rename(destination)
        else:
            os.link(pending, destination)
            pending.unlink()
            fd = os.open(destination.parent, os.O_RDONLY)
            try:
                os.fsync(fd)
            finally:
                os.close(fd)
    finally:
        pending.unlink(missing_ok=True)


def _read_uart_snapshot(transport, stay, part, original, offset, size, baud, progress):
    # 22-01. The read and readback rates are independent of the selected write rate.
    table = part.read_bytes()
    identity = transport.map_identity()
    rate = min(baud, 460800)
    transport.select_write_baud(rate)
    for attempt in range(2):
        snapshot = None
        for index in (1, 2):
            original.unlink(missing_ok=True)
            if progress:
                progress(f"Чтение ФС {index}/2 · {rate} бод · запись {baud} бод…")
            try:
                _esptool(stay + ["read-flash", hex(offset), hex(size), str(original)], "Чтение ФС", transport)
            except RuntimeError as error:
                if not any(token in str(error).casefold() for token in
                           ("corrupt data", "digest mismatch", "expected digest", "read more than expected",
                            "short read", "incomplete", "read timeout", "packet content transfer stopped")):
                    raise
                failure = error
            else:
                data = original.read_bytes()
                if len(data) == size:
                    if snapshot is None:
                        snapshot = data
                        continue
                    if data != snapshot:
                        raise ValueError("Два чтения ФС различаются. Запись запрещена.")
                    return snapshot, rate, identity
                failure = RuntimeError("ФС прочитана не полностью. Запись запрещена.")
            original.unlink(missing_ok=True)
            if attempt or transport.vid_hint != flasher.VID_CH340:
                raise failure
            if progress:
                progress("Неполное чтение ФС. Повторная проверка ПДА на 115200 бод…")
            transport.recover_map_read(identity)
            rate = 115200
            part.unlink(missing_ok=True)
            read_map_partition(transport, stay, part)
            if part.read_bytes() != table:
                raise ValueError("Таблица разделов ПДА изменилась. Запись запрещена.")
            break
    raise RuntimeError("Не удалось подтвердить чтение ФС. Запись запрещена.")


def update_device(m, pkgdir, selected, port, baud, progress=None, backup_dir=None,
                  initial_no_reset=False, vid_hint=None, transport=None, *, confirm_legacy=None):
    """Читать → backup → изменить RAM-копию → записать ФС → прочитать/сравнить."""
    validate_manifest(m, pkgdir)
    selected = set(selected)
    if not selected or not selected <= set(FILES):
        raise ValueError("выбери карту и/или точки")
    root = Path(backup_dir) if backup_dir else Path.home() / "Documents" / "HorizonBackups"
    root.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryFile(dir=root):
        pass
    name = datetime.now().strftime("%Y%m%d-%H%M%S-%f")
    backup = root / ("hz-littlefs-" + name + ".bin")
    transport = transport or EspToolTransport(flasher, m, port, baud, vid_hint)
    base = transport.argv()
    keep = transport.argv(after="no-reset")
    stay = ["no-reset" if arg == "default-reset" else arg for arg in keep]
    if initial_no_reset:
        keep = stay
    finish = ["no-reset" if arg == "default-reset" else arg for arg in base]
    with tempfile.TemporaryDirectory(prefix="hz-data-") as tmp:
        part, original, patched, verify = (Path(tmp) / n for n in ("partitions.bin", "original.bin", "patched.bin", "verify.bin"))
        if progress:
            progress("Проверка таблицы разделов...")
        offset, size, label = read_map_partition(transport, keep, part)
        if (offset, size) != (m["fs_offset"], m["fs_size"]) or label.lower() != m.get("fs_label", "spiffs"):
            raise ValueError("Раздел на ПДА не совпадает с пакетом (смещение/размер/тип). Запись запрещена.")
        guarded = transport.keep_uart_session and transport.manifest.get("panel") == "50"
        for args in (stay, finish):
            args[args.index("--baud") + 1] = str(baud)
        if guarded:
            snapshot, read_baud, identity = _read_uart_snapshot(
                transport, stay, part, original, offset, size, baud, progress)
        else:
            if transport.keep_uart_session:
                transport.select_write_baud(baud)
            if progress:
                progress("Чтение пользовательских данных...")
            _esptool(stay + ["read-flash", hex(offset), hex(size), str(original)], "Чтение ФС", transport)
            snapshot = original.read_bytes()
            if len(snapshot) != size:
                raise ValueError("ФС прочитана не полностью; запись запрещена")
        try:
            _save_backup(backup, snapshot)
        except OSError as exc:
            raise OSError("Не удалось сохранить и проверить резервную копию. Запись на ПДА запрещена.") from exc
        print(f"Резервная копия данных: {backup}")
        try:
            if progress:
                progress("Обновление файлов в копии ФС...")
            def ask(maps, previews, total):
                return confirm_legacy(maps, previews, total, backup)

            image = patch_image(snapshot, size, pkgdir, selected, manifest=m, progress=progress,
                                confirm_legacy=ask if confirm_legacy is not None else None)
            if len(image) != size or patched.write_bytes(image) != size:
                raise ValueError("Неполный образ данных")
        except Exception as e:
            raise MapPatchRejected(f"{e}. Запись не начата. Резервная копия: {backup}.") from e
        try:
            if progress:
                progress("Сверка резервной копии и подготовленного образа...")
            if backup.read_bytes() != snapshot:
                raise ValueError("Резервная копия изменилась")
            if patched.read_bytes() != image:
                raise ValueError("Подготовленный образ изменился")
        except (OSError, ValueError) as exc:
            raise RuntimeError("Не удалось подтвердить целостность файлов. Запись на ПДА не начата.") from exc
        if guarded:
            transport.select_write_baud(baud)
            if transport.map_identity() != identity:
                raise ValueError("Перед записью обнаружен другой ПДА. Запись запрещена.")
        try:
            _esptool(stay + ["write-flash", hex(offset), str(patched)], "Запись ФС", transport)
            if guarded:
                transport.select_write_baud(read_baud)
            if progress:
                progress("Повторное чтение и сравнение...")
            _esptool(finish + ["read-flash", hex(offset), hex(size), str(verify)], "Проверка ФС", transport)
            if verify.read_bytes() != image:
                raise RuntimeError("Образ после записи отличается от подготовленного")
        except Exception as e:
            raise RuntimeError(f"{e}. Резервная копия: {backup}. Не отключай ПДА до выяснения причины.") from e
    return str(backup)
