"""Headless checks for the single Service Center desktop app and map upload worker."""
import ast
from contextlib import contextmanager, nullcontext
from pathlib import Path
import queue
import sys
import threading
import traceback
from types import SimpleNamespace
import unittest
from unittest.mock import Mock

ROOT = Path(__file__).resolve().parents[3]
APPS = ROOT / "tools/flasher"


class DesktopIntegration(unittest.TestCase):
    def test_service_center_embeds_map_studio_in_one_gui_executable(self):
        source = (APPS / "flasher_gui.py").read_text(encoding="utf-8")
        tree = ast.parse(source)
        imports = [node.module for node in ast.walk(tree) if isinstance(node, ast.ImportFrom)]
        imports += [alias.name for node in ast.walk(tree) if isinstance(node, ast.Import)
                    for alias in node.names]
        self.assertIn("map_editor", imports)
        self.assertIn("editor_data", imports)
        self.assertIn("service_center.device_service", imports)
        self.assertNotIn("map_editor_app", imports)
        # Map Studio is a permanently embedded page: no launch button, modal
        # window or detached editor entry point in the firmware workspace.
        self.assertNotIn("def open_map_editor", source)
        self.assertIn('self.map_editor = MapEditor(page, self.start_map_upload, self.start_map_zip_upload)', source)
        self.assertIn('("maps", "⌖   Карты")', source)
        self.assertIn("def start_map_upload", source)
        map_builder = source.split("    def _build_map_page(", 1)[1].split("\n    def ", 1)[0]
        self.assertNotIn("tk.Toplevel(", map_builder)
        self.assertIn("def _firmware_target_panel", source)
        self.assertIn("def _firmware_version_key", source)
        self.assertIn("self.firmware_version_combo", source)
        self.assertIn("selected_label = labels[-1]", source)
        self.assertNotIn("def _profile_target_panel", source)
        self.assertIn("Preview geometry is presentation only. It must never choose a flash target.", source)
        self.assertIn("class MapWorker(DeviceWorker)", source)
        self.assertIn("class MapUploadWorker(MapWorker)", source)
        self.assertIn("class FlashWorker(DeviceWorker)", source)
        self.assertIn("resolve_serial_port", source)
        self.assertIn("vid_hint=self.vid_hint", source)
        self.assertIn("vid_hint=vid, transport=transport", source)
        self.assertIn("Сервисный Центр Горизонт", source)
        editor_source = (APPS / "editor_data.py").read_text(encoding="utf-8")
        data_source = (APPS / "data_update.py").read_text(encoding="utf-8")
        self.assertIn("vid_hint=vid_hint", editor_source)
        data_source = (APPS / "data_update.py").read_text(encoding="utf-8")
        self.assertIn("EspToolTransport(flasher, m, port, baud, vid_hint)", data_source)
        self.assertIn("transport=transport", editor_source)
        self.assertIn('"Проверка ФС", transport)', data_source)

        bat = (APPS / "build_exe.bat").read_text(encoding="utf-8")
        commands = [line for line in bat.splitlines() if "-m PyInstaller" in line]
        self.assertEqual(len(commands), 2)
        gui = next(line for line in commands if "--name HorizonServiceCenter " in line)
        self.assertIn("flasher_gui.py", gui)
        self.assertIn("--collect-all PIL", gui)
        self.assertIn("--paths ..\\build", gui)
        self.assertNotIn("map_editor_app.py", bat)
        self.assertTrue(any("--name HorizonServiceCenter-CLI " in line and "flasher.py" in line
                            for line in commands))

    def test_preview_supports_all_panel_form_factors_and_tablet_chat(self):
        source = (APPS / "flasher_gui.py").read_text(encoding="utf-8")
        self.assertIn('"7″ · альбомная"', source)
        self.assertIn('logical_w, logical_h = 800, 480', source)
        self.assertIn('form in ("5″ · альбомная", "7″ · альбомная")', source)
        self.assertIn('if logical_w >= 700 and selected_screen == "Общий чат":', source)
        self.assertIn('glyph_dy = -16 if compact and portrait else (-12 if compact else -26)', source)
        self.assertIn('12 if compact else 16, False, "center"', source)
        self.assertIn('14 if compact else 20, True, "w"', source)

    def test_map_upload_worker_success_and_failure(self):
        service_tree = ast.parse((ROOT / "tools/service_center/device_service.py").read_text(encoding="utf-8"))
        service_classes = [node for node in service_tree.body if isinstance(node, ast.ClassDef)
                           and node.name in ("ServiceRejected", "QueueWriter", "DeviceWorker")]
        gui_tree = ast.parse((APPS / "flasher_gui.py").read_text(encoding="utf-8"))
        map_class = [node for node in gui_tree.body
                     if isinstance(node, (ast.ClassDef, ast.FunctionDef)) and
                     node.name in ("MapWorker", "MapUploadWorker", "service_device", "map_transport", "map_write_session")]
        transport = SimpleNamespace(estimate_image_bytes=Mock(return_value=1000), upload_project=Mock(return_value="backup.bin"))
        transport_adapter = Mock(return_value=SimpleNamespace(session=nullcontext, write_attempted=False, restart_without_write=Mock()))
        class MapPatchRejected(ValueError):
            pass

        scope = {
            "contextmanager": contextmanager,
            "data_update": SimpleNamespace(MapPatchRejected=MapPatchRejected, BLOCK=4096, MIN_FREE_BLOCKS=16),
            "threading": threading,
            "sys": sys,
            "traceback": traceback,
            "editor_data": transport,
            "EspToolTransport": transport_adapter,
            "flasher": SimpleNamespace(PREFLIGHT_BAUD=115200, VID_PREFERRED=(0x303A, 0x1A86), VID_USB_UART=(0x1A86,)),
            "probe_restarted_device": Mock(return_value={"panel": "35"}),
            "probe_device_info": Mock(return_value={"panel": "35"}),
            "request_rom_download": Mock(return_value=True),
        }
        exec(compile(ast.Module(body=service_classes + map_class, type_ignores=[]),
                     "<actual shared device worker>", "exec"), scope)
        self.assertTrue(issubclass(scope["MapUploadWorker"], scope["DeviceWorker"]))
        project = SimpleNamespace(panel="70", validate=Mock())
        events = queue.Queue()
        worker = scope["MapUploadWorker"](events, project, "COM7", 921600, 0x303A)
        worker.start()
        worker.join(timeout=5)
        self.assertFalse(worker.is_alive())
        self.assertEqual(project.panel, "35")
        scope["request_rom_download"].assert_called_once_with("COM7", expected={"panel": "35"})
        self.assertEqual(transport.upload_project.call_args.args, (project, "COM7", 921600))
        self.assertEqual(transport.upload_project.call_args.kwargs["vid_hint"], 0x303A)
        self.assertIs(transport.upload_project.call_args.kwargs["transport"],
                      transport_adapter.return_value)
        success_events = []
        while not events.empty():
            success_events.append(events.get_nowait())
        self.assertEqual(success_events[0], ("stage", "Проверка ПДА и проекта карт…"))
        self.assertEqual(success_events[-1], ("done", True, "Карты и точки записаны. Резервная копия: backup.bin"))

        events = queue.Queue()
        transport.upload_project.side_effect = ValueError("preflight rejected")
        worker = scope["MapUploadWorker"](events, project, "COM7", 921600, 0x303A)
        worker.start()
        worker.join(timeout=5)
        self.assertFalse(worker.is_alive())
        failure_events = []
        while not events.empty():
            failure_events.append(events.get_nowait())
        self.assertTrue(any(event[0] == "log" for event in failure_events))
        self.assertEqual(failure_events[-1], ("done", False, "preflight rejected. Запись не начата. Запуск прежней прошивки подтверждён."))
        transport_adapter.return_value.restart_without_write.assert_called_once()
        scope["probe_restarted_device"].assert_called_once_with("COM7", "35", {"panel": "35"})
        self.assertNotIn("Traceback", str(failure_events))

    def test_firmware_preflight_uses_shared_rom_transport(self):
        flasher_source = (APPS / "flasher.py").read_text(encoding="utf-8")
        gui_source = (APPS / "flasher_gui.py").read_text(encoding="utf-8")
        self.assertIn("transport_class=None", flasher_source)
        self.assertIn("transport = transport_class(sys.modules[__name__], m, port, read_baud, port_vid)", flasher_source)
        self.assertIn("keep_uart_session=True", flasher_source)
        self.assertIn("flasher.program_firmware(", gui_source)

    def test_shared_serial_port_resolution(self):
        tree = ast.parse((ROOT / "tools/service_center/device_service.py").read_text(encoding="utf-8"))
        resolver = [node for node in tree.body if isinstance(node, ast.FunctionDef)
                    and node.name == "resolve_serial_port"]
        scope = {}
        exec(compile(ast.Module(body=resolver, type_ignores=[]),
                     "<shared serial port resolver>", "exec"), scope)
        port_info = SimpleNamespace(device="COM8", vid=0x303A)
        resolve = scope["resolve_serial_port"]
        port, vid, note = resolve(
            "Авто", "Авто", lambda: ([port_info], None),
            lambda ports: (ports[0].device, "auto-selected"),
            lambda _choice: None,
        )
        self.assertEqual((port, vid, note), ("COM8", 0x303A, "auto-selected"))
        port, vid, note = resolve(
            "COM9 [1A86:7523]", "Авто", lambda: ([], None),
            lambda _ports: (None, "unused"),
            lambda choice: int(choice.split("[")[1][:4], 16),
        )
        self.assertEqual((port, vid, note), ("COM9", 0x1A86, ""))
        with self.assertRaises(ValueError):
            resolve("Авто", "Авто", lambda: ([], None),
                    lambda _ports: (None, "no port"), lambda _choice: None)

    def test_service_center_palette_and_firmware_font_assets(self):
        tree = ast.parse((APPS / "desktop_theme.py").read_text())
        colors = {node.targets[0].id: node.value.value for node in tree.body
                  if isinstance(node, ast.Assign) and isinstance(node.value, ast.Constant)}
        self.assertEqual(colors["BG"], "#0d141a")
        self.assertEqual(colors["PANEL"], "#18222b")
        self.assertEqual(colors["FIELD"], "#10171d")
        self.assertEqual(colors["TEXT"], "#e7edf3")
        self.assertEqual(colors["MUTED"], "#8d9baa")
        self.assertEqual(colors["ACCENT"], "#2b8c83")
        for size in (12, 14, 16, 20, 26, 32):
            source = (ROOT / f"src/horizon/fonts/ui_font_matrix_{size}.c").read_text()
            advances = set(map(int, __import__("re").findall(r"\.adv_w = (\d+)", source))) - {0}
            self.assertEqual(len(advances), 1, "Matrix must really be monospaced")
            self.assertIn("U+0410", source)
            self.assertIn("U+0451", source)
        setup = (ROOT / "src/horizon/HorizonSetupUI.cpp").read_text()
        self.assertIn("displayThemeName", setup)
        self.assertIn('"Стальной терминал"', setup)
        self.assertNotIn("setThemeFamily", setup)
        config = (ROOT / "src/horizon/HorizonConfig.cpp").read_text()
        self.assertIn("theme = HorizonStrings::kDefaultTheme;", config)


if __name__ == "__main__":
    unittest.main()
