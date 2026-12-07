#!/usr/bin/env python3
import importlib.util
import json
from pathlib import Path
import unittest

ROOT=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location("horizon_board_validator",ROOT/"tools/boards/validate_board.py")
validator=importlib.util.module_from_spec(spec)
assert spec.loader is not None
spec.loader.exec_module(validator)
MANIFEST=ROOT/"boards/manifests/elecrow-crowpanel-advance-s3-35.board.json"


class HorizonBoardManifestTests(unittest.TestCase):
    def load(self):
        return json.loads(MANIFEST.read_text(encoding="utf-8"))

    def test_source_audited_35_s3_manifest_is_valid_but_not_flash_enabled(self):
        board=self.load()
        self.assertEqual([],validator.validate_board(board))
        self.assertFalse(board["verification"]["flashEnabled"])

    def test_chip_and_family_must_match(self):
        board=self.load()
        board["soc"]["chip"]="ESP32-P4"
        self.assertTrue(any("agree with hardwareFamily" in e for e in validator.validate_board(board)))

    def test_usb_vid_pid_must_not_identify_diagonal(self):
        board=self.load()
        board["identification"]["usbIdsAreHintsOnly"]=False
        self.assertTrue(any("USB VID/PID must remain hints only" in e for e in validator.validate_board(board)))

    def test_rom_recovery_requires_manual_board_selection(self):
        board=self.load()
        board["identification"]["manualSelectionInRom"]=False
        self.assertTrue(any("ROM recovery must require explicit board selection" in e for e in validator.validate_board(board)))

    def test_duplicate_radio_gpio_is_rejected(self):
        board=self.load()
        board["radio"]["pinoutVariants"][0]["pins"]["busy"]=board["radio"]["pinoutVariants"][0]["pins"]["sck"]
        self.assertTrue(any("reuses a GPIO pin" in e for e in validator.validate_board(board)))

    def test_unverified_board_cannot_enable_flashing(self):
        board=self.load()
        board["verification"]["flashEnabled"]=True
        self.assertTrue(any("flashEnabled cannot be true" in e for e in validator.validate_board(board)))


if __name__=="__main__":
    unittest.main()
