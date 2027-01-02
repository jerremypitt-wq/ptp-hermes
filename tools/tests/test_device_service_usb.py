"""Host tests for the Horizon USB service handshake."""
import sys
import types
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "flasher"))
from service_center import device_service
from device_transport import EspToolTransport


class FakeFlasherApi:
    def __init__(self):
        self.argv_calls = []
        self.run_calls = []
        self.result = (0, None)

    def global_argv(self, manifest, port, baud, vid_hint=None):
        self.argv_calls.append((manifest, port, baud, vid_hint))
        return ["--chip", manifest.get("chip", "esp32s3"), "--port", port,
                "--baud", str(baud), "--before", "no-reset", "--after", "hard-reset"]

    def run_esptool(self, argv):
        self.run_calls.append(list(argv))
        return self.result


NL = bytes([10])
CRLF = bytes([13, 10])


NL = bytes([10])
CRLF = bytes([13, 10])


class FakeSerial:
    instances = []

    def __init__(self):
        self.port = None
        self.timeout = None
        self.write_timeout = None
        self.dsrdtr = True
        self.rtscts = True
        self.dtr = True
        self.rts = True
        self.lines = []
        self.writes = []
        self.closed = False
        self.opened = False
        FakeSerial.instances.append(self)

    def open(self):
        self.opened = True

    def reset_input_buffer(self):
        pass

    def write(self, data):
        self.writes.append(data)
        if data == b"HZSC/1 INFO" + NL:
            self.lines.append(b"HZSC/1 INFO panel=50 version=2.9.1-horizon" + CRLF)
        elif data == b"HZSC/1 BOOT" + NL:
            self.lines.append(b"HZSC/1 READY" + CRLF)
        elif data.startswith(b"HZSC/1 RIGHTS "):
            self.lines.append(b"HZSC/1 RIGHTS OK" + CRLF)
        elif data.startswith(b"HZSC/1 WALLET "):
            self.lines.append(b"HZSC/1 WALLET OK" + CRLF)
        elif data.startswith(b"HZSC/1 DEVICE_COMMIT "):
            self.lines.append(b"HZSC/1 DEVICE OK RESTART 3" + CRLF)
        elif data.startswith((b"HZSC/1 PROFILE ", b"HZSC/1 PROFILE_BALANCE ", b"HZSC/1 HZDP_")):
            self.lines.append(b"HZSC/1 PROFILE OK" + CRLF)
        return len(data)

    def flush(self):
        pass

    def readline(self):
        return self.lines.pop(0) if self.lines else b""

    def close(self):
        self.closed = True


class UsbServiceHandshake(unittest.TestCase):
    def setUp(self):
        FakeSerial.instances.clear()
        self.module = types.SimpleNamespace(Serial=FakeSerial)

    def test_uart_download_requires_verified_panel(self):
        request = Mock(return_value=True)
        with self.assertRaisesRegex(ValueError, r"BOOT\+RESET"):
            device_service.enter_uart_download("COM3", "50", probe=Mock(return_value=None), request=request)
        with self.assertRaisesRegex(ValueError, "другую модель"):
            device_service.enter_uart_download("COM3", "50", probe=Mock(return_value={"panel": "35"}), request=request)
        request.assert_not_called()
        self.assertTrue(device_service.enter_uart_download(
            "COM3", "50", probe=Mock(return_value={"panel": "50"}), request=request,
        ))
        request.assert_called_once_with("COM3", expected={"panel": "50"})

    def test_foreign_wallet_refusal_has_actionable_message(self):
        class WrongOwnerSerial(FakeSerial):
            def write(self, data):
                self.lines.append(b"HZSC/1 DEVICE WALLET_OWNER_MISMATCH" + CRLF)
                return len(data)

        with patch.dict(sys.modules, {"serial": types.SimpleNamespace(Serial=WrongOwnerSerial)}):
            with self.assertRaisesRegex(device_service.ServiceRejected, "Принадлежность кошелька"):
                device_service.apply_device_configuration("COM3", b"test")

    def test_readback_uses_selected_connection_and_returns_balance_as_data(self):
        class ReadbackSerial(FakeSerial):
            response = "rank.custom group.other 0,3,7 50696c6f74 - 9223372036854775807"

            def write(self, data):
                if data == b"HZSC/1 DEVICE_READ" + NL:
                    self.writes.append(data)
                    self.lines.append(b"console diagnostic" + CRLF)
                    self.lines.append(b"HZSC/1 DEVICE_DATA " + self.response.encode("ascii") + CRLF)
                    return len(data)
                return super().write(data)

        expected = {"panel": "50", "version": "2.9.1-horizon"}
        with patch.dict(sys.modules, {"serial": types.SimpleNamespace(Serial=ReadbackSerial)}):
            result = device_service.read_device_configuration("COM3", expected)
            self.assertEqual(result, {"rank": "rank.custom", "group": "group.other",
                                     "channels": ("0", "3", "7"), "callsign": "Pilot",
                                     "name": "", "balance": 9223372036854775807})
            self.assertEqual(FakeSerial.instances[-1].writes, [b"HZSC/1 INFO" + NL, b"HZSC/1 DEVICE_READ" + NL])
            self.assertTrue(FakeSerial.instances[-1].closed)
            with self.assertRaisesRegex(device_service.ServiceRejected, "другой ПДА"):
                device_service.read_device_configuration("COM3", dict(expected, panel="35"))
            self.assertEqual(FakeSerial.instances[-1].writes, [b"HZSC/1 INFO" + NL])
            ReadbackSerial.response = "rank.custom group.other 0,3,9 50696c6f74 - -"
            with self.assertRaisesRegex(device_service.ServiceRejected, "некорректные данные"):
                device_service.read_device_configuration("COM3", expected)
            self.assertTrue(FakeSerial.instances[-1].closed)

    def test_partial_info_is_not_a_device_identity(self):
        link = Mock()
        link.readline.return_value = b"HZSC/1 INFO panel=35 version=2"
        self.assertIsNone(device_service._read_device_info(link, 1))

    def test_ambiguous_or_damaged_info_cannot_authorize_boot(self):
        for fields in (b"panel=50 panel=35 version=2", b"panel=3\xff5 version=2",
                       b"panel=35 version=1 version=2", b"panel=35 version=2 node=a node=b"):
            with self.subTest(fields=fields):
                link = Mock()
                link.readline.return_value = b"HZSC/1 INFO " + fields + CRLF
                with patch.object(device_service, "_open_usb_service_port", return_value=link):
                    with self.assertRaises(device_service.ServiceRejected):
                        device_service.request_rom_download("COM8", expected={"panel": "35"})
                link.write.assert_called_once_with(b"HZSC/1 INFO" + NL)
                link.close.assert_called_once()

    def test_device_write_checks_the_fingerprint_on_the_open_port(self):
        class IdentifiedSerial(FakeSerial):
            def write(self, data):
                if data == b"HZSC/1 INFO\n":
                    self.writes.append(data)
                    self.lines.append(b"HZSC/1 INFO panel=50 version=2.9.8 node=12345678 " +
                                      b"profile=builtin.horizon mesh_key=" + b"ab" * 32 + CRLF)
                    return len(data)
                return super().write(data)

        with patch.dict(sys.modules, {"serial": types.SimpleNamespace(Serial=IdentifiedSerial)}):
            expected = device_service.probe_device_info("COM3")
            self.assertEqual(expected["profile"], "builtin.horizon")
            self.assertEqual(len(expected["fingerprint"]), 64)
            self.assertNotIn("mesh_key", expected)
            command = b"HZSC/1 DEVICE_COMMIT fixture\n"
            different = dict(expected, fingerprint="f" * 64)
            with self.assertRaisesRegex(device_service.ServiceRejected, "другой ПДА"):
                device_service.apply_device_configuration("COM3", command, expected=different)
            self.assertEqual(FakeSerial.instances[-1].writes, [b"HZSC/1 INFO\n"])
            self.assertEqual(device_service.apply_device_configuration("COM3", command, expected=expected), 3)
            self.assertEqual(FakeSerial.instances[-1].writes, [b"HZSC/1 INFO\n", command])

    def test_probe_device_info_uses_usb_service_without_reset_lines(self):
        with patch.dict(sys.modules, {"serial": self.module}):
            info = device_service.probe_device_info("COM8", timeout=0.5)
        self.assertEqual(info, {"panel": "50", "version": "2.9.1-horizon"})
        link = FakeSerial.instances[-1]
        self.assertEqual(link.writes, [b"HZSC/1 INFO" + NL])
        self.assertFalse(link.dtr)
        self.assertFalse(link.rts)
        self.assertFalse(link.dsrdtr)
        self.assertFalse(link.rtscts)
        self.assertTrue(link.closed)

    def test_request_rom_download_requires_positive_ack(self):
        with patch.dict(sys.modules, {"serial": self.module}):
            self.assertTrue(device_service.request_rom_download("COM8", timeout=0.5))
        link = FakeSerial.instances[-1]
        self.assertEqual(link.writes, [b"HZSC/1 BOOT" + NL])
        self.assertTrue(link.closed)

    def test_uart_rom_handoff_retains_verified_link(self):
        with patch.dict(sys.modules, {"serial": self.module}):
            link = device_service.request_rom_download("COM12", expected={"panel":"50"}, keep_open=True)
        self.assertIs(link, FakeSerial.instances[-1])
        self.assertFalse(link.closed or link.dtr or link.rts)
        self.assertEqual(link.writes, [b"HZSC/1 INFO" + NL, b"HZSC/1 BOOT" + NL])
        link.close()

    def test_apply_rank_permissions_sends_four_masks(self):
        with patch.dict(sys.modules, {"serial": self.module}):
            self.assertTrue(device_service.apply_rank_permissions("COM8", [0, 0, 3, 15], timeout=0.5))
        link = FakeSerial.instances[-1]
        self.assertEqual(link.writes, [b"HZSC/1 RIGHTS 0,0,3,15" + NL])
        self.assertTrue(link.closed)

    def test_rights_rejection_is_terminal(self):
        class Rejected(FakeSerial):
            def write(self, data):
                self.writes.append(data)
                self.lines.append(b"HZSC/1 RIGHTS SAVE_ERROR" + CRLF)
                return len(data)

        with patch.dict(sys.modules, {"serial": types.SimpleNamespace(Serial=Rejected)}):
            before = len(FakeSerial.instances)
            self.assertFalse(device_service.apply_rank_permissions("COM8", [1, 2, 4, 8], timeout=1))
            self.assertEqual(len(FakeSerial.instances), before + 1)
            self.assertTrue(FakeSerial.instances[-1].closed)
            for bad in (True, 1.5, -1, 16):
                with self.assertRaises(ValueError):
                    device_service.apply_rank_permissions("COM8", [0, 0, 0, bad])
            self.assertEqual(len(FakeSerial.instances), before + 1)

    def test_apply_wallet_currency_over_usb(self):
        with patch.dict(sys.modules, {"serial": self.module}):
            self.assertTrue(device_service.apply_wallet_enabled(
                "COM8", True, timeout=0.5, currency_label="Игровой жетон"))
        self.assertEqual(FakeSerial.instances[-1].writes,
                         ["HZSC/1 WALLET 1 Игровой жетон".encode("utf-8") + NL])

    def test_profile_currency_forms(self):
        with patch.dict(sys.modules, {"serial": self.module}):
            device_service.apply_profile_settings("COM8", [0, 0, 3, 15], True, "талер",
                                                  currency_forms=["талера", "талеров"])
        self.assertEqual(FakeSerial.instances[-1].writes,
                         ["HZSC/1 PROFILE 0,0,3,15 1 HORIZON_FORMS_V1|талер|талера|талеров".encode() + NL])

    def test_profile_transfer_sends_settings_in_one_request(self):
        with patch.dict(sys.modules, {"serial": self.module}):
            device_service.apply_profile_settings("COM8", [0, 0, 3, 15], True, "Игровой жетон")
        link = FakeSerial.instances[-1]
        self.assertEqual(link.writes, ["HZSC/1 PROFILE 0,0,3,15 1 Игровой жетон".encode("utf-8") + NL])
        self.assertTrue(link.closed)

    def test_device_setup_is_separate_and_zero_is_an_explicit_replacement(self):
        token = "0123456789abcdef0123456789abcdef"
        command = device_service.device_configuration_command(
            "Луч", "", "rank.0", "group.horizon.0", (0, 3, 7), balance=0, operation_id=token)
        with patch.dict(sys.modules, {"serial": self.module}):
            self.assertEqual(device_service.apply_device_configuration("COM8", command), 3)
        self.assertEqual(FakeSerial.instances[-1].writes, [
            f"HZSC/1 DEVICE_COMMIT rank.0 group.horizon.0 0,3,7 {'Луч'.encode().hex()} - {token} 0\n".encode()
        ])

    def test_device_setup_encodes_air_name_and_presets(self):
        args = ("ЛУЧ", "", "rank.0", "group.horizon.0", (0, 3, 5))
        command = device_service.device_configuration_command(
            *args, radio=(("РАДИО", 11), ("Team", 0), ("", None)))
        self.assertTrue(command.endswith(f" 11:{'РАДИО'.encode().hex()} 0:5465616d -:-\n".encode()))
        with self.assertRaises(ValueError):
            device_service.device_configuration_command(*args, radio=(("РАДИОА", 1), ("", None), ("", None)))
        with self.assertRaises(ValueError):
            device_service.device_configuration_command(*args, radio=(("", 12), ("", None), ("", None)))

    def test_device_setup_omits_balance_when_unspecified(self):
        command = device_service.device_configuration_command(
            "Alpha", "Pilot", "rank.0", "group.horizon.0", (0, 1, 2))
        self.assertTrue(command.endswith(b" - -\n"))
        with self.assertRaises(ValueError):
            device_service.device_configuration_command("Alpha", "", "rank.0", "group.horizon.0", (0, 1, 8))

    def test_profile_transfer_streams_bundle_without_device_mutations(self):
        from service_center.profile_bundle import bundle_crc32

        bundle = bytes(range(201))
        with patch.dict(sys.modules, {"serial": self.module}):
            device_service.apply_profile_settings("COM8", [0, 0, 3, 15], True, "КР", bundle=bundle)
        frames = FakeSerial.instances[-1].writes
        self.assertEqual(frames[0], f"HZSC/1 HZDP_BEGIN 201 {bundle_crc32(bundle):08x}\n".encode())
        for frame, offset in zip(frames[1:-1], (0, 100, 200), strict=True):
            self.assertEqual(frame, f"HZSC/1 HZDP_CHUNK {offset} {bundle[offset:offset+100].hex()}\n".encode())
        self.assertEqual(frames[-1], "HZSC/1 HZDP_COMMIT 0 0,0,3,15 1 КР\n".encode())

    def test_profile_disable_rejection_is_terminal(self):
        for status, message in [(b"WALLET_BUSY", "незавершённый перевод"),
                                (b"WALLET_STORAGE_ERROR", "хранилищу кошелька")]:
            class BusySerial(FakeSerial):
                def write(self, data):
                    self.writes.append(data)
                    self.lines.append(b"HZSC/1 PROFILE " + status + CRLF)
                    return len(data)

            with patch.dict(sys.modules, {"serial": types.SimpleNamespace(Serial=BusySerial)}):
                with self.assertRaisesRegex(device_service.ServiceRejected, message):
                    device_service.apply_profile_settings("COM8", [0, 0, 3, 15], False, "КР")
                self.assertEqual(len(FakeSerial.instances[-1].writes), 1)

    def test_profile_transfer_surfaces_firmware_storage_failure(self):
        class FailingSerial(FakeSerial):
            def write(self, data):
                self.lines.append(b"HZSC/1 PROFILE SAVE_ERROR" + CRLF)
                return len(data)

        with patch.dict(sys.modules, {"serial": types.SimpleNamespace(Serial=FailingSerial)}):
            with self.assertRaisesRegex(ValueError, "SAVE_ERROR"):
                device_service.apply_profile_settings("COM8", [0, 0, 3, 15], False, "КР")

    def test_diagnostic_streams_are_independent_and_parse_split_lines(self):
        from service_center.usb_diagnostics import UsbLogMonitor, anonymous_summary, wallet_paths
        import threading
        sync = threading.Barrier(2)
        out = {"COM5": [], "COM12": []}
        readers = {port: UsbLogMonitor(port, lambda kind, value, port=port: out[port].append((kind,value)),
                                       uart_service=port=="COM12") for port in out}

        class Link:
            in_waiting = 0
            def __init__(self, port):
                self.port = port
                self.commands = []
                panel = "35" if port=="COM5" else "50"
                packet = (f"HZSC/1 DIAG run=aabbcc{panel} t=10 panel={panel} version=2.11.13 reset=1 screen=10 "
                          "gap=299 radio=1 config=1 heap=777 min=650 psram=1100 lost=2 cut=1\n"
                          "HZSC/1 LOG \x1b[32mDEBUG | ??:??:?? 12 [PacketAPI] HZTX packet=12345678 tag=abcdef01 type=4\x1b[0m\n"
                          "DEBUG | ??:??:?? 16 [RadioIf] Started Tx (id=0x12345678 fr=0x11111111 to=0x22222222, transport = 7)\n"
                          "HZSC/1 INFO mesh_key=HIDDEN\nPIN=HIDDEN\nHZUI open t=122 from=2 to=10\n"
                          "HZUI tick t=170 screen=10 elapsed=48\nHZLEDGER t=190 tag=abcdef01 type=4 ms=6 change=debit\n"
                          "HZPROBE ignored t=200 tag=abcdef01 reason=late\nПроверка\n").encode()
                self.chunks = iter([packet[:39], packet[39:-2], packet[-2:]])
            def __enter__(self):
                sync.wait(3)
                return self
            def __exit__(self,*args):
                pass
            def write(self, command):
                self.commands.append(command)
            def read(self,size):
                value = next(self.chunks,None)
                if value is None:
                    readers[self.port].stopped.set()
                return value
            read_until = read

        links = {port: Link(port) for port in out}
        with patch("service_center.usb_diagnostics._open_usb_service_port", side_effect=links.get):
            for thread in readers.values():
                thread.start()
            for thread in readers.values():
                thread.join(5)
                self.assertFalse(thread.is_alive())
        for port, panel, other in (("COM5","35","50"), ("COM12","50","35")):
            log = "".join(v for k,v in out[port] if k=="usb_log")
            self.assertIn("panel="+panel,log)
            self.assertNotIn("panel="+other, log)
            self.assertNotIn("HIDDEN",log)
            self.assertNotIn("\x1b",log)
            self.assertIn("Проверка",log)
            self.assertIn("event=start elapsed_s=4", "\n".join(wallet_paths(log)))
            summary = anonymous_summary(None,log)
            self.assertIn("«Кошелёк» · открытий 1",summary)
            self.assertIn("списаний 1",summary)
            self.assertIn("поздних ответов 1",summary)
            self.assertNotIn(port,summary)
            self.assertNotIn("Проверка\n",summary)
            self.assertEqual(b"HZSC/1 LOG\n" in links[port].commands,port=="COM12")

    def test_diagnostic_panel_overrides_missing_or_incorrect_vid(self):
        from service_center.usb_diagnostics import UsbLogMonitor
        for panel in ("50", "35"):
            events = []
            reader = UsbLogMonitor("COM12", lambda *e: events.append(e), uart_service=panel=="35")
            class Link:
                in_waiting = 0
                commands = []
                sent_snapshot = False
                def write(self, command):
                    self.commands.append(command)
                def read(self, size):
                    if not self.sent_snapshot:
                        self.sent_snapshot = True
                        return (f"HZSC/1 DIAG run=bc0119a7 t=280229 panel={panel} version=2.11.19 reset=1 "
                                "screen=2 gap=316 radio=1 config=1 heap=112024 min=107196 psram=2356380 "
                                "lost=471 cut=0\n").encode()
                    reader.stopped.set()
                    return b"HZSC/1 LOG HZUI open t=280420 from=2 to=10\n" if panel=="50" else b""
                read_until = read
            link = Link()
            reader._read_port(link)
            self.assertEqual(link.commands, [b"HZSC/1 DIAG\n"] + ([b"HZSC/1 LOG\n"] if panel=="50" else []))
            if panel=="50":
                self.assertIn("HZUI open", str(events))
                reader._record("HZSC/1 LOG HZSC/1 DIAG run=00000001 t=12 panel=35 version=2.11.19 reset=1 "
                               "screen=2 gap=1 radio=1 config=1 heap=10 min=9 psram=9 lost=0 cut=0")
                self.assertTrue(reader.uart_service)
                self.assertEqual(reader.run_id, "bc0119a7")

    def _capture(self, chunks, *, uart_hint=True, times=None):
        from service_center.usb_diagnostics import UsbLogMonitor
        events = []
        reader = UsbLogMonitor("COM12", lambda *event: events.append(event), uart_service=uart_hint)

        class Link:
            in_waiting = 0
            commands = []
            def write(self, command):
                self.commands.append(command)
            def read(self, size):
                index, chunk = next(data)
                if index + 1 == len(chunks):
                    reader.stopped.set()
                return chunk
            read_until = read

        link = Link()
        data = enumerate(chunks)
        with patch("service_center.usb_diagnostics.time.monotonic", side_effect=times or [1] * len(chunks)):
            reader._read_port(link)
        log = "".join(v for k, v in events if k == "usb_log")
        status = [v for k, v in events if k == "usb_status"]
        return log, status, link.commands

    def test_uart_hint_console_keeps_paused_utf8_crlf_and_ansi_tail(self):
        from service_center.usb_diagnostics import diagnostic_overview
        chunks = [b"\x1b[32mDEBUG | first\r\n", b"\x1b[0m", b"", b"",
                  b"\x1b[3", b"", b"2mINFO | \xd0", b"", "Пауза\r".encode()[1:],
                  b"", b"\n\x1b[0m", b"", b"WARN | last\n", b"\x1b[0m", b""]
        log, status, commands = self._capture(chunks, times=range(1, len(chunks)+1))
        self.assertEqual(commands, [b"HZSC/1 DIAG\n"] * 2)
        self.assertIn("COM12 · нет ответа DIAG", status[-1])
        self.assertIn("без сервисных данных", status[-1])
        self.assertIn("J2", status[-1])
        self.assertIn("HZCAP console no_diag", log)
        self.assertIn("без сервисных данных", diagnostic_overview(log))
        for line in ("DEBUG | first", "INFO | Пауза", "WARN | last"):
            self.assertIn(line + "\n", log)
        for token in ("HZCAP gap", "\x1b", "\r", "\ufffd"):
            self.assertNotIn(token, log)

    def test_service_rejects_paused_or_decorated_frames_and_recovers_on_j2(self):
        from service_center.usb_diagnostics import diagnostic_overview
        diag = (b"HZSC/1 DIAG run=bc0119a7 t=21 panel=35 version=2.11.30 reset=1 "
                b"screen=2 gap=1 radio=1 config=1 heap=20 min=15 psram=10 lost=0 cut=0\r\n")
        idle = (b"HZSC/1 IDLE run=bc0119a7 t=21 loops=2 sleep=1 touch=0 wake=1 bat=1 "
                b"clock=0 dir=0 same=0 presence=0\r\n")
        decorated = diag.replace(b"DIAG", b"DI\x1b[0mAG")
        self.assertNotIn("Запуск bc0119a7", diagnostic_overview(decorated.decode()))
        for hint in (True, False):
            with self.subTest(hint=hint):
                chunks = [diag[:1], b"", diag[1:] + b"after pause\n", diag[:46], b"", diag[46:],
                          b"HZSC/1 LOG " + diag, decorated,
                          diag.replace(b"t=21", b"t=4294967296"), idle,
                          diag[:40], diag[40:-1], b"\n" + idle + b"ESP-ROM:restart\r\n" + idle]
                log, status, commands = self._capture(chunks, uart_hint=hint)
                self.assertEqual(log.count("HZSC/1 DIAG"), 1)
                self.assertEqual(log.count("HZSC/1 IDLE"), 1)
                self.assertIn("after pause\n", log)
                self.assertEqual(sum("DIAG получен" in msg for msg in status), 1)
                self.assertEqual(commands, [b"HZSC/1 DIAG\n"])

    def test_console_redaction_survives_pauses_controls_and_oversize(self):
        for hint in (True, False):
            with self.subTest(hint=hint):
                chunks = [b"PI", b"", b"N=HIDDEN\r\n", b"HZSC/1 INFO mesh_key=", b"",
                          b"HIDDEN\nDEBUG | ok\n", b"PS\x00K=HIDDEN\n", b"HZSC/1 LOG token=HIDDEN\n",
                          b"prefix\rPIN=HIDDEN\nP\tIN=HIDDEN\nP\xffIN=HIDDEN\n",
                          b"X" * 4096, b"X" * 4096, b"HIDDEN\n", b"INFO | recovered\r\n"]
                log, _, commands = self._capture(chunks, uart_hint=hint)
                self.assertNotIn("HIDDEN", log)
                self.assertNotIn("\x00", log)
                self.assertIn("HZCAP gap oversized_line", log)
                self.assertIn("DEBUG | ok\n", log)
                self.assertIn("INFO | recovered\n", log)
                self.assertEqual(commands, [b"HZSC/1 DIAG\n"])

    def test_diag_deadline_does_not_splice_frames_or_stall_future_probes(self):
        diag = (b"HZSC/1 DIAG run=bc0119a7 t=21 panel=35 version=2.11.30 reset=1 "
                b"screen=2 gap=1 radio=1 config=1 heap=20 min=15 psram=10 lost=0 cut=0\n")
        chunks = [diag[:20], diag[20:] + b"INFO | co", b"nsole\nDEBUG | ", b"ok\nlost tail"]
        log, _, commands = self._capture(chunks, uart_hint=False, times=[1, 4, 8, 11])
        self.assertNotIn("HZSC/1 DIAG", log)
        self.assertIn("INFO | console\n", log)
        self.assertIn("DEBUG | ok\n", log)
        self.assertNotIn("lost tail", log)
        self.assertEqual(log.count("HZCAP gap partial_line"), 2)
        self.assertEqual(commands, [b"HZSC/1 DIAG\n"] * 2)

    def test_uart_service_stops_log_polling_after_boot_or_lost_diag(self):
        diag = (b"HZSC/1 DIAG run=bc0119a7 t=21 panel=50 version=2.11.30 reset=1 "
                b"screen=2 gap=1 radio=1 config=1 heap=20 min=15 psram=10 lost=0 cut=0\n")
        for boundary, times in ((b"ESP-ROM:restart\n", [1, 2, 3, 4]),
                                (b"", [1, 2, 11, 14])):
            with self.subTest(boundary=boundary):
                log, _, commands = self._capture([diag, boundary, b"", b"DEBUG | console\n"], times=times)
                self.assertIn("DEBUG | console", log)
                self.assertEqual(commands.count(b"HZSC/1 LOG 4\n"), 1)

    def test_log_batches_and_truncated_frame_recovery(self):
        from service_center.usb_diagnostics import UsbLogMonitor
        events = []
        reader = UsbLogMonitor("COM12", lambda *e: events.append(e), uart_service=True)
        diag = (b"HZSC/1 DIAG run=bc0119a7 t=280229 panel=50 version=2.11.23 reset=1 "
                b"screen=2 gap=316 radio=1 config=1 heap=112024 min=107196 psram=2356380 lost=471 cut=1\n")
        chunks = iter([diag, b"HZSC/1 LOG first\n", b"HZSC/1 LOG PIN=hidden\n", b"HZSC/1 LOG last\n",
                       b"HZSC/1 LOGEND\n", b"HZSC/1 LOG truncated", b"", b"HZSC/1 LOG suffix\n",
                       b"HZSC/1 LOG recovered\nHZSC/1 LOGEND\n"])
        class Link:
            in_waiting = 0
            commands = []
            def write(self, command):
                self.commands.append(command)
            def read_until(self, size):
                value = next(chunks, None)
                if value is None:
                    reader.stopped.set()
                return value
        link = Link()
        reader._read_port(link)
        self.assertEqual(link.commands, [b"HZSC/1 DIAG\n"] + [b"HZSC/1 LOG 4\n"] * 4)
        logs = "".join(v for k,v in events if k=="usb_log")
        for text in ("first", "last", "gap partial_line", "recovered"):
            self.assertIn(text, logs)
        for text in ("hidden", "truncated", "suffix", "LOGEND"):
            self.assertNotIn(text, logs)
        reader._record(diag.decode().strip().replace("cut=1","cut=4"))
        self.assertIn("обрезано +3", str(events))

    def test_console_without_diag_reports_selected_port_until_valid_response(self):
        from service_center.usb_diagnostics import UsbLogMonitor
        events = []
        reader = UsbLogMonitor("COM5", lambda *e: events.append(e))
        class Link:
            commands = []
            def write(self, command):
                self.commands.append(command)
            def read(self, size):
                if len(self.commands) == 1:
                    return b"DEBUG | console\n"
                reader.stopped.set()
                return (b"HZSC/1 DIAG run=bc0119a7 t=21 panel=35 version=2.11.23 reset=1 "
                        b"screen=2 gap=1 radio=1 config=1 heap=20 min=15 psram=10 lost=0 cut=0\n")
        link = Link()
        with patch("service_center.usb_diagnostics.time.monotonic", side_effect=[1, 4, 12]):
            reader._read_port(link)
        self.assertEqual(link.commands, [b"HZSC/1 DIAG\n"] * 2)
        status = [v for k,v in events if k=="usb_status"]
        self.assertIn("COM5 · нет ответа DIAG", status[-2])
        self.assertIn("J2", status[-2])
        self.assertIn("DIAG получен", status[-1])

    def test_uart_diagnostic_reports_silent_log_and_recovers_per_run(self):
        from service_center.usb_diagnostics import UsbLogMonitor
        events = []
        reader = UsbLogMonitor("COM12", lambda *e: events.append(e), uart_service=True)
        def snapshot(run, lost):
            reader._record(f"HZSC/1 DIAG run={run} t=370950 panel=50 version=2.11.19 reset=1 "
                           "screen=2 gap=404 radio=1 config=1 heap=111828 min=107196 psram=2356380 "
                           f"lost={lost} cut=0")
            return [line for kind,line in events if kind=="usb_status"][-1]
        self.assertNotIn("нет строк", snapshot("bc0119a7",471))
        status = snapshot("bc0119a7",576)
        self.assertIn("нет строк", status)
        self.assertIn("+105", status)
        reader._record("HZSC/1 LOG HZUI open t=371120 from=2 to=10")
        self.assertIn("получено 1", snapshot("bc0119a7",576))
        self.assertIn("получено 0", snapshot("00000001",12))
        self.assertNotIn("нет строк", snapshot("00000001",12))

    def test_activity_bounds_wrap_and_boot(self):
        from service_center.usb_diagnostics import UsbLogMonitor, diagnostic_overview
        events = []
        reader = UsbLogMonitor("COM12", lambda *e: events.append(e), uart_service=True)
        diag = ("HZSC/1 DIAG run=0000abcd t=4294966296 panel=50 version=2.11.28 reset=1 screen=10 gap=501 "
                "radio=1 config=0 heap=80 min=70 psram=99 lost=2 cut=1")
        frame = ("HZSC/1 IDLE run=0000abcd t=4294966296 loops=4294967294 sleep=26 touch=9 wake=2 bat=1 "
                 "clock=1 dir=3 same=15 presence=1")
        reader._record(frame)
        self.assertEqual(events, [])
        reader._record(diag)
        for invalid in (frame.replace('abcd','0001'),frame + ' pin=1234',frame.replace('bat=1','bat=4294967296'),
                        frame.replace('t=4294966296','t=1'), frame[:-1], 'HZSC/1 LOG ' + frame):
            reader._record(invalid)
        reader._record(frame)
        later = diag.replace('4294966296','9000')
        after = ("HZSC/1 IDLE run=0000abcd t=9000 loops=40 sleep=66 touch=38 wake=3 bat=2 "
                 "clock=1 dir=3 same=18 presence=2")
        reader._record(later)
        reader._record(after)
        log = "".join(v for k, v in events if k == "usb_log")
        self.assertEqual(log.count("HZSC/1 IDLE "), 2)
        self.assertNotIn("1234", log)
        info = diagnostic_overview(log)
        self.assertIn("за 10000 мс", info)
        self.assertIn("вызовов UI 42", info)
        self.assertIn("со спящим экраном 40", info)
        self.assertIn("опросов тача во сне 29", info)
        self.assertIn("без изменений 3", info)
        self.assertNotIn("Фоновая работа", diagnostic_overview(diag))
        self.assertNotIn("Фоновая работа", diagnostic_overview(diag+"\n"+after))
        for boundary in ("HZBOOT reset", "HZCAP gap disconnected", "ESP-ROM:boot"):
            separate = diagnostic_overview("\n".join((diag,frame,boundary,later,after)))
            self.assertNotIn("за 10000 мс", separate)
            self.assertIn("вызовов UI 40", separate)
        self.assertNotIn("за 10000 мс", diagnostic_overview("\n".join((diag,frame,later.replace("abcd","0001"),
                                                                       after.replace("abcd","0001")))))

    def test_diagnostic_battery_only_accepts_valid_frames_for_current_run(self):
        from service_center.usb_diagnostics import UsbLogMonitor, diagnostic_overview
        events = []
        reader = UsbLogMonitor("COM12", lambda *e: events.append(e), uart_service=True)
        diag = ("HZSC/1 DIAG run=0000abcd t=2345 panel=50 version=2.11.25 reset=1 screen=10 gap=501 "
                "radio=1 config=0 heap=80 min=70 psram=99 lost=2 cut=1")
        bat = ("HZSC/1 BAT run=0000abcd state=0 session=1800 last=0 discharge=0 pause=0 unknown=0 recovered=0 "
               "polls=0 bad=0 rate=0 i2c=3 gaps=0 flips=0 reject=0 soc=0,0,0,0 save=0 fail=0 blocked=0")
        reader._record(bat)
        self.assertEqual(events, [])
        reader._record(diag)
        reader._record(bat)
        sample = ("HZSC/1 BAT run=0000abcd state=3 session=28740 last=0 discharge=28740 pause=0 unknown=60 "
                  "recovered=90 polls=961 bad=0 rate=0 i2c=3 gaps=0 flips=2 reject=1 soc=955,1,1,0 "
                  "save=241 fail=1 blocked=0")
        reader._record(sample)
        for invalid in (bat.replace("abcd", "0001"), bat + " pin=1234", bat.replace("i2c=3", "i2c=4294967296"),
                        bat.replace("state=0", "state=4"), bat[:-1], "HZSC/1 LOG " + bat):
            reader._record(invalid)
        log = "".join(v for k, v in events if k == "usb_log")
        self.assertEqual(log.count("HZSC/1 BAT "), 2)
        self.assertNotIn("1234", log)
        self.assertNotIn("Батарея ·", diagnostic_overview(diag))
        info = diagnostic_overview(log)
        self.assertIn("текущая сессия 28740 с", info)
        self.assertIn("без подтверждения 60 с", info)
        self.assertIn("ошибок чтения I²C 3", info)
        self.assertIn("отклонено сигналов зарядки 1", info)
        self.assertIn("955 / 1 / 1 / 0", info)
        self.assertIn("статистики 241 · ошибок записи 1", info)
        self.assertNotIn("1800 с", info)
        other = diag.replace("abcd", "0001")
        self.assertNotIn("Батарея ·", diagnostic_overview(other + "\n" + bat))
        self.assertNotIn("Батарея ·", diagnostic_overview(diag + "\nESP-ROM: reset\n" + bat))
        reader._record(other)
        reader._record(bat)
        reader._record(bat.replace("abcd", "0001").replace("blocked=0", "blocked=1"))
        combined = diagnostic_overview("".join(v for k, v in events if k == "usb_log"))
        self.assertEqual(combined.count("Батарея ·"), 2)
        self.assertEqual(combined.count("запись заблокирована"), 1)

        events.clear()
        reader._record(diag)
        up = "HZSC/1 UPTIME run=0000abcd seconds=90061 i2c=2 failed=1 blocked=0"
        for line in (up, up + " pin=1234", up.replace("abcd", "0001"), up.replace("90061", "4294967296")):
            reader._record(line)
        newlog = "".join(v for k, v in events if k == "usb_log")
        self.assertEqual(newlog.count("HZSC/1 UPTIME "), 1)
        summary = diagnostic_overview(newlog)
        self.assertIn("Общее время работы 25:01:01", summary)
        self.assertIn("ошибка сохранения", summary)
        self.assertNotIn("текущая сессия", summary)

    def test_busy_port_is_not_retried_or_replaced(self):
        import errno
        from service_center.usb_diagnostics import UsbLogMonitor
        for error in (PermissionError(), OSError(errno.EBUSY, "busy"), OSError("Permission denied")):
            with self.subTest(error=error):
                events = []
                reader = UsbLogMonitor("COM5", lambda *event: events.append(event))
                with patch("service_center.usb_diagnostics._open_usb_service_port", side_effect=[error]) as op:
                    reader.run()
                    op.assert_called_once_with("COM5")
                self.assertIn("занят", events[0][1])
                self.assertEqual(events[-1], ("usb_done","COM5"))

    def test_full_capture_survives_viewport_trim(self):
        import io
        from service_center.usb_diagnostics import SessionLog
        log = SessionLog()
        try:
            data = "начало\n" + "тест журнала\n"*45000
            log.append(data)
            self.assertNotIn("начало", log.tail())
            self.assertEqual(log.read(),data)
            output = io.StringIO()
            log.save(output)
            log.append("more")
            self.assertEqual(output.getvalue(),data)
            self.assertEqual(log.read(),data+"more")
        finally:
            log.close()

    def test_anonymous_export_never_copies_usb_text_or_identifiers(self):
        from service_center.usb_diagnostics import anonymous_summary
        info = dict(panel="50", version="2.10.0", profile="secret", node="0123abcd",
                    fingerprint="private", callsign="sample-user")
        report = anonymous_summary(info, "secret PIN=9876 watchdog WATCHDOG\nBacktrace: 0x1234\nWATCHDOG")
        self.assertIn("5″, Horizon OS: 2.10.0", report)
        self.assertIn("Сторожевой таймер: 2", report)
        self.assertIn("Стек вызовов: 1", report)
        for token in ("secret", "private", "0123abcd", "sample-user", "9876", "0x1234"):
            self.assertNotIn(token, report)
        self.assertEqual(anonymous_summary({"version": "2.10.0\nPIN=123", "panel": "unknown"}, ""),
                         anonymous_summary(None, ""))

    def test_anonymous_startup_timings(self):
        from service_center.usb_diagnostics import anonymous_summary
        valid = "INFO  | ??:??:?? 9 [DeviceUI] restoring 77 messages completed in 5378ms."
        log = "\n".join(["private HZSTART archive ms=0", valid, valid+" secret", valid.replace("77", "4294967296"),
                        "HZSTART archive ms=1 private", "HZSTART archive ms=-1", "HZSTART archive ms=4294967296"])
        report = anonymous_summary(None, log)
        self.assertEqual([x for x in report.splitlines() if x.startswith("HZ")],
                         ["HZSTART archive ms=0", "HZSTART replay records=77 ms=5378"])
        self.assertNotIn("private", report)
        self.assertNotIn("secret", report)

    def test_safe_wallet_trace(self):
        from service_center.usb_diagnostics import anonymous_summary
        valid = ["HZBOOT t=32 ELF file SHA256: " + "ab"*32,
                 "HZWP tx t=4294967295 tag=012345ef type=11 queued=0",
                 "HZWP rx t=2 tag=012345ef type=4",
                 "HZWP ledger t=3 tag=012345ef result=0 reply=1",
                 "HZKEY request t=4 queued=1"]
        invalid = [valid[4]+" secret", valid[0]+"f", valid[1]+" PIN=1234", valid[2]+" queued=1",
                   "HZWP rx t=4294967296 tag=12345678 type=2",
                   "HZWP tx t=123 tag=12345678 type=1", valid[3]+"9",
                   "HZWP ledger t=2 tag=12345678 type=3", "PIN=1234 key=secret"]
        log = "\n".join("private \x1b[32m" + line + "\x1b[0m" for line in valid+invalid)
        report = anonymous_summary(None, log)
        self.assertEqual([line for line in report.splitlines() if line.startswith("HZ")], valid)
        for token in ("private", "PIN", "secret", "\x1b", "12345678"):
            self.assertNotIn(token, report)

    def test_wake_pairs_stop_at_restart(self):
        from service_center.usb_diagnostics import anonymous_summary, backlight_summary
        start = "Horizon RGB backlight wake begin: brightness=70 heap=60000 psram=7000000"
        end = "Horizon RGB backlight wake end: 9 ms"
        log = "\n".join([start, "ESP-ROM:esp32s3", end, start.replace("60000","50000"),
                         end, end, start, "HZBOOT t=32", end, start+" secret"])
        self.assertEqual(backlight_summary(log), {"wake": dict(started=3, completed=1, max_ms=9,
                                                               min_heap=50000, min_psram=7000000)})
        report = anonymous_summary({},log)
        self.assertIn("пар 1 из 3", report)
        self.assertIn("обрыв журнала", report)
        self.assertNotIn("secret", report)

    def test_backlight_retries_distinct_from_truncated_log(self):
        from service_center.usb_diagnostics import anonymous_summary, backlight_summary
        start = "Horizon RGB backlight sleep begin: brightness=70 heap=60000 psram=7000000"
        fail = "Horizon RGB backlight sleep failed: 34 ms"
        end = "Horizon RGB backlight sleep end: 2 ms"
        log = "\n".join([start, fail, fail, start, end])
        self.assertEqual(backlight_summary(log)["sleep"], dict(started=2, completed=1, failed=1,
                                                               max_ms=2, min_heap=60000, min_psram=7000000))
        report = anonymous_summary({}, log)
        self.assertIn("без подтверждения — 1", report)
        self.assertNotIn("обрыв журнала", report)
        self.assertIn("обрыв журнала", anonymous_summary({}, start+"\nHZBOOT t=8\n"+fail))

    def test_crash_digest_cannot_come_from_later_boot(self):
        import hashlib
        import tempfile
        from service_center.usb_diagnostics import decode_backtraces
        with tempfile.TemporaryDirectory() as directory:
            elf = Path(directory)/"example.elf"
            elf.write_bytes(b"fixture")
            sha = hashlib.sha256(elf.read_bytes()).hexdigest()
            trace = "\x1b[31mBacktrace: 0x420751c3:0x3fcc5a50\x1b[0m"
            boot = "HZBOOT t=50 ELF file SHA256: " + sha
            with patch("service_center.usb_diagnostics.subprocess.run") as run:
                run.return_value = types.SimpleNamespace(returncode=0, stdout="frame", stderr="")
                self.assertIn("не подтверждено", decode_backtraces(trace+"\n"+boot, elf, "tool"))
                self.assertEqual(decode_backtraces(boot+"\n"+trace, elf, "tool"), "frame")
                self.assertIn("префикс", decode_backtraces(boot[:-8]+"\n"+trace, elf, "tool"))
                run.reset_mock()
                for bad in (boot+"0", boot[:32], boot+"xyz", boot.replace(sha, "0"*64)):
                    with self.assertRaisesRegex(ValueError, "SHA256"):
                        decode_backtraces(bad+"\n"+trace, elf, "tool")
                run.assert_not_called()

    def test_diagnostics_decodes_program_counters_and_rejects_a_foreign_elf(self):
        import hashlib
        import tempfile
        from service_center.usb_diagnostics import decode_backtraces

        with tempfile.TemporaryDirectory() as directory:
            elf = Path(directory) / "firmware.elf"
            payload = b"example ELF bytes"
            elf.write_bytes(payload)
            sha = hashlib.sha256(payload).hexdigest()[:9]
            log = f"Backtrace: 0x420751c3:0x3fcc5a50 0x42077325:0x3fcc5b20\nELF file SHA256: {sha}"
            with patch("service_center.usb_diagnostics.subprocess.run") as run:
                run.return_value = types.SimpleNamespace(returncode=0, stdout="HorizonUI::updateWalletHistory", stderr="")
                self.assertIn("updateWalletHistory", decode_backtraces(log, elf, "addr2line"))
                self.assertEqual(run.call_args.args[0][-2:], ["0x420751c3", "0x42077325"])
                with self.assertRaisesRegex(ValueError, "SHA256"):
                    decode_backtraces(log.replace(sha, "000000000"), elf, "addr2line")

    def test_apply_rank_permissions_rejects_bad_matrix(self):
        with self.assertRaises(ValueError):
            device_service.apply_rank_permissions("COM8", [0, 16, 0, 0])

    def test_shared_esptool_transport_owns_reset_policy_and_execution(self):
        api = FakeFlasherApi()
        transport = EspToolTransport(
            api, {"chip": "esp32s3"}, "COM12", 460800, 0x303A)
        self.assertEqual(api.argv_calls, [({"chip": "esp32s3"}, "COM12", 460800, 0x303A)])
        self.assertEqual(transport.argv()[-2:], ["--after", "hard-reset"])
        self.assertEqual(transport.argv(after="no-reset")[-2:], ["--after", "no-reset"])
        self.assertTrue(transport.run_checked(transport.argv(after="no-reset") + ["read-flash"], "read"))
        self.assertEqual(api.run_calls[-1][-3:], ["--after", "no-reset", "read-flash"])
        api.result = (2, "port busy")
        with self.assertRaisesRegex(RuntimeError, "write: port busy"):
            transport.run_checked(["write-flash"], "write")


    def test_uart_data_transport_reuses_an_open_stub_until_verification(self):
        from unittest.mock import Mock

        api = Mock()
        api.global_argv.return_value = ["--before", "no-reset", "--baud", "921600",
                                        "--after", "watchdog-reset"]
        api.run_esptool.return_value = (0, None)
        chip = Mock(CHIP_NAME="ESP32-S3")
        esptool = types.SimpleNamespace(detect_chip=Mock(return_value=chip),
                                        run_stub=Mock(return_value=chip), reset_chip=Mock())
        transport = EspToolTransport(api, {"chip": "esp32s3"}, "COM3", 921600, 0x1A86,
                                     keep_uart_session=True)
        with patch.dict(sys.modules, {"esptool": esptool}), transport.session():
            for operation in ("read-flash", "write-flash", "read-flash"):
                transport.run_checked(transport.argv() + [operation], operation)
            esptool.reset_chip.assert_not_called()
        esptool.detect_chip.assert_called_once_with("COM3", baud=115200, connect_mode="no-reset")
        chip.change_baud.assert_called_once_with(921600)
        esptool.reset_chip.assert_called_once_with(chip, "watchdog-reset")
        chip._port.close.assert_called_once()
        self.assertEqual(api.run_esptool.call_count, 3)
        for call in api.run_esptool.call_args_list:
            self.assertIs(call.kwargs["esp"], chip)
            self.assertIn("no-reset-stub", call.args[0])
            self.assertIn("--no-stub", call.args[0])

    def test_unknown_device_does_not_claim_bootloader_transition(self):
        class SilentSerial(FakeSerial):
            def write(self, data):
                self.writes.append(data)
                return len(data)
        with patch.dict(sys.modules, {"serial": types.SimpleNamespace(Serial=SilentSerial)}):
            self.assertFalse(device_service.request_rom_download("COM9", timeout=0.5))
        self.assertTrue(SilentSerial.instances[-1].closed)


if __name__ == "__main__":
    unittest.main()
