"""Transient local authority data. Never touches a PDA."""
import contextlib
import io
from pathlib import Path
import sqlite3
import sys
import tempfile
import time
import unittest
from unittest.mock import patch

from cryptography.exceptions import InvalidTag
from cryptography.hazmat.primitives.asymmetric import ec

TOOLS = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(TOOLS), str(TOOLS/"audit")]
import game_authority as cli
from service_center import game_vault as vault
from service_center.game_grant import verify_packet

SECRET = "synthetic authority test"
BACKUP = "synthetic backup secret"
NODE = dict(node=27, fingerprint=b"f"*32)


class GameVault(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.db = Path(tmp.name)/"test.db"
        self.initial = vault.initialize(self.db, SECRET)
        self.kw = dict(**NODE, rank="rank.1", group="unit.0", expires=int(time.time())+600,
                       permissions=("chat.announcements.send",))

    def test_issue_revoke_and_stale_writer(self):
        with self.assertRaises(FileExistsError):
            vault.initialize(self.db, SECRET)
        head, packet = vault.record(self.db, SECRET, self.initial, **self.kw)
        with self.assertRaises(ValueError):
            vault.record(self.db, SECRET, self.initial, **self.kw)
        final, revoked = vault.record(self.db, SECRET, head, revoke=True, **NODE)
        status, public, history = vault.inspect(self.db, SECRET)
        self.assertEqual(status["head"], final)
        self.assertEqual([p for r, p in history], [packet, revoked])
        key = ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), public)
        for index, (_, raw) in enumerate(history):
            grant = verify_packet(raw, key, game=bytes.fromhex(status["game"]), **NODE,
                                  last_serial=index, now=int(time.time()))
            self.assertEqual(grant.revoke, index == 1)
        self.assertNotIn(packet, self.db.read_bytes())
        self.assertNotIn(NODE["fingerprint"], self.db.read_bytes())
        with self.assertRaises(ValueError):
            vault.record(self.db, SECRET, final, revoke=True, **NODE)

    def test_backup_cannot_restore_old_head(self):
        copy = vault.backup(self.db, SECRET, self.initial, BACKUP)
        new, _ = vault.record(self.db, SECRET, self.initial, **self.kw)
        destination = self.db.with_name("second.db")
        with self.assertRaises(ValueError):
            vault.restore(destination, copy, BACKUP, new, SECRET)
        self.assertFalse(destination.exists())
        copy = vault.backup(self.db, SECRET, new, BACKUP)
        with self.assertRaises(InvalidTag):
            vault.restore(destination, copy[:-1]+bytes([copy[-1]^1]), BACKUP, new, SECRET)
        self.assertFalse(destination.exists())
        vault.restore(destination, copy, BACKUP, new, SECRET)
        original = vault.inspect(self.db, SECRET)
        restored = vault.inspect(destination, SECRET)
        self.assertEqual(original[1:], restored[1:])
        self.assertNotEqual(original[0]["head"], restored[0]["head"])

    def test_rollback_on_write_verification_failure(self):
        store = vault._store
        def fail(*args):
            store(*args)
            raise OSError("simulated failure")
        with patch.object(vault, "_store", side_effect=fail), self.assertRaises(OSError):
            vault.record(self.db, SECRET, self.initial, **self.kw)
        self.assertEqual(vault.inspect(self.db, SECRET)[0]["head"], self.initial)
        with self.assertRaises(InvalidTag):
            vault.inspect(self.db, BACKUP)
        with sqlite3.connect(self.db) as db:
            db.execute("UPDATE vault SET payload = zeroblob(100)")
        db.close()
        with self.assertRaises(ValueError):
            vault.inspect(self.db, SECRET)

    def test_expiry_rotation_and_writer_exclusion(self):
        head, packet = vault.record(self.db, SECRET, self.initial, **self.kw)
        with patch.object(vault.time, "time", return_value=self.kw["expires"]), self.assertRaises(ValueError):
            vault.export_current(self.db, SECRET, head, 1, self.fail)
        def publish(data):
            self.assertEqual(data, packet)
            with contextlib.closing(sqlite3.connect(self.db, timeout=0)) as other:
                with self.assertRaises(sqlite3.OperationalError):
                    other.execute("BEGIN IMMEDIATE")
        vault.export_current(self.db, SECRET, head, 1, publish)
        updated = vault.change_phrase(self.db, SECRET, head, BACKUP)
        with self.assertRaises(InvalidTag):
            vault.inspect(self.db, SECRET)
        self.assertNotEqual(updated, head)
        vault.export_current(self.db, BACKUP, updated, 1, publish)

    def test_confirmation_and_export(self):
        def run(*args, confirm=""):
            output = io.StringIO()
            with patch.object(sys, "argv", ["game_authority", str(self.db), *args]), \
                 patch.object(sys.stdin, "isatty", return_value=True), \
                 patch.object(cli.protect_backup, "_prompt", return_value=SECRET), \
                 patch("builtins.input", return_value=confirm), \
                 contextlib.redirect_stdout(output), contextlib.redirect_stderr(output):
                try:
                    code = cli.main()
                except SystemExit as exc:
                    code = exc.code
            self.assertNotIn(SECRET, output.getvalue())
            return code
        args = ["issue", "--node", "0000001b", "--fingerprint", NODE["fingerprint"].hex(),
                "--rank", "rank.1", "--group", "unit.0", "--expires", str(self.kw["expires"]),
                "--head", self.initial]
        self.assertEqual(run(*args), 1)
        self.assertEqual(run(*args, confirm="issue"), 0)
        status, _, history = vault.inspect(self.db, SECRET)
        out = self.db.with_name("assignment.hzg")
        args = ["export", str(out), "--serial", "1", "--head", status["head"]]
        self.assertEqual(run(*args, confirm="export"), 0)
        self.assertEqual(out.read_bytes(), history[0][1])
        new, _ = vault.record(self.db, SECRET, status["head"], revoke=True, **NODE)
        args[1] = str(self.db.with_name("blocked.hzg"))
        args[-1] = new
        self.assertEqual(run(*args, confirm="export"), 1)
        self.assertFalse(Path(args[1]).exists())


if __name__ == "__main__":
    unittest.main()
