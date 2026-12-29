"""Portable Horizon OS profile storage for Horizon Service Center."""
from __future__ import annotations

from .menu_icons import MENU_ICON_SETS
import copy, hashlib, json, os, re, shutil, sys, tempfile, zipfile
from pathlib import Path, PurePosixPath
PROFILE_EXTENSION=".hprofile"
MAX_PACKAGE_BYTES=32*1024*1024
MAX_PROFILE_BYTES=2*1024*1024
MAX_ASSET_BYTES=8*1024*1024
FIXED_OS_SECTION={"id":"os.settings","label":"Настройки","editable":False,"removable":False,"position":6}
PROFILE_ID_RE=re.compile(r"^[a-z0-9][a-z0-9._-]{2,95}$")
PROFILE_FONT_FAMILIES = {
    "dejavu-sans-mono": "DejaVu Sans Mono",
    "consolas": "Consolas",
    "cascadia-mono": "Cascadia Mono",
    "bahnschrift": "Bahnschrift",
    "lucida-console": "Lucida Console",
    "courier-new": "Courier New",
    "segoe-ui": "Segoe UI",
    "tahoma": "Tahoma",
    "arial": "Arial",
    "verdana": "Verdana",
}
class ProfileError(ValueError):
    """Invalid or unsafe profile data."""
def _dossier_option_key(kind: str) -> str:
    if kind not in {"rank", "group"}:
        raise ProfileError("Неизвестный тип справочника")
    return "rankOptions" if kind == "rank" else "groupOptions"

def add_dossier_option(profile: object, kind: str, label: str, tag: str | None = None) -> dict:
    """Append an option using a never-reused legacy index; preserve all existing IDs."""
    data = validate_profile(copy.deepcopy(profile))
    options = data["dossier"][_dossier_option_key(kind)]
    label = label.strip()
    if not label or len(label) > 48:
        raise ProfileError("Название должно содержать от 1 до 48 символов")
    if any(item["label"].casefold() == label.casefold() for item in options):
        raise ProfileError("Такое название уже существует")
    if kind == "group" and len(options) >= 15:
        raise ProfileError("В игровом профиле разрешено не более 15 групп")
    used_ids = {item["id"] for item in options}
    profile_namespace = hashlib.sha256(data["profileId"].encode("utf-8")).hexdigest()[:10]
    if kind == "rank":
        base = f"rank.custom.{profile_namespace}"
    else:
        base = f"group.custom.{profile_namespace}"
    number = 1
    while f"{base}.{number}" in used_ids:
        number += 1
    used_indices = {item["legacyIndex"] for item in options}
    next_index = max(used_indices, default=-1) + 1
    if next_index > 255:
        raise ProfileError("Достигнут предел legacyIndex (255); нельзя перенумеровывать старые записи")
    option = {"id": f"{base}.{number}", "label": label, "legacyIndex": next_index}
    if kind == "group":
        tag = (tag or label[:12]).strip()
        if not tag or len(tag) > 12:
            raise ProfileError("Тег подразделения должен содержать 1–12 символов")
        if any(item.get("tag", "").casefold() == tag.casefold() for item in options):
            raise ProfileError("Такой тег подразделения уже существует")
        option["tag"] = tag
    options.append(option)
    return validate_profile(data)

def rename_dossier_option(profile: object, kind: str, option_id: str,
                          label: str, tag: str | None = None) -> dict:
    """Rename an option in place; ID and legacyIndex are deliberately immutable."""
    data = validate_profile(copy.deepcopy(profile))
    options = data["dossier"][_dossier_option_key(kind)]
    item = next((entry for entry in options if entry["id"] == option_id), None)
    if item is None:
        raise ProfileError("Запись справочника не найдена")
    label = label.strip()
    if not label or len(label) > 48:
        raise ProfileError("Название должно содержать от 1 до 48 символов")
    if any(entry is not item and entry["label"].casefold() == label.casefold() for entry in options):
        raise ProfileError("Такое название уже существует")
    item["label"] = label
    if kind == "group":
        tag = (tag if tag is not None else item.get("tag", "")).strip()
        if not tag or len(tag) > 12:
            raise ProfileError("Тег подразделения должен содержать 1–12 символов")
        if any(entry is not item and entry.get("tag", "").casefold() == tag.casefold()
               for entry in options):
            raise ProfileError("Такой тег подразделения уже существует")
        item["tag"] = tag
    return validate_profile(data)

def remove_dossier_option(profile: object, kind: str, option_id: str) -> dict:
    """Remove only unreferenced options; never rewrite IDs or legacy indexes."""
    data = validate_profile(copy.deepcopy(profile))
    options = data["dossier"][_dossier_option_key(kind)]
    item = next((entry for entry in options if entry["id"] == option_id), None)
    if item is None:
        raise ProfileError("Запись справочника не найдена")
    defaults = data["dossier"]["defaults"]
    reference = "rankId" if kind == "rank" else "groupId"
    if defaults.get(reference) == option_id:
        raise ProfileError("Запись используется в стартовом досье. Сначала измените значение по умолчанию")
    if kind == "rank" and rank_access_profile(data, item):
        raise ProfileError("Ранг используется профилем доступа. Удаление заблокировано")
    options.remove(item)
    return validate_profile(data)


def add_theme(profile: object, name: str, source_theme_id: str | None = None) -> dict:
    """Add a custom theme by cloning a known palette; IDs are stable and profile-scoped."""
    data = validate_profile(copy.deepcopy(profile))
    name = name.strip() if isinstance(name, str) else ""
    if not name or len(name) > 48:
        raise ProfileError("Название темы должно содержать от 1 до 48 символов")
    themes = data["themes"]
    if len(themes) >= 64:
        raise ProfileError("В профиле разрешено не более 64 тем")
    if any(item["name"].casefold() == name.casefold() for item in themes):
        raise ProfileError("Тема с таким названием уже существует")
    source = next((item for item in themes if item["id"] == source_theme_id), themes[0])
    namespace = hashlib.sha256(data["profileId"].encode("utf-8")).hexdigest()[:10]
    used = {item["id"] for item in themes}
    index = 1
    while f"theme.custom.{namespace}.{index}" in used:
        index += 1
    theme = {
        "id": f"theme.custom.{namespace}.{index}",
        "name": name,
        "variants": copy.deepcopy(source["variants"]),
    }
    data["themes"].append(theme)
    return validate_profile(data)


def rename_theme(profile: object, theme_id: str, name: str) -> dict:
    data = validate_profile(copy.deepcopy(profile))
    name = name.strip() if isinstance(name, str) else ""
    if not name or len(name) > 48:
        raise ProfileError("Название темы должно содержать от 1 до 48 символов")
    theme = next((item for item in data["themes"] if item["id"] == theme_id), None)
    if theme is None:
        raise ProfileError("Тема не найдена")
    if any(item is not theme and item["name"].casefold() == name.casefold()
           for item in data["themes"]):
        raise ProfileError("Тема с таким названием уже существует")
    theme["name"] = name
    return validate_profile(data)


def remove_theme(profile: object, theme_id: str) -> dict:
    data = validate_profile(copy.deepcopy(profile))
    themes = data["themes"]
    theme = next((item for item in themes if item["id"] == theme_id), None)
    if theme is None:
        raise ProfileError("Тема не найдена")
    if len(themes) <= 1:
        raise ProfileError("В профиле должна остаться хотя бы одна тема")
    themes.remove(theme)
    ui = data["ui"]
    if ui.get("defaultThemeId") == theme_id:
        replacement = themes[0]
        ui["defaultThemeId"] = replacement["id"]
        ui["defaultThemeVariant"] = next(iter(replacement["variants"]))
    return validate_profile(data)


def update_theme_palette(profile: object, theme_id: str, variant_name: str,
                         colors: dict[str, str]) -> dict:
    data = validate_profile(copy.deepcopy(profile))
    theme = next((item for item in data["themes"] if item["id"] == theme_id), None)
    if theme is None:
        raise ProfileError("Тема не найдена")
    palette = theme["variants"].get(variant_name)
    if palette is None:
        raise ProfileError("Вариант палитры не найден")
    allowed = {"bg", "accent", "text"}
    if not isinstance(colors, dict) or not set(colors).issubset(allowed):
        raise ProfileError("Можно менять только фон, акцент и основной цвет текста")
    for key, value in colors.items():
        if not isinstance(value, str) or not re.fullmatch(r"#[0-9a-fA-F]{6}", value):
            raise ProfileError(f"Некорректный цвет {key}; ожидается #RRGGBB")
        palette[key] = value.upper()
    return validate_profile(data)


ACCESS_PERMISSION_BITS = {
    "chat.announcements.send": 1 << 0,
    "map.poi.publish.global": 1 << 1,
    "map.poi.edit.any": 1 << 2,
    "map.poi.delete.any": 1 << 3,
}
ACCESS_PERMISSION_LABELS = {
    "chat.announcements.send": "Отправлять сообщения в канал объявлений",
    "map.poi.publish.global": "Создавать общие точки на карте",
    "map.poi.edit.any": "Править общие точки и рассылать изменения",
    "map.poi.delete.any": "Удалять любые общие точки",
}

def rank_access_profile(profile: dict, rank: dict) -> dict | None:
    for access in profile["dossier"]["accessProfiles"]:
        if ("rankId" in access and access["rankId"] == rank["id"] or
                "rankId" not in access and access["legacyRankIndex"] == rank["legacyIndex"]):
            return access
    return None


def update_access_profile(profile: object, rank_id: str | int,
                          name: str, permissions: list[str]) -> dict:
    """Save permissions using the stable rank ID and retain legacy export compatibility."""
    data = validate_profile(copy.deepcopy(profile))
    rank = next((item for item in data["dossier"]["rankOptions"]
                 if item["id"] == rank_id or
                 (type(rank_id) is int and item["legacyIndex"] == rank_id)), None)
    if rank is None:
        raise ProfileError("Ранг для профиля доступа не найден")
    name = name.strip() if isinstance(name, str) else ""
    if not name or len(name) > 48:
        raise ProfileError("Название профиля доступа должно содержать от 1 до 48 символов")
    if not isinstance(permissions, list) or len(permissions) > 128:
        raise ProfileError("Некорректный список разрешений")
    if any(not isinstance(item, str) or
           not re.fullmatch(r"[a-z][a-z0-9._-]{1,95}", item)
           for item in permissions):
        raise ProfileError("Некорректный идентификатор разрешения")
    if len(permissions) != len(set(permissions)):
        raise ProfileError("Повторяется разрешение профиля доступа")

    profiles = data["dossier"]["accessProfiles"]
    legacy_rank_index = rank["legacyIndex"]
    access = rank_access_profile(data, rank)
    if access is None:
        if len(profiles) >= 256:
            raise ProfileError("Достигнут предел профилей доступа")
        access_id = f"access.rank.{legacy_rank_index}"
        used = {item["id"] for item in profiles}
        suffix = 2
        candidate = access_id
        while candidate in used:
            candidate = f"{access_id}.{suffix}"
            suffix += 1
        access = {
            "id": candidate,
            "name": name,
            "legacyRankIndex": legacy_rank_index,
            "permissions": [],
        }
        profiles.append(access)
    access["rankId"] = rank["id"]
    access["name"] = name
    access["permissions"] = list(permissions)
    data["dossier"]["permissionMigration"] = "customized"
    return validate_profile(data)


def validate_wallet_currency(label: object) -> str:
    if (not isinstance(label, str) or not 1 <= len(label) <= 16 or not label.strip(" ")
            or any(ord(ch) < 32 or 127 <= ord(ch) <= 159 or 0xD800 <= ord(ch) <= 0xDFFF for ch in label)):
        raise ProfileError("Название валюты должно содержать от 1 до 16 символов без управляющих знаков")
    return label


def currency_wire(label: str, forms=None) -> str:
    label = validate_wallet_currency(label)
    if forms is None:
        return label
    if not isinstance(forms, list) or len(forms) != 2:
        raise ProfileError("Укажите обе формы валюты для 2 и 5 единиц")
    words = [label, *(validate_wallet_currency(name) for name in forms)]
    if any("|" in name for name in words):
        raise ProfileError("Формы валюты не должны содержать знак |")
    return "HORIZON_FORMS_V1|" + "|".join(words)


def set_wallet_options(profile: object, enabled: bool, currency_label: str = "КР",
                      decimal_places: int = 0, *, starting_balance: int = 0,
                      apply_starting_balance: bool = False, currency_forms=None) -> dict:
    """Set profile wallet visibility/configuration without touching device funds."""
    data = copy.deepcopy(profile)
    if not isinstance(data, dict):
        raise ProfileError("Профиль должен быть JSON-объектом")
    data["wallet"] = {
        "enabled": enabled,
        "currencyLabel": currency_label,
        "decimalPlaces": decimal_places,
        "startingBalance": starting_balance,
        "applyStartingBalance": apply_starting_balance,
    }
    if currency_forms is not None:
        data["wallet"]["currencyForms"] = copy.deepcopy(currency_forms)
    return validate_profile(data)
def validate_point_types(names):
    if not isinstance(names, list) or len(names) != 5:
        raise ProfileError("Нужно пять постоянных кодов типов точек")
    keys = set()
    for value in names:
        if value is None:
            continue
        if (not isinstance(value, str) or not value or value.strip() != value or "|" in value or
                any(ord(c) < 32 or 127 <= ord(c) <= 159 or 0xd800 <= ord(c) <= 0xdfff or
                    c in "\u2028\u2029" for c in value) or len(value.encode("utf-8")) > 48):
            raise ProfileError("Название типа должно занимать до 48 байт UTF-8 без разделителей")
        if value.casefold() in keys:
            raise ProfileError("Названия типов точек должны различаться")
        keys.add(value.casefold())
    if not keys:
        raise ProfileError("Оставьте хотя бы один тип точки")
    return names


def validate_profile(profile: object) -> dict:
    if not isinstance(profile,dict): raise ProfileError("Профиль должен быть JSON-объектом")
    required={"schemaVersion","profileId","name","profileState","ui","themes","dossier","boot","network"}
    if "pointTypes" in profile:
        validate_point_types(profile["pointTypes"])
    missing=required-profile.keys()
    if missing: raise ProfileError("Не хватает обязательных полей: "+", ".join(sorted(missing)))
    if not isinstance(profile.get("schemaVersion"),int) or isinstance(profile.get("schemaVersion"),bool) or profile["schemaVersion"]!=1:
        raise ProfileError("Неподдерживаемая версия схемы профиля")
    pid=profile.get("profileId")
    if not isinstance(pid,str) or not PROFILE_ID_RE.fullmatch(pid): raise ProfileError("Некорректный profileId")
    if not isinstance(profile.get("name"),str) or not profile["name"].strip() or len(profile["name"])>80:
        raise ProfileError("Название профиля должно содержать от 1 до 80 символов")
    state=profile.get("profileState")
    if not isinstance(state,str) or state not in {"baseline","draft","ready"}:
        raise ProfileError("Некорректное состояние профиля")
    ui=profile.get("ui")
    if not isinstance(ui,dict) or ui.get("fixedOsSection")!=FIXED_OS_SECTION:
        raise ProfileError("Фиксированный раздел «Настройки» изменён или отсутствует")
    typography = ui.get("typography", {})
    if not isinstance(typography, dict) or set(typography) - {"fontFamily"}:
        raise ProfileError("Некорректные параметры типографики профиля")
    font_family = typography.get("fontFamily", "dejavu-sans-mono")
    if not isinstance(font_family, str) or font_family not in PROFILE_FONT_FAMILIES:
        raise ProfileError("Неизвестный шрифт профиля")
    if ui.get("menuIconSet", "legacy") not in MENU_ICON_SETS:
        raise ProfileError("Неизвестный набор значков главного меню")
    sections=ui.get("homeSections")
    if not isinstance(sections,list) or not sections or len(sections)>32:
        raise ProfileError("В профиле должен быть от одного до 32 разделов главного меню")
    ids,positions=set(),set()
    for section in sections:
        if not isinstance(section,dict): raise ProfileError("Некорректный раздел главного меню")
        sid,pos=section.get("id"),section.get("position")
        if not isinstance(sid,str) or not re.fullmatch(r"[a-z][a-z0-9._-]{1,63}",sid) or sid=="os.settings": raise ProfileError("Системный раздел нельзя добавлять в редактируемое меню")
        if sid in ids: raise ProfileError(f"Повторяется ID раздела: {sid}")
        if not isinstance(pos,int) or isinstance(pos,bool) or not 0<=pos<=31 or pos==6:
            raise ProfileError(f"Некорректная или зарезервированная позиция раздела {sid}")
        if pos in positions: raise ProfileError(f"Повторяется позиция меню: {pos}")
        if not isinstance(section.get("label"),str) or not section["label"].strip() or len(section["label"])>48: raise ProfileError(f"У раздела {sid} некорректное название")
        if not isinstance(section.get("icon"),str) or len(section["icon"])>48: raise ProfileError(f"У раздела {sid} некорректная иконка")
        ids.add(sid); positions.add(pos)
    themes=profile.get("themes")
    if not isinstance(themes,list) or not themes or len(themes)>64:
        raise ProfileError("Профиль должен содержать от одной до 64 тем")
    theme_ids=[]
    required_colors={"bg","panel","panel2","border","accent","accentText","text","textDim",
                     "incoming","outgoing","danger","ok","headerBg","tileEnd"}
    for theme in themes:
        if not isinstance(theme,dict): raise ProfileError("Некорректная запись темы")
        tid,name,variants=theme.get("id"),theme.get("name"),theme.get("variants")
        if not isinstance(tid,str) or not re.fullmatch(r"[a-z][a-z0-9._-]{1,63}",tid):
            raise ProfileError("Некорректный ID темы")
        if not isinstance(name,str) or not name.strip() or len(name)>48:
            raise ProfileError("Некорректное название темы")
        if tid in theme_ids: raise ProfileError("Повторяется ID темы")
        if not isinstance(variants,dict) or not variants or len(variants)>16:
            raise ProfileError(f"У темы {tid} должно быть от одного до 16 вариантов палитры")
        for variant_name,palette in variants.items():
            if not isinstance(variant_name,str) or not isinstance(palette,dict) or not required_colors.issubset(palette):
                raise ProfileError(f"Некорректная палитра {tid}/{variant_name}")
            for color_name,color in palette.items():
                if color_name in required_colors or color_name in {"dangerText","dangerFg"}:
                    if not isinstance(color,str) or not re.fullmatch(r"#[0-9a-fA-F]{6}",color):
                        raise ProfileError(f"Некорректный цвет {tid}/{variant_name}/{color_name}")
        if theme.get("defaultVariant") is not None and (
            not isinstance(theme["defaultVariant"],str) or theme["defaultVariant"] not in variants
        ):
            raise ProfileError(f"Вариант темы по умолчанию отсутствует: {tid}")
        theme_ids.append(tid)
    default_theme=ui.get("defaultThemeId")
    if default_theme is not None and not isinstance(default_theme,str):
        raise ProfileError("Некорректный ID темы по умолчанию")
    if default_theme and default_theme not in theme_ids: raise ProfileError("Тема по умолчанию отсутствует в списке тем")
    if default_theme:
        selected_theme=next(theme for theme in themes if theme["id"]==default_theme)
        default_variant=ui.get("defaultThemeVariant")
        if default_variant is not None and (
            not isinstance(default_variant,str) or default_variant not in selected_theme["variants"]
        ):
            raise ProfileError("Вариант темы по умолчанию отсутствует в выбранной теме")
    dossier=profile.get("dossier")
    if not isinstance(dossier,dict): raise ProfileError("Некорректное досье профиля")
    defaults=dossier.get("defaults")
    if not isinstance(defaults,dict): raise ProfileError("Отсутствуют значения досье по умолчанию")
    for key in ("callsign","characterName"):
        value=defaults.get(key)
        if not isinstance(value,str) or len(value)>39:
            raise ProfileError(f"dossier.defaults.{key} должен быть строкой не длиннее 39 символов")
    rank_options=dossier.get("rankOptions")
    group_options=dossier.get("groupOptions")
    if (not isinstance(rank_options,list) or len(rank_options)>256 or
        not isinstance(group_options,list) or len(group_options)>15):
        raise ProfileError("Список званий ограничен 256 записями, список групп — 15")
    def validate_options(options, kind):
        ids, labels, indices, tags = set(), set(), set(), set()
        for item in options:
            if not isinstance(item,dict): raise ProfileError(f"Некорректная запись {kind}")
            oid, label, legacy = item.get("id"), item.get("label"), item.get("legacyIndex")
            if not isinstance(oid,str) or not re.fullmatch(r"[a-z][a-z0-9._-]{1,63}",oid):
                raise ProfileError(f"Некорректный ID {kind}")
            if not isinstance(label,str) or not label.strip() or len(label)>48:
                raise ProfileError(f"Некорректное название {kind}")
            if not isinstance(legacy,int) or isinstance(legacy,bool) or not 0<=legacy<=255:
                raise ProfileError(f"Некорректный legacyIndex {kind}")
            if oid in ids or label.casefold() in labels or legacy in indices:
                raise ProfileError(f"Повторяется ID, название или legacyIndex: {kind}")
            ids.add(oid); labels.add(label.casefold()); indices.add(legacy)
            if kind=="подразделения":
                tag=item.get("tag")
                if not isinstance(tag,str) or len(tag)>12 or not tag.strip():
                    raise ProfileError("Некорректный короткий тег подразделения")
                if tag.casefold() in tags: raise ProfileError("Повторяется короткий тег подразделения")
                tags.add(tag.casefold())
        return ids, indices
    rank_ids, rank_indices = validate_options(rank_options,"звания")
    group_ids, _group_indices = validate_options(group_options,"подразделения")
    rank_default=defaults.get("rankId","")
    group_default=defaults.get("groupId","")
    if not isinstance(rank_default,str) or (rank_default and rank_default not in rank_ids):
        raise ProfileError("Звание по умолчанию отсутствует в списке званий")
    if not isinstance(group_default,str) or (group_default and group_default not in group_ids):
        raise ProfileError("Подразделение по умолчанию отсутствует в списке подразделений")
    access_profiles=dossier.get("accessProfiles")
    if not isinstance(access_profiles,list) or len(access_profiles)>256:
        raise ProfileError("Список профилей доступа должен содержать не более 256 записей")
    access_ids=set()
    access_rank_indices=set()
    rank_id_by_index={item["legacyIndex"]: item["id"] for item in rank_options}
    for access in access_profiles:
        if not isinstance(access,dict): raise ProfileError("Некорректный профиль доступа")
        aid=access.get("id"); legacy=access.get("legacyRankIndex"); permissions=access.get("permissions")
        if not isinstance(aid,str) or not re.fullmatch(r"[a-z][a-z0-9._-]{1,95}",aid) or aid in access_ids:
            raise ProfileError("Некорректный или повторяющийся ID профиля доступа")
        if not isinstance(legacy,int) or isinstance(legacy,bool) or legacy not in rank_indices:
            raise ProfileError("Профиль доступа ссылается на отсутствующее звание")
        if "rankId" in access and access["rankId"] != rank_id_by_index[legacy]:
            raise ProfileError("ID ранга и legacyRankIndex профиля доступа не совпадают")
        if legacy in access_rank_indices:
            raise ProfileError("Для одного звания задано несколько профилей доступа")
        access_rank_indices.add(legacy)
        if not isinstance(permissions,list):
            raise ProfileError("Некорректный список разрешений профиля доступа")
        if any(not isinstance(permission,str) or
               not re.fullmatch(r"[a-z][a-z0-9._-]{1,95}",permission)
               for permission in permissions):
            raise ProfileError("Некорректный идентификатор разрешения")
        if len(permissions)>128:
            raise ProfileError("В профиле доступа слишком много разрешений")
        if len(permissions)!=len(set(permissions)):
            raise ProfileError("Повторяется разрешение профиля доступа")
        access_ids.add(aid)
    migration=dossier.get("permissionMigration")
    if not isinstance(migration,str) or migration not in {"not-audited","mapped","customized"}:
        raise ProfileError("Некорректный статус миграции разрешений")
    boot=profile.get("boot")
    if not isinstance(boot,dict) or not isinstance(boot.get("profileName"),str) or not boot["profileName"].strip():
        raise ProfileError("Некорректные параметры загрузочного экрана")
    if len(boot["profileName"])>80 or not ("logoAsset" in boot):
        raise ProfileError("Некорректное название или ссылка на логотип загрузочного экрана")
    if boot["logoAsset"] is not None and not isinstance(boot["logoAsset"],str):
        raise ProfileError("logoAsset должен быть строкой или null")
    if "logoEnabled" in boot and type(boot["logoEnabled"]) is not bool:
        raise ProfileError("Включение логотипа должно быть логическим значением")
    if boot.get("backgroundColor") is not None and not re.fullmatch(r"#[0-9a-fA-F]{6}",str(boot["backgroundColor"])):
        raise ProfileError("Некорректный цвет фона загрузочного экрана")
    network=profile.get("network")
    if not isinstance(network,dict) or not isinstance(network.get("initialSetup"),dict): raise ProfileError("Некорректные начальные сетевые настройки")
    initial=network["initialSetup"]
    for key in ("regionCode","hopLimit","txEnabled","nodeRoleCode"):
        if key not in initial: raise ProfileError(f"В initialSetup отсутствует {key}")
    region, hops, tx, role = (initial[k] for k in ("regionCode","hopLimit","txEnabled","nodeRoleCode"))
    if region is not None and (not isinstance(region,int) or isinstance(region,bool) or not 0 <= region <= 255):
        raise ProfileError("regionCode должен быть числом 0..255 или null")
    if hops is not None and (not isinstance(hops,int) or isinstance(hops,bool) or not 1 <= hops <= 7):
        raise ProfileError("hopLimit должен быть числом 1..7 или null")
    if tx is not None and not isinstance(tx,bool):
        raise ProfileError("txEnabled должен быть boolean или null")
    if role is not None and (not isinstance(role,int) or isinstance(role,bool) or not 0 <= role <= 255):
        raise ProfileError("nodeRoleCode должен быть числом 0..255 или null")
    assignments=network.get("chatChannelAssignments")
    if not isinstance(assignments,dict):
        raise ProfileError("Отсутствуют назначения каналов чатов")
    for key in ("general","group","announcements"):
        value=assignments.get(key)
        if not isinstance(value,int) or isinstance(value,bool) or not 0 <= value <= 7:
            raise ProfileError(f"Некорректный индекс канала: {key}")
    channels=network.get("channels")
    if not isinstance(channels,list) or len(channels)>8:
        raise ProfileError("Список каналов должен содержать не более восьми записей")
    channel_indices=set()
    for channel in channels:
        if not isinstance(channel,dict): raise ProfileError("Некорректная запись радиоканала")
        index,name,role,key_mode=(channel.get(k) for k in ("index","name","role","keyMode"))
        if not isinstance(index,int) or isinstance(index,bool) or not 0<=index<=7 or index in channel_indices:
            raise ProfileError("Некорректный или повторяющийся индекс радиоканала")
        if not isinstance(name,str) or len(name)>31:
            raise ProfileError("Некорректное имя радиоканала")
        if not isinstance(role,str) or role not in {"primary","secondary","disabled"}:
            raise ProfileError("Некорректная роль радиоканала")
        if not isinstance(key_mode,str) or key_mode not in {"none","default","simple","custom","preserve-device"}:
            raise ProfileError("Некорректный режим ключа радиоканала")
        simple_index=channel.get("simpleKeyIndex")
        if simple_index is not None and (
            not isinstance(simple_index,int) or isinstance(simple_index,bool) or not 0<=simple_index<=11
        ):
            raise ProfileError("Некорректный индекс простого ключа радиоканала")
        if channel.get("secretRef") is not None and not isinstance(channel["secretRef"],str):
            raise ProfileError("secretRef должен быть строкой")
        channel_indices.add(index)
    assets=profile.get("assets",[])
    if not isinstance(assets,list) or len(assets)>256:
        raise ProfileError("Список ресурсов должен содержать не более 256 записей")
    asset_ids, asset_paths=set(),set()
    for asset in assets:
        if not isinstance(asset,dict): raise ProfileError("Некорректная запись ресурса")
        aid, path, media=asset.get("id"),asset.get("path"),asset.get("mediaType")
        if not isinstance(aid,str) or not aid or aid in asset_ids:
            raise ProfileError("Некорректный или повторяющийся ID ресурса")
        if not isinstance(path,str): raise ProfileError("У ресурса отсутствует относительный путь")
        safe_path=_safe_asset_name(path)
        if safe_path.casefold() in asset_paths: raise ProfileError("Повторяется путь ресурса")
        if not isinstance(media,str) or not media or len(media)>127:
            raise ProfileError("Некорректный mediaType ресурса")
        digest=asset.get("sha256")
        if digest is not None and (not isinstance(digest,str) or not re.fullmatch(r"[a-fA-F0-9]{64}",digest)):
            raise ProfileError("Некорректная контрольная сумма ресурса")
        asset_ids.add(aid); asset_paths.add(safe_path.casefold())
    forbidden={"board","boardId","diagonal","displayDiagonal","panelId","targetBoard"}
    def scan(value,path="$",depth=0):
        if depth>64: raise ProfileError("Слишком глубокая вложенность профиля")
        if isinstance(value,dict):
            for key,child in value.items():
                if key in forbidden: raise ProfileError(f"Профиль не должен зависеть от оборудования: {path}.{key}")
                scan(child,f"{path}.{key}",depth+1)
        elif isinstance(value,list):
            for i,child in enumerate(value): scan(child,f"{path}[{i}]",depth+1)
    wallet=profile.get("wallet", {})
    if not isinstance(wallet,dict) or set(wallet)-{"enabled","currencyLabel","currencyForms","decimalPlaces","startingBalance","applyStartingBalance"}:
        raise ProfileError("Некорректные параметры кошелька профиля")
    enabled=wallet.get("enabled",False)
    currency_label=wallet.get("currencyLabel","КР")
    decimal_places=wallet.get("decimalPlaces",0)
    if not isinstance(enabled,bool):
        raise ProfileError("wallet.enabled должен быть boolean")
    if "currencyForms" in wallet and wallet["currencyForms"] is None:
        raise ProfileError("Не заданы формы валюты")
    currency_wire(currency_label, wallet.get("currencyForms"))
    if type(decimal_places) is not int or decimal_places != 0:
        raise ProfileError("Кошелёк поддерживает только целые суммы")
    starting_balance = wallet.get("startingBalance", 0)
    if type(starting_balance) is not int or not 0 <= starting_balance <= (1 << 63) - 1:
        raise ProfileError("Стартовый баланс должен быть целым числом от 0 до 9223372036854775807")
    if type(wallet.get("applyStartingBalance", False)) is not bool:
        raise ProfileError("wallet.applyStartingBalance должен быть boolean")
    scan(profile)
    return copy.deepcopy(profile)
def load_profile(path: str|Path)->dict:
    try:
        raw=Path(path).read_bytes()
        if len(raw)>MAX_PROFILE_BYTES: raise ProfileError("Файл профиля слишком большой")
        data=json.loads(raw.decode("utf-8"))
    except (OSError,UnicodeError,json.JSONDecodeError,RecursionError) as exc: raise ProfileError(f"Не удалось прочитать профиль: {exc}") from exc
    return validate_profile(data)
def builtin_profiles(repo_root: str|Path|None=None)->list[dict]:
    if repo_root is not None:
        root=Path(repo_root)
    elif getattr(sys,"_MEIPASS",None):
        # PyInstaller one-file extracts bundled profile data into _MEIPASS.
        root=Path(sys._MEIPASS)
    else:
        root=Path(__file__).resolve().parents[2]
    profiles=[load_profile(p) for p in sorted((root/"profiles"/"builtin").glob("*.json"))]
    if not {"builtin.hermes","builtin.horizon"}.issubset({p["profileId"] for p in profiles}):
        raise ProfileError("Не найдены встроенные профили Hermes и Horizon")
    return profiles
def list_custom_profiles(directory: str|Path)->list[dict]:
    root=Path(directory)
    if not root.exists(): return []
    return [load_profile(path) for path in sorted(root.glob("*.json")) if path.is_file()]

def save_profile(profile:dict,path:str|Path)->Path:
    """Atomically save an editable custom profile as JSON."""
    profile=validate_profile(profile); path=Path(path)
    if path.suffix.lower()!=".json": path=path.with_suffix(".json")
    path.parent.mkdir(parents=True,exist_ok=True)
    data=(json.dumps(profile,ensure_ascii=False,indent=2,sort_keys=True)+"\n").encode("utf-8")
    if len(data)>MAX_PROFILE_BYTES: raise ProfileError("Файл профиля превышает допустимый размер")
    fd,tmp=tempfile.mkstemp(prefix=path.name+".",suffix=".tmp",dir=path.parent)
    try:
        with os.fdopen(fd,"wb") as stream:
            stream.write(data); stream.flush(); os.fsync(stream.fileno())
        os.replace(tmp,path)
    except Exception:
        try: os.unlink(tmp)
        except OSError: pass
        raise
    return path

def delete_custom_profile(path:str|Path,custom_directory:str|Path)->None:
    """Delete only a direct child of the explicitly selected custom-profile folder."""
    root=Path(custom_directory).resolve()
    target=Path(path).resolve()
    if target.parent!=root or target.suffix.lower()!=".json":
        raise ProfileError("Удалять можно только JSON-профили из каталога пользовательских профилей")
    if not target.is_file(): raise ProfileError("Пользовательский профиль не найден")
    target.unlink()

def _safe_asset_name(name: str)->str:
    if not isinstance(name,str) or not name or len(name)>1024:
        raise ProfileError("Некорректная длина пути ресурса")
    p=PurePosixPath(name)
    if p.is_absolute() or not p.parts or "\\" in name:
        raise ProfileError(f"Небезопасный путь ресурса: {name}")
    reserved={"CON","PRN","AUX","NUL",*(f"COM{i}" for i in range(1,10)),*(f"LPT{i}" for i in range(1,10))}
    for part in p.parts:
        if (part in {"",".",".."} or part.endswith(("."," ")) or
            any(ord(char)<32 or char in '<>:"|?*' for char in part) or
            part.split(".",1)[0].upper() in reserved):
            raise ProfileError(f"Небезопасный путь ресурса: {name}")
    return p.as_posix()
def export_profile(profile:dict,output:str|Path,asset_root:str|Path|None=None)->Path:
    profile=validate_profile(profile); output=Path(output)
    if output.suffix.lower()!=PROFILE_EXTENSION: output=output.with_suffix(PROFILE_EXTENSION)
    root=Path(asset_root).resolve() if asset_root else None
    profile_bytes=(json.dumps(profile,ensure_ascii=False,indent=2,sort_keys=True)+"\n").encode("utf-8")
    if len(profile_bytes)>MAX_PROFILE_BYTES: raise ProfileError("Файл профиля превышает допустимый размер")
    entries={"profile.json":profile_bytes}
    total_size=len(profile_bytes)
    for asset in profile.get("assets",[]):
        rel=_safe_asset_name(asset["path"]); name="assets/"+rel
        if name.casefold() in {entry.casefold() for entry in entries}:
            raise ProfileError(f"Повторяется ресурс: {rel}")
        if root is None: raise ProfileError(f"Для экспорта ресурса {rel} не задан каталог ресурсов")
        source=(root/rel).resolve()
        if root not in source.parents: raise ProfileError(f"Ресурс выходит за пределы каталога: {rel}")
        if output.resolve()==source:
            raise ProfileError("Нельзя записывать пакет поверх одного из исходных ресурсов")
        try: data=source.read_bytes()
        except OSError as exc: raise ProfileError(f"Не удалось прочитать ресурс {rel}: {exc}") from exc
        if len(data)>MAX_ASSET_BYTES: raise ProfileError(f"Ресурс слишком большой: {rel}")
        total_size+=len(data)
        if total_size>MAX_PACKAGE_BYTES: raise ProfileError("Суммарный размер ресурсов превышает лимит пакета")
        digest=hashlib.sha256(data).hexdigest()
        if asset.get("sha256") and asset["sha256"].lower()!=digest: raise ProfileError(f"SHA-256 ресурса не совпадает: {rel}")
        entries[name]=data
    output.parent.mkdir(parents=True,exist_ok=True)
    fd,tmp=tempfile.mkstemp(prefix=output.name+".",suffix=".tmp",dir=output.parent)
    os.close(fd)
    try:
        with zipfile.ZipFile(tmp,"w",compression=zipfile.ZIP_DEFLATED) as z:
            for name,data in entries.items(): z.writestr(name,data)
        with open(tmp,"rb+") as stream:
            stream.flush(); os.fsync(stream.fileno())
        os.replace(tmp,output)
    except Exception:
        try: os.unlink(tmp)
        except OSError: pass
        raise
    return output
def import_profile(package:str|Path,destination:str|Path)->dict:
    """Validate a .hprofile completely, then atomically install its files.

    The destination must not already exist. Extraction is staged beside it so
    a failed write cannot leave a half-imported profile tree.
    """
    try:
        with zipfile.ZipFile(package,"r") as z:
            infos=z.infolist()
            if len(infos)>512: raise ProfileError("В архиве слишком много файлов")
            if sum(i.file_size for i in infos)>MAX_PACKAGE_BYTES: raise ProfileError("Архив профиля превышает допустимый размер")
            payloads={}
            folded_names=set()
            for info in infos:
                if info.is_dir():
                    continue
                name=_safe_asset_name(info.filename)
                if name.casefold() in folded_names: raise ProfileError(f"В архиве повторяется файл с учётом регистра: {name}")
                if name=="profile.json" and info.file_size>MAX_PROFILE_BYTES: raise ProfileError("Файл профиля слишком большой")
                if info.file_size>MAX_ASSET_BYTES and name!="profile.json": raise ProfileError(f"Ресурс слишком большой: {name}")
                if name!="profile.json" and not name.startswith("assets/"): raise ProfileError(f"Неизвестный файл в архиве: {name}")
                payloads[name]=z.read(info)
                folded_names.add(name.casefold())
    except (OSError,zipfile.BadZipFile,RuntimeError,EOFError,NotImplementedError) as exc:
        raise ProfileError(f"Не удалось открыть пакет профиля: {exc}") from exc
    if "profile.json" not in payloads: raise ProfileError("В архиве отсутствует profile.json")
    try: profile=validate_profile(json.loads(payloads["profile.json"].decode("utf-8")))
    except (UnicodeError,json.JSONDecodeError,RecursionError) as exc: raise ProfileError(f"Некорректный profile.json: {exc}") from exc
    declared={"assets/"+_safe_asset_name(a["path"]):a for a in profile.get("assets",[])}
    if set(payloads)-{"profile.json"}!=set(declared): raise ProfileError("Состав ресурсов архива не совпадает с профилем")
    for name,asset in declared.items():
        digest=hashlib.sha256(payloads[name]).hexdigest()
        if asset.get("sha256") and asset["sha256"].lower()!=digest: raise ProfileError(f"SHA-256 ресурса не совпадает: {name}")
    destination=Path(destination)
    destination.parent.mkdir(parents=True,exist_ok=True)
    if destination.exists(): raise ProfileError("Каталог назначения уже существует; выбери новый пустой путь")
    staging=Path(tempfile.mkdtemp(prefix=destination.name+".import-",dir=destination.parent))
    try:
        root=staging.resolve()
        for name,data in payloads.items():
            target=staging/name
            target.parent.mkdir(parents=True,exist_ok=True)
            resolved=target.resolve()
            if root not in resolved.parents:
                raise ProfileError(f"Путь импорта выходит за пределы каталога: {name}")
            target.write_bytes(data)
        os.replace(staging,destination)
    except Exception:
        shutil.rmtree(staging,ignore_errors=True)
        raise
    return profile
