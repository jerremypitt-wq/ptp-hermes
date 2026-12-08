"""Compact, deterministic dossier bundle for HZSC/2 profile deployment.

This first bundle revision deploys the complete rank/group catalogs and the
permission matrix. UI/theme/network/assets are deliberately not serialized by
this revision; they remain host-side profile data until their runtime contracts
are implemented.
"""
from __future__ import annotations

import struct
import re
import zlib

from .horizon_profiles import ACCESS_PERMISSION_BITS, ProfileError, validate_profile

MAGIC = b"HZDP"
VERSION = 2
MAX_RANKS = 64
MAX_GROUPS = 15
MAX_BUNDLE_BYTES = 12288
_HEADER = struct.Struct("<4sBBBBBB")
_DEFAULTS = struct.Struct("<BB")
_RANK = struct.Struct("<BBBB")
_GROUP = struct.Struct("<BBBB")


def _utf8(value: object, field: str, limit: int) -> bytes:
    if not isinstance(value, str):
        raise ProfileError(f"{field}: ожидается строка")
    encoded = value.encode("utf-8")
    if (not encoded or len(encoded) > limit or
            any(byte < 0x20 or byte == 0x7F for byte in encoded)):
        raise ProfileError(f"{field}: длина должна быть от 1 до {limit} байт UTF-8 без управляющих символов")
    return encoded


def _option_id(value: object, field: str) -> bytes:
    encoded = _utf8(value, field, 63)
    if not re.fullmatch(rb"[a-z0-9][a-z0-9._-]{0,62}", encoded):
        raise ProfileError(f"{field}: ожидается стабильный ASCII ID")
    return encoded


def _profile_id(value: object) -> bytes:
    encoded = _utf8(value, "profileId", 96)
    if not re.fullmatch(rb"[a-z0-9][a-z0-9._-]{2,95}", encoded):
        raise ProfileError("profileId: ожидается стабильный ASCII ID длиной 3–96 байт")
    return encoded


def encode_dossier_bundle(profile: object) -> bytes:
    """Validate a profile and encode its full dossier catalogs deterministically."""
    data = validate_profile(profile)
    dossier = data["dossier"]
    ranks = dossier["rankOptions"]
    groups = dossier["groupOptions"]
    if not 1 <= len(ranks) <= MAX_RANKS:
        raise ProfileError(f"Для устройства требуется от 1 до {MAX_RANKS} званий")
    if not 1 <= len(groups) <= MAX_GROUPS:
        raise ProfileError(f"Для устройства требуется от 1 до {MAX_GROUPS} подразделений")

    profile_id = _profile_id(data["profileId"])
    branding = data.get("ui", {}).get("branding", {})
    boot = data.get("boot", {})
    app_title = _utf8(
        branding.get("appTitle") or boot.get("profileName") or data.get("name", "Horizon"),
        "ui.branding.appTitle", 80)
    subtitle_value = branding.get("subtitle") or boot.get("subtitle") or ""
    if not isinstance(subtitle_value, str) or len(subtitle_value.encode("utf-8")) > 120:
        raise ProfileError("Подзаголовок профиля должен содержать не более 120 байт UTF-8")
    subtitle = subtitle_value.encode("utf-8")
    if any(byte < 0x20 or byte == 0x7F for byte in subtitle):
        raise ProfileError("Подзаголовок профиля содержит управляющие символы")

    rank_by_id = {item["id"]: item for item in ranks}
    group_by_id = {item["id"]: item for item in groups}
    defaults = dossier["defaults"]
    if defaults.get("rankId") not in rank_by_id or defaults.get("groupId") not in group_by_id:
        raise ProfileError("Стартовое досье ссылается на отсутствующее звание или подразделение")

    access_by_index = {}
    for access in dossier["accessProfiles"]:
        index = access["legacyRankIndex"]
        if index in access_by_index:
            raise ProfileError(f"Для звания {index} задано несколько профилей доступа")
        access_by_index[index] = access

    rank_indices = [item["legacyIndex"] for item in ranks]
    group_indices = [item["legacyIndex"] for item in groups]
    if len(set(rank_indices)) != len(rank_indices) or len(set(group_indices)) != len(group_indices):
        raise ProfileError("Индексы званий и подразделений должны быть уникальными")

    out = bytearray(_HEADER.pack(MAGIC, VERSION, len(ranks), len(groups), len(profile_id),
                                  len(app_title), len(subtitle)))
    out.extend(profile_id)
    out.extend(app_title)
    out.extend(subtitle)
    out.extend(_DEFAULTS.pack(rank_by_id[defaults["rankId"]]["legacyIndex"],
                              group_by_id[defaults["groupId"]]["legacyIndex"]))

    for item in ranks:
        index = item["legacyIndex"]
        option_id = _option_id(item["id"], f"ID звания {index}")
        label = _utf8(item["label"], f"Звание {index}", 48)
        access = access_by_index.get(index, {})
        permissions = access.get("permissions", [])
        unknown = sorted(set(permissions) - ACCESS_PERMISSION_BITS.keys())
        if unknown:
            raise ProfileError(
                f"Звание «{item['label']}»: устройство пока не поддерживает права "
                + ", ".join(unknown)
            )
        mask = 0
        for permission in permissions:
            mask |= ACCESS_PERMISSION_BITS[permission]
        out.extend(_RANK.pack(index, mask, len(option_id), len(label)))
        out.extend(option_id)
        out.extend(label)

    for item in groups:
        index = item["legacyIndex"]
        option_id = _option_id(item["id"], f"ID подразделения {index}")
        label = _utf8(item["label"], f"Подразделение {index}", 48)
        tag = _utf8(item["tag"], f"Тег подразделения {index}", 12)
        out.extend(_GROUP.pack(index, len(option_id), len(label), len(tag)))
        out.extend(option_id)
        out.extend(label)
        out.extend(tag)

    if len(out) > MAX_BUNDLE_BYTES:
        raise ProfileError("Пакет досье превышает допустимый размер")
    return bytes(out)


def bundle_crc32(bundle: bytes) -> int:
    if not isinstance(bundle, (bytes, bytearray, memoryview)):
        raise TypeError("bundle должен быть bytes")
    return zlib.crc32(bundle) & 0xFFFFFFFF


def _decode_utf8(raw: memoryview, field: str, limit: int, *, allow_empty: bool = False) -> str:
    """Mirror the firmware parser's UTF-8 and control-character contract."""
    if len(raw) > limit or (not allow_empty and not raw):
        raise ProfileError(f"Некорректная длина поля {field}")
    try:
        value = bytes(raw).decode("utf-8", errors="strict")
    except UnicodeDecodeError as exc:
        raise ProfileError(f"Поле {field} содержит некорректный UTF-8") from exc
    if any(ord(ch) < 0x20 or ord(ch) == 0x7F for ch in value):
        raise ProfileError(f"Поле {field} содержит управляющие символы")
    return value


def decode_dossier_bundle(bundle: bytes) -> dict:
    """Strict host-side decoder used by tests and package inspection."""
    raw = memoryview(bundle)
    if len(raw) < _HEADER.size + _DEFAULTS.size or len(raw) > MAX_BUNDLE_BYTES:
        raise ProfileError("Некорректный размер пакета досье")
    magic, version, rank_count, group_count, profile_len, title_len, subtitle_len = _HEADER.unpack_from(raw)
    if magic != MAGIC or version != VERSION:
        raise ProfileError("Неизвестный формат пакета досье")
    if not 1 <= rank_count <= MAX_RANKS or not 1 <= group_count <= MAX_GROUPS:
        raise ProfileError("Некорректное количество званий или подразделений")
    offset = _HEADER.size
    if profile_len == 0 or profile_len > 96 or offset + profile_len + 2 > len(raw):
        raise ProfileError("Некорректный идентификатор профиля")
    try:
        profile_id_bytes = bytes(raw[offset:offset + profile_len])
        if not re.fullmatch(rb"[a-z0-9][a-z0-9._-]{2,95}", profile_id_bytes):
            raise ProfileError("Некорректный profileId")
        profile_id = profile_id_bytes.decode("ascii")
    except UnicodeDecodeError as exc:
        raise ProfileError("profileId должен содержать только ASCII") from exc
    offset += profile_len
    if not 1 <= title_len <= 80 or subtitle_len > 120 or offset + title_len + subtitle_len + 2 > len(raw):
        raise ProfileError("Некорректная длина названия или подзаголовка профиля")
    app_title = _decode_utf8(raw[offset:offset + title_len], "appTitle", 80)
    offset += title_len
    subtitle = _decode_utf8(
        raw[offset:offset + subtitle_len], "subtitle", 120, allow_empty=True)
    offset += subtitle_len
    default_rank, default_group = _DEFAULTS.unpack_from(raw, offset)
    offset += _DEFAULTS.size
    ranks = []
    groups = []
    for _ in range(rank_count):
        if offset + _RANK.size > len(raw):
            raise ProfileError("Обрезана запись звания")
        index, mask, id_length, label_length = _RANK.unpack_from(raw, offset)
        offset += _RANK.size
        if (mask & ~0x0F or not 1 <= id_length <= 63 or
                not 1 <= label_length <= 48 or
                offset + id_length + label_length > len(raw)):
            raise ProfileError("Некорректная запись звания")
        try:
            option_id_bytes = bytes(raw[offset:offset + id_length])
            if not re.fullmatch(rb"[a-z0-9][a-z0-9._-]{0,62}", option_id_bytes):
                raise ProfileError("Некорректный ID звания")
            option_id = option_id_bytes.decode("ascii")
            offset += id_length
            label = _decode_utf8(raw[offset:offset + label_length], "rank.label", 48)
        except UnicodeDecodeError as exc:
            raise ProfileError("ID или название звания содержит некорректный текст") from exc
        offset += label_length
        ranks.append({"id": option_id, "legacyIndex": index, "label": label, "permissions": mask})
    for _ in range(group_count):
        if offset + _GROUP.size > len(raw):
            raise ProfileError("Обрезана запись подразделения")
        index, id_length, label_len, tag_len = _GROUP.unpack_from(raw, offset)
        offset += _GROUP.size
        if (not 1 <= id_length <= 63 or not 1 <= label_len <= 48 or
                not 1 <= tag_len <= 12 or
                offset + id_length + label_len + tag_len > len(raw)):
            raise ProfileError("Некорректная запись подразделения")
        try:
            option_id_bytes = bytes(raw[offset:offset + id_length])
            if not re.fullmatch(rb"[a-z0-9][a-z0-9._-]{0,62}", option_id_bytes):
                raise ProfileError("Некорректный ID подразделения")
            option_id = option_id_bytes.decode("ascii")
            offset += id_length
            label = _decode_utf8(raw[offset:offset + label_len], "group.label", 48)
            offset += label_len
            tag = _decode_utf8(raw[offset:offset + tag_len], "group.tag", 12)
            offset += tag_len
        except UnicodeDecodeError as exc:
            raise ProfileError("ID или название подразделения содержит некорректный текст") from exc
        groups.append({"id": option_id, "legacyIndex": index, "label": label, "tag": tag})
    if offset != len(raw):
        raise ProfileError("В пакете досье присутствуют лишние данные")
    if len({item["legacyIndex"] for item in ranks}) != len(ranks) or len({item["id"] for item in ranks}) != len(ranks):
        raise ProfileError("Повторяется индекс или ID звания")
    if len({item["legacyIndex"] for item in groups}) != len(groups) or len({item["id"] for item in groups}) != len(groups):
        raise ProfileError("Повторяется индекс или ID подразделения")
    if default_rank not in {item["legacyIndex"] for item in ranks}:
        raise ProfileError("Стартовое звание отсутствует в каталоге")
    if default_group not in {item["legacyIndex"] for item in groups}:
        raise ProfileError("Стартовое подразделение отсутствует в каталоге")
    return {
        "profileId": profile_id,
        "appTitle": app_title,
        "subtitle": subtitle,
        "defaultRankIndex": default_rank,
        "defaultGroupIndex": default_group,
        "ranks": ranks,
        "groups": groups,
    }
