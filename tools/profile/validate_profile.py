#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Validate Horizon OS product profiles before packaging or deployment.

This is the host-side semantic validator for the v1 JSON Schema. It uses only
the Python standard library so it can also run in the field-service package.
"""
from __future__ import annotations

import argparse
import base64
import hashlib
import binascii
import json
import re
import sys
from pathlib import Path, PurePosixPath

PROFILE_ID = re.compile(r"^[a-z0-9][a-z0-9._-]{1,63}$")
ITEM_ID = re.compile(r"^[a-z0-9][a-z0-9._-]{1,47}$")
COLOR = re.compile(r"^#[0-9A-Fa-f]{6}$")
EXPECTED_SECTIONS = {
    "general_chat", "group_chat", "announcements", "contacts",
    "open_chats", "dossier", "map",
}
REQUIRED_COLORS = {
    "bg", "panel", "panel2", "border", "accent", "accentText",
    "text", "textDim", "incoming", "outgoing", "danger", "ok",
    "headerBg", "tileEnd",
}


def _unique_ids(items, field, where, errors):
    seen = set()
    for index, item in enumerate(items):
        if not isinstance(item, dict):
            errors.append(f"{where}[{index}] must be an object")
            continue
        value = item.get(field)
        if not isinstance(value, str) or not ITEM_ID.fullmatch(value):
            errors.append(f"{where}[{index}].{field} is not a valid stable ID")
        elif value in seen:
            errors.append(f"{where} contains duplicate {field}: {value}")
        else:
            seen.add(value)
    return seen


def _unique_wire_codes(items, where, errors):
    seen = set()
    for index, item in enumerate(items):
        if not isinstance(item, dict):
            continue
        code = item.get("wireCode")
        if type(code) is not int or not 0 <= code <= 255:
            errors.append(f"{where}[{index}].wireCode must be an integer in 0..255")
        elif code in seen:
            errors.append(f"{where} contains duplicate wireCode: {code}")
        else:
            seen.add(code)
    return seen


def validate_profile(profile: object) -> list[str]:
    errors: list[str] = []
    if not isinstance(profile, dict):
        return ["profile root must be an object"]

    if profile.get("schemaVersion") != 1:
        errors.append("schemaVersion must be 1")
    profile_id = profile.get("id")
    if not isinstance(profile_id, str) or not PROFILE_ID.fullmatch(profile_id):
        errors.append("id is not a valid profile ID")
    if type(profile.get("revision")) is not int or profile["revision"] < 1:
        errors.append("revision must be a positive integer")

    branding = profile.get("branding")
    if not isinstance(branding, dict) or not isinstance(branding.get("displayName"), str) or not branding["displayName"].strip():
        errors.append("branding.displayName is required")

    navigation = profile.get("navigation")
    if not isinstance(navigation, dict):
        errors.append("navigation must be an object")
        navigation = {}
    if navigation.get("settingsPosition") != 6:
        errors.append("navigation.settingsPosition must be 6; Settings is reserved by Horizon OS")
    sections = navigation.get("sections")
    if not isinstance(sections, list) or len(sections) != 7:
        errors.append("navigation.sections must contain exactly the seven configurable OS sections")
    else:
        section_ids = [s.get("id") for s in sections if isinstance(s, dict)]
        if len(section_ids) != 7 or set(section_ids) != EXPECTED_SECTIONS:
            errors.append("navigation.sections must contain each configurable section exactly once; do not add Settings")
        for index, section in enumerate(sections):
            if not isinstance(section, dict):
                continue
            if not isinstance(section.get("label"), str) or not section["label"].strip():
                errors.append(f"navigation.sections[{index}].label cannot be empty")
            if section.get("iconId") != section.get("id"):
                errors.append(f"navigation.sections[{index}].iconId must match its fixed OS icon identity")

    themes = profile.get("themes")
    if not isinstance(themes, list) or not 1 <= len(themes) <= 32:
        errors.append("themes must contain between 1 and 32 entries")
        themes = []
    theme_ids = _unique_ids(themes, "id", "themes", errors)
    for index, theme in enumerate(themes):
        if not isinstance(theme, dict):
            continue
        if not isinstance(theme.get("name"), str) or not theme["name"].strip():
            errors.append(f"themes[{index}].name is required")
        colors = theme.get("colors")
        if not isinstance(colors, dict):
            errors.append(f"themes[{index}].colors must be an object")
            continue
        missing = REQUIRED_COLORS - set(colors)
        if missing:
            errors.append(f"themes[{index}] missing colors: {', '.join(sorted(missing))}")
        for key, value in colors.items():
            if key not in REQUIRED_COLORS | {"dangerText", "dangerFg"} or not isinstance(value, str) or not COLOR.fullmatch(value):
                errors.append(f"themes[{index}].colors.{key} must be a #RRGGBB color token")
    if profile.get("activeThemeId") not in theme_ids:
        errors.append("activeThemeId must reference an existing theme")

    dossier = profile.get("dossier")
    if not isinstance(dossier, dict):
        errors.append("dossier must be an object")
        dossier = {}
    ranks = dossier.get("rankProfiles")
    if not isinstance(ranks, list) or not 1 <= len(ranks) <= 8:
        errors.append("dossier.rankProfiles must contain 1..8 access profiles")
        ranks = []
    rank_ids = _unique_ids(ranks, "id", "dossier.rankProfiles", errors)
    _unique_wire_codes(ranks, "dossier.rankProfiles", errors)
    for index, rank in enumerate(ranks):
        if not isinstance(rank, dict):
            continue
        if not isinstance(rank.get("label"), str) or not rank["label"].strip():
            errors.append(f"dossier.rankProfiles[{index}].label is required")
        if type(rank.get("level")) is not int or not 0 <= rank["level"] <= 7:
            errors.append(f"dossier.rankProfiles[{index}].level must be 0..7")
        permissions = rank.get("permissions")
        if not isinstance(permissions, list) or any(not isinstance(p, str) or not p for p in permissions):
            errors.append(f"dossier.rankProfiles[{index}].permissions must be an array of permission IDs")
        elif len(permissions) != len(set(permissions)):
            errors.append(f"dossier.rankProfiles[{index}].permissions contains duplicates")

    groups = dossier.get("groups")
    if not isinstance(groups, list) or not 1 <= len(groups) <= 16:
        errors.append("dossier.groups must contain 1..16 entries")
        groups = []
    group_ids = _unique_ids(groups, "id", "dossier.groups", errors)
    _unique_wire_codes(groups, "dossier.groups", errors)
    for index, group in enumerate(groups):
        if isinstance(group, dict):
            if not isinstance(group.get("name"), str) or not group["name"].strip():
                errors.append(f"dossier.groups[{index}].name is required")
            if not isinstance(group.get("networkTag"), str):
                errors.append(f"dossier.groups[{index}].networkTag must be a string")

    poi_types = dossier.get("poiTypes")
    if not isinstance(poi_types, list) or not 1 <= len(poi_types) <= 8:
        errors.append("dossier.poiTypes must contain 1..8 entries")
        poi_types = []
    _unique_ids(poi_types, "id", "dossier.poiTypes", errors)
    _unique_wire_codes(poi_types, "dossier.poiTypes", errors)

    defaults = dossier.get("defaultPlayer")
    if not isinstance(defaults, dict):
        errors.append("dossier.defaultPlayer is required")
        defaults = {}
    if defaults.get("rankProfileId") not in rank_ids:
        errors.append("dossier.defaultPlayer.rankProfileId must reference an existing access profile")
    if defaults.get("groupId") not in group_ids:
        errors.append("dossier.defaultPlayer.groupId must reference an existing group")
    if not isinstance(defaults.get("characterName"), str) or not isinstance(defaults.get("callsign"), str) or not defaults.get("callsign", "").strip():
        errors.append("dossier.defaultPlayer characterName/callsign are invalid")
    editable = defaults.get("editableOnDevice")
    editable_keys = {"characterName", "callsign", "rankProfile", "group"}
    if not isinstance(editable, dict) or set(editable) != editable_keys or any(type(v) is not bool for v in editable.values()):
        errors.append("dossier.defaultPlayer.editableOnDevice must define four boolean editability flags")

    network = profile.get("network")
    if not isinstance(network, dict):
        errors.append("network must be an object")
        network = {}
    for key, low, high in (("regionCode", 0, 255), ("modemPresetCode", 0, 7)):
        value = network.get(key)
        if type(value) is not int or not low <= value <= high:
            errors.append(f"network.{key} must be an integer in {low}..{high}")
    bindings = network.get("channelBindings")
    if not isinstance(bindings, dict) or set(bindings) != {"general", "group", "announcements"}:
        errors.append("network.channelBindings must define general, group, and announcements")
    else:
        for key, value in bindings.items():
            if type(value) is not int or not 0 <= value <= 7:
                errors.append(f"network.channelBindings.{key} must be a channel index 0..7")
    channels = network.get("channels")
    if not isinstance(channels, list) or len(channels) > 8:
        errors.append("network.channels must be an array of at most eight channels")
        channels = []
    channel_indexes = set()
    for index, channel in enumerate(channels):
        if not isinstance(channel, dict):
            errors.append(f"network.channels[{index}] must be an object")
            continue
        slot = channel.get("index")
        if type(slot) is not int or not 0 <= slot <= 7:
            errors.append(f"network.channels[{index}].index must be 0..7")
        elif slot in channel_indexes:
            errors.append(f"network.channels has duplicate index {slot}")
        else:
            channel_indexes.add(slot)
        if channel.get("role") not in {"disabled", "primary", "secondary"}:
            errors.append(f"network.channels[{index}].role is invalid")
        if not isinstance(channel.get("name"), str):
            errors.append(f"network.channels[{index}].name must be a string")
        psk = channel.get("pskBase64")
        if psk is not None:
            try:
                base64.b64decode(psk, validate=True)
            except (binascii.Error, ValueError, TypeError):
                errors.append(f"network.channels[{index}].pskBase64 is not valid base64")
        if type(channel.get("editableOnDevice")) is not bool:
            errors.append(f"network.channels[{index}].editableOnDevice must be boolean")
    network_editable = network.get("editableOnDevice")
    if not isinstance(network_editable, dict) or set(network_editable) != {"region", "modemPreset", "channelBindings"} or any(type(v) is not bool for v in network_editable.values()):
        errors.append("network.editableOnDevice must define region, modemPreset, channelBindings booleans")

    startup = profile.get("startup")
    if not isinstance(startup, dict):
        errors.append("startup must be an object")
        startup = {}
    if not isinstance(startup.get("title"), str) or not startup["title"].strip():
        errors.append("startup.title is required")
    if not isinstance(startup.get("subtitle"), str):
        errors.append("startup.subtitle must be a string")
    logo = startup.get("logo")
    if logo is not None:
        if not isinstance(logo, dict) or not isinstance(logo.get("path"), str):
            errors.append("startup.logo must be null or contain a relative asset path")
        else:
            path = PurePosixPath(logo["path"])
            if path.is_absolute() or ".." in path.parts or not path.parts:
                errors.append("startup.logo.path must be a safe relative asset path")
            if "sha256" in logo and not re.fullmatch(r"[0-9a-f]{64}", logo["sha256"]):
                errors.append("startup.logo.sha256 must be a lowercase SHA-256 digest when supplied")

    return errors


def load_and_validate(path: Path) -> list[str]:
    try:
        profile = json.loads(path.read_text(encoding="utf-8"))
    except OSError as exc:
        return [f"cannot read {path}: {exc}"]
    except json.JSONDecodeError as exc:
        return [f"invalid JSON in {path}: {exc}"]
    errors = validate_profile(profile)
    if errors:
        return errors
    logo = profile.get("startup", {}).get("logo")
    if logo is not None:
        root = path.parent.resolve()
        target = (root / PurePosixPath(logo["path"])).resolve()
        if root not in target.parents:
            errors.append("startup.logo.path resolves outside the profile bundle")
        elif not target.is_file():
            errors.append(f"startup.logo asset is missing: {logo['path']}")
        elif "sha256" in logo:
            digest = hashlib.sha256(target.read_bytes()).hexdigest()
            if digest != logo["sha256"]:
                errors.append(f"startup.logo asset hash mismatch: {logo['path']}")
    return errors


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Validate Horizon OS .profile.json files")
    parser.add_argument("profiles", nargs="+", type=Path, help="profile JSON files")
    args = parser.parse_args(argv)
    failed = False
    for path in args.profiles:
        errors = load_and_validate(path)
        if errors:
            failed = True
            print(f"FAIL: {path}")
            for error in errors:
                print(f"  - {error}")
        else:
            print(f"OK: {path}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
