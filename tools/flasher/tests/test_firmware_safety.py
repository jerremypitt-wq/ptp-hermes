"""Firmware updates must refuse unsafe layouts before any flash write.

The serial device is simulated; these checks do not establish hardware behavior.
"""
import copy
import hashlib
import io
import json
from pathlib import Path
import queue
import struct
import subprocess
import sys
import tempfile
import types
import unittest
from contextlib import redirect_stdout
from unittest.mock import MagicMock, Mock, patch
import zipfile

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
import flasher  # noqa: E402
import package  # noqa: E402
from littlefs import LittleFS, UserContext  # noqa: E402

# Importing Tk needs no display. Keep the real module for GUI tests in this process.
try:
    import tkinter as tk
except ImportError:
    tk = types.ModuleType("tkinter")
    for sub in ("filedialog", "messagebox", "scrolledtext", "ttk"):
        mod = types.ModuleType("tkinter." + sub)
        sys.modules["tkinter." + sub] = mod
        setattr(tk, sub, mod)
    tk.Tk = type("Tk", (), {})
    tk.ROUND = "round"
    sys.modules["tkinter"] = tk
import flasher_gui  # noqa: E402

FS_OFFSET = 0xC90000
FS_SIZE = 0x360000


def entry(name, kind, subtype, offset, size):
    return struct.pack("<HBBII16sI", 0x50AA, kind, subtype, offset, size, name.encode(), 0)


def table(fs_offset=FS_OFFSET, fs_size=FS_SIZE, nvs_size=0x5000,
          coredump_label="coredump", fs_subtype=0x82):
    entries = [entry("nvs", 1, 2, 0x9000, nvs_size),
               entry("otadata", 1, 0, 0xE000, 0x2000),
               entry("app0", 0, 0x10, 0x10000, 0x640000),
               entry("app1", 0, 0x11, 0x650000, 0x640000),
               entry("spiffs", 1, fs_subtype, fs_offset, fs_size),
               entry(coredump_label, 1, 3, 0xFF0000, 0x10000)]
    records = b"".join(entries)
    checksum = hashlib.md5(records, usedforsecurity=False).digest()  # ESP table format, not authenticity
    return (records + b"\xeb\xeb" + b"\xff" * 14 + checksum).ljust(0x1000, b"\xff")


class FirmwareSafety(unittest.TestCase):
    def setUp(self):
        probe = patch("service_center.device_service.probe_device_info", return_value={"panel": "35", "version": "2.9.8"})
        self.probe = probe.start()
        self.addCleanup(probe.stop)
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name) / "firmware"
        self.root.mkdir()
        for name, contents in (("bootloader.bin", b"B" * 1000),
                               ("partitions.bin", table()),
                               ("boot_app0.bin", b"O" * 0x2000),
                               ("firmware.bin", b"F" * 0x3000),
                               ("littlefs.bin", b"L" * FS_SIZE)):
            (self.root / name).write_bytes(contents)
        self.spec = {"panel": "35", "chip": "esp32s3", "flash_size": "16MB", "parts": [
            {"offset": "0x0", "file": "bootloader.bin"},
            {"offset": "0x8000", "file": "partitions.bin"},
            {"offset": "0xe000", "file": "boot_app0.bin"},
            {"offset": "0x10000", "file": "firmware.bin"},
            {"offset": hex(FS_OFFSET), "file": "littlefs.bin", "tag": "fs"},
        ]}
        self.save()
        self.calls = []
        self.device_table = table()
        self.read_error = None

    def tearDown(self):
        self.tmp.cleanup()

    def save(self):
        (self.root / "flash.json").write_text(json.dumps(self.spec), encoding="utf-8")

    def mock_esptool(self, argv, esp=None):
        self.calls.append(list(argv))
        if "read-flash" in argv:
            if self.read_error:
                return 1, self.read_error
            Path(argv[-1]).write_bytes(self.device_table)
        return 0, None

    def cli(self, *extra):
        with patch.object(flasher, "run_esptool", side_effect=self.mock_esptool), redirect_stdout(io.StringIO()) as out:
            result = flasher.main(["--package", str(self.root), "--port", "COM8", "--no-pause", *extra])
        return result, out.getvalue()

    def test_cli_refuses_unconfirmed_panel_before_esptool(self):
        for target, actual in (("35", "50"), ("50", "35"), ("35", None), ("50", None),
                               ("70", "35"), ("", "35"), (None, "35")):
            with self.subTest(target=target, actual=actual):
                self.spec["panel"] = target
                self.save()
                self.probe.return_value = {"panel": actual, "version": "2.9.8"} if actual else None
                with patch("service_center.device_service.request_rom_download") as boot:
                    result, output = self.cli()
                    self.assertEqual(result, 1, output)
                    boot.assert_not_called()
                    self.assertFalse(self.calls)

    def test_cli_finishes_verified_write_without_reopening_usb(self):
        for version in ("2.11.12", "unknown"):
            self.spec["fw_version"] = version
            self.save()
            self.calls.clear()
            self.probe.reset_mock()
            with patch("service_center.device_service.probe_restarted_device", side_effect=PermissionError) as probe:
                code, output = self.cli()
            self.probe.assert_called_once_with("COM8")
            probe.assert_not_called()
            self.assertEqual(code, 0, output)
            self.assertIn("Прошивка записана и проверена", output)
            self.assertNotIn("подтвердил запуск", output)
            self.assertEqual(sum("write-flash" in call for call in self.calls), 1)

    def test_gui_finishes_verified_write_without_reopening_usb(self):
        manifest, error = flasher.load_manifest(self.root)
        self.assertIsNone(error)
        for panel, label in (("35", "303A:1001"), ("50", "1A86:7522")):
            manifest["panel"] = panel
            for version in ("2.11.12", "unknown"):
                with self.subTest(panel=panel, version=version):
                    manifest["fw_version"] = version
                    worker = flasher_gui.FlashWorker(queue.Queue(), manifest, f"COM8 [{label}]",
                                                      "921600", False, True, manual_boot=True)
                    with patch.object(flasher, "program_firmware", return_value=(0, None)) as write, \
                            patch.object(flasher_gui, "probe_restarted_device", side_effect=FileNotFoundError) as probe:
                        ok, message = worker.go()
                    write.assert_called_once()
                    probe.assert_not_called()
                    self.assertTrue(ok, message)
                    self.assertIn("Прошивка записана и проверена", message)
                    self.assertNotIn("Проверка запуска", str(worker.q.queue))

    def test_flash_completion_invalidates_old_version_until_manual_refresh(self):
        app = MagicMock()
        app.profile_restart_window = None
        app.device_info = {"panel": "35", "version": "old"}
        app.worker = flasher_gui.FlashWorker(queue.Queue(), {"panel": "35"}, "COM5", "", False, True)
        app.q = app.worker.q
        app.q.put(("done", True, "Прошивка записана и проверена."))
        with patch.object(flasher_gui.messagebox, "showinfo"):
            flasher_gui.App.poll(app)
        app.refresh_ports.assert_not_called()
        app._probe_selected_device.assert_not_called()
        self.assertIsNone(app.device_info)
        self.assertIn("Обновить список портов", app.overview_device.set.call_args.args[0])
        app.port_combo.get.return_value = "COM5 [303A:1001]"
        app._probe_selected_device.side_effect = lambda: flasher_gui.App._probe_selected_device(app)
        ports = [types.SimpleNamespace(device="COM5", vid=0x303A, pid=0x1001, description="")]
        with patch.object(flasher, "list_serial_ports", return_value=(ports, None)), \
                patch.object(flasher_gui, "service_device", return_value={"panel": "35", "version": "2.11.19"}) as read:
            flasher_gui.App.refresh_ports(app)
        read.assert_called_once_with("COM5", 0x303A)
        self.assertIn("Horizon OS 2.11.19", app.overview_device.set.call_args.args[0])

    def test_windows_disconnect_only_succeeds_after_all_images_verify_and_reset(self):
        for hashes, resetting, success in ((1, True, False), (2, False, False), (2, True, True)):
            with self.subTest(hashes=hashes, resetting=resetting):
                def write(_argv):
                    for _ in range(hashes):
                        print("Hash of data verified.")
                    if resetting:
                        print("Hard resetting with a watchdog...")
                    raise OSError("Cannot configure port. OSError(22, 'device gone', None, 433)")

                with patch.dict(sys.modules, {"esptool": types.SimpleNamespace(main=write)}):
                    code, error = flasher.run_esptool(["write-flash", "0x0", "boot.bin", "0x10000", "firmware.bin"])
                self.assertEqual((code, error) == (0, None), success)

    def test_usb_aware_reset_modes_for_native_usb_and_usb_uart(self):
        native = [types.SimpleNamespace(device="COM8", vid=0x303A)]
        with patch.object(flasher, "list_serial_ports", return_value=(native, None)):
            argv = flasher.global_argv(self.spec, "com8", 115200)
        self.assertEqual(argv[argv.index("--before") + 1], "usb-reset")
        self.assertEqual(argv[argv.index("--after") + 1], "watchdog-reset")

        uart = [types.SimpleNamespace(device="COM9", vid=0x1A86)]
        with patch.object(flasher, "list_serial_ports", return_value=(uart, None)):
            argv = flasher.global_argv(self.spec, "COM9", 115200)
        self.assertEqual(argv[argv.index("--before") + 1], "default-reset")
        self.assertEqual(argv[argv.index("--after") + 1], "hard-reset")

        # Unknown/manual port keeps the conservative USB-UART fallback.
        with patch.object(flasher, "list_serial_ports", return_value=([], None)):
            argv = flasher.global_argv(self.spec, "COM77", 115200)
        self.assertEqual(argv[argv.index("--before") + 1], "default-reset")
        self.assertEqual(argv[argv.index("--after") + 1], "hard-reset")

    def test_native_usb_preflight_and_flash_use_the_correct_reset_sequence(self):
        native = [types.SimpleNamespace(device="COM8", vid=0x303A)]
        with patch.object(flasher, "list_serial_ports", return_value=(native, None)):
            result, output = self.cli()
        self.assertEqual(result, 0, output)
        self.assertEqual(len(self.calls), 2)
        read, write = self.calls

        self.assertIn("read-flash", read)
        self.assertEqual(read[read.index("--before") + 1], "usb-reset")
        self.assertEqual(read[read.index("--after") + 1], "no-reset")
        self.assertIn("VID=303A", output)
        self.assertIn("--before usb-reset", output)

        self.assertIn("write-flash", write)
        # Preflight already left the chip in ROM download mode.
        self.assertEqual(write[write.index("--before") + 1], "no-reset")
        self.assertEqual(write[write.index("--after") + 1], "watchdog-reset")

    def test_post_reset_probe_retries_access_denied_and_checks_identity(self):
        expected = {"panel": "35", "version": "2.9.8", "fingerprint": "same"}
        upgraded = dict(expected, version="2.9.9")
        with patch.object(flasher_gui.time, "sleep"), patch.object(
            flasher_gui, "probe_device_info", side_effect=[PermissionError(13, "Windows 5"), None, upgraded]
        ) as probe:
            self.assertEqual(flasher_gui.probe_restarted_device("COM6", "35", expected), upgraded)
            self.assertEqual(probe.call_count, 3)
            self.assertTrue(all(call.args == ("COM6",) for call in probe.call_args_list))
        with patch.object(flasher_gui, "probe_device_info", return_value=dict(upgraded, fingerprint="other")):
            with self.assertRaisesRegex(ValueError, "другой ПДА"):
                flasher_gui.probe_restarted_device("COM6", "35", expected)

    def test_gui_manual_port_label_preserves_native_usb_vid(self):
        manifest, error = flasher.load_manifest(self.root)
        self.assertIsNone(error)
        self.assertEqual(
            flasher_gui.selected_port_vid("COM8 [303A:1001] USB Serial/JTAG"),
            0x303A,
        )
        self.assertIsNone(flasher_gui.selected_port_vid("COM8"))

        q = queue.Queue()
        worker = flasher_gui.FlashWorker(
            q, manifest, "COM8 [303A:1001] USB Serial/JTAG",
            "921600", False, True,
        )
        with patch.object(flasher_gui, "request_rom_download", return_value=True), \
                patch.object(flasher_gui, "probe_device_info", return_value={"panel": "35", "version": "2.9.8"}):
            with patch.object(flasher, "list_serial_ports", return_value=([], None)):
                with patch.object(flasher, "run_esptool", side_effect=self.mock_esptool):
                    worker.start()
                    worker.join(timeout=10)
        self.assertFalse(worker.is_alive())
        events = []
        while not q.empty():
            events.append(q.get_nowait())
        self.assertTrue(any(item[0] == "done" and item[1] is True for item in events), events)
        self.assertEqual(len(self.calls), 2)
        read, write = self.calls
        self.assertEqual(read[read.index("--before") + 1], "no-reset")
        self.assertEqual(read[read.index("--after") + 1], "no-reset")
        self.assertEqual(write[write.index("--before") + 1], "no-reset")
        self.assertEqual(write[write.index("--after") + 1], "watchdog-reset")
        logs = "".join(item[1] for item in events if item[0] == "log")
        self.assertIn("--before no-reset", logs)

    def test_running_device_update_requires_usb_j2_service_handshake(self):
        manifest, error = flasher.load_manifest(self.root)
        self.assertIsNone(error)
        q = queue.Queue()
        worker = flasher_gui.FlashWorker(
            q, manifest, "COM8 [303A:1001] USB Serial/JTAG",
            "921600", False, True,
        )
        with patch.object(flasher_gui, "request_rom_download", return_value=False), \
                patch.object(flasher_gui, "probe_device_info", return_value={"panel": "35", "version": "2.9.8"}):
            with patch.object(flasher, "run_esptool", side_effect=self.mock_esptool):
                worker.start()
                worker.join(timeout=10)
        self.assertFalse(worker.is_alive())
        self.assertEqual(self.calls, [])
        events = []
        while not q.empty():
            events.append(q.get_nowait())
        done = next(item for item in events if item[0] == "done")
        self.assertFalse(done[1])
        self.assertIn("не подтвердил переход", done[2])

    def test_running_device_update_rejects_non_native_usb_without_reset(self):
        manifest, error = flasher.load_manifest(self.root)
        self.assertIsNone(error)
        q = queue.Queue()
        worker = flasher_gui.FlashWorker(
            q, manifest, "COM9 [1A86:55D4] USB-UART",
            "921600", False, True,
        )
        with patch.object(flasher_gui, "request_rom_download") as request:
            with patch.object(flasher, "run_esptool", side_effect=self.mock_esptool):
                worker.start()
                worker.join(timeout=10)
        request.assert_not_called()
        self.assertEqual(self.calls, [])
        events = []
        while not q.empty():
            events.append(q.get_nowait())
        done = next(item for item in events if item[0] == "done")
        self.assertFalse(done[1])
        self.assertIn("USB OTG J2", done[2])

    def test_preentered_usb_download_mode_skips_any_reset(self):
        manifest, error = flasher.load_manifest(self.root)
        self.assertIsNone(error)
        with patch.object(flasher, "run_esptool", side_effect=self.mock_esptool):
            self.assertTrue(flasher.prepare_firmware(
                manifest, "COM8", 921600, True, port_vid=0x303A,
                preentered_download=True,
            ))
        self.assertEqual(len(self.calls), 1)
        read = self.calls[0]
        self.assertIn("read-flash", read)
        self.assertEqual(read[read.index("--before") + 1], "no-reset")
        self.assertEqual(read[read.index("--after") + 1], "no-reset")
        write = flasher.build_write_argv(
            manifest, "COM8", 921600, True, initial_no_reset=True)
        self.assertEqual(write[write.index("--before") + 1], "no-reset")
        self.assertEqual(write[write.index("--after") + 1], "watchdog-reset")

    def test_normal_update_reads_layout_before_writing_and_skips_fs(self):
        # Same 0xC00-byte table produced from the pinned CrowPanel 16 MB CSV.
        self.assertEqual(hashlib.sha256(self.device_table[:0xC00]).hexdigest(),
                         "bd0f7954aca2ef7d925ee21aaa1f3dc8822d1d6ce5cbbd26a135e5886bfff6ce")
        result, output = self.cli()
        self.assertEqual(result, 0, output)
        self.assertEqual(len(self.calls), 2, self.calls)
        read, write = self.calls
        self.assertIn("read-flash", read)
        self.assertEqual(read[read.index("--after") + 1], "no-reset")
        self.assertIn("write-flash", write)
        self.assertEqual(write[write.index("--before") + 1], "no-reset")
        self.assertEqual(write[write.index("--after") + 1], "hard-reset")
        names = [Path(arg).name for arg in write if arg.lower().endswith(".bin")]
        self.assertIn("firmware.bin", names)
        self.assertIn("boot_app0.bin", names)  # reset OTA selector to the factory app
        self.assertNotIn("bootloader.bin", names)
        self.assertNotIn("partitions.bin", names)
        self.assertNotIn("littlefs.bin", names)

    def test_application_switch_accepts_different_noncritical_partition_metadata(self):
        # Horizon and Hermes only need the shared app0/otadata/NVS/LittleFS contract.
        # A non-written diagnostics partition may have another label/table entry.
        self.device_table = table(coredump_label="crashdump")
        result, output = self.cli()
        self.assertEqual(result, 0, output)
        self.assertIn("Совместимый переход прошивок", output)
        write = self.calls[-1]
        self.assertIn("firmware.bin", " ".join(write))
        self.assertIn("boot_app0.bin", " ".join(write))
        self.assertNotIn("bootloader.bin", " ".join(write))
        self.assertNotIn("partitions.bin", " ".join(write))
        self.assertNotIn("littlefs.bin", " ".join(write))

        # Replacing the whole partition table remains an explicit, stricter operation.
        self.calls.clear()
        result, output = self.cli("--write-layout")
        self.assertEqual(result, 1, output)
        self.assertEqual(len(self.calls), 1)
        self.assertIn("read-flash", self.calls[0])
        self.assertNotIn("write-flash", str(self.calls))

    def test_application_switch_still_requires_shared_nvs_otadata_and_littlefs(self):
        cases = [
            table(fs_offset=FS_OFFSET + 0x10000, fs_size=FS_SIZE - 0x10000),
            table(nvs_size=0x4000),
            table(fs_subtype=0x83),
        ]
        for value in cases:
            with self.subTest(prefix=value[:32]):
                self.device_table = value
                self.calls.clear()
                result, output = self.cli()
                self.assertEqual(result, 1, output)
                self.assertEqual(len(self.calls), 1)
                self.assertIn("read-flash", self.calls[0])
                self.assertNotIn("write-flash", str(self.calls))

        self.device_table = table()
        self.calls.clear()
        result, output = self.cli()
        self.assertEqual(result, 0, output)

    def test_layout_images_are_written_only_with_explicit_flag(self):
        result, output = self.cli()
        self.assertEqual(result, 0, output)
        write = self.calls[-1]
        self.assertIn("boot_app0.bin", " ".join(write))
        self.assertNotIn("bootloader.bin", " ".join(write))
        self.assertNotIn("partitions.bin", " ".join(write))

        self.calls.clear()
        result, output = self.cli("--write-layout")
        self.assertEqual(result, 0, output)
        write = self.calls[-1]
        self.assertIn("bootloader.bin", " ".join(write))
        self.assertIn("partitions.bin", " ".join(write))
        self.assertIn("boot_app0.bin", " ".join(write))
        self.assertNotIn("littlefs.bin", " ".join(write))

    def test_simulated_write_does_not_modify_fs_or_nvs(self):
        flash = bytearray(b"\xff" * 0x1000000)
        flash[0x8000:0x9000] = self.device_table
        flash[0x9000:0xE000] = b"N" * 0x5000
        ctx = UserContext(FS_SIZE)
        fs = LittleFS(context=ctx, mount=False, block_size=4096, block_count=FS_SIZE // 4096,
                      read_size=16, prog_size=16, cache_size=512, lookahead_size=128)
        fs.format()
        fs.mount()
        fs.makedirs("/chats", exist_ok=True)
        fs.makedirs("/hzmap", exist_ok=True)
        fs.makedirs("/gmmap", exist_ok=True)
        markers = {
            "/chats/saved.txt": b"saved conversation",
            "/horizon.cfg": b"marker-horizon-config",
            "/horizon.msg": b"marker-horizon-messages",
            "/horizon.dos": b"marker-horizon-dossier",
            "/horizon.uptime": b"marker-horizon-uptime",
            "/horizon.battery": b"marker-horizon-battery",
            "/hzmap/my.csv": b"marker-horizon-map",
            "/horizon.cfg": b"marker-horizon-config",
            "/horizon.msg": b"marker-horizon-messages",
            "/horizon.dos": b"marker-horizon-dossier",
            "/horizon.uptime": b"marker-horizon-uptime",
            "/horizon.battery": b"marker-horizon-battery",
            "/gmmap/my.csv": b"marker-horizon-map",
        }
        for path, marker in markers.items():
            with fs.open(path, "wb") as f:
                f.write(marker)
        fs.unmount()
        flash[FS_OFFSET:FS_OFFSET + FS_SIZE] = bytes(ctx.buffer)
        expected_fs = bytes(flash[FS_OFFSET:FS_OFFSET + FS_SIZE])
        expected_nvs = bytes(flash[0x9000:0xE000])
        expected_table = bytes(flash[0x8000:0x9000])
        expected_bootloader = bytes(flash[:0x8000])

        def bus(argv):
            self.calls.append(list(argv))
            if "read-flash" in argv:
                i = argv.index("read-flash")
                off, length = int(argv[i + 1], 0), int(argv[i + 2], 0)
                Path(argv[i + 3]).write_bytes(flash[off:off + length])
            elif "write-flash" in argv:
                args = argv[argv.index("--flash-size") + 2:]
                self.assertEqual(len(args) % 2, 0)
                for off, filename in zip(args[::2], args[1::2]):
                    off, payload = int(off, 0), Path(filename).read_bytes()
                    end = (off + len(payload) + 4095) // 4096 * 4096
                    flash[off:end] = b"\xff" * (end - off)
                    flash[off:off + len(payload)] = payload
            return 0, None

        with patch.object(flasher, "run_esptool", side_effect=bus), redirect_stdout(io.StringIO()) as out:
            result = flasher.main(["--package", str(self.root), "--port", "COM8", "--no-pause"])
        self.assertEqual(result, 0, out.getvalue())
        actual_fs = bytes(flash[FS_OFFSET:FS_OFFSET + FS_SIZE])
        self.assertEqual(actual_fs, expected_fs)
        self.assertEqual(bytes(flash[0x9000:0xE000]), expected_nvs)
        self.assertEqual(bytes(flash[0x8000:0x9000]), expected_table)
        self.assertEqual(bytes(flash[:0x8000]), expected_bootloader)
        self.assertEqual(flash[0xE000:0x10000], b"O" * 0x2000)  # boot_app0 image
        self.assertEqual(flash[0x10000:0x13000], b"F" * 0x3000)
        check, _ = package.data_update.mount_existing(actual_fs, FS_SIZE)
        try:
            for path, marker in markers.items():
                with check.open(path, "rb") as f:
                    self.assertEqual(f.read(), marker, path)
        finally:
            check.unmount()

        # Switch the application a second time (Horizon -> Hermes or reverse):
        # the same data partition and NVS must remain byte-identical.
        (self.root / "firmware.bin").write_bytes(b"H" * 0x3000)
        self.calls.clear()
        with patch.object(flasher, "run_esptool", side_effect=bus), redirect_stdout(io.StringIO()) as out:
            result = flasher.main(["--package", str(self.root), "--port", "COM8", "--no-pause"])
        self.assertEqual(result, 0, out.getvalue())
        self.assertEqual(flash[0x10000:0x13000], b"H" * 0x3000)
        self.assertEqual(bytes(flash[FS_OFFSET:FS_OFFSET + FS_SIZE]), expected_fs)
        self.assertEqual(bytes(flash[0x9000:0xE000]), expected_nvs)
        self.assertEqual(bytes(flash[0x8000:0x9000]), expected_table)
        self.assertEqual(bytes(flash[:0x8000]), expected_bootloader)

    def test_firmware_only_package_still_checks_device(self):
        self.spec["parts"] = self.spec["parts"][:-1]
        self.save()
        result, output = self.cli()
        self.assertEqual(result, 0, output)
        self.assertEqual(len(self.calls), 2)
        self.assertIn("read-flash", self.calls[0])

    def test_mismatched_corrupt_short_or_unreadable_device_never_written(self):
        corrupt_md5 = bytearray(table())
        corrupt_md5[6 * 32 + 16] ^= 1
        cases = [table(FS_OFFSET + 0x10000, FS_SIZE - 0x10000),
                 table(nvs_size=0x4000),  # data layout changed even though FS did not
                 bytes(corrupt_md5), b"\xff" * 0x1000, table()[:-32]]
        for value in cases:
            with self.subTest(size=len(value), prefix=value[:32]):
                self.calls.clear()
                self.device_table = value
                result, output = self.cli()
                self.assertEqual(result, 1, output)
                self.assertEqual(len(self.calls), 1)
                self.assertIn("read-flash", self.calls[0])
                self.assertNotIn("write-flash", str(self.calls))
                self.assertNotIn("erase-flash", str(self.calls))
        self.calls.clear()
        self.read_error = "simulated read failure"
        result, output = self.cli()
        self.assertEqual(result, 1, output)
        self.assertEqual(len(self.calls), 1)
        self.assertNotIn("write-flash", str(self.calls))

    def test_unknown_or_secondary_app_images_rejected_before_serial(self):
        for name, offset in (("app1.bin", 0x650000), ("unexpected.bin", 0x200000)):
            with self.subTest(name=name):
                path = self.root / name
                path.write_bytes(b"X" * 4096)
                self.spec["parts"].append({"offset": offset, "file": name, "tag": ""})
                self.save()
                self.calls.clear()
                result, output = self.cli()
                self.assertEqual(result, 1, output)
                self.assertFalse(self.calls, "unknown image must be rejected before serial access")
                self.spec["parts"].pop()
        self.save()

    def test_untagged_or_wrongly_tagged_fs_rejected_before_serial(self):
        for change in ("untagged", "wrong-offset", "bad-tag"):
            with self.subTest(change=change):
                parts = copy.deepcopy(self.spec["parts"])
                if change == "untagged":
                    parts[-1].pop("tag")
                elif change == "wrong-offset":
                    parts[-1]["offset"] = "0xc80000"
                else:
                    parts[-1]["tag"] = "FS"
                old = self.spec["parts"]
                self.spec["parts"] = parts
                self.save()
                self.calls.clear()
                result, output = self.cli()
                self.assertEqual(result, 1, output)
                self.assertFalse(self.calls, self.calls)
                self.spec["parts"] = old

    def test_overlapping_erase_sectors_and_other_data_are_rejected(self):
        # Image starts in app1 but would erase the first LittleFS sector.
        (self.root / "bad.bin").write_bytes(b"X" * 0x2000)
        for offset in (FS_OFFSET - 0x1000, 0x9000):  # crossing FS / writing NVS
            with self.subTest(offset=offset):
                self.spec["parts"].append({"offset": hex(offset), "file": "bad.bin"})
                self.save()
                self.calls.clear()
                result, output = self.cli()
                self.assertEqual(result, 1, output)
                self.assertFalse(self.calls)
                self.spec["parts"].pop()

    def test_malformed_metadata_is_rejected_without_connecting(self):
        original = copy.deepcopy(self.spec)
        for key, value in (("kind", "map-data"), ("baud", []), ("baud", 0), ("parts", None)):
            with self.subTest(key=key, value=value):
                self.spec = copy.deepcopy(original)
                self.spec[key] = value
                self.save()
                self.calls.clear()
                result, output = self.cli()
                self.assertEqual(result, 1, output)
                self.assertFalse(self.calls)
        self.spec = original

    def test_bad_or_missing_package_partition_table_and_path_escape(self):
        (self.root.parent / "outside.bin").write_bytes(b"X")
        original = copy.deepcopy(self.spec)
        cases = [
            [p for p in original["parts"] if p["file"] != "partitions.bin"],
            original["parts"] + [{"offset": "0x20000", "file": "../outside.bin"}],
            original["parts"] + [{"offset": "0x20000", "file": "C:/outside.bin"}],
            original["parts"] + [{"offset": "0x20000", "file": "dir\\outside.bin"}],
            original["parts"] + [{"offset": "-0x1000", "file": "firmware.bin"}],
            original["parts"] + [{"offset": "0x1000000", "file": "firmware.bin"}],
        ]
        for parts in cases:
            with self.subTest(parts=parts):
                self.spec["parts"] = parts
                self.save()
                self.calls.clear()
                result, output = self.cli("--erase-all", "--write-fs", "--write-layout")
                self.assertEqual(result, 1, output)
                self.assertFalse(self.calls)
        self.spec = original
        self.save()
        (self.root / "partitions.bin").write_bytes(b"bad")
        result, output = self.cli("--erase-all", "--write-fs", "--write-layout")
        self.assertEqual(result, 1, output)
        self.assertFalse(self.calls)

    def test_local_symlink_to_outside_package_is_rejected(self):
        outside = self.root.parent / "outside.bin"
        outside.write_bytes(b"X" * 4096)
        link = self.root / "link.bin"
        try:
            link.symlink_to(outside)
        except OSError as e:  # creating symlinks may require privileges on Windows
            self.skipTest(f"cannot create symlink: {e}")
        self.spec["parts"].append({"offset": "0x20000", "file": "link.bin"})
        self.save()
        result, output = self.cli("--erase-all", "--write-fs", "--write-layout")
        self.assertEqual(result, 1, output)
        self.assertFalse(self.calls)

    def test_builder_rejects_inconsistent_offset_and_damaged_table(self):
        out = self.root.parent / "made"
        args = [sys.executable, str(HERE / "make_package.py"), "--build", str(self.root),
                "--out", str(out), "--zip"]
        bad_offset = subprocess.run(args + ["--fs-offset", "0x10000"], capture_output=True, text=True,
                                    encoding="utf-8", errors="replace")
        self.assertNotEqual(bad_offset.returncode, 0, bad_offset.stdout + bad_offset.stderr)
        self.assertFalse(out.with_suffix(".zip").exists())
        (self.root / "partitions.bin").write_bytes(b"damaged")
        bad_table = subprocess.run(args + ["--force"], capture_output=True, text=True,
                                   encoding="utf-8", errors="replace")
        self.assertNotEqual(bad_table.returncode, 0, bad_table.stdout + bad_table.stderr)
        self.assertFalse(out.with_suffix(".zip").exists())

    def test_builder_accepts_exact_full_image_and_matching_offset(self):
        out = self.root.parent / "good"
        result = subprocess.run([sys.executable, str(HERE / "make_package.py"),
                                 "--build", str(self.root), "--out", str(out), "--zip",
                                 "--fs-offset", hex(FS_OFFSET)], capture_output=True, text=True,
                                encoding="utf-8", errors="replace")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        with package.ZipPackage(str(out) + ".zip") as pkg:
            self.assertTrue(pkg.ok, pkg.error)

    def test_changed_manifest_is_revalidated_before_connecting(self):
        manifest, error = flasher.load_manifest(self.root)
        self.assertIsNone(error)
        manifest["parts"][-1]["tag"] = ""  # changed after the first load
        with patch.object(flasher, "run_esptool", side_effect=self.mock_esptool):
            with self.assertRaises(ValueError):
                flasher.prepare_firmware(manifest, "COM8", 921600, True)
        self.assertFalse(self.calls)

    def test_zip_rejects_an_untagged_fs_before_confirmation(self):
        self.spec["parts"][-1].pop("tag")
        self.save()
        archive = self.root.parent / "bad.zip"
        with zipfile.ZipFile(archive, "w") as zf:
            for file in self.root.iterdir():
                zf.write(file, file.name)
        with package.ZipPackage(str(archive)) as pkg:
            self.assertFalse(pkg.ok)

    def test_fs_replacement_checks_device_layout_unless_whole_chip_is_erased(self):
        result, output = self.cli("--write-fs")
        self.assertEqual(result, 0, output)
        self.assertEqual(len(self.calls), 2)
        self.assertIn("read-flash", self.calls[0])
        self.assertIn("write-flash", self.calls[1])
        self.assertTrue(any(arg.endswith("littlefs.bin") for arg in self.calls[1]))
        self.assertEqual(self.calls[1][self.calls[1].index("--before") + 1], "no-reset")

        self.calls.clear()
        self.device_table = table(FS_OFFSET + 0x10000, FS_SIZE - 0x10000)
        result, output = self.cli("--write-fs")
        self.assertEqual(result, 1, output)
        self.assertEqual(len(self.calls), 1)
        self.assertIn("read-flash", self.calls[0])

    def test_preflight_uses_conservative_baud_but_preserves_write_choice(self):
        result, output = self.cli("--baud", "921600")
        self.assertEqual(result, 0, output)
        read, write = self.calls
        self.assertIn("read-flash", read)
        self.assertEqual(read[read.index("--baud") + 1], "115200")
        self.assertIn("write-flash", write)
        self.assertEqual(write[write.index("--baud") + 1], "921600")

    def test_native_rom_preflight_retries_only_the_read_after_write_timeout(self):
        manifest, error = flasher.load_manifest(self.root)
        self.assertIsNone(error)
        calls = []

        def run(argv):
            calls.append(argv)
            if len(calls) <= 2:
                return None, "esptool: Write timeout"
            return self.mock_esptool(argv)

        with patch.object(flasher.time, "sleep"), patch.object(flasher, "run_esptool", side_effect=run):
            self.assertEqual(flasher.program_firmware(manifest, "COM6", 921600, True,
                                                    port_vid=flasher.VID_ESP_JTAG,
                                                    preentered_download=True), (0, None))
        self.assertEqual(len(calls), 4)
        self.assertTrue(all("read-flash" in argv and "--erase-all" not in argv for argv in calls[:3]))
        self.assertTrue(all(argv[argv.index("--before") + 1] == "no-reset" for argv in calls))
        self.assertIn("write-flash", calls[-1])

        with patch.object(flasher.time, "sleep"), patch.object(
            flasher, "run_esptool", return_value=(None, "esptool: Write timeout")
        ) as failed:
            with self.assertRaisesRegex(RuntimeError, "запись запрещена"):
                flasher.program_firmware(manifest, "COM6", 921600, True,
                                         port_vid=flasher.VID_ESP_JTAG, preentered_download=True)
        self.assertEqual(failed.call_count, 3)
        self.assertTrue(all("read-flash" in call.args[0] for call in failed.call_args_list))

    def test_map_patch_rejection_restarts_only_when_no_flash_write_was_attempted(self):
        transport = Mock()
        from contextlib import nullcontext
        transport.session.return_value = nullcontext()
        transport.write_attempted = False
        info = {"panel": "35", "node": "same"}
        with patch.object(flasher_gui, "probe_restarted_device", return_value=info) as probe:
            with self.assertRaisesRegex(flasher_gui.data_update.MapPatchRejected, "Запуск прежней прошивки подтверждён"):
                with flasher_gui.map_write_session(transport, "COM6", info):
                    raise flasher_gui.data_update.MapPatchRejected("недостаточно места")
        transport.restart_without_write.assert_called_once_with()
        probe.assert_called_once_with("COM6", "35", info)
        transport.reset_mock()
        transport.write_attempted = True
        with self.assertRaisesRegex(RuntimeError, "неопределённая запись"):
            with flasher_gui.map_write_session(transport, "COM6", info):
                raise RuntimeError("неопределённая запись")
        transport.restart_without_write.assert_not_called()

    def test_serial_noise_still_refuses_write_and_erase(self):
        self.read_error = "Serial data stream stopped: Possible serial noise or corruption."
        result, output = self.cli("--baud", "921600")
        self.assertEqual(result, 1, output)
        self.assertEqual(len(self.calls), 1)
        self.assertIn("read-flash", self.calls[0])
        self.assertIn("115200", output)
        self.assertIn("запись запрещена", output)
        self.assertNotIn("запись через него не пойдёт", output)

    def test_partial_fs_image_never_used_for_explicit_erase(self):
        (self.root / "littlefs.bin").write_bytes(b"partial")
        result, output = self.cli("--erase-all", "--write-fs", "--write-layout")
        self.assertEqual(result, 1, output)
        self.assertFalse(self.calls)

    def test_explicit_full_erase_does_not_require_existing_device_table(self):
        self.device_table = b"\xff" * 0x1000  # new, unformatted device
        result, output = self.cli("--erase-all", "--write-fs", "--write-layout")
        self.assertEqual(result, 0, output)
        self.assertEqual(len(self.calls), 1)
        self.assertIn("--erase-all", self.calls[0])
        self.assertIn("write-flash", self.calls[0])
        self.assertTrue(any(arg.endswith("littlefs.bin") for arg in self.calls[0]))

    def test_gui_worker_preflights_then_writes_without_fs(self):
        manifest, error = flasher.load_manifest(self.root)
        self.assertIsNone(error)
        q = queue.Queue()
        worker = flasher_gui.FlashWorker(
            q, manifest, "COM8 [303A:1001] USB Serial/JTAG", "921600", False, True)
        with patch.object(flasher_gui, "request_rom_download", return_value=True), \
                patch.object(flasher_gui, "probe_device_info", return_value={"panel": "35", "version": "2.9.8"}):
            with patch.object(flasher, "run_esptool", side_effect=self.mock_esptool):
                worker.start()
                worker.join(timeout=10)
        self.assertFalse(worker.is_alive())
        events = []
        while not q.empty():
            events.append(q.get_nowait())
        self.assertTrue(any(item[0] == "done" and item[1] is True for item in events), events)
        self.assertEqual(len(self.calls), 2)
        self.assertIn("read-flash", self.calls[0])
        self.assertIn("write-flash", self.calls[1])
        self.assertFalse(any(arg.endswith("littlefs.bin") for arg in self.calls[1]))
        self.assertEqual(self.calls[1][self.calls[1].index("--before") + 1], "no-reset")

    def test_gui_worker_manual_rom_mode_skips_usb_service_handshake(self):
        manifest, error = flasher.load_manifest(self.root)
        self.assertIsNone(error)
        q = queue.Queue()
        worker = flasher_gui.FlashWorker(
            q, manifest, "COM8", "921600", False, True, manual_boot=True)
        with patch.object(flasher_gui, "request_rom_download") as request:
            with patch.object(flasher, "run_esptool", side_effect=self.mock_esptool):
                worker.start()
                worker.join(timeout=10)
        self.assertFalse(worker.is_alive())
        request.assert_not_called()
        events = []
        while not q.empty():
            events.append(q.get_nowait())
        self.assertTrue(any(item[0] == "done" and item[1] is True for item in events), events)
        self.assertEqual(len(self.calls), 2)
        self.assertEqual(self.calls[0][self.calls[0].index("--before") + 1], "no-reset")
        self.assertEqual(self.calls[1][self.calls[1].index("--before") + 1], "no-reset")
        self.assertFalse(any(arg.endswith("littlefs.bin") for arg in self.calls[1]))

    def test_gui_worker_full_erase_allows_a_blank_device(self):
        manifest, error = flasher.load_manifest(self.root)
        self.assertIsNone(error)
        self.device_table = b"\xff" * 0x1000
        q = queue.Queue()
        worker = flasher_gui.FlashWorker(q, manifest, "COM8", "921600", True, False,
                                         write_layout=True)
        with patch.object(flasher, "run_esptool", side_effect=self.mock_esptool):
            worker.start()
            worker.join(timeout=10)
        self.assertFalse(worker.is_alive())
        events = []
        while not q.empty():
            events.append(q.get_nowait())
        self.assertTrue(any(item[0] == "done" and item[1] is True for item in events), events)
        self.assertEqual(len(self.calls), 1)
        self.assertIn("--erase-all", self.calls[0])
        self.assertIn("write-flash", self.calls[0])
        self.assertTrue(any(arg.endswith("littlefs.bin") for arg in self.calls[0]))

    def test_5_inch_ch340_factory_flash_uses_one_connection(self):
        manifest, error = flasher.load_manifest(self.root)
        self.assertIsNone(error)
        manifest["panel"] = "50"
        events = queue.Queue()
        worker = flasher_gui.FlashWorker(
            events, manifest, "COM3 [1A86:7522] USB-SERIAL CH340K", "921600",
            True, False, write_layout=True, manual_boot=True,
        )
        chip = Mock(CHIP_NAME="ESP32-S3", IS_STUB=True)
        esptool = types.SimpleNamespace(detect_chip=Mock(return_value=chip),
                                        run_stub=Mock(return_value=chip), reset_chip=Mock())
        with patch.dict(sys.modules, {"esptool": esptool}), \
                patch.object(flasher_gui, "probe_device_info", return_value={"panel": "50", "version": "2.9.8"}):
            with patch.object(flasher, "run_esptool", side_effect=self.mock_esptool):
                worker.start()
                worker.join(timeout=10)
        self.assertFalse(worker.is_alive())
        self.assertEqual(len(self.calls), 1)
        self.assertIn("--erase-all", self.calls[0])
        self.assertIn("write-flash", self.calls[0])
        self.assertEqual(self.calls[0][self.calls[0].index("--before") + 1], "no-reset")
        self.assertEqual(self.calls[0][self.calls[0].index("--after") + 1], "no-reset-stub")
        esptool.detect_chip.assert_called_once_with("COM3", baud=115200, connect_mode="no-reset")
        esptool.reset_chip.assert_called_once_with(chip, "watchdog-reset")

    def test_5_inch_factory_write_failure_leaves_rom_session_for_recovery(self):
        manifest, error = flasher.load_manifest(self.root)
        self.assertIsNone(error)
        manifest["panel"] = "50"
        chip = Mock(CHIP_NAME="ESP32-S3", IS_STUB=True)
        esptool = types.SimpleNamespace(detect_chip=Mock(return_value=chip),
                                        run_stub=Mock(return_value=chip), reset_chip=Mock())
        with patch.dict(sys.modules, {"esptool": esptool}):
            with patch.object(flasher, "run_esptool", return_value=(2, "flash write failed")) as run:
                with self.assertRaisesRegex(RuntimeError, "flash write failed"):
                    flasher.program_firmware(manifest, "COM3", 921600, False, True, True,
                                             port_vid=0x1A86, preentered_download=True)
        run.assert_called_once()
        self.assertIn("--erase-all", run.call_args.args[0])
        esptool.reset_chip.assert_not_called()
        chip._port.close.assert_called_once()

    def test_5_inch_update_keeps_partition_read_and_write_in_one_stub(self):
        manifest, error = flasher.load_manifest(self.root)
        self.assertIsNone(error)
        manifest["panel"] = "50"
        chip = Mock(CHIP_NAME="ESP32-S3", IS_STUB=True)
        esptool = types.SimpleNamespace(detect_chip=Mock(return_value=chip),
                                        run_stub=Mock(return_value=chip), reset_chip=Mock())
        with patch.dict(sys.modules, {"esptool": esptool}):
            with patch.object(flasher, "run_esptool", side_effect=self.mock_esptool) as run:
                status = flasher.program_firmware(manifest, "COM3", 921600, True,
                                                  port_vid=0x1A86, preentered_download=True)
        self.assertEqual(status, (0, None))
        esptool.detect_chip.assert_called_once_with("COM3", baud=115200, connect_mode="no-reset")
        esptool.reset_chip.assert_called_once_with(chip, "watchdog-reset")
        self.assertIn("read-flash", self.calls[0])
        self.assertIn("write-flash", self.calls[1])
        self.assertFalse(any(arg.endswith("littlefs.bin") for arg in self.calls[1]))
        self.assertEqual([call.kwargs["esp"] for call in run.call_args_list], [chip, chip])

    @staticmethod
    def rom_link(silent_attempts=0):
        # Real esptool ROM SYNC takes eight SLIP responses from the same UART.
        link = Mock(port="COM12", is_open=True, timeout=0.12, dtr=False, rts=False)
        link.inWaiting.return_value = 0
        link.write.side_effect = len
        frame = bytes.fromhex("c0 01 08 04 00 07 07 12 20 00 00 00 00 c0")
        link.read.side_effect = [b""] * silent_attempts + [frame * 8]
        return link

    def test_map_ch340_sync_before_reset_and_manual_recovery(self):
        import esptool
        info = {"panel": "50", "node": "same"}
        for misses, action in ((0, "ready"), (2, "late"), (3, "auto"), (6, "manual"), (6, "cancel")):
            with self.subTest(action=action):
                _, transport = flasher_gui.map_transport({"chip": "esp32s3"}, "COM12", 921600,
                                                         flasher.VID_CH340, info)
                link = self.rom_link(misses)
                chip = Mock(CHIP_NAME="ESP32-S3", IS_STUB=True, _port=link)
                manual = Mock(return_value=action != "cancel")
                with patch.object(flasher_gui, "request_rom_download", return_value=link), \
                        patch.object(esptool, "detect_chip", return_value=chip) as detect, \
                        patch.object(esptool, "run_stub", return_value=chip) as stub, \
                        patch.object(esptool, "reset_chip") as reset, patch("time.sleep"), \
                        patch.object(flasher_gui, "probe_restarted_device", return_value=None), \
                        patch.object(flasher, "run_esptool") as command:
                    session = flasher_gui.map_write_session(transport, "COM12", info, manual_boot=manual)
                    if action == "cancel":
                        with self.assertRaisesRegex(flasher_gui.data_update.MapPatchRejected, "отменён"):
                            with session:
                                self.fail("cancelled operation reached the partition table")
                        detect.assert_not_called()
                        stub.assert_not_called()
                        reset.assert_not_called()
                    else:
                        with session:
                            detect.assert_called_once_with(link, baud=115200, connect_mode="no-reset")
                            stub.assert_called_once_with(chip)
                        reset.assert_called_once_with(chip, "watchdog-reset")
                    command.assert_not_called()
                self.assertEqual([c.args[0] for c in link.setRTS.call_args_list], [True, False] if misses >= 3 else [])
                self.assertEqual(manual.call_count, int(misses == 6))
                link.open.assert_not_called()
                link.close.assert_called_once()
                self.assertFalse(transport.write_attempted)

    def test_map_ch340_lost_port_cannot_trigger_reset_or_flash(self):
        import esptool
        _, transport = flasher_gui.map_transport({"chip": "esp32s3"}, "COM12", 921600,
                                                 flasher.VID_CH340, {"panel": "50"})
        link = self.rom_link()
        link.read.side_effect = OSError("COM12 disconnected")
        with patch.object(esptool, "detect_chip") as detect, patch.object(flasher, "run_esptool") as command:
            with self.assertRaisesRegex(RuntimeError, "COM12"):
                transport.confirm_map_rom(link)
            detect.assert_not_called()
            command.assert_not_called()
        link.open.assert_not_called()
        link.setRTS.assert_not_called()
        link.close.assert_called_once()

    def test_manual_map_boot_confirmation_belongs_to_current_worker(self):
        worker = Mock()
        worker.is_alive.return_value = True
        answer = queue.Queue()
        app = types.SimpleNamespace(worker=worker)
        with patch.object(flasher_gui.messagebox, "askretrycancel", return_value=True) as ask:
            flasher_gui.App._confirm_map_boot(app, Mock(), answer, "COM12")
            self.assertFalse(answer.get_nowait())
            ask.assert_not_called()
            flasher_gui.App._confirm_map_boot(app, worker, answer, "COM12")
            self.assertTrue(answer.get_nowait())
            self.assertIn("COM12", ask.call_args.args[1])
            self.assertEqual(ask.call_args.kwargs["default"], "cancel")

    def test_map_ch340_full_project_after_silent_rom(self):
        import esptool
        from PIL import Image
        data = flasher_gui.editor_data
        jpg = io.BytesIO()
        Image.new("RGB", (480, 320), (20, 50, 90)).save(jpg, "JPEG")
        project = data.MapSetProject(data.MapProject(jpg.getvalue()), preview=True, panel="50")
        project.add_tab(1, "Upper", data.MapProject(jpg.getvalue()))
        self.assertEqual(data.estimate_image_bytes(project), 1382400)
        ctx = UserContext(FS_SIZE)
        fs = LittleFS(context=ctx, mount=False, block_size=4096, block_count=FS_SIZE // 4096,
                      read_size=16, prog_size=16, cache_size=512, lookahead_size=128)
        fs.format()
        fs.mount()
        with fs.open("/chat.log", "wb") as f:
            f.write(b"preserve")
        fs.unmount()
        original = bytes(ctx.buffer)
        flash = bytearray(original)
        link = self.rom_link(3)
        chip = Mock(CHIP_NAME="ESP32-S3", IS_STUB=True, _port=link)
        chip.read_mac.return_value = (2, 1, 2, 3, 4, 5)
        operations = []

        def bus(argv, esp):
            self.assertIs(esp, chip)
            self.assertIn("no-reset-stub", argv)
            if "read-flash" in argv:
                offset = int(argv[-3], 0)
                if offset == 0x8000:
                    chip.change_baud.assert_not_called()
                    operations.append("table")
                    Path(argv[-1]).write_bytes(self.device_table)
                else:
                    self.assertEqual(offset, FS_OFFSET)
                    self.assertEqual(chip.change_baud.call_args.args, (460800,))
                    operations.append("read")
                    Path(argv[-1]).write_bytes(flash)
            else:
                self.assertIn("write-flash", argv)
                self.assertEqual(int(argv[-2], 0), FS_OFFSET)
                self.assertEqual(next(self.root.rglob("hz-littlefs-*.bin")).read_bytes(), original)
                self.assertEqual(chip.change_baud.call_args.args, (921600,))
                operations.append("write")
                flash[:] = Path(argv[-1]).read_bytes()
            return 0, None

        worker = flasher_gui.MapUploadWorker(queue.Queue(), project, "COM12", 921600, flasher.VID_CH340)
        with patch.object(flasher_gui, "service_device", return_value={"panel": "50", "version": "2.11.19"}), \
                patch.object(flasher_gui, "request_rom_download", return_value=link), \
                patch.object(esptool, "detect_chip", return_value=chip) as detect, \
                patch.object(esptool, "run_stub", return_value=chip), patch.object(esptool, "reset_chip") as reset, \
                patch.object(Path, "home", return_value=self.root), patch("time.sleep"), \
                patch.object(worker, "manual_boot", side_effect=AssertionError("automatic recovery expected")), \
                patch.object(flasher, "run_esptool", side_effect=bus):
            self.assertTrue(worker.upload()[0])
        detect.assert_called_once_with(link, baud=115200, connect_mode="no-reset")
        reset.assert_called_once_with(chip, "watchdog-reset")
        self.assertEqual(operations, ["table", "table", "read", "read", "write", "read"])
        link.open.assert_not_called()
        link.close.assert_called_once()
        checked, _ = flasher_gui.data_update.mount_existing(bytes(flash), FS_SIZE)
        try:
            with checked.open("/chat.log", "rb") as f:
                self.assertEqual(f.read(), b"preserve")
            for name in ("map.rgb565", "map1.rgb565", "map_preview.rgb565"):
                self.assertGreater(checked.stat("/gmmap/" + name).size, 0)
        finally:
            checked.unmount()

    def test_map_uart_checks_table_before_speed_and_recovers_failed_switch(self):
        info = {"panel": "50", "node": "same"}
        chip = Mock(CHIP_NAME="ESP32-S3", IS_STUB=True)
        chip.read_mac.return_value = (2, 1, 2, 3, 4, 5)
        chip.change_baud.side_effect = RuntimeError("line speed")
        esp = types.SimpleNamespace(detect_chip=Mock(return_value=chip),
                                    run_stub=Mock(return_value=chip), reset_chip=Mock())
        manifest = {"chip": "esp32s3", "fs_offset": FS_OFFSET, "fs_size": FS_SIZE}
        chip._port.port = "COM3"
        _, transport = flasher_gui.map_transport(manifest, "COM3", 921600, flasher.VID_CH340, info)

        def read(argv, esp):
            chip.change_baud.assert_not_called()
            return self.mock_esptool(argv, esp)

        with patch.object(flasher_gui, "request_rom_download", return_value=chip._port) as boot, \
                patch.object(transport, "_prepare_ch340_map_rom"), \
                patch.dict(sys.modules, {"esptool": esp}), patch.object(flasher_gui.data_update, "validate_manifest"), \
                patch.object(flasher, "run_esptool", side_effect=read), \
                patch.object(flasher_gui, "probe_restarted_device", return_value=info) as probe:
            with self.assertRaisesRegex(flasher_gui.data_update.MapPatchRejected, "line speed"):
                with flasher_gui.map_write_session(transport, "COM3", info):
                    flasher_gui.data_update.update_device(manifest, self.root, {"map"}, "COM3", 921600,
                                                          backup_dir=self.root, transport=transport)
        boot.assert_called_once_with("COM3", expected=info, keep_open=True)
        esp.detect_chip.assert_called_once_with(chip._port, baud=115200, connect_mode="no-reset")
        chip._port.close.assert_called_once()
        self.assertEqual(len(self.calls), 1)
        self.assertIn("read-flash", self.calls[0])
        chip.change_baud.assert_called_once_with(460800)
        esp.reset_chip.assert_called_once_with(chip, "watchdog-reset")
        probe.assert_called_once_with("COM3", "50", info)
        self.assertFalse(transport.write_attempted)

    def test_map_uart_read_recovery_and_write_barriers(self):
        import esptool
        data = flasher_gui.data_update
        for case in ("recover", "short_file", "second_read", "repeat", "other_chip", "other_table",
                     "disconnect", "different_copies", "before_write", "cancel", "write_failure", "readback"):
            with self.subTest(case=case):
                root = self.root / case
                info = {"panel": "50"}
                manifest = {"chip": "esp32s3", "fs_offset": FS_OFFSET, "fs_size": FS_SIZE}
                _, transport = flasher_gui.map_transport(manifest, "COM12", 921600, flasher.VID_CH340, info)
                link = self.rom_link()
                chip = Mock(CHIP_NAME="ESP32-S3", IS_STUB=True, _port=link)
                chip.read_mac.return_value = (2, 1, 2, 3, 4, 5)
                original, image = b"A" * FS_SIZE, b"B" * FS_SIZE
                reads, writes, tables = [], [], []
                recover = case in ("recover","short_file","second_read","repeat","other_chip","other_table","disconnect")

                def bus(argv, esp):
                    self.assertIs(esp, chip)
                    self.assertFalse("erase-flash" in argv or "erase-region" in argv)
                    path = Path(argv[-1])
                    if "write-flash" in argv:
                        self.assertEqual(next(root.glob("*.bin")).read_bytes(), original)
                        self.assertEqual(path.read_bytes(), image)
                        writes.append(transport.baud)
                        return (1, "write timeout") if case == "write_failure" else (0, None)
                    self.assertIn("read-flash", argv)
                    if argv[-3] == "0x8000":
                        tables.append(transport.baud)
                        changed = case == "other_table" and len(tables) > 1
                        path.write_bytes(table(coredump_label="other") if changed else self.device_table)
                        return 0, None
                    self.assertEqual((int(argv[-3], 0), int(argv[-2], 0)), (FS_OFFSET, FS_SIZE))
                    reads.append(transport.baud)
                    if writes:
                        if case == "readback":
                            return 1, "Digest mismatch"
                        path.write_bytes(image)
                    elif recover and (case == "repeat" or len(reads) == (2 if case == "second_read" else 1)):
                        path.write_bytes(original[:3998])
                        if case == "other_chip":
                            chip.read_mac.return_value = (2, 9, 9, 9, 9, 9)
                        if case == "disconnect":
                            link.is_open = False
                        if case != "short_file":
                            return 1, "Corrupt data, expected 0x1000 bytes but received 0xf9e bytes."
                    else:
                        path.write_bytes(image if case == "different_copies" and len(reads)==2 else original)
                    return 0, None

                def patch_image(snapshot, *args, **kwargs):
                    self.assertEqual(snapshot, original)
                    if case == "cancel":
                        raise ValueError("отменено")
                    if case == "before_write":
                        chip.read_mac.return_value = (2, 9, 9, 9, 9, 9)
                    return image

                def upload():
                    with flasher_gui.map_write_session(transport, "COM12", info):
                        data.update_device(manifest, self.root, {"map"}, "COM12", 921600,
                                           backup_dir=root, transport=transport)

                success = case in ("recover", "short_file", "second_read")
                with patch.object(flasher_gui, "request_rom_download", return_value=link), \
                        patch.object(flasher_gui, "probe_restarted_device", return_value=info), \
                        patch.object(transport, "_prepare_ch340_map_rom"), \
                        patch.object(esptool, "detect_chip", return_value=chip) as detect, \
                        patch.object(esptool, "run_stub", return_value=chip) as stub, \
                        patch.object(esptool, "reset_chip") as reset, patch("time.sleep"), \
                        patch.object(data, "validate_manifest"), patch.object(data, "patch_image", side_effect=patch_image), \
                        patch.object(flasher, "run_esptool", side_effect=bus):
                    if success:
                        upload()
                        self.assertEqual(reads, [460800]*(2 if case=="second_read" else 1)+[115200]*3)
                        self.assertEqual(tables, [115200,115200])
                        reset.assert_called_once_with(chip, "watchdog-reset")
                    elif case in ("write_failure","readback"):
                        with self.assertRaisesRegex(RuntimeError, "Резервная копия"):
                            upload()
                        reset.assert_not_called()
                    else:
                        with self.assertRaisesRegex(data.MapPatchRejected, "Запись не начата"):
                            upload()
                        if case in ("other_chip", "disconnect"):
                            reset.assert_not_called()
                            self.assertEqual(stub.call_count, 1)
                        if case == "repeat":
                            self.assertEqual(reads, [460800,115200])
                    self.assertEqual(writes, [921600] if success or case in ("write_failure","readback") else [])
                    self.assertEqual(detect.call_count, 2 if recover and case!="disconnect" else 1)
                    self.assertTrue(all(c.args[0] is link for c in detect.call_args_list))
                    if not success and case not in ("cancel","before_write","write_failure","readback"):
                        self.assertFalse(list(root.glob("*.bin")))
                    link.open.assert_not_called()

    def test_map_uart_sync_failure_and_wrong_chip_never_reset_or_write(self):
        info = {"panel": "50", "node": "same"}
        for failure in ("no_data", "wrong_chip", "no_ready"):
            with self.subTest(failure=failure):
                _, transport = flasher_gui.map_transport({"chip": "esp32s3"}, "COM12", 921600,
                                                         flasher.VID_CH340, info)
                link = Mock(port="COM12")
                chip = Mock(CHIP_NAME="ESP32-C3", _port=link)
                esp = types.SimpleNamespace(detect_chip=Mock(return_value=chip), run_stub=Mock(), reset_chip=Mock())
                if failure == "no_data":
                    esp.detect_chip.side_effect = RuntimeError("No serial data received")
                with patch.object(flasher_gui, "request_rom_download", return_value=link if failure!="no_ready" else False), \
                        patch.object(transport, "_prepare_ch340_map_rom") as sync, \
                        patch.dict(sys.modules, {"esptool": esp}), patch.object(flasher, "run_esptool") as command, \
                        patch.object(flasher_gui, "probe_restarted_device", return_value=None) as probe:
                    with self.assertRaisesRegex(flasher_gui.data_update.MapPatchRejected, "Запись не начата"):
                        with flasher_gui.map_write_session(transport, "COM12", info):
                            self.fail("no partition access before ROM sync and model check")
                if failure == "no_ready":
                    sync.assert_not_called()
                    esp.detect_chip.assert_not_called()
                else:
                    link.close.assert_called_once()
                probe.assert_called_once_with("COM12", "50", info)
                esp.run_stub.assert_not_called()
                esp.reset_chip.assert_not_called()
                command.assert_not_called()
                self.assertFalse(transport.write_attempted)

    def test_map_preflight_retries_on_confirmed_native_port_only(self):
        info = {"panel": "35", "node": "same"}
        with patch.object(flasher_gui, "request_rom_download", return_value=True):
            _, transport = flasher_gui.map_transport({"chip": "esp32s3"}, "COM6", 921600,
                                                     flasher.VID_ESP_JTAG, info)
        valid = self.device_table
        def read(argv):
            self.device_table = valid if self.calls else valid[:0xf57]
            return self.mock_esptool(argv)
        with patch.object(flasher.time, "sleep"), patch.object(flasher, "run_esptool", side_effect=read):
            result = flasher_gui.data_update.read_map_partition(transport, transport.argv(after="no-reset"),
                                                               self.root / "table.tmp")
        self.assertEqual(result[:2], (FS_OFFSET, FS_SIZE))
        self.assertEqual(len(self.calls), 2)
        self.assertEqual(self.calls[0], self.calls[1])
        self.assertIn("115200", self.calls[0])
        self.assertFalse(transport.write_attempted)

    def test_map_zip_routes_legacy_confirmation_to_its_own_worker(self):
        from contextlib import nullcontext
        events = queue.Queue()
        worker = flasher_gui.MapDataWorker(events, "maps.zip", "COM6", 0x303A)
        pkg = types.SimpleNamespace(ok=True, manifest={"kind": "map-data"}, pkgdir="data")
        with patch.object(package, "ZipPackage", return_value=nullcontext(pkg)), \
             patch.object(flasher_gui, "upload_map_data", return_value="backup.bin") as upload:
            worker.upload()
        self.assertEqual(upload.call_args.args[3], {"map", "points"})
        self.assertEqual(upload.call_args.kwargs["confirm_legacy"], worker.confirm_legacy)
        self.assertEqual(upload.call_args.kwargs["manual_boot"], worker.manual_boot)

    def test_map_confirmation_waits_for_the_current_request(self):
        import threading
        events = queue.Queue()
        worker = flasher_gui.MapUploadWorker(events, Mock(), "COM3", 115200)
        result = []
        def ask():
            result.append(worker.confirm_legacy(2, 2, 1996800, "copy.bin"))
        thread = threading.Thread(target=ask, daemon=True)
        thread.start()
        kind, owner, answer, *details = events.get(timeout=3)
        self.assertEqual((kind, owner), ("legacy_maps", worker))
        self.assertEqual(details, [2, 2, 1996800, "copy.bin"])
        self.assertEqual(result, [])
        answer.put(False)
        thread.join(3)
        self.assertEqual(result, [False])

    def test_map_refusal_is_logged_without_traceback(self):
        events = queue.Queue()
        worker = flasher_gui.MapUploadWorker(events, Mock(), "COM3", 115200)
        with patch.object(worker, "upload", side_effect=flasher_gui.data_update.MapPatchRejected("недостаточно места")):
            worker.run()
        messages = list(events.queue)
        self.assertEqual(messages[-1], ("done", False, "недостаточно места"))
        self.assertIn("недостаточно места", str(messages[:-1]))
        self.assertNotIn("Traceback", str(messages))

    def test_uart_prewrite_failures_restart_without_writing(self):
        manifest, _ = flasher.load_manifest(self.root)
        manifest["panel"] = "50"
        for failure, attempts in (("speed", 1), ("digest mismatch", 3),
                                  ("Corrupt data, expected 0x1000 bytes but received 0xf57 bytes.", 3)):
            with self.subTest(failure=failure):
                self.calls.clear()
                chip = Mock(CHIP_NAME="ESP32-S3", IS_STUB=True)
                chip.change_baud.side_effect = RuntimeError("speed")
                esp = types.SimpleNamespace(detect_chip=Mock(return_value=chip),
                                            run_stub=Mock(return_value=chip), reset_chip=Mock())
                self.read_error = None if failure == "speed" else failure
                writing = Mock()
                with patch.dict(sys.modules, {"esptool": esp}), patch.object(flasher.time, "sleep"), patch.object(
                        flasher, "run_esptool", side_effect=self.mock_esptool):
                    with self.assertRaises(flasher.PreflightRejected):
                        flasher.program_firmware(manifest, "COM3", 921600, True, port_vid=0x1A86,
                                                 preentered_download=True, writing=writing)
                self.assertEqual(len(self.calls), attempts)
                self.assertTrue(all("read-flash" in cmd and "COM3" in cmd for cmd in self.calls))
                writing.assert_not_called()
                esp.detect_chip.assert_called_once()
                esp.reset_chip.assert_called_once_with(chip, "watchdog-reset")
                chip._port.close.assert_called_once()

    def test_uart_retries_corrupt_table_before_increasing_speed(self):
        manifest, _ = flasher.load_manifest(self.root)
        manifest["panel"] = "50"
        chip = Mock(CHIP_NAME="ESP32-S3", IS_STUB=True)
        esp = types.SimpleNamespace(detect_chip=Mock(return_value=chip),
                                    run_stub=Mock(return_value=chip), reset_chip=Mock())
        valid = self.device_table
        def run(argv, **kwargs):
            if "read-flash" in argv:
                chip.change_baud.assert_not_called()
                self.device_table = [valid[:0xf57], bytes(4096), valid][len(self.calls)]
            else:
                chip.change_baud.assert_called_once_with(921600)
            return self.mock_esptool(argv)
        with patch.dict(sys.modules, {"esptool": esp}), patch.object(flasher.time, "sleep"), patch.object(
                flasher, "run_esptool", side_effect=run):
            flasher.program_firmware(manifest, "COM3", 921600, True,
                                     port_vid=0x1A86, preentered_download=True)
        self.assertEqual(len(self.calls), 4)
        esp.detect_chip.assert_called_once()
        esp.reset_chip.assert_called_once()

    def test_gui_worker_refuses_mismatch_with_fs_replacement(self):
        manifest, error = flasher.load_manifest(self.root)
        self.assertIsNone(error)
        self.device_table = table(FS_OFFSET + 0x10000, FS_SIZE - 0x10000)
        q = queue.Queue()
        worker = flasher_gui.FlashWorker(
            q, manifest, "COM8 [303A:1001] USB Serial/JTAG", "921600", False, False)
        with patch.object(flasher_gui, "request_rom_download", return_value=True), \
                patch.object(flasher_gui, "probe_device_info", return_value={"panel": "35", "version": "2.9.8"}):
            with patch.object(flasher, "run_esptool", side_effect=self.mock_esptool):
                worker.start()
                worker.join(timeout=10)
        self.assertFalse(worker.is_alive())
        events = []
        while not q.empty():
            events.append(q.get_nowait())
        self.assertTrue(any(item[0] == "done" and item[1] is False for item in events), events)
        self.assertEqual(len(self.calls), 2)
        self.assertIn("flash-id", self.calls[1])
        self.assertIn("watchdog-reset", self.calls[1])
        self.assertIn("Запуск прежней прошивки подтверждён", str(events))
        self.assertIn("read-flash", self.calls[0])

    def test_gui_worker_refuses_mismatch_before_write(self):
        manifest, error = flasher.load_manifest(self.root)
        self.assertIsNone(error)
        self.device_table = table(FS_OFFSET + 0x10000, FS_SIZE - 0x10000)
        q = queue.Queue()
        worker = flasher_gui.FlashWorker(
            q, manifest, "COM8 [303A:1001] USB Serial/JTAG", "921600", False, True)
        with patch.object(flasher_gui, "request_rom_download", return_value=True), \
                patch.object(flasher_gui, "probe_device_info", return_value={"panel": "35", "version": "2.9.8"}):
            with patch.object(flasher, "run_esptool", side_effect=self.mock_esptool):
                worker.start()
                worker.join(timeout=10)
        self.assertFalse(worker.is_alive())
        events = []
        while not q.empty():
            events.append(q.get_nowait())
        self.assertTrue(any(item[0] == "done" and item[1] is False for item in events), events)
        self.assertEqual(len(self.calls), 2)
        self.assertIn("flash-id", self.calls[1])
        self.assertIn("watchdog-reset", self.calls[1])
        self.assertIn("Запуск прежней прошивки подтверждён", str(events))
        self.assertIn("read-flash", self.calls[0])


if __name__ == "__main__":
    unittest.main()
