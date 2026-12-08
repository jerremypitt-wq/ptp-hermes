"""Organizer ECDSA P-256 key management and canonical HZGA grant issuance."""
from __future__ import annotations
import hashlib
import json
import os
import re
from dataclasses import dataclass
from pathlib import Path
from typing import Iterable

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.asymmetric.utils import decode_dss_signature, encode_dss_signature

FORMAT = "HorizonGameAuthority"
CAPABILITIES = {
    "chat.announcements.send": 1,
    "map.poi.publish.global": 2,
    "map.poi.delete.any": 3,
}
_NAMES = {v: k for k, v in CAPABILITIES.items()}
_ORDER = int("FFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551", 16)
_ID = re.compile(r"^[a-z0-9._-]{1,24}$")


class AuthorityError(ValueError):
    """Invalid authority, device identity, or grant request."""


@dataclass(frozen=True)
class Authority:
    game_id: bytes
    public_key: bytes
    issuer_key_id: bytes
    private_key: ec.EllipticCurvePrivateKey


@dataclass(frozen=True)
class DecodedGrant:
    game_id: bytes
    issuer_key_id: bytes
    subject_node_id: int
    subject_fingerprint: bytes
    serial: int
    issued_at: int
    expires_at: int
    rank_id: str
    group_id: str
    capabilities: tuple[str, ...]
    signed_bytes: bytes
    signature: bytes


def _password(value: str | bytes) -> bytes:
    raw = value.encode("utf-8") if isinstance(value, str) else value
    if not isinstance(raw, bytes) or len(raw) < 12:
        raise AuthorityError("Пароль игрового ключа должен содержать не менее 12 байт.")
    return raw


def _public_bytes(key: ec.EllipticCurvePublicKey) -> bytes:
    if not isinstance(key.curve, ec.SECP256R1):
        raise AuthorityError("Поддерживается только ECDSA P-256.")
    return key.public_bytes(serialization.Encoding.X962,
                            serialization.PublicFormat.UncompressedPoint)


def create_authority(passphrase: str | bytes, game_id: bytes | None = None) -> bytes:
    """Return a new authority document with an encrypted PKCS#8 private key."""
    password = _password(passphrase)
    game = os.urandom(16) if game_id is None else bytes(game_id)
    if len(game) != 16 or not any(game):
        raise AuthorityError("game_id должен содержать 16 ненулевых байт.")
    private = ec.generate_private_key(ec.SECP256R1())
    public = _public_bytes(private.public_key())
    pem = private.private_bytes(
        serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
        serialization.BestAvailableEncryption(password))
    data = {
        "format": FORMAT, "version": 1, "game_id": game.hex(),
        "public_key_sec1": public.hex(),
        "issuer_key_id": hashlib.sha256(public).hexdigest(),
        "private_key_pem": pem.decode("ascii"),
    }
    return (json.dumps(data, sort_keys=True, separators=(",", ":")) + "\n").encode()


def save_new_authority(path: str | os.PathLike[str], document: bytes) -> Path:
    """Create-only write: an existing organizer key is never overwritten."""
    target = Path(path)
    target.parent.mkdir(parents=True, exist_ok=True)
    fd = None
    try:
        fd = os.open(target, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        with os.fdopen(fd, "wb") as stream:
            fd = None
            stream.write(document)
            stream.flush()
            os.fsync(stream.fileno())
    except FileExistsError as exc:
        raise AuthorityError("Файл ключа уже существует; перезапись запрещена.") from exc
    except OSError:
        if fd is not None:
            os.close(fd)
        try:
            target.unlink()
        except OSError:
            pass
        raise
    return target


def load_authority(document: bytes | str | os.PathLike[str],
                   passphrase: str | bytes) -> Authority:
    password = _password(passphrase)
    raw = document if isinstance(document, bytes) else Path(document).read_bytes()
    try:
        data = json.loads(raw.decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise AuthorityError("Файл игрового ключа повреждён или имеет неверный формат.") from exc
    fields = {"format", "version", "game_id", "public_key_sec1",
              "issuer_key_id", "private_key_pem"}
    if not isinstance(data, dict) or set(data) != fields or data["format"] != FORMAT or data["version"] != 1:
        raise AuthorityError("Неизвестная структура или версия файла игрового ключа.")
    try:
        game = bytes.fromhex(data["game_id"])
        public = bytes.fromhex(data["public_key_sec1"])
        key_id = bytes.fromhex(data["issuer_key_id"])
        private = serialization.load_pem_private_key(data["private_key_pem"].encode("ascii"),
                                                       password=password)
    except (ValueError, TypeError, UnicodeEncodeError) as exc:
        raise AuthorityError("Неверный пароль или повреждённый игровой ключ.") from exc
    if not isinstance(private, ec.EllipticCurvePrivateKey) or not isinstance(private.curve, ec.SECP256R1):
        raise AuthorityError("Закрытый ключ должен быть ECDSA P-256.")
    if (len(game) != 16 or not any(game) or len(public) != 65 or public[0] != 4 or
            len(key_id) != 32 or public != _public_bytes(private.public_key()) or
            hashlib.sha256(public).digest() != key_id):
        raise AuthorityError("Открытый ключ, fingerprint и закрытый ключ не совпадают.")
    return Authority(game, public, key_id, private)


def _stable_id(value: str, field: str, optional: bool = False) -> bytes:
    if optional and value == "":
        return b"\x00"
    if not isinstance(value, str) or not _ID.fullmatch(value) or value.startswith(".") or value.endswith("."):
        raise AuthorityError(f"{field}: допустимы 1–24 символа [a-z0-9._-], без точки по краям.")
    raw = value.encode("ascii")
    return bytes((len(raw),)) + raw


def _u32(value: int, field: str) -> bytes:
    if isinstance(value, bool) or not isinstance(value, int) or not 0 <= value <= 0xFFFFFFFF:
        raise AuthorityError(f"{field}: значение должно быть uint32.")
    return value.to_bytes(4, "big")


def decode_grant(wire: bytes) -> DecodedGrant:
    """Strictly decode HZGA v1; signature verification is a separate step."""
    if not isinstance(wire, bytes) or not 165 <= len(wire) <= 219:
        raise AuthorityError("Неверная длина grant.")
    if wire[:5] != b"HZGA\x01":
        raise AuthorityError("Неизвестный формат или версия grant.")
    end, pos = len(wire) - 64, 5

    def take(size: int) -> bytes:
        nonlocal pos
        if pos + size > end:
            raise AuthorityError("Обрезанный grant.")
        value = wire[pos:pos + size]
        pos += size
        return value

    game, issuer = take(16), take(32)
    node = int.from_bytes(take(4), "big")
    fingerprint = take(32)
    serial, issued, expires = (int.from_bytes(take(4), "big") for _ in range(3))

    def read_id(optional=False):
        length = take(1)[0]
        if length == 0 and optional:
            return ""
        if not 1 <= length <= 24:
            raise AuthorityError("Неверная длина стабильного ID.")
        try:
            value = take(length).decode("ascii")
        except UnicodeDecodeError as exc:
            raise AuthorityError("ID должен быть ASCII.") from exc
        _stable_id(value, "ID")
        return value

    rank, group = read_id(), read_id(optional=True)
    count = take(1)[0]
    if not 1 <= count <= 3 or pos + count != end:
        raise AuthorityError("Неверное количество capability или лишние байты.")
    codes = tuple(take(1)[0] for _ in range(count))
    if tuple(sorted(set(codes))) != codes or any(code not in _NAMES for code in codes):
        raise AuthorityError("Capability должны быть известны, уникальны и отсортированы.")
    if (not any(game) or not any(issuer) or node in (0, 0xFFFFFFFF) or
            not any(fingerprint) or serial == 0 or issued == 0 or expires <= issued):
        raise AuthorityError("Недопустимые обязательные поля grant.")
    return DecodedGrant(game, issuer, node, fingerprint, serial, issued, expires,
                        rank, group, tuple(_NAMES[c] for c in codes), wire[:end], wire[end:])


def issue_grant(authority: Authority, *, node_id: int, meshtastic_public_key: bytes,
                serial: int, issued_at: int, expires_at: int, rank_id: str,
                group_id: str = "", capabilities: Iterable[str]) -> bytes:
    """Issue a grant bound to the exact 32-byte Meshtastic public key."""
    if not isinstance(authority, Authority):
        raise AuthorityError("Не загружен доверенный ключ организатора.")
    if not isinstance(meshtastic_public_key, bytes) or len(meshtastic_public_key) != 32 or not any(meshtastic_public_key):
        raise AuthorityError("Публичный ключ Meshtastic должен быть ровно 32 ненулевых байта.")
    if node_id in (0, 0xFFFFFFFF):
        raise AuthorityError("Недопустимый Node ID устройства.")
    serial_b, issued_b, expires_b = (_u32(serial, "serial"), _u32(issued_at, "issued_at"),
                                    _u32(expires_at, "expires_at"))
    if serial == 0 or issued_at == 0 or expires_at <= issued_at:
        raise AuthorityError("Неверный serial или интервал действия grant.")
    rank, group = _stable_id(rank_id, "rank_id"), _stable_id(group_id, "group_id", optional=True)
    requested = tuple(capabilities)
    if not requested or len(requested) > 3 or len(set(requested)) != len(requested):
        raise AuthorityError("Нужно указать от одного до трёх уникальных полномочий.")
    if any(name not in CAPABILITIES for name in requested):
        raise AuthorityError("Неизвестное полномочие.")
    codes = bytes(sorted(CAPABILITIES[name] for name in requested))
    fingerprint = hashlib.sha256(meshtastic_public_key).digest()
    signed = (b"HZGA\x01" + authority.game_id + authority.issuer_key_id +
              _u32(node_id, "node_id") + fingerprint + serial_b + issued_b + expires_b +
              rank + group + bytes((len(codes),)) + codes)
    r, s = decode_dss_signature(authority.private_key.sign(signed, ec.ECDSA(hashes.SHA256())))
    if s > _ORDER // 2:
        s = _ORDER - s
    wire = signed + r.to_bytes(32, "big") + s.to_bytes(32, "big")
    if len(wire) > 219:
        raise AuthorityError("Grant превысил максимальный размер.")
    return wire


def verify_grant(wire: bytes, public_key_sec1: bytes, *, game_id: bytes,
                 node_id: int, meshtastic_public_key: bytes, trusted_now: int) -> DecodedGrant:
    """Host verifier with the same subject, issuer, time and low-S rules as firmware."""
    grant = decode_grant(wire)
    if grant.game_id != game_id:
        raise AuthorityError("Grant выпущен для другой игры.")
    if (grant.subject_node_id != node_id or len(meshtastic_public_key) != 32 or
            grant.subject_fingerprint != hashlib.sha256(meshtastic_public_key).digest()):
        raise AuthorityError("Grant выпущен для другого устройства.")
    if hashlib.sha256(public_key_sec1).digest() != grant.issuer_key_id:
        raise AuthorityError("Не совпадает ключ организатора.")
    if trusted_now == 0 or trusted_now < grant.issued_at:
        raise AuthorityError("Нет доверенного времени или grant ещё не действует.")
    if trusted_now >= grant.expires_at:
        raise AuthorityError("Срок действия grant истёк.")
    r, s = int.from_bytes(grant.signature[:32], "big"), int.from_bytes(grant.signature[32:], "big")
    if not (0 < r < _ORDER and 0 < s <= _ORDER // 2):
        raise AuthorityError("Подпись неканонична.")
    try:
        public = ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), public_key_sec1)
        public.verify(encode_dss_signature(r, s), grant.signed_bytes, ec.ECDSA(hashes.SHA256()))
    except (ValueError, InvalidSignature) as exc:
        raise AuthorityError("Подпись организатора недействительна.") from exc
    return grant
