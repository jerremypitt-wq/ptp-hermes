"""Real Tk/Service Center smoke test when a display is available (no serial device).

Set GERMES_REQUIRE_TK=1 in graphical CI to treat missing Tk/display as failure.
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
    def test_service_center_and_embedded_map_studio_widgets(self):
        try:
            import tkinter as tk
        except ImportError as exc:
            if os.environ.get("GERMES_REQUIRE_TK") == "1":
                self.fail(f"Tk unavailable: {exc}")
            self.skipTest(f"Tk unavailable: {exc}")
        import flasher_gui
        import gui_smoke
        try:
            with patch.object(flasher_gui.flasher, "list_serial_ports", return_value=([], None)):
                app = flasher_gui.App()
        except tk.TclError as exc:
            if os.environ.get("GERMES_REQUIRE_TK") == "1":
                self.fail(f"Tk display unavailable: {exc}")
            self.skipTest(f"Tk display unavailable: {exc}")
        try:
            app.withdraw()
            app.update_idletasks()
            self.assertFalse(hasattr(app, "open_map_editor"))
            self.assertEqual(set(("overview", "firmware", "profiles", "maps")), set(app.pages))
            self.assertEqual(app.log.cget("background"), "#10171d")
            self.assertEqual(str(app.diagnostics_button["state"]), "normal")
            app.log_line("smoke diagnostic marker\\n")
            app.open_diagnostics()
            app.update_idletasks()
            self.assertIn("smoke diagnostic marker", app.diagnostic_text.get("1.0", "end"))
            app.log_line("live diagnostic marker\\n")
            app.update_idletasks()
            self.assertIn("live diagnostic marker", app.diagnostic_text.get("1.0", "end"))
            app.diagnostic_window.destroy()
            app.diagnostic_window = None
            app.diagnostic_text = None
            app.show_page("firmware")
            self.assertEqual(app.pages["firmware"].winfo_manager(), "grid")
            app.show_page("overview")
            self.assertEqual(app.pages["overview"].winfo_manager(), "grid")
            app.show_page("profiles")
            self.assertEqual(app.pages["profiles"].winfo_manager(), "grid")
            self.assertIsNotNone(app.profile_model)
            self.assertEqual(len(app.profile_editor_notebook.tabs()), 5)
            self.assertEqual(app._profile_preview_mode(), "profile")
            self.assertTrue(app.profile_preview_canvas.winfo_exists())
            self.assertNotIn("authority", app.pages)
            self.assertTrue(hasattr(app, "_profile_apply_rank_permissions"))
            self.assertTrue(app.map_editor.winfo_exists())
            self.assertEqual(app.map_editor.winfo_toplevel(), app)
            app.show_page("maps")
            editor = app.map_editor
            self.assertEqual(editor.listbox.cget("background"), "#10171d")
            gui_smoke.run(app)
        finally:
            app.destroy()


if __name__ == "__main__":
    unittest.main()
