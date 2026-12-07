#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Horizon Service Center — first interactive profile-editor MVP."""
from __future__ import annotations

import copy
import re
import sys
from pathlib import Path
import tkinter as tk
from tkinter import ttk, messagebox, simpledialog, colorchooser, filedialog

ROOT = Path(getattr(sys, "_MEIPASS", Path(__file__).resolve().parents[2]))
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from profile_store import (  # noqa: E402
    BUILTIN_DIR, USER_PROFILE_DIR, ProfileStoreError, display_name, list_profile_files,
    load_profile, new_profile_from, save_user_profile
)
from tools.profile.validate_profile import validate_profile  # noqa: E402


class HorizonServiceCenter(tk.Tk):
    """Desktop editor for Horizon OS product profiles.

    This first milestone edits menu labels, theme colors, dossier templates,
    network defaults, and startup branding. Map Studio and device operations
    are shown as planned workspaces and are deliberately not advertised as live.
    """

    def __init__(self):
        super().__init__()
        self.title("Horizon Service Center")
        self.geometry("1420x900")
        self.minsize(1120, 720)
        self.configure(bg="#171a1f")

        self.profile = None
        self.profile_path: Path | None = None
        self.pending_logo: Path | None = None
        self.dirty = False
        self._loading = False
        self.player_vars = {}
        self.selected_section_id = None
        self.theme_rows = {}
        self.dossier_views = {}
        self.network_vars = {}

        self._init_style()
        self._build_layout()
        self._refresh_profile_list()
        if self.profile_paths:
            self._load_profile(self.profile_paths[0])

    def _init_style(self):
        style = ttk.Style(self)
        try:
            style.theme_use("clam")
        except tk.TclError:
            pass
        style.configure(".", font=("Segoe UI", 10), background="#20252c", foreground="#e7edf3")
        style.configure("TFrame", background="#20252c")
        style.configure("TLabel", background="#20252c", foreground="#e7edf3")
        style.configure("Muted.TLabel", background="#20252c", foreground="#9ca9b7")
        style.configure("Header.TLabel", background="#171a1f", foreground="#f2f5f8",
                        font=("Segoe UI Semibold", 15))
        style.configure("Title.TLabel", background="#20252c", foreground="#f2f5f8",
                        font=("Segoe UI Semibold", 12))
        style.configure("TButton", padding=(9, 6), background="#303944", foreground="#f2f5f8")
        style.map("TButton", background=[("active", "#405061"), ("disabled", "#262b31")])
        style.configure("Accent.TButton", background="#b98527", foreground="#111820",
                        font=("Segoe UI Semibold", 10))
        style.map("Accent.TButton", background=[("active", "#d9a83b")])
        style.configure("TNotebook", background="#20252c", borderwidth=0)
        style.configure("TNotebook.Tab", padding=(14, 9), background="#2a313a", foreground="#cbd5df")
        style.map("TNotebook.Tab", background=[("selected", "#3a4653")],
                  foreground=[("selected", "#ffffff")])
        style.configure("Treeview", background="#1d232a", fieldbackground="#1d232a",
                        foreground="#e7edf3", rowheight=27, borderwidth=0)
        style.configure("Treeview.Heading", background="#303944", foreground="#eef2f6",
                        font=("Segoe UI Semibold", 9))
        style.map("Treeview", background=[("selected", "#42546a")])
        style.configure("TEntry", fieldbackground="#171c22", foreground="#f2f5f8")
        style.configure("TCombobox", fieldbackground="#171c22", foreground="#f2f5f8")
        style.configure("TSpinbox", fieldbackground="#171c22", foreground="#f2f5f8")

    def _build_layout(self):
        header = tk.Frame(self, bg="#171a1f", height=58)
        header.pack(fill="x")
        header.pack_propagate(False)
        tk.Label(header, text="HORIZON", bg="#171a1f", fg="#d7a021",
                 font=("Segoe UI Black", 18)).pack(side="left", padx=(22, 8), pady=10)
        tk.Label(header, text="SERVICE CENTER", bg="#171a1f", fg="#edf2f7",
                 font=("Segoe UI Semibold", 15)).pack(side="left", pady=12)
        tk.Label(header, text="PROFILE DESIGNER  ·  DEVICE TOOLS", bg="#171a1f",
                 fg="#788695", font=("Segoe UI", 9)).pack(side="left", padx=20, pady=17)
        self.status_var = tk.StringVar(value="Выбери профиль для редактирования")
        tk.Label(header, textvariable=self.status_var, bg="#171a1f", fg="#aebac7",
                 font=("Segoe UI", 9)).pack(side="right", padx=18)
        ttk.Button(header, text="Проверить", command=self.validate_current).pack(side="right", padx=5)
        ttk.Button(header, text="Сохранить профиль", style="Accent.TButton",
                   command=self.save_current).pack(side="right", padx=10)

        body = ttk.Panedwindow(self, orient="horizontal")
        body.pack(fill="both", expand=True, padx=12, pady=(0, 12))

        sidebar = ttk.Frame(body, padding=12)
        sidebar.configure(width=280)
        body.add(sidebar, weight=0)
        ttk.Label(sidebar, text="БИБЛИОТЕКА ПРОФИЛЕЙ", style="Title.TLabel").pack(anchor="w", pady=(2, 8))
        ttk.Label(sidebar, text="Встроенные профили — шаблоны. Изменения сохраняются в отдельную пользовательскую копию.",
                  style="Muted.TLabel", wraplength=245, justify="left").pack(anchor="w", pady=(0, 10))
        self.profile_tree = ttk.Treeview(sidebar, columns=("id",), show="tree")
        self.profile_tree.pack(fill="both", expand=True)
        self.profile_tree.bind("<<TreeviewSelect>>", self._on_profile_select)
        btns = ttk.Frame(sidebar)
        btns.pack(fill="x", pady=(10, 0))
        ttk.Button(btns, text="Новый", command=self.new_profile).pack(side="left", fill="x", expand=True)
        ttk.Button(btns, text="Копия", command=self.duplicate_profile).pack(side="left", fill="x", expand=True, padx=4)
        ttk.Button(btns, text="Обновить", command=self._refresh_profile_list).pack(side="left", fill="x", expand=True)
        ttk.Label(sidebar, text="Профиль не прошивается в устройство: это отдельный пакет настроек Horizon OS.",
                  style="Muted.TLabel", wraplength=245, justify="left").pack(anchor="w", pady=(12, 0))

        main = ttk.Frame(body, padding=(8, 0, 0, 0))
        body.add(main, weight=1)
        self.profile_title = ttk.Label(main, text="Профиль не выбран", style="Title.TLabel")
        self.profile_title.pack(anchor="w", pady=(8, 9))
        self.tabs = ttk.Notebook(main)
        self.tabs.pack(fill="both", expand=True)

        self.screen_tab = ttk.Frame(self.tabs, padding=10)
        self.theme_tab = ttk.Frame(self.tabs, padding=12)
        self.dossier_tab = ttk.Frame(self.tabs, padding=12)
        self.network_tab = ttk.Frame(self.tabs, padding=12)
        self.startup_tab = ttk.Frame(self.tabs, padding=12)
        self.map_tab = ttk.Frame(self.tabs, padding=18)
        self.device_tab = ttk.Frame(self.tabs, padding=18)
        for frame, label in [
            (self.screen_tab, "ЭКРАН"), (self.theme_tab, "ТЕМЫ"),
            (self.dossier_tab, "ДОСЬЕ"), (self.network_tab, "СЕТЬ"),
            (self.startup_tab, "ЗАСТАВКА"), (self.map_tab, "КАРТЫ"),
            (self.device_tab, "УСТРОЙСТВО")
        ]:
            self.tabs.add(frame, text=label)

        self._build_screen_editor()
        self._build_theme_editor()
        self._build_dossier_editor()
        self._build_network_editor()
        self._build_startup_editor()
        self._build_future_tab(self.map_tab, "КАРТОГРАФИЧЕСКАЯ СТУДИЯ",
                               "Будет перенесён полноценный редактор карт: несколько карт и вкладок, геопривязка, "
                               "слои точек, проверка пакета и безопасная запись данных. Сейчас исходные редакторы "
                               "Horizon Map Studio и Hermes Map Editor ещё не объединены.")
        self._build_future_tab(self.device_tab, "ОБСЛУЖИВАНИЕ УСТРОЙСТВА",
                               "USB-диагностика, определение аппаратной ревизии, резервное копирование, "
                               "установка Horizon OS и восстановление будут включены после реализации общего "
                               "сервисного протокола. В этой версии прошивка устройства не выполняется.")

    def _build_screen_editor(self):
        split = ttk.Panedwindow(self.screen_tab, orient="horizontal")
        split.pack(fill="both", expand=True)
        preview = ttk.Frame(split, padding=6)
        inspector = ttk.Frame(split, padding=12)
        split.add(preview, weight=3)
        split.add(inspector, weight=2)
        ttk.Label(preview, text="ПРЕДПРОСМОТР ПДА · 3.5″ · КНИЖНАЯ ОРИЕНТАЦИЯ",
                  style="Title.TLabel").pack(anchor="w", pady=(0, 8))
        self.screen_canvas = tk.Canvas(preview, width=390, height=540, bg="#15191e",
                                       highlightthickness=0)
        self.screen_canvas.pack(fill="both", expand=True)
        ttk.Label(inspector, text="РЕДАКТОР ЭЛЕМЕНТА", style="Title.TLabel").pack(anchor="w")
        ttk.Label(inspector, text="Нажми на плитку в макете ПДА. Подпись изменится в профиле, "
                                   "а предпросмотр обновится сразу.", style="Muted.TLabel",
                  wraplength=360, justify="left").pack(anchor="w", pady=(6, 14))
        self.selected_section_var = tk.StringVar(value="Ничего не выбрано")
        ttk.Label(inspector, textvariable=self.selected_section_var,
                  font=("Segoe UI Semibold", 11)).pack(anchor="w", pady=(0, 8))
        self.section_label_var = tk.StringVar()
        self.section_label_entry = ttk.Entry(inspector, textvariable=self.section_label_var)
        self.section_label_entry.pack(fill="x", pady=(0, 8))
        self.apply_section_btn = ttk.Button(inspector, text="Применить подпись",
                                            command=self.apply_section_label)
        self.apply_section_btn.pack(anchor="w")
        self.settings_lock_var = tk.StringVar(value="Пункт «Настройки» принадлежит Horizon OS и не редактируется.")
        ttk.Label(inspector, textvariable=self.settings_lock_var, style="Muted.TLabel",
                  wraplength=360, justify="left").pack(anchor="w", pady=(18, 0))
        self._render_screen()

    def _theme(self) -> dict:
        if not self.profile:
            return {}
        themes = self.profile.get("themes", [])
        active = self.profile.get("activeThemeId")
        for theme in themes:
            if theme.get("id") == active:
                return theme
        return themes[0] if themes else {}

    def _section_tiles(self):
        sections = list(self.profile.get("navigation", {}).get("sections", []))
        settings = {"id": "settings", "label": "Настройки", "iconId": "settings"}
        position = self.profile.get("navigation", {}).get("settingsPosition", 6)
        position = max(0, min(position, len(sections)))
        sections.insert(position, settings)
        return sections

    def _render_screen(self):
        if not self.profile or not hasattr(self, "screen_canvas"):
            return
        c = self.screen_canvas
        c.delete("all")
        theme = self._theme().get("colors", {})
        bg = theme.get("bg", "#0D0F0C")
        panel = theme.get("panel", "#181B16")
        border = theme.get("border", "#665940")
        accent = theme.get("accent", "#D7A021")
        text = theme.get("text", "#E8E0C8")
        dim = theme.get("textDim", "#B8B09C")
        header_bg = theme.get("headerBg", panel)
        sw, sh = 260, 390
        sx, sy = 55, 60
        c.create_round_rect = None
        c.create_rectangle(sx-11, sy-13, sx+sw+11, sy+sh+13,
                            fill="#080a0d", outline="#5c6873", width=2)
        c.create_rectangle(sx, sy, sx+sw, sy+sh, fill=bg, outline=border, width=1)
        c.create_rectangle(sx, sy, sx+sw, sy+19, fill=header_bg, outline="")
        c.create_text(sx+10, sy+10, text="12:45  ·  LoRa", anchor="w",
                      fill=dim, font=("Segoe UI", 8))
        c.create_text(sx+sw-10, sy+10, text="▰  87%", anchor="e",
                      fill=dim, font=("Segoe UI", 8))

        dossier = self.profile.get("dossier", {})
        defaults = dossier.get("defaultPlayer", {})
        rank = next((x.get("label", "") for x in dossier.get("rankProfiles", [])
                     if x.get("id") == defaults.get("rankProfileId")), "")
        group = next((x.get("name", "") for x in dossier.get("groups", [])
                      if x.get("id") == defaults.get("groupId")), "")
        call = defaults.get("callsign", "Позывной")
        c.create_rectangle(sx, sy+19, sx+sw, sy+53, fill=header_bg, outline="")
        c.create_text(sx+10, sy+36, text=f'"{call}" // {group} // {rank}',
                      anchor="w", fill=accent, font=("Consolas", 8), width=sw-20)

        tiles = self._section_tiles()
        top = sy+59
        gap = 6
        pad = 7
        tile_w = (sw - pad*2 - gap) / 2
        tile_h = (sh - (top-sy) - 13 - gap*3 - pad) / 4
        icons = {"general_chat":"◉","group_chat":"◆","announcements":"!","contacts":"◎",
                 "open_chats":"▤","dossier":"▣","settings":"⚙","map":"⌖"}
        for i, tile in enumerate(tiles[:8]):
            row, col = divmod(i, 2)
            x1 = sx+pad+col*(tile_w+gap)
            y1 = top+row*(tile_h+gap)
            x2, y2 = x1+tile_w, y1+tile_h
            section_id = tile.get("id", "unknown")
            selected = section_id == self.selected_section_id
            c.create_rectangle(x1, y1, x2, y2, fill=panel,
                               outline=accent if selected else border,
                               width=2 if selected else 1,
                               tags=("tile", "tile_"+section_id))
            c.create_text((x1+x2)/2, y1+tile_h*0.36,
                          text=icons.get(tile.get("iconId"), "•"),
                          fill=accent, font=("Segoe UI Symbol", 18),
                          tags=("tile_"+section_id,))
            c.create_text((x1+x2)/2, y1+tile_h*0.72,
                          text=tile.get("label", ""), fill=text,
                          font=("Segoe UI", 9), width=tile_w-8,
                          tags=("tile_"+section_id,))
            c.tag_bind("tile_"+section_id, "<Button-1>",
                       lambda event, sid=section_id: self.select_section(sid))
            c.tag_bind("tile_"+section_id, "<Enter>",
                       lambda event: c.configure(cursor="hand2"))
            c.tag_bind("tile_"+section_id, "<Leave>",
                       lambda event: c.configure(cursor=""))
        c.create_text(sx+sw/2, sy+sh-5, text="HORIZON OS  ·  PROFILE PREVIEW",
                      fill=dim, font=("Segoe UI", 7))

    def select_section(self, section_id: str):
        self.selected_section_id = section_id
        tile = next((x for x in self._section_tiles() if x.get("id") == section_id), None)
        if not tile:
            return
        if section_id == "settings":
            self.selected_section_var.set("Настройки · фиксированный раздел OS")
            self.section_label_var.set("Настройки")
            self.section_label_entry.state(["disabled"])
            self.apply_section_btn.state(["disabled"])
            self.settings_lock_var.set("Настройки нельзя переименовать, удалить или переместить профилем.")
        else:
            self.selected_section_var.set(f'Раздел: {section_id}')
            self.section_label_var.set(tile.get("label", ""))
            self.section_label_entry.state(["!disabled"])
            self.apply_section_btn.state(["!disabled"])
            self.settings_lock_var.set("Иконки являются частью интерфейса Horizon OS; здесь настраивается подпись.")
        self._render_screen()

    def apply_section_label(self):
        if not self.profile or not self.selected_section_id or self.selected_section_id == "settings":
            return
        label = self.section_label_var.get().strip()
        if not label or len(label) > 24:
            messagebox.showwarning("Подпись раздела", "Подпись должна содержать от 1 до 24 символов.", parent=self)
            return
        for section in self.profile["navigation"]["sections"]:
            if section.get("id") == self.selected_section_id:
                section["label"] = label
                break
        self._set_dirty()
        self._render_screen()

    def _build_theme_editor(self):
        split = ttk.Panedwindow(self.theme_tab, orient="horizontal")
        split.pack(fill="both", expand=True)
        left = ttk.Frame(split, padding=6)
        right = ttk.Frame(split, padding=12)
        split.add(left, weight=1)
        split.add(right, weight=3)
        ttk.Label(left, text="ЦВЕТОВЫЕ ПРОФИЛИ", style="Title.TLabel").pack(anchor="w", pady=(0, 8))
        self.theme_tree = ttk.Treeview(left, columns=("id",), show="tree", height=16)
        self.theme_tree.pack(fill="both", expand=True)
        self.theme_tree.bind("<<TreeviewSelect>>", self._on_theme_select)
        theme_buttons = ttk.Frame(left)
        theme_buttons.pack(fill="x", pady=8)
        ttk.Button(theme_buttons, text="Добавить", command=self.add_theme).pack(side="left", fill="x", expand=True)
        ttk.Button(theme_buttons, text="Удалить", command=self.delete_theme).pack(side="left", fill="x", expand=True, padx=(5,0))
        ttk.Label(right, text="ПАЛИТРА ТЕМЫ", style="Title.TLabel").pack(anchor="w")
        ttk.Label(right, text="Каждый цвет имеет смысловой токен. Изменения видны в макете ПДА.",
                  style="Muted.TLabel").pack(anchor="w", pady=(4, 12))
        self.theme_name_var = tk.StringVar()
        row = ttk.Frame(right)
        row.pack(fill="x", pady=(0, 10))
        ttk.Label(row, text="Название темы", width=18).pack(side="left")
        name_entry = ttk.Entry(row, textvariable=self.theme_name_var)
        name_entry.pack(side="left", fill="x", expand=True)
        name_entry.bind("<KeyRelease>", self._apply_theme_name)
        self.theme_color_frame = ttk.Frame(right)
        self.theme_color_frame.pack(fill="both", expand=True)
        self._refresh_theme_editor()

    def _refresh_theme_editor(self):
        if not self.profile or not hasattr(self, "theme_tree"):
            return
        self.theme_tree.delete(*self.theme_tree.get_children())
        for theme in self.profile.get("themes", []):
            self.theme_tree.insert("", "end", iid=theme["id"], text=theme.get("name", theme["id"]))
        current = self.profile.get("activeThemeId")
        if current in [x["id"] for x in self.profile.get("themes", [])]:
            self.theme_tree.selection_set(current)
            self.theme_tree.see(current)
            self._show_theme(current)
        self._render_screen()

    def _on_theme_select(self, _event=None):
        selected = self.theme_tree.selection()
        if not selected:
            return
        self.profile["activeThemeId"] = selected[0]
        self._show_theme(selected[0])
        self._set_dirty()
        self._render_screen()

    def _show_theme(self, theme_id):
        theme = next((x for x in self.profile.get("themes", []) if x.get("id") == theme_id), None)
        if not theme:
            return
        self.theme_name_var.set(theme.get("name", ""))
        for child in self.theme_color_frame.winfo_children():
            child.destroy()
        labels = {
            "bg":"Фон экрана", "panel":"Панель", "panel2":"Вложенная панель",
            "border":"Рамка", "accent":"Акцент", "accentText":"Текст на акценте",
            "text":"Основной текст", "textDim":"Приглушённый текст",
            "incoming":"Входящие сообщения", "outgoing":"Исходящие сообщения",
            "danger":"Опасность", "dangerText":"Текст опасности", "dangerFg":"Предупреждение",
            "ok":"Успех", "headerBg":"Верхняя панель", "tileEnd":"Второй тон плитки"
        }
        colors = theme.setdefault("colors", {})
        for key in list(colors):
            value = colors[key]
            if key not in labels:
                continue
            row = ttk.Frame(self.theme_color_frame)
            row.pack(fill="x", pady=3)
            ttk.Label(row, text=labels[key], width=22).pack(side="left")
            swatch = tk.Button(row, text=value.upper(), bg=value, fg=self._contrast(value),
                               activebackground=value, relief="flat", width=16,
                               command=lambda k=key: self._pick_theme_color(theme_id, k))
            swatch.pack(side="left", padx=(8, 0))
        self._render_screen()

    @staticmethod
    def _contrast(hex_color):
        try:
            value = hex_color.lstrip("#")
            r, g, b = (int(value[i:i+2],16) for i in (0,2,4))
            return "#111111" if (r*299+g*587+b*114)/1000 > 145 else "#ffffff"
        except Exception:
            return "#ffffff"

    def _pick_theme_color(self, theme_id, key):
        theme = next((x for x in self.profile.get("themes", []) if x.get("id") == theme_id), None)
        if not theme:
            return
        current = theme["colors"].get(key, "#000000")
        chosen = colorchooser.askcolor(color=current, title="Выбрать цвет", parent=self)
        if chosen and chosen[1]:
            theme["colors"][key] = chosen[1].upper()
            self._set_dirty()
            self._show_theme(theme_id)

    def _apply_theme_name(self, _event=None):
        selected = self.theme_tree.selection()
        if not selected:
            return
        theme = next((x for x in self.profile.get("themes", []) if x.get("id") == selected[0]), None)
        if theme:
            name = self.theme_name_var.get().strip()
            if name:
                theme["name"] = name[:32]
                self.theme_tree.item(selected[0], text=theme["name"])
                self._set_dirty()

    def add_theme(self):
        if not self.profile:
            return
        source = self._theme()
        if not source:
            return
        used = {x["id"] for x in self.profile["themes"]}
        number = 1
        while f"custom-theme-{number}" in used:
            number += 1
        item = copy.deepcopy(source)
        item["id"] = f"custom-theme-{number}"
        item["name"] = f"Новая тема {number}"
        self.profile["themes"].append(item)
        self.profile["activeThemeId"] = item["id"]
        self._set_dirty()
        self._refresh_theme_editor()
        self.theme_tree.selection_set(item["id"])

    def delete_theme(self):
        selected = self.theme_tree.selection()
        if not selected or len(self.profile.get("themes", [])) <= 1:
            return
        if not messagebox.askyesno("Удалить тему", "Удалить выбранную цветовую тему?", parent=self):
            return
        theme_id = selected[0]
        self.profile["themes"] = [x for x in self.profile["themes"] if x["id"] != theme_id]
        if self.profile.get("activeThemeId") == theme_id:
            self.profile["activeThemeId"] = self.profile["themes"][0]["id"]
        self._set_dirty()
        self._refresh_theme_editor()

    def _build_dossier_editor(self):
        ttk.Label(self.dossier_tab, text="ПРОФИЛИ ДОСТУПА, ГРУППЫ И ТИПЫ ТОЧЕК",
                  style="Title.TLabel").pack(anchor="w", pady=(0, 8))
        ttk.Label(self.dossier_tab, text="Права хранятся как стабильные permission ID; wireCode задаёт сетевой код, "
                                        "а не уровень доступа.", style="Muted.TLabel").pack(anchor="w", pady=(0, 10))
        nb = ttk.Notebook(self.dossier_tab)
        nb.pack(fill="both", expand=True)
        self._build_dossier_table(nb, "rankProfiles", "Звания / доступ", ("id","label","wireCode","level","permissions"))
        self._build_dossier_table(nb, "groups", "Группы", ("id","name","wireCode","networkTag"))
        self._build_dossier_table(nb, "poiTypes", "Типы точек", ("id","label","wireCode"))

        defaults = ttk.LabelFrame(self.dossier_tab, text="Профиль игрока по умолчанию", padding=10)
        defaults.pack(fill="x", pady=(10,0))
        for key,label in [("characterName","Имя персонажа"),("callsign","Позывной")]:
            var=tk.StringVar()
            var.trace_add("write",self._on_form_change)
            self.player_vars[key]=var
            ttk.Label(defaults,text=label,width=19).grid(row=0 if key=="characterName" else 1,column=0,sticky="w",pady=4)
            ttk.Entry(defaults,textvariable=var,width=28).grid(row=0 if key=="characterName" else 1,column=1,sticky="ew",pady=4)
        self.player_vars["rankProfileId"]=tk.StringVar()
        self.player_vars["groupId"]=tk.StringVar()
        for row,key,label in [(0,"rankProfileId","Профиль доступа"),(1,"groupId","Группа")]:
            ttk.Label(defaults,text=label,width=19).grid(row=row,column=2,sticky="w",padx=(16,0),pady=4)
            combo=ttk.Combobox(defaults,textvariable=self.player_vars[key],state="readonly",width=22)
            combo.grid(row=row,column=3,sticky="ew",pady=4)
            combo.bind("<<ComboboxSelected>>",self._on_form_change)
            self.player_vars[key+"_widget"]=combo
        editable=ttk.Frame(defaults)
        editable.grid(row=2,column=0,columnspan=4,sticky="w",pady=(8,0))
        for key,label in [("characterName","Имя"),("callsign","Позывной"),("rankProfile","Профиль доступа"),("group","Группа")]:
            var=tk.BooleanVar(value=True)
            var.trace_add("write",self._on_form_change)
            self.player_vars["editable."+key]=var
            ttk.Checkbutton(editable,text="Можно менять: "+label,variable=var).pack(side="left",padx=(0,12))
        defaults.columnconfigure(1,weight=1)
        defaults.columnconfigure(3,weight=1)

    def _build_dossier_table(self, parent, collection, title, columns):
        frame = ttk.Frame(parent, padding=8)
        parent.add(frame, text=title)
        tree = ttk.Treeview(frame, columns=columns, show="headings", height=14)
        for col in columns:
            tree.heading(col, text={"wireCode":"Wire code","networkTag":"Тег сети","permissions":"Права"}.get(col,col))
            tree.column(col, width=150 if col in ("id","permissions") else 110, stretch=True)
        tree.pack(fill="both", expand=True)
        self.dossier_views[collection] = tree
        tree.bind("<Double-1>", lambda _e, key=collection: self.edit_dossier_item(key))
        buttons = ttk.Frame(frame)
        buttons.pack(fill="x", pady=(8, 0))
        ttk.Button(buttons, text="Добавить", command=lambda key=collection: self.add_dossier_item(key)).pack(side="left")
        ttk.Button(buttons, text="Изменить", command=lambda key=collection: self.edit_dossier_item(key)).pack(side="left", padx=5)
        ttk.Button(buttons, text="Удалить", command=lambda key=collection: self.delete_dossier_item(key)).pack(side="left")

    def _refresh_dossier(self):
        if not self.profile:
            return
        dossier = self.profile.get("dossier", {})
        for collection, tree in self.dossier_views.items():
            tree.delete(*tree.get_children())
            for i, item in enumerate(dossier.get(collection, [])):
                values = []
                for key in tree["columns"]:
                    value = item.get(key, "")
                    if isinstance(value, list):
                        value = ", ".join(value)
                    values.append(value)
                tree.insert("", "end", iid=str(i), values=values)
        self._refresh_player_defaults()

    def _refresh_player_defaults(self):
        if not self.profile or not self.player_vars:
            return
        defaults=self.profile["dossier"]["defaultPlayer"]
        for key in ("characterName","callsign","rankProfileId","groupId"):
            self.player_vars[key].set(str(defaults.get(key,"")))
        ranks=self.profile["dossier"].get("rankProfiles",[])
        groups=self.profile["dossier"].get("groups",[])
        self.player_vars["rankProfileId_widget"]["values"]=[x["id"] for x in ranks]
        self.player_vars["groupId_widget"]["values"]=[x["id"] for x in groups]
        editable=defaults.get("editableOnDevice",{})
        for key in ("characterName","callsign","rankProfile","group"):
            self.player_vars["editable."+key].set(bool(editable.get(key,True)))

    def _collect_player_defaults(self):
        defaults=self.profile["dossier"]["defaultPlayer"]
        for key in ("characterName","callsign","rankProfileId","groupId"):
            defaults[key]=self.player_vars[key].get().strip()
        defaults["editableOnDevice"]={
            key:self.player_vars["editable."+key].get()
            for key in ("characterName","callsign","rankProfile","group")
        }

    def _dossier_fields(self, collection):
        if collection == "rankProfiles":
            return [("id","ID"),("label","Название"),("wireCode","Wire code"),
                    ("level","Порядок"),("permissions","Права через запятую")]
        if collection == "groups":
            return [("id","ID"),("name","Название"),("wireCode","Wire code"),("networkTag","Сетевой тег")]
        return [("id","ID"),("label","Название"),("wireCode","Wire code")]

    def _new_dossier_item(self, collection):
        values = self.profile["dossier"].get(collection, [])
        codes = [x.get("wireCode",-1) for x in values]
        wire = max(codes, default=-1) + 1
        if collection == "rankProfiles":
            return {"id":f"rank_{wire}","label":"Новое звание","wireCode":wire,
                    "level":wire,"permissions":[]}
        if collection == "groups":
            return {"id":f"group_{wire}","name":"Новая группа","wireCode":wire,"networkTag":""}
        return {"id":f"poi_{wire}","label":"Новый тип","wireCode":wire}

    def add_dossier_item(self, collection):
        self._edit_dossier_dialog(collection, self._new_dossier_item(collection), None)

    def edit_dossier_item(self, collection):
        tree = self.dossier_views[collection]
        selected = tree.selection()
        if not selected:
            return
        index = int(selected[0])
        item = copy.deepcopy(self.profile["dossier"][collection][index])
        self._edit_dossier_dialog(collection, item, index)

    def _edit_dossier_dialog(self, collection, item, index):
        win = tk.Toplevel(self)
        win.title("Редактировать запись досье")
        win.transient(self)
        win.grab_set()
        win.configure(bg="#20252c")
        variables = {}
        for row, (key, label) in enumerate(self._dossier_fields(collection)):
            ttk.Label(win, text=label).grid(row=row, column=0, sticky="w", padx=12, pady=6)
            value = item.get(key, [])
            if isinstance(value, list):
                value = ", ".join(value)
            var = tk.StringVar(value=str(value))
            variables[key] = var
            ttk.Entry(win, textvariable=var, width=42).grid(row=row, column=1, sticky="ew", padx=12, pady=6)
        win.columnconfigure(1, weight=1)

        def apply():
            updated = copy.deepcopy(item)
            try:
                for key, var in variables.items():
                    value = var.get().strip()
                    if key in ("wireCode","level"):
                        value = int(value)
                    elif key == "permissions":
                        value = [x.strip() for x in value.split(",") if x.strip()]
                    updated[key] = value
            except ValueError:
                messagebox.showerror("Досье", "Wire code и порядок должны быть целыми числами.", parent=win)
                return
            old_collection = copy.deepcopy(self.profile["dossier"][collection])
            if index is None:
                self.profile["dossier"][collection].append(updated)
            else:
                self.profile["dossier"][collection][index] = updated
            # Keep the default player's reference stable if an ID was renamed.
            old_id = item.get("id")
            if old_id != updated.get("id"):
                defaults = self.profile["dossier"]["defaultPlayer"]
                ref_key = "rankProfileId" if collection == "rankProfiles" else "groupId" if collection == "groups" else None
                if ref_key and defaults.get(ref_key) == old_id:
                    defaults[ref_key] = updated["id"]
            errors = validate_profile(self.profile)
            if errors:
                self.profile["dossier"][collection] = old_collection
                messagebox.showerror("Профиль не прошёл проверку", "\n".join(errors), parent=win)
                return
            self._set_dirty()
            self._refresh_dossier()
            win.destroy()

        buttons = ttk.Frame(win)
        buttons.grid(row=len(variables), column=0, columnspan=2, sticky="e", padx=12, pady=10)
        ttk.Button(buttons, text="Отмена", command=win.destroy).pack(side="right", padx=(6,0))
        ttk.Button(buttons, text="Применить", style="Accent.TButton", command=apply).pack(side="right")

    def delete_dossier_item(self, collection):
        tree = self.dossier_views[collection]
        selected = tree.selection()
        if not selected:
            return
        index = int(selected[0])
        item = self.profile["dossier"][collection][index]
        defaults = self.profile["dossier"]["defaultPlayer"]
        if collection == "rankProfiles" and defaults.get("rankProfileId") == item["id"]:
            messagebox.showwarning("Досье", "Сначала назначь другой профиль доступа по умолчанию.", parent=self)
            return
        if collection == "groups" and defaults.get("groupId") == item["id"]:
            messagebox.showwarning("Досье", "Сначала назначь другую группу по умолчанию.", parent=self)
            return
        if len(self.profile["dossier"][collection]) <= 1:
            messagebox.showwarning("Досье", "Нельзя удалить последнюю запись.", parent=self)
            return
        del self.profile["dossier"][collection][index]
        self._set_dirty()
        self._refresh_dossier()

    def _build_network_editor(self):
        ttk.Label(self.network_tab, text="СЕТЕВОЙ ПРОФИЛЬ", style="Title.TLabel").pack(anchor="w")
        ttk.Label(self.network_tab, text="Значения являются начальными настройками. Поля, отмеченные как редактируемые, "
                                        "останутся доступными на самом ПДА.", style="Muted.TLabel").pack(anchor="w", pady=(4, 12))
        form = ttk.Frame(self.network_tab)
        form.pack(fill="x")
        fields = [
            ("regionCode","Регион (код)"),("modemPresetCode","Modem preset (код)"),
            ("channelBindings.general","Общий канал"),("channelBindings.group","Канал подразделения"),
            ("channelBindings.announcements","Канал объявлений")
        ]
        for row, (key, label) in enumerate(fields):
            ttk.Label(form, text=label, width=25).grid(row=row, column=0, sticky="w", pady=4)
            var = tk.StringVar()
            var.trace_add("write", self._on_form_change)
            self.network_vars[key] = var
            ttk.Entry(form, textvariable=var, width=12).grid(row=row, column=1, sticky="w", pady=4)
        editable = ttk.LabelFrame(self.network_tab, text="Разрешить изменение на ПДА", padding=8)
        editable.pack(fill="x", pady=10)
        for key, label in [("region","Регион"),("modemPreset","Modem preset"),("channelBindings","Привязки каналов")]:
            var = tk.BooleanVar(value=True)
            var.trace_add("write", self._on_form_change)
            self.network_vars["editable."+key] = var
            ttk.Checkbutton(editable, text=label, variable=var).pack(side="left", padx=8)

        ttk.Label(self.network_tab, text="КАНАЛЫ", style="Title.TLabel").pack(anchor="w", pady=(10, 4))
        self.channel_tree = ttk.Treeview(self.network_tab, columns=("index","name","role","editable"), show="headings", height=7)
        for col, label, width in [("index","Слот",60),("name","Название",220),("role","Роль",120),("editable","Редактируется на ПДА",160)]:
            self.channel_tree.heading(col,text=label)
            self.channel_tree.column(col,width=width)
        self.channel_tree.pack(fill="both",expand=True)
        self.channel_tree.bind("<Double-1>",lambda _e:self.edit_channel())
        actions=ttk.Frame(self.network_tab)
        actions.pack(fill="x",pady=8)
        ttk.Button(actions,text="Добавить канал",command=self.add_channel).pack(side="left")
        ttk.Button(actions,text="Изменить",command=self.edit_channel).pack(side="left",padx=5)
        ttk.Button(actions,text="Удалить",command=self.delete_channel).pack(side="left")

    def _refresh_network(self):
        if not self.profile:
            return
        net=self.profile.get("network",{})
        binds=net.get("channelBindings",{})
        values={"regionCode":net.get("regionCode",0),"modemPresetCode":net.get("modemPresetCode",0),
                "channelBindings.general":binds.get("general",0),
                "channelBindings.group":binds.get("group",0),
                "channelBindings.announcements":binds.get("announcements",0)}
        for key,value in values.items():
            self.network_vars[key].set(str(value))
        for key,var in [("region","region"),("modemPreset","modemPreset"),("channelBindings","channelBindings")]:
            self.network_vars["editable."+key].set(bool(net.get("editableOnDevice",{}).get(var,True)))
        self.channel_tree.delete(*self.channel_tree.get_children())
        for ch in net.get("channels",[]):
            self.channel_tree.insert("", "end", iid=str(ch["index"]),
                                     values=(ch.get("index"),ch.get("name"),ch.get("role"),
                                             "Да" if ch.get("editableOnDevice") else "Нет"))

    def _collect_network(self):
        net=self.profile["network"]
        try:
            net["regionCode"]=int(self.network_vars["regionCode"].get())
            net["modemPresetCode"]=int(self.network_vars["modemPresetCode"].get())
            net["channelBindings"]={
                "general":int(self.network_vars["channelBindings.general"].get()),
                "group":int(self.network_vars["channelBindings.group"].get()),
                "announcements":int(self.network_vars["channelBindings.announcements"].get())
            }
        except ValueError:
            raise ValueError("Регион, modem preset и номера каналов должны быть целыми числами.")
        net["editableOnDevice"]={
            "region":self.network_vars["editable.region"].get(),
            "modemPreset":self.network_vars["editable.modemPreset"].get(),
            "channelBindings":self.network_vars["editable.channelBindings"].get()
        }

    def _channel_dialog(self, channel=None):
        current=copy.deepcopy(channel or {})
        win=tk.Toplevel(self)
        win.title("Канал сетевого профиля")
        win.transient(self)
        win.grab_set()
        values={
            "index":str(current.get("index",next((i for i in range(8) if i not in
                     [x.get("index") for x in self.profile["network"].get("channels",[])]),0))),
            "name":str(current.get("name","Новый канал")),
            "role":str(current.get("role","secondary")),
            "pskBase64":str(current.get("pskBase64","")),
        }
        vars={k:tk.StringVar(value=v) for k,v in values.items()}
        for row,(key,label) in enumerate([("index","Слот 0–7"),("name","Название"),("role","Роль"),("pskBase64","PSK Base64 (необязательно)")]):
            ttk.Label(win,text=label).grid(row=row,column=0,sticky="w",padx=12,pady=6)
            show="*" if key=="pskBase64" and values["pskBase64"] else ""
            if key=="role":
                widget=ttk.Combobox(win,textvariable=vars[key],values=("disabled","primary","secondary"),state="readonly",width=28)
            else:
                widget=ttk.Entry(win,textvariable=vars[key],width=32,show=show)
            widget.grid(row=row,column=1,sticky="ew",padx=12,pady=6)
        editable=tk.BooleanVar(value=bool(current.get("editableOnDevice",True)))
        ttk.Checkbutton(win,text="Разрешить редактировать на ПДА",variable=editable).grid(row=4,column=0,columnspan=2,sticky="w",padx=12,pady=6)
        def apply():
            try:
                idx=int(vars["index"].get())
                if not 0<=idx<=7: raise ValueError
            except ValueError:
                messagebox.showerror("Канал","Слот должен быть числом от 0 до 7.",parent=win);return
            ch={"index":idx,"name":vars["name"].get().strip(),"role":vars["role"].get(),
                "editableOnDevice":editable.get()}
            psk=vars["pskBase64"].get().strip()
            if psk: ch["pskBase64"]=psk
            channels=self.profile["network"].setdefault("channels",[])
            old=copy.deepcopy(channels)
            if channel is not None:
                channels.remove(channel)
            if any(x.get("index")==idx for x in channels):
                self.profile["network"]["channels"]=old
                messagebox.showerror("Канал","Этот слот уже занят.",parent=win);return
            channels.append(ch)
            errors=validate_profile(self.profile)
            if errors:
                self.profile["network"]["channels"]=old
                messagebox.showerror("Профиль не прошёл проверку","\n".join(errors),parent=win);return
            channels.sort(key=lambda x:x["index"])
            self._refresh_network();self._set_dirty();win.destroy()
        buttons=ttk.Frame(win);buttons.grid(row=5,column=0,columnspan=2,sticky="e",padx=12,pady=10)
        ttk.Button(buttons,text="Отмена",command=win.destroy).pack(side="right",padx=5)
        ttk.Button(buttons,text="Применить",style="Accent.TButton",command=apply).pack(side="right")

    def add_channel(self):
        self._channel_dialog()

    def edit_channel(self):
        selected=self.channel_tree.selection()
        if not selected:return
        idx=int(selected[0])
        channel=next((x for x in self.profile["network"].get("channels",[]) if x.get("index")==idx),None)
        if channel:self._channel_dialog(channel)

    def delete_channel(self):
        selected=self.channel_tree.selection()
        if not selected:return
        idx=int(selected[0])
        self.profile["network"]["channels"]=[x for x in self.profile["network"].get("channels",[]) if x.get("index")!=idx]
        self._refresh_network();self._set_dirty()

    def _build_startup_editor(self):
        ttk.Label(self.startup_tab,text="ЗАСТАВКА И БРЕНДИНГ",style="Title.TLabel").pack(anchor="w",pady=(0,10))
        form=ttk.Frame(self.startup_tab);form.pack(fill="x")
        self.startup_vars={k:tk.StringVar() for k in ("displayName","subtitle","title","startupSubtitle","logo")}
        for var in self.startup_vars.values():
            var.trace_add("write",self._on_form_change)
        rows=[("displayName","Название профиля"),("subtitle","Подзаголовок"),("title","Заголовок заставки"),("startupSubtitle","Строка заставки")]
        for row,(key,label) in enumerate(rows):
            ttk.Label(form,text=label,width=25).grid(row=row,column=0,sticky="w",pady=6)
            ttk.Entry(form,textvariable=self.startup_vars[key]).grid(row=row,column=1,sticky="ew",pady=6)
        ttk.Label(form,text="Логотип",width=25).grid(row=len(rows),column=0,sticky="w",pady=6)
        ttk.Entry(form,textvariable=self.startup_vars["logo"],state="readonly").grid(row=len(rows),column=1,sticky="ew",pady=6)
        ttk.Button(form,text="Выбрать PNG…",command=self.choose_logo).grid(row=len(rows),column=2,padx=8)
        form.columnconfigure(1,weight=1)
        ttk.Label(self.startup_tab,text="Изображение будет скопировано внутрь пакета профиля. Эталонные файлы в репозитории не изменяются.",
                  style="Muted.TLabel").pack(anchor="w",pady=(12,0))

    def _refresh_startup(self):
        if not self.profile:return
        branding=self.profile.get("branding",{})
        startup=self.profile.get("startup",{})
        self.startup_vars["displayName"].set(branding.get("displayName",""))
        self.startup_vars["subtitle"].set(branding.get("subtitle",""))
        self.startup_vars["title"].set(startup.get("title",""))
        self.startup_vars["startupSubtitle"].set(startup.get("subtitle",""))
        if self.pending_logo:
            logo_name=self.pending_logo.name
        else:
            logo=startup.get("logo")
            logo_name=logo.get("path","") if isinstance(logo,dict) else ""
        self.startup_vars["logo"].set(logo_name)

    def choose_logo(self):
        path=filedialog.askopenfilename(parent=self,title="Выбрать логотип",
                                        filetypes=(("PNG image","*.png"),("All files","*.*")))
        if path:
            self.pending_logo=Path(path)
            self.startup_vars["logo"].set(self.pending_logo.name)
            self._set_dirty()

    def _collect_startup(self):
        branding=self.profile["branding"]
        startup=self.profile["startup"]
        branding["displayName"]=self.startup_vars["displayName"].get().strip()
        branding["subtitle"]=self.startup_vars["subtitle"].get().strip()
        startup["title"]=self.startup_vars["title"].get().strip()
        startup["subtitle"]=self.startup_vars["startupSubtitle"].get().strip()

    def _build_future_tab(self, frame, title, text):
        ttk.Label(frame,text=title,style="Title.TLabel").pack(anchor="w",pady=(0,12))
        ttk.Label(frame,text=text,style="Muted.TLabel",wraplength=760,justify="left").pack(anchor="w")
        ttk.Label(frame,text="Модуль запланирован. Кнопки прошивки и записи данных здесь пока отсутствуют.",
                  foreground="#d7a021").pack(anchor="w",pady=(18,0))

    def _refresh_profile_list(self):
        self.profile_paths=list_profile_files()
        self.profile_tree.delete(*self.profile_tree.get_children())
        self.profile_iids={}
        for i,path in enumerate(self.profile_paths):
            iid=str(i)
            source="ВСТРОЕННЫЙ" if BUILTIN_DIR in path.parents else "МОЙ ПРОФИЛЬ"
            self.profile_tree.insert("","end",iid=iid,text=display_name(path))
            self.profile_iids[iid]=path
        if self.profile_path:
            match=next((k for k,v in self.profile_iids.items() if v==self.profile_path),None)
            if match:self.profile_tree.selection_set(match)

    def _on_profile_select(self,_event=None):
        selected=self.profile_tree.selection()
        if not selected:return
        path=self.profile_iids.get(selected[0])
        if path and path!=self.profile_path:
            if self.dirty:
                decision=messagebox.askyesnocancel("Несохранённые изменения","Сохранить изменения текущего профиля?",parent=self)
                if decision is None:
                    self._refresh_profile_list();return
                if decision and not self.save_current():
                    self._refresh_profile_list();return
            self._load_profile(path)

    def _load_profile(self,path:Path):
        try:
            self.profile=load_profile(path)
        except Exception as exc:
            messagebox.showerror("Не удалось загрузить профиль",str(exc),parent=self)
            return
        self.profile_path=path
        self.pending_logo=None
        self.dirty=False
        self.profile_title.configure(text=f'{self.profile["branding"]["displayName"]}  ·  {self.profile["id"]}')
        self.status_var.set(f'Профиль загружен · revision {self.profile.get("revision",1)}')
        self.selected_section_id=None
        self._loading=True
        self._refresh_profile_list()
        self._render_screen()
        self._refresh_theme_editor()
        self._refresh_dossier()
        self._refresh_network()
        self._refresh_startup()
        self._loading=False
        self.dirty=False
        self.status_var.set(f'Профиль загружен · revision {self.profile.get("revision",1)}')

    def _on_form_change(self,*_args):
        self._set_dirty()

    def _set_dirty(self):
        if self._loading:
            return
        self.dirty=True
        self.status_var.set("Есть несохранённые изменения")
        if self.profile:
            self.profile_title.configure(text=f'{self.profile["branding"]["displayName"]}  ·  {self.profile["id"]}  *')

    def validate_current(self):
        if not self.profile:
            return
        try:
            self._collect_network()
            self._collect_player_defaults()
            self._collect_startup()
        except ValueError as exc:
            messagebox.showerror("Параметры профиля",str(exc),parent=self)
            return
        errors=validate_profile(self.profile)
        if errors:
            messagebox.showerror("Профиль не прошёл проверку","\n".join(errors),parent=self)
            return
        messagebox.showinfo("Проверка профиля","Структура и ссылки профиля корректны. Наличие логотипа и его SHA-256 будут проверены при сохранении.",parent=self)

    def save_current(self):
        if not self.profile:
            return False
        try:
            self._collect_network()
            self._collect_player_defaults()
            self._collect_startup()
            if self.profile_path and USER_PROFILE_DIR.resolve() in self.profile_path.resolve().parents:
                self.profile["revision"]=int(self.profile.get("revision",1))+1
            path=save_user_profile(self.profile,source_path=self.profile_path,pending_logo=self.pending_logo)
            self._load_profile(path)
            self._refresh_profile_list()
            self.status_var.set(f"Сохранено и проверено: {path}")
            return True
        except Exception as exc:
            messagebox.showerror("Не удалось сохранить профиль",str(exc),parent=self)
            return False

    def new_profile(self):
        source=BUILTIN_DIR/"horizon-stalker.profile.json"
        if not source.is_file():
            messagebox.showerror("Нет шаблона","Не найден встроенный профиль Horizon STALKER.",parent=self);return
        profile_id=simpledialog.askstring("Новый профиль","ID профиля (латиница, цифры, дефис):",parent=self,initialvalue="my-field-profile")
        if not profile_id:return
        title=simpledialog.askstring("Новый профиль","Название профиля:",parent=self,initialvalue="Мой профиль")
        if title is None:return
        try:
            profile=new_profile_from(source,profile_id,title)
            path=save_user_profile(profile,source_path=source)
            self._refresh_profile_list();self._load_profile(path)
        except Exception as exc:
            messagebox.showerror("Не удалось создать профиль",str(exc),parent=self)

    def duplicate_profile(self):
        if not self.profile or not self.profile_path:return
        profile_id=simpledialog.askstring("Копия профиля","Новый ID профиля:",parent=self,initialvalue=self.profile["id"]+"-copy")
        if not profile_id:return
        title=simpledialog.askstring("Копия профиля","Название копии:",parent=self,initialvalue=self.profile["branding"]["displayName"]+" — копия")
        if title is None:return
        profile=copy.deepcopy(self.profile)
        profile["id"]=profile_id
        profile["revision"]=1
        profile["branding"]["displayName"]=title.strip() or profile["branding"]["displayName"]
        profile["startup"]["title"]=profile["branding"]["displayName"]
        try:
            path=save_user_profile(profile,source_path=self.profile_path)
            self._refresh_profile_list();self._load_profile(path)
        except Exception as exc:
            messagebox.showerror("Не удалось создать копию",str(exc),parent=self)


def main():
    app=HorizonServiceCenter()
    app.mainloop()


if __name__=="__main__":
    main()
