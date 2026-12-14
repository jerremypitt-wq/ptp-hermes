"""Opt-in protection of a local Horizon backup. Never access a device or replace a file."""
import argparse
import getpass
import os
from pathlib import Path
import struct
import sys
import warnings

from cryptography.exceptions import InvalidTag
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
from cryptography.hazmat.primitives.kdf.scrypt import Scrypt

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "flasher"))
from data_update import _save_backup

MAGIC = b"HZBK\x01"
HEADER = struct.Struct(">5sI16s12s")
TAG = 16
LIMIT = 16 * 1024 * 1024


def _cipher(secret, salt):
    if len(secret) < 16 or secret.isdecimal() or secret != secret.strip():
        raise ValueError("use an independent passphrase")
    kdf = Scrypt(salt=salt, length=32, n=2**17, r=8, p=1)
    return AESGCM(kdf.derive(secret.encode("utf-8")))


def _seal(data, secret):
    if not 0 < len(data) <= LIMIT or data.startswith(b"HZBK"):
        raise ValueError("unexpected input")
    salt, nonce = os.urandom(16), os.urandom(12)
    header = HEADER.pack(MAGIC, len(data), salt, nonce)
    return header + _cipher(secret, salt).encrypt(nonce, data, header)


def _open(blob, secret):
    if len(blob) < HEADER.size + TAG:
        raise ValueError("truncated")
    header = blob[:HEADER.size]
    magic, size, salt, nonce = HEADER.unpack(header)
    if magic != MAGIC or not 0 < size <= LIMIT or len(blob) != HEADER.size + size + TAG:
        raise ValueError("invalid format")
    return _cipher(secret, salt).decrypt(nonce, blob[HEADER.size:], header)


def _read(source):
    if not source.is_file() or source.is_symlink():
        raise ValueError("expected regular file")
    with source.open("rb") as stream:
        return stream.read(LIMIT + HEADER.size + TAG + 1)


def read_protected(source, secret):
    """Authenticate in memory. Reject raw files even when their extension is .hzb."""
    return _open(_read(source), secret)


def process(action, source, destination, secret, new_secret=None):
    if action not in ("seal", "check", "restore", "rekey") or (action == "check") != (destination is None):
        raise ValueError("invalid arguments")
    if destination is not None and os.path.lexists(destination):
        raise FileExistsError("destination exists")
    data = _read(source)
    plain = data if action == "seal" else _open(data, secret)
    if action == "check":
        return
    if action == "restore":
        if destination.suffix.lower() != ".bin":
            raise ValueError("expected new .bin")
        result = plain
    else:
        if destination.suffix.lower() != ".hzb":
            raise ValueError("expected new .hzb")
        if action == "rekey" and (not new_secret or secret == new_secret):
            raise ValueError("expected different secret")
        key = new_secret if action == "rekey" else secret
        result = _seal(plain, key)
        if _open(result, key) != plain:
            raise ValueError("round trip failed")
    _save_backup(destination, result)


def _prompt(confirm):
    if not sys.stdin.isatty():
        raise ValueError("interactive terminal required")
    with warnings.catch_warnings():
        warnings.simplefilter("error", getpass.GetPassWarning)
        phrase = getpass.getpass("Новая парольная фраза: " if confirm else "Парольная фраза: ")
        if confirm and phrase != getpass.getpass("Повторите фразу: "):
            raise ValueError("confirmation failed")
        return phrase


def main():
    parser = argparse.ArgumentParser(description="Локальная защита копии ПДА. Существующие файлы сохраняются.")
    parser.add_argument("action", choices=["seal", "check", "restore", "rekey"])
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path, nargs="?")
    args = parser.parse_args()
    if (args.action == "check") != (args.destination is None):
        parser.error("check принимает только исходный файл. Для остальных действий укажите также новый файл.")
    if args.action == "restore":
        print("Будет создана незашифрованная копия .bin в указанном каталоге.")
    try:
        phrase = _prompt(args.action == "seal")
        new = _prompt(True) if args.action == "rekey" else None
        process(args.action, args.source, args.destination, phrase, new)
    except FileExistsError:
        parser.exit(1, "Файл назначения уже существует. Выберите новое имя.\n")
    except (OSError, EOFError, ValueError, InvalidTag, getpass.GetPassWarning, MemoryError, KeyboardInterrupt):
        parser.exit(1, "Операция не подтверждена. Проверьте файл, доступ к диску и парольную фразу в терминале.\n")
    print("Проверка пройдена.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
