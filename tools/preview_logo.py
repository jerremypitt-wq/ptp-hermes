#!/usr/bin/env python3
"""Варианты логотипа ПТП «Гермес» (PNG для выбора).

Зачем отдельный скрипт: логотип в прошивке — это A8 альфа-маска, которую
`bin/make_logo.py` собирает из `assets/germes-logo.png`. Прежде чем рисовать
финальный PNG, надо выбрать НАПРАВЛЕНИЕ, поэтому здесь пять концепций,
нарисованных векторно (линии чистые при любом размере).

Что на выходе (docs/logo/):
  variant-1-caduceus.png      кадуцей (жезл с змеями и крыльями)
  variant-2-helmet.png        крылатый шлем (петас)
  variant-3-wing.png          крыло-вестник (абстрактное)
  variant-4-compass.png       роза ветров с крылом
  variant-5-tower-route.png   вышка, но волны заменены маршрутом

  for-boot-screen.png         как выглядит заставка при каждом варианте
  LOGO-VARIANTS.png           общий лист: все варианты + заставки + подписи

Требования из кода (GermesUI::showBoot):
  * высота на заставке 132 px, рядом название/подзаголовок/прогресс/версия;
  * маска A8, фон прозрачный, красится в accent текущей темы
    (0xD7A021 ночь, 0xC0392B красная, 0xB8C11A зелёная, 0x8A9A5B, 0x09B80F);
  * значит: только силуэт, без градиентов и мелких деталей.

Запуск: python3 tools/preview_logo.py
"""

import math
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "docs/logo")

# Палитра темы «Ночная (так)» — как в GermesTheme.cpp.
BG = (13, 15, 12)
PANEL = (22, 26, 20)
ACCENT = (215, 160, 33)
ACCENTS = [(215, 160, 33), (90, 74, 26), (192, 57, 43), (184, 193, 26), (138, 154, 91), (9, 184, 15)]
TEXT = (232, 224, 200)
DIM = (138, 132, 116)
BORDER = (74, 68, 51)

BOOT_LOGO_H = 132      # TARGET_H в bin/make_logo.py
SUPERSAMPLE = 4        # рисуем крупно и уменьшаем — сглаживание линий


def font(size, bold=False):
    from PIL import ImageFont

    for n in (
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf" if bold
        else "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
    ):
        if os.path.exists(n):
            try:
                return ImageFont.truetype(n, size)
            except OSError:
                continue
    return ImageFont.load_default()


# --------------------------------------------------------------------------
# Примитивы рисования (в «логических» единицах 0..1 внутри квадрата)
# --------------------------------------------------------------------------

class Canvas:
    """Полотно с системой координат 0..1: удобно масштабировать варианты."""

    def __init__(self, size):
        from PIL import Image, ImageDraw

        self.size = size
        self.img = Image.new("L", (size, size), 0)
        self.d = ImageDraw.Draw(self.img)

    def _p(self, x, y):
        return (x * self.size, y * self.size)

    def line(self, pts, width, smooth=True):
        px = [self._p(x, y) for x, y in pts]
        w = max(1, int(round(width * self.size)))
        if smooth and len(px) > 2:
            # Скругление стыков: рисуем кружки в узлах.
            self.d.line(px, fill=255, width=w, joint="curve")
            r = w / 2
            for x, y in px:
                self.d.ellipse([x - r, y - r, x + r, y + r], fill=255)
        else:
            self.d.line(px, fill=255, width=w)

    def circle(self, cx, cy, r, width):
        x, y = self._p(cx, cy)
        rr = r * self.size
        w = max(1, int(round(width * self.size)))
        self.d.ellipse([x - rr, y - rr, x + rr, y + rr], outline=255, width=w)

    def disc(self, cx, cy, r):
        x, y = self._p(cx, cy)
        rr = r * self.size
        self.d.ellipse([x - rr, y - rr, x + rr, y + rr], fill=255)

    def arc(self, cx, cy, r, a0, a1, width):
        x, y = self._p(cx, cy)
        rr = r * self.size
        w = max(1, int(round(width * self.size)))
        self.d.arc([x - rr, y - rr, x + rr, y + rr], a0, a1, fill=255, width=w)

    def feather(self, base, tip, w0, w1, segs=6):
        """Перо: отрезок с плавным сужением от base к tip (без конуса — «палка»)."""
        (x0, y0), (x1, y1) = base, tip
        pts = [(x0 + (x1 - x0) * i / segs, y0 + (y1 - y0) * i / segs) for i in range(segs + 1)]
        for i in range(segs):
            w = w0 + (w1 - w0) * i / segs
            self.line([pts[i], pts[i + 1]], w, smooth=False)
        for i in range(1, segs):
            w = w0 + (w1 - w0) * i / segs
            self.disc(pts[i][0], pts[i][1], w / 2)

    def poly(self, pts):
        self.d.polygon([self._p(x, y) for x, y in pts], fill=255)

    def result(self):
        from PIL import Image

        return self.img.resize((self.size // SUPERSAMPLE, self.size // SUPERSAMPLE),
                               Image.Resampling.LANCZOS)


# --------------------------------------------------------------------------
# Вариант 1: кадуцей
# --------------------------------------------------------------------------

def draw_caduceus(c):
    """Жезл, две змеи, крылья сверху. Классическая отсылка к Гермесу."""
    # жезл (тоньше: на 132 px толстый стержень выглядит как клякса)
    c.line([(0.5, 0.235), (0.5, 0.93)], 0.040)
    # навершие
    c.disc(0.5, 0.215, 0.042)
    # змеи: две спирали вокруг жезла, противофаза -> читается как «две»
    for side in (-1, 1):
        pts = []
        for i in range(49):
            t = i / 48.0
            y = 0.27 + t * 0.50
            amp = 0.105 * (1.0 - 0.40 * t)
            x = 0.5 + side * amp * math.sin(t * math.pi * 1.9)
            pts.append((x, y))
        c.line(pts, 0.038)
        # голова змеи, смотрит наружу-вверх
        c.disc(0.5 + side * 0.075, 0.272, 0.030)
    # крылья: по три пера, узкие и поднятые (широкие сливались в «балку»)
    for side in (-1, 1):
        for dy, ln, th in ((0.030, 0.175, 0.032),
                           (0.080, 0.145, 0.029),
                           (0.122, 0.110, 0.026)):
            x0 = 0.5 + side * 0.030
            y0 = 0.135 + dy
            x1 = x0 + side * ln
            y1 = y0 - ln * 0.70
            c.line([(x0, y0), (x1, y1)], th)


# --------------------------------------------------------------------------
# Вариант 2: крылатый шлем (петас)
# --------------------------------------------------------------------------

def draw_helmet(c):
    """Крылатый шлем (петас) — СПЛОШНОЙ силуэт, профиль влево.

    Ажурная версия из дуг/линий на 132 px рассыпалась на «штрихи» и читалась
    как гриб. Сплошная форма + характерные детали (гребень, наносник, крыло
    назад) опознаются сразу.
    """
    S = c.size

    def P(pts):
        return [(x * S, y * S) for x, y in pts]

    # Купол (залитый), низ срезаем под поля.
    c.d.disc = None  # noqa (не используется, оставлено для читаемости)
    c.d.ellipse([(0.455 - 0.180) * S, (0.520 - 0.180) * S,
                 (0.455 + 0.180) * S, (0.520 + 0.180) * S], fill=255)
    c.d.rectangle([0.24 * S, 0.525 * S, 0.68 * S, 0.95 * S], fill=0)
    # Поля шлема — широкая пластина.
    c.d.rounded_rectangle([0.205 * S, 0.505 * S, 0.705 * S, 0.575 * S], radius=int(0.03 * S), fill=255)
    # Наносник: узкий клин вниз от полей (лицо влево).
    c.poly([(0.268, 0.560), (0.345, 0.560), (0.352, 0.700), (0.286, 0.672)])
    # Гребень по куполу: толстая дуга, сужается к концам.
    c.arc(0.455, 0.520, 0.205, 205, 335, 0.050)
    # Крыло назад: сплошная форма с тремя зубцами (перья).
    c.poly([(0.690, 0.400), (0.945, 0.285), (0.880, 0.378),
            (0.965, 0.415), (0.885, 0.470), (0.930, 0.545),
            (0.690, 0.545)])


# --------------------------------------------------------------------------
# Вариант 3: крыло-вестник
# --------------------------------------------------------------------------

def draw_wing(c):
    """Крыло — СПЛОШНОЙ силуэт с зубчатым задним краем.

    Рисовать перья отдельными штрихами (ажур) на 132 px бессмысленно:
    получается гребёнка или пальмовый лист. Сплошное крыло с острыми
    «перьями» на задней кромке читается как крыло.
    """
    S = c.size

    def P(pts):
        return [(x * S, y * S) for x, y in pts]

    # Передняя кромка: корень -> вершина; задняя кромка возвращается
    # зубцами (перья) к корню.
    c.d.polygon(P([
        (0.270, 0.740),   # корень
        (0.330, 0.545),
        (0.430, 0.385),
        (0.560, 0.278),
        (0.665, 0.245),   # вершина крыла
        (0.855, 0.330),   # перо 1
        (0.735, 0.400),   # выемка (неглубокая: рваный край читался как пила)
        (0.880, 0.470),   # перо 2
        (0.745, 0.535),   # выемка
        (0.855, 0.612),   # перо 3
        (0.715, 0.648),   # выемка
        (0.775, 0.735),   # перо 4
        (0.620, 0.715),   # выемка
        (0.630, 0.810),   # перо 5
        (0.450, 0.760),
        (0.395, 0.815),   # перо 6
    ]), fill=255)


# --------------------------------------------------------------------------
# Вариант 4: роза ветров с крылом
# --------------------------------------------------------------------------

def draw_compass(c):
    """Компас (карта уже есть в приборе) + крыло вестника."""
    cx, cy, r = 0.47, 0.54, 0.280
    c.circle(cx, cy, r, 0.048)
    c.circle(cx, cy, r * 0.60, 0.034)
    # четыре луча-стрелки: север длиннее
    for ang, ln in ((90, 0.185), (0, 0.115), (180, 0.115), (270, 0.105)):
        a = math.radians(ang)
        # остриё
        tip = (cx + math.cos(a) * ln, cy - math.sin(a) * ln)
        # основание стрелки — два плеча
        for da in (0.42, -0.42):
            b = a + math.pi + da
            base = (cx + math.cos(b) * ln * 0.34, cy - math.sin(b) * ln * 0.34)
            c.line([base, tip], 0.038)
    # центр
    c.disc(cx, cy, 0.022)
    # крыло справа сверху, примыкает к ободу
    for dx, dy, th in ((0.175, -0.085, 0.040),
                       (0.150, -0.010, 0.035),
                       (0.110, 0.055, 0.031)):
        x0, y0 = 0.695, 0.415 + (dx - 0.175) * 0.0
        c.line([(x0, y0), (x0 + dx, y0 + dy)], th)


# --------------------------------------------------------------------------
# Вариант 5: вышка + маршрут вместо волн
# --------------------------------------------------------------------------

def draw_tower_route(c):
    """Сохраняет узнаваемость «узел связи», но вместо иконки оператора —
    ломаная линия маршрута (как трек на карте прибора)."""
    # мачта: две ноги и стяжки
    c.line([(0.40, 0.88), (0.485, 0.30)], 0.044)
    c.line([(0.60, 0.88), (0.515, 0.30)], 0.044)
    # поперечины
    for t in (0.36, 0.50, 0.64, 0.78):
        y = 0.30 + (t - 0.30) * (0.88 - 0.30) / (0.88 - 0.30)
        xl = 0.485 - (0.485 - 0.40) * (y - 0.30) / (0.88 - 0.30)
        xr = 0.515 + (0.60 - 0.515) * (y - 0.30) / (0.88 - 0.30)
        c.line([(xl, y), (xr, y)], 0.030)
        # диагональ-раскос
        if t < 0.78:
            y2 = y + (0.88 - 0.30) * 0.14
            xl2 = 0.485 - (0.485 - 0.40) * (y2 - 0.30) / (0.88 - 0.30)
            c.line([(xl, y), (xl2, y2)], 0.024)
    # верхняя точка-антенна
    c.disc(0.50, 0.255, 0.036)
    # Дуги сигнала — как в нынешнем логотипе, но только сверху: полные
    # круги вокруг мачты превращали картинку в «иконку оператора».
    c.arc(0.50, 0.255, 0.170, 200, 340, 0.040)
    c.arc(0.50, 0.255, 0.245, 205, 335, 0.036)
    # Маршрут: трек к точке на карте, уходит вправо-вниз от основания.
    pts = [(0.175, 0.895), (0.315, 0.845), (0.435, 0.900), (0.600, 0.880), (0.790, 0.905)]
    c.line(pts, 0.038)
    # POI на конце маршрута
    c.disc(0.790, 0.905, 0.046)
    # Начало маршрута
    c.disc(0.175, 0.895, 0.030)


VARIANTS = [
    ("variant-1-caduceus", "Кадуцей", "Жезл Гермеса: прямое попадание в миф, "
                                      "узнаётся мгновенно", draw_caduceus),
    ("variant-2-helmet", "Крылатый шлем", "Петас — шлем вестника. Компактный "
                                          "профиль, хорошо в квадрате", draw_helmet),
    ("variant-3-wing", "Крыло-вестник", "Одно крыло, строгая геометрия: "
                                        "скорость вести, без лишних символов", draw_wing),
    ("variant-4-compass", "Роза ветров с крылом", "Путь + связь: перекликается "
                                                  "с картой в приборе", draw_compass),
    ("variant-5-tower-route", "Вышка и маршрут", "Привычная мачта, но волны "
                                                 "заменены треком маршрута", draw_tower_route),
]


# --------------------------------------------------------------------------
# Сборка картинок
# --------------------------------------------------------------------------

def render_mask(draw_fn, px, accent=None, bg=None):
    """Отрисовать вариант в квадрат px×px. accent/bg — для превью на экране."""
    from PIL import Image

    n = px * SUPERSAMPLE
    c = Canvas(n)
    draw_fn(c)
    mask = c.result()
    if bg is None:
        return mask
    out = Image.new("RGB", mask.size, bg)
    color = Image.new("RGB", mask.size, accent)
    out.paste(color, (0, 0), mask)
    return out


def crop_to_content(img, pad=6):
    """Обрезать по контуру: маска логотипа не должна тащить пустые поля."""
    bbox = img.getbbox()
    if bbox:
        l, t, r, b = bbox
        return img.crop((max(0, l - pad), max(0, t - pad),
                         min(img.width, r + pad), min(img.height, b + pad)))
    return img


def fit(img, height):
    """Масштабировать под нужную высоту (как TARGET_H в make_logo.py)."""
    from PIL import Image

    w = max(1, round(img.width * height / img.height))
    return img.resize((w, height), Image.Resampling.LANCZOS)


def boot_screen(variant_font, draw_fn, path):
    """Схема заставки 480x320 с логотипом конкретного варианта.

    Повторяет GermesUI::showBoot: лого 132 px в акценте темы, название
    шрифтом «big», подзаголовок, прогресс-бар, статус, версия.
    """
    from PIL import Image, ImageDraw

    W, H = 480, 320
    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)

    logo = render_mask(draw_fn, BOOT_LOGO_H, accent=ACCENT, bg=BG)
    logo = fit(crop_to_content(logo.convert("L")), BOOT_LOGO_H)
    logo_rgb = Image.new("RGB", logo.size, ACCENT)
    # собираем: маска -> акцент на фоне экрана
    mask = logo
    tinted = Image.new("RGB", mask.size, ACCENT)
    logo_img = Image.new("RGB", mask.size, BG)
    logo_img.paste(tinted, (0, 0), mask)

    f_big = font(30, True)
    f_norm = font(13)
    f_small = font(11)

    # вертикальный стек по центру: лого, название, подзаголовок, бар, статус, версия
    gap = 6
    lines = [("name", f_big, "ПТП «ГЕРМЕС»"),
             ("sub", f_small, "тактический планшет"),
             ("bar", None, ""),
             ("status", f_small, "Запуск..."),
             ("ver", f_small, "прошивка 2.0.0.ZI")]
    heights = [logo_img.height, 34, 16, 10 + 8, 16, 14]
    total = sum(heights) + gap * (len(heights) - 1)
    y = max(8, (H - total) // 2)

    img.paste(logo_img, ((W - logo_img.width) // 2, y))
    y += logo_img.height + gap

    d.text((W // 2, y), "ПТП «ГЕРМЕС»", font=f_big, fill=ACCENT, anchor="ma")
    y += heights[1] + gap
    d.text((W // 2, y), "тактический планшет", font=f_small, fill=DIM, anchor="ma")
    y += heights[2] + gap

    bw = 300
    d.rectangle([(W - bw) // 2, y, (W + bw) // 2, y + 10], fill=PANEL)
    d.rectangle([(W - bw) // 2, y, (W - bw) // 2 + int(bw * 0.25), y + 10], fill=ACCENT)
    y += heights[3] + gap

    d.text((W // 2, y), "Запуск...", font=f_small, fill=DIM, anchor="ma")
    y += heights[4] + gap
    d.text((W // 2, y), "прошивка 2.0.0.ZI", font=f_small, fill=DIM, anchor="ma")

    img.save(path)
    return path


def readability_sheet(path):
    """Все варианты x все темы, в настоящем размере заставки (132 px).

    Смысл: маска красится в акцент темы, а акценты очень разные (золото,
    тёмно-коричневый, красный, зелёный, хаки, фосфор). Тёмно-коричневый
    (тема «Болотная», 0x5A4A1A) — худший случай контраста, поэтому проверять
    надо именно на нём.
    """
    from PIL import Image, ImageDraw

    themes = [("Ночная", (13, 15, 12), (215, 160, 33)),
              ("Болотная", (18, 20, 14), (90, 74, 26)),
              ("Красная", (16, 12, 12), (192, 57, 43)),
              ("Зелёная", (12, 16, 12), (184, 193, 26)),
              ("Песочная", (20, 18, 14), (138, 154, 91)),
              ("Фосфор", (10, 14, 10), (9, 184, 15))]

    # Ширина ячейки — по самому широкому логотипу, иначе оно вылезает за рамку.
    widest = 0
    masks = []
    for slug, title, desc, fn in VARIANTS:
        mk = fit(crop_to_content(render_mask(fn, BOOT_LOGO_H)), BOOT_LOGO_H)
        masks.append((title, mk))
        widest = max(widest, mk.width)
    cell_w = widest + 28
    row_h = BOOT_LOGO_H + 40
    W = cell_w * len(themes) + 20
    H = row_h * len(masks) + 64

    sheet = Image.new("RGB", (W, H), (8, 9, 7))
    d = ImageDraw.Draw(sheet)
    d.text((10, 10), "Читаемость на шести темах, размер как на заставке "
                     f"(высота {BOOT_LOGO_H} px)", font=font(14, True), fill=TEXT)
    for c, (tname, _bg, acc) in enumerate(themes):
        d.text((10 + c * cell_w + cell_w // 2, 36), tname, font=font(10),
               fill=DIM, anchor="ma")

    for r, (title, mask) in enumerate(masks):
        y = 60 + r * row_h
        d.text((10, y), title, font=font(11, True), fill=TEXT)
        for c, (tname, bg, acc) in enumerate(themes):
            tint = Image.new("RGB", mask.size, acc)
            tile = Image.new("RGB", mask.size, bg)
            tile.paste(tint, (0, 0), mask)
            x0 = 10 + c * cell_w
            d.rectangle([x0 + 4, y + 14, x0 + cell_w - 4, y + row_h - 6], outline=BORDER)
            sheet.paste(tile, (x0 + (cell_w - tile.width) // 2,
                               y + 14 + (row_h - 20 - tile.height) // 2))
    sheet.save(path)
    return path


def main():
    ap = None
    outdir = sys.argv[1] if len(sys.argv) > 1 else OUT
    try:
        from PIL import Image  # noqa: F401
    except ImportError:
        sys.exit("нужен Pillow: pip3 install --break-system-packages pillow")

    os.makedirs(outdir, exist_ok=True)
    made = []
    for slug, title, desc, fn in VARIANTS:
        # Крупная маска в акценте на фоне темы (как на заставке).
        px = 320
        img = render_mask(fn, px, accent=ACCENT, bg=BG)
        p = os.path.join(outdir, slug + ".png")
        img.save(p)
        made.append((p, title, desc, fn))
        print("записал", os.path.relpath(p, ROOT))

    # Заставки с каждым вариантом
    boots = []
    for slug, title, desc, fn in VARIANTS:
        # variant-1-caduceus -> boot-1-caduceus (без двойного «boot»)
        p = os.path.join(outdir, slug.replace("variant-", "boot-") + ".png")
        boot_screen(None, fn, p)
        boots.append(p)
        print("записал", os.path.relpath(p, ROOT))

    # Общий лист: варианты в ряд с подписями + заставки ниже
    from PIL import Image, ImageDraw

    pad = 16
    cell = 340
    sheet_w = pad + len(made) * (cell + pad)
    top_h = 60 + cell + 56
    boot_scale = 0.62
    bw2 = int(480 * boot_scale)
    bh2 = int(320 * boot_scale)
    sheet_h = top_h + 40 + bh2 + pad + 4
    sheet = Image.new("RGB", (max(sheet_w, bw2 * len(boots) + pad * (len(boots) + 1)), sheet_h), (8, 9, 7))
    d = ImageDraw.Draw(sheet)

    d.text((pad, 14), "Логотип ПТП «Гермес»: варианты", font=font(20, True), fill=TEXT)
    d.text((pad, 40), "в цвете акцента темы «Ночная (так)» на фоне экрана; "
                      "в прошивке — A8 маска, красится в акцент текущей темы",
           font=font(11), fill=DIM)

    x = pad
    y = 60
    for p, title, desc, _ in made:
        im = Image.open(p)
        # подложка-«экран»
        d.rounded_rectangle([x - 6, y - 6, x + cell + 6, y + cell + 6], 8,
                            fill=PANEL, outline=BORDER)
        sheet.paste(im, (x + (cell - im.width) // 2, y + (cell - im.height) // 2))
        d.text((x, y + cell + 10), title, font=font(14, True), fill=ACCENT)
        wrap_text(d, desc, x, y + cell + 30, cell, font(10), DIM)
        x += cell + pad

    y2 = top_h + 10
    d.text((pad, y2), "Как это выглядит на заставке (480×320)", font=font(14, True), fill=TEXT)
    y2 += 26
    x = pad
    for p, (slug, title, desc, fn) in zip(boots, made):
        im = Image.open(p).resize((bw2, bh2), Image.Resampling.LANCZOS)
        sheet.paste(im, (x, y2))
        d.rectangle([x, y2, x + bw2 - 1, y2 + bh2 - 1], outline=BORDER)
        x += bw2 + pad

    rd = readability_sheet(os.path.join(outdir, "readability.png"))
    print("читаемость на темах:", os.path.relpath(rd, ROOT))

    sheet_path = os.path.join(ROOT, "docs/LOGO-VARIANTS.png")
    sheet.save(sheet_path)
    print("общий лист:", os.path.relpath(sheet_path, ROOT))


def wrap_text(d, s, x, y, maxw, f, fill):
    """Простой перенос по словам — подписи под вариантами."""
    words = s.split()
    line = ""
    for w in words:
        probe = (line + " " + w).strip()
        if d.textlength(probe, font=f) <= maxw:
            line = probe
        else:
            d.text((x, y), line, font=f, fill=fill)
            y += 13
            line = w
    if line:
        d.text((x, y), line, font=f, fill=fill)


if __name__ == "__main__":
    main()
