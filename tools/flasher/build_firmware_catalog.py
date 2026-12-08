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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", required=True, help="directory embedded as firmware_catalog")
    parser.add_argument("packages", nargs="+", help="validated firmware ZIP packages (not map data)")
    args = parser.parse_args()
    out = Path(args.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    records, used = [], set()
    for source_arg in args.packages:
        source = Path(source_arg).resolve()
        if source.suffix.lower() != ".zip" or not source.is_file():
            parser.error(f"not a ZIP package: {source}")
        with zip_package.ZipPackage(str(source)) as package:
            if not package.ok:
                parser.error(f"invalid firmware package {source.name}: {package.error}")
            manifest = package.manifest
            if manifest.get("kind") == "map-data":
                parser.error(f"map data is not a firmware installer package: {source.name}")
            panel = str(manifest.get("panel") or "")
            if panel not in {"35", "50"}:
                parser.error(f"unsupported or missing panel target in {source.name}: {panel!r}")
            filename = source.name
            if filename.casefold() in used:
                parser.error(f"duplicate package filename: {filename}")
            used.add(filename.casefold())
            destination = out / filename
            if source != destination:
                shutil.copyfile(source, destination)
            records.append({
                "file": filename,
                "label": f"Horizon OS {manifest.get('fw_version', 'unknown')} · {panel}″",
                "panel": panel,
                "version": str(manifest.get("fw_version", "")),
                "sha256": digest(destination),
            })
    catalog = {"schemaVersion": 1, "packages": sorted(records, key=lambda x: (x["panel"], x["version"]))}
    target = out / "catalog.json"
    temporary = target.with_suffix(".json.tmp")
    temporary.write_text(json.dumps(catalog, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    os.replace(temporary, target)
    print(f"Catalog created: {target} ({len(records)} packages)")


if __name__ == "__main__":
    main()
