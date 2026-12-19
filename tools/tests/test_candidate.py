"""Verification keys exist only for this process. No production trust anchor."""
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "audit"))
import candidate as c


class Candidate(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        for key, name in c.FILES.items():
            (self.root/name).write_bytes(key.encode())
        self.hashes = {n: c.digest(self.root/n) for n in c.FILES.values()}
        self.version = "2.11.5"
        self.commit = "d"*40
        self.raw = c.manifest(self.version, self.commit, self.hashes)
        self.key = Ed25519PrivateKey.generate()
        self.public = self.key.public_key().public_bytes_raw()

    def test_signature_and_replay(self):
        sig = self.key.sign(self.raw)
        self.assertEqual(self.hashes, c.check_signature(self.raw, sig, self.public, self.version, self.commit))
        for version, sha in [("2.11.4", self.commit), (self.version, "e"*40)]:
            with self.assertRaises(ValueError):
                c.check_signature(self.raw, sig, self.public, version, sha)
        for raw, signature in [(self.raw[:-1], sig), (self.raw, sig[:-1]),
                               (self.raw, Ed25519PrivateKey.generate().sign(self.raw))]:
            with self.assertRaises(InvalidSignature):
                c.check_signature(raw, signature, self.public, self.version, self.commit)

    def test_signed_noncanonical_input(self):
        for raw in [self.raw+b" ", self.raw.replace(b"HorizonOS", b"Other"),
                    self.raw.replace(b'{"artifacts"', b'{"version":"0","artifacts"')]:
            with self.assertRaises(ValueError):
                c.check_signature(raw, self.key.sign(raw), self.public, self.version, self.commit)
        for wrong in [{}, dict(self.hashes, extra="a"*64), dict.fromkeys(self.hashes, "short")]:
            with self.assertRaises(ValueError):
                c.manifest(self.version, self.commit, wrong)

    def test_substitution_and_missing_file(self):
        paths = c.check_files(self.root, self.hashes)
        self.assertEqual(set(paths), set(c.FILES))
        paths["fw50"].write_bytes(paths["fw35"].read_bytes())
        with self.assertRaises(ValueError):
            c.check_files(self.root, self.hashes)
        paths["fw50"].unlink()
        with self.assertRaises(ValueError):
            c.check_files(self.root, self.hashes)

    def test_embedded_catalog(self):
        catalog = self.root / "catalog"
        catalog.mkdir()
        (catalog / "catalog.json").write_text('{"schemaVersion":1}', encoding="utf-8")
        (catalog / "fw.zip").write_bytes(b"firmware")
        contents = {"firmware_catalog\u005ccatalog.json": b'{"schemaVersion":1}',
                    "firmware_catalog/fw.zip": b"firmware"}
        with patch("PyInstaller.archive.readers.CArchiveReader") as factory:
            reader = factory.return_value
            reader.toc = contents
            reader.extract.side_effect = contents.__getitem__
            c.read_catalog("exe", catalog)
            contents["firmware_catalog/fw.zip"] = b"changed"
            with self.assertRaisesRegex(ValueError, "firmware"):
                c.read_catalog("exe", catalog)
            del contents["firmware_catalog/fw.zip"]
            with self.assertRaisesRegex(ValueError, "members"):
                c.read_catalog("exe", catalog)

    def test_unsigned_not_accepted(self):
        path = self.root/"manifest"
        path.write_bytes(self.raw)
        with patch.object(sys, "argv", ["candidate", "verify", str(self.root), self.version,
                                       self.commit, str(path)]), patch("sys.stderr"), \
                patch.object(c, "inspect") as inspect, self.assertRaises(SystemExit) as failure:
            c.main()
        self.assertNotEqual(failure.exception.code, 0)
        inspect.assert_not_called()


if __name__ == "__main__":
    unittest.main()
