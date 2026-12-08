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
    packages = sorted(source.glob("germes-*.zip"))
    if not packages:
        raise ValueError(
            f"No firmware ZIPs found in {source}. Build 3.5-inch and/or 5-inch "
            "firmware packages first; an empty catalog is not a releasable installer."
        )
    target.parent.mkdir(parents=True, exist_ok=True)
    # Validate/copy the complete set away from the live catalog first. A bad
    # package must never leave the existing release catalog half-replaced.
    with tempfile.TemporaryDirectory(prefix=".hz-catalog-", dir=target.parent) as staged:
        records = build_catalog(packages, staged)
        staged_dir = Path(staged)
        target.mkdir(parents=True, exist_ok=True)
        for old in target.glob("*.zip"):
            old.unlink()
        for package in staged_dir.glob("*.zip"):
            os.replace(package, target / package.name)
        os.replace(staged_dir / "catalog.json", target / "catalog.json")
    return records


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
