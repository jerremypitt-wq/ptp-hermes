"""Pre-upload check for a clean panel build in GitHub Actions."""
import argparse
from pathlib import Path

from build import ENVS, read_version
from verify_debug_pair import verify_local


def check(root, panel):
    version = read_version(root)
    package = root / f"horizon-{version}-{panel}in.zip"
    build = root / "firmware-hz" / ".pio" / "build" / ENVS[panel]
    symbols = list(build.glob("firmware*.elf"))
    if (not version or list(root.glob(f"horizon-*-{panel}in.zip")) != [package]
            or len(symbols) != 1):
        raise ValueError(f"Expected one firmware package and one ELF for panel {panel}, version {version}")
    print(f"Panel {panel} v{version} ELF SHA256: {verify_local(package, symbols[0], panel, version)}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("panel", choices=("35", "50"))
    check(Path(__file__).resolve().parents[2], parser.parse_args().panel)
