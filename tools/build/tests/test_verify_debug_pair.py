"""Offline regression checks for GitHub Actions artifact pairing."""
import hashlib
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from zipfile import ZipFile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from check_panel_package import check, ENVS
from verify_debug_pair import verify, verify_local


def archive(**files):
    data = io.BytesIO()
    with ZipFile(data, "w") as out:
        for name, body in files.items():
            out.writestr(name, body)
    return data.getvalue()


class DebugPairTest(unittest.TestCase):
    def setUp(self):
        self.elf = b"\x7fELF" + bytes(range(256))
        self.debug = archive(**{"old-version.elf": self.elf})
        self.image = bytearray(208)
        self.image[0] = 0xe9
        self.image[12] = 9
        self.image[32:36] = bytes.fromhex("3254cdab")
        self.image[176:] = hashlib.sha256(self.elf).digest()

    def check_pair(self, panel="35", version="2.11.0"):
        meta = dict(chip="esp32s3", panel="35", fw_version="2.11.0")
        package = archive(**{"hz/flash.json": json.dumps(meta), "hz/firmware.bin": self.image})
        outer = archive(**{"hz.zip": package})
        return verify(io.BytesIO(outer), io.BytesIO(self.debug), panel, version)

    def test_versioned_symbols(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = root/"src"/"horizon"/"HorizonStrings.h"
            source.parent.mkdir(parents=True)
            source.write_text('constexpr const char *kFirmwareVersion = "2.11.0";')
            for panel, env in ENVS.items():
                build = root/"firmware-hz"/".pio"/"build"/env
                build.mkdir(parents=True)
                meta = dict(chip="esp32s3", panel=panel, fw_version="2.11.0")
                package = root/f"horizon-2.11.0-{panel}in.zip"
                package.write_bytes(archive(**{"flash.json": json.dumps(meta), "firmware.bin": self.image}))
                with self.assertRaises(ValueError):
                    check(root, panel)
                (build/"firmware-version.elf").write_bytes(self.elf)
                check(root, panel)
                (build/"firmware.elf").write_bytes(self.elf)
                with self.assertRaises(ValueError):
                    check(root, panel)

    def test_local_before_upload(self):
        meta = dict(chip="esp32s3", panel="35", fw_version="2.11.0")
        with tempfile.TemporaryDirectory() as tmp:
            package = Path(tmp)/"firmware.zip"
            elf = Path(tmp)/"firmware.elf"
            package.write_bytes(archive(**{"hz/flash.json": json.dumps(meta), "hz/firmware.bin": self.image}))
            elf.write_bytes(self.elf)
            self.assertEqual(verify_local(package, elf, "35", "2.11.0"), self.check_pair())
            elf.write_bytes(self.elf+b"x")
            with self.assertRaisesRegex(ValueError, "mismatch"):
                verify_local(package, elf, "35", "2.11.0")

    def test_exact_hash_despite_filename(self):
        self.assertEqual(self.check_pair(), hashlib.sha256(self.elf).hexdigest())

    def test_wrong_target(self):
        for args in [("50", "2.11.0"), ("35", "2.10.1")]:
            with self.assertRaisesRegex(ValueError, "panel"):
                self.check_pair(*args)

    def test_changed_elf(self):
        self.debug = archive(**{"same.elf": self.elf + b"x"})
        with self.assertRaisesRegex(ValueError, "mismatch"):
            self.check_pair()

    def test_ambiguous_symbols(self):
        self.debug = archive(**{"one.elf": self.elf, "two.elf": self.elf})
        with self.assertRaisesRegex(ValueError, "Expected one"):
            self.check_pair()

    def test_missing_descriptor(self):
        self.image[32] = 0
        with self.assertRaisesRegex(ValueError, "descriptor"):
            self.check_pair()


if __name__ == "__main__":
    unittest.main()
