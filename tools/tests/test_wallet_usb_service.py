import struct
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

from tools.service_center import wallet_service


class WalletUsbService(unittest.TestCase):
    def test_signed_grant_layout(self):
        key = Ed25519PrivateKey.generate()
        packet = wallet_service.signed_grant(key, 0x1234, 42, 17)
        self.assertEqual(len(packet), 120)
        domain, nonce, recipient, amount, issuer, created, economy = struct.unpack(
            "<8s16sIQIQQ", packet[:56])
        self.assertEqual((domain, recipient, amount, economy), (b"HZWGRANT", 0x1234, 17, 42))
        self.assertTrue(any(nonce) and issuer and created)
        key.public_key().verify(packet[56:], packet[:56])

    def test_retry_reuses_same_signed_command_after_missing_ack(self):
        key = Ed25519PrivateKey.generate()
        with tempfile.TemporaryDirectory() as tmp, patch.object(wallet_service, "_open_usb_service_port"):
            with patch.object(wallet_service, "_exchange", side_effect=[b"00001234 000000000000002a 0 0", TimeoutError()]) as exchange:
                with self.assertRaises(TimeoutError):
                    wallet_service.grant("COM8", key, 17, tmp)
                command = exchange.call_args.args[2]
            self.assertEqual(len(list(Path(tmp).glob("*.grant"))), 1)
            with patch.object(wallet_service, "_exchange", side_effect=[b"00001234 000000000000002a 17 0", b"DUPLICATE"]) as exchange:
                self.assertEqual(wallet_service.grant("COM8", key, 17, tmp), 0x1234)
                self.assertEqual(exchange.call_args.args[2], command)
            self.assertEqual(list(Path(tmp).glob("*.grant")), [])


if __name__ == "__main__":
    unittest.main()
