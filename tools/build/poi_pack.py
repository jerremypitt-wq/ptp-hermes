#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Конвертер одной карты или набора maps.json в файлы для /gmmap.

Запуск (из корня репозитория, каталог не важен):
  py -3.13 tools\\build\\poi_pack.py --game games/zabytye-istorii --out <каталог>
Обычно вызывается сам из build.py (ensure_gamepack) - руками не нужен.

Проверки (лимиты из docs/MAP_ORDER.md + docs/MAP.md): JPG 3:2 от 480x320 до 1280x854;
в прошивку пишется не более 960x640 (планшет 800x480 читает исходник при зуме).
типы строго из списка 5; имя <=20, комментарий <=150 символов; X 0-479, Y 0-319 для старых pois.txt;
без '|' и переводов строк; точек <=50. Координаты переводятся в тысячные доли,
ID стартовых точек: B001, B002, ... В maps.json ID берётся из номера точки
в исходном файле и должен быть уникален среди всех карт. Нужен Pillow.
"""
import argparse
import json
import os
import re
import shutil
import struct
import sys
import tempfile
from pathlib import Path

# Максимум записываемого файла карты. 960x640 - «двойной запас» под планшет:
# экран 800x480 при зуме 2x требует 1600x960 исходника, но такой RGB565
# весит 3 МБ на файл и не влезает в LittleFS вместе с историей чатов.
# Поэтому на планшете карта рисуется из 960x640 - на 800x480 это 1.2x запас,
# а на предельном зуме 3x видны уже пиксели (осознанный компромисс по памяти).
MAP_W, MAP_H = 960, 640
LEGACY_W, LEGACY_H = 480, 320
# Обзор для масштаба 1x. Раньше он был ровно 480x320 - под экран 3.5".
# На планшете 1x = 800x480 (cover), и обзор 480x320 на нём мылит: карта
# растягивается в 1.67 раза. Поэтому обзор пишем 800x480 (3:2 ровно),
# а прошивка 3.5" по-прежнему берёт из него первые 480x320 - старый путь
# остаётся рабочим без перезаливки данных.
PREVIEW_W, PREVIEW_H = 800, 480
# Таблица «диагональ -> размер обзора». Обзор - это то, что карта показывает
# при масштабе 1x, поэтому он должен совпадать с экраном: 3.5" (480x320) не
# должен тянуть 750-КБ обзор планшета - у него мало PSRAM и другая геометрия.
PANEL_PREVIEW = {
    "35": (480, 320),
    "50": (800, 480),
    "70": (800, 480),
}
# Верхняя граница источника: 3:2-размеры 1280x852 (не 854 - 1280*2/3 не целое,
# поэтому берём 1281x854 как предел и 1280x852 как «круглый» максимальный).
MAX_SOURCE_W, MAX_SOURCE_H = 1281, 854
MAX_IMAGE_BYTES = 8 * 1024 * 1024


def valid_source_size(w, h):
    """Источник: 3:2 (W кратно 3, H = 2/3 W) от 480x320 до 1281x854.

    Ограничения по площади файла: RGB565 большего размера не влезет в
    LittleFS рядом с историей чатов (см. docs/MAP.md).
    """
    return LEGACY_W <= w <= MAX_SOURCE_W and 3 * h == 2 * w


def output_size(w, h):
    if not valid_source_size(w, h):
        raise PoiError(f"карта {w}x{h}: нужен JPG 3:2 от 480×320 до 1281×854")
    if w > MAP_W:
        # Приводим к 3:2, кратному 160: 1280x854 -> 960x640.
        return MAP_W, MAP_H
    return w, h

# Порядок = GmPoiType (docs/MAP.md §1.3) и HorizonStrings::kPoiTypes.
# Милсим: КП, огневая точка, мина/растяжка, техника.
TYPES = ["Точка интереса", "КП", "Огневая точка", "Мина/растяжка", "Техника"]
MAX_POINTS = 50
MAX_NAME = 20
MAX_COMMENT = 150

LINE_RE = re.compile(r"^(\d+)\.\s*(.+?),\s*(.+?),\s*x(\d+),\s*y(\d+),\s*(.+?),\s*(.*)$")


class PoiError(Exception):
    """Ошибка конвертации с понятным текстом (показываем как есть)."""


def to_promille(px, vmax):
    return round(px * 1000 / vmax)


def parse_pois_txt(path, coord_w=LEGACY_W, coord_h=LEGACY_H, stable_ids=False):
    """Разобрать точки. В многокарточном пакете номер строки — постоянный ID."""
    try:
        if os.path.getsize(path) > 64 * 1024:
            raise PoiError(f"файл точек {path} слишком большой")
        with open(path, encoding="utf-8") as f:
            text = f.read()
    except (OSError, UnicodeError) as e:
        raise PoiError(f"не прочитать {path}: {e}") from e
    pois = []
    for ln, raw in enumerate(text.splitlines(), 1):
        line = raw.strip().strip("\ufeff")
        if not line:
            continue
        m = LINE_RE.match(line)
        if not m:
            raise PoiError(f"строка {ln}: не понял формат (нужно 'N. Тип, Название, xNNN, yNNN, "
                           f"Отправитель, Комментарий'): {line[:60]}")
        number, typ, name, xs, ys, sender, comment = (g.strip() for g in m.groups())
        if stable_ids and (len(number) > 7 or int(number) == 0):
            raise PoiError(f"строка {ln}: номер точки должен быть от 1 до 9999999")
        if len(xs) > 10 or len(ys) > 10:
            raise PoiError(f"строка {ln}: координаты слишком большие")
        x, y = int(xs), int(ys)
        if typ not in TYPES:
            raise PoiError(f"строка {ln}: тип '{typ}' - нет в списке пяти "
                           f"({', '.join(TYPES)})")
        if len(name) == 0 or len(name) > MAX_NAME:
            raise PoiError(f"строка {ln}: имя '{name}' - нужно 1-{MAX_NAME} символов")
        if not 0 <= x <= coord_w - 1:
            raise PoiError(f"строка {ln}: X={x} - нужно 0-{coord_w - 1}")
        if not 0 <= y <= coord_h - 1:
            raise PoiError(f"строка {ln}: Y={y} - нужно 0-{coord_h - 1}")
        if not sender or len(sender.encode("utf-8")) > 96:
            raise PoiError(f"строка {ln}: отправитель пустой или длиннее 96 байт UTF-8")
        if len(comment) > MAX_COMMENT:
            raise PoiError(f"строка {ln}: комментарий {len(comment)} символов - нужно до "
                           f"{MAX_COMMENT}")
        for field, fname in ((name, "имени"), (sender, "отправителе"), (comment, "комментарии")):
            if any(ord(c) < 32 or ord(c) == 127 or c == "|" for c in field):
                raise PoiError(f"строка {ln}: управляющие символы и '|' запрещены в {fname}")
        p = {"type": TYPES.index(typ), "name": name,
             "x": to_promille(x, coord_w - 1), "y": to_promille(y, coord_h - 1),
             "sender": sender, "comment": comment}
        if stable_ids:
            p["id"] = f"B{int(number):03d}"
        pois.append(p)
    if len(pois) > MAX_POINTS:
        raise PoiError(f"точек {len(pois)} - лимит {MAX_POINTS}")
    return pois


def convert_map(src, dst, preview=None, preview_size=None):
    """JPG 3:2 -> RGB565 LE (не более 960x640) и обзор под экран (3:2).

    preview_size по умолчанию PREVIEW_W/H (800x480, планшет); для 3.5"
    передаётся (480, 320) - см. PANEL_PREVIEW.
    """
    prev_w, prev_h = preview_size or (PREVIEW_W, PREVIEW_H)
    try:
        from PIL import Image  # noqa: E402 - тяжёлая зависимость, только здесь
    except ImportError:
        raise PoiError("нет Pillow (pip install pillow) - нечем перекодировать карту")
    try:
        file_size = os.path.getsize(src)
    except OSError as e:
        raise PoiError(f"не открыть карту {src}: {e}") from e
    if file_size > MAX_IMAGE_BYTES:
        raise PoiError("JPG слишком большой (максимум 8 МБ)")
    try:
        with Image.open(src) as source:
            if source.format != "JPEG":
                raise PoiError("нужен файл JPG")
            target = output_size(*source.size)  # ДО декодирования (защита от больших карт)
            im = source.convert("RGB")
    except (OSError, ValueError, Image.DecompressionBombError) as e:
        raise PoiError(f"не открыть карту {src}: {e}") from e
    def write_rgb565(image, path):
        width, height = image.size
        px = image.load()
        out = bytearray(width * height * 2)
        for y in range(height):
            for x in range(width):
                r, g, b = px[x, y]
                struct.pack_into("<H", out, (y * width + x) * 2,
                                 ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3))
        with open(path, "wb") as f:
            f.write(out)
        return len(out)

    if preview is not None:
        write_rgb565(im.resize((prev_w, prev_h), Image.Resampling.LANCZOS), preview)
    if im.size != target:
        im = im.resize(target, Image.Resampling.LANCZOS)
    return write_rgb565(im, dst)


def write_csv(pois, dst):
    with open(dst, "w", encoding="utf-8", newline="\n") as f:
        for i, p in enumerate(pois, 1):
            ident = p.get("id", f"B{i:03d}")
            row = "%s|%d|%s|%d|%d|%s|%s" % (
                ident, p["type"], p["name"], p["x"], p["y"], p["sender"], p["comment"])
            if p.get("tab", 0) or p.get("vertices"):
                row += f"|{p.get('tab', 0)}"
            if p.get("vertices"):
                row += "|A1:" + ";".join(f"{x},{y}" for x,y in p["vertices"][1:])
            f.write(row + "\n")


def _source_path(root, relative):
    if not isinstance(relative, str) or not relative or "\x00" in relative:
        raise PoiError("неверный путь в maps.json")
    root = Path(root).resolve()
    path = (root / relative).resolve()
    if not path.is_relative_to(root) or not path.is_file():
        raise PoiError(f"файл вне исходной папки или отсутствует: {relative}")
    return str(path)


def _coordinates(spec, image):
    if spec == "map":
        from PIL import Image
        try:
            with Image.open(image) as im:
                coords = im.size
        except OSError as e:
            raise PoiError(f"не прочитать размеры JPG: {e}") from e
    else:
        match = re.fullmatch(r"(\d{1,5})x(\d{1,5})", spec) if isinstance(spec, str) else None
        if not match:
            raise PoiError("координаты: укажи map или WxH (например, 624x416)")
        coords = tuple(map(int, match.groups()))
    if not valid_source_size(*coords):
        raise PoiError("координаты: нужны размеры 3:2 от 480×320 до 1281×854")
    return coords


def _filename(tab, preview=False):
    return f"map{tab if tab else ''}{'_preview' if preview else ''}.rgb565"


def _read_map_set(source):
    manifest = Path(source) / "maps.json"
    try:
        if manifest.stat().st_size > 64 * 1024:
            raise PoiError("maps.json слишком велик")
        spec = json.loads(manifest.read_text(encoding="utf-8"))
    except (OSError, UnicodeError, json.JSONDecodeError) as e:
        raise PoiError(f"не прочитать maps.json: {e}") from e
    if (not isinstance(spec, dict) or set(spec) - {"version", "tabs"} or spec.get("version", 1) != 1 or
            not isinstance(spec.get("tabs"), list) or not 1 <= len(spec["tabs"]) <= 4):
        raise PoiError("maps.json: нужна версия 1 и список из 1–4 вкладок")
    tabs, ids = [], set()
    for item in spec["tabs"]:
        if not isinstance(item, dict) or set(item) - {"id", "name", "map", "points", "coordinates", "preview"}:
            raise PoiError("maps.json: неверные поля вкладки")
        tab, name = item.get("id"), item.get("name")
        if type(tab) is not int or not 0 <= tab <= 255 or tab in ids:
            raise PoiError("maps.json: ID должны быть уникальными целыми числами 0–255")
        if (not isinstance(name, str) or not name.strip() or len(name.encode("utf-8")) > 64 or
                any(ord(c) < 32 or ord(c) == 127 or c == "|" for c in name)):
            raise PoiError("maps.json: название вкладки пустое, длиннее 64 байт или содержит управляющие символы")
        if type(item.get("preview", False)) is not bool:
            raise PoiError("maps.json: preview должен быть true или false")
        entry = dict(item)
        entry["map"] = _source_path(source, item.get("map"))
        if item.get("points") is not None:
            entry["points"] = _source_path(source, item["points"])
        ids.add(tab)
        tabs.append(entry)
    if 0 not in ids:
        raise PoiError("maps.json: необходима карта с ID 0")
    return sorted(tabs, key=lambda item: item["id"] != 0)


def _convert_set(source, out, default_coords, panel, no_preview):
    tabs = _read_map_set(source)
    rows, point_ids = [], set()
    for tab in tabs:
        tab_id = tab["id"]
        coords = _coordinates(tab.get("coordinates", default_coords), tab["map"])
        if tab.get("points"):
            points = parse_pois_txt(tab["points"], *coords, stable_ids=True)
            for point in points:
                if point["id"] in point_ids:
                    raise PoiError(f"номер точки {point['id']} повторён на разных вкладках")
                point_ids.add(point["id"])
                point["tab"] = tab_id
            rows.extend(points)
        if len(rows) > MAX_POINTS:
            raise PoiError("стартовых точек на всех вкладках больше 50")
        preview = os.path.join(out, _filename(tab_id, True)) if tab.get("preview", False) and not no_preview else None
        convert_map(tab["map"], os.path.join(out, _filename(tab_id)), preview, PANEL_PREVIEW[panel])
    with open(os.path.join(out, "tabs.csv"), "w", encoding="utf-8", newline="\n") as f:
        for tab in tabs:
            f.write(f"{tab['id']}|{tab['name']}\n")
    write_csv(rows, os.path.join(out, "pois.csv"))
    return tabs, len(rows)


def _install_results(stage, out, tabs):
    """Обновить только сгенерированные файлы; чужие файлы не удалять."""
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    names = {p.name for p in Path(stage).iterdir() if p.is_file()}
    for tab in tabs:
        preview = _filename(tab["id"], True)
        if preview not in names:
            (out / preview).unlink(missing_ok=True)
    if "tabs.csv" not in names:
        (out / "tabs.csv").unlink(missing_ok=True)
    for name in sorted(names):
        shutil.copyfile(Path(stage) / name, out / name)


def main(argv=None):
    ap = argparse.ArgumentParser(description="Конвертер карт и стартовых точек.")
    ap.add_argument("--source", "--game", dest="source", required=True,
                    help="папка с map.jpg + pois.txt или с maps.json")
    ap.add_argument("--out", required=True, help="каталог готовых файлов для /gmmap")
    ap.add_argument("--poi-coordinates", default="480x320",
                    help="координаты точек: 480x320, map (как JPG) или WxH 3:2")
    ap.add_argument("--panel", choices=sorted(PANEL_PREVIEW), default="70",
                    help='размер обзора: 35 (480x320), 50/70 (800x480)')
    ap.add_argument("--no-preview", action="store_true", help="не создавать обзоры карт, чтобы сэкономить место")
    args = ap.parse_args(argv)
    try:
        with tempfile.TemporaryDirectory(prefix="gm-map-pack-") as stage:
            if (Path(args.source) / "maps.json").is_file():
                tabs, npoints = _convert_set(args.source, stage, args.poi_coordinates, args.panel, args.no_preview)
            else:
                image = _source_path(args.source, "map.jpg")
                coords = _coordinates(args.poi_coordinates, image)
                pois = parse_pois_txt(_source_path(args.source, "pois.txt"), *coords)
                preview = None if args.no_preview else os.path.join(stage, "map_preview.rgb565")
                convert_map(image, os.path.join(stage, "map.rgb565"), preview, PANEL_PREVIEW[args.panel])
                write_csv(pois, os.path.join(stage, "pois.csv"))
                tabs, npoints = [{"id": 0}], len(pois)
            _install_results(stage, args.out, tabs)
    except (PoiError, OSError) as e:
        print(f"ОШИБКА: {e}")
        return 1
    print(f"Готово: карт {len(tabs)}, стартовых точек {npoints} -> {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
