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


def _signed_operation(key, domain, owner, economy, value):
    issuer = int.from_bytes(hashlib.sha256(key.public_key().public_bytes_raw()).digest()[:4], "little")
    body = struct.pack("<8s16sIQIQQ", domain, uuid.uuid4().bytes, owner, value, issuer,
                       int(time.time()), economy)
    return body + key.sign(body)


def signed_grant(key, owner, economy, amount):
    if not 0 < amount < 1 << 63 or not owner or not economy:
        raise ValueError("Проверьте ПДА, экономику и целую положительную сумму")
    return _signed_operation(key, b"HZWGRANT", owner, economy, amount)


def _wallet_info(link):
    fields = _exchange(link, "WALLET_INFO").split()
    if len(fields) == 2 and fields[0] == b"STORAGE":
        raise ValueError(f"Хранилище кошелька недоступно, код устройства {fields[1].decode('ascii', 'replace')}")
    if len(fields) not in {4, 5, 6}:
        raise ValueError("Состояние кошелька ПДА недоступно")
    return (int(fields[0], 16), int(fields[1], 16), *(int(field) for field in fields[2:]))


def status(port):
    with _open_usb_service_port(port) as link:
        return _wallet_info(link)


def _send_durable(link, verb, key, packet, path):
    from os import fsync

    path.parent.mkdir(parents=True, exist_ok=True)
    try:
        with path.open("xb") as file:
            file.write(packet)
            file.flush()
            fsync(file.fileno())
    except FileExistsError:
        pending = path.read_bytes()
        if len(pending) != len(packet) or pending[24:36] != packet[24:36] or pending[48:56] != packet[48:56]:
            raise ValueError("Есть неподтверждённая операция для этого ПДА. Повторите исходные параметры")
        key.public_key().verify(pending[56:], pending[:56])
        packet = pending
    status = _exchange(link, verb, packet.hex().encode("ascii"))
    if status in {b"OK", b"DUPLICATE", b"INVALID", b"FULL", b"OVERFLOW", b"DENIED", b"PENDING"}:
        path.unlink()
    if status == b"PENDING":
        raise ValueError("Смена экономики недоступна, пока на ПДА есть незавершённые переводы")
    if status not in {b"OK", b"DUPLICATE"}:
        raise ValueError(f"ПДА отклонил операцию ({status.decode('ascii', 'replace')})")


def grant(port, key, amount, outbox):
    with _open_usb_service_port(port) as link:
        owner, economy, *_ = _wallet_info(link)
        packet = signed_grant(key, owner, economy, amount)
        path = Path(outbox) / f"{owner:08x}-{economy:016x}.grant"
        _send_durable(link, "WALLET_GRANT", key, packet, path)
        return owner


def begin_event(port, key, economy, carry, outbox):
    if not 1 < economy < 1 << 64:
        raise ValueError("Идентификатор новой экономики должен отличаться от исходного")
    with _open_usb_service_port(port) as link:
        owner, _, *_ = _wallet_info(link)
        packet = _signed_operation(key, b"HZWEVENT", owner, economy, int(carry))
        path = Path(outbox) / f"{owner:08x}-{economy:016x}.event"
        _send_durable(link, "WALLET_EVENT", key, packet, path)
        return owner


def export_history(port, destination):
    import csv

    with _open_usb_service_port(port) as link:
        before = _wallet_info(link)
        rows = []
        while True:
            fields = _exchange(link, "WALLET_HISTORY", str(len(rows)).encode("ascii")).split()
            if fields == [b"END"]:
                break
            if len(fields) != 6:
                raise ValueError("ПДА не подтвердил чтение истории")
            rows.append([field.decode("ascii") for field in fields])
        if _wallet_info(link) != before:
            raise ValueError("Кошелёк изменился во время выгрузки. Повторите экспорт")
    with Path(destination).open("w", encoding="utf-8-sig", newline="") as file:
        writer = csv.writer(file)
        writer.writerow(("ID", "Фаза", "Отправитель", "Получатель", "Сумма", "Экономика"))
        writer.writerows(rows)
    return before[:4], len(rows)
