#!/usr/bin/env python3
"""Схемы экранов ПТК «Горизонт» в PNG — по настоящим метрикам кода.

Зачем: метрики раскладки живут в `src/horizon/HorizonBoard.cpp` (функция
`metricsFor`), и любая картинка «на глазок» рано или поздно разъедется с
кодом. Скрипт вытаскивает числа прямо из этого файла разбором текста, поэтому
схема всегда соответствует прошивке. Меняются метрики — меняются схемы.

Что рисуется:
  menu_800x480.png   главное меню планшета (плитки 4×2, статусбар, подвал)
  menu_480x320.png   то же на 3.5" (для сравнения: не «увеличенный мелкий»)
  chat_800x480.png   двухпанельный чат (список каналов + переписка)
  contacts_800x480.png  контакты: список + карточка бойца
  tools_800x480.png  инструменты Mesh: меню + содержимое
  map_800x480.png    карта на весь экран с кнопками под палец

Запуск:
    python3 tools/preview_screens.py [каталог]

Требуется Pillow. Кириллица рисуется шрифтом DejaVuSans, если он есть в
системе; иначе подписи будут пустыми (схема не станет хуже — прямоугольники
и размеры важнее подписей).
"""

import argparse
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BOARD_CPP = os.path.join(ROOT, "src/horizon/HorizonBoard.cpp")
VERSION_HEADER = os.path.join(ROOT, "src/horizon/HorizonStrings.h")
with open(VERSION_HEADER, encoding="utf-8") as version_file:
    version_match = re.search(r'kFirmwareVersion\s*=\s*"([^"]+)"', version_file.read())
if not version_match:
    raise RuntimeError("kFirmwareVersion not found in HorizonStrings.h")
FIRMWARE_VERSION = version_match.group(1)

# --- палитра: как в HorizonTheme (тема «Ночная (так)») -----------------------
BG = (13, 15, 12)
PANEL = (22, 26, 20)
PANEL2 = (30, 35, 27)
ACCENT = (215, 160, 33)
TEXT = (222, 220, 208)
DIM = (140, 140, 125)
OK = (110, 190, 110)
WARN = (200, 80, 70)
BORDER = (60, 66, 54)


def load_metrics():
    """Вытащить две ветки metricsFor (big / small) разбором текста."""
    src = open(BOARD_CPP, encoding="utf-8").read()
    body = src.split("Metrics metricsFor", 1)[1].split("Metrics cached", 1)[0]

    def branch(marker, end):
        chunk = body.split(marker, 1)[1].split(end, 1)[0]
        out = {}
        for key, val in re.findall(r"m\.(\w+)\s*=\s*([^;]+);", chunk):
            val = val.strip()
            if re.fullmatch(r"-?\d+", val):
                out[key] = int(val)
            elif val in ("true", "false"):
                out[key] = val == "true"
            else:
                # Тернарник вида (w > h) ? 4 : 2 - берём альбомную ветку:
                # схемы рисуются для альбома (480x320 и 800x480).
                mt = re.match(r"\(\s*w\s*>\s*h\s*\)\s*\?\s*(\d+)\s*:\s*(\d+)", val)
                if mt:
                    out[key] = int(mt.group(1))
        return out

    big = branch("if (big) {", "} else {")
    small = branch("} else {", "(void)minSide")
    # Производные величины, которые в коде считаются от ширины/высоты.
    # paneSplit в C++ считается от ширины: w * 34 / 100. Для схем это 272
    # (34% от 800) — см. Metrics::paneSplit.
    big["paneSplit"] = 800 * 34 // 100
    big["twoPane"] = True
    small["twoPane"] = False
    return big, small


def font(size, bold=False):
    from PIL import ImageFont

    names = [
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf" if bold
        else "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
    ]
    for n in names:
        if os.path.exists(n):
            try:
                return ImageFont.truetype(n, size)
            except OSError:
                continue
    return ImageFont.load_default()


# --- примитивы -------------------------------------------------------------

def box(d, xy, fill=None, outline=BORDER, width=1, radius=0):
    x0, y0, x1, y1 = xy
    if radius:
        d.rounded_rectangle(xy, radius=radius, fill=fill, outline=outline, width=width)
    else:
        d.rectangle(xy, fill=fill, outline=outline, width=width)


def text(d, xy, s, size=11, fill=TEXT, bold=False, anchor="la", maxw=None):
    f = font(size, bold)
    if maxw:
        while s and d.textlength(s, font=f) > maxw:
            s = s[:-2] + "…" if len(s) > 2 else ""
    d.text(xy, s, font=f, fill=fill, anchor=anchor)


def label_center(d, xy, s, size=11, fill=TEXT, bold=False, maxw=None):
    text(d, xy, s, size=size, fill=fill, bold=bold, anchor="mm", maxw=maxw)


def wrap(d, s, size, maxw, bold=False):
    """Разбить строку по словам так, чтобы каждая влезала в maxw пикселей."""
    f = font(size, bold)
    out, cur = [], ""
    for word in s.split():
        probe = (cur + " " + word).strip()
        if d.textlength(probe, font=f) <= maxw or not cur:
            cur = probe
        else:
            out.append(cur)
            cur = word
    if cur:
        out.append(cur)
    return out or [""]


def statusbar(d, m, W, t="14:20", right_batt="87%", right_air="эфир"):
    """Статусбар: время | в сети | непрочитанные | батарея | эфир."""
    h = m["statusH"]
    box(d, (0, 0, W, h), fill=PANEL)
    fs = 9 if m.get("compact") else 11
    text(d, (m["pad"], h // 2), t, size=fs, fill=DIM, anchor="lm")
    text(d, (W // 2 - 60, h // 2), "12 в сети", size=fs, fill=OK, anchor="lm")
    text(d, (W // 2 + 20, h // 2), "✉3", size=fs, fill=ACCENT, anchor="lm")
    text(d, (W - m["pad"], h // 2), "%s  ▮ %s" % (right_batt, right_air),
         size=fs, fill=DIM, anchor="rm")


def header(d, m, W, title, sub=""):
    h = m["headerH"]
    y = m["statusH"]
    box(d, (0, y, W, y + h), fill=PANEL2)
    fs = 12 if m.get("compact") else 15
    text(d, (m["pad"] * 2 + m["backW"], y + h // 2), title, size=fs, fill=TEXT,
         bold=True, anchor="lm")
    # кнопка «назад»
    bw = m["backW"]
    box(d, (m["pad"], y + 6, m["pad"] + bw, y + h - 6), fill=PANEL, radius=m["radius"])
    label_center(d, (m["pad"] + bw // 2, y + h // 2), "<", size=fs, fill=ACCENT, bold=True)
    if sub:
        text(d, (W - m["pad"], y + h // 2), sub, size=8 if m.get("compact") else 10,
             fill=DIM, anchor="rm", maxw=W // 2)
    return y + h


def footer(d, m, W, H, s):
    h = m["footerH"]
    box(d, (0, H - h, W, H), fill=PANEL)
    text(d, (m["pad"], H - h // 2), s, size=8 if m.get("compact") else 10,
         fill=DIM, anchor="lm")


# --- экраны ----------------------------------------------------------------

TILES = [
    ("Общий чат", 3), ("Подразделение", 1), ("Объявления", 0), ("Контакты", 0),
    ("Открытые чаты", 2), ("Досье", 0), ("Настройки", 0), ("Карта", 0),
]


def screen_menu(m, W, H, path):
    from PIL import Image, ImageDraw

    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)
    statusbar(d, m, W)
    title_h = 30 if m.get("compact") else 44
    y = m["statusH"]
    box(d, (0, y, W, y + title_h), fill=PANEL)
    text(d, (m["pad"], y + title_h // 2), '"ВОРОН" // Разведка // Офицер',
         size=11 if m.get("compact") else 16, fill=ACCENT, bold=True, anchor="lm",
         maxw=W - 2 * m["pad"])

    top = y + title_h + m["gap"]
    bottom = m["footerH"] + m["gap"]
    cols, rows = m["menuCols"], m["menuRows"]
    gw, gh = W - 2 * m["pad"], H - top - bottom - 2 * m["pad"]
    cw = (gw - (cols - 1) * m["gap"]) // cols
    ch = (gh - (rows - 1) * m["gap"]) // rows
    for i, (name, badge) in enumerate(TILES):
        c, r = i % cols, i // cols
        x0 = m["pad"] + c * (cw + m["gap"])
        y0 = top + m["pad"] + r * (ch + m["gap"])
        box(d, (x0, y0, x0 + cw, y0 + ch), fill=PANEL, radius=m["radius"])
        d.rectangle((x0, y0, x0 + cw, y0 + 3), fill=ACCENT)  # акцентная кромка
        # значок-«ромб» вместо векторной иконки: на схеме важна геометрия
        gs = 22 if m.get("compact") else 34
        cx, cy = x0 + cw // 2, y0 + ch // 2 - (16 if m.get("compact") else 26)
        d.regular_polygon((cx, cy, gs // 2), 4, rotation=45, outline=ACCENT)
        label_center(d, (x0 + cw // 2, y0 + ch // 2 + (14 if m.get("compact") else 26)),
                     name, size=9 if m.get("compact") else 15,
                     maxw=cw - 8)
        if badge:
            bx = x0 + cw - 4
            d.ellipse((bx - 16, y0 + 6, bx, y0 + 22), fill=ACCENT)
            label_center(d, (bx - 8, y0 + 14), str(badge), size=8, fill=BG, bold=True)
    footer(d, m, W, H, f"ПТК «ГОРИЗОНТ» v.{FIRMWARE_VERSION}")
    img.save(path)
    return path


def screen_chat(m, W, H, path):
    from PIL import Image, ImageDraw

    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)
    statusbar(d, m, W)
    top = header(d, m, W, "Общий чат", "канал 0")
    nav_w = m["paneSplit"]
    box(d, (0, top + 2, nav_w, H - m["inputH"] - 4), fill=PANEL)
    box(d, (nav_w, top + 2, W, H - m["inputH"] - 4), fill=BG)
    d.line((nav_w, top + 2, nav_w, H - m["inputH"] - 4), fill=ACCENT, width=1)

    rows = [("Общий чат", "— все на связи", False, 0),
            ("Подразделение", "ВОРОН: принял", True, 2),
            ("Объявления", "Штаб: сбор в 21:00", False, 0),
            ("СОКОЛ", "готов, выдвигаюсь", False, 1),
            ("ТОПОЛЬ", "вижу колонну", False, 0)]
    y = top + 6
    for name, sub, sel, unread in rows:
        box(d, (4, y, nav_w - 4, y + m["rowH"] - 4),
            fill=ACCENT if sel else PANEL2, radius=m["radius"],
            outline=ACCENT if sel else BORDER)
        ic = (ACCENT if not sel else BG)
        icx = 4 + m["rowH"] // 2
        icy = y + (m["rowH"] - 4) // 2
        ir = (m["rowH"] - 2 * m["gap"]) // 3  # значок мельче строки, чтобы не тёк под текст
        d.regular_polygon((icx, icy, ir), 4, rotation=45, outline=ic)
        tx = icx + ir + 10
        text(d, (tx, y + m["rowH"] // 2 - 8), name, size=10,
             fill=BG if sel else TEXT, bold=True, maxw=nav_w - tx - 8)
        text(d, (tx, y + m["rowH"] // 2 + 6), sub, size=8,
             fill=BG if sel else DIM, maxw=nav_w - tx - 8)
        if unread:
            d.ellipse((nav_w - 26, y + 8, nav_w - 8, y + 26), fill=WARN)
            label_center(d, (nav_w - 17, y + 17), str(unread), size=8, fill=TEXT, bold=True)
        y += m["rowH"]

    # переписка справа: пузыри
    bx = nav_w + m["pad"] * 2
    bw_max = W - bx - m["pad"] * 2
    yy = top + 14
    msgs = [("СОКОЛ", "Наблюдаю две группы у северного КП, дистанция 300.", False),
            ("я", "Принял. Держи сектор, я подтягиваю резерв.", True),
            ("СОКОЛ", "Понял, работаю.", False),
            ("МЕДВЕДЬ", "Нужна эвакуация, есть 300-й. Квадрат 4-2.", False)]
    for who, body, mine in msgs:
        # Ширина пузыря = самая длинная строка после переноса, но не шире
        # половины панели: иначе однострочная реплика растягивается на весь
        # экран и переписка перестаёт читаться как диалог.
        inner_max = min(bw_max - 16, (W - nav_w) // 2)
        lines = wrap(d, body, 9, inner_max)
        tw = max(d.textlength(ln, font=font(9)) for ln in lines)
        bw = int(tw) + 16
        bh = 20 + len(lines) * 13
        if mine:
            x1 = bx + bw_max
            x0 = x1 - bw
        else:
            x0 = bx
            x1 = x0 + bw
        box(d, (x0, yy, x1, yy + bh), fill=PANEL2 if not mine else PANEL,
            radius=m["radius"], outline=ACCENT if mine else BORDER)
        text(d, (x0 + 8, yy + 4), who, size=8, fill=ACCENT, bold=True)
        for li, ln in enumerate(lines):
            text(d, (x0 + 8, yy + 18 + li * 13), ln, size=9, fill=TEXT)
        yy += bh + 6

    # строка ввода
    bar_y = H - m["inputH"]
    box(d, (nav_w, bar_y, W, H), fill=PANEL2)
    box(d, (nav_w + 8, bar_y + 8, W - 110, H - 8), fill=BG, radius=m["radius"])
    text(d, (nav_w + 16, bar_y + m["inputH"] // 2), "Сообщение...", size=10,
         fill=DIM, anchor="lm")
    box(d, (W - 100, bar_y + 8, W - 8, H - 8), fill=ACCENT, radius=m["radius"], outline=ACCENT)
    label_center(d, (W - 54, bar_y + m["inputH"] // 2), "Отпр", size=11, fill=BG, bold=True)
    img.save(path)
    return path


def screen_contacts(m, W, H, path):
    from PIL import Image, ImageDraw

    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)
    statusbar(d, m, W)
    top = header(d, m, W, "Контакты", "на связи (10 мин) · ★ всегда")

    # Фильтры контактов, геометрия как в HorizonChatUI для планшета.
    fy = top + 4
    fx = 8
    for name, on, w in (("Все", False, 72), ("В сети", False, 88),
                        ("Группировка", True, 158), ("Избранные (2)", False, 158)):
        box(d, (fx, fy, fx + w, fy + 38), fill=ACCENT if on else PANEL,
            radius=m["radius"], outline=ACCENT if on else BORDER)
        label_center(d, (fx + w // 2, fy + 19), name, size=13,
                     fill=BG if on else TEXT, bold=on)
        fx += w + 8

    list_top = top + 48
    nav_w = m["paneSplit"]
    box(d, (0, list_top, nav_w, H - 2), fill=PANEL)
    d.line((nav_w, list_top, nav_w, H - 2), fill=ACCENT, width=1)
    people = [("★ СОКОЛ", "1 мин · SNR 8.4", True),
              ("МЕДВЕДЬ", "4 мин · SNR 6.1", False),
              ("ТОПОЛЬ", "9 мин · SNR 4.7", False),
              ("ВЕПРЬ", "12 мин · SNR 3.2", False),
              ("★ ШТАБ", "час назад", False)]
    y = list_top + 6
    for name, sub, sel in people:
        box(d, (4, y, nav_w - 4, y + 54), fill=ACCENT if sel else PANEL2,
            radius=m["radius"], outline=ACCENT if sel else BORDER)
        box(d, (10, y + 8, 62, y + 46), fill=OK if sel else BORDER, radius=4, outline=None)
        label_center(d, (36, y + 27), name.split()[-1][:4], size=9,
                     fill=BG if not sel else TEXT, bold=True)
        text(d, (70, y + 16), name, size=10, fill=BG if sel else TEXT, bold=True,
             maxw=nav_w - 80)
        text(d, (70, y + 34), sub, size=8, fill=BG if sel else DIM, maxw=nav_w - 80)
        y += 56

    # карточка справа
    cx0 = nav_w + 8
    box(d, (cx0, list_top + 8, W - 8, list_top + 8 + 76), fill=PANEL,
        radius=m["radius"])
    box(d, (cx0 + 10, list_top + 18, cx0 + 74, list_top + 82), fill=ACCENT,
        radius=6, outline=None)
    label_center(d, (cx0 + 42, list_top + 50), "С", size=26, fill=BG, bold=True)
    text(d, (cx0 + 86, list_top + 28), "«СОКОЛ»", size=17, fill=ACCENT, bold=True)
    text(d, (cx0 + 86, list_top + 54), "Сержант, Разведка", size=12, fill=DIM)
    fields = [("Позывной", "СОКОЛ"), ("Узел", "0x1A2B3C4D"), ("Имя в сети", "СОКОЛ [РЗВ]"),
              ("Короткое", "СОК"), ("Слышен", "1 мин назад"), ("SNR", "8.4")]
    # Строки сведений: в коде тело карточки кончается за 60 px до низа
    # (там кнопки), остальное мотается скроллом - на схеме показываем
    # столько, сколько реально видно без прокрутки.
    fy = list_top + 96
    limit = H - 70
    for k, v in fields:
        if fy + 30 > limit:
            break
        box(d, (cx0, fy, W - 8, fy + 28), fill=PANEL2, radius=4)
        text(d, (cx0 + 10, fy + 14), k, size=10, fill=DIM, anchor="lm")
        text(d, (W - 18, fy + 14), v, size=10, fill=TEXT, anchor="rm")
        fy += 32
    box(d, (cx0, H - 56, cx0 + 150, H - 8), fill=ACCENT, radius=m["radius"], outline=ACCENT)
    label_center(d, (cx0 + 75, H - 32), "Написать", size=12, fill=BG, bold=True)
    box(d, (cx0 + 162, H - 56, cx0 + 330, H - 8), fill=PANEL, radius=m["radius"])
    label_center(d, (cx0 + 246, H - 32), "★ В избранном", size=12, fill=TEXT)
    img.save(path)
    return path


def row_button(d, m, W, y, title, sub, danger=False):
    """Строка списка настроек: заголовок + подпись, высота под палец."""
    h = m["rowH"] * 2 + (6 if m.get("compact") else 10)
    pad = m["pad"]
    box(d, (pad, y, W - pad, y + h), fill=PANEL, radius=m["radius"],
        outline=WARN if danger else BORDER)
    fs = 11 if m.get("compact") else 15
    text(d, (pad * 2, y + h // 2 - 7), title, size=fs, fill=TEXT, bold=True, anchor="lm")
    text(d, (pad * 2, y + h // 2 + 9), sub, size=8 if m.get("compact") else 10,
         fill=DIM, anchor="lm", maxw=W - 4 * pad)
    return y + h + (6 if m.get("compact") else 8)


def brand_font(size):
    """Шрифт прошивки: Montserrat-Medium из клона LVGL (он же в ui_font_gm_*).

    Montserrat в репозитории только Medium - им и набрано название бренда на
    заставке, поэтому схема показывает настоящее начертание прибора, а не
    подстановку из системы.
    """
    from PIL import ImageFont

    ttf = os.path.join(ROOT, ".checkdeps/lvgl/scripts/built_in_font/Montserrat-Medium.ttf")
    for n in (ttf,):
        if os.path.exists(n):
            try:
                return ImageFont.truetype(n, size)
            except OSError:
                pass
    return font(size, bold=True)


def screen_boot(W, H, path, brand, meaning, lang="ru"):
    """Титульный экран: только название бренда крупным шрифтом.

    Логотипа нет - экран загрузки держится на одном слове. Так же и в
    прошивке (HorizonUI::showBoot): название акцентом, расшифровка, полоса,
    статус, версия.
    """
    from PIL import Image, ImageDraw

    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)
    big = 40 if W >= 800 else 20
    small = 16 if W >= 800 else 12
    tiny = 14 if W >= 800 else 11

    f_name = brand_font(big)
    f_sub = brand_font(small)
    f_tiny = brand_font(tiny)

    cx = W // 2
    cy = H // 2
    d.text((cx, cy - (70 if W >= 800 else 44)), brand, font=f_name, fill=ACCENT, anchor="mm")
    d.text((cx, cy - (26 if W >= 800 else 16)), meaning, font=f_sub, fill=DIM, anchor="mm")

    # полоса загрузки: 300 px на планшете, 220 на 3.5"
    bw = 300 if W >= 800 else 220
    bh = 10 if W >= 800 else 8
    by = cy + (16 if W >= 800 else 12)
    d.rectangle((cx - bw // 2, by, cx + bw // 2, by + bh), fill=PANEL)
    d.rectangle((cx - bw // 2, by, cx - bw // 2 + bw * 4 // 10, by + bh), fill=ACCENT)

    status = "Подключение к радиомодулю..." if lang == "ru" else "Connecting to radio module..."
    ver = f"прошивка {FIRMWARE_VERSION}" if lang == "ru" else f"firmware {FIRMWARE_VERSION}"
    d.text((cx, by + bh + (20 if W >= 800 else 14)), status, font=f_tiny, fill=DIM, anchor="mm")
    d.text((cx, by + bh + (44 if W >= 800 else 32)), ver, font=f_tiny, fill=DIM, anchor="mm")
    img.save(path)
    return path


def screen_settings(m, W, H, path, brand="ПТК «Горизонт»", lang="Русский", marks=None):
    """Настройки планшета: меню разделов слева, содержимое справа.

    Ровно как в прошивке (HorizonUI::buildSettings): статусбар, шапка,
    левый столбец разделов шириной paneSplit и правая панель с выбранным
    разделом. Раньше здесь был список кнопок на весь экран - на 800x480
    он и выглядел громоздко.
    """
    from PIL import Image, ImageDraw

    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)
    statusbar(d, m, W)
    y = header(d, m, W, "Настройки", "Разделы слева")
    top = y + 2
    split = m["paneSplit"]
    pad = m["pad"]
    fs = 15
    rows = ["Экран и тема", "Лого", "Язык устройства", "Время", "Звук", "О приборе", "Мастер"]

    # --- левый столбец разделов ---
    box(d, (0, top, split, H - 2), fill=PANEL, radius=0)
    d.line((split - 1, top, split - 1, H - 2), fill=BORDER)
    # Высота пункта - как в прошивке: все разделы + «Назад» делят высоту
    # столбца, но не выше обычной строки (иначе на 480 px не влезает).
    nav_rows = len(rows) + 1
    avail = (H - 2) - top
    row_h = min(m["rowH"], (avail - pad - nav_rows * 2) // nav_rows)
    tight = row_h < m["rowH"] - 6
    fs = 12 if tight else 15
    yy = top + pad // 2
    for i, name in enumerate(rows):
        active = (i == 0)
        box(d, (pad // 2, yy, split - pad // 2, yy + row_h),
            fill=PANEL2 if active else PANEL, radius=m["radius"],
            outline=ACCENT if active else BORDER)
        text(d, (pad, yy + row_h // 2), name, size=fs,
             fill=ACCENT if active else TEXT, bold=active, anchor="lm",
             maxw=split - 2 * pad)
        yy += row_h + 2
    # «< Назад» внизу столбца
    box(d, (pad // 2, yy, split - pad // 2, yy + row_h),
        fill=PANEL, radius=m["radius"], outline=BORDER)
    text(d, (pad, yy + row_h // 2), "< Назад", size=fs, fill=DIM, anchor="lm")
    yy += row_h

    # --- правая панель: «Экран и тема» ---
    px = split + pad
    pw = W - px - pad
    py = top + pad
    # строка возврата наверх раздела
    box(d, (px, py, px + pw, py + m["rowH"]), fill=PANEL, radius=m["radius"], outline=BORDER)
    text(d, (px + pad, py + m["rowH"] // 2), "< Назад", size=fs, fill=TEXT, anchor="lm")
    py += m["rowH"] + m["gap"] * 2

    def field(title, value=None, kind="dd"):
        nonlocal py
        text(d, (px, py), title, size=13, fill=ACCENT, anchor="la")
        py += 20
        box(d, (px, py, px + pw, py + 44), fill=PANEL, radius=m["radius"], outline=BORDER)
        if kind == "slider":
            d.rectangle((px + 12, py + 19, px + pw - 12, py + 25), fill=ACCENT)
            d.ellipse((px + 12 + (pw - 24) * 70 // 100 - 8, py + 14,
                       px + 12 + (pw - 24) * 70 // 100 + 8, py + 30), fill=ACCENT)
        else:
            text(d, (px + 12, py + 22), value or "", size=14, fill=TEXT, anchor="lm")
            text(d, (px + pw - 14, py + 22), "v", size=11, fill=DIM, anchor="rm")
        py += 44 + m["gap"] * 2

    field("Яркость экрана", kind="slider")
    field("Таймаут экрана", "1 минута")
    field("Цветовая тема", "Ночная (так)")

    # компактная кнопка «Применить» у правого края панели
    bw, bh = 170, m["rowH"]
    bx, by = px + pw - bw, H - 2 - pad - bh
    box(d, (bx, by, bx + bw, by + bh), fill=ACCENT, radius=m["radius"])
    label_center(d, (bx + bw // 2, by + bh // 2), "Применить", size=15, fill=BG, bold=True)

    img.save(path)
    return path


def screen_about(m, W, H, path, brand='ПТК «Горизонт»', meaning="Полевой тактический комплекс"):
    """«О приборе»: название от бренда и расшифровка."""
    from PIL import Image, ImageDraw

    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)
    statusbar(d, m, W)
    y = header(d, m, W, "О приборе", brand)
    y += m["pad"] * 2
    lines = [
        "%s (%s)" % (brand, meaning),
        "Плата: CrowPanel Advance 7.0\"",
        "Узел: !8fc09f98 (ВОРОН)",
        "Узлов в базе: 14, в сети: 12",
        "Чаты: общий 0, группа 1, инфо 2",
        "Эфир: Европа 868 (EU) / LongFast, хопы 3",
        "Meshtastic · Русский",
    ]
    fs = 10 if m.get("compact") else 13
    for i, line in enumerate(lines):
        text(d, (m["pad"] * 2, y + i * (fs + 9)), line, size=fs,
             fill=ACCENT if i == 0 else TEXT, bold=(i == 0), maxw=W - 4 * m["pad"])
    footer(d, m, W, H, f"{brand} v.{FIRMWARE_VERSION}")
    img.save(path)
    return path


def screen_tools(m, W, H, path):
    from PIL import Image, ImageDraw

    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)
    statusbar(d, m, W)
    top = header(d, m, W, "Инструменты Mesh", "эфир и диагностика")
    nav_w = m["paneSplit"]
    box(d, (0, top + 2, nav_w, H - 2), fill=PANEL)
    d.line((nav_w, top + 2, nav_w, H - 2), fill=ACCENT, width=1)
    items = ["Детектор", "Сканер", "Маршрут", "Статистика", "Лог"]
    y = top + 8
    for i, name in enumerate(items):
        sel = i == 0
        box(d, (4, y, nav_w - 4, y + m["rowH"] - 4), fill=ACCENT if sel else PANEL2,
            radius=m["radius"], outline=ACCENT if sel else BORDER)
        text(d, (14, y + (m["rowH"] - 4) // 2), name, size=12,
             fill=BG if sel else TEXT, bold=sel, anchor="lm")
        y += m["rowH"]

    px = nav_w + 10
    text(d, (px, top + 12), "Узлов в эфире: 12", size=10, fill=DIM)
    y = top + 34
    nodes = [("СОКОЛ", "RSSI -71 · SNR 8.4 · 40 с", True),
             ("МЕДВЕДЬ", "RSSI -88 · SNR 6.1 · 2 мин", True),
             ("ШТАБ", "RSSI -102 · SNR 4.2 · 5 мин", False),
             ("ВЕПРЬ", "RSSI -110 · SNR 1.8 · 9 мин", False),
             ("ТОПОЛЬ", "RSSI -115 · SNR 0.9 · 12 мин", False),
             ("РЕЗЕРВ-2", "не слышно", False)]
    for name, sub, online in nodes:
        box(d, (px, y, W - 8, y + 56), fill=PANEL, radius=m["radius"])
        box(d, (px + 8, y + 8, px + 60, y + 46), fill=OK if online else BORDER,
            radius=4, outline=None)
        label_center(d, (px + 34, y + 27), name[:4], size=9, fill=BG, bold=True)
        text(d, (px + 70, y + 18), name, size=11, fill=TEXT, bold=True, maxw=W - px - 90)
        text(d, (px + 70, y + 36), sub, size=9, fill=DIM, maxw=W - px - 90)
        y += 60
    img.save(path)
    return path


def screen_map(m, W, H, path):
    from PIL import Image, ImageDraw
    import random

    img = Image.new("RGB", (W, H), (30, 40, 28))
    d = ImageDraw.Draw(img)
    # «карта»: пятна местности
    rnd = random.Random(7)
    for _ in range(70):
        x, y = rnd.randrange(0, W), rnd.randrange(0, H)
        r = rnd.randrange(20, 90)
        shade = rnd.choice([(38, 50, 34), (46, 56, 40), (26, 34, 26), (52, 60, 44)])
        d.ellipse((x - r, y - r, x + r, y + r), fill=shade)
    d.line((0, H * 0.62, W, H * 0.55), fill=(70, 66, 52), width=6)  # дорога

    # затемнённый статусбар поверх карты
    box(d, (0, 0, W, m["statusH"]), fill=PANEL2)
    text(d, (m["pad"], m["statusH"] // 2), "14:20", size=10, fill=DIM, anchor="lm")
    text(d, (W - m["pad"], m["statusH"] // 2), "87%  ▮ эфир", size=10, fill=DIM, anchor="rm")

    # маркеры: цвет по типу
    marks = [(200, 200, "КП", (63, 163, 77)), (520, 150, "Огневая точка", (192, 57, 43)),
             (640, 330, "Мина", (142, 68, 173)), (330, 380, "Техника", (46, 134, 222)),
             (430, 250, "Точка", (232, 195, 58))]
    for x, y, name, col in marks:
        d.ellipse((x - 8, y - 8, x + 8, y + 8), fill=col, outline=(0, 0, 0))
        if name in ("Мина", "Огневая точка"):
            text(d, (x + 14, y - 6), name, size=9, fill=TEXT)

    # кнопки: «<» слева сверху, воронка справа сверху, зум слева посередине
    bw, bh = 60, 48
    y0 = m["statusH"] + m["gap"]
    box(d, (m["gap"], y0, m["gap"] + bw, y0 + bh), fill=PANEL, radius=m["radius"])
    label_center(d, (m["gap"] + bw // 2, y0 + bh // 2), "<", size=18, fill=ACCENT, bold=True)
    box(d, (W - m["gap"] - bw, y0, W - m["gap"], y0 + bh), fill=PANEL, radius=m["radius"])
    d.polygon([(W - m["gap"] - bw + 16, y0 + 16), (W - m["gap"] - 16, y0 + 16),
               (W - m["gap"] - bw // 2, y0 + 34)], outline=ACCENT)
    zy = H // 2 - bh
    for i, s in enumerate(["+", "−"]):
        yy = zy + i * (bh + 6)
        box(d, (m["gap"], yy, m["gap"] + bw, yy + bh), fill=PANEL, radius=m["radius"])
        label_center(d, (m["gap"] + bw // 2, yy + bh // 2), s, size=20, fill=ACCENT, bold=True)

    # Кнопка выбора этажа видна только при нескольких установленных картах.
    box(d, (m["gap"], H - bh - m["gap"], m["gap"] + bw, H - m["gap"]), fill=PANEL, radius=m["radius"])
    label_center(d, (m["gap"] + bw // 2, H - m["gap"] - bh // 2), "^", size=20, fill=ACCENT, bold=True)

    # панель фильтров (закрыта — показываем кнопку, а справа подпись с зумом)
    text(d, (W - m["gap"], H - 10), "зум 1× · cover 800×480", size=9, fill=DIM, anchor="rs")
    img.save(path)
    return path


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("outdir", nargs="?", default=os.path.join(ROOT, "docs/screens"))
    args = ap.parse_args()
    try:
        from PIL import Image  # noqa: F401
    except ImportError:
        sys.exit("нужен Pillow: pip3 install --break-system-packages pillow")

    big, small = load_metrics()
    os.makedirs(args.outdir, exist_ok=True)
    made = []
    made.append(screen_menu(big, 800, 480, os.path.join(args.outdir, "menu_800x480.png")))
    made.append(screen_menu(small, 480, 320, os.path.join(args.outdir, "menu_480x320.png")))
    for fn in (screen_chat, screen_contacts, screen_tools, screen_map):
        made.append(fn(big, 800, 480, os.path.join(args.outdir, fn.__name__.replace("screen_", "") + "_800x480.png")))
    # Бренд и язык: тот же экран настроек для обеих сторон и оба «О приборе».
    made.append(screen_settings(big, 800, 480, os.path.join(args.outdir, "settings_ptk_ru.png"),
                                "ПТК «Горизонт»", "Русский", marks=("Лого", "Язык устройства")))
    made.append(screen_settings(big, 800, 480, os.path.join(args.outdir, "settings_cft_en.png"),
                                'CFT "Hermes"', "English"))
    made.append(screen_about(big, 800, 480, os.path.join(args.outdir, "about_ptk.png"),
                             "ПТК «Горизонт»", "Полевой тактический комплекс"))
    made.append(screen_about(big, 800, 480, os.path.join(args.outdir, "about_cft.png"),
                             'CFT "Hermes"', "Combat Field Tablet"))
    # Титульный экран без логотипа - оба бренда и оба размера.
    made.append(screen_boot(800, 480, os.path.join(args.outdir, "boot_ptk.png"),
                            "ПТК «Горизонт»", "Полевой тактический комплекс"))
    made.append(screen_boot(800, 480, os.path.join(args.outdir, "boot_cft_en.png"),
                            'CFT "Hermes"', "Combat Field Tablet", lang="en"))
    made.append(screen_boot(480, 320, os.path.join(args.outdir, "boot_480x320.png"),
                            "ПТК «Горизонт»", "Полевой тактический комплекс"))
    for p in made:
        print("записал", os.path.relpath(p, ROOT))

    # Контактный лист: все схемы рядом для быстрого просмотра.
    from PIL import Image
    imgs = [Image.open(p) for p in made]
    cw = max(i.width for i in imgs)
    total = sum(i.height + 18 for i in imgs)
    sheet = Image.new("RGB", (cw, total), (8, 9, 7))
    y = 0
    d = None
    from PIL import ImageDraw
    d = ImageDraw.Draw(sheet)
    for p, im in zip(made, imgs):
        sheet.paste(im, (0, y))
        text(d, (6, y + im.height + 4), os.path.basename(p), size=10, fill=DIM)
        y += im.height + 18
    sheet_path = os.path.join(ROOT, "docs/HORIZON-SCREENS.png")
    sheet.save(sheet_path)
    print("контактный лист:", os.path.relpath(sheet_path, ROOT))


if __name__ == "__main__":
    main()
