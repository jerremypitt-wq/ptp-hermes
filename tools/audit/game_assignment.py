"""Offline inspection of one HZG1 file. Does not install grants or change the replay floor."""
import argparse
import json
from pathlib import Path
import re
import sys
import time

from cryptography.hazmat.primitives.asymmetric import ec

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from service_center.game_grant import verify_packet  # noqa: E402


def read_bounded(path, limit):
    if path.is_symlink() or not path.is_file():
        raise ValueError("Ожидается обычный файл")
    with path.open("rb") as stream:
        raw = stream.read(limit + 1)
    if not raw or len(raw) > limit:
        raise ValueError("Неверный размер файла")
    return raw


def hex_field(value, size):
    if not re.fullmatch(r"[a-fA-F0-9]{%d}" % (2 * size), value):
        raise ValueError("Неверный размер шестнадцатеричного поля")
    return bytes.fromhex(value)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("packet", type=Path)
    parser.add_argument("--public-key", required=True, type=Path)
    parser.add_argument("--game", required=True)
    parser.add_argument("--node", required=True)
    parser.add_argument("--fingerprint", required=True)
    parser.add_argument("--last-serial", type=int, required=True)
    args = parser.parse_args()
    try:
        raw = read_bounded(args.public_key, 65)
        if len(raw) != 65 or raw[0] != 4:
            raise ValueError("Нужен открытый ключ P-256 в несжатом виде")
        key = ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), raw)
        record = verify_packet(read_bounded(args.packet, 306), key, game=hex_field(args.game, 16),
                               node=int.from_bytes(hex_field(args.node, 4), "big"),
                               fingerprint=hex_field(args.fingerprint, 32),
                               last_serial=args.last_serial, now=int(time.time()))
    except (ValueError, OSError, OverflowError):
        parser.exit(1, "Назначение или отзыв не прошли проверку. Состояние ПДА не менялось.\n")
    print(json.dumps({"kind": "revocation" if record.revoke else "assignment",
                      "serial": record.serial, "expires": record.expires,
                      "permissions": record.permissions, "installed": False}))


if __name__ == "__main__":
    main()
