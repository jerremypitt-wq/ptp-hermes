"""Host tests for the Horizon USB service handshake."""
import sys
import types
import unittest
from pathlib import Path
from unittest.mock import patch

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

    def test_apply_rank_permissions_sends_four_masks(self):
        with patch.dict(sys.modules, {"serial": self.module}):
            self.assertTrue(device_service.apply_rank_permissions("COM8", [0, 0, 3, 15], timeout=0.5))
        link = FakeSerial.instances[-1]
        self.assertEqual(link.writes, [b"HZSC/1 RIGHTS 0,0,3,15" + NL])
        self.assertTrue(link.closed)

    def test_apply_wallet_currency_over_usb(self):
        with patch.dict(sys.modules, {"serial": self.module}):
            self.assertTrue(device_service.apply_wallet_enabled(
                "COM8", True, timeout=0.5, currency_label="Игровой жетон"))
        self.assertEqual(FakeSerial.instances[-1].writes,
                         ["HZSC/1 WALLET 1 Игровой жетон".encode("utf-8") + NL])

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

    def test_profile_transfer_surfaces_firmware_storage_failure(self):
        class FailingSerial(FakeSerial):
            def write(self, data):
                self.lines.append(b"HZSC/1 PROFILE SAVE_ERROR" + CRLF)
                return len(data)

        with patch.dict(sys.modules, {"serial": types.SimpleNamespace(Serial=FailingSerial)}):
            with self.assertRaisesRegex(ValueError, "SAVE_ERROR"):
                device_service.apply_profile_settings("COM8", [0, 0, 3, 15], False, "КР")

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
