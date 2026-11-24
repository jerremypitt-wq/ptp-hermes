#!/usr/bin/env python3
"""Run host checks without PlatformIO, a serial port or a display.

Each Python file is run as a script: several legacy suites use top-level
assertions or a main() rather than unittest discovery. Requires g++, Pillow
and littlefs-python; it does not replace a firmware build or device tests.
"""
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]


def run(path):
    result = subprocess.run([sys.executable, str(path)], cwd=ROOT, text=True,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            errors="replace")
    label = path.relative_to(ROOT)
    if result.returncode:
        print(f"FAIL: {label}\n{result.stdout[-10000:]}", flush=True)
        return False
    print(f"PASS: {label}", flush=True)
    return True


def main():
    if not shutil.which("g++"):
        print("Host checks require g++ (no compiler found)", file=sys.stderr)
        return 1
    try:
        import PIL  # noqa: F401
        import littlefs  # noqa: F401
    except ImportError as exc:
        print(f"Missing host-test dependency: {exc}. Install tools/flasher/requirements.txt.",
              file=sys.stderr)
        return 1
    files = []
    for folder in (ROOT / "tools/build/tests", ROOT / "tools/flasher/tests"):
        files.extend(sorted(folder.glob("test_*.py")))
    files.append(ROOT / "tools/tests/test_firmware_changelog.py")
    ok = True
    for path in files:
        ok = run(path) and ok
    if ok:
        print("Host checks finished; firmware build and hardware are not covered.")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
