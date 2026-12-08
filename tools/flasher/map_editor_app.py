#!/usr/bin/env python3
"""Legacy standalone developer entrypoint. The product GUI embeds MapEditor via flasher_gui.py."""
import contextlib
import queue
import sys
import threading
import tkinter as tk
from tkinter import messagebox, ttk

import editor_data
import flasher
from desktop_theme import apply_dark, BG
from map_editor import MapEditor


class EditorApp(tk.Tk):
    def __init__(self, scan_ports=True):
        super().__init__()
        apply_dark(self)
        self.withdraw()
        self.events = queue.Queue()
        self.worker = None
        self.editor = MapEditor(self, self.start_upload)
        self.editor.pack(fill=tk.BOTH, expand=True)
        self.editor.configure(background=BG)
        self.editor.bind("<Destroy>", self._closed, add="+")
        connection = ttk.Frame(self.editor, padding=8)
        connection.pack(fill=tk.X, before=self.editor.winfo_children()[0])
        ttk.Label(connection, text="Порт ПДА:").pack(side=tk.LEFT)
        self.port = ttk.Combobox(connection, state="readonly", width=30)
        self.port.pack(side=tk.LEFT, padx=6)
        self.refresh = ttk.Button(connection, text="Обновить порты", command=self.refresh_ports)
        self.refresh.pack(side=tk.LEFT)
        ttk.Label(connection, text="Скорость:").pack(side=tk.LEFT, padx=(16, 4))
        self.baud = ttk.Combobox(connection, state="readonly", values=(115200, 460800, 921600), width=10)
        self.baud.set("115200")
        self.baud.pack(side=tk.LEFT)
        if scan_ports:
            self.refresh_ports()
        self.after(100, self.poll)

    def destroy(self):
        if getattr(self, "_destroying", False):
            return
        self._destroying = True
        super().destroy()

    def _closed(self, event):
        if event.widget is self.editor:
            self.destroy()

    def refresh_ports(self):
        ports, error = flasher.list_serial_ports()
        selected = self.port.get()
        values = [p.device for p in ports]
        self.port.configure(values=values)
        self.port.set(selected if selected in values else (values[0] if len(values) == 1 else ""))
        self.editor.set_status(error or ("Выбери порт ПДА." if values else "COM-порты не найдены."))

    def start_upload(self, project):
        if self.worker and self.worker.is_alive():
            return
        port = self.port.get()
        if not port:
            messagebox.showerror("Порт ПДА", "Выбери COM-порт перед записью.", parent=self.editor)
            return
        baud = int(self.baud.get())
        self.editor.set_busy(True)
        self.port.configure(state="disabled")
        self.baud.configure(state="disabled")
        self.refresh.configure(state="disabled")
        self.editor.set_status("Подготовка и резервное копирование…")

        def work():
            # esptool can print even inside a --windowed executable, whose
            # sys.stdout is None. All Tk work remains on the main thread.
            class Output:
                def write(_self, text):
                    return len(text)
                def flush(_self):
                    pass
            try:
                with contextlib.redirect_stdout(Output()), contextlib.redirect_stderr(Output()):
                    backup = editor_data.upload_project(
                        project, port, baud,
                        progress=lambda text: self.events.put(("stage", text)),
                    )
                self.events.put(("done", True, f"Карты и точки записаны. Резервная копия: {backup}"))
            except Exception as error:
                self.events.put(("done", False, str(error)))

        self.worker = threading.Thread(target=work, daemon=True)
        self.worker.start()

    def poll(self):
        try:
            while True:
                event = self.events.get_nowait()
                if event[0] == "stage":
                    self.editor.set_status(event[1])
                else:
                    _, ok, text = event
                    self.editor.set_busy(False)
                    self.port.configure(state="readonly")
                    self.baud.configure(state="readonly")
                    self.refresh.configure(state="normal")
                    self.editor.set_status(text)
                    dialog = messagebox.showinfo if ok else messagebox.showerror
                    dialog("Запись карт" if ok else "Ошибка записи", text, parent=self.editor)
        except queue.Empty:
            pass
        self.after(100, self.poll)


def main():
    app = None
    try:
        testing = sys.argv[1:] == ["--self-test"]
        app = EditorApp(scan_ports=not testing)
        if testing:
            import gui_smoke
            gui_smoke.run(app)
        else:
            app.mainloop()
        return 0
    except Exception:
        import os
        import tempfile
        import traceback
        details = traceback.format_exc()
        fd, path = tempfile.mkstemp(prefix="hzmap-error-", suffix=".txt")
        with os.fdopen(fd, "w", encoding="utf-8") as output:
            output.write(details)
        if sys.argv[1:] != ["--self-test"]:
            messagebox.showerror("GermesMapEditor", f"Ошибка запуска. Подробности: {path}")
        return 1
    finally:
        if app is not None:
            try:
                app.destroy()
            except tk.TclError:
                pass


if __name__ == "__main__":
    sys.exit(main())
