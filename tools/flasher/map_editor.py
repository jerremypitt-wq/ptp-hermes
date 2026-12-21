#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Map Studio child window: multi-map projects, POIs and WGS84 anchors."""
import io
from pathlib import Path
import queue
import threading
import tkinter as tk
from tkinter import filedialog, messagebox, simpledialog, ttk

from PIL import Image, ImageColor, ImageDraw, ImageTk

import editor_data
import map_capacity


class MapEditor(tk.Frame):
    """До четырёх JPG и 50 стартовых точек; пользовательские файлы не трогает."""

    def __init__(self, parent, on_upload, on_upload_zip=None):
        super().__init__(parent, bg=ttk.Style(parent).lookup("TFrame", "background") or "#0e151b",
                         highlightthickness=0, borderwidth=0)
        self.detect_panel = lambda: None
        self.profile_types = lambda: None
        self.vertices = []
        self.vertex_drag = None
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
        bar = ttk.Frame(self, padding=(9, 12, 9, 8))
        bar.pack(fill=tk.X)
        ttk.Button(bar, text="Открыть JPG", command=self.open_jpg).pack(side=tk.LEFT, padx=3)
        ttk.Button(bar, text="Открыть проект", command=self.open_project).pack(side=tk.LEFT, padx=3)
        ttk.Button(bar, text="Сохранить проект", command=self.save_project).pack(side=tk.LEFT, padx=3)
        ttk.Button(bar, text="−", width=3, command=lambda: self.zoom(-1)).pack(side=tk.LEFT, padx=8)
        ttk.Button(bar, text="+", width=3, command=lambda: self.zoom(1)).pack(side=tk.LEFT)
        self.upload_btn = ttk.Button(bar, text="Загрузить на ПДА", style="Primary.TButton", command=self.upload)
        self.upload_btn.pack(side=tk.RIGHT, padx=3)
        self.upload_zip_btn = None
        if self.on_upload_zip:
            self.upload_zip_btn = ttk.Button(bar, text="Установить ZIP…", command=self.on_upload_zip)
            self.upload_zip_btn.pack(side=tk.RIGHT, padx=3)

        maps = ttk.Frame(self, padding=(12, 0, 9, 8))
        maps.pack(fill=tk.X)
        ttk.Label(maps, text="Карта / этаж:").pack(side=tk.LEFT, padx=(0, 4))
        self.tabs_combo = ttk.Combobox(maps, state="readonly", width=24)
        self.tabs_combo.pack(side=tk.LEFT, padx=2)
        self.tabs_combo.bind("<<ComboboxSelected>>", self.select_tab)
        ttk.Button(maps, text="+ карта", command=self.add_tab).pack(side=tk.LEFT, padx=2)
        extra = ttk.Menubutton(maps, text="Ещё")
        menu = tk.Menu(extra, tearoff=False)
        extra.configure(menu=menu)
        for title, action in (("Переименовать карту", self.rename_tab), ("Удалить карту…", self.remove_tab),
                              ("Следующий ID…", self.set_next_id), ("Экспорт ZIP…", self.export_zip),
                              ("Типы из профиля…", self._import_types),
                              ("Проверить копию LittleFS…", self.check_backup)):
            menu.add_command(label=title, command=action)
        extra.pack(side=tk.RIGHT, padx=3)
        self.preview_var = tk.BooleanVar(value=False)
        ttk.Checkbutton(maps, text="Обзор 1×", variable=self.preview_var,
                        command=self.change_preview).pack(side=tk.LEFT, padx=6)

        self.next_id_label = ttk.Label(maps, text="")
        self.next_id_label.pack(side=tk.LEFT, padx=6)
        self.geo_mode_btn = ttk.Button(maps, text="Геопривязка", command=self.toggle_geo_mode)
        self.geo_mode_btn.pack(side=tk.RIGHT, padx=4)
        ttk.Label(self, text="Щелчок — выбрать или поставить точку. Правая кнопка — сдвиг. "
                  "Ctrl + колесо — масштаб. Панель определяется по USB.",
                  style="Muted.TLabel", wraplength=740).pack(fill=tk.X, padx=12)
        main = ttk.Frame(self, padding=(12, 10, 12, 2))
        main.pack(fill=tk.BOTH, expand=True)
        main.columnconfigure(0, weight=4)
        main.columnconfigure(1, weight=2)
        main.rowconfigure(0, weight=1)

        frame = ttk.Frame(main)
        frame.grid(row=0, column=0, sticky="nsew", padx=(0, 12))
        frame.rowconfigure(0, weight=1)
        frame.columnconfigure(0, weight=1)
        self.canvas = tk.Canvas(frame, bg="#0d141a", width=290, height=240, highlightthickness=0, cursor="crosshair")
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
        self.count_label = ttk.Label(right, text="Стартовые точки (0/50)", style="Section.TLabel")
        self.count_label.grid(row=0, column=0, sticky="w")
        self.listbox = tk.Listbox(right, height=4, exportselection=False)
        self.listbox.grid(row=1, column=0, sticky="nsew", pady=(6, 12))
        right.rowconfigure(1, weight=1)
        self.listbox.bind("<<ListboxSelect>>", self.from_list)

        form = ttk.LabelFrame(right, text="Карточка стартовой точки", padding=10)
        form.grid(row=2, column=0, sticky="ew")
        form.columnconfigure(1, weight=1)
        self.name = tk.StringVar()
        self.sender = tk.StringVar(value="Мастер")
        self.x = tk.StringVar(value="0")
        self.y = tk.StringVar(value="0")
        self.type_name = tk.StringVar(value=editor_data.poi_pack.TYPES[0])
        self.kind = tk.StringVar(value="Точка")
        ttk.Label(form, text="Вид").grid(row=0, column=0, sticky="w")
        kind = ttk.Combobox(form, textvariable=self.kind, state="readonly", values=("Точка", "Площадь"))
        kind.grid(row=0, column=1, sticky="ew", padx=(8, 0))
        kind.bind("<<ComboboxSelected>>", self._change_kind)
        ttk.Button(form, text="Новая", command=self._new_object).grid(row=0, column=2, padx=(8, 0))
        self.xy_fields = []
        self.x_label = ttk.Label(form, text="X")
        self.y_label = ttk.Label(form, text="Y")
        for row, (caption, var) in enumerate((("Название", self.name), ("Тип", self.type_name),
                                              ("Автор", self.sender), ("X", self.x),
                                              ("Y", self.y)), start=1):
            label = self.x_label if caption == "X" else self.y_label if caption == "Y" else ttk.Label(form, text=caption)
            label.grid(row=row, column=0, sticky="w", pady=3)
            if caption == "Тип":
                widget = ttk.Combobox(form, textvariable=var, state="readonly",
                                       values=editor_data.poi_pack.TYPES)
                self.types_combo = widget
                widget.bind("<<ComboboxSelected>>", lambda _e: self._draw_points())
                ttk.Button(form, text="Типы…", command=self._edit_types).grid(row=row, column=2, padx=(8, 0))
            else:
                widget = ttk.Entry(form, textvariable=var)
            widget.grid(row=row, column=1, columnspan=1 if caption == "Тип" else 2,
                        sticky="ew", padx=(8, 0), pady=3)
            if caption in ("X", "Y"):
                self.xy_fields.extend((label, widget))
            if caption == "Название":
                self.name_entry = widget
        self.area_box = ttk.Frame(form)
        self.area_box.grid(row=4, column=0, columnspan=3, rowspan=2, sticky="ew")
        self.area_box.columnconfigure(0, weight=1)
        self.vertex_text = tk.StringVar()
        ttk.Label(self.area_box, textvariable=self.vertex_text, wraplength=320).grid(row=0, column=0, sticky="w")
        ttk.Button(self.area_box, text="Отменить вершину", command=self._undo_vertex).grid(row=0, column=1)
        self.area_box.grid_remove()
        ttk.Label(form, text="Комментарий (до 150 символов)").grid(row=6, column=0,
                                                                      columnspan=2, sticky="w")
        self.comment = tk.Text(form, width=24, height=2, wrap=tk.WORD, padx=6, pady=4, font="TkTextFont")
        self.comment.grid(row=7, column=0, columnspan=3, sticky="ew", pady=(4, 0))
        buttons = ttk.Frame(form)
        buttons.grid(row=8, column=0, columnspan=3, sticky="e", pady=(8, 0))
        self.apply_btn = ttk.Button(buttons, text="Сохранить", command=self.apply)
        self.apply_btn.pack(side=tk.RIGHT)
        ttk.Button(buttons, text="Удалить", command=self.delete).pack(side=tk.RIGHT, padx=(0, 8))
        self.points_panel = right
        self.geo_panel = self._build_geo_panel(main)
        self.geo_panel.grid_remove()
        self.status = tk.StringVar(value="Открой JPG 3:2 от 480×320 до 1281×854 или сохранённый проект.")
        ttk.Label(self, textvariable=self.status, wraplength=740, style="Muted.TLabel").pack(fill=tk.X, padx=12, pady=8)

    def _build_geo_panel(self, main):
        panel = ttk.Frame(main, padding=10)
        panel.columnconfigure(0, weight=1)
        panel.rowconfigure(2, weight=1)
        ttk.Label(panel, text="Геопривязка карты",
                  style="Section.TLabel").grid(row=0, column=0, sticky="w")
        self.geo_count = ttk.Label(panel, text="0/20 опорных точек")
        self.geo_count.grid(row=1, column=0, sticky="w", pady=(4, 0))
        self.geo_list = tk.Listbox(panel, height=7, exportselection=False)
        self.geo_list.grid(row=2, column=0, sticky="nsew", pady=(5, 10))
        self.geo_list.bind("<<ListboxSelect>>", self._geo_from_list)
        card = ttk.LabelFrame(panel, text="Опорная точка · WGS84", padding=10)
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

    def _new_object(self):
        if self.busy or not self.project:
            return
        if self._form_changed() and not messagebox.askyesno("Новая карточка", "Сбросить несохранённые поля?", parent=self):
            return
        self.selected = self.pending = None
        self._fill_form(None)
        self._refresh_list()

    def _change_kind(self, _event=None):
        if not self.project:
            self.kind.set("Точка")
            return
        if self.kind.get() == "Площадь":
            if not self.vertices and self.pending:
                self.vertices = [list(self.pending)]
            self.set_status("Отметьте по контуру 3–6 вершин. Перетащите вершину для исправления.")
        else:
            self.vertices = []
        self._show_kind()
        self._draw_points()

    def _show_kind(self):
        area = self.kind.get() == "Площадь"
        for widget in self.xy_fields:
            widget.grid_remove() if area else widget.grid()
        if area:
            self._sync_vertices()
            self.area_box.grid()
        else:
            self.area_box.grid_remove()

    def _sync_vertices(self):
        self.vertex_text.set(f"Вершин {len(self.vertices)} из 6" if self.vertices else "Отметьте 3–6 вершин на карте")
        if self.vertices:
            self.x.set(str(self.vertices[0][0]))
            self.y.set(str(self.vertices[0][1]))

    def _undo_vertex(self):
        if not self.busy and self.vertices:
            self.vertices.pop()
            self._sync_vertices()
            self._draw_points()

    def _place_vertex(self, xy):
        self.vertex_drag = None
        for i, (x, y) in enumerate(self.vertices):
            if ((xy[0]-x)**2 + (xy[1]-y)**2) * self.scale**2 <= 7**2:
                self.vertex_drag = i
                return
        if len(self.vertices) == 6:
            self.set_status("Уже 6 вершин. Перетащите существующую или отмените последнюю.")
            return
        self.vertices.append(list(xy))
        self._sync_vertices()
        self._draw_points()

    def _draw_area(self, vertices, code, editing):
        if not vertices:
            return
        coords = [v*self.scale for xy in vertices for v in xy]
        color = editor_data.COLORS[code]
        if len(vertices) >= 3:
            self.canvas.create_polygon(*coords, outline=color, fill="",
                                       width=2, tags="points")
        elif len(vertices) == 2:
            self.canvas.create_line(*coords, fill=color, width=2, tags="points")
        if editing:
            for i, (x,y) in enumerate(vertices, 1):
                x, y = x*self.scale, y*self.scale
                self.canvas.create_oval(x-9, y-9, x+9, y+9, fill="#10171d", outline=color, tags="points")
                self.canvas.create_text(x, y, text=str(i), fill="white", tags="points")

    def _form_changed(self):
        if not self.project:
            return False
        if self.selected is None:
            return bool(self.name.get().strip() or getattr(self, "vertices", []))
        point = self.project.points[self.selected]
        return (getattr(self, "vertices", []) != point.get("vertices", []) or
                self.name.get() != point["name"] or self.sender.get() != point["sender"] or
                self.x.get() != str(point["x"]) or self.y.get() != str(point["y"]) or
                self.type_name.get() != self.map_set.types[point["type"]] or
                self.comment.get("1.0", "end-1c") != point["comment"])

    def _discard_ok(self):
        changed = self._geo_form_changed() if getattr(self, "geo_mode", False) else self._form_changed()
        return not (self.dirty or changed) or messagebox.askyesno(
            "Несохранённый проект", "Несохранённые изменения пропадут. Продолжить?", parent=self)

    def _set_project(self, project, path=None):
        if isinstance(project, editor_data.MapProject):
            project = editor_data.MapSetProject(project, panel=self.detect_panel() or "35")
            names = self.profile_types()
            if names:
                project.replace_types(names)
        self.map_set = project
        self.project_path = path
        self.dirty = path is None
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

    def _import_types(self):
        if self.busy or not self.map_set or not self._commit_form():
            return
        try:
            names = self.profile_types()
        except ValueError as exc:
            messagebox.showerror("Типы точек", str(exc), parent=self)
            return
        if not names:
            messagebox.showinfo("Типы точек", "В профиле нет своего справочника.", parent=self)
            return
        if not messagebox.askyesno("Типы точек", "Применить названия профиля ко всем картам проекта?", parent=self):
            return
        try:
            self.map_set.replace_types(names)
        except ValueError as exc:
            messagebox.showerror("Типы точек", str(exc), parent=self)
            return
        self.dirty = True
        self._fill_form(self.selected)
        self._refresh_list()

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
        self._base_image = resized
        self._painted_areas = ()
        self.photo = ImageTk.PhotoImage(resized, master=self.canvas)
        self.canvas.create_image(0, 0, image=self.photo, anchor="nw")
        self.canvas.configure(scrollregion=(0, 0, w, h))
        self._draw_points()

    def _draw_points(self):
        self.canvas.delete("points")
        self.canvas.delete("geo")
        if not self.project:
            return
        area = self.kind.get() == "Площадь" and not self.geo_mode
        polygons = [(p["type"], tuple(map(tuple,p["vertices"]))) for i,p in enumerate(self.project.points)
                    if p.get("vertices") and (i != self.selected or self.geo_mode)]
        if area and len(self.vertices) >= 3:
            polygons.append((self.map_set.types.index(self.type_name.get()), tuple(map(tuple,self.vertices))))
        signature = tuple(polygons)
        if self.photo and signature != self._painted_areas:
            layer = self._base_image.copy()
            draw = ImageDraw.Draw(layer, "RGBA")
            for code, vertices in polygons:
                draw.polygon([(round(x*self.scale), round(y*self.scale)) for x,y in vertices],
                             fill=ImageColor.getrgb(editor_data.COLORS[code]) + (128,))
            self.photo.paste(layer)
            self._painted_areas = signature
        for index, p in enumerate(self.project.points):
            if index != self.selected or self.geo_mode:
                self._draw_area(p.get("vertices"), p["type"], False)
        if area:
            editing = (self.selected is None or
                       self.vertices != self.project.points[self.selected].get("vertices"))
            self._draw_area(self.vertices, self.map_set.types.index(self.type_name.get()), editing)
        for index, p in enumerate(self.project.points):
            is_area = area if index == self.selected and not self.geo_mode else bool(p.get("vertices"))
            if is_area:
                continue
            sx, sy = p["x"] * self.scale, p["y"] * self.scale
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
        if self.pending is not None and not area and not getattr(self, "geo_mode", False):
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
                detail = "· Площадь" if p.get("vertices") else f"({p['x']}, {p['y']})"
                self.listbox.insert(tk.END, f"B{number:03d}  {p['name']}  {detail}")
            if self.selected is not None:
                self.listbox.selection_set(self.selected)
                self.listbox.see(self.selected)
        count = self.map_set.point_count() if self.map_set else 0
        self.count_label.config(text=f"Точки этой карты; всего {count}/50")
        self._syncing_list = False
        self._draw_points()

    def _fill_form(self, index):
        p = self.project.points[index] if index is not None and self.project else None
        self.vertex_drag = None
        self.vertices = [list(v) for v in p.get("vertices", [])] if p else []
        self.kind.set("Площадь" if self.vertices else "Точка")
        self._show_kind()
        self.name.set(p["name"] if p else "")
        names = self.map_set.types if self.map_set else editor_data.poi_pack.TYPES
        choices = [name for name in names if name]
        if hasattr(self, "types_combo"):
            self.types_combo.configure(values=choices)
        self.type_name.set(names[p["type"]] if p else choices[0])
        self.sender.set(p["sender"] if p else "Мастер")
        self.x.set(str(p["x"] if p else (self.pending[0] if self.pending else 0)))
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
        area = {"vertices": [v[:] for v in self.vertices]} if self.kind.get() == "Площадь" else {}
        return editor_data.validate_point({"x": x, "y": y, "type": typ, **area,
                                           "name": self.name.get().strip(),
                                           "sender": self.sender.get().strip(),
                                           "comment": self.comment.get("1.0", "end-1c").strip()},
                                          self.project.width, self.project.height)

    def _commit_form(self, explicit=False):
        if getattr(self, "geo_mode", False):
            return self._geo_commit(explicit)
        if self.busy or not self.project:
            return False
        if self.selected is None and not self.name.get().strip() and not getattr(self, "vertices", []) and not explicit:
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

    @staticmethod
    def _inside_area(xy, vertices):
        """Even-odd rule including boundary taps, as on the PDA."""
        x, y = xy
        inside = False
        ax, ay = vertices[-1]
        for bx, by in vertices:
            side = (bx-ax)*(y-ay) - (by-ay)*(x-ax)
            if not side and min(ax, bx) <= x <= max(ax, bx) and min(ay, by) <= y <= max(ay, by):
                return True
            if (ay > y) != (by > y) and (side > 0) == (by > ay):
                inside = not inside
            ax, ay = bx, by
        return inside

    def _hit(self, xy):
        if not xy or not self.project:
            return None
        radius = max(12, round(14 / self.scale))
        nearest = radius * radius + 1
        marker = inside = None
        for i, p in enumerate(self.project.points):
            if p.get("vertices"):
                if self._inside_area(xy, p["vertices"]):
                    inside = i
                continue
            distance = (p["x"] - xy[0])**2 + (p["y"] - xy[1])**2
            if distance < nearest:
                nearest, marker = distance, i
        return marker if marker is not None else inside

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
        if self.kind.get() == "Площадь":
            self._place_vertex(xy)
            return
        index = self._hit(xy)
        self.drag_index = None
        self.dragged = False
        if index is not None:
            if self._select(index) and self.kind.get() == "Точка":
                self.drag_index = index
        elif self._select(None):
            self.pending = xy
            self._fill_form(None)
            self._refresh_list()
            self.set_status(f"Место: x{xy[0]}, y{xy[1]}. Заполни карточку и нажми «Добавить / сохранить». ")

    def motion(self, event):
        if getattr(self, "geo_mode", False):
            return
        if not self.busy and self.vertex_drag is not None and self.kind.get() == "Площадь":
            xy = self._map_pos(event)
            if xy:
                self.vertices[self.vertex_drag] = list(xy)
                self._sync_vertices()
                self._draw_points()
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
        self.vertex_drag = None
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
        if self.kind.get() == "Площадь":
            return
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

    def check_backup(self):
        from tkinter import scrolledtext

        if self.busy or (self.map_set and not self._commit_form()):
            return
        filename = filedialog.askopenfilename(
            parent=self, title="Проверка без записи на ПДА", initialdir=Path.home() / "Documents" / "HorizonBackups",
            filetypes=[("Резервная копия LittleFS", "*.bin")])
        if not filename:
            return
        project = self.map_set.snapshot() if self.map_set else None
        if project:
            project.panel = self.detect_panel() or project.panel
        window = tk.Toplevel(self)
        window.title("Вместимость карт · проверка копии")
        window.transient(self.winfo_toplevel())
        frame = ttk.Frame(window, padding=14)
        frame.pack(fill=tk.BOTH, expand=True)
        ttk.Label(frame, text="Проверка сохранённой копии без подключения к ПДА").pack(anchor="w")
        report = scrolledtext.ScrolledText(frame, wrap=tk.WORD, width=74, height=21, padx=12, pady=8,
                                            bg="#10171d", fg="#e0eeee", relief="flat", font="TkDefaultFont")
        report.pack(fill=tk.BOTH, expand=True, pady=12)
        report.insert("1.0", "Проверяю копию LittleFS…")
        report.configure(state=tk.DISABLED)
        ttk.Button(frame, text="Закрыть", command=window.destroy).pack(side=tk.RIGHT)
        copy_btn = ttk.Button(frame, text="Копировать отчёт", state=tk.DISABLED)
        copy_btn.pack(side=tk.RIGHT, padx=8)
        window.grab_set()
        results = queue.Queue(maxsize=1)

        def run():
            try:
                results.put(map_capacity.backup_report(filename, project))
            except Exception as error:
                # Do not copy paths, user data or backend exception text to the report.
                results.put(f"Проверка не завершена ({type(error).__name__}). "
                            "Выбери целую копию раздела LittleFS в формате BIN.")

        def finish():
            try:
                text = results.get_nowait()
            except queue.Empty:
                window.after(60, finish)
                return
            report.configure(state=tk.NORMAL)
            report.delete("1.0", tk.END)
            report.insert("1.0", text)
            report.configure(state=tk.DISABLED)

            def copy_report():
                self.clipboard_clear()
                self.clipboard_append(text)
                copy_btn.configure(text="Скопировано")

            copy_btn.configure(state=tk.NORMAL, command=copy_report)

        threading.Thread(target=run, daemon=True).start()
        window.after(60, finish)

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
            snapshot = self.map_set.snapshot()
            snapshot.panel = self.detect_panel() or snapshot.panel
            out = editor_data.export_project(snapshot, partition, dest)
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
