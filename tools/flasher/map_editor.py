#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Map Studio child window: multi-map projects, POIs and WGS84 anchors."""
import io
import tkinter as tk
from tkinter import filedialog, messagebox, simpledialog, ttk

from PIL import Image, ImageTk

import editor_data


class MapEditor(tk.Frame):
    """До четырёх JPG и 50 стартовых точек; пользовательские файлы не трогает."""

    def __init__(self, parent, on_upload, on_upload_zip=None):
        super().__init__(parent)
        self.map_set = None
        self.tab_id = 0
        self.project = None  # текущая карта; принадлежит map_set
        self.project_path = None
        self.dirty = False
        self.busy = False
        self.on_upload = on_upload
        self.on_upload_zip = on_upload_zip
        self.scale = 0.75
        self.photo = None
        self.source = None
        self.selected = None
        self.pending = None
        self.drag_index = None
        self.dragged = False
        self._syncing_list = False
        self.geo_mode = False
        self.geo_selected = None
        self.geo_pending = None
        self._syncing_geo = False
        self._build()

    def _build(self):
        bar = ttk.Frame(self, padding=8)
        bar.pack(fill=tk.X)
        ttk.Button(bar, text="Открыть JPG", command=self.open_jpg).pack(side=tk.LEFT, padx=3)
        ttk.Button(bar, text="Открыть проект", command=self.open_project).pack(side=tk.LEFT, padx=3)
        ttk.Button(bar, text="Сохранить проект", command=self.save_project).pack(side=tk.LEFT, padx=3)
        ttk.Button(bar, text="−", width=3, command=lambda: self.zoom(-1)).pack(side=tk.LEFT, padx=8)
        ttk.Button(bar, text="+", width=3, command=lambda: self.zoom(1)).pack(side=tk.LEFT)
        self.upload_btn = ttk.Button(bar, text="ЗАЛИТЬ КАРТЫ И ТОЧКИ НА ПДА", command=self.upload)
        self.upload_btn.pack(side=tk.RIGHT, padx=3)
        self.upload_zip_btn = None
        if self.on_upload_zip:
            self.upload_zip_btn = ttk.Button(bar, text="Загрузить ZIP данных…", command=self.on_upload_zip)
            self.upload_zip_btn.pack(side=tk.RIGHT, padx=3)

        maps = ttk.Frame(self, padding=(8, 0, 8, 4))
        maps.pack(fill=tk.X)
        ttk.Label(maps, text="Карта / этаж:").pack(side=tk.LEFT, padx=(0, 4))
        self.tabs_combo = ttk.Combobox(maps, state="readonly", width=24)
        self.tabs_combo.pack(side=tk.LEFT, padx=2)
        self.tabs_combo.bind("<<ComboboxSelected>>", self.select_tab)
        ttk.Button(maps, text="+ карта", command=self.add_tab).pack(side=tk.LEFT, padx=2)
        ttk.Button(maps, text="Переименовать", command=self.rename_tab).pack(side=tk.LEFT, padx=2)
        ttk.Button(maps, text="Удалить карту", command=self.remove_tab).pack(side=tk.LEFT, padx=2)
        self.preview_var = tk.BooleanVar(value=False)
        ttk.Checkbutton(maps, text="Обзор 1×", variable=self.preview_var,
                        command=self.change_preview).pack(side=tk.LEFT, padx=6)

        options = ttk.Frame(self, padding=(8, 0, 8, 4))
        options.pack(fill=tk.X)
        ttk.Label(options, text="Панель для экспорта ZIP:").pack(side=tk.LEFT)
        self.panel_combo = ttk.Combobox(options, state="readonly", width=4, values=("35", "50", "70"))
        self.panel_combo.set("35")
        self.panel_combo.pack(side=tk.LEFT, padx=5)
        self.panel_combo.bind("<<ComboboxSelected>>", self.change_panel)
        ttk.Label(options, text="(3.5 / 5 / 7 дюймов)").pack(side=tk.LEFT)
        self.next_id_label = ttk.Label(options, text="")
        self.next_id_label.pack(side=tk.LEFT, padx=10)
        ttk.Button(options, text="Следующий ID…", command=self.set_next_id).pack(side=tk.LEFT)
        self.geo_mode_btn = ttk.Button(options, text="Геопривязка", command=self.toggle_geo_mode)
        self.geo_mode_btn.pack(side=tk.LEFT, padx=8)
        ttk.Button(options, text="ЭКСПОРТ ZIP ДАННЫХ", command=self.export_zip).pack(side=tk.RIGHT, padx=3)

        ttk.Label(self, text="Левая кнопка: выбрать точку; пустая карта: место новой точки. "
                  "Двойной щелчок: перейти к её заполнению. Масштаб здесь — только просмотр редактора. Перетяни точку, чтобы изменить место; "
                  "правая кнопка: двигать карту. Стартовые точки — только общие.",
                  wraplength=1050).pack(fill=tk.X, padx=12)
        main = ttk.Frame(self, padding=8)
        main.pack(fill=tk.BOTH, expand=True)
        main.columnconfigure(0, weight=4)
        main.columnconfigure(1, weight=2)
        main.rowconfigure(0, weight=1)

        frame = ttk.Frame(main)
        frame.grid(row=0, column=0, sticky="nsew", padx=(0, 8))
        frame.rowconfigure(0, weight=1)
        frame.columnconfigure(0, weight=1)
        self.canvas = tk.Canvas(frame, bg="#0d0d0d", highlightthickness=0, cursor="crosshair")
        self.canvas.grid(row=0, column=0, sticky="nsew")
        sx = ttk.Scrollbar(frame, orient=tk.HORIZONTAL, command=self.canvas.xview)
        sy = ttk.Scrollbar(frame, orient=tk.VERTICAL, command=self.canvas.yview)
        self.canvas.configure(xscrollcommand=sx.set, yscrollcommand=sy.set)
        sx.grid(row=1, column=0, sticky="ew")
        sy.grid(row=0, column=1, sticky="ns")
        self.canvas.bind("<ButtonPress-1>", self.press)
        self.canvas.bind("<B1-Motion>", self.motion)
        self.canvas.bind("<ButtonRelease-1>", self.release)
        self.canvas.bind("<Double-Button-1>", self.double_click)
        self.canvas.bind("<ButtonPress-3>", lambda e: self.canvas.scan_mark(e.x, e.y))
        self.canvas.bind("<B3-Motion>", lambda e: self.canvas.scan_dragto(e.x, e.y, gain=1))
        self.canvas.bind("<Control-MouseWheel>", lambda e: self.zoom(1 if e.delta > 0 else -1))

        right = ttk.Frame(main)
        right.grid(row=0, column=1, sticky="nsew")
        right.columnconfigure(0, weight=1)
        self.count_label = ttk.Label(right, text="Стартовые точки (0/50)")
        self.count_label.grid(row=0, column=0, sticky="w")
        self.listbox = tk.Listbox(right, height=9, exportselection=False)
        self.listbox.grid(row=1, column=0, sticky="nsew", pady=(3, 12))
        right.rowconfigure(1, weight=1)
        self.listbox.bind("<<ListboxSelect>>", self.from_list)

        form = ttk.LabelFrame(right, text="Карточка стартовой точки", padding=9)
        form.grid(row=2, column=0, sticky="ew")
        form.columnconfigure(1, weight=1)
        self.name = tk.StringVar()
        self.sender = tk.StringVar(value="Мастер")
        self.x = tk.StringVar(value="0")
        self.y = tk.StringVar(value="0")
        self.radius_m = tk.StringVar(value="0")
        self.type_name = tk.StringVar(value=editor_data.poi_pack.TYPES[0])
        self.x_label = ttk.Label(form, text="X")
        self.y_label = ttk.Label(form, text="Y")
        for row, (caption, var) in enumerate((("Название", self.name), ("Тип", self.type_name),
                                              ("Автор", self.sender), ("X", self.x),
                                              ("Y", self.y), ("Радиус, м", self.radius_m))):
            label = self.x_label if caption == "X" else self.y_label if caption == "Y" else ttk.Label(form, text=caption)
            label.grid(row=row, column=0, sticky="w", pady=3)
            if caption == "Тип":
                widget = ttk.Combobox(form, textvariable=var, state="readonly",
                                       values=editor_data.poi_pack.TYPES)
                self.types_combo = widget
                ttk.Button(form, text="Типы…", command=self._edit_types).grid(row=row, column=2, padx=3)
            else:
                widget = ttk.Entry(form, textvariable=var)
            widget.grid(row=row, column=1, sticky="ew", padx=(8, 0), pady=3)
            if caption == "Радиус, м":
                ttk.Button(form, text="Масштаб…", command=self._set_width).grid(row=row, column=2, padx=3)
            if caption == "Название":
                self.name_entry = widget
        ttk.Label(form, text="Комментарий (до 150 символов)").grid(row=6, column=0,
                                                                      columnspan=2, sticky="w")
        self.comment = tk.Text(form, width=24, height=4, wrap=tk.WORD)
        self.comment.grid(row=7, column=0, columnspan=2, sticky="ew")
        buttons = ttk.Frame(form)
        buttons.grid(row=8, column=0, columnspan=2, sticky="ew", pady=8)
        self.apply_btn = ttk.Button(buttons, text="Добавить / сохранить точку", command=self.apply)
        self.apply_btn.pack(side=tk.LEFT, padx=2)
        ttk.Button(buttons, text="Удалить точку", command=self.delete).pack(side=tk.LEFT, padx=2)
        self.points_panel = right
        self.geo_panel = self._build_geo_panel(main)
        self.geo_panel.grid_remove()
        self.status = tk.StringVar(value="Открой JPG 3:2 от 480×320 до 1281×854 или сохранённый проект.")
        ttk.Label(self, textvariable=self.status, wraplength=1050).pack(fill=tk.X, padx=12, pady=6)

    def _build_geo_panel(self, main):
        panel = ttk.Frame(main, padding=10)
        panel.columnconfigure(0, weight=1)
        panel.rowconfigure(2, weight=1)
        ttk.Label(panel, text="ГЕОПРИВЯЗКА · текущая карта",
                  font=("Arial", 11, "bold")).grid(row=0, column=0, sticky="w")
        self.geo_count = ttk.Label(panel, text="0/20 опорных точек")
        self.geo_count.grid(row=1, column=0, sticky="w", pady=(4, 0))
        self.geo_list = tk.Listbox(panel, height=7, exportselection=False)
        self.geo_list.grid(row=2, column=0, sticky="nsew", pady=(5, 10))
        self.geo_list.bind("<<ListboxSelect>>", self._geo_from_list)
        card = ttk.LabelFrame(panel, text="Опорная точка · WGS84", padding=9)
        card.grid(row=3, column=0, sticky="ew")
        card.columnconfigure(1, weight=1)
        self.geo_name = tk.StringVar()
        self.geo_x = tk.StringVar()
        self.geo_y = tk.StringVar()
        self.geo_lat = tk.StringVar()
        self.geo_lon = tk.StringVar()
        self.geo_x_label = ttk.Label(card, text="X")
        self.geo_y_label = ttk.Label(card, text="Y")
        for row, (caption, variable) in enumerate((
                ("Название", self.geo_name), ("X", self.geo_x), ("Y", self.geo_y),
                ("Широта", self.geo_lat), ("Долгота", self.geo_lon))):
            label = self.geo_x_label if caption == "X" else self.geo_y_label if caption == "Y" else ttk.Label(card, text=caption)
            label.grid(row=row, column=0, sticky="w", pady=3)
            entry = ttk.Entry(card, textvariable=variable)
            entry.grid(row=row, column=1, sticky="ew", padx=(8, 0), pady=3)
            if caption == "Широта":
                self.geo_lat_entry = entry
        ttk.Label(card, text="Кликни по карте, чтобы задать пиксель X/Y; затем введи координаты в десятичных градусах.",
                  wraplength=260).grid(row=5, column=0, columnspan=2, sticky="w", pady=(5, 2))
        buttons = ttk.Frame(card)
        buttons.grid(row=6, column=0, columnspan=2, sticky="ew", pady=8)
        ttk.Button(buttons, text="Добавить / сохранить", command=self.geo_apply).pack(side=tk.LEFT, padx=2)
        ttk.Button(buttons, text="Удалить", command=self.geo_delete).pack(side=tk.LEFT, padx=2)
        return panel

    def toggle_geo_mode(self):
        if self.busy or not self.project:
            return
        if not self._commit_form():
            return
        self.geo_mode = not getattr(self, "geo_mode", False)
        self.geo_selected = self.geo_pending = None
        if getattr(self, "geo_mode", False):
            self.points_panel.grid_remove()
            self.geo_panel.grid(row=0, column=1, sticky="nsew")
            self.geo_mode_btn.configure(text="Стартовые точки")
            self._geo_fill()
            self._geo_refresh()
            self.set_status("Геопривязка: кликни по карте, введи широту/долготу. Эти данные остаются только в .hzmap и не отправляются на ПДА.")
        else:
            self.geo_panel.grid_remove()
            self.points_panel.grid()
            self.geo_mode_btn.configure(text="Геопривязка")
            self._refresh_list()
            self.set_status("Режим стартовых точек.")

    def _geo_form_changed(self):
        if not self.project or self.geo_selected is None:
            return bool(self.geo_name.get().strip() or self.geo_lat.get().strip() or self.geo_lon.get().strip())
        anchors = self.map_set.tab(self.tab_id).anchors
        if not 0 <= self.geo_selected < len(anchors):
            return True
        anchor = anchors[self.geo_selected]
        return (self.geo_name.get() != anchor["name"] or self.geo_x.get() != str(anchor["x"]) or
                self.geo_y.get() != str(anchor["y"]) or self.geo_lat.get() != str(anchor["lat"]) or
                self.geo_lon.get() != str(anchor["lon"]))

    def _geo_fill(self, index=None):
        anchor = self.map_set.tab(self.tab_id).anchors[index] if index is not None and self.map_set else None
        self.geo_name.set(anchor["name"] if anchor else "")
        self.geo_x.set(str(anchor["x"] if anchor else self.geo_pending[0] if self.geo_pending else ""))
        self.geo_y.set(str(anchor["y"] if anchor else self.geo_pending[1] if self.geo_pending else ""))
        self.geo_lat.set(str(anchor["lat"]) if anchor else "")
        self.geo_lon.set(str(anchor["lon"]) if anchor else "")
        if self.project:
            self.geo_x_label.configure(text=f"X (0–{self.project.width - 1})")
            self.geo_y_label.configure(text=f"Y (0–{self.project.height - 1})")

    def _geo_refresh(self):
        if not self.map_set:
            return
        self._syncing_geo = True
        self.geo_list.delete(0, tk.END)
        anchors = self.map_set.tab(self.tab_id).anchors
        for i, anchor in enumerate(anchors, 1):
            self.geo_list.insert(tk.END, f"{i:02d}  {anchor['name']} · {anchor['lat']:.6f}, {anchor['lon']:.6f}")
        if self.geo_selected is not None and self.geo_selected < len(anchors):
            self.geo_list.selection_set(self.geo_selected)
            self.geo_list.see(self.geo_selected)
        self.geo_count.configure(text=f"{len(anchors)}/20 опорных точек")
        self._syncing_geo = False
        self._draw_points()

    def _geo_commit(self, explicit=False):
        if self.busy or not self.project:
            return False
        if (self.geo_selected is None and not self.geo_name.get().strip() and
                not self.geo_lat.get().strip() and not self.geo_lon.get().strip() and not explicit):
            return True
        try:
            try:
                anchor = {"name": self.geo_name.get().strip(), "x": int(self.geo_x.get()),
                          "y": int(self.geo_y.get()),
                          "lat": float(self.geo_lat.get().strip().replace(",", ".")),
                          "lon": float(self.geo_lon.get().strip().replace(",", "."))}
            except ValueError as exc:
                raise ValueError("Укажи название, целые пиксели X/Y и широту/долготу в десятичных градусах.") from exc
            anchors = self.map_set.tab(self.tab_id).anchors
            updated = anchors.copy()
            if self.geo_selected is None:
                updated.append(anchor)
            else:
                updated[self.geo_selected] = anchor
            updated = editor_data.validate_anchors(updated, self.project.width, self.project.height)
            if updated != anchors:
                self.map_set.tab(self.tab_id).anchors = updated
                self.geo_selected = len(updated) - 1 if self.geo_selected is None else self.geo_selected
                self.geo_pending = None
                self.dirty = True
                self._geo_fill(self.geo_selected)
                self._geo_refresh()
                self.set_status("Геопривязка сохранена в проекте. На ПДА она не передаётся.")
            return True
        except ValueError as exc:
            messagebox.showerror("Геопривязка", str(exc), parent=self)
            return False

    def geo_apply(self):
        if not self.busy:
            self._geo_commit(explicit=True)

    def geo_delete(self):
        if self.busy or self.geo_selected is None or not self.project:
            return
        if not messagebox.askyesno("Удалить привязку", "Удалить выбранную опорную точку?", parent=self):
            return
        anchors = self.map_set.tab(self.tab_id).anchors
        del anchors[self.geo_selected]
        self.geo_selected = self.geo_pending = None
        self._geo_fill()
        self._geo_refresh()
        self.dirty = True
        self.set_status("Геопривязка удалена. Сохрани .hzmap, чтобы закрепить изменение.")

    def _geo_select(self, index):
        if index is not None and index == self.geo_selected:
            return True
        if not self._geo_commit():
            self._geo_refresh()
            return False
        self.geo_selected = index
        self.geo_pending = None
        self._geo_fill(index)
        self._geo_refresh()
        return True

    def _geo_from_list(self, _event):
        if self._syncing_geo or not self.geo_list.curselection():
            return
        index = self.geo_list.curselection()[0]
        if self._geo_select(index):
            anchor = self.map_set.tab(self.tab_id).anchors[index]
            self.canvas.xview_moveto(max(0, (anchor["x"] * self.scale -
                self.canvas.winfo_width() / 2) / (self.project.width * self.scale)))
            self.canvas.yview_moveto(max(0, (anchor["y"] * self.scale -
                self.canvas.winfo_height() / 2) / (self.project.height * self.scale)))

    def set_status(self, text):
        self.status.set(text)

    def set_busy(self, busy):
        self.busy = busy
        self.upload_btn.config(state=tk.DISABLED if busy else tk.NORMAL)
        if self.upload_zip_btn:
            self.upload_zip_btn.config(state=tk.DISABLED if busy else tk.NORMAL)

    def _set_width(self):
        if self.busy or not self.map_set:
            return
        tab = self.map_set.tab(self.tab_id)
        width = simpledialog.askinteger("Масштаб карты",
                                        f"Ширина всей карты «{tab.name}» на местности, м.\n"
                                        "У всех зон на этой карте изменится размер на экране.",
                                        minvalue=1, maxvalue=1000000, initialvalue=tab.width_m or None,
                                        parent=self)
        if width and width != tab.width_m:
            tab.width_m = width
            self.dirty = True
            self._draw_points()
            self.set_status(f"Ширина карты {width} м. Радиус 0 отключает зону.")

    def _edit_types(self):
        if self.busy or not self.map_set or not self._commit_form():
            return
        dialog = tk.Toplevel(self)
        dialog.title("Справочник типов точек")
        dialog.transient(self.winfo_toplevel())
        fields = []
        ttk.Label(dialog, text="Пять кодов ПДА. Пустое поле удаляет свободный тип.").grid(
            row=0, columnspan=2, padx=12, pady=8)
        for code, name in enumerate(self.map_set.types):
            ttk.Label(dialog, text=f"ID {code}").grid(row=code+1, column=0, padx=8)
            field = ttk.Entry(dialog, width=35)
            field.insert(0, name or "")
            field.grid(row=code+1, column=1, padx=8, pady=3)
            fields.append(field)

        def save_types():
            try:
                names = [field.get().strip() or None for field in fields]
                self.map_set.replace_types(names)
            except ValueError as exc:
                messagebox.showerror("Справочник типов", str(exc), parent=dialog)
                return
            self.dirty = True
            self._fill_form(self.selected)
            dialog.destroy()

        ttk.Button(dialog, text="Отмена", command=dialog.destroy).grid(row=6, column=0, pady=8)
        ttk.Button(dialog, text="Сохранить", command=save_types).grid(row=6, column=1, pady=8)
        dialog.grab_set()

    def _form_changed(self):
        if not self.project:
            return False
        if self.selected is None:
            return bool(self.name.get().strip())
        point = self.project.points[self.selected]
        return (self.name.get() != point["name"] or self.sender.get() != point["sender"] or
                self.x.get() != str(point["x"]) or self.y.get() != str(point["y"]) or
                self.radius_m.get() != str(point.get("radius_m", 0)) or
                self.type_name.get() != self.map_set.types[point["type"]] or
                self.comment.get("1.0", "end-1c") != point["comment"])

    def _discard_ok(self):
        changed = self._geo_form_changed() if getattr(self, "geo_mode", False) else self._form_changed()
        return not (self.dirty or changed) or messagebox.askyesno(
            "Несохранённый проект", "Несохранённые изменения пропадут. Продолжить?", parent=self)

    def _set_project(self, project, path=None):
        if isinstance(project, editor_data.MapProject):
            project = editor_data.MapSetProject(project, panel=self.panel_combo.get())
        self.map_set = project
        self.project_path = path
        self.dirty = path is None
        self.panel_combo.set(project.panel)
        self.geo_selected = self.geo_pending = None
        self._activate_tab(0)

    def _refresh_tabs(self):
        if not self.map_set:
            return
        self.tabs_combo.config(values=[f"{t.id} — {t.name}" for t in self.map_set.tabs])
        index = next(i for i, tab in enumerate(self.map_set.tabs) if tab.id == self.tab_id)
        self.tabs_combo.current(index)
        self.preview_var.set(self.map_set.tab(self.tab_id).preview)
        self.next_id_label.config(text=f"Следующая точка: B{self.map_set.next_point_id:03d}")

    def _activate_tab(self, tab_id):
        self.tab_id = tab_id
        self.geo_selected = self.geo_pending = None
        self.project = self.map_set.tab(tab_id).project
        project = self.project
        self.x_label.config(text=f"X (0–{project.width - 1})")
        self.y_label.config(text=f"Y (0–{project.height - 1})")
        self.selected = None
        self.pending = None
        self.source = Image.open(io.BytesIO(project.image)).convert("RGB")
        self._fill_form(None)
        self._refresh_tabs()
        self._redraw_image()
        self._refresh_list()
        self._geo_fill()
        self._geo_refresh()
        out_w, out_h = editor_data.poi_pack.output_size(project.width, project.height)
        self.set_status(f"Карта ID {tab_id}: JPG {project.width}×{project.height}; на ПДА {out_w}×{out_h}. "
                        f"Всего точек: {self.map_set.point_count()}/50.")

    def select_tab(self, _event=None):
        if self.busy or not self.map_set:
            self._refresh_tabs()
            return
        index = self.tabs_combo.current()
        if not 0 <= index < len(self.map_set.tabs):
            return
        tab_id = self.map_set.tabs[index].id
        if tab_id == self.tab_id:
            return
        if not self._commit_form():
            self._refresh_tabs()
            return
        self._activate_tab(tab_id)

    def add_tab(self):
        if self.busy or not self.map_set or not self._commit_form():
            return
        if len(self.map_set.tabs) >= editor_data.data_update.MAX_TABS:
            messagebox.showerror("Карты", "Можно добавить не больше четырёх карт.", parent=self)
            return
        available = next((n for n in range(1, 256) if n not in self.map_set.used_tab_ids), None)
        if available is None:
            messagebox.showerror("Карты", "Свободных ID карт больше нет.", parent=self)
            return
        tab_id = simpledialog.askinteger("ID карты", "Постоянный ID новой карты (1–255). "
                                         "На всех ПДА для этой карты нужен один и тот же ID.",
                                         parent=self, minvalue=1, maxvalue=255, initialvalue=available)
        if tab_id is None:
            return
        name = simpledialog.askstring("Название", "Название новой карты / этажа:", parent=self)
        if name is None:
            return
        path = filedialog.askopenfilename(parent=self, title="JPG для новой карты",
                                          filetypes=[("JPEG", "*.jpg *.jpeg"), ("Все файлы", "*.*")])
        if not path:
            return
        try:
            project = editor_data.MapProject.from_jpg(path)
            if project.points and not messagebox.askyesno(
                    "Импорт точек", f"Рядом найден pois.txt ({len(project.points)} точек). "
                    "Им будут назначены новые глобальные ID. Добавить?", parent=self):
                return
            self.map_set.add_tab(tab_id, name.strip(), project)
            self.dirty = True
            self._activate_tab(tab_id)
        except (OSError, ValueError) as e:
            messagebox.showerror("Карта", str(e), parent=self)

    def rename_tab(self):
        if self.busy or not self.map_set:
            return
        tab = self.map_set.tab(self.tab_id)
        name = simpledialog.askstring("Название", "Новое название (ID не меняется):",
                                      initialvalue=tab.name, parent=self)
        if name is None:
            return
        try:
            self.map_set.rename_tab(tab.id, name.strip())
            self.dirty = True
            self._refresh_tabs()
        except ValueError as e:
            messagebox.showerror("Карта", str(e), parent=self)

    def remove_tab(self):
        if self.busy or not self.map_set:
            return
        if self.tab_id == 0:
            messagebox.showerror("Карта", "Основную карту ID 0 удалить нельзя.", parent=self)
            return
        if not self._commit_form():
            return
        tab = self.map_set.tab(self.tab_id)
        if not messagebox.askyesno("Удалить карту", f"Убрать «{tab.name}» и её стартовые точки из проекта? "
                                   "Собственные и принятые точки на ПДА останутся, но без этой вкладки "
                                   "не будут видны. ID повторно не используется.", parent=self):
            return
        self.map_set.remove_tab(tab.id)
        self.dirty = True
        self._activate_tab(0)

    def change_preview(self):
        if not self.map_set or self.busy:
            self._refresh_tabs()
            return
        tab = self.map_set.tab(self.tab_id)
        if tab.preview != self.preview_var.get():
            tab.preview = self.preview_var.get()
            self.dirty = True

    def change_panel(self, _event=None):
        if not self.map_set or self.busy:
            if self.map_set:
                self.panel_combo.set(self.map_set.panel)
            return
        if self.map_set.panel != self.panel_combo.get():
            self.map_set.panel = self.panel_combo.get()
            self.dirty = True

    def set_next_id(self):
        if self.busy or not self.map_set:
            return
        number = simpledialog.askinteger("Следующий ID", "Следующий номер B-точки можно увеличить, "
                                         "чтобы не пересечься с ранее использованными ID и могилами.",
                                         initialvalue=self.map_set.next_point_id, minvalue=1,
                                         maxvalue=editor_data.MapSetProject.MAX_POINT_ID, parent=self)
        if number is None:
            return
        try:
            self.map_set.set_next_point_id(number)
            self.dirty = True
            self._refresh_tabs()
        except ValueError as e:
            messagebox.showerror("ID точки", str(e), parent=self)

    def open_jpg(self):
        if self.busy or not self._discard_ok():
            return
        path = filedialog.askopenfilename(parent=self, title="Открой JPG 3:2 (от 480×320 до 1281×854)",
                                          filetypes=[("JPEG", "*.jpg *.jpeg"), ("Все файлы", "*.*")])
        if path:
            try:
                self._set_project(editor_data.MapProject.from_jpg(path))
            except (OSError, ValueError) as e:
                messagebox.showerror("Карта", str(e), parent=self)

    def open_project(self):
        if self.busy or not self._discard_ok():
            return
        path = filedialog.askopenfilename(parent=self, title="Открой проект карты",
                                          filetypes=[("Проект карты Horizon OS", "*.hzmap"), ("Все файлы", "*.*")])
        if path:
            try:
                self._set_project(editor_data.MapSetProject.load(path), path)
            except (OSError, ValueError) as e:
                messagebox.showerror("Проект", str(e), parent=self)

    def save_project(self):
        if self.busy or not self.project or not self._commit_form():
            return False
        path = self.project_path or filedialog.asksaveasfilename(
            parent=self, title="Сохранить редактируемый проект", defaultextension=".hzmap",
            filetypes=[("Проект карты Horizon OS", "*.hzmap")])
        if not path:
            return False
        try:
            self.map_set.save(path)
            self.project_path = path
            self.dirty = False
            self.set_status(f"Проект сохранён: {path}")
            return True
        except (OSError, ValueError) as e:
            messagebox.showerror("Проект", f"Не удалось сохранить: {e}", parent=self)
            return False

    def _redraw_image(self):
        self.canvas.delete("all")
        if self.source is None:
            return
        w, h = round(self.project.width * self.scale), round(self.project.height * self.scale)
        resized = self.source.resize((w, h), Image.Resampling.LANCZOS)
        self.photo = ImageTk.PhotoImage(resized, master=self.canvas)
        self.canvas.create_image(0, 0, image=self.photo, anchor="nw")
        self.canvas.configure(scrollregion=(0, 0, w, h))
        self._draw_points()

    def _draw_points(self):
        self.canvas.delete("points")
        self.canvas.delete("geo")
        if not self.project:
            return
        for index, p in enumerate(self.project.points):
            sx, sy = p["x"] * self.scale, p["y"] * self.scale
            if p.get("radius_m"):
                width_m = self.map_set.tab(self.tab_id).width_m
                if width_m and p["radius_m"] <= 2 * width_m:
                    r = p["radius_m"] * (self.project.width - 1) * self.scale / width_m
                    self.canvas.create_oval(sx-r, sy-r, sx+r, sy+r, outline=editor_data.COLORS[p["type"]],
                                            width=2, tags="points")
            r = 9 if index == self.selected else 7
            self.canvas.create_oval(sx-r, sy-r, sx+r, sy+r,
                                    fill=editor_data.COLORS[p["type"]],
                                    outline="white" if index == self.selected else "black",
                                    width=3 if index == self.selected else 2, tags="points")
        if self.selected is not None:
            p = self.project.points[self.selected]
            self.canvas.create_text(p["x"] * self.scale, p["y"] * self.scale - 17,
                                    text=p["name"], anchor="s", fill="white",
                                    font=("Courier New", 11, "bold"), tags="points")
        if self.pending is not None and not getattr(self, "geo_mode", False):
            sx, sy = (n * self.scale for n in self.pending)
            self.canvas.create_line(sx-9, sy, sx+9, sy, fill="white", width=2, tags="points")
            self.canvas.create_line(sx, sy-9, sx, sy+9, fill="white", width=2, tags="points")
        if getattr(self, "geo_mode", False) and self.map_set:
            for i, anchor in enumerate(self.map_set.tab(self.tab_id).anchors):
                sx, sy = anchor["x"] * self.scale, anchor["y"] * self.scale
                radius = 11 if i == self.geo_selected else 8
                self.canvas.create_polygon(sx, sy-radius, sx+radius, sy, sx, sy+radius, sx-radius, sy,
                                           fill="#09b80f", outline="white" if i == self.geo_selected else "#101c10",
                                           width=2, tags="geo")
                self.canvas.create_text(sx, sy, text=str(i + 1), fill="black",
                                        font=("Arial", 9, "bold"), tags="geo")
            if self.geo_pending:
                sx, sy = (n * self.scale for n in self.geo_pending)
                self.canvas.create_line(sx-11, sy, sx+11, sy, fill="#09b80f", width=2, tags="geo")
                self.canvas.create_line(sx, sy-11, sx, sy+11, fill="#09b80f", width=2, tags="geo")

    def _refresh_list(self):
        self._syncing_list = True
        self.listbox.delete(0, tk.END)
        if self.project:
            ids = self.map_set.tab(self.tab_id).point_ids
            for number, p in zip(ids, self.project.points):
                self.listbox.insert(tk.END, f"B{number:03d}  {p['name']}  ({p['x']}, {p['y']})")
            if self.selected is not None:
                self.listbox.selection_set(self.selected)
                self.listbox.see(self.selected)
        count = self.map_set.point_count() if self.map_set else 0
        self.count_label.config(text=f"Точки этой карты; всего {count}/50")
        self._syncing_list = False
        self._draw_points()

    def _fill_form(self, index):
        p = self.project.points[index] if index is not None and self.project else None
        self.name.set(p["name"] if p else "")
        names = self.map_set.types if self.map_set else editor_data.poi_pack.TYPES
        choices = [name for name in names if name]
        if hasattr(self, "types_combo"):
            self.types_combo.configure(values=choices)
        self.type_name.set(names[p["type"]] if p else choices[0])
        self.sender.set(p["sender"] if p else "Мастер")
        self.x.set(str(p["x"] if p else (self.pending[0] if self.pending else 0)))
        self.radius_m.set(str(p.get("radius_m", 0) if p else 0))
        self.y.set(str(p["y"] if p else (self.pending[1] if self.pending else 0)))
        self.comment.delete("1.0", tk.END)
        if p:
            self.comment.insert("1.0", p["comment"])

    def _form_point(self):
        try:
            x, y = int(self.x.get()), int(self.y.get())
            typ = self.map_set.types.index(self.type_name.get())
        except (ValueError, TypeError) as e:
            raise ValueError("координаты должны быть целыми числами, а тип — выбран из списка") from e
        try:
            radius = int(self.radius_m.get().strip() or "0")
        except ValueError as exc:
            raise ValueError("Радиус должен быть целым числом метров") from exc
        if radius and not self.map_set.tab(self.tab_id).width_m:
            raise ValueError("Сначала укажи ширину карты кнопкой «Масштаб…»")
        zone = {"radius_m": radius} if radius else {}
        return editor_data.validate_point({"x": x, "y": y, "type": typ, **zone,
                                           "name": self.name.get().strip(),
                                           "sender": self.sender.get().strip(),
                                           "comment": self.comment.get("1.0", "end-1c").strip()},
                                          self.project.width, self.project.height)

    def _commit_form(self, explicit=False):
        if getattr(self, "geo_mode", False):
            return self._geo_commit(explicit)
        if self.busy or not self.project:
            return False
        if self.selected is None and not self.name.get().strip() and not explicit:
            return True  # пустая карточка новой точки: нечего сохранять
        try:
            point = self._form_point()
            if self.selected is None:
                self.map_set.add_point(self.tab_id, point)
                self.selected = len(self.project.points) - 1
                self.pending = None
            elif point != self.project.points[self.selected]:
                self.project.replace(self.selected, point)
            else:
                return True
            self.dirty = True
            self._refresh_list()
            self._refresh_tabs()
            number = self.map_set.tab(self.tab_id).point_ids[self.selected]
            self.set_status(f"Точка B{number:03d} сохранена. Проект можно сохранить или залить на ПДА.")
            return True
        except ValueError as e:
            messagebox.showerror("Точка", str(e), parent=self)
            return False

    def apply(self):
        self._commit_form(explicit=True)

    def delete(self):
        if not self.project or self.selected is None or self.busy:
            return
        if not messagebox.askyesno("Удалить стартовую точку", "Удалить выбранную точку из проекта?",
                                   parent=self):
            return
        self.map_set.remove_point(self.tab_id, self.selected)
        self.selected = None
        self.pending = None
        self.dirty = True
        self._fill_form(None)
        self._refresh_list()

    def _select(self, index):
        if index == self.selected:
            return True
        if not self._commit_form():
            self._refresh_list()  # вернуть подсветку при ошибке в форме
            return False
        self.selected = index
        self.pending = None
        self._fill_form(index)
        self._refresh_list()
        return True

    def from_list(self, _event):
        if self._syncing_list or not self.project or not self.listbox.curselection():
            return
        self._select(self.listbox.curselection()[0])

    def _map_pos(self, event):
        if not self.project:
            return None
        px = round(self.canvas.canvasx(event.x) / self.scale)
        py = round(self.canvas.canvasy(event.y) / self.scale)
        if 0 <= px < self.project.width and 0 <= py < self.project.height:
            return px, py
        return None

    def _hit(self, xy):
        if not xy or not self.project:
            return None
        radius = max(12, round(14 / self.scale))
        near = [(abs(p["x"] - xy[0]) ** 2 + abs(p["y"] - xy[1]) ** 2, i)
                for i, p in enumerate(self.project.points)]
        return min((pair for pair in near if pair[0] <= radius * radius), default=(0, None))[1]

    def press(self, event):
        if self.busy:
            return
        xy = self._map_pos(event)
        if getattr(self, "geo_mode", False):
            if not xy:
                return
            anchors = self.map_set.tab(self.tab_id).anchors
            radius = max(12, round(14 / self.scale))
            hits = [((a["x"] - xy[0]) ** 2 + (a["y"] - xy[1]) ** 2, i)
                    for i, a in enumerate(anchors)]
            index = min((pair for pair in hits if pair[0] <= radius ** 2), default=(0, None))[1]
            if self._geo_select(index) and index is None:
                self.geo_pending = xy
                self._geo_fill()
                self._draw_points()
                self.set_status(f"Опорная точка: пиксель X={xy[0]}, Y={xy[1]}. Введи широту и долготу.")
            return
        if not xy:
            return
        index = self._hit(xy)
        self.drag_index = None
        self.dragged = False
        if index is not None:
            if self._select(index):
                self.drag_index = index
        elif self._select(None):
            self.pending = xy
            self._fill_form(None)
            self._refresh_list()
            self.set_status(f"Место: x{xy[0]}, y{xy[1]}. Заполни карточку и нажми «Добавить / сохранить». ")

    def motion(self, event):
        if getattr(self, "geo_mode", False):
            return
        if self.busy or self.drag_index is None or not self.project:
            return
        xy = self._map_pos(event)
        if not xy:
            return
        p = self.project.points[self.drag_index]
        if (p["x"], p["y"]) != xy:
            p["x"], p["y"] = xy
            self.x.set(str(xy[0]))
            self.y.set(str(xy[1]))
            self.dragged = True
            self.dirty = True
            self._draw_points()

    def release(self, _event):
        if getattr(self, "geo_mode", False):
            return
        if self.dragged:
            self._refresh_list()
        self.drag_index = None
        self.dragged = False

    def double_click(self, event):
        if self.busy:
            return
        if getattr(self, "geo_mode", False):
            self.press(event)
            self.geo_lat_entry.focus_set()
            return
        xy = self._map_pos(event)
        if xy and self._hit(xy) is None and self._select(None):
            self.pending = xy
            self._fill_form(None)
            self._refresh_list()
            self.name_entry.focus_set()

    def zoom(self, direction):
        steps = (0.5, 0.75, 1.0, 1.5, 2.0)
        i = min(range(len(steps)), key=lambda idx: abs(steps[idx] - self.scale))
        nxt = max(0, min(len(steps)-1, i + direction))
        if nxt == i or not self.project:
            return
        cx = (self.canvas.canvasx(0) + self.canvas.winfo_width() / 2) / self.scale
        cy = (self.canvas.canvasy(0) + self.canvas.winfo_height() / 2) / self.scale
        self.scale = steps[nxt]
        self._redraw_image()
        full_w, full_h = self.project.width * self.scale, self.project.height * self.scale
        self.canvas.xview_moveto(max(0, (cx * self.scale - self.canvas.winfo_width()/2) / full_w))
        self.canvas.yview_moveto(max(0, (cy * self.scale - self.canvas.winfo_height()/2) / full_h))

    def export_zip(self):
        if self.busy or not self.project or not self._commit_form():
            return
        partition = filedialog.askopenfilename(parent=self, title="Таблица разделов целевой прошивки (partitions.bin)",
                                                filetypes=[("Таблица разделов", "*.bin"), ("Все файлы", "*.*")])
        if not partition:
            return
        dest = filedialog.asksaveasfilename(parent=self, title="Сохранить ZIP данных", defaultextension=".zip",
                                            filetypes=[("ZIP данных", "*.zip")])
        if not dest:
            return
        self.set_busy(True)
        self.set_status("Подготовка и проверка ZIP данных…")
        self.update_idletasks()
        try:
            out = editor_data.export_project(self.map_set, partition, dest)
            self.set_status(f"ZIP данных готов: {out}")
            messagebox.showinfo("ZIP данных", f"Пакет создан: {out}\n\n"
                                "Свободное место с пользовательскими файлами проверяется при установке.", parent=self)
        except (OSError, ValueError) as e:
            self.set_status("Пакет не создан.")
            messagebox.showerror("ZIP данных", str(e), parent=self)
        finally:
            self.set_busy(False)

    def upload(self):
        if self.busy or not self.project or not self._commit_form():
            return
        if not messagebox.askyesno("Отправить на ПДА",
                                   "Заменить карты и ВСЕ стартовые точки на подключённом ПДА? "
                                   "Сервисный Центр определит размер панели и сохранит резервную копию данных.", parent=self):
            return
        self.on_upload(self.map_set.snapshot())

    def confirm_close(self):
        if self.busy:
            messagebox.showwarning("Идёт запись", "Дождись окончания записи на ПДА.", parent=self)
            return False
        return self._discard_ok()
