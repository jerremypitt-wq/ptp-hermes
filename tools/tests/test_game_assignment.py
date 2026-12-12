"""Interoperability tests use a new transient private key for every case."""
from dataclasses import replace
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
try:
    from cryptography.hazmat.primitives.asymmetric import ec
except ImportError:
    ec = None
else:
    from service_center.game_grant import Assignment, public_bytes


@unittest.skipUnless(ec, "requires Service Center cryptography")
class GameGrant(unittest.TestCase):
    def setUp(self):
        self.private = ec.generate_private_key(ec.SECP256R1())
        self.public = self.private.public_key()
        self.assignment = Assignment(b"\x01" * 16, 0x12345678, hashlib.sha256(bytes([2]) * 32).digest(), 42,
                                     1700000000, 1700000020, "a" * 63, "b" * 63,
                                     ("chat.announcements.send", "map.poi.delete.any"))

    def test_strict_format(self):
        valid = self.assignment
        self.assertEqual(len(valid.sign(self.private)), 306)
        self.assertEqual(valid.encode(self.public),
                         replace(valid, permissions=valid.permissions[::-1]).encode(self.public))
        for changes in (dict(node=0), dict(node=0xffffffff), dict(game=bytes(16)), dict(serial=0),
                        dict(fingerprint=bytes(32)), dict(group="bad id"), dict(rank="a" * 64),
                        dict(expires=valid.issued), dict(permissions=("unknown",)),
                        dict(permissions=valid.permissions * 2), dict(revoke=True)):
            with self.subTest(changes=changes), self.assertRaises(ValueError):
                replace(valid, **changes).sign(self.private)
        with self.assertRaises(ValueError):
            valid.sign(ec.generate_private_key(ec.SECP384R1()))

    def test_firmware_accepts_valid_signature_and_fails_closed(self):
        cxx = shutil.which("g++")
        include = Path(os.environ.get("HZ_MBED_INCLUDE", "/usr/include"))
        if not cxx or not (include / "mbedtls/ecdsa.h").exists():
            self.skipTest("requires g++ and mbedTLS 3 development files")
        link = os.environ.get("HZ_MBED_CRYPTO", "-lmbedcrypto")
        revoke = replace(self.assignment, serial=43, expires=0, rank="", group="", permissions=(), revoke=True)
        data = public_bytes(self.public) + self.assignment.sign(self.private) + revoke.sign(self.private)
        with tempfile.TemporaryDirectory() as tmp:
            binary = str(Path(tmp) / "check-grant")
            subprocess.run([cxx, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                            "-I", str(include), "-I", str(ROOT / "src"),
                            str(ROOT / "tools/tests/fixtures/game_grant/verify.cpp"),
                            link, "-o", binary], check=True)
            subprocess.run([binary], input=data, check=True)


if __name__ == "__main__":
    unittest.main()
