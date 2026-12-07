#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Safety-oriented semantic checks for Horizon OS hardware manifests."""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

BOARD_ID = re.compile(r"^[a-z0-9][a-z0-9._-]{2,79}$")
CHIPS = {"esp32s3": "ESP32-S3", "esp32p4": "ESP32-P4"}
RADIO_PIN_KEYS = {"cs", "sck", "miso", "mosi", "reset", "dio1", "busy"}


def validate_board(board: object) -> list[str]:
    errors: list[str] = []
    if not isinstance(board, dict):
        return ["board manifest root must be an object"]
    if board.get("schemaVersion") != 1:
        errors.append("schemaVersion must be 1")
    board_id = board.get("id")
    if not isinstance(board_id, str) or not BOARD_ID.fullmatch(board_id):
        errors.append("id is not a valid stable board ID")
    if not isinstance(board.get("displayName"), str) or not board["displayName"].strip():
        errors.append("displayName is required")

    family = board.get("hardwareFamily")
    soc = board.get("soc")
    if family not in CHIPS:
        errors.append("hardwareFamily must be esp32s3 or esp32p4")
    elif not isinstance(soc, dict) or soc.get("chip") != CHIPS[family]:
        errors.append("soc.chip must agree with hardwareFamily")
    if not isinstance(soc, dict) or not isinstance(soc.get("platformioBoard"), str) or not soc["platformioBoard"]:
        errors.append("soc.platformioBoard is required")

    memory = board.get("memory")
    if not isinstance(memory, dict):
        errors.append("memory is required")
    else:
        for key in ("flashBytes", "psramBytes"):
            if type(memory.get(key)) is not int or memory[key] < 0:
                errors.append(f"memory.{key} must be a non-negative integer")

    display = board.get("display")
    if not isinstance(display, dict):
        errors.append("display is required")
    else:
        for key in ("width", "height"):
            if type(display.get(key)) is not int or display[key] <= 0:
                errors.append(f"display.{key} must be a positive integer")
        if type(display.get("diagonalInch")) not in (int, float) or not 1 <= display["diagonalInch"] <= 15:
            errors.append("display.diagonalInch must be in 1..15")
        if display.get("bus") not in {"spi", "rgb", "mipi-dsi"}:
            errors.append("display.bus is invalid")
        if not isinstance(display.get("controller"), str) or not display["controller"]:
            errors.append("display.controller is required")
        if not isinstance(display.get("rotationModes"), list) or not display["rotationModes"]:
            errors.append("display.rotationModes must be a non-empty list")
        if display.get("bus") in {"rgb", "mipi-dsi"} and isinstance(memory, dict) and memory.get("psramBytes", 0) <= 0:
            errors.append("RGB/MIPI display requires a declared PSRAM capacity")

    touch = board.get("touch")
    if not isinstance(touch, dict) or not touch.get("controller") or touch.get("bus") not in {"i2c", "spi", "other"}:
        errors.append("touch controller and a supported bus are required")

    radio = board.get("radio")
    if not isinstance(radio, dict) or not radio.get("controller"):
        errors.append("radio controller is required")
    else:
        variants = radio.get("pinoutVariants")
        if not isinstance(variants, list) or not variants:
            errors.append("radio.pinoutVariants must contain at least one explicit pinout")
        else:
            ids = set()
            for index, variant in enumerate(variants):
                if not isinstance(variant, dict):
                    errors.append(f"radio.pinoutVariants[{index}] must be an object")
                    continue
                variant_id = variant.get("id")
                if not isinstance(variant_id, str) or not variant_id or variant_id in ids:
                    errors.append(f"radio.pinoutVariants[{index}].id must be unique and non-empty")
                ids.add(variant_id)
                pins = variant.get("pins")
                if not isinstance(pins, dict) or set(pins) != RADIO_PIN_KEYS:
                    errors.append(f"radio.pinoutVariants[{index}].pins must define {', '.join(sorted(RADIO_PIN_KEYS))}")
                else:
                    values = list(pins.values())
                    if any(type(pin) is not int or not 0 <= pin <= 48 for pin in values):
                        errors.append(f"radio.pinoutVariants[{index}] contains a GPIO outside 0..48")
                    elif len(set(values)) != len(values):
                        errors.append(f"radio.pinoutVariants[{index}] reuses a GPIO pin")
                if type(variant.get("selectionRequired")) is not bool:
                    errors.append(f"radio.pinoutVariants[{index}].selectionRequired must be boolean")
        if type(radio.get("slotSelection")) is not int or not 0 <= radio["slotSelection"] <= 3:
            errors.append("radio.slotSelection must be in 0..3")

    partitions = board.get("partitions")
    if not isinstance(partitions, dict) or not isinstance(partitions.get("csv"), str):
        errors.append("partitions.csv is required")
    else:
        if type(partitions.get("requireDeviceReadback")) is not bool:
            errors.append("partitions.requireDeviceReadback must be boolean")
        if partitions.get("otaStatus") not in {"not-verified", "supported", "unsupported"}:
            errors.append("partitions.otaStatus is invalid")

    build = board.get("build")
    if not isinstance(build, dict) or not isinstance(build.get("legacyEnvironments"), list) or not build["legacyEnvironments"]:
        errors.append("build.legacyEnvironments must list at least one audited source environment")
    elif any(not isinstance(env, str) or not env for env in build["legacyEnvironments"]):
        errors.append("build.legacyEnvironments contains an invalid entry")
    if not isinstance(build, dict) or type(build.get("firstUnifiedTarget")) is not bool:
        errors.append("build.firstUnifiedTarget must be boolean")

    identify = board.get("identification")
    if not isinstance(identify, dict):
        errors.append("identification is required")
    else:
        if identify.get("usbIdsAreHintsOnly") is not True:
            errors.append("USB VID/PID must remain hints only; it cannot identify the display model")
        if identify.get("manualSelectionInRom") is not True:
            errors.append("ROM recovery must require explicit board selection when app identity is unavailable")
        if not isinstance(identify.get("deviceReportedBoardId"), str) or identify["deviceReportedBoardId"] != board_id:
            errors.append("deviceReportedBoardId must equal the manifest ID")

    verification = board.get("verification")
    if not isinstance(verification, dict):
        errors.append("verification is required")
    else:
        for key in ("sourceAudited", "buildVerified", "hardwareVerified", "flashEnabled"):
            if type(verification.get(key)) is not bool:
                errors.append(f"verification.{key} must be boolean")
        ready = all(verification.get(k) is True for k in ("sourceAudited", "buildVerified", "hardwareVerified"))
        if verification.get("flashEnabled") is True and not ready:
            errors.append("flashEnabled cannot be true before source, build, and hardware verification")
    return errors


def load_and_validate(path: Path) -> list[str]:
    try:
        board = json.loads(path.read_text(encoding="utf-8"))
    except OSError as exc:
        return [f"cannot read {path}: {exc}"]
    except json.JSONDecodeError as exc:
        return [f"invalid JSON in {path}: {exc}"]
    return validate_board(board)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Validate Horizon OS board manifests")
    parser.add_argument("manifests", nargs="+", type=Path)
    args = parser.parse_args(argv)
    failed = False
    for path in args.manifests:
        errors = load_and_validate(path)
        if errors:
            failed = True
            print(f"FAIL: {path}")
            for error in errors:
                print(f"  - {error}")
        else:
            print(f"OK: {path}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
