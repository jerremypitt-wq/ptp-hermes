"""Authenticated offline backups. No serial ports or user data."""
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "audit"))
import protect_backup as backup
from cryptography.exceptions import InvalidTag


class Backup(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.raw = self.root / "source.bin"
        self.data = b"synthetic-private-content" + bytes(range(256))*64
        self.raw.write_bytes(self.data)
        self.sealed = self.root / "first.hzb"
        self.new = self.root / "second.hzb"
        self.out = self.root / "recovery.bin"
        self.one = "тестовая фраза номер один"
        self.two = "тестовая фраза номер два"

    def test_roundtrip_and_rotation(self):
        backup.process("seal", self.raw, self.sealed, self.one)
        original = self.sealed.read_bytes()
        self.assertNotIn(self.data[:24], original)
        backup.process("check", self.sealed, None, self.one)
        backup.process("rekey", self.sealed, self.new, self.one, self.two)
        with self.assertRaises(InvalidTag):
            backup.process("restore", self.new, self.out, self.one)
        self.assertFalse(self.out.exists())
        backup.process("restore", self.new, self.out, self.two)
        self.assertEqual(self.data, self.out.read_bytes())
        self.assertEqual(self.data, self.raw.read_bytes())
        self.assertEqual(original, self.sealed.read_bytes())
        self.assertNotEqual(original[9:37], self.new.read_bytes()[9:37])

    def test_tampering_and_truncation(self):
        blob = backup._seal(self.data, self.one)
        self.assertNotEqual(blob[9:37], backup._seal(self.data, self.one)[9:37])
        variants = [blob[:4], blob[:-1], blob+b"x"]
        for pos in (4, 8, 9, 25, backup.HEADER.size, len(blob)-1):
            variants.append(blob[:pos] + bytes([blob[pos] ^ 1]) + blob[pos+1:])
        for damaged in variants:
            self.sealed.write_bytes(damaged)
            with self.assertRaises((InvalidTag, ValueError)):
                backup.process("restore", self.sealed, self.out, self.one)
            self.assertFalse(self.out.exists())

    def test_fail_closed(self):
        for phrase in ("1234", "1"*24, " " * 22, "short"):
            with self.assertRaises(ValueError):
                backup.process("seal", self.raw, self.sealed, phrase)
        with self.assertRaises(FileExistsError):
            backup.process("seal", self.raw, self.raw, self.one)
        with patch.object(backup, "LIMIT", 100), self.assertRaises(ValueError):
            backup.process("seal", self.raw, self.sealed, self.one)
        with patch.object(backup.os, "fsync", side_effect=OSError()), self.assertRaises(OSError):
            backup.process("seal", self.raw, self.sealed, self.one)
        self.assertEqual(list(self.root.iterdir()), [self.raw])
        self.assertEqual(self.raw.read_bytes(), self.data)

    def test_compare_protected_images_without_plaintext_files(self):
        import protected_capacity
        import map_capacity
        from littlefs import LittleFS, UserContext
        def image(payload):
            context = UserContext(128 * 4096)
            fs = LittleFS(context=context, mount=False, block_size=4096, block_count=128,
                          read_size=16, prog_size=16, cache_size=512, lookahead_size=128)
            fs.format()
            fs.mount()
            with fs.open("/private", "wb") as stream:
                stream.write(payload)
            fs.unmount()
            return bytes(context.buffer)

        first, second = image(b"one"), image(self.data)
        self.sealed.write_bytes(backup._seal(first, self.one))
        self.new.write_bytes(backup._seal(second, self.two))
        contents = {p: p.read_bytes() for p in self.root.iterdir()}
        with patch.object(backup, "_prompt", side_effect=[self.two, self.one]):
            report = protected_capacity.inspect(self.new, self.sealed)
        self.assertEqual(report, map_capacity.inspect_images(second, previous=first))
        self.assertEqual(report["comparison"]["delta"]["file_bytes"], len(self.data)-3)
        self.assertNotIn("private", str(report))
        with patch.object(backup, "_prompt", side_effect=[self.two, self.two]), \
             patch.object(map_capacity, "inspect_images") as analyze, self.assertRaises(InvalidTag):
            protected_capacity.inspect(self.new, self.sealed)
        analyze.assert_not_called()
        with self.assertRaises(ValueError):
            backup.read_protected(self.raw, self.one)
        self.assertEqual({p: p.read_bytes() for p in self.root.iterdir()}, contents)

    def test_secret_input(self):
        with patch.object(sys.stdin, "isatty", return_value=False), self.assertRaises(ValueError):
            backup._prompt(False)
        with patch.object(sys.stdin, "isatty", return_value=True), \
             patch.object(backup.getpass, "getpass", side_effect=[self.one, self.two]), self.assertRaises(ValueError):
            backup._prompt(True)


if __name__ == "__main__":
    unittest.main()
