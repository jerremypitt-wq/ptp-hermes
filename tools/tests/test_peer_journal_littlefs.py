"""Host littlefs-python fault injection for the experimental peer journal.

Runs the real C++ journal against upstream LittleFS in a simulated block device,
not Arduino/ESP LittleFS or real flash. No radio, encryption, or physical power
cut is tested. Requires littlefs-python>=0.16,<0.17 and g++ on Linux.
"""
from pathlib import Path
import ctypes
import shutil
import subprocess
import sys
import tempfile
import unittest

try:
    from littlefs import LittleFS, UserContext, LittleFSError, lfs
except ImportError:
    LittleFS = UserContext = LittleFSError = lfs = None

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "src/germes/HzPeerJournal.cpp"
BRIDGE = ROOT / "tools/tests/fixtures/peer_journal/littlefs_bridge.cpp"
READ = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_uint8, ctypes.POINTER(ctypes.c_uint8),
                        ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t))
WRITE = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_uint8, ctypes.POINTER(ctypes.c_uint8), ctypes.c_size_t)
KEY = (ctypes.c_uint8 * 32)(*[i + 1 for i in range(32)])
READY, UNINITIALIZED = 1, 2
SAVED, INDETERMINATE = 0, 6
BLOCK_SIZE = 256
BLOCK_COUNT = 64
CONFIG = dict(mount=False, block_size=BLOCK_SIZE, block_count=BLOCK_COUNT, read_size=16,
              prog_size=16, cache_size=64, lookahead_size=16)


if UserContext is not None:
    class Flash(UserContext):
        def __init__(self, raw=None):
            super().__init__(BLOCK_SIZE * BLOCK_COUNT)
            if raw is not None:
                self.buffer[:] = raw
            self.armed = False
            self.cut_at = None
            self.steps = 0
            self.tripped = False

        def arm(self, cut_at=None):
            self.armed = True
            self.cut_at = cut_at
            self.steps = 0
            self.tripped = False

        def fail_now(self):
            if not self.armed:
                return False
            if self.tripped:
                return True
            self.steps += 1
            if self.cut_at == self.steps:
                self.tripped = True
                return True
            return False

        def prog(self, cfg, block, off, data):
            return -5 if self.fail_now() else super().prog(cfg, block, off, data)

        def erase(self, cfg, block):
            return -5 if self.fail_now() else super().erase(cfg, block)

        def sync(self, cfg):
            return -5 if self.fail_now() else super().sync(cfg)


class LittleFsSlots:
    """Test-only bridge; mounts are explicit and never auto-format on failure."""
    def __init__(self, fs):
        self.fs = fs
        self.read_callback = READ(self._read)
        self.write_callback = WRITE(self._replace)

    @staticmethod
    def path(slot):
        return f"/hz-peer-{slot}"

    def _read(self, _context, slot, output, capacity, used):
        used[0] = 0
        try:
            handle = lfs.file_open(self.fs.fs, self.path(slot), "r")
        except LittleFSError as exc:
            return 1 if exc.code == LittleFSError.Error.LFS_ERR_NOENT else 3
        except Exception:
            return 3
        try:
            data = lfs.file_read(self.fs.fs, handle, capacity + 1)
            closing, handle = handle, None  # close exactly once, even on error
            lfs.file_close(self.fs.fs, closing)
            if len(data) > capacity:
                return 2  # TooLarge; never silently truncate
            if data:
                ctypes.memmove(output, data, len(data))
            used[0] = len(data)
            return 0
        except Exception:
            return 3
        finally:
            if handle is not None:
                try:
                    lfs.file_close(self.fs.fs, handle)
                except LittleFSError:
                    pass

    def _replace(self, _context, slot, source, size):
        tmp = f"/hz-peer-{slot}.tmp"
        handle = None
        try:
            data = ctypes.string_at(source, size)
            handle = lfs.file_open(self.fs.fs, tmp, "w")
            if lfs.file_write(self.fs.fs, handle, data) != len(data):
                return 1
            lfs.file_sync(self.fs.fs, handle)
            closing, handle = handle, None  # error still removes handle from LittleFS list
            lfs.file_close(self.fs.fs, closing)
            self.fs.rename(tmp, self.path(slot))
            return 0
        except Exception:
            return 1  # not evidence that the old or new slot is present
        finally:
            if handle is not None:
                try:
                    lfs.file_close(self.fs.fs, handle)
                except LittleFSError:
                    pass


class NativeJournal:
    def __init__(self, lib, fs):
        self.lib = lib
        self.slots = LittleFsSlots(fs)
        self.handle = lib.hz_test_create(self.slots.read_callback, self.slots.write_callback, None)
        if not self.handle:
            raise MemoryError("host test bridge")

    def close(self):
        if self.handle:
            self.lib.hz_test_destroy(self.handle)
            self.handle = None

    def open(self):
        return self.lib.hz_test_open(self.handle)

    def initialize(self):
        return self.lib.hz_test_init(self.handle)

    def remember(self, id):
        return self.lib.hz_test_remember(self.handle, id, f"peer-{id}".encode(), KEY)

    def has(self, id):
        return self.lib.hz_test_contains(self.handle, id, KEY)

    def count(self):
        return self.lib.hz_test_count(self.handle)


def mount(raw=None, format_new=False):
    flash = Flash(raw)
    fs = LittleFS(context=flash, **CONFIG)
    if format_new:
        fs.format()  # only an explicit fresh test image, never a failed mount
    fs.mount()
    return flash, fs


@unittest.skipUnless(sys.platform.startswith("linux") and LittleFS is not None,
                     "requires Linux, g++, and littlefs-python")
class PeerJournalLittleFs(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.cxx = shutil.which("g++")
        if not cls.cxx:
            raise unittest.SkipTest("g++ unavailable")
        cls.tmp = tempfile.TemporaryDirectory(prefix="gm-peer-lfs-")
        output = Path(cls.tmp.name) / "bridge.so"
        command = [cls.cxx, "-std=c++17", "-shared", "-fPIC", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra",
                   "-Werror", "-I", str(ROOT / "src"), str(SOURCE), str(BRIDGE), "-o", str(output)]
        result = subprocess.run(command, capture_output=True, text=True)
        if result.returncode:
            raise AssertionError(result.stdout + result.stderr)
        cls.lib = ctypes.CDLL(str(output))
        cls.lib.hz_test_create.argtypes = [READ, WRITE, ctypes.c_void_p]
        cls.lib.hz_test_create.restype = ctypes.c_void_p
        cls.lib.hz_test_destroy.argtypes = [ctypes.c_void_p]
        cls.lib.hz_test_destroy.restype = None
        for name in ("hz_test_open", "hz_test_init"):
            fn = getattr(cls.lib, name)
            fn.argtypes = [ctypes.c_void_p]
            fn.restype = ctypes.c_int
        cls.lib.hz_test_remember.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.c_char_p,
                                             ctypes.POINTER(ctypes.c_uint8)]
        cls.lib.hz_test_remember.restype = ctypes.c_int
        cls.lib.hz_test_contains.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.POINTER(ctypes.c_uint8)]
        cls.lib.hz_test_contains.restype = ctypes.c_int
        cls.lib.hz_test_count.argtypes = [ctypes.c_void_p]
        cls.lib.hz_test_count.restype = ctypes.c_size_t

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def seed(self, count=3):
        flash, fs = mount(format_new=True)
        journal = NativeJournal(self.lib, fs)
        self.assertEqual(journal.open(), UNINITIALIZED)
        self.assertEqual(journal.initialize(), SAVED)
        for peer in range(1, count + 1):
            self.assertEqual(journal.remember(peer), SAVED)
        journal.close()
        fs.unmount()
        return bytes(flash.buffer)

    def reopened(self, raw, expected=3):
        flash, fs = mount(raw)
        journal = NativeJournal(self.lib, fs)
        self.assertEqual(journal.open(), READY)
        self.assertGreaterEqual(journal.count(), expected)
        for peer in range(1, expected + 1):
            self.assertEqual(journal.has(peer), 1, f"peer {peer} lost after remount")
        return flash, fs, journal

    def test_real_littlefs_interrupted_block_operations(self):
        # First admission (other bank missing), then each bank as the target
        # of a replacement. Earlier peers are treated like closed conversations.
        empty = self.seed(0)
        three = self.seed(3)
        flash, fs, journal = self.reopened(three, 3)
        self.assertEqual(journal.remember(4), SAVED)
        journal.close()
        fs.unmount()
        four = bytes(flash.buffer)
        total = 0
        for base, expected, incoming in ((empty, 0, 1), (three, 3, 4), (four, 4, 5)):
            flash, fs, journal = self.reopened(base, expected)
            flash.arm()
            self.assertEqual(journal.remember(incoming), SAVED)
            steps = flash.steps
            journal.close()
            fs.unmount()
            self.assertGreater(steps, 2)
            total += steps
            outcomes = set()
            for cutoff in range(1, steps + 1):
                with self.subTest(existing=expected, cutoff=cutoff, total=steps):
                    flash, fs, journal = self.reopened(base, expected)
                    flash.arm(cutoff)
                    result = journal.remember(incoming)
                    self.assertTrue(flash.tripped, f"fault point {cutoff} was not exercised")
                    self.assertIn(result, (SAVED, INDETERMINATE))
                    journal.close()
                    # No clean unmount: after the injected failure all further block
                    # writes are rejected, and the next mount gets the frozen bytes.
                    raw_after_cut = bytes(flash.buffer)
                    _new_flash, new_fs, reopened = self.reopened(raw_after_cut, expected)
                    present = reopened.has(incoming)
                    self.assertIn(present, (0, 1))
                    outcomes.add(present)
                    self.assertEqual(reopened.count(), expected + present)
                    if result == SAVED:
                        self.assertEqual(present, 1, "reported durable save disappeared")
                    reopened.close()
                    new_fs.unmount()
            self.assertIn(0, outcomes, "faults did not exercise a lost pending update")
        print(f"LittleFS: {total} simulated prog/erase/sync interruptions across three writes")

    def test_filesystem_full_is_reported_without_losing_existing_peers(self):
        flash, fs, journal = self.reopened(self.seed())
        full = False
        handle = lfs.file_open(fs.fs, "/fill", "w")
        try:
            for _ in range(1024):
                lfs.file_write(fs.fs, handle, b"Z" * 128)
                lfs.file_sync(fs.fs, handle)
        except LittleFSError:
            full = True
        finally:
            try:
                lfs.file_close(fs.fs, handle)
            except LittleFSError:
                pass
        self.assertTrue(full, "test did not reach LittleFS capacity")
        result = journal.remember(4)
        self.assertEqual(result, INDETERMINATE)
        journal.close()
        # Remount the image; no formatting or deletion of existing slots.
        raw = bytes(flash.buffer)
        _fresh_flash, fresh_fs, fresh = self.reopened(raw)
        self.assertEqual(fresh.count(), 3)
        self.assertEqual(fresh.has(4), 0)
        fresh.close()
        fresh_fs.unmount()


if __name__ == "__main__":
    unittest.main()
