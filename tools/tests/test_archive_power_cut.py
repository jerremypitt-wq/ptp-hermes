"""LittleFS write ordering, with a synthetic flash image. No device or serial access."""
import struct
import unittest

from littlefs import LittleFS, UserContext

BLOCK = 4096
COUNT = 24
PATH = "/horizon.msg"
TEMP = PATH + ".tmp"


class Snapshots(UserContext):
    """Preserve the device at operation boundaries and after a torn prefix."""
    def __init__(self):
        super().__init__(BLOCK * COUNT)
        self.samples = None

    def snapshot(self, kind, start=0, prefix=b""):
        if self.samples is None:
            return
        self.samples.append((kind, bytes(self.buffer)))
        if prefix:
            torn = bytearray(self.buffer)
            torn[start:start+len(prefix)] = prefix
            self.samples.append((kind+"-partial", bytes(torn)))

    def erase(self, cfg, block):
        self.snapshot("erase", block*BLOCK, b"\xff"*(BLOCK//2))
        return super().erase(cfg, block)

    def prog(self, cfg, block, off, data):
        pos = block*BLOCK + off
        programmed = bytes(old & new for old, new in zip(self.buffer[pos:pos+len(data)], data))
        self.snapshot("prog", pos, programmed[:len(data)//2])
        return super().prog(cfg, block, off, programmed)

    def sync(self, cfg):
        self.snapshot("sync")
        return super().sync(cfg)


def mount(context, *, fresh=False):
    fs = LittleFS(context=context, mount=False, block_size=BLOCK, block_count=COUNT,
                  read_size=16, prog_size=16, cache_size=512, lookahead_size=16)
    if fresh:
        fs.format()
    fs.mount()
    return fs


def message(index):
    text = bytes([65 + index%26])*48
    return struct.pack("<cHIIBIB", b"M", 14+len(text), 1, 2, 0, index, 3) + text


def read(fs, name):
    with fs.open(name, "rb") as stream:
        return stream.read()


class ArchivePowerCut(unittest.TestCase):
    def exercise(self, rewrite):
        flash = Snapshots()
        fs = mount(flash, fresh=True)
        old = b"".join(message(i) for i in range(63))
        with fs.open(PATH, "wb") as stream:
            stream.write(old)
        with fs.open("/sentinel", "wb") as stream:
            stream.write(b"unchanged")
        fs.unmount()
        fs = mount(flash)
        flash.samples = []
        if rewrite:
            new = old[:16]+b"\x00"+old[17:]
            with fs.open(TEMP, "wb", buffering=0) as stream:
                for pos in range(0, len(new), 65):
                    self.assertEqual(stream.write(new[pos:pos+65]), 65)
            self.assertEqual(read(fs, TEMP), new)
            fs.rename(TEMP, PATH)
        else:
            new = old+message(63)
            with fs.open(PATH, "ab", buffering=0) as stream:
                self.assertEqual(stream.write(message(63)), 65)
            self.assertEqual(read(fs, PATH)[len(old):], message(63))
        flash.snapshot("committed")
        fs.unmount()
        kinds = set()
        outcomes = set()
        for index, (kind, raw) in enumerate(flash.samples):
            with self.subTest(rewrite=rewrite, point=index, operation=kind):
                frozen = UserContext(len(raw))
                frozen.buffer[:] = raw
                restored = mount(frozen)
                try:
                    value = read(restored, PATH)
                    self.assertTrue(value == old or value == new)
                    self.assertEqual(read(restored, "/sentinel"), b"unchanged")
                    if kind == "committed":
                        self.assertEqual(value, new)
                    kinds.add(kind)
                    outcomes.add(value == new)
                finally:
                    restored.unmount()
        self.assertEqual(outcomes, {False, True})
        self.assertTrue({"erase-partial", "prog-partial", "sync"} <= kinds)
        print("LittleFS", "replace" if rewrite else "append", len(flash.samples), "snapshots")

    def test_append(self):
        self.exercise(False)

    def test_status_replacement(self):
        self.exercise(True)


if __name__ == "__main__":
    unittest.main()
