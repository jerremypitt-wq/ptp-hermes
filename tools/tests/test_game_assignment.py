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

    def test_desktop_verifies_context_and_rejects_replay(self):
        from service_center.game_grant import verify_packet
        a = self.assignment
        packet = a.sign(self.private)
        ctx = dict(node=a.node, game=a.game, fingerprint=a.fingerprint, now=a.issued, last_serial=41)
        self.assertEqual(verify_packet(packet, self.public, **ctx), a)
        for override in (dict(now=a.expires), dict(now=a.issued - 1), dict(now=0), dict(last_serial=42),
                         dict(last_serial=-1), dict(node=1), dict(game=b"x" * 16),
                         dict(fingerprint=b"x" * 32)):
            with self.subTest(override=override), self.assertRaises(ValueError):
                verify_packet(packet, self.public, **(ctx | override))
        with self.assertRaises(ValueError):
            verify_packet(packet, ec.generate_private_key(ec.SECP256R1()).public_key(), **ctx)
        for i in range(len(packet)):
            changed = bytearray(packet)
            changed[i] ^= 1
            for bad in (packet[:i], bytes(changed)):
                with self.assertRaises(ValueError):
                    verify_packet(bad, self.public, **ctx)
        revoke = replace(a, serial=43, expires=0, rank="", group="", permissions=(), revoke=True)
        self.assertEqual(verify_packet(revoke.sign(self.private), self.public,
                                      **(ctx | dict(now=a.expires, last_serial=42))), revoke)

    def test_signed_noncanonical_fields_are_rejected(self):
        from cryptography.hazmat.primitives import hashes
        from cryptography.hazmat.primitives.asymmetric import utils
        from service_center.game_grant import verify_packet
        a = self.assignment
        for offset in (0, 4, 21, 113, 114, 116):
            body = bytearray(a.encode(self.public))
            body[offset] ^= 128
            sig = self.private.sign(bytes(body), ec.ECDSA(hashes.SHA256()))
            packet = bytes(body) + b"".join(n.to_bytes(32, "big") for n in utils.decode_dss_signature(sig))
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                verify_packet(packet, self.public, game=a.game, node=a.node,
                              fingerprint=a.fingerprint, now=a.issued, last_serial=0)

    def test_offline_audit_does_not_install_or_echo_identifiers(self):
        import json
        import time
        a = replace(self.assignment, expires=int(time.time()) + 3600)
        with tempfile.TemporaryDirectory() as td:
            key, packet = Path(td)/"trusted.pub", Path(td)/"record.hzg"
            key.write_bytes(public_bytes(self.public))
            packet.write_bytes(a.sign(self.private))
            command = [sys.executable, str(ROOT/"tools/audit/game_assignment.py"), str(packet),
                       "--public-key", str(key), "--game", a.game.hex(), "--node", f"{a.node:08x}",
                       "--fingerprint", a.fingerprint.hex(), "--last-serial", "41"]
            out = subprocess.check_output(command, text=True)
            self.assertEqual(json.loads(out), {"kind": "assignment", "serial": 42, "expires": a.expires,
                                               "permissions": list(a.permissions), "installed": False})
            command[-1] = "42"
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 1)
            self.assertNotIn(a.fingerprint.hex(), result.stderr + result.stdout)
            self.assertEqual(set(Path(td).iterdir()), {key, packet})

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
