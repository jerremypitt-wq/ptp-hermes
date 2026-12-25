"""Analyze protected LittleFS snapshots without writing a plaintext image."""
import argparse
import json
from pathlib import Path
import sys

import protect_backup
import map_capacity


def inspect(current, previous=None, maps=None):
    print("Текущая копия", file=sys.stderr)
    image = protect_backup.read_protected(current, protect_backup._prompt(False))
    old = None
    if previous is not None:
        print("Предыдущая копия", file=sys.stderr)
        old = protect_backup.read_protected(previous, protect_backup._prompt(False))
    report = map_capacity.inspect_images(image, maps, previous=old)
    # A filesystem or ZIP validation exception may contain a private path.
    for section in (report, report.get("previous", {})):
        if "rejected" in section:
            section["rejected"] = True
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("backup", type=Path)
    parser.add_argument("--compare", type=Path)
    parser.add_argument("--maps", type=Path)
    args = parser.parse_args()
    try:
        report = inspect(args.backup, args.compare, args.maps)
    except (Exception, KeyboardInterrupt):
        parser.exit(2, "Проверка не выполнена. Проверьте копии, парольные фразы и пакет карт.\n")
    print(json.dumps(report, ensure_ascii=False, indent=2))
    return 1 if "rejected" in report else 0


if __name__ == "__main__":
    raise SystemExit(main())
