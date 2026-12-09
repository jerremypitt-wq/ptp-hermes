"""Organizer key custody and idempotent wallet credits over native USB."""
import hashlib
from pathlib import Path
import struct
import time
import uuid

from .device_service import _open_usb_service_port


def _exchange(link, verb, argument=b""):
    prefix = b"HZSC/1 " + verb.encode("ascii") + b" "
    link.reset_input_buffer()
    link.write(prefix.rstrip() + (b" " + argument if argument else b"") + b"\n")
    link.flush()
    deadline = time.monotonic() + 10
    while time.monotonic() < deadline:
        reply = link.readline().strip()
        if reply.startswith(prefix):
            return reply[len(prefix):]
    raise TimeoutError("ПДА не подтвердил USB-команду")


def organizer_key(path, password, create=False):
    from cryptography.hazmat.primitives import serialization
    from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

    path = Path(path)
    if create:
        if len(password) < 8:
            raise ValueError("Для файла ключа задайте пароль длиной от 8 символов")
        key = Ed25519PrivateKey.generate()
        payload = key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                    serialization.BestAvailableEncryption(password.encode("utf-8")))
        with path.open("xb") as file:
            file.write(payload)
        return key
    key = serialization.load_pem_private_key(path.read_bytes(), password.encode("utf-8"))
    if not isinstance(key, Ed25519PrivateKey):
        raise ValueError("Требуется ключ организатора Ed25519")
    return key


def provision(port, key, pin):
    if not pin.isascii() or not pin.isdecimal() or not 4 <= len(pin) <= 8 or pin == "0000":
        raise ValueError("Установите и введите мастерский PIN ПДА")
    with _open_usb_service_port(port) as link:
        status = _exchange(link, "WALLET_KEY", pin.encode("ascii") + b" " + key.public_key().public_bytes_raw().hex().encode())
    if status != b"OK":
        raise ValueError(f"ПДА отклонил регистрацию ключа ({status.decode('ascii', 'replace')})")


def signed_grant(key, owner, economy, amount):
    if not 0 < amount < 1 << 63 or not owner or not economy:
        raise ValueError("Проверьте ПДА, экономику и целую положительную сумму")
    issuer = int.from_bytes(hashlib.sha256(key.public_key().public_bytes_raw()).digest()[:4], "little")
    body = struct.pack("<8s16sIQIQQ", b"HZWGRANT", uuid.uuid4().bytes, owner, amount, issuer,
                       int(time.time()), economy)
    return body + key.sign(body)


def grant(port, key, amount, outbox):
    from os import fsync

    with _open_usb_service_port(port) as link:
        fields = _exchange(link, "WALLET_INFO").split()
        if len(fields) != 4:
            raise ValueError("Состояние кошелька ПДА недоступно")
        owner, economy = int(fields[0], 16), int(fields[1], 16)
        outbox = Path(outbox)
        outbox.mkdir(parents=True, exist_ok=True)
        path = outbox / f"{owner:08x}-{economy:016x}.grant"
        packet = signed_grant(key, owner, economy, amount)
        try:
            with path.open("xb") as file:
                file.write(packet)
                file.flush()
                fsync(file.fileno())
        except FileExistsError:
            packet = path.read_bytes()
            if len(packet) != 120 or struct.unpack_from("<Q", packet, 28)[0] != amount:
                raise ValueError("Есть неподтверждённое начисление для этого ПДА. Повторите исходную сумму")
            key.public_key().verify(packet[56:], packet[:56])
        status = _exchange(link, "WALLET_GRANT", packet.hex().encode("ascii"))
        if status in {b"OK", b"DUPLICATE", b"INVALID", b"FULL", b"OVERFLOW", b"DENIED"}:
            path.unlink()
        if status not in {b"OK", b"DUPLICATE"}:
            raise ValueError(f"ПДА отклонил начисление ({status.decode('ascii', 'replace')})")
        return owner
