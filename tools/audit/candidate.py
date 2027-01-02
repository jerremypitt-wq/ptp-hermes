"""Offline inspection of a trusted CI download or verification of a signed candidate."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys
import tempfile
from zipfile import ZipFile, BadZipFile

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "build"), str(ROOT / "flasher")]
from verify_debug_pair import verify, member
from build_service_center_release import stage_release_catalog

PANELS = ("35", "50")
FILES = {"windows": "Horizon-Service-Center-Windows.zip"}
for panel in PANELS:
    FILES["fw"+panel] = f"HorizonOS-firmware-{panel}-CI-UNTESTED.zip"
    FILES["elf"+panel] = f"HorizonOS-debug-ELF-{panel}.zip"


def digest(path):
    if path.is_symlink() or not path.is_file() or not 0 < path.stat().st_size <= 256 << 20:
        raise ValueError("Invalid archive file")
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def manifest(version, commit, hashes):
    if not re.fullmatch(r"[0-9]{1,3}(?:\.[0-9]{1,3}){2}", version) or not re.fullmatch(r"[a-f0-9]{40}", commit):
        raise ValueError("Expected firmware version and full commit SHA")
    if not isinstance(hashes, dict) or set(hashes) != set(FILES.values()) or not all(isinstance(h, str) and re.fullmatch(r"[0-9a-f]{64}", h)
                                                     for h in hashes.values()):
        raise ValueError("Expected the five GitHub artifact SHA-256 digests")
    obj = dict(format="HorizonOS-CI-v1", repository="jerremypitt-wq/ptp-hermes",
               version=version, commit=commit, artifacts=hashes)
    return (json.dumps(obj, sort_keys=True, separators=(",", ":")) + "\n").encode("ascii")


def check_signature(raw, signature, public_key, version, commit):
    # The key, firmware version and intended commit must come from outside the bundle.
    Ed25519PublicKey.from_public_bytes(public_key).verify(signature, raw)
    obj = json.loads(raw)
    if not isinstance(obj, dict) or not isinstance(obj.get("artifacts"), dict):
        raise ValueError("Invalid manifest")
    if raw != manifest(version, commit, obj["artifacts"]):
        raise ValueError("Unexpected version, commit, format or noncanonical manifest")
    return obj["artifacts"]


def check_files(root, expected):
    paths = {role: root / name for role, name in FILES.items()}
    for path in paths.values():
        if digest(path) != expected[path.name]:
            raise ValueError("Digest mismatch: " + path.name)
    return paths


def read_catalog(exe, catalog):
    from PyInstaller.archive.readers import CArchiveReader
    reader = CArchiveReader(str(exe))
    embedded = {}
    for key in reader.toc:
        path = key.replace(chr(92), "/")
        if not path.startswith("firmware_catalog/"):
            continue
        name = path.split("/", 1)[1]
        if "/" in name or name in embedded:
            raise ValueError("Unexpected embedded catalog layout")
        embedded[name] = key
    expected = {p.name for p in catalog.iterdir()}
    if set(embedded) != expected:
        raise ValueError("Unexpected catalog members")
    for name, key in embedded.items():
        local = (catalog/name).read_bytes()
        body = reader.extract(key)
        if name == "catalog.json":
            if json.loads(local) != json.loads(body):
                raise ValueError("Embedded catalog mismatch")
        elif local != body:
            raise ValueError("Embedded firmware mismatch")


def check_frozen_catalog(exe, packages):
    """Compare the frozen GUI to fresh downloads from both firmware jobs."""
    with tempfile.TemporaryDirectory() as tmp:
        catalog = Path(tmp) / "expected"
        stage_release_catalog(packages, catalog)
        read_catalog(exe, catalog)
    print("Both embedded firmware packages match the build downloads")


def inspect(paths, version):
    result = {}
    with tempfile.TemporaryDirectory() as tmp:
        base = Path(tmp)
        packages = base / "packages"
        packages.mkdir()
        for panel in PANELS:
            firmware, debug = paths["fw"+panel], paths["elf"+panel]
            result["elf"+panel] = verify(firmware, debug, panel, version)
            with ZipFile(firmware) as bundle, ZipFile(debug) as symbols:
                package = member(bundle, ".zip", 16 << 20)
                output = packages / f"horizon-{version}-{panel}in.zip"
                if package.filename != output.name:
                    raise ValueError("Unexpected package name")
                output.write_bytes(bundle.read(package))
                audit = json.loads(bundle.read(member(bundle, f"horizon-audit-{panel}.json", 65536)))
                elf = member(symbols, ".elf", 256 << 20)
                with ZipFile(output) as inner:
                    image = member(inner, "/firmware.bin", 16 << 20)
                if (audit.get("excluded_module_constructors_found") != [] or audit.get("elf_bytes") != elf.file_size
                        or audit.get("elf_file") != elf.filename or audit.get("app_bin_bytes") != image.file_size):
                    raise ValueError("Inconsistent firmware audit")
        catalog = base / "catalog"
        stage_release_catalog(packages, catalog)
        with ZipFile(paths["windows"]) as windows:
            for name in ("HorizonServiceCenter.exe", "HorizonServiceCenter-CLI.exe"):
                item = member(windows, name, 128 << 20)
                body = windows.read(item)
                if item.filename != "dist/"+name or not body.startswith(b"MZ"):
                    raise ValueError("Invalid desktop package")
                result[name] = hashlib.sha256(body).hexdigest()
                if name == "HorizonServiceCenter.exe":
                    exe = base/name
                    exe.write_bytes(body)
                    read_catalog(exe, catalog)
    return result


def bounded(path, limit):
    with path.open("rb") as stream:
        data = stream.read(limit+1)
    if len(data) > limit:
        raise ValueError("Oversized metadata")
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["inspect", "verify"])
    parser.add_argument("directory", type=Path)
    parser.add_argument("version")
    parser.add_argument("commit")
    parser.add_argument("manifest", type=Path)
    parser.add_argument("--digests", type=Path)
    parser.add_argument("--signature", type=Path)
    parser.add_argument("--trusted-key", type=Path)
    args = parser.parse_args()
    try:
        if args.mode == "inspect":
            if not args.digests or args.signature or args.trusted_key:
                parser.error("inspect requires --digests only")
            expected = json.loads(bounded(args.digests, 4096))
            data = manifest(args.version, args.commit, expected)
        else:
            if not args.signature or not args.trusted_key or args.digests:
                parser.error("verify requires --signature and --trusted-key")
            expected = check_signature(bounded(args.manifest, 4096), bounded(args.signature, 64),
                                       bounded(args.trusted_key, 32), args.version, args.commit)
        result = inspect(check_files(args.directory, expected), args.version)
        check_files(args.directory, expected)
        if args.mode == "inspect":
            with args.manifest.open("xb") as out:
                out.write(data)
        print(json.dumps(dict(signature_verified=args.mode == "verify", sha256=result), indent=2))
    except InvalidSignature:
        parser.exit(1, "Invalid candidate signature\n")
    except (OSError, ValueError, BadZipFile, KeyError, TypeError, AttributeError) as error:
        parser.exit(1, f"Candidate rejected ({type(error).__name__})\n")


if __name__ == "__main__":
    main()
