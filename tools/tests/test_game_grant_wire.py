"""Canonical grant parser and P-256 test vector regression."""
from pathlib import Path
import base64
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

WIRE_HEX = (
    "485a474101000102030405060708090a0b0c0d0e0f"
    "698bea63dc44a344663ff1429aea10842df27b6b991ef25866b2c6c02cdcc5be"
    "12345678"
    "ae216c2ef5247a3782c135efa279a3e4cdc61094270f5d2be58c6204b7a612c9"
    "000000076553f100713fb3000672616e6b2e330e67726f75702e6865726d65732e31"
    "020103"
    "fb5dcb850434870f428b339239d28d0c7712b625f5158be08868923cf38627fd"
    "7974c20c234e817443d12212c3142db4bfb49374756bc4e00bcd7a9b4bd1d986"
)
PUBLIC_KEY = bytes.fromhex(
    "046b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296"
    "4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5"
)


def der_integer(value):
    value = value.lstrip(b"\0") or b"\0"
    if value[0] & 0x80:
        value = b"\0" + value
    return b"\x02" + bytes([len(value)]) + value


def raw_signature_to_der(raw):
    body = der_integer(raw[:32]) + der_integer(raw[32:])
    return b"\x30" + bytes([len(body)]) + body


class GameGrantWireTests(unittest.TestCase):
    def test_native_parser_strictness_and_policy(self):
        compiler = shutil.which("g++")
        if not compiler:
            self.skipTest("g++ required")
        source = r'''
#include "germes/HzGameGrant.h"
#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>

static bool acceptSignature(void *, const uint8_t *, const uint8_t *, size_t, const uint8_t *)
{
    return true;
}
static bool expectedKeyId(const uint8_t *, uint8_t out[32])
{
    const uint8_t expected[32] = { ISSUER_ID_BYTES };
    std::memcpy(out, expected, sizeof(expected));
    return true;
}

int main()
{
    const uint8_t wire[] = { WIRE_BYTES };
    HzGameGrant::Grant grant;
    HzGameGrant::Error error{};
    assert(HzGameGrant::decode(wire, sizeof(wire), grant, &error));
    assert(error == HzGameGrant::Error::None);
    assert(grant.subjectNodeId == 0x12345678u);
    assert(grant.serial == 7);
    assert(grant.issuedAt == 1700000000u);
    assert(grant.expiresAt == 1900000000u);
    assert(std::strcmp(grant.rankId, "rank.3") == 0);
    assert(std::strcmp(grant.groupId, "group.hermes.1") == 0);
    assert(grant.capabilityCount == 2 && grant.capabilities[0] == 1 && grant.capabilities[1] == 3);
    const uint8_t game[16] = {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
    const uint8_t fingerprint[32] = { FINGERPRINT_BYTES };
    const uint8_t publicKey[65] = { PUBLIC_KEY_BYTES };
    assert(HzGameGrant::verify(grant, publicKey, game, 0x12345678u, fingerprint,
                               1800000000u, acceptSignature, expectedKeyId, nullptr, &error));
    assert(!HzGameGrant::verify(grant, publicKey, game, 0x12345679u, fingerprint,
                                1800000000u, acceptSignature, expectedKeyId, nullptr, &error));
    assert(error == HzGameGrant::Error::WrongSubject);
    const uint8_t otherGame[16] = {1,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
    assert(!HzGameGrant::verify(grant, publicKey, otherGame, 0x12345678u, fingerprint,
                                1800000000u, acceptSignature, expectedKeyId, nullptr, &error));
    assert(error == HzGameGrant::Error::WrongGame);
    assert(!HzGameGrant::verify(grant, publicKey, game, 0x12345678u, fingerprint,
                                1900000000u, acceptSignature, expectedKeyId, nullptr, &error));
    assert(error == HzGameGrant::Error::Expired);
    assert(!HzGameGrant::verify(grant, publicKey, game, 0x12345678u, fingerprint,
                                1600000000u, acceptSignature, expectedKeyId, nullptr, &error));
    assert(error == HzGameGrant::Error::NotYetValid);
    assert(!HzGameGrant::verify(grant, publicKey, game, 0x12345678u, fingerprint,
                                1800000000u, acceptSignature, nullptr, nullptr, &error));
    assert(error == HzGameGrant::Error::InvalidArgument);

    auto rejects = [&](std::vector<uint8_t> bytes, HzGameGrant::Error expected) {
        HzGameGrant::Grant parsed;
        HzGameGrant::Error actual{};
        assert(!HzGameGrant::decode(bytes.data(), bytes.size(), parsed, &actual));
        assert(actual == expected);
    };
    std::vector<uint8_t> bad(wire, wire + sizeof(wire));
    bad[0] = 'X'; rejects(bad, HzGameGrant::Error::BadMagic);
    bad.assign(wire, wire + sizeof(wire)); bad[4] = 2;
    rejects(bad, HzGameGrant::Error::UnsupportedVersion);
    bad.assign(wire, wire + sizeof(wire)); bad[bad.size()-65] = 4;
    rejects(bad, HzGameGrant::Error::UnknownCapability);
    bad.assign(wire, wire + sizeof(wire)); bad[bad.size()-64-1] = 3;
    rejects(bad, HzGameGrant::Error::NonCanonical);
    bad.assign(wire, wire + sizeof(wire)); bad.pop_back();
    rejects(bad, HzGameGrant::Error::Truncated);
    bad.assign(wire, wire + sizeof(wire)); bad.insert(bad.end(), 30, 0);
    rejects(bad, HzGameGrant::Error::TooLarge);
    return 0;
}
'''
        wire = bytes.fromhex(WIRE_HEX)
        fingerprint = bytes.fromhex("ae216c2ef5247a3782c135efa279a3e4cdc61094270f5d2be58c6204b7a612c9")
        issuer_id = bytes.fromhex("698bea63dc44a344663ff1429aea10842df27b6b991ef25866b2c6c02cdcc5be")
        source = source.replace("WIRE_BYTES", ",".join(f"0x{x:02x}" for x in wire))
        source = source.replace("FINGERPRINT_BYTES", ",".join(f"0x{x:02x}" for x in fingerprint))
        source = source.replace("ISSUER_ID_BYTES", ",".join(f"0x{x:02x}" for x in issuer_id))
        source = source.replace("PUBLIC_KEY_BYTES", ",".join(f"0x{x:02x}" for x in PUBLIC_KEY))
        with tempfile.TemporaryDirectory(prefix="hz-game-grant-") as directory:
            tmp = Path(directory)
            cpp, exe = tmp / "test.cpp", tmp / "test"
            cpp.write_text(source, encoding="utf-8")
            built = subprocess.run(
                [compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                 "-I", ROOT / "src", cpp, ROOT / "src/germes/HzGameGrant.cpp", "-o", exe],
                capture_output=True, text=True,
            )
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)

    def test_real_ecdsa_p256_signature_with_openssl(self):
        openssl = shutil.which("openssl")
        if not openssl:
            self.skipTest("openssl required")
        wire = bytes.fromhex(WIRE_HEX)
        signed, raw_sig = wire[:-64], wire[-64:]
        spki = bytes.fromhex("3059301306072a8648ce3d020106082a8648ce3d030107034200") + PUBLIC_KEY
        pem = b"-----BEGIN PUBLIC KEY-----\n" + base64.encodebytes(spki) + b"-----END PUBLIC KEY-----\n"
        with tempfile.TemporaryDirectory(prefix="hz-game-grant-ecdsa-") as directory:
            tmp = Path(directory)
            (tmp / "pub.pem").write_bytes(pem)
            (tmp / "signed.bin").write_bytes(signed)
            (tmp / "sig.der").write_bytes(raw_signature_to_der(raw_sig))
            result = subprocess.run(
                [openssl, "dgst", "-sha256", "-verify", tmp / "pub.pem",
                 "-signature", tmp / "sig.der", tmp / "signed.bin"],
                capture_output=True, text=True,
            )
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("Verified OK", result.stdout)

    def test_known_vector_uses_low_s(self):
        wire = bytes.fromhex(WIRE_HEX)
        signature = wire[-64:]
        order = int("FFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551", 16)
        self.assertLessEqual(int.from_bytes(signature[32:], "big"), order // 2)


if __name__ == "__main__":
    unittest.main()
