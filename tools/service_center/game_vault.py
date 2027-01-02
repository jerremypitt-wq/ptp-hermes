"""One local HZG1 authority. No automatic provisioning, radio, or plaintext key files."""
from contextlib import contextmanager
import hashlib
import os
from pathlib import Path
import sqlite3
import struct
import time

from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
from cryptography.hazmat.primitives.kdf.scrypt import Scrypt

from .game_grant import Assignment, public_bytes, verify_packet

HEADER = struct.Struct(">5s16s12s")
LIMIT = 4 << 20
MAGIC = b"HZGV\x01"


def _cipher(secret, salt):
    if len(secret) < 16 or secret.isdecimal() or secret != secret.strip():
        raise ValueError("Нужна отдельная парольная фраза длиной от 16 символов")
    key = Scrypt(salt=salt, length=32, n=2**17, r=8, p=1).derive(secret.encode("utf-8"))
    return AESGCM(key)


def _seal(data, secret, magic=MAGIC):
    if len(data) + HEADER.size + 16 > LIMIT:
        raise ValueError("Достигнут предел журнала")
    salt, nonce = os.urandom(16), os.urandom(12)
    header = HEADER.pack(magic, salt, nonce)
    return header + _cipher(secret, salt).encrypt(nonce, data, header)


def _open(blob, secret, expected_magic=MAGIC):
    if not HEADER.size + 16 + 48 <= len(blob) <= LIMIT:
        raise ValueError("Повреждён контейнер")
    magic, salt, nonce = HEADER.unpack_from(blob)
    if magic != expected_magic:
        raise ValueError("Неизвестный формат")
    return _cipher(secret, salt).decrypt(nonce, blob[HEADER.size:], blob[:HEADER.size])


def _decode(data):
    game = data[:16]
    if len(data) < 48 or not any(game):
        raise ValueError("Неверная игра")
    key = ec.derive_private_key(int.from_bytes(data[16:48], "big"), ec.SECP256R1())
    public = key.public_key()
    history = []
    position = 48
    last_time = 0
    while position < len(data):
        size = int.from_bytes(data[position:position+2], "big")
        position += 2
        packet = data[position:position+size]
        if len(packet) != size or not 180 <= size <= 306:
            raise ValueError("Неполная запись HZG1")
        # Validate historical records at issuance, including expired and revoked ones.
        issued = int.from_bytes(packet[97:105], "big")
        record = verify_packet(packet, public, game=game, node=int.from_bytes(packet[53:57], "big"),
                               fingerprint=packet[57:89], last_serial=len(history), now=issued)
        if record.serial != len(history) + 1 or issued < last_time:
            raise ValueError("Нарушена последовательность журнала")
        history.append((record, packet))
        last_time = issued
        position += size
    return game, key, history


@contextmanager
def _transaction(path, write):
    path = Path(path)
    if path.is_symlink() or not path.is_file():
        raise ValueError("Ожидается локальная база")
    uri = path.resolve().as_uri() + ("?mode=rw" if write else "?mode=ro")
    db = sqlite3.connect(uri, uri=True, timeout=5, isolation_level=None)
    try:
        db.execute("PRAGMA trusted_schema=OFF")
        db.setlimit(sqlite3.SQLITE_LIMIT_LENGTH, LIMIT + 4096)
        db.execute("PRAGMA synchronous=FULL")
        db.execute("BEGIN IMMEDIATE" if write else "BEGIN")
        yield db
        db.commit()
    finally:
        db.close()  # Closing an uncommitted transaction rolls it back.


def _read(db):
    rows = db.execute("SELECT id, payload FROM vault LIMIT 2").fetchall()
    if len(rows) != 1 or rows[0][0] != 1 or type(rows[0][1]) is not bytes:
        raise ValueError("Неверное состояние базы")
    return rows[0][1]


def _store(db, blob, secret):
    db.execute("INSERT OR REPLACE INTO vault VALUES (1, ?)", (blob,))
    if _read(db) != blob:
        raise ValueError("Ошибка проверки записи")
    _decode(_open(blob, secret))


def _digest(blob):
    return hashlib.sha256(blob).hexdigest()


def _check(blob, expected_head):
    if _digest(blob) != expected_head:
        raise ValueError("Состояние не совпадает с контрольной точкой")


def _create(path, blob, secret):
    # Exclusive creation. A crash may leave an unusable file, never replace it.
    os.close(os.open(path, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600))
    with _transaction(path, True) as db:
        db.execute("CREATE TABLE vault(id INTEGER PRIMARY KEY CHECK(id=1), payload BLOB NOT NULL)")
        _store(db, blob, secret)
    return _digest(blob)


def initialize(path, secret):
    key = ec.generate_private_key(ec.SECP256R1())
    data = os.urandom(16) + key.private_numbers().private_value.to_bytes(32, "big")
    return _create(path, _seal(data, secret), secret)


def inspect(path, secret):
    with _transaction(path, False) as db:
        blob = _read(db)
    game, key, history = _decode(_open(blob, secret))
    public = public_bytes(key.public_key())
    return dict(game=game.hex(), head=_digest(blob), key_id=_digest(public), serial=len(history)), public, history


def record(path, secret, expected_head, *, node, fingerprint, revoke=False, expires=0,
           rank="", group="", permissions=()):
    """Commit first. Return a public packet only after the commit has succeeded."""
    with _transaction(path, True) as db:
        blob = _read(db)
        _check(blob, expected_head)
        data = _open(blob, secret)
        game, key, history = _decode(data)
        now = int(time.time())
        if history and now < history[-1][0].issued:
            raise ValueError("Проверьте время компьютера")
        if revoke:
            prior = next((r for r, _ in reversed(history) if r.fingerprint == fingerprint), None)
            if not prior or prior.revoke or prior.node != node:
                raise ValueError("Нет соответствующего назначения для отзыва")
        grant = Assignment(game, node, fingerprint, len(history)+1, now, expires, rank, group, permissions, revoke)
        packet = grant.sign(key)
        updated = data + len(packet).to_bytes(2, "big") + packet
        if len(updated) + 32 + HEADER.size + 16 > LIMIT:
            raise ValueError("Нет места для защищённой копии журнала")
        new = _seal(updated, secret)
        _store(db, new, secret)
    return _digest(new), packet


BACKUP = b"HZGB\x01"


def backup(path, secret, expected_head, new_secret):
    if secret == new_secret:
        raise ValueError("Нужна отдельная фраза для копии")
    with _transaction(path, False) as db:
        blob = _read(db)
    _check(blob, expected_head)
    data = _open(blob, secret)
    _decode(data)
    payload = bytes.fromhex(expected_head) + data
    copy = _seal(payload, new_secret, BACKUP)
    if _open(copy, new_secret, BACKUP) != payload:
        raise ValueError("Ошибка проверки копии")
    return copy


def restore(path, copy, secret, expected_head, new_secret):
    payload = _open(copy, secret, BACKUP)
    if payload[:32].hex() != expected_head:
        raise ValueError("Копия не соответствует последней контрольной точке")
    data = payload[32:]
    _decode(data)
    if secret == new_secret:
        raise ValueError("Укажите отдельную фразу для рабочего хранилища")
    return _create(path, _seal(data, new_secret), new_secret)


def export_current(path, secret, expected_head, serial, publish):
    """Serialize release with issuance so a concurrent revoke cannot overtake export."""
    with _transaction(path, True) as db:
        blob = _read(db)
        _check(blob, expected_head)
        _, _, history = _decode(_open(blob, secret))
        if type(serial) is not int or not 1 <= serial <= len(history):
            raise ValueError("Неизвестный номер")
        grant, packet = history[serial-1]
        now = int(time.time())
        if grant.issued > now or (not grant.revoke and now >= grant.expires):
            raise ValueError("Недействительный срок")
        if any(r.fingerprint == grant.fingerprint for r, _ in history[serial:]):
            raise ValueError("Назначение заменено")
        publish(packet)


def change_phrase(path, secret, expected_head, new_secret):
    """Rewrap the authority without changing its public key or journal."""
    if secret == new_secret:
        raise ValueError("Укажите другую парольную фразу")
    with _transaction(path, True) as db:
        old = _read(db)
        _check(old, expected_head)
        new = _seal(_open(old, secret), new_secret)
        _store(db, new, new_secret)
    return _digest(new)
