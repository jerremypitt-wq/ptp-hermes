import io
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

from littlefs import LittleFS, UserContext
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "audit"))
import history_compare as hc
from protect_backup import _seal


def row(ts, text=b"private message", status=3):
    return struct.pack("<cHIIBIB", b"M", len(text)+14, 1111, 2222, 1, ts, status)+text


def pair(a, b):
    return hc.compare((io.BytesIO(a), len(a)), (io.BytesIO(b), len(b)))


class Continuity(unittest.TestCase):
    def test_compare(self):
        a,b = row(9),row(10)
        for before, after, outcome in [
                (a+a, a+a, "identical"), (a+b, b+a, "changed_or_reordered"),
                (a, row(9, b"private messagE"), "changed_or_reordered"),
                (a+a, a, "shorter"), (a, a+b, "appended"),
                (a+a, a+row(9,status=0), "status_only"), (a+b, a+b[:-1], "damaged"),
                (a+b[:-1], a, "damaged"), (a+b"X", a, "damaged")]:
            result = pair(before, after)
            self.assertEqual(result["outcome"], outcome)
            for value in ("private", "1111", "2222"):
                self.assertNotIn(value, json.dumps(result))
        self.assertEqual(pair(a+a,a+row(9,status=2))["status_changes"],1)
        for tag in (0x40, 0x80, 0xC0):
            self.assertEqual(pair(a,row(9,status=tag))["after"]["unexpected_status"], 0)
        self.assertEqual(pair(a,row(9,status=9))["after"]["unexpected_status"],1)
        self.assertEqual(pair(a,a+b[:-1])["after"]["error_offset"], len(a))

    def test_real_images(self):
        with tempfile.TemporaryDirectory() as d:
            raw = Path(d)/"old.bin"
            wrapped = Path(d)/"new.hzb"
            ctx = UserContext(4096*32)
            fs = LittleFS(context=ctx, block_count=32, block_size=4096, mount=False)
            fs.format()
            fs.mount()
            fs.unmount()
            raw.write_bytes(bytes(ctx.buffer))
            with hc.archive(raw) as before:
                self.assertEqual(before,(None,0))
            fs.mount()
            with fs.open(hc.ARCHIVE,"wb") as stream:
                stream.write(row(3))
            fs.unmount()
            image = bytes(ctx.buffer)
            raw.write_bytes(image)
            secret = "local synthetic test only"
            wrapped.write_bytes(_seal(image, secret))
            with patch.object(hc, "_prompt", return_value=secret), hc.archive(raw) as a, hc.archive(wrapped) as b:
                self.assertEqual(hc.compare(a,b)["outcome"], "identical")
            self.assertEqual(raw.read_bytes(), image)
            self.assertEqual(len(list(Path(d).iterdir())), 2)


if __name__ == "__main__":
    unittest.main()
