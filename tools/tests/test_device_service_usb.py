"""Host tests for the Horizon USB service handshake."""
import sys
import types
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from service_center import device_service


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
            self.lines.append(b"HZSC/1 INFO panel=50 version=2.9.1-germes" + CRLF)
        elif data == b"HZSC/1 BOOT" + NL:
            self.lines.append(b"HZSC/1 READY" + CRLF)
        elif data.startswith(b"HZSC/1 RIGHTS "):
            self.lines.append(b"HZSC/1 RIGHTS OK" + CRLF)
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
        self.assertEqual(info, {"panel": "50", "version": "2.9.1-germes"})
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

    def test_apply_rank_permissions_rejects_bad_matrix(self):
        with self.assertRaises(ValueError):
            device_service.apply_rank_permissions("COM8", [0, 16, 0, 0])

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
