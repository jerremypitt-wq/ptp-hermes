"""Match a Horizon CI firmware ZIP to its debug ELF ZIP without flashing."""
import argparse
import hashlib
import io
import json
from pathlib import PurePosixPath
from zipfile import BadZipFile, ZipFile


def member(archive, suffix, limit):
    matches = [item for item in archive.infolist()
               if not item.is_dir() and item.filename.endswith(suffix)]
    if len(matches) != 1 or matches[0].file_size > limit:
        raise ValueError(f"Expected one {suffix} file up to {limit} bytes")
    return matches[0]


def verify(firmware, debug, panel, version):
    with ZipFile(firmware) as outer:
        package = member(outer, ".zip", 16 << 20)
        payload = outer.read(package)
    image = application(io.BytesIO(payload), panel, version)
    with ZipFile(debug) as symbols:
        with symbols.open(member(symbols, ".elf", 256 << 20)) as stream:
            return check_symbols(image, stream)


def application(package, panel, version):
    with ZipFile(package) as inner:
        manifest = member(inner, "flash.json", 65536)
        meta = json.loads(inner.read(manifest))
        if not isinstance(meta, dict) or (meta.get("chip"), meta.get("panel"),
                                          meta.get("fw_version")) != ("esp32s3", panel, version):
            raise ValueError("Unexpected chip, panel or firmware version")
        app = member(inner, "firmware.bin", 16 << 20)
        if PurePosixPath(manifest.filename).with_name("firmware.bin") != PurePosixPath(app.filename):
            raise ValueError("Application outside package directory")
        image = inner.read(app)
    # ESP32-S3 image header + first segment header + esp_app_desc_t.
    if (len(image) < 208 or image[0] != 0xE9 or image[12:14] != b"\x09\x00"
            or image[32:36] != bytes.fromhex("3254cdab")):
        raise ValueError("Missing ESP32-S3 application descriptor")
    return image


def check_symbols(image, stream):
    magic = stream.read(4)
    if magic != b"\x7fELF":
        raise ValueError("Invalid ELF header")
    digest = hashlib.sha256(magic)
    for block in iter(lambda: stream.read(1 << 20), b""):
        digest.update(block)
    if digest.digest() != image[176:208]:
        raise ValueError("ELF SHA-256 mismatch")
    return digest.hexdigest()


def verify_local(package, elf, panel, version):
    """Verify the actual files before Actions wraps them in separate ZIPs."""
    image = application(package, panel, version)
    with open(elf, "rb") as stream:
        return check_symbols(image, stream)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware")
    parser.add_argument("debug")
    parser.add_argument("panel", choices=("35", "50"))
    parser.add_argument("version")
    try:
        print(verify(**vars(parser.parse_args())))
    except (ValueError, BadZipFile, OSError, RuntimeError) as error:
        parser.error(str(error))
