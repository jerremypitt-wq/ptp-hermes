"""Offline outgoing-DM regression with pinned upstream code and host doubles.

Compiles the real Horizon adapter, exact pinned device-ui send bodies and exact
pinned Router encode bodies against the pinned nanopb schema. NodeDB, crypto,
channels, lock and transport are fakes. This cannot prove encryption, identity,
incoming-message protection, delivery, external UART firmware or hardware.
Set HORIZON_PKI_SANITIZE=1 for ASan/UBSan on a supported Linux host.
"""
from pathlib import Path
import gzip
import hashlib
import itertools
import os
import shutil
import subprocess
import tarfile
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
FIX = ROOT / "tools/tests/fixtures/meshtastic_pki"
RADIO_STUBS = ROOT / "tools/tests/fixtures/radio_boundary"
PROTO_ARCHIVE = ROOT / "tools/tests/fixtures/overlay/proto_test_sources.tar.gz"
PINS = {
    "Router.cpp.gz": ("d3b4178cdb1ef81a130d70bbe702e857f7ffddae592e551cc907f580ab165620",
                      "8e6a88d06f44cad26f1e8d7cd402939ccacb9b4c"),
    "ViewController-upstream.cpp.gz": ("bbfb41161aa4db54f16f035ddd3d2373cba8febe56b963cf8a37fe7951336c58",
                                       "f77bb709cd83449467520d14344308c63690b624"),
    "ViewController-fork.cpp.gz": ("b56b241a2dda6bace7ba371c5f4a5c74af336c27275f74e25911c873d70e4c20",
                                   "9ec70c8aedbf23e5ef8accb4246bd4cbcac82c77"),
}
SANITIZE = os.environ.get("HORIZON_PKI_SANITIZE") == "1"


def function(source, signature):
    # Fixtures are complete SHA-validated sources. End-of-function braces in
    # these pinned files start at column zero; never silently use a fallback.
    if source.count(signature) != 1:
        raise AssertionError(f"Expected one signature: {signature}")
    start = source.index(signature)
    return source[start:source.index("\n}\n", start) + 3]


def checked_sources():
    files = {}
    for name, (digest, _pin) in PINS.items():
        data = gzip.decompress((FIX / name).read_bytes()).replace(b"\r\n", b"\n")
        if hashlib.sha256(data).hexdigest() != digest:
            raise AssertionError(f"Fixture hash changed: {name}")
        files[name] = data.decode("utf-8")
    return files


def compile_run(command):
    result = subprocess.run(list(map(str, command)), cwd=ROOT, capture_output=True, text=True)
    if result.returncode:
        raise AssertionError(f"Command failed: {' '.join(map(str, command))}\n{result.stdout}{result.stderr}")


class MeshtasticPkiPath(unittest.TestCase):
    def test_fixtures_match_project_pins(self):
        checked_sources()
        self.assertIn(PINS["Router.cpp.gz"][1], (ROOT / ".github/workflows/horizon-firmware-build.yml").read_text())
        self.assertIn(PINS["ViewController-upstream.cpp.gz"][1], (ROOT / "fw/overlay.py").read_text())
        self.assertIn(PINS["ViewController-fork.cpp.gz"][1], (ROOT / "platformio.ini").read_text())
        self.assertEqual(hashlib.sha256(PROTO_ARCHIVE.read_bytes()).hexdigest(),
                         "c4522ebc9ab0ad07f568f6fb613c328eee4c183d32bf68d6bd47b9f2b8a58dbc")

    def test_explicit_pki_path_and_no_channel_downgrade(self):
        cxx, cc = shutil.which("g++"), shutil.which("gcc")
        if not cxx or not cc:
            self.skipTest("g++ and gcc required")
        files = checked_sources()
        router = files["Router.cpp.gz"]
        template = (FIX / "pki_path_harness.cpp").read_text(encoding="utf-8")
        replacements = {
            "// @PINNED_SIGNED_DATA_FITS@": function(router, "static bool signedDataFits("),
            "// @PINNED_WOULD_ENCRYPT@": function(router, "bool wouldEncryptWithPKC("),
            "// @PINNED_ACK_FALLBACK@": function(router, "static bool ackNeedsPkcFallback("),
            "// @PINNED_PERHAPS_ENCODE@": function(router, "meshtastic_Routing_Error perhapsEncode("),
        }
        for marker, body in replacements.items():
            self.assertEqual(template.count(marker), 1)
            template = template.replace(marker, body)
        with tempfile.TemporaryDirectory(prefix="gm-meshtastic-pki-") as directory:
            tmp = Path(directory)
            # Unpack only ordinary files from our SHA-checked pinned fixture.
            self.assertEqual(hashlib.sha256(PROTO_ARCHIVE.read_bytes()).hexdigest(),
                             "c4522ebc9ab0ad07f568f6fb613c328eee4c183d32bf68d6bd47b9f2b8a58dbc")
            with tarfile.open(PROTO_ARCHIVE, "r:gz") as archive:
                for member in archive.getmembers():
                    if member.isfile() and member.name.split("/")[0] in ("nanopb", "meshtastic"):
                        parts = Path(member.name).parts
                        self.assertEqual(len(parts), 2)
                        dest = tmp / parts[0] / parts[1]
                        dest.parent.mkdir(parents=True, exist_ok=True)
                        dest.write_bytes(archive.extractfile(member).read())
            cflags = ["-O1", "-ffunction-sections", "-fdata-sections"]
            if SANITIZE:
                cflags += ["-g", "-fno-pie", "-fno-omit-frame-pointer", "-fsanitize=address,undefined"]
            objects = []
            for name in ("pb_common", "pb_encode"):
                obj = tmp / (name + ".o")
                compile_run([cc, "-std=c11", *cflags, "-I", tmp / "nanopb", "-c",
                             tmp / "nanopb" / (name + ".c"), "-o", obj])
                objects.append(obj)
            # Compile the exact generated Data binding rather than every
            # generated descriptor; ASan retains otherwise-unused global
            # descriptors and would demand all unrelated protobuf modules.
            binding = "PB_BIND(meshtastic_Data, meshtastic_Data, 2)"
            generated = (tmp / "meshtastic/mesh.pb.cpp").read_text(encoding="utf-8")
            self.assertEqual(generated.count(binding), 1)
            data_source = tmp / "data_binding.cpp"
            data_source.write_text('#include "meshtastic/mesh.pb.h"\n' + binding + '\n', encoding="utf-8")
            meshobj = tmp / "data_binding.o"
            compile_run([cxx, "-std=c++17", *cflags, "-I", tmp, "-I", tmp / "nanopb", "-c",
                         data_source, "-o", meshobj])
            objects.append(meshobj)
            view_bodies = []
            for name in ("ViewController-upstream.cpp.gz", "ViewController-fork.cpp.gz"):
                view = files[name]
                body = (function(view, "void ViewController::sendTextMessage(") + "\n" +
                        function(view, "bool ViewController::send(uint32_t to, uint8_t ch,"))
                view_bodies.append(body)
                source = tmp / (name + ".cpp")
                source.write_text(template.replace("// @PINNED_VIEWCONTROLLER_SEND@", body), encoding="utf-8")
                for exclude_pki, exclude_xeddsa in itertools.product((0, 1), repeat=2):
                    with self.subTest(view=name, exclude_pki=exclude_pki, exclude_xeddsa=exclude_xeddsa):
                        binary = tmp / (name + f"-{exclude_pki}-{exclude_xeddsa}")
                        flags = ["-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror",
                                 "-Wno-missing-field-initializers", "-Wno-unused-parameter", "-Wno-sign-compare",
                                 "-Wno-unused-function", *cflags, "-DARDUINO_ARCH_ESP32", "-DHORIZON_PANEL_35",
                                 f"-DMESHTASTIC_EXCLUDE_PKI={exclude_pki}",
                                 f"-DMESHTASTIC_EXCLUDE_XEDDSA={exclude_xeddsa}"]
                        if SANITIZE:
                            flags.append("-no-pie")
                        compile_run([cxx, *flags, "-I", FIX, "-I", tmp, "-I", tmp / "nanopb",
                                     "-I", RADIO_STUBS, "-I", ROOT / "src", source,
                                     ROOT / "src/horizon/HorizonMeshtasticRadio.cpp", *objects,
                                     "-Wl,--gc-sections", "-o", binary])
                        compile_run([binary])
            self.assertEqual(view_bodies[0], view_bodies[1], "Pinned device-ui send bodies diverged")


if __name__ == "__main__":
    unittest.main()
