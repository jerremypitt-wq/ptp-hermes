#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Horizon Service Center GUI: прошивка, обновление данных и Map Studio.

Запуск из исходников (любой Python 3.10+ с tkinter + requirements.txt):
  python flasher_gui.py
Полевая сборка: build_exe.bat -> dist/GermesFlasher.exe.

Ядро прошивки переиспользуется из flasher.py (манифест, порты, esptool),
ZIP-пакет - из package.py. Сама запись идёт в фоновом потоке, окно живое.
"""
import os
import queue
import re
import sys
import threading
import tkinter as tk
import traceback
from tkinter import filedialog, messagebox, scrolledtext, ttk

_HERE = os.path.dirname(os.path.abspath(__file__))
if _HERE not in sys.path:
    sys.path.insert(0, _HERE)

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


class QueueWriter:
    """Файлоподобный приёмник stdout/stderr -> очередь GUI."""

    def __init__(self, q):
        self.q = q

    def write(self, s):
        if s:
            self.q.put(("log", str(s)))

    def flush(self):
        pass


class FlashWorker(threading.Thread):
    """Запись прошивки в фоне. Протокол очереди: log/stage/progress/done."""

    def __init__(self, q, manifest, port_choice, baud_choice, erase_all, skip_fs,
                 pkgdir=None, selected=(), write_layout=False):
        super().__init__(daemon=True)
        self.q = q
        self.manifest = manifest
        self.port_choice = port_choice
        self.baud_choice = baud_choice
        self.erase_all = erase_all
        self.skip_fs = skip_fs
        self.pkgdir = pkgdir
        self.selected = selected
        self.write_layout = write_layout

    def fail(self, msg):
        self.q.put(("done", False, msg))

    def run(self):
        old_out, old_err = sys.stdout, sys.stderr
        sys.stdout = sys.stderr = QueueWriter(self.q)
        try:
            self.go()
        except Exception as e:  # noqa: BLE001 - ошибка до/после записи: покажи копию
            self.q.put(("log", traceback.format_exc()))
            self.fail(str(e) if self.manifest.get("kind") == "map-data" else
                      "Внутренняя ошибка (подробности в логе)")
        finally:
            sys.stdout, sys.stderr = old_out, old_err

    def go(self):
        m = self.manifest
        self.q.put(("stage", "Подготовка..."))
        port_vid = None
        if self.port_choice == AUTO_PORT:
            ports, err = flasher.list_serial_ports()
            if err:
                self.fail(err)
                return
            port, note = auto_pick(ports)
            if not port:
                self.fail(
                    "Не найдено COM-портов. Проверь USB-C платы, кабель с данными "
                    "и драйвер USB-UART (CH340/CP210x), если он используется."
                )
                return
            selected = next((p for p in (ports or []) if p.device == port), None)
            if selected is not None:
                port_vid = selected.vid
            print(note)
        else:
            port = self.port_choice.split(" ")[0]
            port_vid = selected_port_vid(self.port_choice)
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
            )
            self.q.put(("progress", 100))
            self.q.put(("done", True, "ГОТОВО: карта/точки обновлены без прошивки. "
                        f"Резервная копия: {backup}"))
            return

        if self.erase_all and self.skip_fs:
            self.fail("Полное стирание и сохранение ФС несовместимы")
            return
        if self.erase_all and not self.write_layout:
            self.fail("Полное стирание требует явного разрешения переписать загрузчик и таблицу разделов")
            return
        print(f"{flasher.APP}: прошивка ПДА «Гермес»")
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
        self.q.put(("done", True, "ГОТОВО: прошивка записана, устройство перезапущено."))


class MapUploadWorker(threading.Thread):
    """Upload a desktop map project using the main Service Center queue."""

    def __init__(self, q, project, port, baud):
        super().__init__(daemon=True)
        self.q = q
        self.project = project
        self.port = port
        self.baud = baud

    def run(self):
        old_out, old_err = sys.stdout, sys.stderr
        result = (False, "Запись карт не завершилась.")
        sys.stdout = sys.stderr = QueueWriter(self.q)
        try:
            self.q.put(("stage", "Подготовка проекта карт..."))
            backup = editor_data.upload_project(
                self.project, self.port, self.baud,
                progress=lambda text: self.q.put(("stage", text)),
            )
            self.q.put(("progress", 100))
            result = (True, f"Карты и точки записаны. Резервная копия: {backup}")
        except Exception as error:  # noqa: BLE001 - report the device error in the shared log
            self.q.put(("log", traceback.format_exc()))
            result = (False, str(error))
        finally:
            sys.stdout, sys.stderr = old_out, old_err
        self.q.put(("done", *result))


class App(tk.Tk):
    def __init__(self):
        super().__init__()
        apply_dark(self)
        self.title(APP_TITLE)
        self.minsize(660, 630)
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
        root = ttk.Frame(self, padding=10)
        root.pack(fill=tk.BOTH, expand=True)
        root.columnconfigure(1, weight=1)

        ttk.Label(root, text="ZIP прошивки / данных:").grid(row=0, column=0, sticky=tk.W)
        self.zip_var = tk.StringVar(value="(не выбран)")
        ttk.Entry(root, textvariable=self.zip_var, state="readonly").grid(
            row=0, column=1, sticky=tk.EW, padx=(6, 6)
        )
        self.browse_btn = ttk.Button(root, text="Обзор...", command=self.browse_zip)
        self.browse_btn.grid(row=0, column=2)

        self.pkg_info = tk.Label(
            root, text="Открой редактор карты без ZIP либо выбери готовый ZIP прошивки/данных.",
            justify=tk.LEFT, anchor=tk.W, bg=PANEL, relief=tk.SUNKEN,
            padx=6, pady=6, font=("Courier New", 10),
        )
        self.pkg_info.grid(row=1, column=0, columnspan=3, sticky=tk.EW, pady=(6, 0))

        ttk.Label(root, text="Порт:").grid(row=2, column=0, sticky=tk.W, pady=(8, 0))
        self.port_combo = ttk.Combobox(root, state="readonly", values=[AUTO_PORT])
        self.port_combo.set(AUTO_PORT)
        self.port_combo.grid(row=2, column=1, sticky=tk.EW, padx=(6, 6), pady=(8, 0))
        self.refresh_btn = ttk.Button(root, text="Обновить", command=self.refresh_ports)
        self.refresh_btn.grid(row=2, column=2, pady=(8, 0))

        ttk.Label(root, text="Скорость:").grid(row=3, column=0, sticky=tk.W, pady=(6, 0))
        self.baud_combo = ttk.Combobox(root, state="readonly")
        self.baud_combo.grid(row=3, column=1, sticky=tk.W, padx=(6, 0), pady=(6, 0))
        self._update_bauds()

        self.erase_var = tk.BooleanVar(value=False)
        self.writefs_var = tk.BooleanVar(value=False)
        self.layout_var = tk.BooleanVar(value=False)
        self.map_var = tk.BooleanVar(value=True)
        self.points_var = tk.BooleanVar(value=True)
        self.erase_chk = ttk.Checkbutton(
            root, text="Стереть весь чип перед записью (чистое устройство)",
            variable=self.erase_var,
        )
        self.erase_chk.grid(row=4, column=0, columnspan=3, sticky=tk.W, pady=(6, 0))
        self.writefs_chk = ttk.Checkbutton(
            root, text="СТЕРЕТЬ данные: записать чистую файловую систему из пакета",
            variable=self.writefs_var,
        )
        self.writefs_chk.grid(row=5, column=0, columnspan=3, sticky=tk.W)
        self.layout_chk = ttk.Checkbutton(
            root, text="ОПАСНО: переписать загрузчик и таблицу разделов",
            variable=self.layout_var,
        )
        self.layout_chk.grid(row=6, column=0, columnspan=3, sticky=tk.W)
        self.map_chk = ttk.Checkbutton(root, text="Обновить карту", variable=self.map_var)
        self.map_chk.grid(row=4, column=0, sticky=tk.W)
        self.points_chk = ttk.Checkbutton(root, text="Обновить стартовые точки", variable=self.points_var)
        self.points_chk.grid(row=5, column=0, columnspan=3, sticky=tk.W)
        self.map_chk.grid_remove()
        self.points_chk.grid_remove()

        self.flash_btn = ttk.Button(
            root, text="ПРОШИТЬ", command=self.start_flash, state=tk.DISABLED
        )
        self.flash_btn.grid(row=7, column=0, columnspan=3, sticky=tk.EW, pady=(8, 0),
                            ipady=6)
        self.map_editor_btn = ttk.Button(root, text="ОТКРЫТЬ MAP STUDIO",
                                         command=self.open_map_editor)
        self.map_editor_btn.grid(row=8, column=0, columnspan=3, sticky=tk.EW, pady=(6, 0))

        self.bar = ttk.Progressbar(root, mode="determinate", maximum=100, value=0)
        self.bar.grid(row=9, column=0, columnspan=3, sticky=tk.EW, pady=(8, 0))
        self.status_var = tk.StringVar(value="Ожидание.")
        ttk.Label(root, textvariable=self.status_var).grid(
            row=10, column=0, columnspan=3, sticky=tk.W
        )

        self.log = scrolledtext.ScrolledText(root, wrap=tk.WORD, state=tk.DISABLED,
                                             height=16, font=("Courier New", 10))
        self.log.grid(row=11, column=0, columnspan=3, sticky=tk.NSEW, pady=(6, 0))
        root.rowconfigure(11, weight=1)
        self.savelog_btn = ttk.Button(root, text="Сохранить лог...",
                                      command=self.save_log)
        self.savelog_btn.grid(row=12, column=2, sticky=tk.E, pady=(6, 0))

    # --- пакет ---

    def browse_zip(self):
        path = filedialog.askopenfilename(
            title="Выбери ZIP-пакет прошивки или данных",
            filetypes=[("ZIP-пакеты", "*.zip"), ("Все файлы", "*.*")],
        )
        if not path:
            return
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
            self.status_var.set(f"Порты: {err}")
            return
        devs = [p for p in (ports or []) if p.device]
        values = [AUTO_PORT] + [flasher.describe(p) for p in devs]
        cur = self.port_combo.get()
        self.port_combo.config(values=values)
        self.port_combo.set(cur if cur in values else AUTO_PORT)
        if not devs:
            self.status_var.set("Порты: ничего не найдено (подключи USB платы кабелем с данными и жми Обновить).")
        else:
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
        if choice == AUTO_PORT:
            ports, error = flasher.list_serial_ports()
            if error:
                messagebox.showerror("Порт ПДА", error, parent=self.map_editor_window or self)
                return
            port, note = auto_pick(ports)
            if not port:
                messagebox.showerror("Порт ПДА", note, parent=self.map_editor_window or self)
                return
            self.log_line(note + "\\n")
        else:
            port = choice.split(" ", 1)[0].strip()
        if not port:
            messagebox.showerror("Порт ПДА", "Выбери COM-порт в главном окне.", parent=self.map_editor_window or self)
            return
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
        self.worker = MapUploadWorker(self.q, project.snapshot(), port, baud)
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
            original_list_ports = flasher.list_serial_ports
            flasher.list_serial_ports = lambda: ([], None)
            app = None
            try:
                app = App()
                import gui_smoke
                gui_smoke.run(app)
            finally:
                flasher.list_serial_ports = original_list_ports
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
