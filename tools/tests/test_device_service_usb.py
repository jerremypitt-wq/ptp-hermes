"""Host tests for the Horizon USB service handshake."""
import json
import struct
import sys
import types
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "flasher"))
from service_center import device_service
from device_transport import EspToolTransport
from service_center.protocol_v2 import (
    CMD_HELLO, CMD_IDENTIFY, CMD_SET_RANK_PERMISSIONS, CMD_ENTER_ROM_BOOT,
    CMD_SET_PROFILE_BEGIN, CMD_SET_PROFILE_CHUNK, CMD_SET_PROFILE_COMMIT,
    RESPONSE, decode_frame, encode_frame,
)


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
        self.writes = []
        self.commands = []
        self.incoming = bytearray()
        self.closed = False
        self.opened = False
        self.silent = False
        FakeSerial.instances.append(self)

    @property
    def in_waiting(self):
        return len(self.incoming)

    def open(self):
        self.opened = True

    def reset_input_buffer(self):
        self.incoming.clear()

    def write(self, data):
        self.writes.append(bytes(data))
        request = decode_frame(data)
        self.commands.append(request)
        if self.silent:
            return len(data)
        payload = struct.pack("<H", 0)
        if request.command == CMD_HELLO:
            payload += struct.pack("<BH", 2, 1024)
        elif request.command == CMD_IDENTIFY:
            payload += json.dumps({
                "panel": "50",
                "version": "2.9.1-germes",
                "chip": "esp32s3",
                "board": "elecrow-adv-50",
            }).encode("utf-8")
        response = encode_frame(RESPONSE, request.command, request.sequence, payload)
        self.incoming.extend(response)
        return len(data)

    def flush(self):
        pass

    def read(self, size=1):
        size = max(1, int(size))
        data = bytes(self.incoming[:size])
        del self.incoming[:size]
        return data

    def close(self):
        self.closed = True


class UsbServiceHandshake(unittest.TestCase):
    def setUp(self):
        FakeSerial.instances.clear()
        self.module = types.SimpleNamespace(Serial=FakeSerial)

    def test_probe_device_info_uses_usb_service_without_reset_lines(self):
        with patch.dict(sys.modules, {"serial": self.module}):
            info = device_service.probe_device_info("COM8", timeout=0.5)
        self.assertEqual(info["panel"], "50")
        self.assertEqual(info["version"], "2.9.1-germes")
        link = FakeSerial.instances[-1]
        self.assertEqual([frame.command for frame in link.commands],
                         [CMD_HELLO, CMD_IDENTIFY])
        self.assertFalse(link.dtr)
        self.assertFalse(link.rts)
        self.assertFalse(link.dsrdtr)
        self.assertFalse(link.rtscts)
        self.assertTrue(link.closed)

    def test_request_rom_download_requires_positive_ack(self):
        with patch.dict(sys.modules, {"serial": self.module}):
            self.assertTrue(device_service.request_rom_download("COM8", timeout=0.5))
        link = FakeSerial.instances[-1]
        self.assertEqual([frame.command for frame in link.commands],
                         [CMD_HELLO, CMD_ENTER_ROM_BOOT])
        self.assertTrue(link.closed)

    def test_apply_rank_permissions_sends_four_masks(self):
        with patch.dict(sys.modules, {"serial": self.module}):
            self.assertTrue(device_service.apply_rank_permissions("COM8", [0, 0, 3, 15], timeout=0.5))
        link = FakeSerial.instances[-1]
        self.assertEqual([frame.command for frame in link.commands],
                         [CMD_HELLO, CMD_SET_RANK_PERMISSIONS])
        self.assertEqual(link.commands[-1].payload, bytes((0, 0, 3, 15)))
        self.assertTrue(link.closed)

    def test_apply_profile_bundle_sends_identified_chunked_transaction(self):
        bundle = b"HZDP" + bytes((1,)) + bytes(range(256)) * 2
        with patch.dict(sys.modules, {"serial": self.module}):
            self.assertTrue(device_service.apply_profile_bundle("COM8", bundle, timeout=1.0))
        link = FakeSerial.instances[-1]
        commands = [frame.command for frame in link.commands]
        self.assertEqual(commands, [
            CMD_HELLO, CMD_IDENTIFY, CMD_SET_PROFILE_BEGIN,
            CMD_SET_PROFILE_CHUNK, CMD_SET_PROFILE_COMMIT,
        ])
        size, _checksum = struct.unpack("<II", link.commands[2].payload)
        self.assertEqual(size, len(bundle))
        self.assertEqual(struct.unpack_from("<I", link.commands[3].payload)[0], 0)
        self.assertEqual(link.commands[3].payload[4:], bundle)

    def test_apply_profile_bundle_rejects_bad_package_before_opening_port(self):
        with self.assertRaises(ValueError):
            device_service.apply_profile_bundle("COM8", b"NOPE" + bytes(8))
        self.assertEqual(FakeSerial.instances, [])

    def test_apply_profile_bundle_reports_identity_and_transfer(self):
        events = []
        bundle = b"HZDP" + bytes((4,)) + bytes(range(256)) * 2
        with patch.dict(sys.modules, {"serial": self.module}):
            self.assertTrue(device_service.apply_profile_bundle(
                "COM8", bundle, timeout=2.0, log=events.append))
        self.assertTrue(any("USB-служба ответила" in item for item in events))
        self.assertTrue(any("Передача профиля подтверждена" in item for item in events))

    def test_apply_profile_bundle_surfaces_protocol_rejection(self):
        class RejectingSerial(FakeSerial):
            def write(self, data):
                self.writes.append(bytes(data))
                request = decode_frame(data)
                self.commands.append(request)
                status = 5 if request.command == CMD_SET_PROFILE_BEGIN else 0
                payload = struct.pack("<H", status)
                if request.command == CMD_HELLO:
                    payload += struct.pack("<BH", 2, 1024)
                elif request.command == CMD_IDENTIFY:
                    payload += json.dumps({
                        "panel": "50", "version": "horizon-os",
                        "chip": "esp32s3", "board": "elecrow-adv-50",
                    }).encode("utf-8")
                self.incoming.extend(encode_frame(RESPONSE, request.command, request.sequence, payload))
                return len(data)
        events = []
        bundle = b"HZDP" + bytes((4,)) + bytes(range(256)) * 2
        with patch.dict(sys.modules, {"serial": types.SimpleNamespace(Serial=RejectingSerial)}):
            self.assertFalse(device_service.apply_profile_bundle(
                "COM8", bundle, timeout=2.0, log=events.append))
        self.assertTrue(any("отклонила профиль" in item and "status 5" in item for item in events))

    def test_apply_rank_permissions_retries_after_usb_reenumeration(self):
        class FirstOpenFailsSerial(FakeSerial):
            open_attempts = 0

            def open(self):
                FirstOpenFailsSerial.open_attempts += 1
                if FirstOpenFailsSerial.open_attempts == 1:
                    raise OSError("USB CDC is still re-enumerating")
                super().open()

        with patch.dict(sys.modules, {"serial": types.SimpleNamespace(Serial=FirstOpenFailsSerial)}):
            self.assertTrue(device_service.apply_rank_permissions(
                "COM8", [0, 0, 3, 15], timeout=2.0))
        self.assertEqual(FirstOpenFailsSerial.open_attempts, 2)
        self.assertTrue(all(item.closed for item in FirstOpenFailsSerial.instances))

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
                self.writes.append(bytes(data))
                self.commands.append(decode_frame(data))
                self.silent = True
                return len(data)
        with patch.dict(sys.modules, {"serial": types.SimpleNamespace(Serial=SilentSerial)}):
            self.assertFalse(device_service.request_rom_download("COM9", timeout=0.5))
        self.assertTrue(SilentSerial.instances[-1].closed)


if __name__ == "__main__":
    unittest.main()
