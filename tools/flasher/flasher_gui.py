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
from contextlib import contextmanager
from datetime import datetime, timedelta, timezone
import faulthandler
import hashlib
import os
from pathlib import Path
import queue
import shutil
import re
import sys
from tempfile import TemporaryDirectory
import time
from uuid import uuid4
import tkinter as tk
import traceback
from tkinter import filedialog, messagebox, scrolledtext, ttk

_HERE = os.path.dirname(os.path.abspath(__file__))
_TOOLS = os.path.dirname(_HERE)
if _HERE not in sys.path:
    sys.path.insert(0, _HERE)
if _TOOLS not in sys.path:
    sys.path.insert(0, _TOOLS)

from service_center.device_service import (  # noqa: E402
    CHANNEL_KEYS, DeviceWorker, ServiceRejected, apply_device_configuration, apply_profile_settings,
    device_configuration_command, enter_uart_download, probe_device_info, read_device_configuration,
    request_rom_download, resolve_serial_port, probe_restarted_device as probe_after_reset, verify_running_version,
)
from service_center.usb_diagnostics import SessionLog, UsbLogMonitor, decode_backtraces, anonymous_summary  # noqa: E402
from service_center.profile_bundle import encode_dossier_bundle  # noqa: E402
from service_center.menu_icons import (  # noqa: E402
    MENU_ICON_ACTIONS, MENU_ICON_LABELS, MENU_ICON_SETS, icon_mask,
)
from service_center.profile_logo import LOGO_HEIGHT, LOGO_WIDTH, MAX_LOGO_PNG, encode_logo  # noqa: E402
from firmware_catalog import CatalogError, load_catalog  # noqa: E402
from service_center.horizon_profiles import (  # noqa: E402
    ProfileError, ACCESS_PERMISSION_BITS, ACCESS_PERMISSION_LABELS, PROFILE_FONT_FAMILIES, add_dossier_option, add_theme,
    builtin_profiles, export_profile, import_profile, list_custom_profiles, rename_dossier_option,
    rank_access_profile, rename_theme, remove_dossier_option, remove_theme, save_profile, set_wallet_options, update_access_profile,
    update_theme_palette,
)
from device_transport import EspToolTransport  # noqa: E402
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


def service_device(port, vid):
    if vid not in flasher.VID_PREFERRED:
        raise ValueError("Выбери порт ПДА. На 3,5″ используется USB J2, на 5″ — USB-C (CH340).")
    info = probe_device_info(port, timeout=1.5)
    if not info or (vid in flasher.VID_USB_UART and info["panel"] != "50"):
        raise ValueError("ПДА не ответил по сервисному порту. Проверь подключение и версию Horizon OS.")
    return info


def probe_restarted_device(port, panel, expected=None):
    return probe_after_reset(port, panel, expected, probe=probe_device_info)


def map_transport(manifest, port, baud, vid, info=None):
    info = info or service_device(port, vid)
    if info["panel"] != "50" and not request_rom_download(port, expected=info):
        raise ValueError("ПДА не подтвердил переход в загрузчик. Данные не записаны.")
    config = dict(manifest, panel=info["panel"], _reset_modes=("no-reset", "watchdog-reset"))
    transport = EspToolTransport(flasher, config, port, min(baud, flasher.PREFLIGHT_BAUD), vid,
                                 keep_uart_session=info["panel"] == "50" or vid in flasher.VID_USB_UART)
    return info, transport


@contextmanager
def map_write_session(transport, port, expected):
    try:
        with transport.session():
            try:
                if expected["panel"] == "50":
                    print(f"USB-C {port} · проверка загрузчика ESP32-S3 на 115200")
                    link = request_rom_download(port, expected=expected, keep_open=True)
                    if not link:
                        raise ValueError("ПДА не подтвердил переход в загрузчик.")
                    transport.confirm_map_rom(link)
                yield
            except (data_update.MapPatchRejected, OSError, RuntimeError, ValueError) as failure:
                if transport.write_attempted is not False:
                    raise
                try:
                    if expected["panel"] != "50" or transport.can_restart():
                        transport.restart_without_write()
                except (OSError, RuntimeError, ValueError) as reset_error:
                    print(f"Перезапуск после отказа подготовки: {reset_error}")
                if isinstance(failure, data_update.MapPatchRejected):
                    raise
                raise data_update.MapPatchRejected(f"{str(failure).rstrip('.')}. Запись не начата.") from failure
    except data_update.MapPatchRejected as error:
        # Probe only after the ROM loader has released the selected COM.
        try:
            running = probe_restarted_device(port, expected["panel"], expected)
        except (OSError, ValueError):
            running = None
        status = "Запуск прежней прошивки подтверждён." if running else "Запуск прежней прошивки не подтверждён."
        raise data_update.MapPatchRejected(f"{error} {status}") from error


def upload_map_data(events, manifest, directory, selected, port, baud, vid):
    data_update.validate_manifest(manifest, directory)
    try:
        data_update.check_package_fits(manifest, directory)
    except ValueError as error:
        raise data_update.MapPatchRejected(f"{error}. Запись не начата.") from error
    info, transport = map_transport(manifest, port, baud, vid)
    events.put(("progress", "marquee"))
    with map_write_session(transport, port, info):
        return data_update.update_device(
            manifest, directory, selected, port, baud,
            progress=lambda text: events.put(("stage", text)),
            vid_hint=vid, transport=transport, initial_no_reset=True,
        )


class MapWorker(DeviceWorker):
    def go(self):
        try:
            return self.upload()
        except data_update.MapPatchRejected as error:
            print(f"Отказ подготовки карт: {error}")
            raise ServiceRejected(str(error)) from error


class MapDataWorker(MapWorker):
    def __init__(self, events, filename, port, vid):
        super().__init__(events)
        self.filename, self.port, self.vid = filename, port, vid

    def upload(self):
        with zpkg.ZipPackage(self.filename) as package:
            if not package.ok:
                raise ValueError(package.error)
            if package.manifest.get("kind") != "map-data":
                raise ValueError("Этот ZIP содержит прошивку. Выбери ZIP карт и точек.")
            backup = upload_map_data(self.q, package.manifest, package.pkgdir, {"map", "points"},
                                     self.port, 921600, self.vid)
        self.q.put(("progress", 100))
        return True, f"Данные карт записаны. Резервная копия: {backup}"


class FlashWorker(DeviceWorker):
    """Запись прошивки в фоне. Протокол очереди: log/stage/progress/done."""

    def __init__(self, q, manifest, port_choice, baud_choice, erase_all, skip_fs,
                 pkgdir=None, selected=(), write_layout=False, manual_boot=False):
        super().__init__(q)
        self.manifest = manifest
        self.port_choice = port_choice
        self.baud_choice = baud_choice
        self.erase_all = erase_all
        self.skip_fs = skip_fs
        self.pkgdir = pkgdir
        self.selected = selected
        self.write_layout = write_layout
        self.manual_boot = bool(manual_boot)

    def error_text(self, error):
        return str(error) or type(error).__name__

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
            backup = upload_map_data(self.q, m, self.pkgdir, self.selected, port, baud, port_vid)
            self.q.put(("progress", 100))
            return True, f"Карты и точки обновлены. Резервная копия: {backup}"

        if self.erase_all and self.skip_fs:
            self.fail("Полное стирание и сохранение ФС несовместимы")
            return
        if self.erase_all and not self.write_layout:
            self.fail("Полное стирание требует явного разрешения переписать загрузчик и таблицу разделов")
            return
        print(f"{flasher.APP}: прошивка ПДА")
        print(f"Встроенная сборка: {m.get('name', '?')}")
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
            uart_target = m.get("panel") == "50"
            service_ack = False
            expected_device = None
            preentered_download = self.manual_boot or (self.erase_all and not uart_target)
            if preentered_download:
                print("Устройство уже в режиме загрузки BOOT/RESET.")
            elif uart_target:
                self.q.put(("stage", "ПДА переводится в режим обновления через USB-C…"))
                expected_device = enter_uart_download(port, "50", probe=probe_device_info, request=request_rom_download)
                service_ack = True
                preentered_download = True
            elif not self.erase_all:
                if port_vid != flasher.VID_ESP_JTAG:
                    raise ValueError("Для этой панели выбери USB OTG J2 или ручной режим BOOT/RESET.")
                self.q.put(("stage", "ПДА переводится в режим обновления через USB J2…"))
                expected_device = service_device(port, port_vid)
                if m.get("panel") and expected_device["panel"] != m["panel"]:
                    raise ValueError("ПДА сообщил другую модель панели. Запись запрещена.")
                service_ack = request_rom_download(port, expected=expected_device)
                if not service_ack:
                    raise ValueError("ПДА не подтвердил переход в загрузчик через USB J2.")
                preentered_download = True
            def writing():
                self.q.put(("stage", "Запись прошивки с полным стиранием…" if self.erase_all else "Запись прошивки..."))
                self.q.put(("progress", 0))

            code, err = flasher.program_firmware(
                m, port, baud, self.skip_fs, self.write_layout, self.erase_all,
                port_vid=port_vid, preentered_download=preentered_download,
                writing=writing,
            )
        except flasher.PreflightRejected as error:
            if not service_ack:
                self.fail(str(error))
                return
            link = "USB-C (CH340K)" if uart_target else "USB J2"
            if not uart_target:
                from device_transport import EspToolTransport
                try:
                    EspToolTransport(flasher, m, port, flasher.PREFLIGHT_BAUD, port_vid).restart_without_write()
                except (OSError, ValueError, RuntimeError) as reset_error:
                    print(f"{link}: ошибка перезапуска: {reset_error}")
            try:
                running = probe_restarted_device(port, m.get("panel"), expected_device)
            except (OSError, ValueError) as probe_error:
                print(probe_error)
                running = None
            status = "Запуск прежней прошивки подтверждён." if running else "Запуск не подтверждён. Проверьте подключение и нажмите RST."
            self.fail(f"{error} {link}. {status}")
            return
        except (OSError, ValueError, RuntimeError) as e:
            self.fail(str(e))
            return

        if err or code != 0:
            self.fail(flasher.fail_text("Запись не удалась", code, err, buttonless=service_ack))
            return
        self.q.put(("progress", 100))
        target = m.get("fw_version")
        known_version = bool(target and target != "unknown")
        if known_version or port_vid in flasher.VID_PREFERRED:
            self.q.put(("stage", "Проверка запуска Horizon OS по USB…"))
            try:
                info = probe_restarted_device(port, m.get("panel"), expected_device)
                if known_version:
                    verify_running_version(info, target)
            except ValueError as error:
                return False, f"Запись завершена. {error}"
            if info:
                return True, f"Прошивка записана. ПДА ответил по USB · Horizon OS {info['version']}."
            return True, (
                "Прошивка записана. Запуск по USB пока не подтверждён. "
                "Если ПДА остался в загрузчике, отпусти BOOT и нажми RESET, затем обнови «Обзор»."
            )
        return True, "Запись прошивки завершена."


class ProfileTransferWorker(DeviceWorker):
    def __init__(self, events, port, profile, masks, bundle, expected):
        super().__init__(events)
        self.port = port
        self.profile = profile
        self.masks = masks
        self.bundle = bundle
        self.expected = expected

    def go(self):
        self.q.put(("stage", "Перенос профиля по USB…"))
        wallet = self.profile["wallet"]
        restart = apply_profile_settings(
            self.port, self.masks, wallet["enabled"], wallet["currencyLabel"],
            currency_forms=wallet.get("currencyForms"),
            bundle=self.bundle, expected=self.expected,
        )
        if restart:
            self.q.put(("profile_restart", restart))
            time.sleep(restart + 0.25)
            return True, f"Профиль «{self.profile['name']}» записан. ПДА перезапускается."
        return True, f"Профиль «{self.profile['name']}» записан. Перезапусти ПДА."


class DeviceSetupWorker(DeviceWorker):
    def __init__(self, events, port, command, expected):
        super().__init__(events)
        self.port = port
        self.command = command
        self.expected = expected

    def go(self):
        self.q.put(("stage", "Настройка персонажа по USB…"))
        restart = apply_device_configuration(self.port, self.command, expected=self.expected)
        if restart:
            self.q.put(("profile_restart", restart))
            time.sleep(restart + 0.25)
        return True, "Настройки устройства записаны."


class DeviceReadWorker(DeviceWorker):
    def __init__(self, events, port, vid):
        super().__init__(events)
        self.port, self.vid = port, vid

    def go(self):
        self.q.put(("stage", "Чтение настроек устройства…"))
        expected = service_device(self.port, self.vid)
        self.q.put(("device_data", read_device_configuration(self.port, expected), self.port))
        return True, f"Данные ПДА прочитаны · {self.port}."


class MapUploadWorker(MapWorker):
    """Upload a desktop map project using the main Service Center queue."""

    def __init__(self, q, project, port, baud, vid_hint=None):
        super().__init__(q)
        self.project = project
        self.port = port
        self.baud = baud
        self.vid_hint = vid_hint

    def upload(self):
        self.q.put(("stage", "Проверка ПДА и проекта карт…"))
        info = service_device(self.port, self.vid_hint)
        self.project.panel = info["panel"]
        self.project.validate()
        estimate = editor_data.estimate_image_bytes(self.project)
        reserve = data_update.MIN_FREE_BLOCKS * data_update.BLOCK // 1024
        self.q.put(("stage", f"Оценка до ROM: изображения {estimate} байт без CSV и служебных блоков. "
                             f"Обязательный резерв {reserve} КиБ. Свободное место пока неизвестно."))
        _, transport = map_transport({"chip": "esp32s3"}, self.port, self.baud, self.vid_hint, info)
        with map_write_session(transport, self.port, info):
            backup = editor_data.upload_project(
                self.project, self.port, self.baud,
                progress=lambda text: self.q.put(("stage", text)),
                vid_hint=self.vid_hint, transport=transport,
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
        self.usb_monitor = None
        self.usb_events = queue.Queue()
        self.capture_port = ""
        self.capture = SessionLog()
        self.captures = {"": self.capture}
        self.capture_info = {}
        self.diagnostic_devices = {}
        self.map_editor = None
        self.device_info = None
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
            ("device", "▤   Устройство"),
            ("maps", "⌖   Карты"),
            ("diagnostics", "◌   Диагностика"),
        ]
        for key, label in nav_items:
            button = ttk.Button(rail, text=label, style="Nav.TButton",
                                command=lambda page=key: self.show_page(page))
            button.pack(fill=tk.X, padx=10, pady=3)
            self.nav_buttons[key] = button
        tk.Frame(rail, bg="#293740", height=1).pack(fill=tk.X, padx=16, pady=16)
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
        self.pages["device"] = ttk.Frame(self.page_host)
        self.pages["maps"] = ttk.Frame(self.page_host)
        self.pages["diagnostics"] = ttk.Frame(self.page_host)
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
        self.overview_device = tk.StringVar(value="Версия и модель ПДА недоступны")
        tk.Label(device_card, textvariable=self.overview_device, bg="#18222b", fg="#e7edf3",
                 font=("Segoe UI", 10), justify="left").pack(anchor="w", pady=(10, 0))
        tk.Label(device_card, textvariable=self.overview_port, bg="#18222b",
                 fg="#d0d9df", font=("Segoe UI", 10)).pack(anchor="w", pady=(22, 0))
        ttk.Button(device_card, text="Обновить список портов",
                   command=self.refresh_ports).pack(anchor="w", pady=(12, 0))

        actions = tk.Frame(overview, bg="#18222b", padx=20, pady=20)
        actions.grid(row=0, column=1, sticky="nsew")
        tk.Label(actions, text="БЫСТРЫЕ ДЕЙСТВИЯ", bg="#18222b", fg="#79aaa4",
                 font=("Segoe UI", 9, "bold")).pack(anchor="w")
        ttk.Button(actions, text="Перейти к прошивке",
                   command=lambda: self.show_page("firmware")).pack(fill=tk.X, pady=4)
        self.overview_package = tk.StringVar(value="Ожидает установки")
        tk.Label(actions, textvariable=self.overview_package, bg="#18222b",
                 fg="#8d9baa", font=("Segoe UI", 9), wraplength=230,
                 justify="left").pack(anchor="w", pady=(18, 0))

        # Firmware workspace: the catalog is embedded in the EXE; no package picker.
        page = self.pages["firmware"]
        page.columnconfigure(0, weight=1)
        page.rowconfigure(3, weight=1)
        package_card = ttk.Frame(page, style="Card.TFrame", padding=18)
        package_card.grid(row=0, column=0, sticky="ew", pady=(0, 12))
        package_card.columnconfigure(0, weight=1)
        ttk.Label(package_card, text="СВОДКА УСТАНОВКИ", style="Section.TLabel").grid(
            row=0, column=0, sticky="w", pady=(0, 8))
        self.pkg_info = tk.Label(
            package_card,
            text="Подключи ПДА. Сервисный Центр определит панель и подберёт встроенную прошивку.",
            justify=tk.LEFT, anchor=tk.W, bg="#18222b", fg="#a6b4bf",
            padx=0, pady=4, font=("Segoe UI", 10), wraplength=900)
        self.pkg_info.grid(row=1, column=0, sticky="ew")
        version_row = ttk.Frame(package_card)
        version_row.grid(row=2, column=0, sticky="ew", pady=(10, 0))
        version_row.columnconfigure(1, weight=1)
        ttk.Label(version_row, text="Версия Horizon OS").grid(row=0, column=0, sticky="w")
        self.firmware_version_var = tk.StringVar(value="")
        self.firmware_version_combo = ttk.Combobox(
            version_row, textvariable=self.firmware_version_var,
            state="disabled", values=(), width=32)
        self.firmware_version_combo.grid(row=0, column=1, sticky="ew", padx=(12, 0))
        self.firmware_version_combo.bind(
            "<<ComboboxSelected>>", lambda _event: self._select_embedded_firmware())
        self._firmware_catalog_cache = None
        self._firmware_catalog_items = {}

        connection_card = ttk.Frame(page, style="Card.TFrame", padding=18)
        connection_card.grid(row=1, column=0, sticky="ew", pady=(0, 12))
        connection_card.columnconfigure(1, weight=1)
        ttk.Label(connection_card, text="ПОДКЛЮЧЕНИЕ", style="Section.TLabel").grid(
            row=0, column=0, columnspan=3, sticky="w", pady=(0, 10))
        ttk.Label(connection_card, text="USB / COM-порт").grid(row=1, column=0, sticky="w")
        self.port_combo = ttk.Combobox(connection_card, state="readonly", values=[AUTO_PORT])
        self.port_combo.set(AUTO_PORT)
        self.port_combo.grid(row=1, column=1, sticky="ew", padx=10)
        self.port_combo.bind("<<ComboboxSelected>>",
                             lambda _event: self._probe_selected_device())
        self.refresh_btn = ttk.Button(connection_card, text="Обновить",
                                      command=self.refresh_ports)
        self.refresh_btn.grid(row=1, column=2)
        ttk.Label(connection_card, text="Целевая панель").grid(
            row=2, column=0, sticky="w", pady=(12, 0))
        self.firmware_target_var = tk.StringVar(value="3.5″ · SPI")
        self.firmware_target_combo = ttk.Combobox(
            connection_card, textvariable=self.firmware_target_var,
            state="readonly", values=("3.5″ · SPI", "5.0″ · RGB"), width=22)
        self.firmware_target_combo.grid(
            row=2, column=1, sticky="w", padx=10, pady=(12, 0))
        self.firmware_target_combo.bind(
            "<<ComboboxSelected>>", lambda _event: self._select_embedded_firmware())
        self.first_install_var = tk.BooleanVar(value=False)
        self.first_install_check = ttk.Checkbutton(
            connection_card,
            text="Первичная установка с полным стиранием",
            variable=self.first_install_var, command=self._update_firmware_summary)
        self.first_install_check.grid(
            row=3, column=0, columnspan=3, sticky="w", pady=(12, 0))
        self.boot_mode_var = tk.BooleanVar(value=False)
        ttk.Checkbutton(connection_card, text="ПДА уже в загрузчике (BOOT/RESET)",
                        variable=self.boot_mode_var).grid(row=4, column=0, columnspan=3, sticky="w")
        options_card = ttk.Frame(page, style="Card.TFrame", padding=18)
        options_card.grid(row=2, column=0, sticky="ew", pady=(0, 12))
        options_card.columnconfigure(0, weight=1)
        ttk.Label(options_card, text="УСТАНОВКА", style="Section.TLabel").grid(
            row=0, column=0, sticky="w", pady=(0, 8))
        self.flash_btn = ttk.Button(
            options_card, text="УСТАНОВИТЬ ПРОШИВКУ", style="Primary.TButton",
            command=self.start_flash, state=tk.DISABLED)
        self.flash_btn.grid(row=1, column=0, sticky="ew", pady=(6, 0))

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

        self._build_device_page()
        self._build_profile_page()
        self._build_map_page()
        self._build_diagnostics_page()
        self.show_page("overview")

    def _build_device_page(self):
        page = self.pages["device"]
        page.columnconfigure(0, weight=1)
        card = ttk.Frame(page, style="Card.TFrame", padding=18)
        card.grid(sticky="ew")
        card.columnconfigure(1, weight=1)
        ttk.Label(card, text="ПЕРСОНАЖ", style="Section.TLabel").grid(
            row=0, column=0, columnspan=2, sticky="w")
        self.profile_callsign_var = tk.StringVar()
        self.profile_character_var = tk.StringVar()
        self.profile_rank_var = tk.StringVar()
        self.profile_group_var = tk.StringVar()
        self.device_balance_var = tk.StringVar()
        self.device_current_balance = tk.StringVar()
        for row, label, var in (
            (1, "Позывной", self.profile_callsign_var),
            (2, "Имя персонажа", self.profile_character_var),
            (5, "Новый баланс", self.device_balance_var),
        ):
            ttk.Label(card, text=label).grid(row=row, column=0, sticky="w", padx=(0, 12), pady=6)
            ttk.Entry(card, textvariable=var).grid(row=row, column=1, sticky="ew", pady=6)
        for row, label, var, name in (
            (3, "Ранг", self.profile_rank_var, "profile_rank_combo"),
            (4, "Группировка", self.profile_group_var, "profile_group_combo"),
        ):
            ttk.Label(card, text=label).grid(row=row, column=0, sticky="w", pady=6)
            combo = ttk.Combobox(card, textvariable=var, state="readonly")
            combo.grid(row=row, column=1, sticky="ew", pady=6)
            setattr(self, name, combo)
        ttk.Label(card, text="Пустое поле баланса сохраняет текущую сумму.",
                  style="Muted.TLabel").grid(row=6, column=1, sticky="w")
        ttk.Label(card, textvariable=self.device_current_balance, style="Muted.TLabel").grid(
            row=6, column=0, sticky="w")
        ttk.Label(card, text="НАЗНАЧЕНИЕ РАДИОКАНАЛОВ", style="Section.TLabel").grid(
            row=7, column=0, columnspan=2, sticky="w", pady=(16, 0))
        self.device_channels = []
        self.device_radio = []
        radio = ttk.Frame(card)
        radio.grid(row=8, column=0, columnspan=2, sticky="ew", pady=(6, 0))
        radio.columnconfigure(2, weight=1)
        for column, title in enumerate(("Раздел", "Канал", "Имя в эфире", "Ключ")):
            ttk.Label(radio, text=title).grid(row=0, column=column, sticky="w", padx=4)
        for index, (label, default_name) in enumerate((
            ("Общий чат", "GENERAL"), ("Группировка", "GROUP"), ("Объявления", "INFO")
        )):
            row = index + 1
            slot = tk.StringVar(value=str(index))
            air_name = tk.StringVar()
            key = tk.StringVar(value=CHANNEL_KEYS[-1])
            self.device_channels.append(slot)
            self.device_radio.append((air_name, key))
            ttk.Label(radio, text=label).grid(row=row, column=0, sticky="w", padx=4, pady=4)
            ttk.Combobox(radio, textvariable=slot, state="readonly", width=4,
                         values=tuple(range(0 if index == 0 else 1, 8))).grid(row=row, column=1, padx=4)
            ttk.Entry(radio, textvariable=air_name).grid(row=row, column=2, sticky="ew", padx=4)
            ttk.Label(radio, text=f"По умолчанию: {default_name}", style="Muted.TLabel").grid(
                row=row, column=4, sticky="w", padx=4)
            ttk.Combobox(radio, textvariable=key, state="readonly", values=CHANNEL_KEYS).grid(
                row=row, column=3, sticky="ew", padx=4)
        ports = ttk.Frame(card)
        ports.grid(row=11, column=0, columnspan=2, sticky="ew", pady=(12, 0))
        ports.columnconfigure(1, weight=1)
        ttk.Label(ports, text="USB / COM-порт").grid(row=0, column=0, padx=(0, 12))
        self.device_port_combo = ttk.Combobox(ports, state="readonly")
        self.device_port_combo.grid(row=0, column=1, sticky="ew")
        self.device_port_combo.bind("<<ComboboxSelected>>", self._device_port_changed)
        ttk.Button(ports, text="Обновить", command=self._refresh_device_ports).grid(
            row=0, column=2, padx=(8, 0))
        self.device_read_btn = ttk.Button(card, text="Прочитать данные", command=self._device_read)
        self.device_read_btn.grid(row=12, column=0, sticky="w", pady=(14, 0))
        self.device_apply_btn = ttk.Button(card, text="Записать настройки устройства…",
                                           style="Primary.TButton", command=self._device_apply)
        self.device_apply_btn.grid(row=12, column=1, sticky="e", pady=(14, 0))

    def _device_port_changed(self, _event=None):
        self.port_combo.set(self.device_port_combo.get())
        self.device_current_balance.set("")
        self._probe_selected_device()

    def _refresh_device_ports(self):
        if self.worker is not None and self.worker.is_alive():
            return
        self.refresh_ports()
        self._sync_device_port()

    def _sync_device_port(self):
        self.device_port_combo.configure(values=self.port_combo.cget("values"))
        self.device_port_combo.set(self.port_combo.get())

    def _device_read(self):
        if self.worker is not None and self.worker.is_alive():
            return
        try:
            port, vid, _ = resolve_serial_port(
                self.port_combo.get(), AUTO_PORT, flasher.list_serial_ports,
                auto_pick, selected_port_vid,
            )
        except (OSError, ValueError) as error:
            messagebox.showerror("Чтение устройства", str(error), parent=self)
            return
        self._set_busy(True)
        self.worker = DeviceReadWorker(self.q, port, vid)
        self.worker.start()

    def _show_device_configuration(self, settings, port):
        self.profile_callsign_var.set(settings["callsign"])
        self.profile_character_var.set(settings["name"])
        for variable, labels, key in (
            (self.profile_rank_var, self.profile_rank_ids, settings["rank"]),
            (self.profile_group_var, self.profile_group_ids, settings["group"]),
        ):
            fallback = "Неизвестно" if key == "-" else f"Неизвестно · {key}"
            variable.set(next((label for label, item_id in labels.items() if item_id == key), fallback))
        for variable, channel in zip(self.device_channels, settings["channels"]):
            variable.set(channel)
        for name, key in self.device_radio:
            name.set("")
            key.set(CHANNEL_KEYS[-1])
        self.device_balance_var.set("")
        balance = settings["balance"]
        read_balance = "недоступен" if balance is None else str(balance)
        self.device_current_balance.set(f"Текущий баланс · {port}: {read_balance}")

    def _device_apply(self):
        if self.worker is not None and self.worker.is_alive():
            return
        try:
            port, vid, _ = resolve_serial_port(
                self.port_combo.get(), AUTO_PORT, flasher.list_serial_ports,
                auto_pick, selected_port_vid,
            )
            self._stop_usb_monitor()
            expected = service_device(port, vid)
            text = self.device_balance_var.get().strip()
            if text and not re.fullmatch(r"[0-9]{1,19}", text):
                raise ValueError("Баланс должен быть целым неотрицательным числом.")
            balance = int(text) if text else None
            values = (
                self.profile_callsign_var.get().strip(), self.profile_character_var.get().strip(),
                self.profile_rank_ids.get(self.profile_rank_var.get(), ""),
                self.profile_group_ids.get(self.profile_group_var.get(), ""),
                tuple(int(channel.get()) for channel in self.device_channels),
            )
            radio = tuple((name.get().strip(), None if key.get() == CHANNEL_KEYS[-1]
                           else CHANNEL_KEYS.index(key.get())) for name, key in self.device_radio)
            identity = expected.get("fingerprint") or expected.get("node")
            key = (port, identity, values, balance, radio)
            previous = getattr(self, "_pending_device_setup", None)
            operation_id = previous[1] if previous and previous[0] == key else uuid4().hex
            command = device_configuration_command(*values, balance=balance,
                                                   operation_id=operation_id, radio=radio)
        except (OSError, ValueError) as error:
            messagebox.showerror("Настройка устройства", str(error), parent=self)
            return
        balance_action = (f"Текущий баланс будет заменён на {balance}." if balance is not None
                          else "Текущий баланс сохранится.")
        if not messagebox.askyesno(
            "Настройка устройства",
            f"Записать персонажа «{values[0]}» и настройки каналов на ПДА ({port})?\n"
            f"{balance_action} Устройство перезапустится.",
            icon="warning", parent=self,
        ):
            return
        self._pending_device_setup = (key, operation_id)
        self._set_busy(True)
        self.worker = DeviceSetupWorker(self.q, port, command, expected)
        self.worker.start()

    def _build_diagnostics_page(self):
        page = self.pages["diagnostics"]
        page.columnconfigure(0, weight=1)
        page.rowconfigure(1, weight=1)

        intro = ttk.Frame(page, style="Card.TFrame", padding=18)
        intro.grid(row=0, column=0, sticky="ew", pady=(0, 12))
        intro.columnconfigure(0, weight=1)
        ttk.Label(intro, text="ЖИВОЙ ЖУРНАЛ ПДА",
                  style="Section.TLabel").grid(row=0, column=0, sticky="w")
        ttk.Label(
            intro,
            text="Для второго ПДА открой ещё одну копию и выбери другой COM. Видны последние строки, сохраняется весь сеанс.",
            style="Muted.TLabel", wraplength=900, justify=tk.LEFT,
        ).grid(row=1, column=0, sticky="ew", pady=(6, 12))
        ports = ttk.Frame(intro)
        ports.grid(row=2, column=0, sticky="ew", pady=(0, 8))
        ports.columnconfigure(1, weight=1)
        ttk.Label(ports, text="COM-порт диагностики").grid(row=0, column=0)
        self.diagnostic_port = ttk.Combobox(ports, state="readonly")
        self.diagnostic_port.grid(row=0, column=1, sticky="ew", padx=8)
        self.diagnostic_port.bind("<<ComboboxSelected>>",
                                  lambda _event: self._select_capture(self.diagnostic_port.get().split(" ", 1)[0]))
        self.diagnostic_refresh = ttk.Button(ports, text="Обновить", command=self._refresh_diagnostic_ports)
        self.diagnostic_refresh.grid(row=0, column=2)
        actions = ttk.Frame(intro)
        actions.grid(row=3, column=0, sticky="ew")
        self.usb_monitor_button = ttk.Button(actions, text="Читать USB", style="Primary.TButton",
                                             command=self._toggle_usb_monitor)
        self.usb_monitor_button.pack(side=tk.LEFT)
        ttk.Button(actions, text="Сводка", command=self._diagnostic_summary).pack(side=tk.LEFT, padx=(8, 0))
        ttk.Button(actions, text="Расшифровать стек…",
                   command=self._decode_diagnostic_stack).pack(side=tk.LEFT, padx=(8, 0))
        ttk.Button(actions, text="Проверить Сервисный Центр",
                   command=self.run_diagnostics).pack(side=tk.LEFT, padx=(8, 0))
        self.diagnostic_status_var = tk.StringVar(value="Диагностика ещё не запускалась")
        ttk.Label(intro, textvariable=self.diagnostic_status_var,
                  style="Muted.TLabel").grid(row=4, column=0, sticky="w", pady=(10, 0))

        report = ttk.Frame(page, style="Card.TFrame", padding=14)
        report.grid(row=1, column=0, sticky="nsew")
        report.columnconfigure(0, weight=1)
        report.rowconfigure(1, weight=1)
        ttk.Label(report, text="ЖУРНАЛ ДИАГНОСТИКИ",
                  style="Section.TLabel").grid(row=0, column=0, sticky="w", pady=(0, 8))
        self.diag_log = scrolledtext.ScrolledText(
            report, wrap=tk.WORD, state=tk.DISABLED, height=18,
            font=("Consolas", 9), bg="#10171d", fg="#d2dedf",
            insertbackground="#ffffff", selectbackground="#285b66",
            selectforeground="#ffffff", relief="flat", padx=12, pady=10,
        )
        self.diag_log.grid(row=1, column=0, sticky="nsew")
        self.diag_log.bind("<Control-a>", self._diagnostic_select_all)
        self.diag_log.bind("<Control-A>", self._diagnostic_select_all)
        controls = ttk.Frame(report)
        controls.grid(row=2, column=0, sticky="e", pady=(8, 0))
        ttk.Button(controls, text="Скопировать без личных данных",
                   command=self.copy_anonymous_summary).pack(side=tk.LEFT, padx=(0, 8))
        ttk.Button(controls, text="Копировать весь журнал",
                   command=self.copy_diagnostic_log).pack(side=tk.LEFT, padx=(0, 8))
        ttk.Button(controls, text="Сохранить отчёт…",
                   command=self.save_diagnostic_report).pack(side=tk.LEFT)

    def _diagnostic_append(self, message):
        self._diagnostic_write(str(message).rstrip() + "\n")

    def _diagnostic_write(self, chunk):
        try:
            self.capture.append(chunk)
        except OSError as error:
            if self.usb_monitor is not None:
                self.usb_monitor.stopped.set()
            self.diagnostic_status_var.set(f"Журнал неполный. Ошибка хранения · {error}")
        self.diag_log.configure(state=tk.NORMAL)
        self.diag_log.insert(tk.END, chunk)
        if int(self.diag_log.index("end-1c").split(".")[0]) > LOG_LINE_CAP:
            self.diag_log.delete("1.0", f"{LOG_LINE_CAP // 2}.0")
        self.diag_log.see(tk.END)
        self.diag_log.configure(state=tk.DISABLED)

    def _refresh_diagnostic_ports(self):
        if self.usb_monitor is not None:
            return
        ports, error = flasher.list_serial_ports()
        self.diagnostic_devices = {p.device: p.vid for p in ports or [] if p.device}
        values = [flasher.describe(p) for p in ports or [] if p.device]
        values.extend(f"{port} [архив]" for port in self.captures if port and port not in self.diagnostic_devices)
        combo = self.diagnostic_port
        combo.configure(values=values)
        selected = combo.get().split(" ", 1)[0]
        choice = next((item for item in values if item.split(" ", 1)[0] == selected), "")
        if not selected and len(self.diagnostic_devices) == 1:
            choice = values[0]
        combo.set(choice)
        if error or not choice:
            self.diagnostic_status_var.set(error or "Выбери COM-порт этого окна. Для второго ПДА открой ещё одну копию.")

    def _select_capture(self, port):
        if port == self.capture_port:
            return
        if port not in self.captures:
            self.captures[port] = SessionLog()
        self.capture_port = port
        self.capture = self.captures[port]
        self.diag_log.configure(state=tk.NORMAL)
        self.diag_log.delete("1.0", tk.END)
        self.diag_log.insert(tk.END, self.capture.tail())
        self.diag_log.see(tk.END)
        self.diag_log.configure(state=tk.DISABLED)
        self.diagnostic_status_var.set(f"Журнал · {port}" if port else "Проверка приложения")

    def _diagnostic_summary(self):
        window = tk.Toplevel(self)
        window.title(f"Сводка · {self.capture_port or 'Сервисный Центр'}")
        window.geometry("850x540")
        area = scrolledtext.ScrolledText(window, wrap=tk.WORD, padx=14, pady=12,
                                        bg="#10171d", fg="#d2dedf", font=("Segoe UI", 10))
        area.pack(fill=tk.BOTH, expand=True)
        area.insert(tk.END, self._summary_text())
        area.configure(state=tk.DISABLED)

    def _summary_text(self):
        info = self.capture_info.get(self.capture_port) if self.capture_port else self.device_info
        return anonymous_summary(info, self.capture.read())

    def _toggle_usb_monitor(self):
        if self.usb_monitor is not None:
            self._stop_usb_monitor()
            return
        if self.worker is not None and self.worker.is_alive():
            return
        port = self.diagnostic_port.get().split(" ", 1)[0]
        if port not in self.diagnostic_devices:
            self.diagnostic_status_var.set("Выбери подключённый COM-порт этого окна и обнови список.")
            return
        self._select_capture(port)
        self.diagnostic_status_var.set(f"Подключение к {port}…")
        self.usb_monitor_button.configure(text="Остановить чтение")
        self.diagnostic_port.configure(state=tk.DISABLED)
        self.diagnostic_refresh.configure(state=tk.DISABLED)
        self.title(f"{port} · {APP_TITLE}")
        self.usb_monitor = UsbLogMonitor(
            port, lambda *event: self.usb_events.put(event),
            uart_service=self.diagnostic_devices[port] in flasher.VID_USB_UART)
        self.usb_monitor.start()

    def _drain_usb(self):
        # Drain the old reader fully before any change of port or session.
        lines = []
        for _ in range(512):
            try:
                kind, value = self.usb_events.get_nowait()
            except queue.Empty:
                break
            if kind == "usb_log":
                lines.append(value)
            elif kind == "usb_status":
                self.diagnostic_status_var.set(value)
            elif kind == "usb_info":
                self.capture_info[self.capture_port] = value
                self.title(f"{self.capture_port} · HorizonOS {value['version']} · {APP_TITLE}")
            elif kind == "usb_done":
                self.usb_monitor = None
                self.usb_monitor_button.configure(text="Читать USB")
                self.diagnostic_port.configure(state="readonly")
                self.diagnostic_refresh.configure(state=tk.NORMAL)
                self.title(APP_TITLE)
        if lines:
            self._diagnostic_write("".join(lines))

    def _stop_usb_monitor(self):
        if self.usb_monitor is not None:
            self.usb_monitor.stopped.set()
            self.usb_monitor.join()
            while not self.usb_events.empty():
                self._drain_usb()
            self.diagnostic_status_var.set(f"Чтение остановлено · {self.capture_port}")

    def _decode_diagnostic_stack(self):
        import subprocess

        elf = filedialog.askopenfilename(parent=self, title="ELF установленной прошивки",
                                         filetypes=[("Файл ELF", "*.elf")])
        if not elf:
            return
        tool = shutil.which("xtensa-esp32s3-elf-addr2line") or shutil.which("xtensa-esp-elf-addr2line")
        if not tool:
            tool = filedialog.askopenfilename(parent=self, title="Укажи Xtensa addr2line из компилятора ESP32-S3")
        if not tool:
            return
        try:
            decoded = decode_backtraces(self.capture.read(), elf, tool)
            self._diagnostic_append("\n[РАСШИФРОВКА СТЕКА]\n" + decoded)
        except (OSError, ValueError, subprocess.TimeoutExpired) as error:
            messagebox.showerror("Расшифровка стека", str(error), parent=self)

    def _diagnostic_clear(self):
        self._select_capture("")
        self.capture.close()
        self.captures[""] = self.capture = SessionLog()
        self.diag_log.configure(state=tk.NORMAL)
        self.diag_log.delete("1.0", tk.END)
        self.diag_log.configure(state=tk.DISABLED)

    def _diagnostic_select_all(self, _event=None):
        self.diag_log.tag_add(tk.SEL, "1.0", tk.END)
        self.diag_log.mark_set(tk.INSERT, "1.0")
        self.diag_log.see(tk.INSERT)
        return "break"

    def copy_anonymous_summary(self):
        text = self._summary_text()
        self.clipboard_clear()
        self.clipboard_append(text)
        self.update_idletasks()
        self.diagnostic_status_var.set("Скопированы модель, версия и счётчики событий. Исходные строки исключены.")

    def copy_diagnostic_log(self):
        text = self.capture.read()
        if not text:
            self.diagnostic_status_var.set("Журнал пуст")
            return
        self.clipboard_clear()
        self.clipboard_append(text)
        self.update_idletasks()
        self.diagnostic_status_var.set("Журнал скопирован в буфер обмена")

    def save_diagnostic_report(self):
        path = filedialog.asksaveasfilename(
            parent=self, title="Сохранить диагностический отчёт",
            initialfile="Horizon-" + re.sub(r"[^A-Za-z0-9_-]", "_", self.capture_port or "center")
                        + datetime.now().strftime("-%Y%m%d-%H%M%S-%f.txt"),
            defaultextension=".txt",
            filetypes=[("Текстовые файлы", "*.txt"), ("Все файлы", "*.*")],
        )
        if not path:
            return
        try:
            with open(path, "w", encoding="utf-8") as stream:
                self.capture.save(stream)
            self.diagnostic_status_var.set(f"Отчёт сохранён: {path}")
        except OSError as error:
            messagebox.showerror("Диагностика", f"Не удалось сохранить отчёт:\n{error}",
                                 parent=self)

    def diagnostic_scan_ports(self):
        self._diagnostic_append("[ПОРТЫ] Сканирование последовательных портов")
        try:
            ports, error = flasher.list_serial_ports()
            if error:
                self._diagnostic_append(f"[ОШИБКА] Не удалось получить список портов: {error}")
                self.diagnostic_status_var.set("Ошибка при проверке портов")
                return False
            devices = [port for port in (ports or []) if getattr(port, "device", None)]
            if not devices:
                self._diagnostic_append("[ИНФО] Последовательные порты не обнаружены")
            for port in devices:
                self._diagnostic_append("[OK] " + flasher.describe(port))
            self._diagnostic_append(f"[ИТОГ] Найдено портов: {len(devices)}")
            self.diagnostic_status_var.set(f"Проверка портов завершена · {len(devices)}")
            return True
        except Exception as error:
            self._diagnostic_append(f"[ОШИБКА] Сканирование портов: {error}")
            self.diagnostic_status_var.set("Ошибка при проверке портов")
            return False

    def diagnostic_check_firmware(self):
        self._diagnostic_append("[ПРОШИВКИ] Проверка встроенного каталога и SHA-256")
        try:
            entries = load_catalog()
            panels = {entry.get("panel") for entry in entries}
            for panel in ("35", "50"):
                matches = [entry for entry in entries if entry.get("panel") == panel]
                if matches:
                    for entry in matches:
                        self._diagnostic_append(
                            f"[OK] Панель {panel}: {entry.get('version')} · {entry.get('filename')}")
                else:
                    self._diagnostic_append(f"[ОШИБКА] Для панели {panel} нет встроенной сборки")
            if panels == {"35", "50"}:
                self._diagnostic_append("[OK] Обе поддерживаемые панели представлены в каталоге")
                self.diagnostic_status_var.set("Встроенные прошивки проверены · 3.5″ и 5″")
                return True
            self._diagnostic_append(f"[ОШИБКА] Набор панелей в каталоге: {sorted(str(x) for x in panels)}")
            self.diagnostic_status_var.set("Каталог прошивок неполный")
            return False
        except (CatalogError, OSError, ValueError) as error:
            self._diagnostic_append(f"[ОШИБКА] Каталог прошивок: {error}")
            self.diagnostic_status_var.set("Ошибка каталога прошивок")
            return False

    def run_diagnostics(self):
        self._stop_usb_monitor()
        self._diagnostic_clear()
        self._diagnostic_append("HORIZON SERVICE CENTER — ДИАГНОСТИЧЕСКИЙ ОТЧЁТ")
        self._diagnostic_append("Время: " + datetime.now().astimezone().isoformat(timespec="seconds"))
        self._diagnostic_append(f"ОС: {sys.platform} · Python: {sys.version.split()[0]}")
        self._diagnostic_append(f"Приложение: {'однофайловый EXE' if getattr(sys, 'frozen', False) else 'исходный запуск'}")
        failures = 0

        try:
            profiles = builtin_profiles()
            profile_ids = {profile["profileId"] for profile in profiles}
            if not {"builtin.hermes", "builtin.horizon"}.issubset(profile_ids):
                raise ProfileError("Отсутствует Hermes или Horizon")
            self._diagnostic_append("[OK] Встроенные профили: " + ", ".join(
                profile["name"] for profile in profiles))
        except (OSError, ProfileError, ValueError) as error:
            failures += 1
            self._diagnostic_append(f"[ОШИБКА] Встроенные профили: {error}")

        if not self.diagnostic_check_firmware():
            failures += 1
        if not self.diagnostic_scan_ports():
            failures += 1
        self._diagnostic_append("[ИТОГ] " + (
            f"Обнаружено проблем: {failures}" if failures else "Критических проблем не обнаружено"))
        self.diagnostic_status_var.set(
            "Диагностика завершена · ошибок: " + str(failures))
        return failures == 0

    def _build_map_page(self):
        from map_editor import MapEditor
        page = self.pages["maps"]
        page.columnconfigure(0, weight=1)
        page.rowconfigure(0, weight=1)
        self.map_editor = MapEditor(page, self.start_map_upload, self.start_map_zip_upload)
        self.map_editor.detect_panel = lambda: (self.device_info or {}).get("panel")
        self.map_editor.profile_types = self._current_point_types
        self.map_editor.grid(row=0, column=0, sticky="nsew")
        self.map_space = tk.StringVar(value="LittleFS: объём будет измерен при чтении ПДА.")
        ttk.Label(page, textvariable=self.map_space, wraplength=760).grid(row=1, column=0, sticky="ew")

    def show_page(self, page):
        if page == "device":
            self._sync_device_port()
        if page == "diagnostics":
            self._refresh_diagnostic_ports()
        if page not in self.pages:
            return
        for frame in self.pages.values():
            frame.grid_remove()
        self.pages[page].grid()
        if page == "firmware":
            self._select_embedded_firmware()
        titles = {
            "overview": ("Обзор", "Управление устройствами и обслуживание Horizon OS"),
            "firmware": ("Прошивка", "Установка обновлений, обслуживание прошивки и данных устройства"),
            "profiles": ("Редактор профилей", "Настройка меню, оформления и стартового профиля ПДА"),
            "maps": ("Карты", "Единое рабочее пространство карт, этажей и общих точек"),
            "device": ("Устройство", "Досье, баланс и назначения радиоканалов"),
            "diagnostics": ("Диагностика", "Живой USB-журнал и расшифровка стека"),
        }
        title, subtitle = titles[page]
        self.page_title.configure(text=title)
        self.page_subtitle.configure(text=subtitle)
        for key, button in self.nav_buttons.items():
            button.configure(style="NavActive.TButton" if key == page else "Nav.TButton")



    # --- встроенные редакторы профиля и обслуживания устройства ---

    # --- редактор переносимых профилей ---

    def _build_profile_page(self):
        page = self.pages["profiles"]
        page.columnconfigure(0, weight=1)
        page.columnconfigure(1, weight=1)
        page.rowconfigure(1, weight=1)

        source = ttk.Frame(page, style="Card.TFrame", padding=12)
        source.grid(row=0, column=0, columnspan=2, sticky="ew", pady=(0, 12))
        source.columnconfigure(1, weight=1)
        ttk.Label(source, text="ПРОФИЛЬ", style="Section.TLabel").grid(
            row=0, column=0, sticky="w", padx=(0, 10))
        self.profile_source_var = tk.StringVar()
        self.profile_source_combo = ttk.Combobox(
            source, textvariable=self.profile_source_var, state="readonly")
        self.profile_source_combo.grid(row=0, column=1, sticky="ew")
        self.profile_source_combo.bind(
            "<<ComboboxSelected>>", lambda _event: self._profile_load_selected())
        ttk.Button(source, text="Импорт", command=self._profile_import).grid(
            row=0, column=2, padx=(8, 0))
        ttk.Button(source, text="Экспорт", command=self._profile_export).grid(
            row=0, column=3, padx=(8, 0))
        self.profile_transfer_btn = ttk.Button(
            source, text="Перенести профиль", style="Primary.TButton", command=self._profile_transfer,
        )
        self.profile_transfer_btn.grid(row=0, column=4, padx=(8, 0))
        ttk.Label(source, text="После переноса ПДА перезапустится.",
                  style="Muted.TLabel").grid(row=1, column=0, columnspan=5, sticky="w", pady=(8, 0))

        editor = ttk.Frame(page, style="Card.TFrame", padding=12)
        editor.grid(row=1, column=0, sticky="nsew", padx=(0, 10))
        editor.columnconfigure(0, weight=1)
        editor.rowconfigure(0, weight=1)
        self.profile_editor_notebook = ttk.Notebook(editor)
        self.profile_editor_notebook.grid(row=0, column=0, sticky="nsew")
        self.profile_editor_notebook.bind(
            "<<NotebookTabChanged>>", lambda _event: self._refresh_profile_preview())

        profile_tab = ttk.Frame(self.profile_editor_notebook, padding=16)
        profile_tab.columnconfigure(1, weight=1)
        self.profile_editor_notebook.add(profile_tab, text="Параметры профиля")
        ttk.Label(profile_tab, text="ИДЕНТИФИКАЦИЯ УСТРОЙСТВА",
                  style="Section.TLabel").grid(
            row=0, column=0, columnspan=2, sticky="w", pady=(0, 14))
        self.profile_name_var = tk.StringVar()
        self.profile_name_var.trace_add("write", lambda *_args: self._update_firmware_summary())
        self.profile_brand_var = tk.StringVar()
        self.profile_subtitle_var = tk.StringVar()
        for row, label, var in (
            (1, "Название профиля", self.profile_name_var),
            (2, "Заголовок на экране", self.profile_brand_var),
            (3, "Подзаголовок", self.profile_subtitle_var),
        ):
            ttk.Label(profile_tab, text=label).grid(
                row=row, column=0, sticky="w", padx=(0, 12), pady=8)
            ttk.Entry(profile_tab, textvariable=var).grid(
                row=row, column=1, sticky="ew", pady=8)
            var.trace_add("write", lambda *_args: self._refresh_profile_preview())
        self.profile_logo_enabled = tk.BooleanVar()
        ttk.Checkbutton(profile_tab, text="Показывать логотип при запуске",
                        variable=self.profile_logo_enabled).grid(row=4, column=0, columnspan=2, sticky="w")
        logo_actions = ttk.Frame(profile_tab)
        logo_actions.grid(row=5, column=0, columnspan=2, sticky="w", pady=6)
        ttk.Button(logo_actions, text="Загрузить PNG…", command=self._profile_pick_logo).pack(side=tk.LEFT)
        ttk.Button(logo_actions, text="Логотип «Горизонт»", command=self._profile_use_builtin_logo).pack(
            side=tk.LEFT, padx=(8, 0))
        self.profile_logo_label = tk.StringVar()
        ttk.Label(profile_tab, textvariable=self.profile_logo_label, style="Muted.TLabel").grid(
            row=6, column=0, columnspan=2, sticky="w")
        wallet_tab = ttk.Frame(self.profile_editor_notebook, padding=16)
        wallet_tab.columnconfigure(1, weight=1)
        self.profile_editor_notebook.add(wallet_tab, text="Кошелёк")
        self.profile_wallet_enabled_var = tk.BooleanVar(value=False)
        self.profile_wallet_currency_var = tk.StringVar(value="КР")
        self.profile_currency_few = tk.StringVar()
        self.profile_currency_many = tk.StringVar()
        ttk.Checkbutton(
            wallet_tab, text="Включить модуль «Кошелёк»",
            variable=self.profile_wallet_enabled_var,
        ).grid(row=0, column=0, columnspan=2, sticky="w")
        ttk.Label(wallet_tab, text="Название валюты").grid(row=1, column=0, sticky="w", padx=(0, 12), pady=8)
        ttk.Entry(wallet_tab, textvariable=self.profile_wallet_currency_var).grid(row=1, column=1, sticky="ew", pady=8)

        for row, label, variable in ((2, "Форма для 2", self.profile_currency_few),
                                     (3, "Форма для 5", self.profile_currency_many)):
            ttk.Label(wallet_tab, text=label).grid(row=row, column=0, sticky="w", padx=(0, 12), pady=5)
            ttk.Entry(wallet_tab, textvariable=variable).grid(row=row, column=1, sticky="ew", pady=5)
        ttk.Label(wallet_tab, text="Пример — 1 жетон, 2 жетона, 5 жетонов. Можно оставить обе формы пустыми. "
                  "Для своих форм нужна HorizonOS 2.11.16 или новее.", wraplength=460).grid(
                      row=4, column=0, columnspan=2, sticky="w", pady=8)

        themes_tab = ttk.Frame(self.profile_editor_notebook, padding=16)
        themes_tab.columnconfigure(0, weight=1)
        self.profile_editor_notebook.add(themes_tab, text="Темы")
        ttk.Label(themes_tab, text="НАБОРЫ ОФОРМЛЕНИЯ",
                  style="Section.TLabel").grid(row=0, column=0, sticky="w")
        self.profile_theme_var = tk.StringVar()
        self.profile_theme_name_var = tk.StringVar()
        self.profile_variant_var = tk.StringVar()
        self.profile_accent_var = tk.StringVar()
        self.profile_bg_var = tk.StringVar()
        self.profile_text_color_var = tk.StringVar()
        self.profile_theme_combo = ttk.Combobox(
            themes_tab, textvariable=self.profile_theme_var, state="readonly")
        self.profile_theme_combo.grid(row=1, column=0, sticky="ew", pady=(7, 5))
        self.profile_theme_combo.bind(
            "<<ComboboxSelected>>", lambda _event: self._profile_theme_changed())
        theme_actions = ttk.Frame(themes_tab)
        theme_actions.grid(row=2, column=0, sticky="ew", pady=(0, 10))
        ttk.Button(theme_actions, text="＋ Новая тема",
                   command=self._profile_add_theme).pack(side=tk.LEFT)
        ttk.Button(theme_actions, text="Удалить",
                   command=self._profile_delete_theme).pack(side=tk.LEFT, padx=(7, 0))
        ttk.Label(themes_tab, text="Название выбранной темы").grid(
            row=3, column=0, sticky="w", pady=(4, 3))
        theme_name_row = ttk.Frame(themes_tab)
        theme_name_row.grid(row=4, column=0, sticky="ew")
        theme_name_row.columnconfigure(0, weight=1)
        ttk.Entry(theme_name_row, textvariable=self.profile_theme_name_var).grid(
            row=0, column=0, sticky="ew")
        ttk.Button(theme_name_row, text="Переименовать",
                   command=self._profile_rename_theme).grid(row=0, column=1, padx=(7, 0))
        ttk.Label(themes_tab, text="ПАЛИТРА", style="Section.TLabel").grid(
            row=7, column=0, sticky="w", pady=(18, 8))
        for row, label, key, var in (
            (8, "Фон", "bg", self.profile_bg_var),
            (9, "Акцент", "accent", self.profile_accent_var),
            (10, "Основной текст", "text", self.profile_text_color_var),
        ):
            color_row = ttk.Frame(themes_tab)
            color_row.grid(row=row, column=0, sticky="ew", pady=3)
            color_row.columnconfigure(1, weight=1)
            ttk.Label(color_row, text=label).grid(row=0, column=0, sticky="w", padx=(0, 10))
            ttk.Label(color_row, textvariable=var, width=10).grid(
                row=0, column=1, sticky="e", padx=(0, 8))
            ttk.Button(color_row, text="Выбрать…",
                       command=lambda color_key=key: self._profile_choose_color(color_key)).grid(
                row=0, column=2, sticky="e")
        ttk.Label(themes_tab, text="ШРИФТ ИНТЕРФЕЙСА",
                  style="Section.TLabel").grid(row=11, column=0, sticky="w", pady=(18, 7))
        self.profile_font_var = tk.StringVar(value="dejavu-sans-mono")
        self.profile_font_combo = ttk.Combobox(
            themes_tab, textvariable=self.profile_font_var, state="readonly",
            values=list(PROFILE_FONT_FAMILIES.values()))
        self.profile_font_combo.grid(row=12, column=0, sticky="ew")
        self.profile_font_combo.bind(
            "<<ComboboxSelected>>", lambda _event: self._profile_change_font())
        self.profile_font_hint = ttk.Label(
            themes_tab,
            text="10 технических гарнитур с кириллицей. Выбор сохраняется в профиле; применение на устройстве подключим вместе с развёртыванием профилей.",
            style="Muted.TLabel", wraplength=420, justify="left")
        self.profile_font_hint.grid(row=13, column=0, sticky="w", pady=(6, 0))
        ttk.Label(themes_tab, text="ЗНАЧКИ ГЛАВНОГО МЕНЮ",
                  style="Section.TLabel").grid(row=14, column=0, sticky="w", pady=(18, 7))
        self.profile_icon_set_var = tk.StringVar(value=MENU_ICON_LABELS[0])
        icon_set_combo = ttk.Combobox(themes_tab, textvariable=self.profile_icon_set_var,
                                      state="readonly", values=MENU_ICON_LABELS)
        icon_set_combo.grid(row=15, column=0, sticky="ew")
        icon_set_combo.bind("<<ComboboxSelected>>", self._profile_change_menu_icons)


        sections_tab = ttk.Frame(self.profile_editor_notebook, padding=16)
        sections_tab.columnconfigure(0, weight=1)
        sections_tab.rowconfigure(1, weight=1)
        self.profile_editor_notebook.add(sections_tab, text="Разделы")
        ttk.Label(sections_tab, text="ГЛАВНОЕ МЕНЮ ПДА",
                  style="Section.TLabel").grid(row=0, column=0, sticky="w", pady=(0, 10))
        self.profile_sections_list = tk.Listbox(
            sections_tab, height=12, exportselection=False, relief="flat",
            bg="#10171d", fg="#e7edf3", selectbackground="#285b56",
            selectforeground="#ffffff", highlightthickness=1,
            highlightbackground="#2a3943", activestyle="none")
        self.profile_sections_list.grid(row=1, column=0, sticky="nsew")
        self.profile_sections_list.bind(
            "<<ListboxSelect>>", lambda _event: self._profile_section_selected())
        self.profile_section_label_var = tk.StringVar()
        ttk.Label(sections_tab, text="Название выбранного раздела").grid(
            row=2, column=0, sticky="w", pady=(12, 4))
        section_edit = ttk.Frame(sections_tab)
        section_edit.grid(row=3, column=0, sticky="ew")
        section_edit.columnconfigure(0, weight=1)
        ttk.Entry(section_edit, textvariable=self.profile_section_label_var).grid(
            row=0, column=0, sticky="ew")
        ttk.Button(section_edit, text="Применить",
                   command=self._profile_apply_section_label).grid(row=0, column=1, padx=(7, 0))
        section_actions = ttk.Frame(sections_tab)
        section_actions.grid(row=4, column=0, sticky="ew", pady=(10, 0))
        for label, command in (
            ("Добавить", self._profile_add_section),
            ("Удалить", self._profile_remove_section),
            ("↑", lambda: self._profile_move_section(-1)),
            ("↓", lambda: self._profile_move_section(1)),
        ):
            ttk.Button(section_actions, text=label, command=command).pack(
                side=tk.LEFT, padx=(0, 6))
        ttk.Label(
            sections_tab,
            text="Системный раздел «Настройки» закреплён и не может быть удалён.",
            style="Muted.TLabel", wraplength=420, justify="left"
        ).grid(row=5, column=0, sticky="w", pady=(12, 0))

        rights_tab = ttk.Frame(self.profile_editor_notebook, padding=16)
        rights_tab.columnconfigure(1, weight=1)
        rights_tab.columnconfigure(3, weight=1)
        self.profile_editor_notebook.add(rights_tab, text="Права")
        ttk.Button(rights_tab, text="Справочники рангов и подразделений",
                   command=self._profile_open_dossier_editor).grid(
            row=4, column=0, columnspan=4, sticky="ew", pady=(20, 7))
        ttk.Label(rights_tab, text="ПРАВА ДЛЯ РАНГА", style="Section.TLabel").grid(
            row=6, column=0, columnspan=4, sticky="w", pady=(20, 8))
        self.profile_rights_rank_var = tk.StringVar()
        self.profile_rights_rank_combo = ttk.Combobox(
            rights_tab, textvariable=self.profile_rights_rank_var, state="readonly")
        self.profile_rights_rank_combo.grid(row=7, column=0, columnspan=4, sticky="ew")
        self.profile_rights_rank_combo.bind(
            "<<ComboboxSelected>>", self._profile_load_rank_permissions)
        self.profile_permission_vars = {
            key: tk.BooleanVar(value=False) for key in ACCESS_PERMISSION_LABELS
        }
        for row, (key, label) in enumerate(ACCESS_PERMISSION_LABELS.items(), start=8):
            ttk.Checkbutton(rights_tab, text=label,
                            variable=self.profile_permission_vars[key]).grid(
                row=row, column=0, columnspan=4, sticky="w", pady=3)
        self.profile_rights_status_var = tk.StringVar(
            value="Выбери звание и отметь разрешённые действия.")
        ttk.Label(rights_tab, textvariable=self.profile_rights_status_var,
                  style="Muted.TLabel", wraplength=420, justify="left").grid(
            row=12, column=0, columnspan=4, sticky="w", pady=(10, 4))
        ttk.Button(rights_tab, text="Применить права к рангу",
                   style="Primary.TButton", command=self._profile_apply_rank_permissions).grid(
            row=13, column=0, columnspan=4, sticky="ew", pady=(8, 0))

        self.profile_dossier_tab = ttk.Frame(self.profile_editor_notebook, padding=12)
        self.profile_editor_notebook.add(self.profile_dossier_tab, text="Справочники")
        self.profile_dossier_tab.columnconfigure(0, weight=1)
        self.profile_dossier_tab.rowconfigure(0, weight=1)
        self.profile_editor_notebook.bind("<<NotebookTabChanged>>", self._profile_tab_changed, add=True)

        preview = ttk.Frame(page, style="Card.TFrame", padding=12)
        self.profile_preview_frame = preview
        self.profile_editor_frame = editor
        preview.grid(row=1, column=1, sticky="nsew")
        preview.columnconfigure(0, weight=1)
        preview.rowconfigure(2, weight=1)
        preview_header = ttk.Frame(preview)
        preview_header.grid(row=0, column=0, sticky="ew", pady=(0, 10))
        preview_header.columnconfigure(1, weight=1)
        ttk.Label(preview_header, text="ПРЕДПРОСМОТР УСТРОЙСТВА",
                  style="Section.TLabel").grid(row=0, column=0, sticky="w")
        self.profile_device_var = tk.StringVar(value="3.5″ · книжная")
        self.profile_device_combo = ttk.Combobox(
            preview_header, textvariable=self.profile_device_var, state="readonly",
            values=("3.5″ · книжная", "3.5″ · альбомная", "5″ · альбомная", "7″ · альбомная"), width=19)
        self.profile_device_combo.grid(row=0, column=1, sticky="e", padx=(8, 0))
        self.profile_device_combo.bind(
            "<<ComboboxSelected>>", lambda _event: self._profile_device_changed())
        self.profile_preview_screen_var = tk.StringVar(value="Главное меню")
        self.profile_preview_screen_combo = ttk.Combobox(
            preview_header, textvariable=self.profile_preview_screen_var,
            state="readonly", values=("Главное меню", "Общий чат"), width=18)
        self.profile_preview_screen_combo.grid(row=1, column=0, columnspan=2,
                                              sticky="e", pady=(8, 0))
        self.profile_preview_screen_combo.bind(
            "<<ComboboxSelected>>", lambda _event: self._refresh_profile_preview())
        self.profile_preview_canvas = tk.Canvas(
            preview, bg="#0b1116", highlightthickness=0, bd=0,
            width=480, height=560)
        self.profile_preview_canvas.grid(row=2, column=0, sticky="nsew")
        self.profile_preview_canvas.bind(
            "<Configure>", lambda _event: self._refresh_profile_preview())
        self.profile_preview_tiles = self.profile_preview_canvas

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
        if selected is None:
            selected = next((label for label, (profile, _builtin) in sources.items()
                             if profile["profileId"] == "builtin.horizon"), labels[0] if labels else None)
        if selected is not None:
            self.profile_source_var.set(selected)
            self._profile_load_selected()

    def _profile_load_selected(self):
        source = self.profile_source_var.get()
        if source not in self.profile_sources:
            return
        profile, is_builtin = self.profile_sources[source]
        self.profile_model = copy.deepcopy(profile)
        self._load_profile_point_types()
        boot = profile["boot"]
        self._profile_asset_source_id = profile["profileId"]
        self._profile_logo_asset = boot.get("logoAsset")
        self._profile_logo_png = None
        profile_id = profile["profileId"]
        default_logo = profile_id != "builtin.hermes" and not profile_id.startswith("custom.hermes")
        self.profile_logo_enabled.set(boot.get("logoEnabled", default_logo))
        self._profile_update_logo_label()
        self.profile_wallet_enabled_var.set(
            bool(profile.get("wallet", {}).get("enabled", False)))
        wallet = profile.get("wallet", {})
        self.profile_wallet_currency_var.set(wallet.get("currencyLabel", "КР"))
        few, many = wallet.get("currencyForms", ("", ""))
        self.profile_currency_few.set(few)
        self.profile_currency_many.set(many)
        self.profile_is_builtin = is_builtin
        dossier = self.profile_model.get("dossier", {})
        defaults = dossier.get("defaults", {})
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
        self._profile_refresh_rank_permission_controls()
        self.profile_name_var.set(profile.get("name", ""))
        branding = profile.get("ui", {}).get("branding", {})
        self.profile_brand_var.set(branding.get("appTitle", profile.get("boot", {}).get("profileName", "")))
        self.profile_subtitle_var.set(branding.get("subtitle", ""))
        selected_id = profile.get("ui", {}).get("defaultThemeId")
        self._profile_refresh_theme_controls(selected_id)
        typography = profile.get("ui", {}).get("typography", {})
        font_id = typography.get("fontFamily", "dejavu-sans-mono")
        self.profile_font_var.set(PROFILE_FONT_FAMILIES.get(font_id, PROFILE_FONT_FAMILIES["dejavu-sans-mono"]))
        icon_set = profile.get("ui", {}).get("menuIconSet", "legacy")
        index = MENU_ICON_SETS.index(icon_set) if icon_set in MENU_ICON_SETS else 0
        self.profile_icon_set_var.set(MENU_ICON_LABELS[index])
        self._profile_refresh_sections()
        if hasattr(self, "_profile_dossier_refresh"):
            self._profile_dossier_refresh()
        self._refresh_profile_preview()

    def _profile_tab_changed(self, _event=None):
        if self.profile_editor_notebook.select() == str(self.profile_dossier_tab):
            self._profile_open_dossier_editor()

    def _load_profile_point_types(self):
        if not getattr(self, "profile_point_fields", None):
            return
        names = self.profile_model.get("pointTypes", editor_data.poi_pack.TYPES)
        for var, name in zip(self.profile_point_fields, names):
            var.set(name or "")
        self.override_point_types.set("pointTypes" in self.profile_model)

    def _current_point_types(self):
        if getattr(self, "profile_point_fields", None):
            if not self.override_point_types.get():
                return None
            return data_update.validate_types([var.get().strip() or None for var in self.profile_point_fields])
        return (self.profile_model or {}).get("pointTypes")

    def _profile_open_dossier_editor(self):
        """Show rank/group dictionaries inside the Profile Designer workspace."""
        if not self.profile_model:
            return
        window = self.profile_dossier_tab
        if self.profile_editor_notebook.select() != str(window):
            self.profile_editor_notebook.select(window)
        if getattr(self, "_profile_dossier_widgets_built", False):
            return
        self._profile_dossier_widgets_built = True
        notebook = ttk.Notebook(window)
        notebook.grid(row=0, column=0, sticky="nsew")
        window._profile_dossier_notebook = notebook
        types_tab = ttk.Frame(notebook, padding=12)
        types_tab.columnconfigure(1, weight=1)
        self.override_point_types = tk.BooleanVar()
        ttk.Checkbutton(types_tab, text="Использовать типы профиля на ПДА",
                        variable=self.override_point_types).grid(row=0, columnspan=2, sticky="w")
        self.profile_point_fields = [tk.StringVar() for _ in range(5)]
        for index, var in enumerate(self.profile_point_fields):
            ttk.Label(types_tab, text=f"ID {index}").grid(row=index+1, column=0, padx=6, pady=3)
            entry = ttk.Entry(types_tab, textvariable=var)
            entry.grid(row=index+1, column=1, sticky="ew", pady=3)
            entry.bind("<KeyRelease>", lambda _e: self.override_point_types.set(True))
        ttk.Label(types_tab, text="Пустое название отключает тип для новых точек. Коды сохраняются. "
                  "Снимите флажок для использования справочника карты. Нужна HorizonOS 2.11.17 или новее.",
                  wraplength=450).grid(row=6, columnspan=2, sticky="w", pady=6)
        self._load_profile_point_types()
        pages = {}
        for kind, title in (("rank", "Ранги"), ("group", "Подразделения")):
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

        notebook.add(types_tab, text="Типы точек")

        def refresh(kind, select_id=None):
            widgets = pages[kind]
            listing = widgets["list"]
            listing.delete(0, tk.END)
            values = options(kind)
            for item in values:
                listing.insert(tk.END, item["label"])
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
                self._profile_refresh_rank_permission_controls(target if kind == "rank" else None)
                self._refresh_profile_preview()
                self.status_var.set("Справочник изменён. Перенеси или экспортируй профиль.")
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
        self._profile_dossier_refresh = lambda: (refresh("rank"), refresh("group"))
        ttk.Label(window, text="Удаление заблокировано, если запись используется в стартовом досье или профиле доступа.",
                  style="Muted.TLabel").grid(row=1, column=0, sticky="w", padx=14, pady=(0, 12))

    def _profile_refresh_rank_permission_controls(self, selected_id=None):
        if not self.profile_model:
            return
        ranks = sorted(self.profile_model["dossier"]["rankOptions"],
                       key=lambda item: item["legacyIndex"])
        labels = [item["label"] for item in ranks]
        self.profile_rights_rank_combo.configure(values=labels)
        current = next((item["label"] for item in ranks if item["id"] == selected_id),
                       self.profile_rights_rank_var.get())
        if current not in labels:
            current = self.profile_rank_var.get() if self.profile_rank_var.get() in labels else (
                labels[0] if labels else "")
        self.profile_rights_rank_var.set(current)
        self._profile_load_rank_permissions()

    def _profile_load_rank_permissions(self, _event=None):
        if not self.profile_model:
            return
        rank = next((item for item in self.profile_model["dossier"]["rankOptions"]
                     if item["label"] == self.profile_rights_rank_var.get()), None)
        if rank is None:
            for variable in self.profile_permission_vars.values():
                variable.set(False)
            return
        access = rank_access_profile(self.profile_model, rank)
        current = set(access.get("permissions", [])) if access else set()
        for key, variable in self.profile_permission_vars.items():
            variable.set(key in current)
        self.profile_rights_status_var.set(
            f'Настройки прав для ранга «{rank["label"]}». '
            "Изменения попадут в профиль после нажатия «Применить».")

    def _profile_apply_rank_permissions(self):
        if not self.profile_model:
            return
        rank = next((item for item in self.profile_model["dossier"]["rankOptions"]
                     if item["label"] == self.profile_rights_rank_var.get()), None)
        if rank is None:
            messagebox.showwarning("Права ранга", "Сначала выбери ранг.", parent=self)
            return
        permissions = [key for key, variable in self.profile_permission_vars.items()
                       if variable.get()]
        try:
            self.profile_model = update_access_profile(
                self.profile_model, rank["id"], rank["label"], permissions)
        except ProfileError as error:
            messagebox.showerror("Права ранга", str(error), parent=self)
            return
        self.profile_rights_status_var.set(
            f'Для ранга «{rank["label"]}» сохранено разрешений: {len(permissions)}. '
            "Перенеси профиль на ПДА или экспортируй его в файл.")
        self._refresh_profile_preview()

    def _profile_refresh_theme_controls(self, selected_id=None):
        themes = self.profile_model.get("themes", []) if self.profile_model else []
        self.profile_theme_ids = {item["name"]: item["id"] for item in themes}
        labels = list(self.profile_theme_ids)
        self.profile_theme_combo.configure(values=labels)
        if not labels:
            self.profile_theme_var.set("")
            return
        wanted = selected_id or self.profile_model.get("ui", {}).get("defaultThemeId")
        selected = next((item["name"] for item in themes if item["id"] == wanted), labels[0])
        self.profile_theme_var.set(selected)
        self._profile_theme_changed()

    def _profile_current_theme(self):
        if not self.profile_model:
            return None, None
        theme_id = self.profile_theme_ids.get(self.profile_theme_var.get())
        theme = next((item for item in self.profile_model["themes"] if item["id"] == theme_id), None)
        if theme is None:
            return None, None
        variant = theme.get("variants", {}).get(self.profile_variant_var.get())
        return theme, variant

    def _profile_theme_changed(self):
        theme, _variant = self._profile_current_theme()
        if theme is None:
            return
        self.profile_theme_name_var.set(theme.get("name", ""))
        variants = theme.get("variants", {})
        selected = self.profile_model.get("ui", {}).get("defaultThemeVariant") if (
            theme["id"] == self.profile_model["ui"].get("defaultThemeId")) else theme.get("defaultVariant")
        self.profile_variant_var.set(selected if selected in variants else next(iter(variants)))
        _theme, palette = self._profile_current_theme()
        if palette:
            self.profile_bg_var.set(palette.get("bg", "#10151B"))
            self.profile_accent_var.set(palette.get("accent", "#2b8c83"))
            self.profile_text_color_var.set(palette.get("text", "#E7EDF3"))
        self._refresh_profile_preview()

    def _profile_add_theme(self):
        if not self.profile_model:
            return
        try:
            current, _palette = self._profile_current_theme()
            self.profile_model = add_theme(
                self.profile_model, "Новая тема", current["id"] if current else None)
            created = self.profile_model["themes"][-1]
            self._profile_refresh_theme_controls(created["id"])
            self.status_var.set("Добавлена новая тема")
        except ProfileError as error:
            messagebox.showerror("Темы", str(error), parent=self)

    def _profile_delete_theme(self):
        theme, _palette = self._profile_current_theme()
        if theme is None:
            return
        if not messagebox.askyesno(
            "Удаление темы", f"Удалить тему «{theme['name']}» из профиля?", parent=self
        ):
            return
        try:
            self.profile_model = remove_theme(self.profile_model, theme["id"])
            self._profile_refresh_theme_controls()
            self.status_var.set(f"Тема «{theme['name']}» удалена")
        except ProfileError as error:
            messagebox.showerror("Темы", str(error), parent=self)

    def _profile_rename_theme(self):
        theme, _palette = self._profile_current_theme()
        if theme is None:
            return
        try:
            self.profile_model = rename_theme(
                self.profile_model, theme["id"], self.profile_theme_name_var.get())
            selected_id = theme["id"]
            self._profile_refresh_theme_controls(selected_id)
            self.status_var.set("Название темы обновлено")
        except ProfileError as error:
            messagebox.showerror("Темы", str(error), parent=self)

    def _profile_choose_color(self, color_key):
        theme, palette = self._profile_current_theme()
        if theme is None or palette is None:
            return
        from tkinter import colorchooser
        current = palette.get(color_key, "#FFFFFF")
        chosen = colorchooser.askcolor(
            color=current, parent=self, title="Выбор цвета темы")
        if not chosen or not chosen[1]:
            return
        self._profile_set_palette_color(color_key, chosen[1])

    def _profile_set_palette_color(self, color_key, color):
        theme, _palette = self._profile_current_theme()
        if theme is None:
            return
        try:
            self.profile_model = update_theme_palette(
                self.profile_model, theme["id"], self.profile_variant_var.get(),
                {color_key: color})
            self._profile_theme_changed()
        except ProfileError as error:
            messagebox.showerror("Палитра", str(error), parent=self)

    def _profile_apply_accent(self):
        self._profile_set_palette_color("accent", self.profile_accent_var.get().strip())

    def _profile_change_menu_icons(self, _event=None):
        if not self.profile_model:
            return
        selected = self.profile_icon_set_var.get()
        if selected not in MENU_ICON_LABELS:
            return
        self.profile_model["ui"]["menuIconSet"] = MENU_ICON_SETS[MENU_ICON_LABELS.index(selected)]
        self.profile_preview_screen_var.set("Главное меню")
        self._refresh_profile_preview()

    def _profile_change_font(self):
        family = self.profile_font_var.get()
        font_id = next((key for key, value in PROFILE_FONT_FAMILIES.items()
                        if value == family), None)
        if font_id is None:
            return
        self.profile_model.setdefault("ui", {}).setdefault("typography", {})["fontFamily"] = font_id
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

    def _profile_preview_mode(self):
        if not hasattr(self, "profile_editor_notebook"):
            return "profile"
        selected = self.profile_editor_notebook.select()
        if not selected:
            return "profile"
        label = self.profile_editor_notebook.tab(selected, "text")
        return {
            "Параметры профиля": "profile",
            "Темы": "themes",
            "Разделы": "sections",
            "Кошелёк": "wallet",
            "Права": "rights",
        }.get(label, "profile")

    def _refresh_profile_preview(self):
        """Draw a pixel-proportional mock of the actual Horizon LVGL screens."""
        panel = getattr(self, "profile_preview_frame", None)
        if panel is not None:
            hidden = self._profile_preview_mode() in {"profile", "sections", "wallet"}
            if hidden:
                panel.grid_remove()
                self.profile_editor_frame.grid_configure(columnspan=2)
                return
            self.profile_editor_frame.grid_configure(columnspan=1)
            panel.grid()
        canvas = getattr(self, "profile_preview_canvas", None)
        if canvas is None or not getattr(self, "profile_model", None):
            return
        cw, ch = canvas.winfo_width(), canvas.winfo_height()
        # Withdrawn Tk windows have no allocated geometry. Render against the
        # requested preview size for automated GUI smoke tests and first paint.
        if cw < 100:
            cw = canvas.winfo_reqwidth()
        if ch < 100:
            ch = canvas.winfo_reqheight()
        if cw < 100 or ch < 100:
            return

        form = self.profile_device_var.get()
        # Also reacts when a profile form factor is set by import, automation
        # or the smoke test (not only by the combobox event callback).
        if getattr(self, "_profile_preview_last_form", None) != form:
            self._profile_preview_last_form = form
            screen_var = getattr(self, "profile_preview_screen_var", None)
            if screen_var is not None:
                screen_var.set("Общий чат" if form in ("5″ · альбомная", "7″ · альбомная")
                               else "Главное меню")
        if form == "3.5″ · альбомная":
            logical_w, logical_h = 480, 320
            compact = True
        elif form == "5″ · альбомная":
            logical_w, logical_h = 800, 480
            compact = False
        elif form == "7″ · альбомная":
            # Firmware board metrics use the same 800×480 RGB framebuffer
            # for the 5-inch and 7-inch landscape panels.
            logical_w, logical_h = 800, 480
            compact = False
        else:
            logical_w, logical_h = 320, 480
            compact = True

        # A restrained bezel and glass edge frame the exact panel aspect ratio.
        bezel = 9
        scale = min((cw - 2 * bezel - 8) / logical_w,
                    (ch - 2 * bezel - 8) / logical_h)
        if scale <= 0:
            return
        sx = (cw - logical_w * scale) / 2
        sy = (ch - logical_h * scale) / 2
        canvas.delete("all")
        self._profile_preview_icon_images = []

        def q(v):
            return v * scale

        def box(x, y, w, h, fill, outline=None, stroke=1, tag=None):
            x1, y1, x2, y2 = sx + q(x), sy + q(y), sx + q(x + w), sy + q(y + h)
            canvas.create_rectangle(x1, y1, x2, y2, fill=fill,
                                   outline=outline or fill,
                                   width=max(1, q(stroke)),
                                   tags=(tag,) if tag else ())

        def txt(x, y, value, color, size=12, bold=False, anchor="nw",
                family=None, width=None, justify="left"):
            canvas.create_text(
                sx + q(x), sy + q(y), text=str(value), fill=color,
                anchor=anchor,
                font=(family or font_family, max(5, int(q(size))),
                      "bold" if bold else "normal"),
                width=q(width) if width else 0, justify=justify)

        def line(points, color, stroke=1):
            coords = []
            for x, y in points:
                coords.extend((sx + q(x), sy + q(y)))
            canvas.create_line(*coords, fill=color, width=max(1, q(stroke)),
                              capstyle=tk.ROUND, joinstyle=tk.ROUND)

        def icon(kind, cx, cy, size, color):
            r = size / 2
            sw = max(1, q(1.25))
            # Minimal vector glyphs matching the line icons in the firmware,
            # rather than emoji/font glyphs that differ across Windows PCs.
            if kind in ("chat", "group", "announce", "contact", "chats",
                        "dossier", "settings", "map"):
                if kind in ("chat", "chats"):
                    canvas.create_oval(sx+q(cx-r*.65), sy+q(cy-r*.48),
                                      sx+q(cx+r*.65), sy+q(cy+r*.36),
                                      outline=color, width=sw)
                    line([(cx-r*.25,cy+r*.35),(cx-r*.48,cy+r*.65),
                          (cx-r*.05,cy+r*.42)], color, 1.2)
                    if kind == "chats":
                        canvas.create_oval(sx+q(cx-r*.48),sy+q(cy-r*.65),
                                          sx+q(cx+r*.42),sy+q(cy+r*.1),
                                          outline=color,width=sw)
                elif kind == "group":
                    for dx, rr in ((-r*.38,r*.22),(r*.38,r*.22),(0,r*.28)):
                        canvas.create_oval(sx+q(cx+dx-rr),sy+q(cy-r*.65-rr),
                                          sx+q(cx+dx+rr),sy+q(cy-r*.65+rr),
                                          outline=color,width=sw)
                    line([(cx-r*.72,cy+r*.52),(cx-r*.62,cy+r*.05),
                          (cx-r*.2,cy-r*.02),(cx,cy+r*.4),
                          (cx+r*.2,cy-r*.02),(cx+r*.62,cy+r*.05),
                          (cx+r*.72,cy+r*.52)],color,1.3)
                elif kind == "announce":
                    line([(cx-r*.7,cy-r*.28),(cx+r*.4,cy-r*.62),
                          (cx+r*.4,cy+r*.5),(cx-r*.7,cy+r*.18),
                          (cx-r*.7,cy-r*.28)],color,1.5)
                    line([(cx-r*.48,cy+r*.25),(cx-r*.25,cy+r*.7),
                          (cx+r*.05,cy+r*.62)],color,1.3)
                    line([(cx+r*.58,cy-r*.25),(cx+r*.82,cy-r*.42),
                          (cx+r*.82,cy+r*.3),(cx+r*.58,cy+r*.12)],color,1.2)
                elif kind == "contact":
                    canvas.create_oval(sx+q(cx-r*.3),sy+q(cy-r*.72),
                                      sx+q(cx+r*.3),sy+q(cy-r*.12),
                                      outline=color,width=sw)
                    line([(cx-r*.62,cy+r*.62),(cx-r*.5,cy+r*.08),
                          (cx,cy-r*.02),(cx+r*.5,cy+r*.08),
                          (cx+r*.62,cy+r*.62)],color,1.5)
                elif kind == "dossier":
                    box(cx-r*.48,cy-r*.68,r*.96,r*1.35,"",color,1.2)
                    for yy,ww in ((-.28,.62),(0,.62),(.28,.42)):
                        line([(cx-r*.28,cy+r*yy),(cx+r*ww,cy+r*yy)],color,1)
                elif kind == "settings":
                    # wrench silhouette
                    line([(cx-r*.55,cy+r*.55),(cx+r*.25,cy-r*.25),
                          (cx+r*.55,cy-r*.55),(cx+r*.7,cy-r*.25),
                          (cx+r*.38,cy+r*.05),(cx+r*.05,cy+r*.38),
                          (cx-r*.25,cy+r*.7),(cx-r*.55,cy+r*.55)],color,1.6)
                elif kind == "map":
                    box(cx-r*.62,cy-r*.62,r*1.24,r*1.24,"",color,1.2)
                    line([(cx-r*.2,cy-r*.62),(cx-r*.2,cy+r*.62),
                          (cx+r*.22,cy+r*.62),(cx+r*.22,cy-r*.62)],color,1)
                    canvas.create_oval(sx+q(cx-r*.17),sy+q(cy-r*.17),
                                      sx+q(cx+r*.17),sy+q(cy+r*.17),
                                      outline=color,width=sw)

        theme, palette = self._profile_current_theme()
        palette = palette or {}
        bg = palette.get("bg", "#10151B")
        panel = palette.get("panel", "#1B242E")
        panel2 = palette.get("panel2", "#111A23")
        border = palette.get("border", "#455463")
        accent = palette.get("accent", "#FFFF00")
        accent_text = palette.get("accentText", "#080808")
        text_color = palette.get("text", "#E7EDF3")
        dim = palette.get("textDim", "#AAB7C4")
        font_id = self.profile_model.get("ui", {}).get("typography", {}).get(
            "fontFamily", "dejavu-sans-mono")
        font_family = PROFILE_FONT_FAMILIES.get(font_id, "DejaVu Sans Mono")

        canvas.create_rectangle(sx-bezel, sy-bezel, sx+q(logical_w)+bezel,
                               sy+q(logical_h)+bezel, fill="#050709",
                               outline="#3c4650", width=2, tags=("device-frame",))
        canvas.create_rectangle(sx, sy, sx+q(logical_w), sy+q(logical_h),
                               fill=bg, outline="#111820", width=1,
                               tags=("device-screen",))

        mode = self._profile_preview_mode()

        # Real status strip: time, mesh/network state and battery indicators.
        status_h = 22 if compact else 26
        box(0, 0, logical_w, status_h, palette.get("headerBg", panel2), border)
        txt(8, status_h/2, "◉  ~19:34", text_color, 12 if compact else 16,
            False, "w")
        txt(logical_w*.50, status_h/2, "Сеть: 1", text_color,
            12 if compact else 16, False, "center")
        txt(logical_w-46, status_h/2, "65%", text_color,
            12 if compact else 16, False, "e")
        txt(logical_w-8, status_h/2, "MESH", dim,
            12 if compact else 16, True, "e")

        def menu_screen(y0=status_h):
            pad = 6 if compact else 10
            title_h = 30 if compact else 44
            box(0, y0, logical_w, title_h, panel, border)
            d = self.profile_model.get("dossier", {})
            defaults = d.get("defaults", {})
            callsign = self.profile_callsign_var.get() or defaults.get("callsign", "ПДА")
            rank_id, group_id = defaults.get("rankId"), defaults.get("groupId")
            ranks = {item.get("id"): item.get("label") for item in d.get("rankOptions", [])}
            groups = {item.get("id"): item.get("label") for item in d.get("groupOptions", [])}
            rank = ranks.get(rank_id, self.profile_rank_var.get() or "Ранг")
            group = groups.get(group_id, self.profile_group_var.get() or "Подразделение")
            dossier_line = f'"{callsign}"  //  {group}  //  {rank}'
            txt(pad, y0+title_h/2, dossier_line, accent,
                14 if compact else 20, True, "w", width=logical_w-2*pad,
                justify="left")

            fixed = copy.deepcopy(self.profile_model.get("ui", {}).get(
                "fixedOsSection", {"id":"os.settings","label":"Настройки","position":6}))
            sections = copy.deepcopy(self.profile_model.get("ui", {}).get("homeSections", []))
            sections.append(fixed)
            sections.sort(key=lambda item: item.get("position", 0))
            sections = sections[:8]
            icon_set = self.profile_model.get("ui", {}).get("menuIconSet", "legacy")
            tactical = icon_set in MENU_ICON_SETS[1:]
            sections_by_position = {item["position"]: item for item in sections
                                    if item.get("enabled", True) and item.get("id") in MENU_ICON_ACTIONS}

            cols = 2 if logical_w < 400 else 4
            rows = 4 if cols == 2 else 2
            gap = 4 if compact else 6
            footer_h = 20 if compact else 26
            grid_y = y0 + title_h + gap
            grid_h = logical_h-grid_y-footer_h-gap
            cell_w = (logical_w-2*pad-gap*(cols-1))/cols
            cell_h = (grid_h-2*pad-gap*(rows-1))/rows
            kinds = ("chat","group","announce","contact","chats","dossier","settings","map")
            default_labels = ("Общий чат","Подразделение","Объявления","Контакты",
                              "Открытые чаты","Досье","Настройки","Карта")
            for idx in range(cols*rows):
                row, col = divmod(idx, cols)
                x = pad+col*(cell_w+gap)
                y = grid_y+pad+row*(cell_h+gap)
                if tactical:
                    item = sections_by_position.get(idx)
                    if item is None:
                        continue
                else:
                    item = sections[idx] if idx < len(sections) else {
                        "label": default_labels[idx], "icon": kinds[idx], "id": "builtin"}
                # Actual LVGL tile: flat surface, only its upper edge is accented.
                box(x, y, cell_w, cell_h, panel, border, 1)
                box(x, y, cell_w, 2 if compact else 3, accent)
                kind = str(item.get("icon", kinds[idx])).lower()
                if not any(token in kind for token in kinds):
                    kind = kinds[idx]
                else:
                    kind = next((token for token in kinds if token in kind), kinds[idx])
                icon_size = 22 if compact else 34
                portrait = logical_h > logical_w
                glyph_dy = -16 if compact and portrait else (-12 if compact else -26)
                label_dy = 18 if compact and portrait else (14 if compact else 26)
                label = item.get("label", default_labels[idx])
                if tactical:
                    from PIL import Image, ImageTk
                    icon_id = MENU_ICON_ACTIONS[item["id"]]
                    if icon_id == "dossier" and self.profile_wallet_enabled_var.get():
                        icon_id, label = "wallet", "Кошелёк"
                    pixels = max(1, q(icon_size))
                    alpha = icon_mask(icon_set, icon_id).resize((pixels, pixels), Image.Resampling.BOX)
                    bitmap = Image.new("RGBA", (pixels, pixels), accent)
                    bitmap.putalpha(alpha)
                    preview = ImageTk.PhotoImage(bitmap, master=canvas)
                    self._profile_preview_icon_images.append(preview)
                    canvas.create_image(sx+q(x+cell_w/2), sy+q(y+cell_h/2+glyph_dy), image=preview)
                else:
                    icon(kind, x+cell_w/2, y+cell_h/2+glyph_dy, icon_size, accent)
                txt(x+cell_w/2, y+cell_h/2+label_dy,
                    label, text_color,
                    12 if compact else 16, False, "center",
                    width=cell_w-10, justify="center")
            footer = "ПДА «Горизонт»  v.1.15.8" if compact else "HORIZON OS  ·  СИСТЕМА ПОЛЕВОЙ СВЯЗИ"
            box(0, logical_h-footer_h, logical_w, footer_h, panel2, border)
            txt(logical_w/2, logical_h-footer_h/2, footer, dim,
                12 if compact else 16, False, "center", width=logical_w-12,
                justify="center")

        def chat_screen(split=False):
            header_h = 40 if compact else 48
            box(0, status_h, logical_w, header_h, panel, border)
            back_w = 64
            box(4, status_h+3, back_w-8, header_h-6, accent, accent)
            txt(back_w/2, status_h+header_h/2, "<", accent_text,
                20 if compact else 26, True, "center")
            txt(back_w+8, status_h+header_h*.38, "Общий чат",
                text_color, 16 if compact else 20, True, "w")
            txt(back_w+8, status_h+header_h*.72, "GENERAL  ·  🔒",
                dim, 12 if compact else 16, False, "w")
            top = status_h+header_h+2
            input_h = 48 if compact else 52
            if split and not compact:
                split_w = int(logical_w*.30)
                box(0, top, split_w, logical_h-top-input_h, panel2, border)
                nav_items = (("GENERAL","Общий чат"),("GROUP","Подразделение"),
                             ("ANNOUNCE","Объявления"),("CONTACTS","Контакты"),
                             ("OPEN CHATS","Открытые чаты"))
                for i,(tag,label) in enumerate(nav_items):
                    yy=top+8+i*48
                    selected=i==0
                    box(6,yy,split_w-12,42,accent if selected else panel,
                        accent if selected else border)
                    txt(14,yy+12,tag,accent_text if selected else dim,16,True)
                    txt(14,yy+27,label,accent_text if selected else text_color,16)
                chat_x=split_w
                box(chat_x,top,logical_w-chat_x,logical_h-top-input_h,bg,border)
                txt(chat_x+(logical_w-chat_x)/2,top+55,
                    "Пока тихо в эфире…",dim,16,False,"center")
                txt(chat_x+(logical_w-chat_x)/2,top+78,
                    "Напиши первым.",dim,16,False,"center")
            else:
                box(0,top,logical_w,logical_h-top-input_h,bg,border)
                txt(logical_w/2,top+30,"Пока тихо в эфире…",
                    dim,14 if compact else 16,False,"center")
                txt(logical_w/2,top+52,"Напиши первым.",
                    dim,14 if compact else 16,False,"center")
            box(0,logical_h-input_h,logical_w,input_h,panel,border)
            field_w=logical_w-86
            box(6,logical_h-input_h+4,field_w,input_h-8,panel2,border)
            txt(14,logical_h-input_h/2,"Сообщение...",dim,
                14 if compact else 16,False,"w")
            box(logical_w-78,logical_h-input_h+4,72,input_h-8,accent,accent)
            txt(logical_w-42,logical_h-input_h/2,">>",accent_text,
                14 if compact else 16,True,"center")

        if mode == "themes":
            selected_screen = getattr(self, "profile_preview_screen_var", None)
            selected_screen = selected_screen.get() if selected_screen else "Главное меню"
            if logical_w >= 700 and selected_screen == "Общий чат":
                chat_screen(split=True)
            elif selected_screen == "Общий чат":
                chat_screen()
            else:
                menu_screen()
            return

        if mode == "rights":
            # The Rights editor previews the real dossier screen, not a settings card.
            top = status_h+2
            header_h = 40 if compact else 48
            box(0,top,logical_w,header_h,panel,border)
            txt(12,top+header_h/2,"Личное досье",text_color,
                12 if compact else 16,True,"w")
            d=self.profile_model.get("dossier",{})
            defaults=d.get("defaults",{})
            callsign=self.profile_callsign_var.get() or defaults.get("callsign","—")
            character=self.profile_character_var.get() or defaults.get("characterName","—")
            rank=self.profile_rank_var.get() or "Не назначено"
            group=self.profile_group_var.get() or "Не назначено"
            fields=(("ПОЗЫВНОЙ",callsign),("ПЕРСОНАЖ",character),
                    ("ЗВАНИЕ",rank),("ПОДРАЗДЕЛЕНИЕ",group))
            card_y=top+header_h+8
            card_w=logical_w-2*12
            row_h=58 if compact else 76
            box(12,card_y,card_w,row_h*4+12,panel,border)
            for i,(label,value) in enumerate(fields):
                yy=card_y+8+i*row_h
                txt(22,yy,label,dim,7 if compact else 9,True)
                txt(22,yy+18,value,text_color,10 if compact else 14,True)
                if i<3:
                    line([(22,yy+row_h-3),(logical_w-22,yy+row_h-3)],border,1)
            rank_var = getattr(self, "profile_rights_rank_var", None)
            rank_label = rank_var.get() if rank_var is not None else ""
            selected_rank = next((item for item in d.get("rankOptions", [])
                                  if item.get("label") == rank_label), None)
            selected_rank_index = selected_rank.get("legacyIndex") if selected_rank else None
            permissions = []
            for item in d.get("accessProfiles", []):
                if item.get("legacyRankIndex") == selected_rank_index:
                    permissions = item.get("permissions", [])
            pnames={"chat.announcements.send":"Канал объявлений",
                    "map.poi.publish.global":"Создание общих точек",
                    "map.poi.edit.any":"Редактирование общих точек",
                    "map.poi.delete.any":"Удаление общих точек"}
            py=card_y+row_h*4+22
            txt(18,py,"ПРАВА ЗВАНИЯ",accent,8 if compact else 10,True)
            for i,perm in enumerate(permissions[:4]):
                txt(18,py+18+i*20,"✓  "+pnames.get(perm,perm),text_color,
                    7 if compact else 10)
            return

        menu_screen()

    def _profile_update_logo_label(self):
        filename = next((asset["path"] for asset in self.profile_model.get("assets", [])
                         if asset["id"] == self._profile_logo_asset), None)
        source = self._profile_logo_asset if self._profile_logo_png is not None else filename or "Горизонт"
        self.profile_logo_label.set(f"{source} · прозрачный PNG {LOGO_WIDTH} × {LOGO_HEIGHT}")

    def _profile_pick_logo(self):
        filename = filedialog.askopenfilename(parent=self, title="Логотип профиля",
                                              filetypes=[("PNG", "*.png")])
        if not filename:
            return
        try:
            with open(filename, "rb") as stream:
                png = stream.read(MAX_LOGO_PNG + 1)
            encode_logo(png)
        except (OSError, ProfileError) as error:
            messagebox.showerror("Логотип", str(error), parent=self)
            return
        self._profile_logo_png = png
        self._profile_logo_asset = Path(filename).name
        self.profile_logo_enabled.set(True)
        self._profile_update_logo_label()

    def _profile_use_builtin_logo(self):
        self._profile_logo_png = None
        self._profile_logo_asset = None
        self.profile_logo_enabled.set(True)
        self._profile_update_logo_label()

    def _profile_logo_bytes(self, profile):
        boot = profile["boot"]
        if not boot.get("logoEnabled") or not boot.get("logoAsset"):
            return None
        if self._profile_logo_png is not None:
            return self._profile_logo_png
        asset = next((asset for asset in profile["assets"] if asset["id"] == boot["logoAsset"]), None)
        if not asset:
            raise ProfileError("В профиле отсутствует файл логотипа.")
        root = Path(self.profile_custom_dir) / self._profile_asset_source_id / "assets"
        with (root / asset["path"]).open("rb") as stream:
            png = stream.read(MAX_LOGO_PNG + 1)
        if asset.get("sha256") and hashlib.sha256(png).hexdigest() != asset["sha256"].lower():
            raise ProfileError("Файл логотипа изменился после импорта.")
        return png

    def _profile_prepare_for_save(self):
        if not self.profile_model:
            raise ProfileError("Сначала выбери профиль")
        profile = copy.deepcopy(self.profile_model)
        try:
            names = self._current_point_types()
        except ValueError as exc:
            raise ProfileError(str(exc)) from exc
        if names:
            profile["pointTypes"] = names
        else:
            profile.pop("pointTypes", None)
        profile["name"] = self.profile_name_var.get().strip()
        if not profile["name"]:
            raise ProfileError("Название профиля не может быть пустым")
        profile["profileState"] = "draft"
        defaults = profile.setdefault("dossier", {}).setdefault("defaults", {})
        # Required by the legacy package schema. Player data lives in Device Setup.
        defaults["callsign"] = ""
        defaults["characterName"] = ""
        defaults["rankId"] = profile["dossier"]["rankOptions"][0]["id"]
        defaults["groupId"] = profile["dossier"]["groupOptions"][0]["id"]
        profile["network"] = {
            "initialSetup": {"regionCode": None, "hopLimit": None, "txEnabled": None, "nodeRoleCode": None},
            "chatChannelAssignments": {"general": 0, "group": 1, "announcements": 2},
            "channels": [],
        }
        branding = profile.setdefault("ui", {}).setdefault("branding", {})
        branding["appTitle"] = self.profile_brand_var.get().strip() or profile["name"]
        branding["brandName"] = branding["appTitle"]
        branding["subtitle"] = self.profile_subtitle_var.get().strip()
        boot = profile["boot"]
        boot["profileName"] = branding["appTitle"]
        boot["logoEnabled"] = self.profile_logo_enabled.get()
        boot["logoAsset"] = self._profile_logo_asset
        if self._profile_logo_png is not None:
            logo_id = "horizon.boot.logo"
            digest = hashlib.sha256(self._profile_logo_png).hexdigest()
            profile["assets"] = [asset for asset in profile.get("assets", []) if asset["id"] != logo_id]
            profile["assets"].append({
                "id": logo_id, "path": f"horizon-boot-{digest[:12]}.png",
                "mediaType": "image/png", "sha256": digest,
            })
            boot["logoAsset"] = logo_id
        selected_theme_id = self.profile_theme_ids.get(self.profile_theme_var.get())
        profile["ui"]["defaultThemeId"] = selected_theme_id
        profile["ui"]["defaultThemeVariant"] = self.profile_variant_var.get()
        font_family = self.profile_font_var.get()
        font_id = next((key for key, value in PROFILE_FONT_FAMILIES.items()
                        if value == font_family), None)
        if font_id is None:
            raise ProfileError("Выбран неизвестный шрифт")
        profile["ui"].setdefault("typography", {})["fontFamily"] = font_id
        forms = [self.profile_currency_few.get().strip(), self.profile_currency_many.get().strip()]
        profile = set_wallet_options(
            profile, bool(self.profile_wallet_enabled_var.get()), self.profile_wallet_currency_var.get(),
            currency_forms=forms if any(forms) else None,
        )
        if self.profile_is_builtin:
            base = "custom." + profile["profileId"].removeprefix("builtin.")
            existing = {p["profileId"] for p in list_custom_profiles(self.profile_custom_dir)}
            candidate, suffix = base, 2
            while candidate in existing:
                candidate = f"{base}.{suffix}"
                suffix += 1
            profile["profileId"] = candidate
        return profile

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

    def _profile_transfer(self):
        if self.worker is not None and self.worker.is_alive():
            return
        try:
            profile = self._profile_prepare_for_save()
            bundle = encode_dossier_bundle(profile, logo_png=self._profile_logo_bytes(profile))
            port, vid, _ = resolve_serial_port(
                self.port_combo.get(), AUTO_PORT, flasher.list_serial_ports,
                auto_pick, selected_port_vid,
            )
            self._stop_usb_monitor()
            expected = service_device(port, vid)
        except (OSError, ValueError, ProfileError) as error:
            messagebox.showerror("Перенос профиля", str(error), parent=self)
            return
        self._set_busy(True)
        masks = self._profile_rank_permission_masks()
        self.worker = ProfileTransferWorker(self.q, port, profile, masks, bundle, expected)
        self.worker.start()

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
            source = Path(self.profile_custom_dir) / self._profile_asset_source_id / "assets"
            with TemporaryDirectory(prefix="horizon-profile-export-") as directory:
                asset_root = Path(directory)
                for asset in profile.get("assets", []):
                    destination = asset_root / asset["path"]
                    destination.parent.mkdir(parents=True, exist_ok=True)
                    if self._profile_logo_png is not None and asset["id"] == profile["boot"]["logoAsset"]:
                        destination.write_bytes(self._profile_logo_png)
                    else:
                        shutil.copyfile(source / asset["path"], destination)
                exported = export_profile(profile, path, asset_root if profile.get("assets") else None)
            self.status_var.set(f"Профиль экспортирован: {exported}")
            messagebox.showinfo("Экспорт профиля", f"Пакет создан:\n{exported}", parent=self)
        except (OSError, ProfileError) as error:
            messagebox.showerror("Экспорт профиля", str(error), parent=self)

    # --- встроенная прошивка ---

    def _firmware_target_panel(self):
        return "50" if self.firmware_target_var.get().startswith("5") else "35"

    def _profile_device_changed(self):
        if hasattr(self, "profile_preview_screen_var"):
            self.profile_preview_screen_var.set(
                "Общий чат" if self.profile_device_var.get() in (
                    "5″ · альбомная", "7″ · альбомная")
                else "Главное меню")
        # Preview geometry is presentation only. It must never choose a flash target.
        self._refresh_profile_preview()

    @staticmethod
    def _firmware_version_key(version):
        return tuple((0, int(part)) if part.isdigit() else (1, part.casefold())
                     for part in re.split(r"([0-9]+)", str(version or "")) if part)

    def _select_embedded_firmware(self):
        detected = (self.device_info or {}).get("panel")
        if detected in {"35", "50"}:
            panel = detected
            self.firmware_target_var.set("5.0″ · RGB" if panel == "50" else "3.5″ · SPI")
            self.firmware_target_combo.config(state=tk.DISABLED)
        else:
            panel = self._firmware_target_panel()
            self.firmware_target_combo.config(state="readonly")
        try:
            if self._firmware_catalog_cache is None:
                self._firmware_catalog_cache = load_catalog()
            entries = self._firmware_catalog_cache
        except CatalogError as error:
            self._close_pkg()
            self.firmware_version_combo.configure(values=())
            self.firmware_version_var.set("")
            self.firmware_version_combo.config(state=tk.DISABLED)
            self.flash_btn.config(state=tk.DISABLED)
            self.pkg_info.config(text=f"Встроенный каталог прошивок недоступен: {error}")
            return
        matches = [item for item in entries if item.get("panel") == panel]
        matches.sort(key=lambda item: self._firmware_version_key(item.get("version")))
        self._firmware_catalog_items = {item["label"]: item for item in matches}
        labels = list(self._firmware_catalog_items)
        self.firmware_version_combo.configure(values=labels)
        if not labels:
            self.firmware_version_var.set("")
            self.firmware_version_combo.config(state=tk.DISABLED)
            self._close_pkg()
            self.flash_btn.config(state=tk.DISABLED)
            panel_label = "5.0″ RGB" if panel == "50" else "3.5″ SPI"
            self.pkg_info.config(
                text=f"Для панели {panel_label} в этот автономный выпуск не встроена прошивка. "
                     "Нужен release Сервисного Центра с проверенными прошивками внутри.")
            self._update_firmware_summary()
            return
        selected_label = self.firmware_version_var.get()
        if selected_label not in self._firmware_catalog_items:
            selected_label = labels[-1]  # latest validated version by numeric version key
        self.firmware_version_var.set(selected_label)
        self.firmware_version_combo.config(state="readonly" if len(labels) > 1 else "disabled")
        selected = self._firmware_catalog_items[selected_label]
        path = selected["file"]
        if self.pkg is not None and os.path.abspath(self.pkg.zippath) == os.path.abspath(path):
            self._update_firmware_summary()
            return
        self._close_pkg()
        pkg = zpkg.ZipPackage(path)
        if not pkg.ok or pkg.manifest.get("kind") == "map-data":
            self.flash_btn.config(state=tk.DISABLED)
            self.pkg_info.config(text=f"Встроенная прошивка повреждена или имеет неверный тип: {pkg.error}")
            pkg.close()
            return
        self.pkg = pkg
        try:
            self.pkg_baud = int(pkg.manifest.get("baud", 921600))
        except (TypeError, ValueError):
            self.pkg_baud = 921600
        self.flash_btn.config(state=tk.NORMAL)
        self.log_line(f"Автоматически выбрана встроенная прошивка: {selected['filename']}\n")
        self._update_firmware_summary()

    def _update_firmware_summary(self):
        profile_name = self.profile_name_var.get().strip() if hasattr(self, "profile_name_var") else "—"
        panel = (self.device_info or {}).get("panel") or (
            self._firmware_target_panel() if hasattr(self, "firmware_target_var") else "35")
        panel_label = "5.0″ · RGB · 800×480" if panel == "50" else "3.5″ · SPI · 480×320"
        device_line = "Устройство не опознано. Для первой установки используется выбранная целевая панель."
        if self.device_info:
            device_line = (f'Обнаружено устройство: {panel_label} · '
                           f'установленная версия {self.device_info.get("version", "неизвестна")}')
        if self.pkg is not None:
            version = self.pkg.manifest.get("fw_version", "—")
            package_line = f"Версия Horizon OS: {version} · сборка уже встроена в Сервисный Центр"
            self.flash_btn.config(state=tk.NORMAL)
        else:
            package_line = "В этом Сервисном Центре нет встроенной сборки для выбранной панели."
            self.flash_btn.config(state=tk.DISABLED)
        if self.first_install_var.get():
            mode_line = "Первичная установка полностью стирает чип."
        else:
            link = "USB-C (CH340)" if panel == "50" else "USB OTG J2"
            mode_line = f"Обновление через {link}. NVS и LittleFS сохраняются."
        self.pkg_info.config(text=(
            f"Профиль: {profile_name}\n"
            f"Целевая панель: {panel_label}\n"
            f"{device_line}\n"
            f"{package_line}\n"
            f"{mode_line}"
        ))
        self.overview_package.set(f"Профиль: {profile_name} · панель {panel_label}")

    def _probe_selected_device(self):
        self._stop_usb_monitor()
        self.device_info = None
        self.overview_device.set("ПДА не ответил на запрос версии и модели")
        try:
            port, vid, _note = resolve_serial_port(
                self.port_combo.get(), AUTO_PORT, flasher.list_serial_ports,
                auto_pick, selected_port_vid)
            if vid in flasher.VID_PREFERRED:
                link = "USB J2" if vid == flasher.VID_ESP_JTAG else "USB-UART"
                self.overview_port.set(f"Порт: {port} · {link}")
                self.device_info = service_device(port, vid)
                if self.device_info:
                    panel = {"35": "3,5″", "50": "5″"}[self.device_info["panel"]]
                    description = f"CrowPanel Advance {panel} · Horizon OS {self.device_info['version']}"
                    node = self.device_info.get("node", "")
                    if re.fullmatch(r"[a-fA-F0-9]{8}", node) and int(node, 16):
                        description += f"\nУзел радиосети: {node.upper()}"
                    profile = self.device_info.get("profile", "")
                    if re.fullmatch(r"[a-z0-9][a-z0-9._-]{2,95}", profile):
                        description += f"\nПрофиль на ПДА: {profile}"
                    fingerprint = self.device_info.get("fingerprint")
                    if fingerprint:
                        description += f"\nОтпечаток ключа: {fingerprint}"
                    self.overview_device.set(description)
        except Exception:
            self.device_info = None
        self._select_embedded_firmware()

    def _close_pkg(self):
        if self.pkg is not None:
            self.pkg.close()
            self.pkg = None

    # --- порты ---

    def refresh_ports(self):
        ports, err = flasher.list_serial_ports()
        if err:
            self.port_combo.config(values=[AUTO_PORT])
            self.port_combo.set(AUTO_PORT)
            self.device_info = None
            self.overview_port.set(f"Порт недоступен: {err}")
            self.status_var.set(f"Порты: {err}")
            self._select_embedded_firmware()
            return
        devs = [p for p in (ports or []) if p.device]
        values = [AUTO_PORT] + [flasher.describe(p) for p in devs]
        cur = self.port_combo.get()
        self.port_combo.config(values=values)
        self.port_combo.set(cur if cur in values else AUTO_PORT)
        if not devs:
            self.device_info = None
            self.overview_port.set("Порт: устройство не обнаружено")
            self.overview_device.set("Версия и модель ПДА недоступны")
            self.status_var.set("Порты: ничего не найдено. Подключи ПДА кабелем USB с передачей данных.")
            self._select_embedded_firmware()
        else:
            self.overview_port.set(f"Порт: найдено {len(devs)} · выбран {self.port_combo.get()}")
            self.status_var.set(f"Порты: найдено {len(devs)} шт.")
            if len(devs) > 1 and self.port_combo.get() == AUTO_PORT:
                self.device_info = None
                self.overview_device.set("Подключены несколько устройств. Выбери COM-порт.")
                self._select_embedded_firmware()
            else:
                self._probe_selected_device()

    def _profile_rank_permission_masks(self):
        masks = [0, 0, 0, 0]
        if not self.profile_model:
            return masks
        for access in self.profile_model.get("dossier", {}).get("accessProfiles", []):
            index = access.get("legacyRankIndex", -1)
            if not isinstance(index, int) or not 0 <= index < 4:
                continue
            for permission in access.get("permissions", []):
                masks[index] |= ACCESS_PERMISSION_BITS.get(permission, 0)
        return masks

    def start_flash(self):
        if self.worker is not None and self.worker.is_alive():
            return
        if self.pkg is None or not self.pkg.ok:
            messagebox.showerror(
                "Прошивка",
                "Встроенная сборка для этой панели не найдена. Нужна полная версия Сервисного Центра.",
                parent=self)
            return
        first_install = self.first_install_var.get()
        manual_boot = self.boot_mode_var.get() or (first_install and self.pkg.manifest.get("panel") != "50")
        if first_install:
            if not any(item.get("tag") == "fs" for item in self.pkg.manifest.get("parts", [])):
                messagebox.showerror(
                    "Первичная установка",
                    "Встроенная сборка не содержит файловую систему и не подходит для первой установки.",
                    parent=self)
                return
            if not messagebox.askyesno(
                "Первичная установка",
                "Это полностью очистит новую плату и запишет загрузчик, таблицу разделов, "
                "прошивку и файловую систему. На устройстве не должно быть нужных данных. "
                + ("Перед установкой введи плату в загрузчик через BOOT/RESET."
                   if manual_boot else "Сервисный Центр попытается войти в загрузчик через USB-C."),
                parent=self):
                return
        self._set_busy(True)
        self.bar.config(mode="determinate")
        self.bar["value"] = 0
        self.write_stage = False
        self.status_var.set("Подготовка установки...")
        self.worker = FlashWorker(
            self.q, self.pkg.manifest, self.port_combo.get(), str(self.pkg_baud),
            first_install, not first_install, pkgdir=self.pkg.pkgdir,
            selected=(), write_layout=first_install,
            manual_boot=manual_boot,
        )
        self.worker.start()

    def start_map_zip_upload(self):
        if self.worker is not None and self.worker.is_alive():
            return
        filename = filedialog.askopenfilename(parent=self, title="Пакет карт и точек",
                                              filetypes=[("ZIP данных", "*.zip")])
        if not filename or not messagebox.askyesno(
            "Загрузка данных", "Заменить карты и стартовые точки на подключённом ПДА?",
            icon="warning", parent=self,
        ):
            return
        self._start_map_worker(lambda port, vid: MapDataWorker(self.q, filename, port, vid))

    def start_map_upload(self, project):
        self._start_map_worker(lambda port, vid: MapUploadWorker(self.q, project.snapshot(), port, 921600, vid))

    def _start_map_worker(self, create_worker):
        if self.worker is not None and self.worker.is_alive():
            return
        try:
            port, port_vid, note = resolve_serial_port(
                self.port_combo.get(), AUTO_PORT, flasher.list_serial_ports,
                auto_pick, selected_port_vid,
            )
            if port_vid not in flasher.VID_PREFERRED:
                raise ValueError("Выбери USB-порт ПДА.")
        except ValueError as error:
            messagebox.showerror("Порт ПДА", str(error), parent=self)
            return
        if note:
            self.log_line(note + "\n")
        self._set_busy(True)
        self.bar.stop()
        self.bar.config(mode="indeterminate")
        self.bar.start(20)
        self.map_space.set("LittleFS: ожидание данных ПДА.")
        self.status_var.set("Подготовка карт и резервного копирования...")
        self.worker = create_worker(port, port_vid)
        self.worker.start()

    def poll(self):
        self._drain_usb()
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
                    if rest[0].startswith(("Оценка до ROM:", "LittleFS:")):
                        self.map_space.set(rest[0])
                    elif rest[0].startswith("LittleFS после замены"):
                        self.map_space.set(self.map_space.get() + "\n" + rest[0])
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
                elif kind == "device_data":
                    self._show_device_configuration(*rest)
                elif kind == "profile_restart":
                    self._show_profile_restart(rest[0])
                elif kind == "done":
                    restart_window = getattr(self, "profile_restart_window", None)
                    if restart_window:
                        restart_window.destroy()
                        self.profile_restart_window = None
                    ok, msg = rest
                    self.bar.stop()
                    self.bar.config(mode="determinate")
                    if ok:
                        self.bar["value"] = 100
                    self._set_busy(False)
                    finished_worker = self.worker
                    self.worker = None
                    if ok and isinstance(finished_worker, DeviceSetupWorker):
                        self._pending_device_setup = None
                    if ok and isinstance(finished_worker, FlashWorker):
                        self.refresh_ports()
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

    def _show_profile_restart(self, seconds):

        window = tk.Toplevel(self)
        self.profile_restart_window = window
        window.title("Перезапуск ПДА")
        window.transient(self)
        window.protocol("WM_DELETE_WINDOW", lambda: None)
        message = ttk.Label(window, padding=24)
        message.pack()
        window.grab_set()
        deadline = time.monotonic() + seconds

        def update():
            if not window.winfo_exists():
                return
            remaining = max(0, int(deadline - time.monotonic() + 0.999))
            message.configure(text=f"Данные записаны. Перезапуск ПДА через {remaining} с." if remaining
                              else "ПДА перезапускается…")
            if remaining:
                window.after(100, update)

        update()

    def _set_busy(self, busy):
        if busy:
            self._stop_usb_monitor()
        self.usb_monitor_button.configure(state=tk.DISABLED if busy else tk.NORMAL)
        self.header_status.configure(
            text="●  ВЫПОЛНЯЕТСЯ ОПЕРАЦИЯ" if busy else "●  ГОТОВ К РАБОТЕ",
            foreground="#e6b86b" if busy else "#69c7a8")
        st = tk.DISABLED if busy else tk.NORMAL
        self.refresh_btn.config(state=st)
        self.profile_transfer_btn.config(state=st)
        self.device_apply_btn.config(state=st)
        self.device_read_btn.config(state=st)
        self.device_port_combo.config(state=tk.DISABLED if busy else "readonly")
        self.port_combo.config(state=tk.DISABLED if busy else "readonly")
        self.flash_btn.config(state=tk.DISABLED if busy or self.pkg is None else tk.NORMAL)
        if hasattr(self, "first_install_check"):
            self.first_install_check.config(state=st)
        if self.map_editor is not None:
            self.map_editor.set_busy(busy)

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
        if self.map_editor is not None and not self.map_editor.confirm_close():
            return
        self._stop_usb_monitor()
        for capture in self.captures.values():
            capture.close()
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
                # A frozen build must resolve the catalog from PyInstaller's
                # bundled extraction directory, never from a sibling folder.
                if getattr(sys, "frozen", False):
                    catalog_path = load_catalog()
                    expected_root = os.path.realpath(os.path.join(
                        getattr(sys, "_MEIPASS", ""), "firmware_catalog"))
                    actual_root = os.path.realpath(str(__import__(
                        "firmware_catalog").catalog_root()))
                    if actual_root != expected_root:
                        raise RuntimeError("firmware catalog is not resolved from the frozen bundle")
                    if any(not os.path.realpath(item["file"]).startswith(expected_root + os.sep)
                           for item in catalog_path):
                        raise RuntimeError("a firmware package resolves outside the frozen bundle")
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
