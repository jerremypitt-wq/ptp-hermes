#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Horizon Service Center GUI: прошивка, обновление данных и Map Studio.

Запуск из исходников (любой Python 3.10+ с tkinter + requirements.txt):
  python flasher_gui.py
Сборка продукта: build_exe.bat -> dist/HorizonServiceCenter.exe.

Прошивальщик и Map Studio работают в одном процессе и используют общий
порт, журнал, очередь событий и базовый поток операций устройства.
"""
import copy
from datetime import datetime, timedelta, timezone
import faulthandler
import hashlib
import os
import queue
import shutil
import re
import sys
import tkinter as tk
import traceback
from tkinter import filedialog, messagebox, scrolledtext, ttk

_HERE = os.path.dirname(os.path.abspath(__file__))
_TOOLS = os.path.dirname(_HERE)
if _HERE not in sys.path:
    sys.path.insert(0, _HERE)
if _TOOLS not in sys.path:
    sys.path.insert(0, _TOOLS)

from service_center.device_service import DeviceWorker, resolve_serial_port  # noqa: E402
from service_center.game_authority import (  # noqa: E402
    AuthorityError, create_authority, load_authority, issue_grant, save_new_authority,
)
from firmware_catalog import CatalogError, load_catalog  # noqa: E402
from service_center.horizon_profiles import (  # noqa: E402
    ProfileError, ACCESS_PERMISSION_LABELS, add_dossier_option, builtin_profiles, export_profile, import_profile, list_custom_profiles, rename_dossier_option, remove_dossier_option, save_profile, update_access_profile,
)
import flasher  # noqa: E402
import package as zpkg  # noqa: E402
import data_update  # noqa: E402
import editor_data  # noqa: E402
from desktop_theme import apply_dark, PANEL  # noqa: E402

APP_TITLE = "Сервисный Центр Горизонт — обслуживание ПДА Horizon OS"
AUTO_PORT = "Авто"
PCT_RE = re.compile(r"\(\s*(\d{1,3})\s*%\)")
LOG_LINE_CAP = 5000


def parse_progress(text):
    """Вытащить последний процент вида '( 42 %)' из куска лога esptool."""
    vals = PCT_RE.findall(text or "")
    if not vals:
        return None
    try:
        return max(0, min(100, int(vals[-1])))
    except ValueError:
        return None


def auto_pick(ports):
    """Выбрать порт как CLI, но без вопроса в консоль: по VID, без привязки к числу разъёмов платы."""
    devs = [p for p in (ports or []) if p.device]
    if not devs:
        return None, "COM-порты не найдены"
    pref = [p for p in devs if (p.vid or 0) in flasher.VID_PREFERRED]
    cands = flasher.preferred_first(pref) or devs
    note = "Порт определён автоматически: " + flasher.describe(cands[0])
    if len(cands) > 1:
        note += f" (ещё {len(cands) - 1} шт. - можно выбрать вручную)"
    if (cands[0].vid or 0) != flasher.VID_ESP_JTAG:
        note += ". " + flasher.HINT_USB
    return cands[0].device, note


def selected_port_vid(choice):
    """Recover VID from the visible 'COMx [VID:PID]' GUI entry."""
    match = re.search(r"\[([0-9A-Fa-f]{4}):[0-9A-Fa-f]{4}\]", choice or "")
    return int(match.group(1), 16) if match else None


class FlashWorker(DeviceWorker):
    """Запись прошивки в фоне. Протокол очереди: log/stage/progress/done."""

    def __init__(self, q, manifest, port_choice, baud_choice, erase_all, skip_fs,
                 pkgdir=None, selected=(), write_layout=False):
        super().__init__(q)
        self.manifest = manifest
        self.port_choice = port_choice
        self.baud_choice = baud_choice
        self.erase_all = erase_all
        self.skip_fs = skip_fs
        self.pkgdir = pkgdir
        self.selected = selected
        self.write_layout = write_layout

    def error_text(self, error):
        return str(error) if self.manifest.get("kind") == "map-data" else \
            "Внутренняя ошибка (подробности в логе)"

    def go(self):
        m = self.manifest
        self.q.put(("stage", "Подготовка..."))
        try:
            port, port_vid, note = resolve_serial_port(
                self.port_choice, AUTO_PORT, flasher.list_serial_ports,
                auto_pick, selected_port_vid,
            )
        except ValueError as error:
            self.fail(str(error))
            return
        if note:
            print(note)
        try:
            baud = int(self.baud_choice) if self.baud_choice else int(m.get("baud", 921600))
        except ValueError:
            self.fail(f"плохая скорость: {self.baud_choice}")
            return

        if m.get("kind") == "map-data":
            self.q.put(("progress", "marquee"))
            backup = data_update.update_device(
                m, self.pkgdir, self.selected, port, baud,
                progress=lambda text: self.q.put(("stage", text)),
                vid_hint=port_vid,
            )
            self.q.put(("progress", 100))
            return True, "ГОТОВО: карта/точки обновлены без прошивки. " + f"Резервная копия: {backup}"

        if self.erase_all and self.skip_fs:
            self.fail("Полное стирание и сохранение ФС несовместимы")
            return
        if self.erase_all and not self.write_layout:
            self.fail("Полное стирание требует явного разрешения переписать загрузчик и таблицу разделов")
            return
        print(f"{flasher.APP}: прошивка ПДА")
        print(f"Пакет: {m.get('name', '?')}")
        print(f"Прошивка: v{m.get('fw_version', '?')}")
        print(f"Плата: {flasher.panel_label(m)}")
        print(f"Порт: {port}, скорость: {baud}")
        print("Состав:")
        for p in m["parts"]:
            tag = " [FS]" if p["tag"] == "fs" else ""
            print(f"  {p['offset']:#08x}  {os.path.basename(p['file'])}{tag}")

        try:
            if not self.erase_all:
                self.q.put(("stage", "Проверка таблицы разделов ПДА..."))
                self.q.put(("progress", "marquee"))
            initial_no_reset = flasher.prepare_firmware(
                m, port, baud, self.skip_fs, self.write_layout, self.erase_all,
                port_vid=port_vid,
            )
        except (OSError, ValueError, RuntimeError) as e:
            self.fail(str(e))
            return

        if self.erase_all:
            self.q.put(("stage", "Стирание всего чипа..."))
            self.q.put(("progress", "marquee"))
            code, err = flasher.run_esptool(
                flasher.global_argv(m, port, baud, after="no-reset") + ["erase-flash"]
            )
            if err or code != 0:
                self.fail(flasher.fail_text("Стирание не удалось", code, err))
                return
            # erase-flash used --after no-reset and leaves the chip in ROM loader.
            initial_no_reset = True

        self.q.put(("stage", "Запись прошивки..."))
        self.q.put(("progress", 0))
        code, err = flasher.run_esptool(
            flasher.build_write_argv(
                m, port, baud, self.skip_fs, self.write_layout, initial_no_reset
            )
        )
        if err or code != 0:
            self.fail(flasher.fail_text("Запись не удалась", code, err))
            return
        self.q.put(("progress", 100))
        return True, "ГОТОВО: прошивка записана, устройство перезапущено."


class MapUploadWorker(DeviceWorker):
    """Upload a desktop map project using the main Service Center queue."""

    def __init__(self, q, project, port, baud, vid_hint=None):
        super().__init__(q)
        self.project = project
        self.port = port
        self.baud = baud
        self.vid_hint = vid_hint

    def go(self):
        self.q.put(("stage", "Подготовка проекта карт..."))
        backup = editor_data.upload_project(
            self.project, self.port, self.baud,
            progress=lambda text: self.q.put(("stage", text)),
            vid_hint=self.vid_hint,
        )
        self.q.put(("progress", 100))
        return True, f"Карты и точки записаны. Резервная копия: {backup}"


class App(tk.Tk):
    def __init__(self):
        super().__init__()
        apply_dark(self)
        self.title(APP_TITLE)
        self.minsize(1020, 720)
        try:
            self.state("zoomed")
        except tk.TclError:
            pass
        self.q = queue.Queue()
        self.pkg = None
        self.pkg_baud = 921600
        self.worker = None
        self.map_editor_window = None
        self.write_stage = False
        self._build()
        self.refresh_ports()
        self.after(100, self.poll)
        self.protocol("WM_DELETE_WINDOW", self.on_close)

    # --- построение окна ---

    def _build(self):
        self.style = ttk.Style(self)
        self.style.configure("Title.TLabel", font=("Segoe UI", 22, "bold"), foreground="#f2f5f8")
        self.style.configure("Subtitle.TLabel", font=("Segoe UI", 10), foreground="#8d9baa")
        self.style.configure("Section.TLabel", font=("Segoe UI", 12, "bold"), foreground="#e7edf3")
        self.style.configure("Muted.TLabel", foreground="#8d9baa")
        self.style.configure("Primary.TButton", font=("Segoe UI", 10, "bold"),
                             padding=(16, 10), background="#2b8c83", foreground="#ffffff")
        self.style.map("Primary.TButton", background=[("active", "#36a69a"), ("disabled", "#34434b")],
                       foreground=[("disabled", "#8d9baa")])
        self.style.configure("Nav.TButton", anchor="w", padding=(14, 11),
                             background="#18222b", foreground="#c6d0d9", borderwidth=0)
        self.style.map("Nav.TButton", background=[("active", "#263640")],
                       foreground=[("active", "#ffffff")])
        self.style.configure("NavActive.TButton", anchor="w", padding=(14, 11),
                             background="#234640", foreground="#8ee0d1", borderwidth=0)
        self.style.map("NavActive.TButton", background=[("active", "#2b5b54")])
        self.style.configure("Card.TFrame", background="#18222b")
        self.style.configure("Surface.TFrame", background="#111920")
        self.style.configure("TLabel", font=("Segoe UI", 10))
        self.style.configure("TCheckbutton", padding=(2, 5))
        self.style.configure("TEntry", padding=8)
        self.style.configure("TCombobox", padding=7)
        self.style.configure("TProgressbar", thickness=8, background="#42b8a8",
                             troughcolor="#26343d", bordercolor="#26343d")

        shell = ttk.Frame(self, padding=0)
        shell.pack(fill=tk.BOTH, expand=True)
        shell.columnconfigure(1, weight=1)
        shell.rowconfigure(0, weight=1)

        # Fixed navigation rail
        rail = tk.Frame(shell, bg="#111920", width=218)
        rail.grid(row=0, column=0, sticky="ns")
        rail.grid_propagate(False)
        brand = tk.Frame(rail, bg="#111920")
        brand.pack(fill=tk.X, padx=20, pady=(24, 28))
        tk.Label(brand, text="HORIZON", bg="#111920", fg="#f2f5f8",
                 font=("Segoe UI", 17, "bold")).pack(anchor="w")
        tk.Label(brand, text="SERVICE CENTER  /  ОС", bg="#111920", fg="#6f9c98",
                 font=("Segoe UI", 8, "bold")).pack(anchor="w", pady=(3, 0))
        tk.Frame(rail, bg="#293740", height=1).pack(fill=tk.X, padx=16, pady=(0, 14))

        self.nav_buttons = {}
        nav_items = [
            ("overview", "⌂   Обзор"),
            ("firmware", "▣   Прошивка"),
            ("profiles", "◈   Профили"),
            ("authority", "⚑   Игровые права"),
            ("maps", "⌖   Редактор карт"),
        ]
        for key, label in nav_items:
            button = ttk.Button(rail, text=label, style="Nav.TButton",
                                command=lambda page=key: self.show_page(page))
            button.pack(fill=tk.X, padx=10, pady=3)
            self.nav_buttons[key] = button
        tk.Frame(rail, bg="#293740", height=1).pack(fill=tk.X, padx=16, pady=16)
        ttk.Button(rail, text="◌   Диагностика", style="Nav.TButton",
                   state=tk.DISABLED).pack(fill=tk.X, padx=10, pady=3)
        tk.Label(rail, text="HORIZON OS\nСервисная среда", justify=tk.LEFT,
                 bg="#111920", fg="#657783", font=("Segoe UI", 8)).pack(
                     side=tk.BOTTOM, anchor="w", padx=20, pady=20)

        workspace = ttk.Frame(shell, padding=(28, 22, 28, 16))
        workspace.grid(row=0, column=1, sticky="nsew")
        workspace.columnconfigure(0, weight=1)
        workspace.rowconfigure(1, weight=1)

        header = ttk.Frame(workspace)
        header.grid(row=0, column=0, sticky="ew", pady=(0, 20))
        header.columnconfigure(0, weight=1)
        self.page_title = ttk.Label(header, text="Обзор", style="Title.TLabel")
        self.page_title.grid(row=0, column=0, sticky="w")
        self.page_subtitle = ttk.Label(
            header, text="Управление устройствами и обслуживание Horizon OS",
            style="Subtitle.TLabel")
        self.page_subtitle.grid(row=1, column=0, sticky="w", pady=(4, 0))
        self.header_status = ttk.Label(header, text="●  ГОТОВ К РАБОТЕ",
                                       foreground="#69c7a8", font=("Segoe UI", 9, "bold"))
        self.header_status.grid(row=0, column=1, rowspan=2, sticky="e", padx=(16, 0))

        self.page_host = ttk.Frame(workspace)
        self.page_host.grid(row=1, column=0, sticky="nsew")
        self.page_host.rowconfigure(0, weight=1)
        self.page_host.columnconfigure(0, weight=1)
        self.pages = {}
        self.pages["overview"] = ttk.Frame(self.page_host)
        self.pages["firmware"] = ttk.Frame(self.page_host)
        self.pages["profiles"] = ttk.Frame(self.page_host)
        self.pages["authority"] = ttk.Frame(self.page_host)
        for page in self.pages.values():
            page.grid(row=0, column=0, sticky="nsew")
            page.grid_remove()

        # Overview: device status and clear entry points
        overview = self.pages["overview"]
        overview.columnconfigure(0, weight=3)
        overview.columnconfigure(1, weight=2)
        device_card = tk.Frame(overview, bg="#18222b", padx=22, pady=20)
        device_card.grid(row=0, column=0, sticky="nsew", padx=(0, 12))
        tk.Label(device_card, text="УСТРОЙСТВО", bg="#18222b", fg="#79aaa4",
                 font=("Segoe UI", 9, "bold")).pack(anchor="w")
        tk.Label(device_card, text="ПДА Horizon OS", bg="#18222b", fg="#f2f5f8",
                 font=("Segoe UI", 20, "bold")).pack(anchor="w", pady=(12, 4))
        tk.Label(device_card, text="Подключи устройство по USB, чтобы начать обслуживание.",
                 bg="#18222b", fg="#a6b4bf", font=("Segoe UI", 10),
                 wraplength=420, justify="left").pack(anchor="w")
        self.overview_port = tk.StringVar(value="Порт: проверка...")
        tk.Label(device_card, textvariable=self.overview_port, bg="#18222b",
                 fg="#d0d9df", font=("Segoe UI", 10)).pack(anchor="w", pady=(22, 0))
        ttk.Button(device_card, text="Обновить список портов",
                   command=self.refresh_ports).pack(anchor="w", pady=(12, 0))

        actions = tk.Frame(overview, bg="#18222b", padx=20, pady=20)
        actions.grid(row=0, column=1, sticky="nsew")
        tk.Label(actions, text="БЫСТРЫЕ ДЕЙСТВИЯ", bg="#18222b", fg="#79aaa4",
                 font=("Segoe UI", 9, "bold")).pack(anchor="w")
        ttk.Button(actions, text="Выбрать пакет прошивки",
                   style="Primary.TButton", command=self.browse_zip).pack(fill=tk.X, pady=(18, 8))
        ttk.Button(actions, text="Перейти к прошивке",
                   command=lambda: self.show_page("firmware")).pack(fill=tk.X, pady=4)
        ttk.Button(actions, text="Открыть редактор карт",
                   command=self.open_map_editor).pack(fill=tk.X, pady=4)
        self.overview_package = tk.StringVar(value="Пакет не выбран")
        tk.Label(actions, textvariable=self.overview_package, bg="#18222b",
                 fg="#8d9baa", font=("Segoe UI", 9), wraplength=230,
                 justify="left").pack(anchor="w", pady=(18, 0))

        # Firmware workspace
        page = self.pages["firmware"]
        page.columnconfigure(0, weight=1)
        page.rowconfigure(3, weight=1)
        package_card = ttk.Frame(page, style="Card.TFrame", padding=18)
        package_card.grid(row=0, column=0, sticky="ew", pady=(0, 12))
        package_card.columnconfigure(1, weight=1)
        ttk.Label(package_card, text="ПАКЕТ ОБНОВЛЕНИЯ", style="Section.TLabel").grid(
            row=0, column=0, columnspan=3, sticky="w", pady=(0, 12))
        self.zip_var = tk.StringVar(value="Пакет не выбран")
        ttk.Entry(package_card, textvariable=self.zip_var, state="readonly").grid(
            row=1, column=0, columnspan=2, sticky="ew", padx=(0, 8))
        self.browse_btn = ttk.Button(package_card, text="Обзор…", command=self.browse_zip)
        self.browse_btn.grid(row=1, column=2, sticky="e")
        self.embedded_btn = ttk.Button(package_card, text="В приложении",
                                       command=self.browse_embedded_firmware)
        self.embedded_btn.grid(row=1, column=3, sticky="e", padx=(8, 0))
        self.pkg_info = tk.Label(
            package_card, text="Выбери ZIP-пакет прошивки или данных карты.",
            justify=tk.LEFT, anchor=tk.W, bg="#18222b", fg="#a6b4bf",
            padx=0, pady=10, font=("Segoe UI", 9), wraplength=850)
        self.pkg_info.grid(row=2, column=0, columnspan=3, sticky="ew")

        connection_card = ttk.Frame(page, style="Card.TFrame", padding=18)
        connection_card.grid(row=1, column=0, sticky="ew", pady=(0, 12))
        connection_card.columnconfigure(1, weight=1)
        ttk.Label(connection_card, text="ПОДКЛЮЧЕНИЕ", style="Section.TLabel").grid(
            row=0, column=0, columnspan=3, sticky="w", pady=(0, 10))
        ttk.Label(connection_card, text="USB / COM-порт").grid(row=1, column=0, sticky="w")
        self.port_combo = ttk.Combobox(connection_card, state="readonly", values=[AUTO_PORT])
        self.port_combo.set(AUTO_PORT)
        self.port_combo.grid(row=1, column=1, sticky="ew", padx=10)
        self.refresh_btn = ttk.Button(connection_card, text="Обновить", command=self.refresh_ports)
        self.refresh_btn.grid(row=1, column=2)
        ttk.Label(connection_card, text="Скорость").grid(row=2, column=0, sticky="w", pady=(10, 0))
        self.baud_combo = ttk.Combobox(connection_card, state="readonly")
        self.baud_combo.grid(row=2, column=1, sticky="w", padx=10, pady=(10, 0))
        self._update_bauds()

        options_card = ttk.Frame(page, style="Card.TFrame", padding=18)
        options_card.grid(row=2, column=0, sticky="ew", pady=(0, 12))
        options_card.columnconfigure(0, weight=1)
        ttk.Label(options_card, text="ПАРАМЕТРЫ ОПЕРАЦИИ", style="Section.TLabel").grid(
            row=0, column=0, columnspan=2, sticky="w", pady=(0, 8))
        self.erase_var = tk.BooleanVar(value=False)
        self.writefs_var = tk.BooleanVar(value=False)
        self.layout_var = tk.BooleanVar(value=False)
        self.map_var = tk.BooleanVar(value=True)
        self.points_var = tk.BooleanVar(value=True)
        self.erase_chk = ttk.Checkbutton(
            options_card, text="Стереть весь чип перед записью (только чистая установка)",
            variable=self.erase_var)
        self.erase_chk.grid(row=1, column=0, sticky=tk.W, pady=1)
        self.writefs_chk = ttk.Checkbutton(
            options_card, text="Записать чистую файловую систему — УДАЛИТЬ пользовательские данные",
            variable=self.writefs_var)
        self.writefs_chk.grid(row=2, column=0, sticky=tk.W, pady=1)
        self.layout_chk = ttk.Checkbutton(
            options_card, text="ОПАСНО: переписать загрузчик и таблицу разделов",
            variable=self.layout_var)
        self.layout_chk.grid(row=3, column=0, sticky=tk.W, pady=1)
        self.map_chk = ttk.Checkbutton(options_card, text="Обновить карту", variable=self.map_var)
        self.map_chk.grid(row=1, column=0, sticky=tk.W)
        self.points_chk = ttk.Checkbutton(options_card, text="Обновить стартовые точки",
                                          variable=self.points_var)
        self.points_chk.grid(row=2, column=0, sticky=tk.W)
        self.map_chk.grid_remove()
        self.points_chk.grid_remove()

        self.flash_btn = ttk.Button(
            options_card, text="НАЧАТЬ ПРОШИВКУ", style="Primary.TButton",
            command=self.start_flash, state=tk.DISABLED)
        self.flash_btn.grid(row=4, column=0, sticky="ew", pady=(14, 0))
        self.map_editor_btn = ttk.Button(
            options_card, text="Открыть Map Studio", command=self.open_map_editor)
        self.map_editor_btn.grid(row=5, column=0, sticky="ew", pady=(8, 0))

        activity_card = ttk.Frame(page, style="Card.TFrame", padding=16)
        activity_card.grid(row=3, column=0, sticky="nsew")
        activity_card.columnconfigure(0, weight=1)
        activity_card.rowconfigure(3, weight=1)
        ttk.Label(activity_card, text="ХОД ОПЕРАЦИИ", style="Section.TLabel").grid(
            row=0, column=0, sticky="w", pady=(0, 8))
        self.bar = ttk.Progressbar(activity_card, mode="determinate", maximum=100, value=0)
        self.bar.grid(row=1, column=0, sticky="ew", pady=(0, 8))
        self.status_var = tk.StringVar(value="Ожидание операции")
        ttk.Label(activity_card, textvariable=self.status_var, style="Muted.TLabel").grid(
            row=2, column=0, sticky="nw")
        self.log = scrolledtext.ScrolledText(
            activity_card, wrap=tk.WORD, state=tk.DISABLED, height=7,
            font=("Consolas", 9), bg="#10171d", fg="#d2dedf",
            insertbackground="#ffffff", relief="flat", padx=10, pady=8)
        self.log.grid(row=3, column=0, sticky="nsew", pady=(10, 0))
        self.savelog_btn = ttk.Button(activity_card, text="Сохранить журнал…",
                                      command=self.save_log)
        self.savelog_btn.grid(row=4, column=0, sticky="e", pady=(8, 0))

        self._build_profile_page()
        self._build_authority_page()
        self.show_page("overview")

    def show_page(self, page):
        if page == "maps":
            self.open_map_editor()
            return
        if page not in self.pages:
            return
        for frame in self.pages.values():
            frame.grid_remove()
        self.pages[page].grid()
        titles = {
            "overview": ("Обзор", "Управление устройствами и обслуживание Horizon OS"),
            "firmware": ("Прошивка", "Установка обновлений, обслуживание прошивки и данных устройства"),
            "profiles": ("Редактор профилей", "Настройка меню, оформления и стартового профиля ПДА"),
            "authority": ("Игровые права", "Ключ организатора, реестр устройств и подписанные назначения полномочий"),
        }
        title, subtitle = titles[page]
        self.page_title.configure(text=title)
        self.page_subtitle.configure(text=subtitle)
        for key, button in self.nav_buttons.items():
            button.configure(style="NavActive.TButton" if key == page else "Nav.TButton")



    # --- ключ организатора и подписанные игровые полномочия ---

    def _build_authority_page(self):
        page = self.pages["authority"]
        page.columnconfigure(0, weight=1)
        page.rowconfigure(1, weight=1)
        self.game_authority = None
        self.authority_path = None

        key_card = ttk.Frame(page, style="Card.TFrame", padding=18)
        key_card.grid(row=0, column=0, sticky="ew", pady=(0, 12))
        key_card.columnconfigure(0, weight=1)
        ttk.Label(key_card, text="КЛЮЧ ИГРЫ / ОРГАНИЗАТОР", style="Section.TLabel").grid(
            row=0, column=0, columnspan=3, sticky="w", pady=(0, 10))
        self.authority_status_var = tk.StringVar(value="Ключ не открыт. Привилегированные назначения выпускать нельзя.")
        ttk.Label(key_card, textvariable=self.authority_status_var, style="Muted.TLabel",
                  wraplength=900).grid(row=1, column=0, columnspan=3, sticky="ew", pady=(0, 12))
        ttk.Button(key_card, text="Создать новый ключ игры", style="Primary.TButton",
                   command=self._authority_create).grid(row=2, column=0, sticky="w")
        ttk.Button(key_card, text="Открыть существующий ключ…",
                   command=self._authority_open).grid(row=2, column=1, sticky="w", padx=8)
        ttk.Button(key_card, text="Скопировать fingerprint",
                   command=self._authority_copy_fingerprint).grid(row=2, column=2, sticky="e")

        issue_card = ttk.Frame(page, style="Card.TFrame", padding=18)
        issue_card.grid(row=1, column=0, sticky="nsew")
        issue_card.columnconfigure(1, weight=1)
        ttk.Label(issue_card, text="ВЫДАТЬ ПОДПИСАННОЕ НАЗНАЧЕНИЕ УСТРОЙСТВУ",
                  style="Section.TLabel").grid(row=0, column=0, columnspan=4, sticky="w", pady=(0, 12))
        self.authority_node_var = tk.StringVar()
        self.authority_device_key_var = tk.StringVar()
        self.authority_rank_var = tk.StringVar(value="rank.0")
        self.authority_group_var = tk.StringVar()
        self.authority_serial_var = tk.StringVar(value="1")
        self.authority_days_var = tk.StringVar(value="7")
        fields = (
            (1, "Node ID (например !1234ABCD)", self.authority_node_var),
            (2, "Meshtastic public key (64 hex)", self.authority_device_key_var),
            (3, "Стабильный ID звания", self.authority_rank_var),
            (4, "Стабильный ID подразделения (необязательно)", self.authority_group_var),
            (5, "Serial назначения", self.authority_serial_var),
            (6, "Срок действия, дней", self.authority_days_var),
        )
        for row, label, variable in fields:
            ttk.Label(issue_card, text=label).grid(row=row, column=0, sticky="w", padx=(0, 12), pady=5)
            ttk.Entry(issue_card, textvariable=variable).grid(
                row=row, column=1, columnspan=3, sticky="ew", pady=5)
        ttk.Label(issue_card, text="ПОЛНОМОЧИЯ", style="Section.TLabel").grid(
            row=7, column=0, columnspan=4, sticky="w", pady=(12, 4))
        self.authority_capability_vars = {
            "chat.announcements.send": tk.BooleanVar(value=False),
            "map.poi.publish.global": tk.BooleanVar(value=False),
            "map.poi.delete.any": tk.BooleanVar(value=False),
        }
        labels = (
            ("chat.announcements.send", "Отправлять объявления"),
            ("map.poi.publish.global", "Публиковать общие точки"),
            ("map.poi.delete.any", "Удалять любые общие точки"),
        )
        for index, (capability, label) in enumerate(labels, start=8):
            ttk.Checkbutton(issue_card, text=label,
                            variable=self.authority_capability_vars[capability]).grid(
                                row=index, column=0, columnspan=4, sticky="w", pady=2)
        ttk.Label(
            issue_card,
            text=("Внимание: serial нужно увеличивать для каждого нового назначения этому устройству. "
                  "До подключения постоянного реестра выдач повторную выдачу/отзыв необходимо учитывать вручную. "
                  "Время устройства должно быть доверенным; без него прошивка отклонит grant."),
            style="Muted.TLabel", wraplength=900, justify="left"
        ).grid(row=11, column=0, columnspan=4, sticky="ew", pady=(12, 8))
        ttk.Button(issue_card, text="Сформировать и сохранить .hzga",
                   style="Primary.TButton", command=self._authority_issue).grid(
                       row=12, column=0, columnspan=4, sticky="ew")

    def _authority_create(self):
        from tkinter import simpledialog
        password = simpledialog.askstring(
            "Новый ключ игры", "Задай пароль для шифрования закрытого ключа (не менее 12 символов):",
            show="*", parent=self)
        if password is None:
            return
        confirm = simpledialog.askstring("Подтверждение пароля", "Повтори пароль:", show="*", parent=self)
        if confirm is None:
            return
        if password != confirm:
            messagebox.showerror("Ключ игры", "Пароли не совпадают.", parent=self)
            return
        path = filedialog.asksaveasfilename(
            parent=self, title="Сохранить зашифрованный ключ игры",
            defaultextension=".hzkey", filetypes=[("Ключ игры Horizon", "*.hzkey")])
        if not path:
            return
        try:
            document = create_authority(password)
            save_new_authority(path, document)
            self.game_authority = load_authority(document, password)
            self.authority_path = path
            self._authority_update_status()
            messagebox.showinfo(
                "Ключ игры создан",
                "Создан новый ключ организатора. Сделай резервную копию файла .hzkey и храни пароль отдельно. "
                "Закрытый ключ зашифрован и не включается в профили или радио-пакеты.",
                parent=self)
        except (AuthorityError, OSError) as error:
            messagebox.showerror("Ключ игры", str(error), parent=self)

    def _authority_open(self):
        from tkinter import simpledialog
        path = filedialog.askopenfilename(
            parent=self, title="Открыть ключ игры",
            filetypes=[("Ключ игры Horizon", "*.hzkey"), ("Все файлы", "*.*")])
        if not path:
            return
        password = simpledialog.askstring(
            "Открыть ключ игры", "Пароль закрытого ключа:", show="*", parent=self)
        if password is None:
            return
        try:
            authority = load_authority(path, password)
        except (AuthorityError, OSError) as error:
            messagebox.showerror("Ключ игры", str(error), parent=self)
            return
        self.game_authority = authority
        self.authority_path = path
        self._authority_update_status()

    def _authority_update_status(self):
        if self.game_authority is None:
            self.authority_status_var.set("Ключ не открыт. Привилегированные назначения выпускать нельзя.")
            return
        self.authority_status_var.set(
            f"Ключ открыт: {os.path.basename(self.authority_path or '')} · "
            f"Игра {self.game_authority.game_id.hex()} · "
            f"Fingerprint {self.game_authority.issuer_key_id.hex()}"
        )

    def _authority_copy_fingerprint(self):
        if self.game_authority is None:
            messagebox.showwarning("Ключ игры", "Сначала создай или открой ключ организатора.", parent=self)
            return
        self.clipboard_clear()
        self.clipboard_append(self.game_authority.issuer_key_id.hex())
        self.update()
        messagebox.showinfo("Fingerprint", "Fingerprint открытого ключа скопирован.", parent=self)

    @staticmethod
    def _authority_parse_node_id(value):
        raw = value.strip().lstrip("!")
        if raw.lower().startswith("0x"):
            return int(raw, 16)
        if any(character in "abcdefABCDEF" for character in raw) or len(raw) == 8:
            return int(raw, 16)
        return int(raw, 10)

    def _authority_issue(self):
        if self.game_authority is None:
            messagebox.showerror("Выдача полномочий", "Сначала создай или открой ключ организатора.", parent=self)
            return
        try:
            node_id = self._authority_parse_node_id(self.authority_node_var.get())
            key_hex = re.sub(r"[\s:]", "", self.authority_device_key_var.get())
            if not re.fullmatch(r"[0-9a-fA-F]{64}", key_hex):
                raise AuthorityError("Публичный ключ Meshtastic должен содержать ровно 64 hex-символа.")
            device_key = bytes.fromhex(key_hex)
            serial = int(self.authority_serial_var.get().strip(), 10)
            days = int(self.authority_days_var.get().strip(), 10)
            if not 1 <= days <= 3650:
                raise AuthorityError("Срок действия должен быть от 1 до 3650 дней.")
            capabilities = [name for name, variable in self.authority_capability_vars.items()
                            if variable.get()]
            now = int(datetime.now(timezone.utc).timestamp())
            wire = issue_grant(
                self.game_authority, node_id=node_id, meshtastic_public_key=device_key,
                serial=serial, issued_at=now, expires_at=int((datetime.now(timezone.utc) +
                    timedelta(days=days)).timestamp()), rank_id=self.authority_rank_var.get().strip(),
                group_id=self.authority_group_var.get().strip(), capabilities=capabilities)
            path = filedialog.asksaveasfilename(
                parent=self, title="Сохранить подписанное назначение",
                defaultextension=".hzga",
                initialfile=f"grant-{node_id:08x}-{serial}.hzga",
                filetypes=[("Назначение Horizon", "*.hzga")])
            if not path:
                return
            with open(path, "xb") as stream:
                stream.write(wire)
                stream.flush()
                os.fsync(stream.fileno())
            messagebox.showinfo(
                "Назначение создано",
                f"Подписанный grant сохранён: {path}\nРазмер: {len(wire)} байт\n"
                f"Fingerprint устройства: {hashlib.sha256(device_key).hexdigest()}\n"
                f"Serial: {serial}",
                parent=self)
        except FileExistsError:
            messagebox.showerror("Выдача полномочий", "Файл уже существует; выбери новое имя.", parent=self)
        except (AuthorityError, OSError, ValueError) as error:
            messagebox.showerror("Выдача полномочий", str(error), parent=self)

    # --- редактор переносимых профилей ---

    def _build_profile_page(self):
        page = self.pages["profiles"]
        page.columnconfigure(0, weight=3)
        page.columnconfigure(1, weight=2)
        page.rowconfigure(1, weight=1)

        source = ttk.Frame(page, style="Card.TFrame", padding=14)
        source.grid(row=0, column=0, columnspan=2, sticky="ew", pady=(0, 12))
        source.columnconfigure(1, weight=1)
        ttk.Label(source, text="ИСХОДНЫЙ ПРОФИЛЬ", style="Section.TLabel").grid(
            row=0, column=0, sticky="w", padx=(0, 12))
        self.profile_source_var = tk.StringVar()
        self.profile_source_combo = ttk.Combobox(source, textvariable=self.profile_source_var,
                                                 state="readonly")
        self.profile_source_combo.grid(row=0, column=1, sticky="ew")
        self.profile_source_combo.bind("<<ComboboxSelected>>",
                                       lambda _event: self._profile_load_selected())
        ttk.Label(source, text="Встроенные профили открываются как копии — исходники не перезаписываются.",
                  style="Muted.TLabel").grid(row=1, column=0, columnspan=2, sticky="w", pady=(8, 0))

        editor = ttk.Frame(page, style="Card.TFrame", padding=16)
        editor.grid(row=1, column=0, sticky="nsew", padx=(0, 12))
        editor.columnconfigure(1, weight=1)
        editor.rowconfigure(9, weight=1)
        ttk.Label(editor, text="ПАРАМЕТРЫ ПРОФИЛЯ", style="Section.TLabel").grid(
            row=0, column=0, columnspan=2, sticky="w", pady=(0, 12))
        self.profile_name_var = tk.StringVar()
        self.profile_brand_var = tk.StringVar()
        self.profile_subtitle_var = tk.StringVar()
        for row, label, var in (
            (1, "Название профиля", self.profile_name_var),
            (2, "Название на экране ПДА", self.profile_brand_var),
            (3, "Подзаголовок", self.profile_subtitle_var),
        ):
            ttk.Label(editor, text=label).grid(row=row, column=0, sticky="w", padx=(0, 10), pady=4)
            entry = ttk.Entry(editor, textvariable=var)
            entry.grid(row=row, column=1, sticky="ew", pady=4)
            var.trace_add("write", lambda *_args: self._refresh_profile_preview())

        ttk.Label(editor, text="ТЕМА И ЦВЕТ", style="Section.TLabel").grid(
            row=4, column=0, columnspan=2, sticky="w", pady=(14, 6))
        self.profile_theme_var = tk.StringVar()
        self.profile_variant_var = tk.StringVar()
        self.profile_accent_var = tk.StringVar()
        ttk.Label(editor, text="Тема").grid(row=5, column=0, sticky="w", padx=(0, 10), pady=3)
        self.profile_theme_combo = ttk.Combobox(editor, textvariable=self.profile_theme_var,
                                                state="readonly")
        self.profile_theme_combo.grid(row=5, column=1, sticky="ew", pady=3)
        self.profile_theme_combo.bind("<<ComboboxSelected>>",
                                      lambda _event: self._profile_theme_changed())
        ttk.Label(editor, text="Вариант").grid(row=6, column=0, sticky="w", padx=(0, 10), pady=3)
        self.profile_variant_combo = ttk.Combobox(editor, textvariable=self.profile_variant_var,
                                                  state="readonly", width=14)
        self.profile_variant_combo.grid(row=6, column=1, sticky="ew", pady=3)
        self.profile_variant_combo.bind("<<ComboboxSelected>>",
                                        lambda _event: self._profile_theme_changed())
        accent_row = ttk.Frame(editor)
        accent_row.grid(row=7, column=0, columnspan=2, sticky="ew", pady=(3, 10))
        accent_row.columnconfigure(0, weight=1)
        ttk.Entry(accent_row, textvariable=self.profile_accent_var, width=12).grid(
            row=0, column=0, sticky="w")
        ttk.Button(accent_row, text="Применить цвет", command=self._profile_apply_accent).grid(
            row=0, column=1, padx=(8, 0))

        ttk.Label(editor, text="РАЗДЕЛЫ ГЛАВНОГО МЕНЮ", style="Section.TLabel").grid(
            row=8, column=0, columnspan=2, sticky="w", pady=(8, 6))
        self.profile_sections_list = tk.Listbox(
            editor, height=8, exportselection=False, relief="flat",
            bg="#10171d", fg="#e7edf3", selectbackground="#285b56",
            selectforeground="#ffffff", highlightthickness=1,
            highlightbackground="#2a3943", activestyle="none")
        self.profile_sections_list.grid(row=9, column=0, columnspan=2, sticky="nsew")
        self.profile_sections_list.bind("<<ListboxSelect>>",
                                        lambda _event: self._profile_section_selected())
        section_edit = ttk.Frame(editor)
        section_edit.grid(row=10, column=0, columnspan=2, sticky="ew", pady=(8, 4))
        section_edit.columnconfigure(0, weight=1)
        self.profile_section_label_var = tk.StringVar()
        ttk.Entry(section_edit, textvariable=self.profile_section_label_var).grid(
            row=0, column=0, sticky="ew")
        ttk.Button(section_edit, text="Изменить название",
                   command=self._profile_apply_section_label).grid(row=0, column=1, padx=(8, 0))
        section_actions = ttk.Frame(editor)
        section_actions.grid(row=11, column=0, columnspan=2, sticky="ew", pady=(4, 0))
        for text, command in (
            ("Добавить", self._profile_add_section),
            ("Удалить", self._profile_remove_section),
            ("↑", lambda: self._profile_move_section(-1)),
            ("↓", lambda: self._profile_move_section(1)),
        ):
            ttk.Button(section_actions, text=text, command=command).pack(side=tk.LEFT, padx=(0, 6))

        footer = ttk.Frame(editor)
        footer.grid(row=12, column=0, columnspan=2, sticky="ew", pady=(14, 0))
        ttk.Button(footer, text="Импорт .hprofile",
                   command=self._profile_import).pack(side=tk.LEFT, padx=(0, 8))
        ttk.Button(footer, text="Сохранить профиль…", style="Primary.TButton",
                   command=self._profile_save).pack(side=tk.LEFT, padx=(0, 8))
        ttk.Button(footer, text="Экспорт .hprofile",
                   command=self._profile_export).pack(side=tk.LEFT)

        preview = ttk.Frame(page, style="Card.TFrame", padding=16)
        preview.grid(row=1, column=1, sticky="nsew")
        preview.columnconfigure(0, weight=1)
        ttk.Label(preview, text="ПРЕДПРОСМОТР", style="Section.TLabel").grid(
            row=0, column=0, sticky="w", pady=(0, 12))
        self.profile_preview = tk.Frame(preview, bg="#0D0F0C", padx=14, pady=14,
                                        highlightthickness=1, highlightbackground="#455463")
        self.profile_preview.grid(row=1, column=0, sticky="nsew")
        preview.rowconfigure(1, weight=1)
        self.profile_preview_title = tk.Label(
            self.profile_preview, text="ПДА «ГОРИЗОНТ»", bg="#0D0F0C",
            fg="#E8E0C8", font=("Segoe UI", 13, "bold"), anchor="w")
        self.profile_preview_title.pack(fill=tk.X, pady=(0, 3))
        self.profile_preview_subtitle = tk.Label(
            self.profile_preview, text="", bg="#0D0F0C", fg="#B8B09C",
            font=("Segoe UI", 8), anchor="w")
        self.profile_preview_subtitle.pack(fill=tk.X, pady=(0, 12))
        self.profile_preview_tiles = tk.Frame(self.profile_preview, bg="#0D0F0C")
        self.profile_preview_tiles.pack(fill=tk.BOTH, expand=True)

        dossier_card = ttk.Frame(preview, style="Card.TFrame", padding=10)
        dossier_card.grid(row=2, column=0, sticky="ew", pady=(10, 0))
        ttk.Label(dossier_card, text="СТАРТОВОЕ ДОСЬЕ", style="Section.TLabel").grid(
            row=0, column=0, columnspan=4, sticky="w", pady=(0, 8))
        self.profile_callsign_var = tk.StringVar()
        self.profile_character_var = tk.StringVar()
        self.profile_rank_var = tk.StringVar()
        self.profile_group_var = tk.StringVar()
        ttk.Label(dossier_card, text="Позывной").grid(row=1, column=0, sticky="w", padx=(0, 6))
        ttk.Entry(dossier_card, textvariable=self.profile_callsign_var, width=16).grid(
            row=1, column=1, sticky="ew", padx=(0, 10))
        ttk.Label(dossier_card, text="Имя персонажа").grid(row=1, column=2, sticky="w", padx=(0, 6))
        ttk.Entry(dossier_card, textvariable=self.profile_character_var, width=16).grid(
            row=1, column=3, sticky="ew")
        ttk.Label(dossier_card, text="Звание").grid(row=2, column=0, sticky="w", pady=(8, 0), padx=(0, 6))
        self.profile_rank_combo = ttk.Combobox(dossier_card, textvariable=self.profile_rank_var,
                                               state="readonly", width=16)
        self.profile_rank_combo.grid(row=2, column=1, sticky="ew", pady=(8, 0), padx=(0, 10))
        ttk.Label(dossier_card, text="Подразделение").grid(
            row=2, column=2, sticky="w", pady=(8, 0), padx=(0, 6))
        self.profile_group_combo = ttk.Combobox(dossier_card, textvariable=self.profile_group_var,
                                                state="readonly", width=16)
        self.profile_group_combo.grid(row=2, column=3, sticky="ew", pady=(8, 0))
        for column in (1, 3):
            dossier_card.columnconfigure(column, weight=1)
        ttk.Button(dossier_card, text="Редактировать звания и подразделения…",
                   command=self._profile_open_dossier_editor).grid(
                       row=3, column=0, columnspan=4, sticky="ew", pady=(10, 0))
        ttk.Button(dossier_card, text="Настроить права доступа…",
                   command=self._profile_open_access_editor).grid(
                       row=4, column=0, columnspan=4, sticky="ew", pady=(6, 0))

        self.profile_model = None
        self.profile_sources = {}
        self.profile_source_ids = {}
        self.profile_theme_ids = {}
        self.profile_custom_dir = os.path.join(
            os.path.expanduser("~"), "Documents", "Horizon Service Center", "Profiles")
        self._profile_refresh_sources()

    def _profile_refresh_sources(self, selected_id=None):
        sources = {}
        try:
            for profile in builtin_profiles():
                sources["Встроенный · " + profile["name"]] = (profile, True)
            for profile in list_custom_profiles(self.profile_custom_dir):
                sources["Пользовательский · " + profile["name"]] = (profile, False)
        except (OSError, ProfileError) as error:
            messagebox.showerror("Профили", str(error), parent=self)
            return
        self.profile_sources = sources
        labels = list(sources)
        self.profile_source_combo.configure(values=labels)
        selected = next((label for label, (profile, _builtin) in sources.items()
                         if selected_id and profile["profileId"] == selected_id), None)
        if selected is None and labels:
            selected = labels[0]
        if selected is not None:
            self.profile_source_var.set(selected)
            self._profile_load_selected()

    def _profile_load_selected(self):
        source = self.profile_source_var.get()
        if source not in self.profile_sources:
            return
        profile, is_builtin = self.profile_sources[source]
        self.profile_model = copy.deepcopy(profile)
        self.profile_is_builtin = is_builtin
        dossier = self.profile_model.get("dossier", {})
        defaults = dossier.get("defaults", {})
        self.profile_callsign_var.set(defaults.get("callsign", ""))
        self.profile_character_var.set(defaults.get("characterName", ""))
        rank_options = dossier.get("rankOptions", [])
        group_options = dossier.get("groupOptions", [])
        self.profile_rank_ids = {item["label"]: item["id"] for item in rank_options}
        self.profile_group_ids = {item["label"]: item["id"] for item in group_options}
        rank_label = next((item["label"] for item in rank_options
                           if item["id"] == defaults.get("rankId")), "")
        group_label = next((item["label"] for item in group_options
                            if item["id"] == defaults.get("groupId")), "")
        self.profile_rank_combo.configure(values=list(self.profile_rank_ids))
        self.profile_group_combo.configure(values=list(self.profile_group_ids))
        self.profile_rank_var.set(rank_label)
        self.profile_group_var.set(group_label)
        self.profile_name_var.set(profile.get("name", ""))
        branding = profile.get("ui", {}).get("branding", {})
        self.profile_brand_var.set(branding.get("appTitle", profile.get("boot", {}).get("profileName", "")))
        self.profile_subtitle_var.set(branding.get("subtitle", ""))
        themes = profile.get("themes", [])
        self.profile_theme_ids = {theme["name"]: theme["id"] for theme in themes}
        self.profile_theme_combo.configure(values=list(self.profile_theme_ids))
        selected_id = profile.get("ui", {}).get("defaultThemeId")
        selected_theme = next((t for t in themes if t["id"] == selected_id), themes[0] if themes else None)
        if selected_theme:
            self.profile_theme_var.set(selected_theme["name"])
            variants = selected_theme.get("variants", {})
            self.profile_variant_combo.configure(values=list(variants))
            selected_variant = profile.get("ui", {}).get("defaultThemeVariant")
            self.profile_variant_var.set(selected_variant if selected_variant in variants else next(iter(variants)))
            self.profile_accent_var.set(variants[self.profile_variant_var.get()].get("accent", "#2b8c83"))
        self._profile_refresh_sections()
        self._refresh_profile_preview()

    def _profile_open_dossier_editor(self):
        if not self.profile_model:
            return
        window = tk.Toplevel(self)
        window.title("Справочники досье — Horizon OS")
        window.geometry("720x470")
        window.transient(self)
        window.columnconfigure(0, weight=1)
        window.rowconfigure(0, weight=1)
        notebook = ttk.Notebook(window)
        notebook.grid(row=0, column=0, sticky="nsew", padx=12, pady=12)
        window._profile_dossier_notebook = notebook
        self._profile_dossier_editor_window = window
        pages = {}
        for kind, title in (("rank", "Звания"), ("group", "Подразделения")):
            frame = ttk.Frame(notebook, padding=12)
            frame.columnconfigure(0, weight=1)
            frame.rowconfigure(0, weight=1)
            notebook.add(frame, text=title)
            listing = tk.Listbox(frame, height=12, exportselection=False,
                                 bg="#10171d", fg="#e7edf3",
                                 selectbackground="#285b56", relief="flat")
            listing.grid(row=0, column=0, columnspan=3, sticky="nsew")
            label_var, tag_var = tk.StringVar(), tk.StringVar()
            ttk.Label(frame, text="Название").grid(row=1, column=0, sticky="w", pady=(10, 0))
            ttk.Entry(frame, textvariable=label_var).grid(row=1, column=1, columnspan=2,
                                                         sticky="ew", pady=(10, 0))
            ttk.Label(frame, text="Короткий тег (для подразделения)").grid(
                row=2, column=0, sticky="w", pady=(6, 0))
            ttk.Entry(frame, textvariable=tag_var, width=14).grid(
                row=2, column=1, sticky="w", pady=(6, 0))
            status = ttk.Label(frame, text="ID и legacyIndex остаются стабильными.",
                               style="Muted.TLabel")
            status.grid(row=3, column=0, columnspan=3, sticky="w", pady=(8, 0))
            pages[kind] = {"list": listing, "label": label_var, "tag": tag_var, "status": status}

        def options(kind):
            key = "rankOptions" if kind == "rank" else "groupOptions"
            return self.profile_model["dossier"][key]

        def refresh(kind, select_id=None):
            widgets = pages[kind]
            listing = widgets["list"]
            listing.delete(0, tk.END)
            values = options(kind)
            for item in values:
                listing.insert(tk.END, f'{item["label"]}  ·  #{item["legacyIndex"]}')
            index = next((i for i, item in enumerate(values) if item["id"] == select_id), 0)
            if values:
                listing.selection_set(index)
                listing.activate(index)
                selected(kind)
            else:
                widgets["label"].set("")
                widgets["tag"].set("")

        def selected(kind):
            widgets = pages[kind]
            selection = widgets["list"].curselection()
            if not selection:
                return
            item = options(kind)[selection[0]]
            widgets["label"].set(item["label"])
            widgets["tag"].set(item.get("tag", ""))

        def edit(kind, action):
            widgets = pages[kind]
            selection = widgets["list"].curselection()
            try:
                if action == "add":
                    updated = add_dossier_option(
                        self.profile_model, kind, widgets["label"].get(),
                        widgets["tag"].get() if kind == "group" else None)
                    target = updated["dossier"]["rankOptions" if kind == "rank" else "groupOptions"][-1]["id"]
                else:
                    if not selection:
                        raise ProfileError("Сначала выберите запись")
                    item = options(kind)[selection[0]]
                    if action == "rename":
                        updated = rename_dossier_option(
                            self.profile_model, kind, item["id"], widgets["label"].get(),
                            widgets["tag"].get() if kind == "group" else None)
                        target = item["id"]
                    else:
                        updated = remove_dossier_option(self.profile_model, kind, item["id"])
                        target = None
                self.profile_model = updated
                refresh(kind, target)
                rank_options = self.profile_model["dossier"]["rankOptions"]
                group_options = self.profile_model["dossier"]["groupOptions"]
                self.profile_rank_ids = {item["label"]: item["id"] for item in rank_options}
                self.profile_group_ids = {item["label"]: item["id"] for item in group_options}
                defaults = self.profile_model["dossier"]["defaults"]
                self.profile_rank_combo.configure(values=list(self.profile_rank_ids))
                self.profile_group_combo.configure(values=list(self.profile_group_ids))
                self.profile_rank_var.set(next((label for label, oid in self.profile_rank_ids.items()
                                               if oid == defaults.get("rankId")), ""))
                self.profile_group_var.set(next((label for label, oid in self.profile_group_ids.items()
                                                if oid == defaults.get("groupId")), ""))
                self._refresh_profile_preview()
                self.status_var.set("Справочник изменён; сохраните профиль, чтобы записать изменения.")
            except ProfileError as error:
                messagebox.showerror("Справочник досье", str(error), parent=window)

        for kind, widgets in pages.items():
            widgets["list"].bind("<<ListboxSelect>>", lambda _event, k=kind: selected(k))
            actions = ttk.Frame(widgets["list"].master)
            actions.grid(row=4, column=0, columnspan=3, sticky="ew", pady=(12, 0))
            for label, action in (("Добавить", "add"), ("Переименовать", "rename"),
                                  ("Удалить", "delete")):
                ttk.Button(actions, text=label,
                           command=lambda k=kind, a=action: edit(k, a)).pack(
                               side=tk.LEFT, padx=(0, 8))
            refresh(kind)
        ttk.Label(window, text="Удаление заблокировано, если запись используется в стартовом досье или профиле доступа.",
                  style="Muted.TLabel").grid(row=1, column=0, sticky="w", padx=14, pady=(0, 12))

    def _profile_open_access_editor(self):
        if not self.profile_model:
            return None
        window = tk.Toplevel(self)
        window.title("Права доступа профиля — Horizon OS")
        window.geometry("760x560")
        window.minsize(680, 500)
        window.transient(self)
        window.columnconfigure(0, weight=1)
        window.rowconfigure(2, weight=1)
        self._profile_access_editor_window = window

        rank_options = sorted(
            self.profile_model["dossier"]["rankOptions"],
            key=lambda item: item["legacyIndex"])
        rank_labels = {
            f'{item["label"]}  ·  #{item["legacyIndex"]}': item
            for item in rank_options
        }
        rank_var = tk.StringVar(value=next(iter(rank_labels), ""))
        name_var = tk.StringVar()
        header = ttk.Frame(window, padding=(14, 14, 14, 8))
        header.grid(row=0, column=0, sticky="ew")
        header.columnconfigure(1, weight=1)
        ttk.Label(header, text="Звание").grid(row=0, column=0, sticky="w", padx=(0, 10))
        rank_combo = ttk.Combobox(
            header, textvariable=rank_var, values=list(rank_labels), state="readonly")
        rank_combo.grid(row=0, column=1, sticky="ew")
        ttk.Label(header, text="Название набора прав").grid(
            row=1, column=0, sticky="w", padx=(0, 10), pady=(10, 0))
        ttk.Entry(header, textvariable=name_var).grid(
            row=1, column=1, sticky="ew", pady=(10, 0))

        permissions_frame = ttk.LabelFrame(
            window, text="Разрешения профиля", padding=14)
        permissions_frame.grid(row=1, column=0, sticky="ew", padx=14, pady=8)
        permission_vars = {}
        for row, (permission_id, label) in enumerate(ACCESS_PERMISSION_LABELS.items()):
            value = tk.BooleanVar(value=False)
            permission_vars[permission_id] = value
            ttk.Checkbutton(
                permissions_frame, text=label, variable=value
            ).grid(row=row, column=0, sticky="w", pady=5)

        unknown_label = ttk.Label(
            window, text="", style="Muted.TLabel", wraplength=700, justify="left")
        unknown_label.grid(row=2, column=0, sticky="nw", padx=16, pady=(4, 8))
        warning = ttk.Label(
            window,
            text=("Важно: это настройки локального профиля, а не подтверждение полномочий "
                  "организатором. Они пока не применяются прошивкой как защищённая сетевая "
                  "авторизация. Право редактировать/удалять собственные точки определяется "
                  "владением точкой и здесь отдельно не переключается."),
            style="Muted.TLabel", wraplength=700, justify="left")
        warning.grid(row=3, column=0, sticky="ew", padx=16, pady=(0, 10))
        footer = ttk.Frame(window, padding=(14, 0, 14, 14))
        footer.grid(row=4, column=0, sticky="ew")
        status = ttk.Label(footer, text="Выбери звание и настрой разрешения.",
                           style="Muted.TLabel")
        status.pack(side=tk.LEFT, fill=tk.X, expand=True)

        def selected_rank():
            return rank_labels.get(rank_var.get())

        def load_rank(_event=None):
            rank = selected_rank()
            if rank is None:
                return
            access = next((
                item for item in self.profile_model["dossier"]["accessProfiles"]
                if item["legacyRankIndex"] == rank["legacyIndex"]
            ), None)
            current = set(access.get("permissions", [])) if access else set()
            name_var.set(access.get("name", rank["label"]) if access else rank["label"])
            for permission_id, variable in permission_vars.items():
                variable.set(permission_id in current)
            unknown = sorted(current.difference(ACCESS_PERMISSION_LABELS))
            if unknown:
                unknown_label.configure(
                    text=("Дополнительные разрешения не редактируются этим окном и будут "
                          "сохранены без изменений: " + ", ".join(unknown)))
            else:
                unknown_label.configure(
                    text="Неизвестные/дополнительные разрешения, если они есть, сохраняются.")
            status.configure(
                text=("Набор уже существует." if access else
                      "Для этого звания набор будет создан при сохранении."))

        def save_access():
            rank = selected_rank()
            if rank is None:
                messagebox.showerror("Права доступа", "Сначала выбери звание.", parent=window)
                return
            current = next((
                item for item in self.profile_model["dossier"]["accessProfiles"]
                if item["legacyRankIndex"] == rank["legacyIndex"]
            ), None)
            permissions = [
                item for item in (current.get("permissions", []) if current else [])
                if item not in ACCESS_PERMISSION_LABELS
            ]
            permissions.extend(
                permission_id for permission_id, variable in permission_vars.items()
                if variable.get()
            )
            try:
                self.profile_model = update_access_profile(
                    self.profile_model, rank["legacyIndex"], name_var.get(), permissions)
            except ProfileError as error:
                messagebox.showerror("Права доступа", str(error), parent=window)
                return
            self.status_var.set(
                "Права доступа изменены; сохрани профиль для записи изменений.")
            status.configure(text="Изменения внесены в профиль. Не забудь сохранить .hprofile.")
            self._refresh_profile_preview()

        rank_combo.bind("<<ComboboxSelected>>", load_rank)
        ttk.Button(footer, text="Сохранить в профиль", command=save_access).pack(
            side=tk.RIGHT, padx=(8, 0))
        ttk.Button(footer, text="Закрыть", command=window.destroy).pack(side=tk.RIGHT)
        load_rank()
        return window

    def _profile_current_theme(self):
        if not self.profile_model:
            return None, None
        theme_id = self.profile_theme_ids.get(self.profile_theme_var.get())
        theme = next((t for t in self.profile_model["themes"] if t["id"] == theme_id), None)
        if theme is None:
            return None, None
        variant = theme.get("variants", {}).get(self.profile_variant_var.get())
        return theme, variant

    def _profile_theme_changed(self):
        theme, _variant = self._profile_current_theme()
        if theme is None:
            return
        self.profile_variant_combo.configure(values=list(theme.get("variants", {})))
        if self.profile_variant_var.get() not in theme.get("variants", {}):
            self.profile_variant_var.set(next(iter(theme["variants"])))
        _theme, variant = self._profile_current_theme()
        if variant:
            self.profile_accent_var.set(variant.get("accent", "#2b8c83"))
        self._refresh_profile_preview()

    def _profile_apply_accent(self):
        theme, variant = self._profile_current_theme()
        color = self.profile_accent_var.get().strip()
        if variant is None or not re.fullmatch(r"#[0-9a-fA-F]{6}", color):
            messagebox.showerror("Цвет темы", "Укажи цвет в формате #RRGGBB.", parent=self)
            return
        variant["accent"] = color.upper()
        self._refresh_profile_preview()

    def _profile_refresh_sections(self, selected=0):
        self.profile_sections_list.delete(0, tk.END)
        if not self.profile_model:
            return
        sections = sorted(self.profile_model["ui"]["homeSections"],
                          key=lambda item: item["position"])
        for section in sections:
            self.profile_sections_list.insert(tk.END, section["label"])
        if sections:
            selected = max(0, min(selected, len(sections) - 1))
            self.profile_sections_list.selection_set(selected)
            self.profile_sections_list.activate(selected)
            self._profile_section_selected()
        self._refresh_profile_preview()

    def _profile_selected_index(self):
        selected = self.profile_sections_list.curselection()
        return selected[0] if selected else None

    def _profile_section_selected(self):
        index = self._profile_selected_index()
        if index is None or not self.profile_model:
            return
        sections = sorted(self.profile_model["ui"]["homeSections"],
                          key=lambda item: item["position"])
        if index < len(sections):
            self.profile_section_label_var.set(sections[index]["label"])

    def _profile_reindex_sections(self):
        sections = sorted(self.profile_model["ui"]["homeSections"],
                          key=lambda item: item["position"])
        for index, section in enumerate(sections):
            section["position"] = index if index < 6 else index + 1
        self.profile_model["ui"]["homeSections"] = sections

    def _profile_apply_section_label(self):
        index = self._profile_selected_index()
        if index is None or not self.profile_model:
            return
        label = self.profile_section_label_var.get().strip()
        if not label:
            messagebox.showerror("Раздел меню", "Название не может быть пустым.", parent=self)
            return
        sections = sorted(self.profile_model["ui"]["homeSections"],
                          key=lambda item: item["position"])
        sections[index]["label"] = label
        self._profile_refresh_sections(index)

    def _profile_add_section(self):
        if not self.profile_model:
            return
        sections = self.profile_model["ui"]["homeSections"]
        index = 1
        used = {section["id"] for section in sections}
        while f"custom.section.{index}" in used:
            index += 1
        sections.append({"id": f"custom.section.{index}", "label": "Новый раздел",
                         "icon": "apps", "position": 0})
        self._profile_reindex_sections()
        self._profile_refresh_sections(len(sections) - 1)

    def _profile_remove_section(self):
        index = self._profile_selected_index()
        if index is None or not self.profile_model:
            return
        sections = sorted(self.profile_model["ui"]["homeSections"],
                          key=lambda item: item["position"])
        if len(sections) <= 1:
            messagebox.showwarning("Раздел меню", "В профиле должен остаться хотя бы один раздел.",
                                   parent=self)
            return
        sections.pop(index)
        self.profile_model["ui"]["homeSections"] = sections
        self._profile_reindex_sections()
        self._profile_refresh_sections(max(0, index - 1))

    def _profile_move_section(self, delta):
        index = self._profile_selected_index()
        if index is None or not self.profile_model:
            return
        sections = sorted(self.profile_model["ui"]["homeSections"],
                          key=lambda item: item["position"])
        target = index + delta
        if not 0 <= target < len(sections):
            return
        sections[index], sections[target] = sections[target], sections[index]
        self.profile_model["ui"]["homeSections"] = sections
        self._profile_reindex_sections()
        self._profile_refresh_sections(target)

    def _refresh_profile_preview(self):
        if not getattr(self, "profile_model", None) or not hasattr(self, "profile_preview_tiles"):
            return
        theme, variant = self._profile_current_theme()
        if variant is None:
            return
        bg = variant.get("bg", "#10151B")
        panel = variant.get("panel", "#1B242E")
        text = variant.get("text", "#E7EDF3")
        dim = variant.get("textDim", "#AAB7C4")
        accent = variant.get("accent", "#2b8c83")
        for widget in self.profile_preview_tiles.winfo_children():
            widget.destroy()
        self.profile_preview.configure(bg=bg)
        self.profile_preview_title.configure(
            text=self.profile_brand_var.get() or self.profile_name_var.get(),
            bg=bg, fg=text)
        self.profile_preview_subtitle.configure(
            text=self.profile_subtitle_var.get(), bg=bg, fg=dim)
        self.profile_preview_tiles.configure(bg=bg)
        sections = list(self.profile_model["ui"]["homeSections"])
        sections.append(copy.deepcopy(self.profile_model["ui"]["fixedOsSection"]))
        sections.sort(key=lambda item: item["position"])
        for section in sections:
            fixed = section["id"] == "os.settings"
            tile = tk.Frame(self.profile_preview_tiles, bg=panel, padx=9, pady=8,
                            highlightthickness=1, highlightbackground=accent if fixed else bg)
            tile.pack(fill=tk.X, pady=3)
            tk.Label(tile, text=section["label"] + ("  ·  СИСТЕМНЫЙ" if fixed else ""),
                     bg=panel, fg=accent if fixed else text,
                     font=("Segoe UI", 9, "bold" if fixed else "normal"),
                     anchor="w").pack(fill=tk.X)
        tk.Label(self.profile_preview, text="Предпросмотр условный · не привязан к диагонали",
                 bg=bg, fg=dim, font=("Segoe UI", 8)).pack(anchor="w", pady=(10, 0))

    def _profile_prepare_for_save(self):
        if not self.profile_model:
            raise ProfileError("Сначала выбери профиль")
        profile = copy.deepcopy(self.profile_model)
        profile["name"] = self.profile_name_var.get().strip()
        if not profile["name"]:
            raise ProfileError("Название профиля не может быть пустым")
        profile["profileState"] = "draft"
        defaults = profile.setdefault("dossier", {}).setdefault("defaults", {})
        defaults["callsign"] = self.profile_callsign_var.get().strip()
        defaults["characterName"] = self.profile_character_var.get().strip()
        defaults["rankId"] = self.profile_rank_ids.get(self.profile_rank_var.get(), "")
        defaults["groupId"] = self.profile_group_ids.get(self.profile_group_var.get(), "")
        branding = profile.setdefault("ui", {}).setdefault("branding", {})
        branding["appTitle"] = self.profile_brand_var.get().strip() or profile["name"]
        branding["brandName"] = branding["appTitle"]
        branding["subtitle"] = self.profile_subtitle_var.get().strip()
        profile.setdefault("boot", {})["profileName"] = branding["appTitle"]
        profile["ui"]["defaultThemeId"] = self.profile_theme_ids.get(self.profile_theme_var.get())
        profile["ui"]["defaultThemeVariant"] = self.profile_variant_var.get()
        if self.profile_is_builtin:
            base = "custom." + profile["profileId"].removeprefix("builtin.")
            existing = {p["profileId"] for p in list_custom_profiles(self.profile_custom_dir)}
            candidate, suffix = base, 2
            while candidate in existing:
                candidate = f"{base}.{suffix}"
                suffix += 1
            profile["profileId"] = candidate
        return profile

    def _profile_save(self):
        try:
            profile = self._profile_prepare_for_save()
            path = filedialog.asksaveasfilename(
                parent=self, title="Сохранить пользовательский профиль",
                initialdir=self.profile_custom_dir,
                initialfile=profile["profileId"] + ".json",
                defaultextension=".json",
                filetypes=[("Профили JSON", "*.json")])
            if not path:
                return
            os.makedirs(self.profile_custom_dir, exist_ok=True)
            saved = save_profile(profile, path)
            self.profile_model = profile
            self.profile_is_builtin = False
            self._profile_refresh_sources(profile["profileId"])
            self.status_var.set(f"Профиль сохранён: {saved}")
            messagebox.showinfo("Профиль сохранён", f"Профиль записан в файл:\n{saved}", parent=self)
        except (OSError, ProfileError) as error:
            messagebox.showerror("Сохранение профиля", str(error), parent=self)

    def _profile_import(self):
        package_path = filedialog.askopenfilename(
            parent=self, title="Импорт переносимого профиля",
            filetypes=[("Профиль Horizon", "*.hprofile"), ("Все файлы", "*.*")])
        if not package_path:
            return
        staging_root = None
        installed_assets = None
        try:
            import tempfile
            with tempfile.TemporaryDirectory(prefix="horizon-profile-import-") as temporary:
                staging_root = os.path.join(temporary, "unpacked")
                profile = import_profile(package_path, staging_root)
                original_id = profile["profileId"]
                base = original_id
                if base.startswith("builtin."):
                    base = "custom." + base.removeprefix("builtin.")
                os.makedirs(self.profile_custom_dir, exist_ok=True)
                existing = {p["profileId"] for p in list_custom_profiles(self.profile_custom_dir)}
                candidate, suffix = base, 2
                while (candidate in existing or
                       os.path.exists(os.path.join(self.profile_custom_dir, candidate + ".json")) or
                       os.path.exists(os.path.join(self.profile_custom_dir, candidate))):
                    candidate = f"{base}.{suffix}"
                    suffix += 1
                profile["profileId"] = candidate
                profile_path = os.path.join(self.profile_custom_dir, candidate + ".json")
                staged_assets = os.path.join(staging_root, "assets")
                if os.path.isdir(staged_assets):
                    installed_assets = os.path.join(self.profile_custom_dir, candidate, "assets")
                    os.makedirs(os.path.dirname(installed_assets), exist_ok=False)
                    shutil.copytree(staged_assets, installed_assets)
                try:
                    save_profile(profile, profile_path)
                except Exception:
                    if installed_assets:
                        shutil.rmtree(os.path.dirname(installed_assets), ignore_errors=True)
                    raise
            self._profile_refresh_sources(candidate)
            self.status_var.set(f"Импортирован профиль: {profile['name']}")
            messagebox.showinfo("Импорт профиля",
                                f"Профиль «{profile['name']}» импортирован.\n{profile_path}",
                                parent=self)
        except (OSError, ProfileError, ValueError) as error:
            if installed_assets:
                profile_parent = os.path.dirname(installed_assets)
                profile_json = os.path.join(self.profile_custom_dir, os.path.basename(profile_parent) + ".json")
                if not os.path.exists(profile_json):
                    shutil.rmtree(profile_parent, ignore_errors=True)
            messagebox.showerror("Импорт профиля", str(error), parent=self)

    def _profile_export(self):
        try:
            profile = self._profile_prepare_for_save()
            path = filedialog.asksaveasfilename(
                parent=self, title="Экспорт переносимого профиля",
                defaultextension=".hprofile",
                initialfile=profile["profileId"] + ".hprofile",
                filetypes=[("Профиль Horizon", "*.hprofile")])
            if not path:
                return
            asset_root = os.path.join(self.profile_custom_dir, profile["profileId"], "assets")
            exported = export_profile(profile, path, asset_root if profile.get("assets") else None)
            self.status_var.set(f"Профиль экспортирован: {exported}")
            messagebox.showinfo("Экспорт профиля", f"Пакет создан:\n{exported}", parent=self)
        except (OSError, ProfileError) as error:
            messagebox.showerror("Экспорт профиля", str(error), parent=self)

    # --- пакет ---

    def browse_zip(self):
        path = filedialog.askopenfilename(
            title="Выбери ZIP-пакет прошивки или данных",
            filetypes=[("ZIP-пакеты", "*.zip"), ("Все файлы", "*.*")],
        )
        if path:
            self.load_zip_path(path)

    def browse_embedded_firmware(self):
        try:
            entries = load_catalog()
        except CatalogError as error:
            messagebox.showerror("Встроенный каталог прошивок", str(error), parent=self)
            return
        if not entries:
            messagebox.showinfo(
                "Каталог Horizon OS",
                "В этот выпуск приложения пока не встроены пакеты прошивок. "
                "Выбери ZIP вручную или скачай автономный release-пакет.",
                parent=self)
            return
        window = tk.Toplevel(self)
        window.title("Прошивки, встроенные в приложение")
        window.transient(self)
        window.grab_set()
        window.geometry("640x330")
        ttk.Label(window, text="Пакет прошивки · панель · версия",
                  style="Section.TLabel").pack(anchor="w", padx=16, pady=(16, 8))
        listing = tk.Listbox(window, exportselection=False, height=10,
                             bg="#10171d", fg="#e7edf3",
                             selectbackground="#285b56", activestyle="none")
        listing.pack(fill=tk.BOTH, expand=True, padx=16, pady=4)
        for entry in entries:
            listing.insert(tk.END, f'{entry["label"]}  [{entry["panel"]}″]  ·  {entry["filename"]}')
        listing.selection_set(0)
        def select_package(_event=None):
            selected = listing.curselection()
            if not selected:
                return
            path = entries[selected[0]]["file"]
            window.destroy()
            self.load_zip_path(path)
        listing.bind("<Double-Button-1>", select_package)
        footer = ttk.Frame(window)
        footer.pack(fill=tk.X, padx=16, pady=12)
        ttk.Button(footer, text="Установить выбранный пакет",
                   style="Primary.TButton", command=select_package).pack(side=tk.RIGHT)
        ttk.Button(footer, text="Отмена", command=window.destroy).pack(side=tk.RIGHT, padx=8)

    def load_zip_path(self, path):
        self._close_pkg()
        pkg = zpkg.ZipPackage(path)
        if not pkg.ok:
            self.zip_var.set("(не выбран)")
            self.pkg_info.config(text=f"Пакет не подошёл: {pkg.error}")
            self.status_var.set("Ошибка пакета.")
            messagebox.showerror("Пакет", f"Пакет не подошёл:\n{pkg.error}")
            return
        self.pkg = pkg
        # Каждый новый ZIP начинается с безопасных значений: старые галочки
        # очистки не должны незаметно переехать на следующую прошивку.
        self.erase_var.set(False)
        self.writefs_var.set(False)
        self.layout_var.set(False)
        self.map_var.set(True)
        self.points_var.set(True)
        if pkg.manifest.get("kind") == "map-data":
            self.erase_chk.grid_remove()
            self.writefs_chk.grid_remove()
            self.layout_chk.grid_remove()
            self.map_chk.grid()
            self.points_chk.grid()
            self.flash_btn.config(text="ОБНОВИТЬ КАРТУ/ТОЧКИ")
        else:
            self.map_chk.grid_remove()
            self.points_chk.grid_remove()
            self.erase_chk.grid()
            self.writefs_chk.grid()
            self.layout_chk.grid()
            self.flash_btn.config(text="ПРОШИТЬ")
        self.zip_var.set(path)
        self.overview_package.set(f"Выбран пакет: {os.path.basename(path)}")
        self.pkg_info.config(text=pkg.summary())
        try:
            self.pkg_baud = int(pkg.manifest.get("baud", 921600))
        except ValueError:
            self.pkg_baud = 921600
        self._update_bauds()
        self.flash_btn.config(state=tk.NORMAL)
        self.status_var.set("2. Проверь порт и выбери действие.")
        self.log_line(f"Выбран пакет: {path}\n{pkg.summary()}\n")

    def _close_pkg(self):
        if self.pkg is not None:
            self.pkg.close()
            self.pkg = None

    def _update_bauds(self):
        auto = f"Из пакета ({self.pkg_baud})"
        self.baud_combo.config(values=[auto, "921600", "460800", "230400", "115200"])
        self.baud_combo.set(auto)

    def baud_value(self):
        v = self.baud_combo.get()
        if v.startswith("Из пакета"):
            return ""
        return v

    # --- порты ---

    def refresh_ports(self):
        ports, err = flasher.list_serial_ports()
        if err:
            self.port_combo.config(values=[AUTO_PORT])
            self.port_combo.set(AUTO_PORT)
            self.overview_port.set(f"Порт недоступен: {err}")
            self.status_var.set(f"Порты: {err}")
            return
        devs = [p for p in (ports or []) if p.device]
        values = [AUTO_PORT] + [flasher.describe(p) for p in devs]
        cur = self.port_combo.get()
        self.port_combo.config(values=values)
        self.port_combo.set(cur if cur in values else AUTO_PORT)
        if not devs:
            self.overview_port.set("Порт: устройство не обнаружено")
            self.status_var.set("Порты: ничего не найдено (подключи USB платы кабелем с данными и жми Обновить).")
        else:
            self.overview_port.set(f"Порт: найдено {len(devs)} · выбран {self.port_combo.get()}")
            self.status_var.set(f"Порты: найдено {len(devs)} шт.")

    # --- прошивка ---

    def start_flash(self):
        if self.worker is not None and self.worker.is_alive():
            return
        if self.pkg is None or not self.pkg.ok:
            messagebox.showerror("Пакет", "Сначала выбери ZIP-пакет прошивки или данных.")
            return
        is_data = self.pkg.manifest.get("kind") == "map-data"
        selected = tuple(k for k, var in (("map", self.map_var), ("points", self.points_var)) if var.get())
        if is_data and not selected:
            messagebox.showerror("Опции", "Выбери карту и/или стартовые точки.")
            return
        if not is_data and self.erase_var.get() and not self.writefs_var.get():
            messagebox.showerror("Опции", "Полное стирание уничтожит данные. "
                                 "Для нового устройства отметь также «СТЕРЕТЬ данные». ")
            return
        if not is_data and self.erase_var.get() and not self.layout_var.get():
            messagebox.showerror("Опции", "Полное стирание требует также разрешить запись загрузчика и таблицы разделов.")
            return
        if not is_data and self.writefs_var.get() and not any(p["tag"] == "fs" for p in self.pkg.manifest["parts"]):
            messagebox.showerror("Опции", "В пакете нет файловой системы: очистка невозможна.")
            return
        if not is_data and self.writefs_var.get() and not messagebox.askyesno(
            "Удаление данных",
            "Будут удалены ВСЕ чаты, пользовательские и принятые точки и настройки. "
            "Отмена вернёт к выбору опций. Продолжить очистку?",
        ):
            return
        if not is_data and self.layout_var.get() and not messagebox.askyesno(
            "Запись загрузочной разметки",
            "Будут переписаны загрузчик и таблица разделов. Это не нужно для обычного "
            "перехода Горизонт ↔ Гермес и может сделать данные недоступными при другой разметке. "
            "Продолжить только для чистой установки/восстановления?",
        ):
            return
        if is_data and "map" in selected:
            multi = "tabs.csv" in self.pkg.manifest["files"]
            required = ("Для вкладок нужна прошивка 2.5.0 или новее. " if multi else
                        "Для карт разных размеров нужна прошивка 1.8.6.ZI или новее. ")
            if not messagebox.askyesno(
                "Совместимость карты", required +
                "На всех ПДА одному ID должна соответствовать одна и та же карта. "
                "Если заменяются только карты, прежние точки остаются и могут оказаться в другом месте. "
                "Продолжить?",
            ):
                return
        if is_data and "points" in selected and not messagebox.askyesno(
            "Замена стартовых точек",
            "Все прежние стартовые точки будут заменены точками пакета. Свои и принятые точки, "
            "чаты и отметки удаления сохранятся; старые ID могут оставаться скрытыми. Продолжить?",
        ):
            return
        self._set_busy(True)
        self.bar.config(mode="determinate")
        self.bar["value"] = 0
        self.write_stage = False
        self.status_var.set("Обновление данных..." if is_data else "Прошивка...")
        self.worker = FlashWorker(
            self.q, self.pkg.manifest, self.port_combo.get(), self.baud_value(),
            self.erase_var.get() if not is_data else False, not self.writefs_var.get(),
            pkgdir=self.pkg.pkgdir, selected=selected,
            write_layout=self.layout_var.get() if not is_data else False,
        )
        self.worker.start()

    def open_map_editor(self):
        if self.worker is not None and self.worker.is_alive():
            return
        if self.map_editor_window is not None:
            try:
                if self.map_editor_window.winfo_exists():
                    self.map_editor_window.deiconify()
                    self.map_editor_window.lift()
                    return self.map_editor_window
            except tk.TclError:
                self.map_editor_window = None
        # Import Tk-heavy editor lazily so headless CLI/safety tests can
        # import the flasher core without constructing optional Tk widgets.
        from map_editor import MapEditor
        editor = MapEditor(self, self.start_map_upload)
        editor.bind("<Destroy>", self._map_editor_destroyed, add="+")
        self.map_editor_window = editor
        return editor

    def _map_editor_destroyed(self, event):
        if event.widget is self.map_editor_window:
            self.map_editor_window = None

    def start_map_upload(self, project):
        if self.worker is not None and self.worker.is_alive():
            return
        choice = self.port_combo.get()
        try:
            port, port_vid, note = resolve_serial_port(
                choice, AUTO_PORT, flasher.list_serial_ports,
                auto_pick, selected_port_vid,
            )
        except ValueError as error:
            messagebox.showerror("Порт ПДА", str(error), parent=self.map_editor_window or self)
            return
        if note:
            self.log_line(note + "\n")
        try:
            baud = int(self.baud_value() or self.pkg_baud or 921600)
        except (TypeError, ValueError):
            messagebox.showerror("Скорость", "Выбрана неверная скорость USB.", parent=self.map_editor_window or self)
            return
        if self.map_editor_window is not None:
            self.map_editor_window.set_busy(True)
        self._set_busy(True)
        self.bar.stop()
        self.bar.config(mode="indeterminate")
        self.bar.start(20)
        self.status_var.set("Подготовка карт и резервного копирования...")
        self.log_line(f"\n--- Прямая запись проекта карт на {port} ({baud}) ---\n")
        self.worker = MapUploadWorker(self.q, project.snapshot(), port, baud, port_vid)
        self.worker.start()

    def poll(self):
        try:
            while True:
                kind, *rest = self.q.get_nowait()
                if kind == "log":
                    self.log_line(rest[0])
                    if self.write_stage:
                        pct = parse_progress(rest[0])
                        if pct is not None:
                            self.bar["value"] = pct
                            self.status_var.set(f"Запись прошивки... {pct}%")
                elif kind == "stage":
                    self.status_var.set(rest[0])
                    self.log_line(f"--- {rest[0]} ---\n")
                    self.write_stage = rest[0].startswith("Запись")
                elif kind == "progress":
                    v = rest[0]
                    if v == "marquee":
                        self.bar.config(mode="indeterminate")
                        self.bar.start(20)
                    else:
                        self.bar.stop()
                        self.bar.config(mode="determinate")
                        self.bar["value"] = v
                elif kind == "done":
                    ok, msg = rest
                    self.bar.stop()
                    self.bar.config(mode="determinate")
                    if ok:
                        self.bar["value"] = 100
                    self._set_busy(False)
                    self.worker = None
                    self.status_var.set(msg)
                    self.overview_package.set(msg)
                    self.header_status.configure(
                        text="●  ОПЕРАЦИЯ ЗАВЕРШЕНА" if ok else "●  ТРЕБУЕТСЯ ВНИМАНИЕ",
                        foreground="#69c7a8" if ok else "#e6b86b")
                    self.log_line(msg + "\n")
                    if ok:
                        messagebox.showinfo("Готово", msg, parent=self)
                    else:
                        messagebox.showerror("Ошибка", msg + "\n\nПодробности — в логе окна.",
                                             parent=self)
        except queue.Empty:
            pass
        self.after(100, self.poll)

    def _set_busy(self, busy):
        self.header_status.configure(
            text="●  ВЫПОЛНЯЕТСЯ ОПЕРАЦИЯ" if busy else "●  ГОТОВ К РАБОТЕ",
            foreground="#e6b86b" if busy else "#69c7a8")
        st = tk.DISABLED if busy else tk.NORMAL
        self.browse_btn.config(state=st)
        self.refresh_btn.config(state=st)
        self.port_combo.config(state=tk.DISABLED if busy else "readonly")
        self.baud_combo.config(state=tk.DISABLED if busy else "readonly")
        self.erase_chk.config(state=st)
        self.writefs_chk.config(state=st)
        self.layout_chk.config(state=st)
        self.map_chk.config(state=st)
        self.points_chk.config(state=st)
        self.flash_btn.config(state=tk.DISABLED if busy or self.pkg is None else tk.NORMAL)
        self.map_editor_btn.config(state=st)
        if self.map_editor_window is not None:
            try:
                if self.map_editor_window.winfo_exists():
                    self.map_editor_window.set_busy(busy)
            except tk.TclError:
                self.map_editor_window = None

    # --- лог и выход ---

    def log_line(self, s):
        self.log.config(state=tk.NORMAL)
        self.log.insert(tk.END, s)
        if int(self.log.index("end-1c").split(".")[0]) > LOG_LINE_CAP:
            self.log.delete("1.0", f"{LOG_LINE_CAP // 2}.0")
        self.log.see(tk.END)
        self.log.config(state=tk.DISABLED)

    def save_log(self):
        path = filedialog.asksaveasfilename(
            title="Сохранить лог",
            defaultextension=".txt",
            filetypes=[("Текстовые файлы", "*.txt"), ("Все файлы", "*.*")],
        )
        if not path:
            return
        try:
            with open(path, "w", encoding="utf-8") as f:
                f.write(self.log.get("1.0", tk.END))
            self.status_var.set(f"Лог сохранён: {path}")
        except OSError as e:
            messagebox.showerror("Лог", f"Не могу сохранить:\n{e}")

    def on_close(self):
        if self.worker is not None and self.worker.is_alive():
            messagebox.showwarning(
                "Прошивка идёт",
                "Сейчас идёт запись — окно закрыть нельзя (обрыв связи "
                "испортит прошивку). Дождись конца.",
            )
            return
        if self.map_editor_window is not None:
            try:
                if self.map_editor_window.winfo_exists():
                    self.map_editor_window.close_editor()
                    if self.map_editor_window is not None and self.map_editor_window.winfo_exists():
                        return
            except tk.TclError:
                self.map_editor_window = None
        self._close_pkg()
        self.destroy()


def main():
    try:
        # Developer/CI smoke test of the frozen GUI. It opens real widgets and
        # checks packaged data without scanning ports or writing to hardware.
        if sys.argv[1:] == ["--self-test"]:
            import tempfile
            original_list_ports = flasher.list_serial_ports
            original_showerror = messagebox.showerror
            flasher.list_serial_ports = lambda: ([], None)
            messagebox.showerror = lambda title, message, **_kwargs: (_ for _ in ()).throw(
                RuntimeError(f"{title}: {message}"))
            app = None
            trace_fd, trace_path = tempfile.mkstemp(prefix="hzflash-selftest-", suffix=".txt")
            try:
                with os.fdopen(trace_fd, "w", encoding="utf-8") as trace:
                    faulthandler.dump_traceback_later(35, file=trace)
                    try:
                        app = App()
                        import gui_smoke
                        gui_smoke.run(app)
                    finally:
                        faulthandler.cancel_dump_traceback_later()
                        trace.write(f"Self-test completed or raised; diagnostic file: {trace_path}\\n")
            finally:
                flasher.list_serial_ports = original_list_ports
                messagebox.showerror = original_showerror
                if app is not None:
                    app.destroy()
            return 0
        app = App()
        app.mainloop()
    except Exception:
        import tempfile
        tb = traceback.format_exc()
        # У PyInstaller --windowed stderr может быть None: аварийный лог
        # и диалог должны работать даже без консоли.
        try:
            if sys.stderr is not None:
                print(tb, file=sys.stderr)
        except Exception:
            pass
        try:
            fd, path = tempfile.mkstemp(prefix="hzflash-error-", suffix=".txt")
            with os.fdopen(fd, "w", encoding="utf-8") as f:
                f.write(tb)
        except OSError:
            path = "(лог записать не смог)"
        if sys.argv[1:] != ["--self-test"]:
            try:
                messagebox.showerror(
                    "Сервисный Центр Горизонт",
                    f"Непредвиденная ошибка:\n{tb[-1500:]}\n\nПолный текст: {path}",
                )
            except Exception:
                pass
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
