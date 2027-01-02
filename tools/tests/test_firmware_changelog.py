#!/usr/bin/env python3
"""Check the current firmware version against the source documentation."""
from datetime import datetime
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
strings = (ROOT / "src/horizon/HorizonStrings.h").read_text(encoding="utf-8")
# Исторические записи могли иметь суффикс, но новые версии не обязаны
# использовать чужой брендинг. Проверяем согласованность, а не суффикс.
version_pattern = r"\d+\.\d+\.\d+(?:\.[A-Za-z0-9]+)*"
match = re.search(r'kFirmwareVersion\s*=\s*"(' + version_pattern + r')"', strings)
assert match, "Missing firmware version"
current = match.group(1)
changelog = (ROOT / "docs/FIRMWARE_CHANGELOG.md").read_text(encoding="utf-8")
entries = re.findall(
    r"^## (" + version_pattern + r") — (\d{2}\.\d{2}\.\d{4})\s*$"
    r"(.*?)(?=^## |\Z)", changelog, re.M | re.S,
)
assert entries, "No dated firmware entries"
assert entries[0][0] == current, "Newest changelog entry does not match firmware version"
assert f"**Текущая версия исходников: {current}.**" in changelog
assert len({version for version, _, _ in entries}) == len(entries), "Duplicate firmware version"
for version, date, body in entries:
    datetime.strptime(date, "%d.%m.%Y")
    assert re.search(r"^- .+", body, re.M), f"Missing change list for {version}"
doc = (ROOT / "docs/HORIZON.md").read_text(encoding="utf-8")
assert f"**Версия исходников: {current}.**" in doc
assert "FIRMWARE_CHANGELOG.md" in doc
assert "docs/FIRMWARE_CHANGELOG.md" in (ROOT / "README.md").read_text(encoding="utf-8")
print(f"Firmware changelog: PASS ({len(entries)} dated entries, current {current})")
