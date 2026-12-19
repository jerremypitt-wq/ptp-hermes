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
