#!/usr/bin/env python3
"""Prepare a non-empty, validated firmware catalog before the offline EXE build."""
import argparse
import os
import shutil
import tempfile
from pathlib import Path

from build_firmware_catalog import build_catalog


def stage_release_catalog(packages_dir, catalog_dir):
    source = Path(packages_dir).resolve()
    target = Path(catalog_dir).resolve()
    packages = sorted(source.glob("horizon-*.zip"))
    if not packages:
        raise ValueError(
            f"No firmware ZIPs found in {source}. Build both 3.5-inch and 5-inch "
            "firmware packages first; an empty catalog is not a releasable installer."
        )
    target.parent.mkdir(parents=True, exist_ok=True)
    # Validate/copy the complete set away from the live catalog first. A bad
    # package must never leave the existing release catalog half-replaced.
    staged_dir = Path(tempfile.mkdtemp(prefix=".hz-catalog-", dir=target.parent))
    backup_dir = target.with_name(target.name + ".previous")
    try:
        records = build_catalog(packages, staged_dir)
        panels = {record["panel"] for record in records}
        if panels != {"35", "50"}:
            raise ValueError(
                "a complete offline Service Center release requires both panel targets "
                f"35 and 50; found {', '.join(sorted(panels)) or 'none'}"
            )
        if backup_dir.exists():
            shutil.rmtree(backup_dir)
        if target.exists():
            os.replace(target, backup_dir)
        try:
            os.replace(staged_dir, target)
        except OSError:
            if backup_dir.exists() and not target.exists():
                os.replace(backup_dir, target)
            raise
        if backup_dir.exists():
            shutil.rmtree(backup_dir)
        return records
    finally:
        if staged_dir.exists():
            shutil.rmtree(staged_dir)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--packages-dir", required=True)
    parser.add_argument("--catalog-dir", required=True)
    args = parser.parse_args(argv)
    try:
        records = stage_release_catalog(args.packages_dir, args.catalog_dir)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(f"Staged {len(records)} verified firmware package(s) for the offline Service Center.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
