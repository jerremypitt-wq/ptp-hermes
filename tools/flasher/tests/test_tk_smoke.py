"""Real Tk/Service Center smoke test when a display is available (no serial device).

Set HORIZON_REQUIRE_TK=1 in graphical CI to treat missing Tk/display as failure.
The same checks run inside the frozen Service Center with --self-test.
"""
import os
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools/flasher"))


class TkSmoke(unittest.TestCase):
    def test_operation_log_copies_only_selection_in_both_layouts(self):
        from types import SimpleNamespace
        from unittest.mock import Mock
        import flasher_gui

        app = Mock()
        app.copy_log_selection.side_effect = lambda: flasher_gui.App.copy_log_selection(app)
        app._select_log.side_effect = lambda: flasher_gui.App._select_log(app)
        app.log.tag_ranges.return_value = ()
        self.assertEqual(app.copy_log_selection(), "break")
        app.clipboard_clear.assert_not_called()
        app.clipboard_append.assert_not_called()
        app.log.tag_ranges.return_value = ("2.0", "3.5")
        app.log.get.return_value = "COM12\nОшибка"
        for key, code in (("c", 67), ("Cyrillic_es", 67), ("unknown", 67)):
            with patch.object(flasher_gui.sys, "platform", "win32"):
                event = SimpleNamespace(keysym=key, keycode=code)
                self.assertEqual(flasher_gui.App._log_shortcut(app, event), "break")
            app.log.get.assert_called_with("sel.first", "sel.last")
            app.clipboard_append.assert_called_with("COM12\nОшибка")
        self.assertEqual(app.clipboard_append.call_count, 3)
        flasher_gui.App._log_shortcut(app, SimpleNamespace(keysym="Cyrillic_ef", keycode=65))
        app.log.tag_add.assert_called_once_with("sel", "1.0", "end-1c")
        app.log.index.return_value = "4.0"
        flasher_gui.App.log_line(app, "Следующая строка\n")
        app.log.see.assert_not_called()
        app.log.config.assert_called_with(state=flasher_gui.tk.DISABLED)

    def test_profile_preview_renderer_draws_menu_chat_and_dossier(self):
        from types import SimpleNamespace
        from unittest.mock import Mock
        import flasher_gui

        canvas = Mock()
        canvas.winfo_width.return_value = 800
        canvas.winfo_height.return_value = 480
        app = SimpleNamespace(
            profile_preview_canvas=canvas,
            profile_model=flasher_gui.builtin_profiles()[0],
            profile_device_var=Mock(),
            profile_preview_screen_var=Mock(),
            profile_callsign_var=Mock(),
            profile_character_var=Mock(),
            profile_rank_var=Mock(),
            profile_group_var=Mock(),
            _profile_current_theme=lambda: (None, {}),
            _profile_preview_mode=Mock(),
        )
        for field in ("callsign", "character", "rank", "group"):
            getattr(app, f"profile_{field}_var").get.return_value = ""
        for device in ("3.5″ · книжная", "3.5″ · альбомная", "5″ · альбомная", "7″ · альбомная"):
            app.profile_device_var.get.return_value = device
            for mode, screen in (("themes", "Главное меню"), ("themes", "Общий чат"), ("rights", "")):
                with self.subTest(device=device, mode=mode, screen=screen):
                    app._profile_preview_mode.return_value = mode
                    app.profile_preview_screen_var.get.return_value = screen
                    canvas.reset_mock()
                    flasher_gui.App._refresh_profile_preview(app)
                    self.assertTrue(canvas.create_text.called)

    def test_menu_matches_firmware_slots_for_all_icon_sets(self):
        import flasher_gui
        from profile_preview import menu_slots

        ui = flasher_gui.builtin_profiles()[0]["ui"]
        self.assertEqual(menu_slots(ui, False)[5][0], "dossier")
        self.assertEqual(menu_slots(ui, True)[5], ("wallet", "Кошелёк"))
        ui = dict(ui, homeSections=[
            {"id": "maps", "position": 7, "label": "Карта"},
            {"id": "contacts", "position": 1, "label": "Связь"},
            {"id": "dossier", "position": 2, "label": "Досье", "enabled": False},
        ])
        slots = menu_slots(ui, True)
        self.assertEqual(slots[:3], [("contacts", "Связь"), ("maps", "Карта"), ("wallet", "Кошелёк")])
        self.assertEqual(slots[6], ("settings", "Настройки"))
        self.assertIsNone(slots[7])

    def test_live_layout_and_preview_bounds(self):
        import flasher_gui
        from desktop_theme import PANEL

        ports = patch.object(flasher_gui.flasher, "list_serial_ports", return_value=([], None))
        ports.start()
        self.addCleanup(ports.stop)
        try:
            app = flasher_gui.App()
        except flasher_gui.tk.TclError as exc:
            if os.environ.get("HORIZON_REQUIRE_TK") == "1":
                raise
            self.skipTest(f"No display: {exc}")
        self.addCleanup(app.destroy)
        app.state("normal")
        app.geometry("1280x800")
        app.update()
        self.assertEqual(app.style.lookup("Section.TLabel", "background"), PANEL)
        self.assertNotEqual(app.style.lookup("TButton", "background"), PANEL)
        for name in app.pages:
            app.show_page(name)
            app.update()
            self.assertTrue(app.pages[name].winfo_ismapped(), name)
            self.assertTrue(app.pages[name].winfo_children()[0].winfo_ismapped(), name)

        app.show_page("profiles")
        notebook = app.profile_editor_notebook
        tabs = {notebook.tab(t, "text"): t for t in notebook.tabs()}
        canvas = app.profile_preview_canvas
        app.profile_callsign_var.set("Очень длинный позывной " * 6)
        app.profile_wallet_enabled_var.set(True)
        app.device_info = {"panel": "35", "version": "9.99.1"}
        app._firmware_catalog_cache = [{"panel": "50", "version": "8.2.3"}]
        target = app.firmware_target_var.get()
        for size in ("1020x720", "1440x900"):
            app.geometry(size)
            for tab in ("Справочники", "Права", "Темы"):
                notebook.select(tabs[tab])
                app.update()
            for index, aspect in enumerate((320/480, 480/320, 800/480)):
                app.profile_device_combo.current(index)
                app._profile_device_changed()
                picker = app.profile_icon_picker
                self.assertEqual(tuple(picker.buttons), flasher_gui.MENU_ICON_SETS)
                for style, icons in zip(flasher_gui.MENU_ICON_SETS, flasher_gui.MENU_ICON_LABELS):
                    with self.subTest(size=size, panel=index, icons=icons):
                        app.profile_preview_screen_var.set("Общий чат")
                        app._refresh_profile_preview()
                        self.assertTrue(canvas.find_withtag("home-icon"))
                        self.assertLessEqual(canvas.bbox("nav-title")[3], canvas.bbox("nav-subtitle")[1])
                        self.assertLess(canvas.bbox("nav-title")[2], canvas.bbox("home-icon")[0])
                        self.assertFalse(any(canvas.itemcget(i, "text") == "Домой"
                                             for i in canvas.find_all() if canvas.type(i) == "text"))
                        self.assertTrue(picker.samples[style].find_all())
                        picker.samples[style].event_generate("<Button-1>", x=10, y=10)
                        app.update()
                        self.assertEqual(app.profile_model["ui"]["menuIconSet"], style)
                        self.assertEqual(app.profile_icon_set_var.get(), icons)
                        self.assertEqual(app.profile_preview_screen_var.get(), "Главное меню")
                        self.assertEqual([s for s, btn in picker.buttons.items()
                                          if btn.instate(["selected"])], [style])
                        self.assertEqual(len(canvas.find_withtag("tile")), 8)
                        self.assertEqual(len(canvas.find_withtag("menu-bitmap")), 0 if style == "legacy" else 8)
                        x, y, right, bottom = canvas.coords("device-screen")
                        self.assertAlmostEqual((right-x)/(bottom-y), aspect)
                        status = [canvas.bbox(i) for i in canvas.find_withtag("status")]
                        self.assertEqual(len(status), 4)
                        for a, b in zip(status, status[1:]):
                            self.assertLess(a[2], b[0])
                        self.assertLess(max(b[3] for b in status), canvas.bbox("identity")[1])
                        self.assertTrue(canvas.itemcget("identity", "text").endswith("…"))
                        self.assertLess(canvas.bbox("identity")[3], canvas.bbox("tile")[1])
                        labels = canvas.find_withtag("tile-label")
                        self.assertEqual(len(labels), 8)
                        self.assertEqual(canvas.itemcget(labels[5], "text"), "Кошелёк")
                        self.assertEqual(canvas.itemcget(labels[6], "text"), "Настройки")
                        for tile, text in zip(canvas.find_withtag("tile"), labels):
                            l, t, r, b = canvas.bbox(tile)
                            a, c, d, e = canvas.bbox(text)
                            self.assertTrue(l <= a < d <= r and t <= c < e <= b)
                        self.assertIn("9.99.1" if index < 2 else "8.2.3", canvas.itemcget("footer", "text"))
        self.assertEqual(target, app.firmware_target_var.get())
        for index in (0, 2, 1):
            app.profile_device_combo.current(index)
            app._profile_device_changed()
            app.update()
            self.assertEqual(len(canvas.find_withtag("menu-bitmap")), 8)
        app.profile_preview_screen_combo.current(1)
        app.profile_preview_screen_combo.event_generate("<<ComboboxSelected>>")
        app.profile_device_combo.current(2)
        app._profile_device_changed()
        app.update()
        self.assertTrue(canvas.find_withtag("home-icon"))
        # Repeat through the actual radio controls after changing theme.
        app.profile_theme_combo.current(1)
        app._profile_theme_changed()
        palette = app._profile_current_theme()[1]
        for style, button in reversed(list(picker.buttons.items())):
            button.invoke()
            app.update()
            self.assertEqual(canvas.itemcget("tile", "fill"), palette["panel"])
            self.assertEqual(picker.samples[style].cget("background"), palette["panel"])
            self.assertEqual(len(canvas.find_withtag("tile-label")), 8)
            self.assertEqual(app._profile_prepare_for_save()["ui"]["menuIconSet"], style)
        notebook.select(tabs["Права"])
        app.update()
        self.assertTrue(canvas.find_withtag("home-icon"))

        # A canvas could disappear when both scrollbars were removed on grow.
        for size in ("1020x720", "1280x720", "1440x900", "1020x720"):
            app.geometry(size)
            for name in ("profiles", "maps", "diagnostics"):
                app.show_page(name)
                app.update()
                viewport = app.pages[name].winfo_children()[0]
                self.assertTrue(viewport.winfo_ismapped(), (size, name))
                self.assertGreater(viewport.winfo_width(), 400, (size, name))

    def test_map_confirmation_and_offline_view(self):
        import queue
        import time
        from unittest.mock import Mock
        import flasher_gui
        import map_editor
        import tkinter as tk

        try:
            with patch.object(flasher_gui.flasher, "list_serial_ports", return_value=([], None)):
                app = flasher_gui.App()
        except tk.TclError as exc:
            if os.environ.get("HORIZON_REQUIRE_TK") == "1":
                raise
            self.skipTest(f"No display: {exc}")
        self.addCleanup(app.destroy)
        app.show_page("maps")
        worker = Mock()
        answer = queue.Queue()
        with patch.object(flasher_gui.messagebox, "askyesno", return_value=True) as ask:
            app._confirm_legacy_maps(worker, answer, 2, 2, 1996800, "copy.bin")
            self.assertFalse(answer.get_nowait())
            ask.assert_not_called()
            app.worker = worker
            app._confirm_legacy_maps(worker, answer, 2, 2, 1996800, "copy.bin")
            self.assertTrue(answer.get_nowait())
            self.assertIn("1996800", ask.call_args.args[1])
            self.assertEqual(ask.call_args.kwargs["default"], "no")
            ask.return_value = False
            app._confirm_legacy_maps(worker, answer, 2, 2, 1996800, "copy.bin")
            self.assertFalse(answer.get_nowait())
            app.worker = None

        with patch.object(map_editor.filedialog, "askopenfilename", return_value="copy.bin"), \
             patch.object(map_editor.map_capacity, "backup_report", return_value="Отчёт LittleFS") as read, \
             patch.object(app, "start_map_upload") as upload:
            app.map_editor.check_backup()
            dialog = app.grab_current()
            self.assertIsInstance(dialog, tk.Toplevel)
            buttons = [w for w in dialog.winfo_children()[0].winfo_children() if w.winfo_class() == "TButton"]
            button = next(w for w in buttons if w.cget("text") == "Копировать отчёт")
            limit = time.monotonic() + 3
            while button.instate(["disabled"]) and time.monotonic() < limit:
                app.update()
                time.sleep(.01)
            self.assertFalse(button.instate(["disabled"]))
            read.assert_called_once_with("copy.bin", None)
            upload.assert_not_called()
            dialog.destroy()

    def test_service_center_and_embedded_map_studio_widgets(self):
        try:
            from tkinter import TclError
        except ImportError as exc:
            if os.environ.get("HORIZON_REQUIRE_TK") == "1":
                self.fail(f"Tk unavailable: {exc}")
            self.skipTest(f"Tk unavailable: {exc}")
        import flasher_gui
        import gui_smoke
        try:
            with patch.object(flasher_gui.flasher, "list_serial_ports", return_value=([], None)):
                app = flasher_gui.App()
        except TclError as exc:
            if os.environ.get("HORIZON_REQUIRE_TK") == "1":
                self.fail(f"Tk display unavailable: {exc}")
            self.skipTest(f"Tk display unavailable: {exc}")
        try:
            app.withdraw()
            app.update_idletasks()
            self.assertFalse(hasattr(app, "open_map_editor"))
            self.assertEqual(set(("overview", "firmware", "profiles", "device", "maps", "diagnostics")), set(app.pages))
            self.assertIn("Встроенный · Гермес", app.profile_source_combo.cget("values"))
            self.assertIn("Встроенный · Горизонт", app.profile_source_combo.cget("values"))
            self.assertNotEqual(str(app.nav_buttons["diagnostics"].cget("state")), "disabled")
            app.show_page("diagnostics")
            self.assertEqual(app.pages["diagnostics"].winfo_manager(), "grid")
            self.assertEqual(app.diag_log.cget("state"), "disabled")
            app._diagnostic_append("smoke diagnostic")
            self.assertIn("smoke diagnostic", app.diag_log.get("1.0", "end-1c"))
            app.device_info = {"panel": "35", "version": "2.10.0", "node": "0123abcd"}
            with patch.object(app, "clipboard_clear"), patch.object(app, "clipboard_append") as copied:
                app.copy_anonymous_summary()
            summary = copied.call_args.args[0]
            self.assertIn("2.10.0", summary)
            self.assertNotIn("0123abcd", summary)
            self.assertNotIn("smoke diagnostic", summary)
            app.device_info = None
            from types import SimpleNamespace
            devices = [SimpleNamespace(device="COM5",vid=0x303A,pid=1),
                       SimpleNamespace(device="COM12",vid=0x1A86,pid=2)]
            with patch.object(flasher_gui.flasher, "list_serial_ports", return_value=(devices,None)):
                app._refresh_diagnostic_ports()
            self.assertEqual(len(app.diagnostic_port.cget("values")),2)
            app._select_capture("COM5")
            app._diagnostic_append("only5")
            app._select_capture("COM12")
            app._diagnostic_append("only12")
            self.assertNotIn("only5",app.capture.read())
            app._select_capture("COM5")
            self.assertIn("only5",app.diag_log.get("1.0","end-1c"))
            self.assertNotIn("only12",app.capture.read())
            app._select_capture("")
            self.assertEqual(app.log.cget("background"), "#10171d")
            app.show_page("firmware")
            self.assertEqual(app.pages["firmware"].winfo_manager(), "grid")
            app.show_page("overview")
            self.assertEqual(app.pages["overview"].winfo_manager(), "grid")
            app.show_page("profiles")
            self.assertEqual(app.pages["profiles"].winfo_manager(), "grid")
            self.assertIsNotNone(app.profile_model)
            tabs = [app.profile_editor_notebook.tab(tab, "text")
                    for tab in app.profile_editor_notebook.tabs()]
            self.assertEqual(len(tabs), 6)
            self.assertIn("Кошелёк", tabs)
            self.assertEqual(app.profile_transfer_btn.cget("text"), "Перенести профиль")
            self.assertEqual(app._profile_preview_mode(), "profile")
            self.assertTrue(app.profile_preview_canvas.winfo_exists())
            self.assertFalse(app.profile_preview_frame.winfo_manager())
            self.assertNotIn("authority", app.pages)
            self.assertTrue(hasattr(app, "_profile_apply_rank_permissions"))
            self.assertTrue(app.map_editor.winfo_exists())
            self.assertEqual(app.map_editor.winfo_toplevel(), app)
            app.show_page("maps")
            editor = app.map_editor
            self.assertIsNotNone(editor.upload_zip_btn)
            with patch.object(flasher_gui.filedialog, "askopenfilename", return_value="") as choose:
                editor.upload_zip_btn.invoke()
                choose.assert_called_once()
            editor.set_busy(True)
            self.assertTrue(editor.upload_zip_btn.instate(["disabled"]))
            editor.set_busy(False)
            self.assertFalse(editor.upload_zip_btn.instate(["disabled"]))
            self.assertEqual(editor.listbox.cget("background"), "#10171d")
            gui_smoke.run(app)
        finally:
            app.destroy()


if __name__ == "__main__":
    unittest.main()
