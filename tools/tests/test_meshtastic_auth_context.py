"""Host regression for binding ViewController's text callback to its packet."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class MeshtasticAuthContextTests(unittest.TestCase):
    def test_wallet_uses_pki_decrypt_key_with_verified_identity(self):
        source = (ROOT / "src/horizon/HorizonView.cpp").read_text(encoding="utf-8")
        handler = source.split("bool HorizonView::handleTimeSync(", 1)[1].split(
            "bool HorizonView::queueWalletPacket", 1)[0]
        self.assertIn("p.pki_encrypted && p.public_key.size == 32 && nodeDB", handler)
        self.assertIn("isVerifiedSignerForKey(p.from, p.public_key.bytes)", handler)
        self.assertNotIn("p.xeddsa_signed", handler)

    def test_exact_packet_binding_and_fail_closed_cases(self):
        compiler = shutil.which("g++")
        if not compiler:
            self.skipTest("g++ required")
        source = r'''
#include "horizon/HzPendingTextAuth.h"
#include <cassert>
#include <cstdint>

int main()
{
    HzPendingTextAuth pending;
    const uint8_t payload[] = "GM:POID:example";
    uint8_t key[32];
    for (size_t i = 0; i < sizeof(key); ++i) key[i] = static_cast<uint8_t>(i + 1);

    pending.capture(0x1234, 0xFFFFFFFFu, 2, 1, 0xAABBCCDDu,
                    payload, true, key, sizeof(key));
    HzRxPacketAuth auth = pending.consume(0x1234, 0xFFFFFFFFu, 2,
                                          reinterpret_cast<const char *>(payload), false);
    assert(auth.signatureVerified);
    assert(auth.packetId == 0xAABBCCDDu);
    assert(auth.portnum == 1);
    assert(auth.senderPublicKeySize == 32);
    for (size_t i = 0; i < sizeof(key); ++i) assert(auth.senderPublicKey[i] == key[i]);

    // A mismatch consumes the pending context; it cannot leak to the next text.
    pending.capture(0x1234, 0xFFFFFFFFu, 2, 1, 7, payload, true, key, sizeof(key));
    auth = pending.consume(0x9999, 0xFFFFFFFFu, 2,
                           reinterpret_cast<const char *>(payload), false);
    assert(!auth.signatureVerified);
    auth = pending.consume(0x1234, 0xFFFFFFFFu, 2,
                           reinterpret_cast<const char *>(payload), false);
    assert(!auth.signatureVerified);

    pending.capture(0x1234, 0xFFFFFFFFu, 2, 1, 8, payload, true, key, sizeof(key));
    auth = pending.consume(0x1234, 0xFFFFFFFFu, 2,
                           reinterpret_cast<const char *>(payload) + 1, false);
    assert(!auth.signatureVerified);

    pending.capture(0x1234, 0xFFFFFFFFu, 2, 1, 9, payload, true, key, sizeof(key));
    auth = pending.consume(0x1234, 0xFFFFFFFFu, 2,
                           reinterpret_cast<const char *>(payload), true);
    assert(!auth.signatureVerified);

    pending.capture(0x1234, 0xFFFFFFFFu, 2, 1, 10, payload, false, key, sizeof(key));
    auth = pending.consume(0x1234, 0xFFFFFFFFu, 2,
                           reinterpret_cast<const char *>(payload), false);
    assert(!auth.signatureVerified);

    pending.capture(0x1234, 0xFFFFFFFFu, 2, 1, 11, payload, true, key, 31);
    auth = pending.consume(0x1234, 0xFFFFFFFFu, 2,
                           reinterpret_cast<const char *>(payload), false);
    assert(!auth.signatureVerified);
    return 0;
}
'''
        with tempfile.TemporaryDirectory(prefix="gm-auth-context-") as directory:
            tmp = Path(directory)
            cpp = tmp / "test.cpp"
            exe = tmp / "test"
            cpp.write_text(source, encoding="utf-8")
            result = subprocess.run(
                [compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                 "-I", ROOT / "src", cpp, "-o", exe],
                capture_output=True, text=True,
            )
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
