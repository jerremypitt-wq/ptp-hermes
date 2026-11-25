#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""ZIP-пакет прошивки или данных: распаковка во временный каталог и проверка.

Общее для GUI (flasher_gui.py) и скриптов. Манифест лежит либо в корне ZIP,
либо в одной вложенной папке (так делает make_package.py --zip).
"""
import json
import os
import stat
import sys
import tempfile
import zipfile
from pathlib import PurePosixPath, PureWindowsPath

_HERE = os.path.dirname(os.path.abspath(__file__))
if _HERE not in sys.path:
    sys.path.insert(0, _HERE)

import flasher  # noqa: E402  (ядро: MANIFEST, load_manifest)
import data_update  # noqa: E402


def _unsafe_windows_part(part):
    # zipfile на Windows заменяет эти символы и отбрасывает хвостовые точки.
    # Без отказа до распаковки два разных имени могут попасть в один файл,
    # а имена устройств (CON, NUL и т.д.) вовсе не являются файлами.
    if (part.endswith((".", " ")) or any(ord(c) < 32 or ord(c) == 127 or c in '<>:"|?*' for c in part)):
        return True
    stem = part.split(".", 1)[0].upper()
    return stem in {"CON", "PRN", "AUX", "NUL"} or (
        len(stem) == 4 and stem[:3] in {"COM", "LPT"} and stem[3] in "123456789¹²³")


def safe_extract(zf, dest):
    """Проверить пути и размер ДО распаковки и проверки CRC."""
    base = os.path.abspath(dest)
    members = zf.infolist()
    if len(members) > 512 or sum(m.file_size for m in members) > 64 * 1024 * 1024:
        raise ValueError("ZIP слишком большой")
    seen = set()
    for m in members:
        name = m.filename
        posix, windows = PurePosixPath(name), PureWindowsPath(name)
        target = os.path.abspath(os.path.join(base, name))
        key = "/".join(posix.parts).casefold()  # коллизии опасны и на Windows
        mode = (m.external_attr >> 16) & 0xFFFF
        if (not name or m.orig_filename != name or "\\" in name or posix.is_absolute() or
                windows.is_absolute() or windows.drive or ".." in posix.parts or
                any(_unsafe_windows_part(part) for part in posix.parts) or
                stat.S_ISLNK(mode) or not key or key in seen or
                m.file_size > 32 * 1024 * 1024 or
                (target != base and not target.startswith(base + os.sep))):
            raise ValueError(f"опасный путь, повторный или слишком большой файл в ZIP: {name}")
        seen.add(key)
    # extractall проверяет CRC каждого файла; testzip ДО проверки размеров
    # позволял развернуть zip-бомбу уже на этапе «предварительной проверки».
    zf.extractall(dest)


def find_pkgdir(root):
    """Найти каталог с flash.json/data.json: корень либо одна вложенная папка."""
    if any(os.path.isfile(os.path.join(root, name)) for name in (flasher.MANIFEST, "data.json")):
        return root, None
    try:
        names = sorted(os.listdir(root))
    except OSError as e:
        return None, f"не читается временный каталог: {e}"
    subs = [
        d for d in names
        if os.path.isdir(os.path.join(root, d))
        and any(os.path.isfile(os.path.join(root, d, name)) for name in (flasher.MANIFEST, "data.json"))
    ]
    if len(subs) == 1:
        return os.path.join(root, subs[0]), None
    if not subs:
        return None, "в ZIP нет flash.json или data.json (ни в корне, ни во вложенной папке)"
    return None, "в ZIP несколько пакетов: " + ", ".join(subs)


class ZipPackage:
    """Распакованый и проверенный ZIP-пакет.

    Держи объект живым, пока нужен pkgdir (временный каталог удаляется
    в close()). Использование: ZipPackage(path) -> .ok / .error / .summary().
    """

    def __init__(self, zippath):
        self.zippath = os.path.abspath(zippath)
        self.tmp = None
        self.pkgdir = None
        self.manifest = None
        self.error = None
        try:
            if not os.path.isfile(self.zippath):
                raise ValueError(f"файл не найден: {zippath}")
            self.tmp = tempfile.TemporaryDirectory(prefix="hzflash-")
            with zipfile.ZipFile(self.zippath) as zf:
                safe_extract(zf, self.tmp.name)  # размеры и пути проверяются до чтения файлов
            pkgdir, err = find_pkgdir(self.tmp.name)
            if err:
                raise ValueError(err)
            if os.path.isfile(os.path.join(pkgdir, "data.json")):
                if os.path.isfile(os.path.join(pkgdir, flasher.MANIFEST)):
                    raise ValueError("ZIP содержит два типа пакета одновременно")
                with open(os.path.join(pkgdir, "data.json"), encoding="utf-8") as f:
                    m = data_update.validate_manifest(json.load(f), pkgdir)
            else:
                m, err = flasher.load_manifest(pkgdir)
                if err:
                    raise ValueError(err)
            self.pkgdir = pkgdir
            self.manifest = m
        except zipfile.BadZipFile:
            self.error = "это не ZIP-файл (или файл повреждён)"
        except ValueError as e:
            self.error = str(e)
        except Exception as e:  # noqa: BLE001 - любой сюрприз распаковки в текст
            self.error = f"неожиданная ошибка: {e}"
        if self.error:
            self.close()

    @property
    def ok(self):
        return self.error is None

    def summary(self):
        m = self.manifest
        if m.get("kind") == "map-data":
            if "tabs.csv" in m["files"]:
                tabs = data_update.read_tabs(os.path.join(self.pkgdir, "tabs.csv"))
                description = ", ".join(f"{ident}: {name}" for ident, name in tabs.items())
                maps = f"Карты ({len(tabs)}): {description}. Требуется прошивка 2.5.0+."
            else:
                maps = "Одна карта (ID 0)."
            return (f"Данные: {m.get('name', '?')}. {maps} "
                    "Выбери, что обновить: стартовые точки заменяются целиком; прошивка не меняется. "
                    f"Раздел: {m['fs_offset']:#x}, {m['fs_size']} Б")
        panel = flasher.panel_label(m)
        lines = [
            f"Пакет: {m.get('name', '?')}  (из {os.path.basename(self.zippath)})",
            f"Прошивка: v{m.get('fw_version', '?')}",
            f"Плата: {panel}",
            f"Чип: {m.get('chip', '?')}, "
            f"flash {m.get('flash_mode', '?')}/{m.get('flash_freq', '?')}/"
            f"{m.get('flash_size', '?')}, скорость {m.get('baud', '?')}",
        ]
        total = 0
        for p in m["parts"]:
            sz = os.path.getsize(p["file"])
            total += sz
            tag = " [FS]" if p["tag"] == "fs" else ""
            lines.append(f"  {p['offset']:#08x}  {os.path.basename(p['file'])} ({sz} Б){tag}")
        lines.append(f"Всего к записи: {total} Б")
        return "\n".join(lines)

    def close(self):
        try:
            if self.tmp is not None:
                self.tmp.cleanup()
        except Exception:
            pass
        self.tmp = None
        self.pkgdir = None
        self.manifest = None

    def __enter__(self):
        return self

    def __exit__(self, *args):
        self.close()
