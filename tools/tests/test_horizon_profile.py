#!/usr/bin/env python3
from copy import deepcopy
import importlib.util
from pathlib import Path
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
MODULE_PATH = ROOT / "tools" / "profile" / "validate_profile.py"
spec = importlib.util.spec_from_file_location("horizon_profile_validator", MODULE_PATH)
validator = importlib.util.module_from_spec(spec)
assert spec.loader is not None
spec.loader.exec_module(validator)

EXAMPLES = ROOT / "profiles" / "examples"


class HorizonProfileValidation(unittest.TestCase):
    def load(self, name):
        import json
        return json.loads((EXAMPLES / name).read_text(encoding="utf-8"))

    def test_both_legacy_product_profiles_are_valid(self):
        for name in ("horizon-stalker.profile.json", "hermes-field.profile.json"):
            with self.subTest(profile=name):
                self.assertEqual([], validator.validate_profile(self.load(name)))

    def test_settings_is_reserved_and_cannot_be_added_to_profile(self):
        profile = self.load("horizon-stalker.profile.json")
        profile["navigation"]["sections"][0]["id"] = "settings"
        profile["navigation"]["sections"][0]["iconId"] = "settings"
        errors = validator.validate_profile(profile)
        self.assertTrue(any("do not add Settings" in e for e in errors))

    def test_duplicate_theme_id_is_rejected(self):
        profile = self.load("horizon-stalker.profile.json")
        profile["themes"][1]["id"] = profile["themes"][0]["id"]
        self.assertTrue(any("duplicate id" in e for e in validator.validate_profile(profile)))

    def test_active_theme_must_exist(self):
        profile = self.load("hermes-field.profile.json")
        profile["activeThemeId"] = "not-installed"
        self.assertIn("activeThemeId must reference an existing theme", validator.validate_profile(profile))

    def test_default_dossier_references_must_exist(self):
        profile = self.load("horizon-stalker.profile.json")
        profile["dossier"]["defaultPlayer"]["rankProfileId"] = "missing-rank"
        profile["dossier"]["defaultPlayer"]["groupId"] = "missing-group"
        errors = validator.validate_profile(profile)
        self.assertTrue(any("rankProfileId" in e for e in errors))
        self.assertTrue(any("groupId" in e for e in errors))

    def test_duplicate_network_channel_slots_are_rejected(self):
        profile = self.load("horizon-stalker.profile.json")
        profile["network"]["channels"] = [
            {"index": 1, "name": "Общий", "role": "primary", "editableOnDevice": True},
            {"index": 1, "name": "Группа", "role": "secondary", "editableOnDevice": True},
        ]
        self.assertTrue(any("duplicate index" in e for e in validator.validate_profile(profile)))

    def test_duplicate_rank_wire_code_is_rejected(self):
        profile = self.load("horizon-stalker.profile.json")
        profile["dossier"]["rankProfiles"][1]["wireCode"] = profile["dossier"]["rankProfiles"][0]["wireCode"]
        self.assertTrue(any("duplicate wireCode" in e for e in validator.validate_profile(profile)))

    def test_out_of_range_group_wire_code_is_rejected(self):
        profile = self.load("hermes-field.profile.json")
        profile["dossier"]["groups"][0]["wireCode"] = 256
        self.assertTrue(any("wireCode must be an integer in 0..255" in e
                            for e in validator.validate_profile(profile)))

    def test_bad_channel_key_is_rejected(self):
        profile = self.load("hermes-field.profile.json")
        profile["network"]["channels"] = [
            {"index": 0, "name": "Main", "role": "primary",
             "pskBase64": "not base64!", "editableOnDevice": True}
        ]
        self.assertTrue(any("not valid base64" in e for e in validator.validate_profile(profile)))

    def test_horizon_profile_references_existing_logo_asset(self):
        path = EXAMPLES / "horizon-stalker.profile.json"
        self.assertEqual([], validator.load_and_validate(path))
        profile = self.load("horizon-stalker.profile.json")
        self.assertEqual("horizon-stalker/assets/horizon-logo.png", profile["startup"]["logo"]["path"])

    def test_missing_logo_asset_is_rejected(self):
        import json
        profile = self.load("horizon-stalker.profile.json")
        profile["startup"]["logo"]["path"] = "assets/missing.png"
        with tempfile.TemporaryDirectory() as folder:
            temp = Path(folder) / "missing.profile.json"
            temp.write_text(json.dumps(profile), encoding="utf-8")
            self.assertTrue(any("asset is missing" in e for e in validator.load_and_validate(temp)))

    def test_logo_path_traversal_is_rejected(self):
        profile = self.load("horizon-stalker.profile.json")
        profile["startup"]["logo"] = {"path": "../logo.png", "sha256": "0" * 64}
        self.assertIn("startup.logo.path must be a safe relative asset path",
                      validator.validate_profile(profile))


if __name__ == "__main__":
    unittest.main()
