#!/usr/bin/env python3
"""One-shot repository-wide Germes -> Horizon naming migration.

Only tracked files are touched. UTF-8 text content and tracked paths are renamed;
binary content is preserved byte-for-byte. The script aborts before moving files
if a destination path would overwrite an unrelated tracked file.
"""
from pathlib import Path
import shutil
import subprocess

ROOT = Path.cwd()
SCRIPT = Path("tools/build/migrate_horizon_names_once.py")
WORKFLOW = Path(".github/workflows/horizon-name-migration.yml")
TOKENS = (
    ("GERMES", "HORIZON"),
    ("Germes", "Horizon"),
    ("germes", "horizon"),
    ("ГЕРМЕС", "ГОРИЗОНТ"),
    ("Гермес", "Горизонт"),
    ("гермес", "горизонт"),
)


def replace(value: str) -> str:
    for old, new in TOKENS:
        value = value.replace(old, new)
    return value


tracked = [
    Path(p.decode("utf-8"))
    for p in subprocess.check_output(["git", "ls-files", "-z"]).split(b"\0")
    if p
]
tracked = [p for p in tracked if p != SCRIPT and not p.as_posix().startswith(".github/workflows/")]
moves = [(p, Path(replace(p.as_posix()))) for p in tracked]
moves = [(old, new) for old, new in moves if old != new]

moving_sources = {old for old, _ in moves}
for old, new in moves:
    if new.exists() and new not in moving_sources:
        raise RuntimeError(f"Refusing to overwrite existing path: {new}")

# Rewrite text in place; non-UTF-8 assets are left byte-identical.
for path in tracked:
    if not path.is_file():
        continue
    raw = path.read_bytes()
    try:
        text = raw.decode("utf-8")
    except UnicodeDecodeError:
        continue
    updated = replace(text)
    if updated != text:
        path.write_text(updated, encoding="utf-8", newline="")

# Stage every rename outside the source tree first. This safely handles both
# directory moves and case-only renames on all runner filesystems.
staging = ROOT / ".horizon-name-migration-tmp"
if staging.exists():
    raise RuntimeError(f"Unexpected migration staging directory: {staging}")
staging.mkdir()
staged = []
try:
    for index, (old, new) in enumerate(moves):
        if not old.exists():
            continue
        temp = staging / f"{index:05d}"
        temp.parent.mkdir(parents=True, exist_ok=True)
        old.rename(temp)
        staged.append((temp, new))
    for temp, new in staged:
        new.parent.mkdir(parents=True, exist_ok=True)
        temp.rename(new)
finally:
    if staging.exists():
        shutil.rmtree(staging)

# Remove now-empty legacy directories (for example src/germes).
for directory in sorted((p for p in ROOT.rglob("*") if p.is_dir()),
                        key=lambda p: len(p.parts), reverse=True):
    if any(part in {".git", ".pio", ".venv", "node_modules"} for part in directory.parts):
        continue
    try:
        directory.rmdir()
    except OSError:
        pass

print(f"Renamed {len(moves)} tracked paths and updated UTF-8 text.")
