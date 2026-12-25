"""Exercise Tk editor handlers with doubles; this does not render a Tk window."""
import importlib
import io
from pathlib import Path
import sys
import tempfile
import types
import unittest
from unittest.mock import Mock

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/flasher"))

# The host test environment need not include Tcl/Tk or a display. These
# doubles exercise the actual handler methods, not widget rendering/layout.
tk = types.ModuleType("tkinter")
tk.Toplevel = type("Toplevel", (), {})
tk.Frame = type("Frame", (), {})
tk.END = "end"
tk.filedialog = types.SimpleNamespace(askopenfilename=Mock(), asksaveasfilename=Mock())
tk.messagebox = types.SimpleNamespace(askyesno=Mock(return_value=True), showerror=Mock(), showinfo=Mock())
tk.simpledialog = types.SimpleNamespace(askinteger=Mock(), askstring=Mock())
tk.ttk = types.SimpleNamespace()
sys.modules["tkinter"] = tk
editor = importlib.import_module("map_editor")
data = importlib.import_module("editor_data")


def jpeg():
    b = io.BytesIO()
    Image.new("RGB", (480, 320), (20, 40, 60)).save(b, "JPEG")
    return b.getvalue()


def point(name):
    return {"x": 1, "y": 2, "type": 0, "name": name, "sender": "A", "comment": ""}


class Var:
    def __init__(self, value):
        self.value = value

    def get(self, *_args):
        return self.value

    def set(self, value):
        self.value = value


class Combo:
    def __init__(self, index):
        self.index = index

    def current(self, *args):
        if args:
            self.index = args[0]
        return self.index


class EditorHandlers(unittest.TestCase):
    def setUp(self):
        tk.messagebox.askyesno.reset_mock(return_value=True)
        tk.messagebox.showerror.reset_mock()
        project = data.MapSetProject(data.MapProject(jpeg()))
        project.add_tab(3, "Floor", data.MapProject(jpeg()))
        self.e = editor.MapEditor.__new__(editor.MapEditor)
        e = self.e
        e.busy = False
        e.map_set = project
        e.tab_id = 0
        e.project = project.tab(0).project
        e.dirty = False
        e.selected = None
        e.pending = (1, 2)
        e.name = Var("Created")
        e.tabs_combo = Combo(1)
        e._form_point = Mock(return_value=point("Created"))
        e._refresh_tabs = Mock()
        e._refresh_list = Mock()
        e._fill_form = Mock()
        e.set_status = Mock()

        def activate(tab_id):
            e.tab_id = tab_id
            e.project = project.tab(tab_id).project
            e.selected = None
            e.pending = None
        e._activate_tab = Mock(side_effect=activate)

    def test_draw_six_vertices_undo_and_move(self):
        e = self.e
        e.vertices, e.scale, e.vertex_text = [], 1, Var("")
        e.kind, e.x, e.y = Var("Площадь"), Var("0"), Var("0")
        e._draw_points = Mock()
        e.sender, e.type_name, e.comment = Var("A"), Var(data.poi_pack.TYPES[0]), Var("")
        for xy in ((10,10),(100,10),(200,100),(180,150),(80,200),(5,90),(15,40)):
            e._place_vertex(xy)
        self.assertEqual(len(e.vertices), 6)
        self.assertEqual(e.vertex_text.get(), "Вершин 6 из 6")
        obj = editor.MapEditor._form_point(e)
        self.assertEqual(obj["vertices"][0], [10,10])
        e._undo_vertex()
        self.assertEqual(len(e.vertices), 5)
        e._place_vertex((10,10))
        e._map_pos = Mock(return_value=(12,15))
        e.motion(None)
        self.assertEqual(e.vertices[0], [12,15])
        self.assertEqual((e.x.get(),e.y.get()), ("12","15"))
        self.assertEqual(e.vertex_text.get(), "Вершин 5 из 6")
        self.assertEqual(obj["vertices"][0], [10,10])

    def test_saved_area_has_outline_no_anchor_marker_or_vertex_coordinates(self):
        e = self.e
        vertices = [[30, 30], [180, 30], [180, 160], [80, 90], [30, 160]]
        e.map_set.add_point(0, dict(point("Zone"), x=30, y=30, vertices=vertices))
        e.map_set.add_point(0, dict(point("Door"), x=80, y=60))
        e.pending, e.photo, e.scale, e.geo_mode = None, None, 1.5, False
        e.canvas, e.listbox, e.count_label = Mock(), Mock(), Mock()
        e.kind = Var("Точка")
        editor.MapEditor._refresh_list(e)
        self.assertEqual(e.listbox.insert.call_args_list[0].args[1], "B001  Zone  · Площадь")
        self.assertIn("(80, 60)", e.listbox.insert.call_args_list[1].args[1])
        e.canvas.create_polygon.assert_called_once()
        self.assertEqual(e.canvas.create_polygon.call_args.args, tuple(v*e.scale for xy in vertices for v in xy))
        self.assertEqual(e.canvas.create_polygon.call_args.kwargs["outline"], data.COLORS[0])
        e.canvas.create_oval.assert_called_once()
        self.assertEqual(e.canvas.create_oval.call_args.args, (113,83,127,97))
        self.assertEqual(e._hit((80,60)), 1)   # real marker over area
        self.assertEqual(e._hit((140,70)), 0)
        self.assertEqual(e._hit((180,80)), 0)  # right edge
        self.assertIsNone(e._hit((80,140)))    # concave cutout
        self.assertIsNone(e._hit((28,28)))     # no invisible marker outside vertex one
        e.selected, e.kind, e.vertices = 0, Var("Площадь"), vertices
        e.type_name, e.vertex_drag = Var(e.map_set.types[0]), None
        e.canvas.reset_mock()
        e._draw_points()
        e.canvas.create_polygon.assert_called_once()
        e.canvas.create_oval.assert_called_once()

    def test_switch_saves_form_to_original_tab(self):
        editor.MapEditor.select_tab(self.e)
        self.assertEqual(self.e.tab_id, 3)
        self.assertEqual(self.e.map_set.tab(0).project.points, [point("Created")])
        self.assertEqual(self.e.map_set.tab(0).point_ids, [1])
        self.assertEqual(self.e.map_set.tab(3).project.points, [])
        self.assertTrue(self.e.dirty)

    def test_invalid_form_cancels_switch_without_losing_data(self):
        self.e._form_point.side_effect = ValueError("Invalid")
        editor.MapEditor.select_tab(self.e)
        self.assertEqual(self.e.tab_id, 0)
        self.assertFalse(self.e.map_set.tab(0).project.points)
        self.e._refresh_tabs.assert_called()
        tk.messagebox.showerror.assert_called()

    def test_remove_point_keeps_later_stable_ids(self):
        project = self.e.map_set
        project.add_point(0, point("First"))
        project.add_point(0, point("Second"))
        self.e.selected = 0
        editor.MapEditor.delete(self.e)
        self.assertEqual(project.tab(0).point_ids, [2])
        project.add_point(0, point("Third"))
        self.assertEqual(project.tab(0).point_ids, [2, 3])

    def test_upload_snapshots_all_maps_not_just_selected(self):
        self.e.on_upload = Mock()
        editor.MapEditor.upload(self.e)
        sent = self.e.on_upload.call_args.args[0]
        self.assertEqual([t.id for t in sent.tabs], [0, 3])
        self.assertEqual(sent.tab(0).project.points, [point("Created")])
        self.e.map_set.tab(0).project.points[0]["name"] = "Changed"
        self.assertEqual(sent.tab(0).project.points[0]["name"], "Created")
        self.assertIn("ВСЕ стартовые точки", tk.messagebox.askyesno.call_args.args[1])

    def test_add_tab_import_and_retired_id_guard(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "floor.jpg"
            path.write_bytes(jpeg())
            tk.simpledialog.askinteger.return_value = 77
            tk.simpledialog.askstring.return_value = "Roof"
            tk.filedialog.askopenfilename.return_value = str(path)
            editor.MapEditor.add_tab(self.e)
            self.assertEqual(self.e.tab_id, 77)
            self.assertEqual(self.e.map_set.tab(77).name, "Roof")
            self.e.name.set("")
            editor.MapEditor.remove_tab(self.e)
            self.assertEqual(self.e.tab_id, 0)
            self.assertIn(77, self.e.map_set.used_tab_ids)
            with self.assertRaises(ValueError):
                self.e.map_set.add_tab(77, "Another", data.MapProject(jpeg()))

    def test_unsaved_existing_form_is_detected(self):
        self.e.map_set.add_point(0, point("First"))
        self.e.selected = 0
        self.e.name = Var("Edited, not yet applied")
        self.e.sender = Var("A")
        self.e.x = Var("1")
        self.e.y = Var("2")
        self.e.type_name = Var(data.poi_pack.TYPES[0])
        self.e.comment = Var("")
        self.assertTrue(editor.MapEditor._form_changed(self.e))
        self.e.name.set("First")
        self.assertFalse(editor.MapEditor._form_changed(self.e))


if __name__ == "__main__":
    unittest.main()
