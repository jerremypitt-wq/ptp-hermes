"""Headless checks for app separation and standalone editor upload lifecycle."""
import ast
from pathlib import Path
import queue
import re
import threading
from types import SimpleNamespace
import unittest
from unittest.mock import Mock

ROOT = Path(__file__).resolve().parents[3]
APPS = ROOT / 'tools/flasher'


class DesktopSplit(unittest.TestCase):
    def test_flasher_has_no_editor_mode_or_import(self):
        source = (APPS / 'flasher_gui.py').read_text()
        tree = ast.parse(source)
        imports = [n.module for n in ast.walk(tree) if isinstance(n, ast.ImportFrom)]
        imports += [a.name for n in ast.walk(tree) if isinstance(n, ast.Import) for a in n.names]
        self.assertFalse({'editor_data', 'map_editor', 'map_editor_app', 'gui_smoke', 'PIL'} & set(imports))
        self.assertNotIn('map-editor', source)
        self.assertNotIn('def open_editor', source)
        bat = (APPS / 'build_exe.bat').read_text()
        commands = [line for line in bat.splitlines() if '-m PyInstaller' in line]
        self.assertEqual(len(commands), 3)
        flasher = next(line for line in commands if '--name GermesFlasher ' in line)
        self.assertNotIn('PIL', flasher)
        self.assertNotIn('map_editor', flasher)
        self.assertTrue(any('--name GermesMapEditor ' in line and 'map_editor_app.py' in line for line in commands))

    def test_matrix_palette_and_fonts(self):
        tree = ast.parse((APPS / 'desktop_theme.py').read_text())
        colors = {n.targets[0].id: n.value.value for n in tree.body
                  if isinstance(n, ast.Assign) and isinstance(n.value, ast.Constant)}
        self.assertEqual(colors['BG'], '#0d0d0d')
        self.assertEqual(colors['TEXT'], '#00ff41')
        for size in (12, 14, 16, 20, 26, 32):
            source = (ROOT / f'src/germes/fonts/ui_font_matrix_{size}.c').read_text()
            advances = set(map(int, re.findall(r'\.adv_w = (\d+)', source))) - {0}
            self.assertEqual(len(advances), 1, 'Matrix must really be monospaced')
            self.assertIn('U+0410', source)  # Cyrillic А
            self.assertIn('U+0451', source)  # ё
        strings = (ROOT / 'src/germes/GermesStrings.cpp').read_text()
        self.assertIn('"Зелёный"', strings)
        self.assertIn('"Стальной"', strings)
        self.assertNotIn('"Matrix"', strings)
        self.assertNotIn('"Голубой"', strings)
        config = (ROOT / 'src/germes/GermesConfig.cpp').read_text()
        self.assertIn('theme = GermesStrings::kDefaultTheme;', config)

    def test_editor_upload_success_failure_and_no_port(self):
        # Extract actual methods without creating a Tk window. Tk calls and
        # serial transport are doubles; the worker thread and queue are real.
        tree = ast.parse((APPS / 'map_editor_app.py').read_text())
        klass = next(n for n in tree.body if isinstance(n, ast.ClassDef) and n.name == 'EditorApp')
        klass.bases = []
        klass.body = [n for n in klass.body if isinstance(n, ast.FunctionDef) and n.name in ('start_upload', 'poll')]
        dialogs = SimpleNamespace(showinfo=Mock(), showerror=Mock())
        transport = SimpleNamespace(upload_project=Mock(return_value='backup.bin'))
        scope = dict(threading=threading, queue=queue, contextlib=__import__('contextlib'),
                     messagebox=dialogs, editor_data=transport)
        exec(compile(ast.Module(body=[klass], type_ignores=[]), '<actual editor methods>', 'exec'), scope)
        app = scope['EditorApp']()
        app.worker = None
        app.events = queue.Queue()
        app.editor = SimpleNamespace(set_busy=Mock(), set_status=Mock())
        app.port = SimpleNamespace(get=Mock(return_value=''), configure=Mock())
        app.baud = SimpleNamespace(get=Mock(return_value='115200'), configure=Mock())
        app.refresh = SimpleNamespace(configure=Mock())
        app.after = Mock()
        project = object()
        app.start_upload(project)
        dialogs.showerror.assert_called_once()
        transport.upload_project.assert_not_called()
        app.port.get.return_value = 'COM7'
        app.start_upload(project)
        app.worker.join(timeout=5)
        self.assertFalse(app.worker.is_alive())
        transport.upload_project.assert_called_once()
        self.assertEqual(transport.upload_project.call_args.args, (project, 'COM7', 115200))
        app.poll()
        dialogs.showinfo.assert_called_once()
        app.editor.set_busy.assert_called_with(False)
        transport.upload_project.side_effect = ValueError('preflight rejected')
        app.start_upload(project)
        app.worker.join(timeout=5)
        app.poll()
        self.assertEqual(dialogs.showerror.call_args.args[1], 'preflight rejected')
        app.port.configure.assert_called_with(state='readonly')
        app.editor.set_busy.assert_called_with(False)


if __name__ == '__main__':
    unittest.main()
