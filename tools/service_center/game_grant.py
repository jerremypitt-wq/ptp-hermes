"""Offline v1 game assignments. No key persistence or automatic provisioning."""
from dataclasses import dataclass
import hashlib
import re
import struct

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, utils

# Frozen wire IDs, separate from the editable profile permission presets.
BITS = {"chat.announcements.send": 1, "map.poi.publish.global": 2,
        "map.poi.edit.any": 4, "map.poi.delete.any": 8}
_HEADER = struct.Struct(">4sB16s32sI32sQQQBBB")


def public_bytes(public_key):
    if not isinstance(public_key, ec.EllipticCurvePublicKey) or not isinstance(public_key.curve, ec.SECP256R1):
        raise ValueError("Ожидается открытый ключ игры P-256")
    return public_key.public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)


@dataclass(frozen=True)
class Assignment:
    game: bytes
    node: int
    fingerprint: bytes
    serial: int
    issued: int
    expires: int
    rank: str
    group: str
    permissions: tuple[str, ...]
    revoke: bool = False

    def encode(self, public_key):
        for value, size in ((self.game, 16), (self.fingerprint, 32)):
            if not isinstance(value, bytes) or len(value) != size or not any(value):
                raise ValueError("Недопустимый идентификатор игры или отпечаток ПДА")
        if type(self.node) is not int or not 0 < self.node < 0xffffffff:
            raise ValueError("Неверный номер узла")
        if any(type(n) is not int or not 0 < n < 2**64 for n in (self.serial, self.issued)):
            raise ValueError("Нужны номер назначения и время выпуска")
        if type(self.revoke) is not bool or type(self.expires) is not int or type(self.permissions) is not tuple:
            raise ValueError("Неверный тип полей назначения")
        if self.revoke:
            if (self.rank, self.group, self.permissions, self.expires) != ("", "", (), 0):
                raise ValueError("Отзыв не должен содержать права, роль или срок действия")
        elif not self.issued < self.expires < 2**64 or any(
                not isinstance(key, str) or not re.fullmatch(r"[a-z0-9._-]{1,63}", key)
                for key in (self.rank, self.group)):
            raise ValueError("Проверьте срок действия, ранг и группу")
        mask = 0
        for permission in self.permissions:
            if permission not in BITS or mask & BITS[permission]:
                raise ValueError("Неизвестное или повторное полномочие")
            mask |= BITS[permission]
        key_id = hashlib.sha256(public_bytes(public_key)).digest()
        return (_HEADER.pack(b"HZG1", 2 if self.revoke else 1, self.game, key_id, self.node, self.fingerprint,
                             self.serial, self.issued, self.expires, mask, len(self.rank), len(self.group))
                + self.rank.encode("ascii") + self.group.encode("ascii"))

    def sign(self, private_key):
        body = self.encode(private_key.public_key())
        der = private_key.sign(body, ec.ECDSA(hashes.SHA256()))
        r, s = utils.decode_dss_signature(der)
        return body + r.to_bytes(32, "big") + s.to_bytes(32, "big")
