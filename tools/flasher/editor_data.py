#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Проект настольного редактора и безопасная отправка стартовых точек на ПДА.

Формат .hzmap — ZIP с JPG и JSON. Версия 1 — одна карта, версия 2 —
старый набор карт Hermes, версия 3 — набор с геопривязками, версия 4 — с собственными типами точек.
Импортируются также старые многокарточные проекты Horizon версии 2.
Координаты точек хранятся в пикселях исходного JPG и переводятся на ПДА в тысячные доли.
"""
import hashlib
import io
import json
import math
import os
import sys
import tempfile
import zipfile
from pathlib import Path

import data_update
import flasher
from device_transport import EspToolTransport

# В PyInstaller poi_pack включается через --paths ../build. В исходниках
# каталог build лежит рядом с flasher и добавляется один раз перед импортом.
try:
    import poi_pack
except ImportError:
    # Не затенять flasher/package.py одноимённым build/package.py.
    sys.path.append(str(Path(__file__).resolve().parents[1] / "build"))
    import poi_pack

MAX_IMAGE_BYTES = poi_pack.MAX_IMAGE_BYTES
MAX_PROJECT_BYTES = 1024 * 1024
PROJECT_VERSION = 1
COLORS = ("#e8c33a", "#3fa34d", "#c0392b", "#8e44ad", "#2e86de")


def validate_image(data):
    from PIL import Image
    if not isinstance(data, bytes) or not 0 < len(data) <= MAX_IMAGE_BYTES:
        raise ValueError("файл карты пустой или слишком большой (максимум 8 МБ)")
    try:
        with Image.open(io.BytesIO(data)) as image:
            if image.format != "JPEG" or not poi_pack.valid_source_size(*image.size):
                raise ValueError("нужен JPG с соотношением 3:2, от 480×320 до 1281×854")
            size = image.size
            image.load()
    except (OSError, SyntaxError, Image.DecompressionBombError) as e:
        raise ValueError(f"JPG повреждён: {e}") from e
    return size


def validate_point(point, width, height):
    if not isinstance(point, dict) or set(point) - {"radius_m"} != {"x", "y", "type", "name", "sender", "comment"}:
        raise ValueError("неверный формат точки")
    if "radius_m" in point and (type(point["radius_m"]) is not int or not 1 <= point["radius_m"] <= 65535):
        raise ValueError("Радиус зоны должен быть от 1 до 65535 м")
    x, y, typ = point["x"], point["y"], point["type"]
    if any(isinstance(v, bool) or not isinstance(v, int) for v in (x, y, typ)):
        raise ValueError("координаты и тип точки должны быть целыми числами")
    if not (0 <= x < width and 0 <= y < height and 0 <= typ < len(poi_pack.TYPES)):
        raise ValueError("точка выходит за границу карты или тип неизвестен")
    for key, limit, optional in (("name", 20, False), ("sender", 40, False), ("comment", 150, True)):
        text = point[key]
        if not isinstance(text, str) or len(text) > limit or (not optional and not text.strip()):
            raise ValueError(f"поле «{key}»: нужно 1–{limit} символов" if not optional else
                             f"поле «{key}»: максимум {limit} символов")
        if any(ord(ch) < 32 or ord(ch) == 127 or ch == "|" for ch in text):
            raise ValueError(f"поле «{key}»: нельзя использовать | и управляющие символы")
        if key == "sender" and len(text.encode("utf-8")) > 96:
            raise ValueError("автор не должен превышать 96 байт UTF-8 для ПДА")
    return point


class MapProject:
    def __init__(self, image, points=None):
        self.width, self.height = validate_image(image)
        self.image = image
        if points is not None and not isinstance(points, list):
            raise ValueError("неверный список точек")
        self.points = [validate_point(p, self.width, self.height).copy() for p in (points or [])]
        if len(self.points) > poi_pack.MAX_POINTS:
            raise ValueError("не больше 50 стартовых точек")

    @classmethod
    def from_jpg(cls, path):
        """JPG + старый pois.txt рядом (если есть): сохранить прежние B001…"""
        path = Path(path)
        if path.stat().st_size > MAX_IMAGE_BYTES:
            raise ValueError("JPG слишком большой (максимум 8 МБ)")
        image = path.read_bytes()
        width, height = validate_image(image)
        source = path.with_name("pois.txt")
        points = []
        if source.is_file():
            try:
                rows = poi_pack.parse_pois_txt(str(source))  # старые координаты 480×320
            except poi_pack.PoiError as e:
                raise ValueError(f"рядом с картой найден pois.txt, но он не читается: {e}") from e
            for p in rows:
                points.append({"x": round(p["x"] * (width - 1) / 1000),
                               "y": round(p["y"] * (height - 1) / 1000),
                               "type": p["type"], "name": p["name"],
                               "sender": p["sender"], "comment": p["comment"]})
        return cls(image, points)

    def snapshot(self):
        return MapProject(self.image, self.points)

    def add(self, point):
        if len(self.points) >= poi_pack.MAX_POINTS:
            raise ValueError("лимит — 50 стартовых точек")
        self.points.append(validate_point(point.copy(), self.width, self.height).copy())

    def replace(self, index, point):
        self.points[index] = validate_point(point.copy(), self.width, self.height).copy()

    def save(self, path):
        """Атомарно сохранить самодостаточный проект (JPG внутри ZIP)."""
        target = Path(path)
        target.parent.mkdir(parents=True, exist_ok=True)
        fd, tmp = tempfile.mkstemp(prefix=".hzmap-", suffix=".tmp", dir=target.parent)
        os.close(fd)
        try:
            with zipfile.ZipFile(tmp, "w", compression=zipfile.ZIP_DEFLATED) as zf:
                zf.writestr("map.jpg", self.image)
                zf.writestr("points.json", json.dumps({"format": PROJECT_VERSION,
                                                       "points": self.points}, ensure_ascii=False))
            os.replace(tmp, target)
        finally:
            if os.path.exists(tmp):
                os.unlink(tmp)

    @classmethod
    def load(cls, path):
        try:
            with zipfile.ZipFile(path) as zf:
                if len(zf.namelist()) != 2 or set(zf.namelist()) != {"map.jpg", "points.json"}:
                    raise ValueError("проект должен содержать только map.jpg и points.json")
                if zf.getinfo("map.jpg").file_size > MAX_IMAGE_BYTES or zf.getinfo("points.json").file_size > MAX_PROJECT_BYTES:
                    raise ValueError("проект слишком большой")
                image = zf.read("map.jpg")
                raw = json.loads(zf.read("points.json").decode("utf-8"))
            if not isinstance(raw, dict) or raw.get("format") != PROJECT_VERSION or not isinstance(raw.get("points"), list):
                raise ValueError("неверная версия или структура проекта")
            return cls(image, raw["points"])
        except (OSError, zipfile.BadZipFile, UnicodeError, json.JSONDecodeError) as e:
            raise ValueError(f"проект повреждён: {e}") from e


def validate_anchors(anchors, width, height):
    """Validate desktop-only WGS84 control points; these are never uploaded."""
    if not isinstance(anchors, list) or len(anchors) > 20:
        raise ValueError("не больше 20 геопривязок на одну карту")
    result, pixels, coordinates = [], set(), set()
    for anchor in anchors:
        if not isinstance(anchor, dict) or set(anchor) != {"name", "x", "y", "lat", "lon"}:
            raise ValueError("неверный формат геопривязки")
        name, x, y = anchor["name"], anchor["x"], anchor["y"]
        lat, lon = anchor["lat"], anchor["lon"]
        if (not isinstance(name, str) or not name.strip() or len(name) > 30 or
                any(ord(ch) < 32 or ord(ch) == 127 or ch == "|" for ch in name)):
            raise ValueError("имя геопривязки: 1–30 символов без | и управляющих символов")
        if type(x) is not int or type(y) is not int or not (0 <= x < width and 0 <= y < height):
            raise ValueError("пиксели геопривязки должны находиться внутри JPG")
        if (type(lat) not in (int, float) or type(lon) not in (int, float) or
                not math.isfinite(lat) or not math.isfinite(lon) or
                not -90 <= lat <= 90 or not -180 <= lon <= 180):
            raise ValueError("широта должна быть −90…90, долгота −180…180")
        if (x, y) in pixels or (lat, lon) in coordinates:
            raise ValueError("геопривязки не могут совпадать по пикселям или координатам")
        pixels.add((x, y))
        coordinates.add((lat, lon))
        result.append({"name": name.strip(), "x": x, "y": y, "lat": float(lat), "lon": float(lon)})
    return result


class MapTab:
    """Одна карта в наборе; point_ids параллелен списку точек проекта."""

    def __init__(self, tab_id, name, project, point_ids, preview=False, anchors=None, width_m=0):
        self.id = tab_id
        self.name = name
        self.project = project
        self.point_ids = list(point_ids)
        self.preview = preview
        self.anchors = list(anchors or [])
        self.width_m = width_m


class MapSetProject:
    """Редактируемый набор. Удалённые номера точек и вкладок не выдаются вновь."""

    FORMAT = 3
    MAX_POINT_ID = 9_999_999

    def __init__(self, project, name="Карта", preview=False, panel="70"):
        if not isinstance(project, MapProject):
            raise ValueError("сначала открой карту")
        self.tabs = [MapTab(0, name, project.snapshot(), range(1, len(project.points) + 1), preview)]
        self.types = list(poi_pack.TYPES)
        self.used_tab_ids = {0}
        self.next_point_id = len(project.points) + 1
        self.panel = panel
        self.validate()

    @staticmethod
    def _valid_name(name):
        return (isinstance(name, str) and bool(name.strip()) and len(name.encode("utf-8")) <= 64 and
                not any(ord(c) < 32 or ord(c) == 127 or c == "|" for c in name))

    def replace_types(self, names):
        data_update.validate_types(names)
        for tab in self.tabs:
            for point in tab.project.points:
                if names[point["type"]] is None:
                    raise ValueError(f"Тип используется на карте «{tab.name}»")
        self.types = names.copy()

    def validate(self):
        data_update.validate_types(self.types)
        if (not 1 <= len(self.tabs) <= data_update.MAX_TABS or not isinstance(self.panel, str) or
                self.panel not in poi_pack.PANEL_PREVIEW):
            raise ValueError("нужно от 1 до 4 карт и известный размер панели")
        if (not isinstance(self.used_tab_ids, set) or
                any(type(i) is not int or not 0 <= i <= 255 for i in self.used_tab_ids) or
                0 not in self.used_tab_ids):
            raise ValueError("неверный список занятых ID карт")
        tab_ids, point_ids = set(), set()
        for tab in self.tabs:
            if (not isinstance(tab, MapTab) or type(tab.id) is not int or not 0 <= tab.id <= 255 or
                    tab.id in tab_ids or tab.id not in self.used_tab_ids or not self._valid_name(tab.name) or
                    type(tab.preview) is not bool or not isinstance(tab.project, MapProject) or
                    len(tab.point_ids) != len(tab.project.points)):
                raise ValueError("неверная вкладка или повтор ID карты")
            if type(tab.width_m) is not int or not 0 <= tab.width_m <= 1000000:
                raise ValueError("Некорректная ширина карты на местности")
            tab.anchors = validate_anchors(tab.anchors, tab.project.width, tab.project.height)
            width, height = validate_image(tab.project.image)
            if (width, height) != (tab.project.width, tab.project.height):
                raise ValueError("размер изображения проекта изменился")
            for point, number in zip(tab.project.points, tab.point_ids):
                validate_point(point, width, height)
                if "radius_m" in point and not tab.width_m:
                    raise ValueError("Для зоны необходим масштаб карты")
                if self.types[point["type"]] is None:
                    raise ValueError("Тип точки удалён")
                if type(number) is not int or not 1 <= number <= self.MAX_POINT_ID or number in point_ids:
                    raise ValueError("неверный или повторный ID стартовой точки")
                point_ids.add(number)
            tab_ids.add(tab.id)
        if 0 not in tab_ids or len(point_ids) > poi_pack.MAX_POINTS:
            raise ValueError("нужна карта ID 0 и не больше 50 стартовых точек на всех картах")
        if (type(self.next_point_id) is not int or not 1 <= self.next_point_id <= self.MAX_POINT_ID + 1 or
                (point_ids and self.next_point_id <= max(point_ids))):
            raise ValueError("счётчик ID стартовых точек неверен")
        return self

    def tab(self, tab_id):
        for tab in self.tabs:
            if tab.id == tab_id:
                return tab
        raise ValueError(f"карта ID {tab_id} отсутствует")

    def point_count(self):
        return sum(len(tab.project.points) for tab in self.tabs)

    def add_tab(self, tab_id, name, project, preview=False):
        if (type(tab_id) is not int or not 1 <= tab_id <= 255 or tab_id in self.used_tab_ids or
                len(self.tabs) >= data_update.MAX_TABS):
            raise ValueError("ID карты должен быть новым числом 1–255; максимум четыре карты")
        if not self._valid_name(name) or not isinstance(project, MapProject) or type(preview) is not bool:
            raise ValueError("неверное название или изображение карты")
        if any(self.types[p["type"]] is None for p in project.points):
            raise ValueError("Вкладка использует удалённый тип")
        count = len(project.points)
        if self.point_count() + count > poi_pack.MAX_POINTS:
            raise ValueError("не больше 50 стартовых точек на всех картах")
        if count and self.next_point_id + count - 1 > self.MAX_POINT_ID:
            raise ValueError("закончились ID стартовых точек")
        layer = MapTab(tab_id, name, project.snapshot(), range(self.next_point_id, self.next_point_id + count), preview)
        self.next_point_id += count
        self.tabs.append(layer)
        self.used_tab_ids.add(tab_id)
        return layer

    def rename_tab(self, tab_id, name):
        if not self._valid_name(name):
            raise ValueError("название карты: 1–64 байта UTF-8, без | и управляющих символов")
        self.tab(tab_id).name = name

    def remove_tab(self, tab_id):
        if tab_id == 0:
            raise ValueError("карту ID 0 удалять нельзя")
        self.tabs.remove(self.tab(tab_id))
        # used_tab_ids и next_point_id намеренно не уменьшаются: на ПДА
        # могут оставаться старые точки и могилы с этими ID.

    def set_next_point_id(self, number):
        if type(number) is not int or not self.next_point_id <= number <= self.MAX_POINT_ID:
            raise ValueError("следующий ID можно только увеличить (до 9999999)")
        self.next_point_id = number

    def add_point(self, tab_id, point):
        if self.point_count() >= poi_pack.MAX_POINTS:
            raise ValueError("лимит — 50 стартовых точек на всех картах")
        if self.next_point_id > self.MAX_POINT_ID:
            raise ValueError("закончились ID стартовых точек")
        tab = self.tab(tab_id)
        checked = validate_point(point, tab.project.width, tab.project.height)
        if "radius_m" in checked and not tab.width_m:
            raise ValueError("Для зоны необходим масштаб карты")
        if self.types[checked["type"]] is None:
            raise ValueError("Тип точки удалён")
        tab.project.add(point)
        tab.point_ids.append(self.next_point_id)
        self.next_point_id += 1

    def remove_point(self, tab_id, index):
        tab = self.tab(tab_id)
        del tab.project.points[index]
        del tab.point_ids[index]

    def snapshot(self):
        self.validate()
        out = object.__new__(MapSetProject)
        out.tabs = [MapTab(t.id, t.name, t.project.snapshot(), t.point_ids, t.preview, t.anchors, t.width_m) for t in self.tabs]
        out.types = self.types.copy()
        out.used_tab_ids = set(self.used_tab_ids)
        out.next_point_id = self.next_point_id
        out.panel = self.panel
        return out

    def save(self, path):
        self.validate()
        tab_data = []
        for tab in self.tabs:
            points = [{"id": number, **point} for number, point in zip(tab.point_ids, tab.project.points)]
            tab_data.append({"id": tab.id, "name": tab.name, "preview": tab.preview, "points": points,
                             "anchors": tab.anchors})
        raw = {"format": self.FORMAT, "panel": self.panel, "next_point_id": self.next_point_id,
               "used_tab_ids": sorted(self.used_tab_ids), "tabs": tab_data}
        if self.types != poi_pack.TYPES:
            raw.update(format=4, types=self.types)
        if any(tab.width_m for tab in self.tabs):
            raw.update(format=5, types=self.types)
            for item, tab in zip(tab_data, self.tabs):
                item["width_m"] = tab.width_m
        body = json.dumps(raw, ensure_ascii=False).encode("utf-8")
        if len(body) > MAX_PROJECT_BYTES:
            raise ValueError("проект слишком большой")
        target = Path(path)
        target.parent.mkdir(parents=True, exist_ok=True)
        fd, tmp = tempfile.mkstemp(prefix=".hzmap-", suffix=".tmp", dir=target.parent)
        os.close(fd)
        try:
            with zipfile.ZipFile(tmp, "w", compression=zipfile.ZIP_DEFLATED) as zf:
                zf.writestr("project.json", body)
                for tab in self.tabs:
                    zf.writestr(f"maps/{tab.id}.jpg", tab.project.image)
            os.replace(tmp, target)
        finally:
            if os.path.exists(tmp):
                os.unlink(tmp)

    @classmethod
    def load(cls, path):
        """Load old single-map, Hermes v2/v3 and Horizon legacy v2 archives."""
        try:
            with zipfile.ZipFile(path) as zf:
                names = zf.namelist()
                if len(names) != len(set(names)):
                    raise ValueError("повторные файлы в проекте")
                if set(names) == {"map.jpg", "points.json"}:
                    return cls(MapProject.load(path), preview=True)
                if ("project.json" not in names or len(names) > data_update.MAX_TABS + 1 or
                        zf.getinfo("project.json").file_size > MAX_PROJECT_BYTES):
                    raise ValueError("неверный состав или размер проекта")
                raw = json.loads(zf.read("project.json").decode("utf-8"))
                if not isinstance(raw, dict) or type(raw.get("format")) is not int or raw["format"] not in (2, cls.FORMAT, 4, 5):
                    raise ValueError("неизвестная версия проекта")

                # Horizon's legacy format 2 uses map<ID>.jpg and does not
                # carry Hermes' stable point IDs, preview flags or used-ID set.
                horizon_keys = ({"format", "tabs"}, {"format", "tabs", "next_id"})
                is_horizon = (raw["format"] == 2 and set(raw) in horizon_keys and
                              all(isinstance(item, dict) and
                                  set(item) in ({"id", "name", "points"}, {"id", "name", "points", "anchors"})
                                  for item in raw.get("tabs", [])))
                if is_horizon:
                    if not isinstance(raw["tabs"], list) or not 1 <= len(raw["tabs"]) <= data_update.MAX_TABS:
                        raise ValueError("неверный список вкладок Horizon")
                    tabs, expected, anchors, used_ids = [], {"project.json"}, {}, set()
                    next_point_id = 1
                    seen_tabs = set()
                    for item in raw["tabs"]:
                        tab_id = item["id"]
                        if type(tab_id) is not int or not 0 <= tab_id <= 255 or tab_id in seen_tabs:
                            raise ValueError("неверный или повторный ID вкладки Horizon")
                        seen_tabs.add(tab_id)
                        image_name = f"map{tab_id}.jpg"
                        if image_name not in names or zf.getinfo(image_name).file_size > MAX_IMAGE_BYTES:
                            raise ValueError("карта Horizon отсутствует или слишком велика")
                        expected.add(image_name)
                        points = item["points"]
                        if not isinstance(points, list) or len(points) > poi_pack.MAX_POINTS:
                            raise ValueError("неверный список точек Horizon")
                        page = MapProject(zf.read(image_name), points)
                        point_ids = list(range(next_point_id, next_point_id + len(page.points)))
                        next_point_id += len(page.points)
                        if next_point_id > cls.MAX_POINT_ID + 1:
                            raise ValueError("исчерпан диапазон ID стартовых точек")
                        anchors[tab_id] = validate_anchors(item.get("anchors", []), page.width, page.height)
                        tabs.append(MapTab(tab_id, item["name"], page, point_ids, False, anchors[tab_id]))
                    if set(names) != expected or sum(len(t.project.points) for t in tabs) > poi_pack.MAX_POINTS:
                        raise ValueError("лишние файлы или больше 50 точек в проекте Horizon")
                    legacy_next = raw.get("next_id", max(seen_tabs) + 1)
                    if type(legacy_next) is not int or legacy_next <= max(seen_tabs) or legacy_next > 256:
                        raise ValueError("неверный следующий ID вкладки Horizon")
                    out = object.__new__(cls)
                    out.types = list(poi_pack.TYPES)
                    out.tabs = tabs
                    # Horizon remembers the next ID, not every removed ID.
                    # Marking all lower IDs as used prevents accidental reuse.
                    out.used_tab_ids = set(range(legacy_next))
                    out.next_point_id = next_point_id
                    out.panel = "70"
                    return out.validate()

                # Hermes v2/v3: maps/<id>.jpg, stable point IDs and used IDs.
                required = {"format", "panel", "next_point_id", "used_tab_ids", "tabs"}
                if raw["format"] in (4, 5):
                    required.add("types")
                if (set(raw) != required or not isinstance(raw["tabs"], list) or
                        not 1 <= len(raw["tabs"]) <= data_update.MAX_TABS or
                        not isinstance(raw["used_tab_ids"], list)):
                    raise ValueError("неверная структура проекта Hermes")
                if (any(type(i) is not int or not 0 <= i <= 255 for i in raw["used_tab_ids"]) or
                        len(set(raw["used_tab_ids"])) != len(raw["used_tab_ids"])):
                    raise ValueError("неверный список занятых ID карт")
                out = object.__new__(cls)
                out.types = data_update.validate_types(raw.get("types", list(poi_pack.TYPES)))
                out.tabs = []
                out.used_tab_ids = set(raw["used_tab_ids"])
                out.next_point_id = raw["next_point_id"]
                out.panel = raw["panel"]
                expected = {"project.json"}
                for item in raw["tabs"]:
                    old_keys = {"id", "name", "preview", "points"}
                    new_keys = old_keys | {"anchors"}
                    allowed = (new_keys | {"width_m"},) if raw["format"] == 5 else (old_keys, new_keys)
                    if (not isinstance(item, dict) or set(item) not in allowed or
                            type(item["id"]) is not int or not 0 <= item["id"] <= 255 or
                            not isinstance(item["points"], list) or len(item["points"]) > poi_pack.MAX_POINTS):
                        raise ValueError("неверная вкладка проекта Hermes")
                    image_name = f"maps/{item['id']}.jpg"
                    if image_name not in names or image_name in expected or zf.getinfo(image_name).file_size > MAX_IMAGE_BYTES:
                        raise ValueError("нет изображения, повтор ID или изображение слишком велико")
                    expected.add(image_name)
                    points, ids = [], []
                    for point in item["points"]:
                        if not isinstance(point, dict) or "id" not in point:
                            raise ValueError("неверная точка проекта")
                        ids.append(point["id"])
                        points.append({k: v for k, v in point.items() if k != "id"})
                    page = MapProject(zf.read(image_name), points)
                    tab_anchors = validate_anchors(item.get("anchors", []), page.width, page.height)
                    out.tabs.append(MapTab(item["id"], item["name"], page, ids,
                                           item["preview"], tab_anchors, item.get("width_m", 0)))
                if set(names) != expected:
                    raise ValueError("лишние файлы в проекте")
                return out.validate()
        except (OSError, zipfile.BadZipFile, UnicodeError, json.JSONDecodeError) as e:
            raise ValueError(f"проект повреждён: {e}") from e


def estimate_image_bytes(project):
    """RGB565 files only. CSV, block overhead and installed data are still unknown."""
    width, height = poi_pack.PANEL_PREVIEW[project.panel]
    total = 0
    for tab in project.tabs:
        w, h = poi_pack.output_size(tab.project.width, tab.project.height)
        total += 2 * w * h
        if tab.preview:
            total += 2 * width * height
    return total


def prepare_package(project, offset, size, label, out):
    """Собрать в out только совместимые с прошивкой map/preview/pois."""
    if isinstance(project, MapSetProject):
        return _prepare_map_set(project, offset, size, label, out)
    if not isinstance(project, MapProject):
        raise ValueError("сначала открой карту")
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    if any("radius_m" in point for point in project.points):
        raise ValueError("Для зон необходим проект с масштабом карты")
    (out / "map.jpg").write_bytes(project.image)
    poi_pack.convert_map(str(out / "map.jpg"), str(out / "map.rgb565"), str(out / "map_preview.rgb565"))
    width, height = project.width, project.height
    rows = [{"type": p["type"], "name": p["name"],
             "x": poi_pack.to_promille(p["x"], width - 1),
             "y": poi_pack.to_promille(p["y"], height - 1),
             "sender": p["sender"], "comment": p["comment"]} for p in project.points]
    poi_pack.write_csv(rows, str(out / "pois.csv"))
    files = {}
    for name in data_update.FILES["map"] + data_update.FILES["points"]:
        body = (out / name).read_bytes()
        files[name] = {"sha256": hashlib.sha256(body).hexdigest(), "size": len(body)}
    m = {"kind": "map-data", "chip": "esp32s3", "name": "Редактор карты",
         "fs_offset": offset, "fs_size": size, "fs_label": label.lower(), "files": files}
    return data_update.validate_manifest(m, out)


def _prepare_map_set(project, offset, size, label, out):
    project.validate()
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    names, rows = {"tabs.csv", "pois.csv"}, []
    tabs = sorted(project.tabs, key=lambda tab: tab.id != 0)
    with tempfile.TemporaryDirectory(prefix="gm-editor-images-") as image_dir:
        for tab in tabs:
            image = Path(image_dir) / f"{tab.id}.jpg"
            image.write_bytes(tab.project.image)
            name = data_update.map_name(tab.id)
            preview = data_update.map_name(tab.id, True) if tab.preview else None
            try:
                poi_pack.convert_map(str(image), str(out / name), str(out / preview) if preview else None,
                                     poi_pack.PANEL_PREVIEW[project.panel])
            except poi_pack.PoiError as e:
                raise ValueError(str(e)) from e
            names.add(name)
            if preview:
                names.add(preview)
            for number, point in zip(tab.point_ids, tab.project.points):
                rows.append({"id": f"B{number:03d}", "tab": tab.id, "type": point["type"],
                             "name": point["name"], "radius_m": point.get("radius_m", 0),
                             "x": poi_pack.to_promille(point["x"], tab.project.width - 1),
                             "y": poi_pack.to_promille(point["y"], tab.project.height - 1),
                             "sender": point["sender"], "comment": point["comment"]})
    metadata = "".join(f"{tab.id}|{tab.name}\n" for tab in tabs)
    if project.types != poi_pack.TYPES:
        metadata += "".join(f"T1:{i}|{name or ''}\n" for i, name in enumerate(project.types))
    metadata += "".join(f"S1:{tab.id}|{tab.width_m}\n" for tab in tabs if tab.width_m)
    (out / "tabs.csv").write_text(metadata, encoding="utf-8")
    poi_pack.write_csv(rows, str(out / "pois.csv"))
    files = {}
    for name in names:
        body = (out / name).read_bytes()
        files[name] = {"sha256": hashlib.sha256(body).hexdigest(), "size": len(body)}
    manifest = {"kind": "map-data", "chip": "esp32s3", "name": "Редактор карт",
                "fs_offset": offset, "fs_size": size, "fs_label": label.lower(), "files": files}
    return data_update.validate_manifest(manifest, out)


def _read_partition(path):
    return data_update.read_data_partition(path)


def export_project(project, partitions, destination):
    """Создать переносимый ZIP данных для выбранной таблицы разделов."""
    project = project.snapshot()
    offset, size, label = _read_partition(partitions)
    with tempfile.TemporaryDirectory(prefix="gm-editor-package-") as tmp:
        manifest = prepare_package(project, offset, size, label, tmp)
        return data_update.export_data_zip(manifest, tmp, destination)


def upload_project(project, port, baud, progress=None, backup_dir=None, vid_hint=None, transport=None):
    """Без ZIP прошивки: узнать раздел с ПДА, затем использовать штатный безопасный путь."""
    project = project.snapshot()  # неизменяемая копия на время долгой записи
    transport = transport or EspToolTransport(
        flasher, {"chip": "esp32s3"}, port, baud, vid_hint)
    first = transport.argv(after="no-reset")
    with tempfile.TemporaryDirectory(prefix="hz-editor-") as tmp:
        part = Path(tmp) / "partitions.bin"
        if progress:
            progress("Чтение таблицы разделов с ПДА...")
        offset, size, label = data_update.read_map_partition(transport, first, part)
        if progress:
            progress("Подготовка карты и точек...")
        m = prepare_package(project, offset, size, label, Path(tmp) / "data")
        try:
            data_update.check_package_fits(m, Path(tmp) / "data")
        except ValueError as error:
            raise data_update.MapPatchRejected(f"{error}. Запись не начата.") from error
        # Первое чтение оставило ПДА в загрузчике. Дальше тот же защищённый
        # алгоритм: повторная сверка раздела, backup, patch, запись, readback.
        return data_update.update_device(m, Path(tmp) / "data", {"map", "points"},
                                         port, baud, progress=progress, backup_dir=backup_dir,
                                         initial_no_reset=True, vid_hint=vid_hint,
                                         transport=transport)
