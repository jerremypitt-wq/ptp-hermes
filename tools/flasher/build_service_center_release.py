#!/usr/bin/env python3
"""Prepare a non-empty, validated firmware catalog before the offline EXE build."""
import argparse
import shutil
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
    target.mkdir(parents=True, exist_ok=True)
    for old in target.glob("*.zip"):
        old.unlink()
    return build_catalog(packages, target)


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
