"""Deployable HZDP dossier, navigation, themes and boot logo."""
from __future__ import annotations

import struct
import re
import zlib

from .horizon_profiles import ACCESS_PERMISSION_BITS, ProfileError, validate_profile, validate_point_types
from .menu_icons import MENU_ICON_SETS
from .profile_logo import LOGO_BYTES, encode_logo

MAGIC = b"HZDP"
VERSION = 5
LEGACY_VERSION = 4
LOGO_VERSION = 6
MENU_ICON_VERSION = 7
POINT_TYPES_VERSION = 8
MAX_RANKS = 64
MAX_GROUPS = 15
MAX_BUNDLE_BYTES = 12288 + 2 + LOGO_BYTES
_HEADER = struct.Struct("<4sBBBBBBB")
_DEFAULTS = struct.Struct("<BB")
_RANK = struct.Struct("<BBBB")
_GROUP = struct.Struct("<BBBB")
_MENU = struct.Struct("<BBBB")
_THEME = struct.Struct("<BB")
_PALETTE_FIELDS = ("bg", "panel", "panel2", "border", "accent", "accentText", "text", "textDim", "incoming", "outgoing", "danger", "dangerText", "dangerFg", "ok", "headerBg", "tileEnd")
_PALETTE_FALLBACKS = {"dangerText": "#FFFFFF", "dangerFg": "#FFAAAA"}
_MENU_IDS = {b"chat.general", b"chat.group", b"chat.announcements", b"contacts", b"chats.open", b"dossier", b"maps"}
_MENU_ICONS = {b"chat", b"users", b"megaphone", b"contacts", b"messages", b"dossier", b"settings", b"map"}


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


def encode_dossier_bundle(profile: object, *, logo_png: bytes | None = None) -> bytes:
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

    sections = sorted((item for item in data["ui"]["homeSections"] if item.get("enabled", True)),
                      key=lambda item: item["position"])
    if not 1 <= len(sections) <= 32:
        raise ProfileError("Для устройства требуется от 1 до 32 разделов меню")
    menu_records = []
    used_positions, used_ids = set(), set()
    for section in sections:
        sid = _option_id(section["id"], "ID раздела меню")
        if sid not in _MENU_IDS or section["position"] == 6 or section["position"] in used_positions or sid in used_ids:
            raise ProfileError("Конфликт позиции или системного раздела в меню")
        label = _utf8(section["label"], "Название раздела меню", 48)
        icon = _utf8(section["icon"], "Иконка раздела меню", 48)
        if icon not in _MENU_ICONS:
            raise ProfileError("Прошивка не поддерживает указанную иконку меню")
        if not 0 <= section["position"] <= 31:
            raise ProfileError("Позиция раздела меню вне диапазона")
        used_positions.add(section["position"]); used_ids.add(sid)
        menu_records.append((section["position"], sid, label, icon))

    logo_mode = 0
    if "logoEnabled" in boot:
        logo_mode = 1 if not boot["logoEnabled"] else 3 if boot["logoAsset"] else 2
    icon_set = MENU_ICON_SETS.index(data["ui"].get("menuIconSet", "legacy"))
    version = MENU_ICON_VERSION if icon_set else LOGO_VERSION if logo_mode else VERSION
    if "pointTypes" in data:
        version = POINT_TYPES_VERSION
    out = bytearray(_HEADER.pack(MAGIC, version, len(ranks), len(groups), len(profile_id),
                                  len(app_title), len(subtitle), len(menu_records)))
    out.extend(profile_id)
    out.extend(app_title)
    out.extend(subtitle)
    for position, sid, label, icon in menu_records:
        out.extend(_MENU.pack(position, len(sid), len(label), len(icon)))
        out.extend(sid); out.extend(label); out.extend(icon)
    themes = data["themes"]
    selected_id = data["ui"].get("defaultThemeId")
    selected = next((item for item in themes if item["id"] == selected_id), themes[0])
    variant_name = data["ui"].get("defaultThemeVariant") or selected.get("defaultVariant") or next(iter(selected["variants"]))
    if not isinstance(variant_name, str) or not re.fullmatch(r"[A-Za-z0-9._-]{1,16}", variant_name):
        raise ProfileError("Имя варианта палитры должно быть ASCII длиной 1–16 символов")
    palette = selected["variants"].get(variant_name)
    if not isinstance(palette, dict):
        raise ProfileError("Выбранный вариант палитры отсутствует в теме профиля")
    theme_id = _option_id(selected["id"], "ID темы профиля")
    variant = variant_name.encode("ascii")
    out.extend(_THEME.pack(len(theme_id), len(variant)))
    out.extend(theme_id)
    out.extend(variant)
    for field in _PALETTE_FIELDS:
        color = palette.get(field, _PALETTE_FALLBACKS.get(field))
        if not isinstance(color, str) or not re.fullmatch(r"#[0-9a-fA-F]{6}", color):
            raise ProfileError(f"Некорректный цвет выбранной темы: {field}")
        out.extend(bytes.fromhex(color[1:]))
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

    themes = [selected] + [theme for theme in data["themes"] if theme["id"] != selected_id]
    out.append(len(themes))
    for theme in themes:
        name = _utf8(theme["name"], "theme.name", 48)
        out.append(len(name))
        out.extend(name)
        variant = variant_name if theme is selected else theme.get("defaultVariant")
        colors = theme["variants"].get(variant) or next(iter(theme["variants"].values()))
        for field in _PALETTE_FIELDS:
            color = colors.get(field, _PALETTE_FALLBACKS.get(field))
            if not isinstance(color, str) or not re.fullmatch(r"#[0-9a-fA-F]{6}", color):
                raise ProfileError(f"Некорректный цвет темы «{theme['name']}»: {field}")
            out.extend(bytes.fromhex(color[1:]))

    if version == POINT_TYPES_VERSION:
        for name in data["pointTypes"]:
            encoded = (name or "").encode("utf-8")
            out.append(len(encoded))
            out.extend(encoded)
    if len(out) > 12288:
        raise ProfileError("Пакет досье превышает допустимый размер")
    if version >= LOGO_VERSION:
        out.append(logo_mode)
        if logo_mode == 3:
            if logo_png is None:
                raise ProfileError("Файл логотипа профиля отсутствует.")
            out.extend(encode_logo(logo_png))
    if version >= MENU_ICON_VERSION:
        out.append(icon_set)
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
    magic, version, rank_count, group_count, profile_len, title_len, subtitle_len, menu_count = _HEADER.unpack_from(raw)
    if magic != MAGIC or version not in {LEGACY_VERSION, VERSION, LOGO_VERSION, MENU_ICON_VERSION, POINT_TYPES_VERSION}:
        raise ProfileError("Неизвестный формат пакета досье")
    if not 1 <= rank_count <= MAX_RANKS or not 1 <= group_count <= MAX_GROUPS or not 1 <= menu_count <= 32:
        raise ProfileError("Некорректное количество каталогов или разделов меню")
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
    menu = []
    for _ in range(menu_count):
        if offset + _MENU.size > len(raw):
            raise ProfileError("Обрезана запись раздела меню")
        position, id_length, label_length, icon_length = _MENU.unpack_from(raw, offset)
        offset += _MENU.size
        if position > 31 or position == 6 or not 1 <= id_length <= 63 or not 1 <= label_length <= 48 or not 1 <= icon_length <= 48 or offset + id_length + label_length + icon_length > len(raw):
            raise ProfileError("Некорректная запись раздела меню")
        sid_bytes = bytes(raw[offset:offset + id_length]); offset += id_length
        if not re.fullmatch(rb"[a-z0-9][a-z0-9._-]{0,62}", sid_bytes) or sid_bytes not in _MENU_IDS:
            raise ProfileError("Некорректный ID раздела меню")
        label = _decode_utf8(raw[offset:offset + label_length], "menu.label", 48); offset += label_length
        icon = _decode_utf8(raw[offset:offset + icon_length], "menu.icon", 48); offset += icon_length
        if icon.encode("utf-8") not in _MENU_ICONS:
            raise ProfileError("Прошивка не поддерживает указанную иконку меню")
        menu.append({"id": sid_bytes.decode("ascii"), "label": label, "icon": icon, "position": position})
    if len({item["id"] for item in menu}) != len(menu) or len({item["position"] for item in menu}) != len(menu):
        raise ProfileError("Повторяется ID или позиция раздела меню")
    if offset + _THEME.size > len(raw):
        raise ProfileError("Обрезана запись выбранной темы")
    theme_id_len, variant_len = _THEME.unpack_from(raw, offset)
    offset += _THEME.size
    if not 1 <= theme_id_len <= 63 or not 1 <= variant_len <= 16 or offset + theme_id_len + variant_len + 48 > len(raw):
        raise ProfileError("Некорректная запись выбранной темы")
    theme_id_bytes = bytes(raw[offset:offset + theme_id_len]); offset += theme_id_len
    variant_bytes = bytes(raw[offset:offset + variant_len]); offset += variant_len
    if not re.fullmatch(rb"[a-z0-9][a-z0-9._-]{0,62}", theme_id_bytes) or not re.fullmatch(rb"[A-Za-z0-9._-]{1,16}", variant_bytes):
        raise ProfileError("Некорректный ID темы или вариант палитры")
    palette = {field: "#" + bytes(raw[offset + n * 3:offset + n * 3 + 3]).hex().upper()
               for n, field in enumerate(_PALETTE_FIELDS)}
    offset += 48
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
    themes = []
    if version >= VERSION:
        if offset >= len(raw) or not 1 <= raw[offset] <= 64:
            raise ProfileError("В пакете отсутствует список тем")
        theme_count = raw[offset]
        offset += 1
        for _ in range(theme_count):
            if offset >= len(raw):
                raise ProfileError("Неполная запись темы")
            name_len = raw[offset]
            offset += 1
            if offset + name_len + 48 > len(raw):
                raise ProfileError("Неполная палитра темы")
            name = _decode_utf8(raw[offset:offset + name_len], "theme.name", 48)
            offset += name_len
            colors = {field: "#" + bytes(raw[offset + n * 3:offset + n * 3 + 3]).hex().upper()
                      for n, field in enumerate(_PALETTE_FIELDS)}
            offset += 48
            themes.append({"name": name, "palette": colors})
    point_types = []
    if version == POINT_TYPES_VERSION:
        for _ in range(5):
            if offset >= len(raw):
                raise ProfileError("Неполный справочник типов")
            size = raw[offset]
            offset += 1
            if size > 48 or offset + size > len(raw):
                raise ProfileError("Повреждённый тип точки")
            point_types.append(_decode_utf8(raw[offset:offset+size], "pointTypes", 48) if size else None)
            offset += size
        validate_point_types(point_types)
        if offset > 12288:
            raise ProfileError("Справочник не помещается в пакет")
    logo_mode = 0
    if version >= LOGO_VERSION:
        allowed_logo_modes = {1, 2, 3} if version == LOGO_VERSION else {0, 1, 2, 3}
        if offset >= len(raw) or raw[offset] not in allowed_logo_modes:
            raise ProfileError("Некорректный режим логотипа")
        logo_mode = raw[offset]
        offset += 1
        if logo_mode == 3:
            offset += LOGO_BYTES
    icon_set = 0
    if version >= MENU_ICON_VERSION:
        minimum = 1 if version == MENU_ICON_VERSION else 0
        if offset >= len(raw) or not minimum <= raw[offset] < len(MENU_ICON_SETS):
            raise ProfileError("Некорректный набор значков главного меню")
        icon_set = raw[offset]
        offset += 1
    if offset != len(raw):
        raise ProfileError("Некорректная длина пакета досье")
    if len({item["legacyIndex"] for item in ranks}) != len(ranks) or len({item["id"] for item in ranks}) != len(ranks):
        raise ProfileError("Повторяется индекс или ID звания")
    if len({item["legacyIndex"] for item in groups}) != len(groups) or len({item["id"] for item in groups}) != len(groups):
        raise ProfileError("Повторяется индекс или ID подразделения")
    if default_rank not in {item["legacyIndex"] for item in ranks}:
        raise ProfileError("Стартовое звание отсутствует в каталоге")
    if default_group not in {item["legacyIndex"] for item in groups}:
        raise ProfileError("Стартовое подразделение отсутствует в каталоге")
    return {
        **({"pointTypes": point_types} if point_types else {}),
        "profileId": profile_id,
        "appTitle": app_title,
        "bootLogoMode": logo_mode,
        "subtitle": subtitle,
        "defaultRankIndex": default_rank,
        "defaultGroupIndex": default_group,
        "themes": themes,
        "ranks": ranks,
        "groups": groups,
        "homeSections": menu,
        "menuIconSet": MENU_ICON_SETS[icon_set],
        "theme": {"id": theme_id_bytes.decode("ascii"), "variant": variant_bytes.decode("ascii"), "palette": palette},
    }
