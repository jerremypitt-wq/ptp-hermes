#!/usr/bin/env python3
"""Stage validated firmware ZIPs into a self-contained PyInstaller data folder."""
import argparse
import hashlib
import json
import os
import shutil
import sys
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import package as zip_package


def digest(path):
    h = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def build_catalog(packages, out):
    out = Path(out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    records, used, used_versions = [], set(), set()
    for source_arg in packages:
        source = Path(source_arg).resolve()
        if source.suffix.lower() != ".zip" or not source.is_file():
            raise ValueError(f"not a ZIP package: {source}")
        with zip_package.ZipPackage(str(source)) as package:
            if not package.ok:
                raise ValueError(f"invalid firmware package {source.name}: {package.error}")
            manifest = package.manifest
            if manifest.get("kind") == "map-data":
                raise ValueError(f"map data is not a firmware installer package: {source.name}")
            panel = str(manifest.get("panel") or "")
            if panel not in {"35", "50"}:
                raise ValueError(f"unsupported or missing panel target in {source.name}: {panel!r}")
            filename = source.name
            version = str(manifest.get("fw_version") or "").strip()
            if not version or version.casefold() in {"unknown", "none", "?"}:
                raise ValueError(f"firmware version is missing or unknown in {filename}")
            version_key = (panel, version.casefold())
            if version_key in used_versions:
                raise ValueError(
                    f"duplicate firmware version {version!r} for panel {panel}; "
                    "bump the firmware version before packaging a distinct build"
                )
            if filename.casefold() in used:
                raise ValueError(f"duplicate package filename: {filename}")
            used.add(filename.casefold())
            used_versions.add(version_key)
            destination = out / filename
            if source != destination:
                shutil.copyfile(source, destination)
            records.append({
                "file": filename,
                "label": f"Horizon OS {manifest.get('fw_version', 'unknown')} · {panel}″",
                "panel": panel,
                "version": version,
                "sha256": digest(destination),
            })
    if not records:
        raise ValueError("firmware catalog cannot be built without at least one validated 3.5-inch or 5-inch package")
    catalog = {"schemaVersion": 1, "packages": sorted(records, key=lambda x: (x["panel"], x["version"]))}
    target = out / "catalog.json"
    temporary = target.with_suffix(".json.tmp")
    temporary.write_text(json.dumps(catalog, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    os.replace(temporary, target)
    return records


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", required=True, help="directory embedded as firmware_catalog")
    parser.add_argument("packages", nargs="+", help="validated firmware ZIP packages (not map data)")
    args = parser.parse_args()
    try:
        records = build_catalog(args.packages, args.out)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(f"Catalog created: {Path(args.out) / 'catalog.json'} ({len(records)} packages)")

if __name__ == "__main__":
    main()
