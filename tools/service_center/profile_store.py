#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Local profile bundle storage for Horizon Service Center.

Built-in examples are treated as read-only. User edits are saved as separate
profile bundles under the current user's application-data directory.
"""
from __future__ import annotations

import copy
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import tempfile
import sys

ROOT = Path(getattr(sys, "_MEIPASS", Path(__file__).resolve().parents[2]))
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
BUILTIN_DIR = ROOT / "profiles" / "examples"
APP_DATA = Path(os.environ.get("APPDATA") or (Path.home() / ".local" / "share")) / "HorizonServiceCenter"
USER_PROFILE_DIR = APP_DATA / "profiles"
PROFILE_ID_RE = re.compile(r"^[a-z0-9][a-z0-9._-]{1,63}$")


class ProfileStoreError(RuntimeError):
    pass


def _validator():
    from tools.profile.validate_profile import load_and_validate, validate_profile
    return load_and_validate, validate_profile


def list_profile_files() -> list[Path]:
    files = sorted(BUILTIN_DIR.glob("*.profile.json"))
    if USER_PROFILE_DIR.is_dir():
        files.extend(sorted(USER_PROFILE_DIR.glob("*/profile.json")))
    return files


def display_name(path: Path) -> str:
    try:
        profile = json.loads(path.read_text(encoding="utf-8"))
        return f'{profile.get("branding", {}).get("displayName", path.stem)}  [{profile.get("id", "?")}]'
    except (OSError, json.JSONDecodeError):
        return f"{path.stem}  [ошибка чтения]"


def load_profile(path: Path) -> dict:
    load_and_validate, _ = _validator()
    errors = load_and_validate(path)
    if errors:
        raise ProfileStoreError("\n".join(errors))
    return json.loads(path.read_text(encoding="utf-8"))


def _safe_profile_id(value: str) -> str:
    if not isinstance(value, str) or not PROFILE_ID_RE.fullmatch(value):
        raise ProfileStoreError("Недопустимый ID профиля. Используй латиницу, цифры, точку, дефис или подчёркивание.")
    return value


def _safe_asset_path(value: str) -> PurePosixPath:
    if not isinstance(value, str) or not value:
        raise ProfileStoreError("Пустой путь ресурса профиля.")
    rel = PurePosixPath(value)
    if rel.is_absolute() or ".." in rel.parts or not rel.parts or "\\" in value:
        raise ProfileStoreError("Опасный относительный путь ресурса профиля.")
    return rel


def save_user_profile(profile: dict, source_path: Path | None = None,
                      pending_logo: Path | None = None) -> Path:
    """Save atomically as <AppData>/profiles/<profile-id>/profile.json.

    The built-in profile directory is never overwritten. Referenced logo files
    are copied into the user bundle and receive a freshly calculated SHA-256.
    """
    _, validate_profile = _validator()
    payload = copy.deepcopy(profile)
    profile_id = _safe_profile_id(payload.get("id", ""))
    errors = validate_profile(payload)
    if errors:
        raise ProfileStoreError("\n".join(errors))

    target_dir = USER_PROFILE_DIR / profile_id
    target_dir.mkdir(parents=True, exist_ok=True)
    target_file = target_dir / "profile.json"
    logo = payload.get("startup", {}).get("logo")

    if pending_logo is not None:
        pending_logo = Path(pending_logo).expanduser().resolve()
        if not pending_logo.is_file():
            raise ProfileStoreError("Файл логотипа не найден.")
        asset_name = pending_logo.name
        rel = PurePosixPath("assets") / asset_name
        target_root = target_dir.resolve()
        dest = target_dir.joinpath(*rel.parts).resolve()
        if target_root not in dest.parents:
            raise ProfileStoreError("Ресурс логотипа выходит за пределы пакета профиля.")
        dest.parent.mkdir(parents=True, exist_ok=True)
        if pending_logo != dest:
            shutil.copy2(pending_logo, dest)
        payload["startup"]["logo"] = {"path": rel.as_posix()}
        logo = payload["startup"]["logo"]

    if logo is not None:
        rel = _safe_asset_path(logo.get("path"))
        target_root = target_dir.resolve()
        dest = target_dir.joinpath(*rel.parts).resolve()
        if target_root not in dest.parents:
            raise ProfileStoreError("Ресурс профиля выходит за пределы пакета.")
        if not dest.is_file():
            if source_path is None:
                raise ProfileStoreError(f"В профиле отсутствует ресурс: {rel.as_posix()}")
            source = (Path(source_path).parent / Path(*rel.parts)).resolve()
            source_root = Path(source_path).parent.resolve()
            if source_root not in source.parents or not source.is_file():
                raise ProfileStoreError(f"Не найден исходный ресурс профиля: {rel.as_posix()}")
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source, dest)
        payload["startup"]["logo"]["sha256"] = hashlib.sha256(dest.read_bytes()).hexdigest()

    errors = validate_profile(payload)
    if errors:
        raise ProfileStoreError("\n".join(errors))

    fd, temp_name = tempfile.mkstemp(prefix=".profile-", suffix=".tmp", dir=target_dir)
    try:
        with os.fdopen(fd, "w", encoding="utf-8", newline="\n") as stream:
            json.dump(payload, stream, ensure_ascii=False, indent=2)
            stream.write("\n")
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temp_name, target_file)
    except Exception:
        try:
            os.unlink(temp_name)
        except OSError:
            pass
        raise

    load_and_validate, _ = _validator()
    errors = load_and_validate(target_file)
    if errors:
        raise ProfileStoreError("Сохранённый профиль не прошёл обратную проверку:\n" + "\n".join(errors))
    return target_file


def new_profile_from(source_path: Path, new_id: str, display_title: str) -> dict:
    profile = load_profile(source_path)
    profile = copy.deepcopy(profile)
    profile["id"] = _safe_profile_id(new_id)
    profile["revision"] = 1
    profile["branding"]["displayName"] = display_title.strip() or profile["branding"]["displayName"]
    profile["startup"]["title"] = profile["branding"]["displayName"]
    return profile
