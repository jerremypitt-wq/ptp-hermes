"""Organizer key and HZGA grant issuance regression tests."""
import hashlib
import tempfile
import unittest
from pathlib import Path

from tools.service_center.game_authority import (
    AuthorityError, create_authority, decode_grant, issue_grant, load_authority,
    save_new_authority, verify_grant,
)

PASSWORD = "correct horse battery staple"
DEVICE_KEY = bytes.fromhex("11" * 32)


class GameAuthorityTests(unittest.TestCase):
    def setUp(self):
        self.document = create_authority(PASSWORD, bytes.fromhex("0102030405060708090a0b0c0d0e0f10"))
        self.authority = load_authority(self.document, PASSWORD)

    def test_encrypted_key_round_trip_and_wrong_password(self):
        self.assertIn(b"ENCRYPTED PRIVATE KEY", self.document)
        self.assertEqual(len(self.authority.public_key), 65)
        self.assertEqual(self.authority.issuer_key_id, hashlib.sha256(self.authority.public_key).digest())
        with self.assertRaises(AuthorityError):
            load_authority(self.document, "wrong password value")

    def test_create_file_never_overwrites_existing_key(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "game.hzkey"
            save_new_authority(path, self.document)
            original = path.read_bytes()
            with self.assertRaises(AuthorityError):
                save_new_authority(path, b"replacement")
            self.assertEqual(path.read_bytes(), original)

    def test_issue_decode_and_verify_device_bound_grant(self):
        wire = issue_grant(
            self.authority, node_id=0x12345678, meshtastic_public_key=DEVICE_KEY,
            serial=1, issued_at=1700000000, expires_at=1900000000,
            rank_id="rank.3", group_id="group.hermes.1",
            capabilities=("map.poi.delete.any", "chat.announcements.send"))
        self.assertLessEqual(len(wire), 219)
        parsed = decode_grant(wire)
        self.assertEqual(parsed.capabilities, ("chat.announcements.send", "map.poi.delete.any"))
        verified = verify_grant(wire, self.authority.public_key, game_id=self.authority.game_id,
                                node_id=0x12345678, meshtastic_public_key=DEVICE_KEY,
                                trusted_now=1800000000)
        self.assertEqual(verified.serial, 1)
        order = int("FFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551", 16)
        self.assertLessEqual(int.from_bytes(wire[-32:], "big"), order // 2)

    def test_rejects_wrong_subject_game_and_expiry(self):
        wire = issue_grant(
            self.authority, node_id=0x12345678, meshtastic_public_key=DEVICE_KEY,
            serial=1, issued_at=1700000000, expires_at=1900000000,
            rank_id="rank.1", capabilities=("map.poi.publish.global",))
        base = dict(wire=wire, public_key_sec1=self.authority.public_key,
                    meshtastic_public_key=DEVICE_KEY)
        with self.assertRaises(AuthorityError):
            verify_grant(**base, game_id=self.authority.game_id, node_id=0x12345679, trusted_now=1800000000)
        with self.assertRaises(AuthorityError):
            verify_grant(**base, game_id=b"\x02" * 16, node_id=0x12345678, trusted_now=1800000000)
        with self.assertRaises(AuthorityError):
            verify_grant(**base, game_id=self.authority.game_id, node_id=0x12345678, trusted_now=1900000000)

    def test_rejects_tampered_signature_and_noncanonical_payload(self):
        wire = issue_grant(
            self.authority, node_id=0x12345678, meshtastic_public_key=DEVICE_KEY,
            serial=1, issued_at=1700000000, expires_at=1900000000,
            rank_id="rank.1", capabilities=("chat.announcements.send",))
        damaged = bytearray(wire)
        damaged[25] ^= 1
        with self.assertRaises(AuthorityError):
            verify_grant(bytes(damaged), self.authority.public_key, game_id=self.authority.game_id,
                         node_id=0x12345678, meshtastic_public_key=DEVICE_KEY, trusted_now=1800000000)
        damaged = bytearray(wire)
        damaged[-65] = 0
        with self.assertRaises(AuthorityError):
            decode_grant(bytes(damaged))

    def test_rejects_invalid_serial_node_and_capability(self):
        for kwargs in (
            dict(node_id=0xFFFFFFFF, serial=1, capabilities=("chat.announcements.send",)),
            dict(node_id=0x12345678, serial=0, capabilities=("chat.announcements.send",)),
            dict(node_id=0x12345678, serial=1, capabilities=("unknown.capability",)),
        ):
            with self.assertRaises(AuthorityError):
                issue_grant(self.authority, meshtastic_public_key=DEVICE_KEY,
                            issued_at=1700000000, expires_at=1900000000,
                            rank_id="rank.1", **kwargs)


if __name__ == "__main__":
    unittest.main()
