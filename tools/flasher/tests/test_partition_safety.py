"""Validate ESP partition tables before using their offsets for raw writes."""
import hashlib
from pathlib import Path
import struct
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
import data_update  # noqa: E402

OFFSET = 0xC90000
SIZE = 0x360000


def entry(name, typ, subtype, offset, size, flags=0):
    return struct.pack("<HBBII16sI", 0x50AA, typ, subtype, offset, size, name.encode(), flags)


def table(entries, md5=True, size=0xC00, signature=b""):
    data = b"".join(entries)
    if md5:
        data += b"\xeb\xeb" + b"\xff" * 14 + hashlib.md5(data, usedforsecurity=False).digest()
    data += b"\xff" * (size - len(data))
    return data + signature


class PartitionSafety(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.path = Path(self.tmp.name) / "partitions.bin"
        self.entries = [entry("nvs", 1, 2, 0x9000, 0x5000),
                        entry("otadata", 1, 0, 0xE000, 0x2000),
                        entry("app", 0, 0x10, 0x10000, 0x600000),
                        entry("spiffs", 1, 0x82, OFFSET, SIZE)]

    def tearDown(self):
        self.tmp.cleanup()

    def parse(self, value):
        self.path.write_bytes(value)
        return data_update.read_data_partition(self.path)

    def test_valid_table_md5_legacy_and_signature(self):
        for value in (table(self.entries), table(self.entries, md5=False),
                      table(self.entries, signature=b"s" * 1024)):
            with self.subTest(length=len(value)):
                self.assertEqual(self.parse(value), (OFFSET, SIZE, "spiffs"))
        littlefs = self.entries[:-1] + [entry("littlefs", 1, 0x83, OFFSET, SIZE)]
        self.assertEqual(self.parse(table(littlefs)), (OFFSET, SIZE, "littlefs"))
        # Non-target flags (e.g. encrypted NVS) do not describe the data volume.
        encrypted_nvs = [entry("nvs", 1, 2, 0x9000, 0x5000, 1)] + self.entries[1:]
        self.assertEqual(self.parse(table(encrypted_nvs)), (OFFSET, SIZE, "spiffs"))

    def test_pinned_meshtastic_crowpanel_16mb_layout(self):
        # default_16MB.csv from Meshtastic 8e6a88d, converted with ESP-IDF
        # v5.3.2 gen_esp32part.py. The hash also checks the complete binary
        # layout and MD5 record against that generated fixture.
        rows = [entry("nvs", 1, 2, 0x9000, 0x5000),
                entry("otadata", 1, 0, 0xE000, 0x2000),
                entry("app0", 0, 0x10, 0x10000, 0x640000),
                entry("app1", 0, 0x11, 0x650000, 0x640000),
                entry("spiffs", 1, 0x82, OFFSET, SIZE),
                entry("coredump", 1, 3, 0xFF0000, 0x10000)]
        generated = table(rows)
        self.assertEqual(hashlib.sha256(generated).hexdigest(),
                         "bd0f7954aca2ef7d925ee21aaa1f3dc8822d1d6ce5cbbd26a135e5886bfff6ce")
        self.assertEqual(self.parse(generated), (OFFSET, SIZE, "spiffs"))

    def test_corrupt_or_unterminated_tables_are_rejected(self):
        valid = table(self.entries)
        changed = bytearray(valid)
        changed[4] ^= 0x10
        bad_md5 = bytearray(valid)
        bad_md5[32 * len(self.entries) + 20] ^= 1
        garbage_after_end = bytearray(valid)
        garbage_after_end[32 * (len(self.entries) + 3)] = 1
        malformed_marker = bytearray(valid)
        malformed_marker[32 * len(self.entries) + 2] = 0
        extra_entry_after_md5 = (valid[:32 * (len(self.entries) + 1)] +
                                 entry("extra", 1, 2, 0x700000, 0x1000) +
                                 valid[32 * (len(self.entries) + 2):])
        for value in (bytes(changed), bytes(bad_md5), bytes(garbage_after_end),
                      bytes(malformed_marker), extra_entry_after_md5,
                      b"x", b"\xff" * 4097, b"\xff" * 4096,
                      b"".join(self.entries)):
            with self.subTest(length=len(value)), self.assertRaises(ValueError):
                self.parse(value)

    def test_bad_partition_geometry_type_ambiguity_and_flags(self):
        target = self.entries[-1]
        cases = [
            # Corrupt an app partition so it overlaps the data partition.
            self.entries[:-1] + [entry("other", 1, 2, OFFSET - 0x1000, 0x2000), target],
            self.entries + [entry("littlefs", 1, 0x83, 0x700000, 0x10000)],
            self.entries + [entry("spiffs", 1, 0x82, 0x700000, 0x10000)],
            self.entries[:-1] + [entry("spiffs", 0, 0x10, OFFSET, SIZE)],
            self.entries[:-1] + [entry("spiffs", 1, 2, OFFSET, SIZE)],
            self.entries[:-1] + [entry("spiffs", 1, 0x82, OFFSET, SIZE, 1)],  # encrypted
            self.entries[:-1] + [entry("spiffs", 1, 0x82, OFFSET, SIZE, 2)],  # readonly
            self.entries[:-1] + [entry("spiffs", 1, 0x82, OFFSET + 1, SIZE)],
            self.entries[:-1] + [entry("spiffs", 1, 0x82, OFFSET, SIZE + 1)],
            self.entries[:-1] + [entry("spiffs", 1, 0x82, OFFSET, 0x400000)],  # beyond 16 MiB
            self.entries[:-1] + [entry("spiffs", 1, 0x82, OFFSET, 0x1000)],
            self.entries[:-1] + [entry("notfs", 1, 0x82, OFFSET, SIZE)],
        ]
        for entries in cases:
            with self.subTest(entries=entries), self.assertRaises(ValueError):
                self.parse(table(entries))


if __name__ == "__main__":
    unittest.main()
