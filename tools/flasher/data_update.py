#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Обновление файлов LittleFS в проверенной копии образа, без форматирования ПДА.

Старые однокарточные пакеты остаются совместимыми. Пакет с tabs.csv задаёт
набор карт с постоянными ID; файлы, не перечисленные в пакете, не удаляются.
"""
import hashlib
import json
import os
import re
import shutil
import struct
import tempfile
import zipfile
from datetime import datetime
from pathlib import Path

import flasher

BLOCK = 4096
MIN_FREE_BLOCKS = 16  # 64 KiB для метаданных и дальнейшей работы ПДА
MAX_TABS = 4
MAX_POINTS = 50
# Публичная константа для старого редактора однокарточных проектов.
FILES = {"map": ("map.rgb565", "map_preview.rgb565"), "points": ("pois.csv",)}
PREVIEW_SIZES = (800 * 480 * 2, 480 * 320 * 2)


def read_data_partition(path):
    """Проверить таблицу ESP до любой записи и вернуть (offset, size, label).

    Таблица занимает до 0xC00 байт в секторе 0x1000; оставшееся место
    может содержать подпись Secure Boot. Старые таблицы могут не иметь MD5;
    если MD5 присутствует, его обязательно проверяем. Это контроль ошибок,
    а не криптографическое подтверждение подлинности.
    """
    with open(path, "rb") as f:
        raw = f.read(0x1001)
    if len(raw) < 64 or len(raw) > 0x1000 or len(raw) % 32:
        raise ValueError("Некорректный размер таблицы разделов.")
    table = raw[:0xC00]
    entries, labels = [], set()
    saw_md5 = False
    ended = False
    for pos in range(0, len(table), 32):
        rec = table[pos:pos + 32]
        if rec == b"\xff" * 32:
            if table[pos:] != b"\xff" * (len(table) - pos):
                raise ValueError("Некорректный конец таблицы разделов.")
            ended = True
            break
        if rec[:2] == b"\xeb\xeb":
            if saw_md5 or not entries or rec[:16] != b"\xeb\xeb" + b"\xff" * 14:
                raise ValueError("Некорректный MD5 таблицы разделов.")
            # MD5 здесь только для совместимости с форматом ESP, не для безопасности.
            if hashlib.md5(table[:pos], usedforsecurity=False).digest() != rec[16:]:
                raise ValueError("Не совпадает MD5 таблицы разделов.")
            saw_md5 = True
            continue
        if rec[:2] != b"\xaa\x50" or saw_md5:
            raise ValueError("Некорректная запись таблицы разделов.")
        _magic, typ, subtype, offset, size, raw_label, flags = struct.unpack("<HBBII16sI", rec)
        label_bytes, separator, padding = raw_label.partition(b"\0")
        try:
            label = label_bytes.decode("utf-8")
        except UnicodeDecodeError as exc:
            raise ValueError("Некорректная метка раздела.") from exc
        if (not label or any(ord(c) < 32 or ord(c) == 127 for c in label) or
                (separator and any(padding)) or label in labels or not size or
                offset < 0x9000 or offset % BLOCK or offset + size > 0x100000000 or
                (typ == 0 and (offset % 0x10000 or size % BLOCK))):
            raise ValueError("Некорректная метка или границы раздела.")
        labels.add(label)
        entries.append((offset, size, label, typ, subtype, flags))
    if not ended or not entries:
        raise ValueError("Таблица разделов не завершена.")
    ordered = sorted(entries)
    if any(a[0] + a[1] > b[0] for a, b in zip(ordered, ordered[1:])):
        raise ValueError("Разделы пересекаются.")
    candidates = [p for p in entries if p[2].lower() in ("spiffs", "littlefs")]
    if len(candidates) != 1:
        raise ValueError("Нужен единственный раздел LittleFS с меткой spiffs или littlefs.")
    offset, size, label, typ, subtype, flags = candidates[0]
    if (typ != 1 or subtype not in (0x82, 0x83) or flags != 0 or
            offset < 0x10000 or size < BLOCK * 4 or size % BLOCK or offset + size > 0x1000000):
        raise ValueError("Неподходящий тип, флаги или границы раздела LittleFS.")
    return offset, size, label


def map_name(tab, preview=False):
    suffix = "_preview" if preview else ""
    return f"map{tab if tab else ''}{suffix}.rgb565"


def _ascii_uint(text, maximum):
    return bool(text) and text.isascii() and text.isdigit() and len(text) <= 10 and int(text) <= maximum


def _clean_text(text, max_bytes, allow_empty=False):
    return (isinstance(text, str) and (allow_empty or bool(text.strip())) and
            len(text.encode("utf-8")) <= max_bytes and
            not any(ord(c) < 32 or ord(c) == 127 or c == "|" for c in text))


def parse_tabs(data):
    """Строгий вариант формата прошивки: явный 0, уникальные ID и до 4 строк."""
    if len(data) > MAX_TABS * 96:
        raise ValueError("tabs.csv слишком велик")
    try:
        lines = data.decode("utf-8").splitlines()
    except UnicodeError as e:
        raise ValueError(f"не прочитать tabs.csv: {e}") from e
    tabs = {}
    for line in lines:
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
        if len(f) not in (7, 8):
            raise ValueError("неверный формат стартовых точек")
        ident = f[0]
        match = re.fullmatch(r"B([0-9]{3,7})", ident)
        if (not match or int(match[1]) == 0 or f"B{int(match[1]):03d}" != ident or ident in ids or
                not _ascii_uint(f[1], 4) or not _ascii_uint(f[3], 1000) or not _ascii_uint(f[4], 1000) or
                not _clean_text(f[2], 128) or not _clean_text(f[5], 96) or not _clean_text(f[6], 768, True) or
                len(line.encode("utf-8")) > 1023):
            raise ValueError("неверная или повторная стартовая точка")
        tab = 0
        if len(f) == 8:
            if not _ascii_uint(f[7], 255):
                raise ValueError("неверный ID вкладки точки")
            tab = int(f[7])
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
    read_points(Path(pkgdir) / "pois.csv", tabs)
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
        if _free_blocks(fs) < MIN_FREE_BLOCKS:
            raise ValueError("комплект не оставляет 64 КиБ свободными в разделе LittleFS")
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


def patch_image(image, size, pkgdir, selected, manifest=None):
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
    replaced = {"/gmmap/" + name for name in target_names | obsolete}
    fs, ctx = mount_existing(image, size)
    try:
        preserved = snapshot_unselected(fs, replaced)
        fs.makedirs("/gmmap", exist_ok=True)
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
                if len(fields) == 8 and fields[7] != "0":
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
        for name in sorted(obsolete):
            try:
                fs.remove("/gmmap/" + name)
            except FileNotFoundError:
                pass
        expected = {}
        # Освобождать место от старой версии только внутри RAM-копии. Backup
        # уже сохранён, исходный байтовый образ и все прочие файлы нетронуты.
        for name in sorted(target_names):
            path = "/gmmap/" + name
            try:
                fs.remove(path)
            except FileNotFoundError:
                pass
            with fs.open(path, "wb") as f:
                f.write(payload[name])
            expected[name] = manifest["files"][name]["sha256"]
        if _free_blocks(fs) < MIN_FREE_BLOCKS:
            raise ValueError("недостаточно места: после обновления нужно оставить 64 КиБ в LittleFS")
        for name, digest in expected.items():
            with fs.open("/gmmap/" + name, "rb") as f:
                if hashlib.sha256(f.read()).hexdigest() != digest:
                    raise ValueError(f"проверка после замены не прошла: {name}")
    except LittleFSError as e:
        if e.code == LittleFSError.Error.LFS_ERR_NOSPC:
            raise ValueError("недостаточно места в LittleFS; запись запрещена") from e
        raise
    finally:
        fs.unmount()
    result = bytes(ctx.buffer)
    checkfs, _ = mount_existing(result, size)
    try:
        if snapshot_unselected(checkfs, replaced) != preserved:
            raise ValueError("пользовательские файлы изменились; запись запрещена")
        for name, digest in expected.items():
            with checkfs.open("/gmmap/" + name, "rb") as f:
                if hashlib.sha256(f.read()).hexdigest() != digest:
                    raise ValueError(f"проверка нового образа не прошла: {name}")
        remaining = set(checkfs.listdir("/gmmap"))
        for name in obsolete:
            if name in remaining:
                raise ValueError(f"устаревший обзор не удалён: {name}")
    finally:
        checkfs.unmount()
    return result


def _esptool(argv, stage):
    code, err = flasher.run_esptool(argv)
    if err or code != 0:
        raise RuntimeError(f"{stage}: {err or 'esptool код ' + str(code)}")


def update_device(m, pkgdir, selected, port, baud, progress=None, backup_dir=None,
                  initial_no_reset=False):
    """Читать → backup → изменить RAM-копию → записать ФС → прочитать/сравнить."""
    validate_manifest(m, pkgdir)
    selected = set(selected)
    if not selected or not selected <= set(FILES):
        raise ValueError("выбери карту и/или точки")
    root = Path(backup_dir) if backup_dir else Path.home() / "Documents" / "GermesBackups"
    root.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryFile(dir=root):
        pass
    name = datetime.now().strftime("%Y%m%d-%H%M%S-%f")
    backup = root / ("hz-littlefs-" + name + ".bin")
    base = flasher.global_argv(m, port, baud)
    keep = base[:-2] + ["--after", "no-reset"]
    stay = ["no-reset" if arg == "default-reset" else arg for arg in keep]
    if initial_no_reset:
        keep = stay
    finish = ["no-reset" if arg == "default-reset" else arg for arg in base]
    with tempfile.TemporaryDirectory(prefix="hz-data-") as tmp:
        part, original, patched, verify = (Path(tmp) / n for n in ("partitions.bin", "original.bin", "patched.bin", "verify.bin"))
        if progress:
            progress("Проверка таблицы разделов...")
        _esptool(keep + ["read-flash", "0x8000", "0x1000", str(part)], "Чтение таблицы")
        if part.stat().st_size != 0x1000:
            raise ValueError("Таблица разделов прочитана не полностью; запись запрещена.")
        offset, size, label = read_data_partition(part)
        if (offset, size) != (m["fs_offset"], m["fs_size"]) or label.lower() != m.get("fs_label", "spiffs"):
            raise ValueError("Раздел на ПДА не совпадает с пакетом (смещение/размер/тип). Запись запрещена.")
        if progress:
            progress("Чтение пользовательских данных...")
        _esptool(stay + ["read-flash", hex(offset), hex(size), str(original)], "Чтение ФС")
        if original.stat().st_size != size:
            raise ValueError("ФС прочитана не полностью; запись запрещена")
        shutil.copyfile(original, backup)
        print(f"Резервная копия данных: {backup}")
        try:
            if progress:
                progress("Обновление файлов в копии ФС...")
            patched.write_bytes(patch_image(original.read_bytes(), size, pkgdir, selected, manifest=m))
            if progress:
                progress("Запись только раздела данных...")
            _esptool(stay + ["write-flash", hex(offset), str(patched)], "Запись ФС")
            if progress:
                progress("Повторное чтение и сравнение...")
            _esptool(finish + ["read-flash", hex(offset), hex(size), str(verify)], "Проверка ФС")
            if verify.read_bytes() != patched.read_bytes():
                raise RuntimeError("Образ после записи отличается от подготовленного")
        except Exception as e:
            raise RuntimeError(f"{e}. Резервная копия: {backup}. Не отключай ПДА до выяснения причины.") from e
    return str(backup)
