"""Real Tk widget smoke test when a display is available (no serial device).

Set GERMES_REQUIRE_TK=1 in graphical CI to treat missing Tk/display as failure.
This checks widget construction and editor actions, not visual design or hardware.
"""
import io
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools/flasher"))


class TkSmoke(unittest.TestCase):
    def test_flasher_and_multi_map_editor_widgets(self):
        try:
            import tkinter as tk
        except ImportError as exc:
            if os.environ.get("GERMES_REQUIRE_TK") == "1":
                self.fail(f"Tk unavailable: {exc}")
            self.skipTest(f"Tk unavailable: {exc}")
        import flasher_gui
        from PIL import Image
        try:
            with patch.object(flasher_gui.flasher, "list_serial_ports", return_value=([], None)):
                app = flasher_gui.App()
        except tk.TclError as exc:
            if os.environ.get("GERMES_REQUIRE_TK") == "1":
                self.fail(f"Tk display unavailable: {exc}")
            self.skipTest(f"Tk display unavailable: {exc}")
        try:
            app.withdraw()
            app.open_editor()
            editor = app.editor
            self.assertIsNotNone(editor)
            editor.withdraw()
            import editor_data
            image = io.BytesIO()
            Image.new("RGB", (480, 320), (30, 50, 70)).save(image, "JPEG")
            project = editor_data.MapSetProject(editor_data.MapProject(image.getvalue()), "Ground", panel="35")
            project.add_tab(3, "Upper", editor_data.MapProject(image.getvalue()))
            with tempfile.TemporaryDirectory(prefix="gm-real-tk-") as temp:
                path = str(Path(temp) / "project.hzmap")
                editor._set_project(project, path)
                app.update_idletasks()
                self.assertEqual(editor.tabs_combo.current(), 0)
                self.assertIsNotNone(editor.photo)
                editor.tabs_combo.current(1)
                editor.select_tab()
                self.assertEqual(editor.tab_id, 3)
                editor.name.set("Door")
                editor.sender.set("Author")
                editor.x.set("42")
                editor.y.set("21")
                editor.apply_btn.invoke()
                self.assertEqual(project.tab(3).point_ids, [1])
                self.assertIn("B001", editor.listbox.get(0))
                editor.preview_var.set(True)
                editor.change_preview()
                editor.tabs_combo.current(0)
                editor.select_tab()
                self.assertEqual(editor.tab_id, 0)
                self.assertTrue(editor.save_project())
                restored = editor_data.MapSetProject.load(path)
                self.assertEqual(restored.tab(3).point_ids, [1])
                self.assertTrue(restored.tab(3).preview)
                self.assertEqual(restored.tab(3).project.points[0]["name"], "Door")
        finally:
            app.destroy()


if __name__ == "__main__":
    unittest.main()
