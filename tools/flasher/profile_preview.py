"""Presentation helpers mirroring HorizonUI::buildMenu and HorizonIcon.cpp."""
import math
import tkinter as tk
from tkinter import ttk

from desktop_theme import EDGE, TEAL
from service_center.menu_icons import MENU_ICON_ACTIONS, MENU_ICON_LABELS, MENU_ICON_SETS, icon_mask


def draw_menu_icon(canvas, images, style, kind, cx, cy, size, color):
    """Keep each canvas's PhotoImages alive until that canvas is repainted."""
    if style not in MENU_ICON_SETS[1:]:
        legacy_icon(canvas, kind, cx, cy, size, color)
        return
    from PIL import Image, ImageTk
    # Projected tile dimensions are fractional even at 100% desktop scaling.
    pixels = max(1, round(size))
    alpha = icon_mask(style, kind).resize((pixels, pixels), Image.Resampling.LANCZOS)
    bitmap = Image.new("RGBA", alpha.size, color)
    bitmap.putalpha(alpha)
    image = ImageTk.PhotoImage(bitmap, master=canvas)
    images.append(image)
    canvas.create_image(cx, cy, image=image, tags=("menu-bitmap",))


class IconPicker:
    """Compare the same three actions in all sets, using the profile palette."""
    def __init__(self, parent, variable, command):
        self.frame = ttk.Frame(parent)
        self.buttons = {}
        self.samples = {}
        self._images = {}
        self._palette = None
        for column, (style, label) in enumerate(zip(MENU_ICON_SETS, MENU_ICON_LABELS)):
            self.frame.columnconfigure(column, weight=1, uniform="icons")
            card = tk.Frame(self.frame, highlightthickness=1, bd=0)
            card.grid(row=0, column=column, padx=(6 if column else 0, 0), sticky="ew")
            sample = tk.Canvas(card, width=100, height=40, bd=0, highlightthickness=0, cursor="hand2")
            sample.pack(fill="x")
            button = ttk.Radiobutton(card, text=label, value=label, variable=variable, command=command,
                                     style="Icon.TRadiobutton", cursor="hand2", takefocus=True)
            button.pack(fill="x")
            self.buttons[style] = button
            self.samples[style] = sample
            sample.bind("<Button-1>", lambda _e, b=button: b.invoke())
            sample.bind("<Configure>", lambda _e, key=style: self._paint(key))

    def refresh(self, selected, background, accent):
        repaint = self._palette != (background, accent)
        self._palette = background, accent
        for style, sample in self.samples.items():
            color = TEAL if style == selected else EDGE
            sample.master.configure(highlightbackground=color, highlightcolor=color)
            if repaint:
                self._paint(style)

    def _paint(self, style):
        if not self._palette:
            return
        background, accent = self._palette
        canvas = self.samples[style]
        canvas.configure(background=background)
        canvas.delete("all")
        self._images[style] = []
        width = max(canvas.winfo_width(), canvas.winfo_reqwidth())
        step = min(38, width / 3)
        for i, action in enumerate(("group", "chats", "settings")):
            draw_menu_icon(canvas, self._images[style], style, action,
                           width / 2 + (i-1)*step, 20, 24, accent)


def menu_slots(ui, wallet):
    """The firmware packs enabled actions in order, reserving slot 6."""
    slots = [None] * 8
    slots[6] = ("settings", "Настройки")
    free = iter((0, 1, 2, 3, 4, 5, 7))
    for section in sorted(ui.get("homeSections", ()), key=lambda item: item.get("position", 0)):
        action = MENU_ICON_ACTIONS.get(section.get("id"))
        if not section.get("enabled", True) or action in (None, "settings"):
            continue
        slot = next(free, None)
        if slot is None:
            break
        slots[slot] = ("wallet", "Кошелёк") if action == "dossier" and wallet else (
            action, section.get("label", ""))
    if wallet and ("wallet", "Кошелёк") not in slots and None in slots:
        slots[slots.index(None)] = ("wallet", "Кошелёк")
    return slots


def single_line(canvas, text, font, pixels):
    """Use actual Tk font advances including platform fallback fonts."""
    value = " ".join(str(text).splitlines())
    if not isinstance(canvas, getattr(tk, "Canvas", ())):
        return value

    def fits(candidate):
        return int(canvas.tk.call("font", "measure", font, "-displayof", canvas, candidate)) <= pixels - 3

    if fits(value):
        return value
    if not fits("…"):
        return ""
    left, right = 0, len(value)
    while left < right:
        mid = (left + right + 1) // 2
        if fits(value[:mid] + "…"):
            left = mid
        else:
            right = mid - 1
    return value[:left].rstrip() + "…"


def legacy_icon(canvas, kind, cx, cy, size, color):
    """Normalized paths in the firmware's action order, independent of OS glyphs."""
    def path(*xy, stroke=.085, tag=None):
        points = [(cx if i % 2 == 0 else cy) + (v - .5) * size for i, v in enumerate(xy)]
        canvas.create_line(*points, fill=color, width=max(1, stroke * size),
                           capstyle="round", joinstyle="round", tags=(tag,) if tag else ())

    def arc(x, y, radius, start=0, end=360, stroke=.085):
        steps = max(6, (end - start) // 15)
        points = []
        for i in range(steps + 1):
            a = math.radians(start + (end - start) * i / steps)
            points.extend((x + radius * math.cos(a), y + radius * math.sin(a)))
        path(*points, stroke=stroke)

    if kind == "general":
        path(.08,.36, .34,.36, .62,.16, .62,.84, .34,.64, .08,.64, .08,.36)
        path(.30,.64, .30,.88)
        arc(.56, .5, .30, -32, 32, .06)
        arc(.56, .5, .44, -30, 30, .06)
    elif kind == "group":
        path(.50,.14, .594,.404, .878,.404, .648,.568, .734,.83, .50,.668,
             .266,.83, .352,.568, .122,.404, .406,.404, .50,.14)
    elif kind == "announce":
        path(.2,.9, .2,.14, .82,.14, .64,.34, .82,.54, .2,.54)
        arc(.2, .1, .05)
    elif kind == "contacts":
        arc(.35, .3, .13)
        arc(.35, .82, .27, 190, 350)
        arc(.7, .36, .10, stroke=.07)
        arc(.7, .8, .20, 200, 340, .07)
    elif kind == "chats":
        path(.08,.2, .70,.2, .70,.6, .08,.6, .08,.2)
        path(.22,.6, .22,.78, .4,.6)
        path(.62,.2, .86,.2, .86,.72, .72,.72, stroke=.07)
    elif kind == "dossier":
        path(.2,.1, .8,.1, .8,.9, .2,.9, .2,.1)
        for y, x in ((.32, .68), (.46, .68), (.60, .56)):
            path(.32, y, x, y, stroke=.07)
    elif kind == "wallet":
        path(.1,.28, .9,.28, .9,.82, .1,.82, .1,.28)
        path(.1,.4, .9,.4, stroke=.07)
        path(.6,.48, .84,.48, .84,.66, .6,.66, .6,.48, stroke=.07)
    elif kind == "settings":
        arc(.5, .5, .26)
        arc(.5, .5, .09, stroke=.07)
        for i in range(8):
            x, y = math.cos(i * math.pi / 4), math.sin(i * math.pi / 4)
            path(.5 + .28*x, .5 + .28*y, .5 + .42*x, .5 + .42*y, stroke=.11)
    elif kind == "maps":
        path(.08,.24, .36,.14, .64,.26, .92,.14, .92,.78, .64,.88, .36,.76, .08,.88, .08,.24)
        path(.36,.14, .36,.76, stroke=.05)
        path(.64,.26, .64,.88, stroke=.05)
    elif kind == "battery":
        path(.08,.3, .8,.3, .8,.7, .08,.7, .08,.3)
        path(.86,.42, .86,.58)
        for x in (.18, .30, .42):
            path(x,.4, x,.6)
    elif kind == "radio":
        path(.36,.86, .64,.86)
        path(.50,.86, .50,.4)
        arc(.5, .34, .07)
        arc(.5, .34, .2, -60, 60, .06)
        arc(.5, .34, .32, -50, 50, .06)
    elif kind == "home":
        path(.08,.47, .50,.11, .92,.47, stroke=.09, tag="home-icon")
        path(.20,.37, .20,.87, .40,.87, .40,.58, .60,.58, .60,.87, .80,.87, .80,.37,
             stroke=.09, tag="home-icon")
    elif kind == "edit":
        path(.14,.84, .2,.62, .72,.1, .9,.28, .38,.8, .14,.84)
        path(.6,.22, .78,.4)
