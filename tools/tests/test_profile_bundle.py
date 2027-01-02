"""Tests for the deterministic HZDP v4 profile bundle."""
import copy
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from service_center.horizon_profiles import ProfileError, builtin_profiles
from service_center.profile_bundle import (
    MAGIC, VERSION, bundle_crc32, decode_dossier_bundle, encode_dossier_bundle,
)


def _rank_offset(bundle):
    offset = 11 + bundle[7] + bundle[8] + bundle[9]
    for _ in range(bundle[10]):
        offset += 4 + bundle[offset + 1] + bundle[offset + 2] + bundle[offset + 3]
    theme_id_len, variant_len = bundle[offset], bundle[offset + 1]
    return offset + 2 + theme_id_len + variant_len + 48 + 2


class DossierBundleTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.profiles = builtin_profiles()

    def test_round_trip_hermes_and_horizon(self):
        for profile in self.profiles:
            bundle = encode_dossier_bundle(profile)
            decoded = decode_dossier_bundle(bundle)
            self.assertEqual(decoded["profileId"], profile["profileId"])
            self.assertEqual(decoded["appTitle"], profile["ui"]["branding"]["appTitle"])
            self.assertEqual(decoded["subtitle"], profile["ui"]["branding"]["subtitle"])
            selected = next(item for item in profile["themes"] if item["id"] == profile["ui"].get("defaultThemeId", profile["themes"][0]["id"]))
            variant = profile["ui"].get("defaultThemeVariant") or selected.get("defaultVariant") or next(iter(selected["variants"]))
            self.assertEqual(decoded["theme"]["id"], selected["id"])
            self.assertEqual(decoded["theme"]["variant"], variant)
            for field in ("bg", "accent", "text", "panel", "border", "tileEnd"):
                self.assertEqual(decoded["theme"]["palette"][field], selected["variants"][variant][field])
            self.assertEqual(decoded["homeSections"], sorted(
                [item for item in profile["ui"]["homeSections"] if item.get("enabled", True)],
                key=lambda item: item["position"]))
            self.assertEqual(len(decoded["ranks"]), len(profile["dossier"]["rankOptions"]))
            self.assertEqual(len(decoded["groups"]), len(profile["dossier"]["groupOptions"]))
            for actual, expected in zip(decoded["groups"], profile["dossier"]["groupOptions"]):
                self.assertEqual(actual["id"], expected["id"])
            for actual, expected in zip(decoded["ranks"], profile["dossier"]["rankOptions"]):
                self.assertEqual(actual["id"], expected["id"])
                self.assertEqual(actual["legacyIndex"], expected["legacyIndex"])
                self.assertEqual(actual["label"], expected["label"])

    def test_tactical_icon_sets_and_legacy_profile_compatibility(self):
        from service_center.menu_icons import MENU_ICONS, MENU_ICON_SETS, firmware_header, icon_mask
        baseline = encode_dossier_bundle(self.profiles[0])
        self.assertEqual(decode_dossier_bundle(baseline)["menuIconSet"], "legacy")
        header = ROOT / "src/horizon/HzTacticalMenuMasks.h"
        self.assertEqual(header.read_text(encoding="utf-8"), firmware_header())
        for icon in MENU_ICONS:
            masks = [icon_mask(style, icon).tobytes() for style in MENU_ICON_SETS[1:]]
            self.assertEqual(len(set(masks)), 3, icon)
            self.assertTrue(all(40 <= mask.count(255) <= 400 for mask in masks), icon)
        for style in MENU_ICON_SETS[1:]:
            profile = copy.deepcopy(self.profiles[0])
            profile["ui"]["menuIconSet"] = style
            for logo_enabled in (None, False, True):
                if logo_enabled is not None:
                    profile["boot"]["logoEnabled"] = logo_enabled
                    profile["boot"]["logoAsset"] = None
                bundle = encode_dossier_bundle(profile)
                decoded = decode_dossier_bundle(bundle)
                self.assertEqual(bundle[4], 7)
                self.assertEqual(decoded["menuIconSet"], style)
                self.assertEqual(decoded["bootLogoMode"], {None: 0, False: 1, True: 2}[logo_enabled])
                self.assertEqual(decoded["homeSections"], decode_dossier_bundle(baseline)["homeSections"])
                for broken in (bundle[:-1], bundle[:-1] + bytes([255])):
                    with self.assertRaises(ProfileError):
                        decode_dossier_bundle(broken)
            profile["ui"]["menuIconSet"] = "unknown"
            with self.assertRaises(ProfileError):
                encode_dossier_bundle(profile)

    def test_profile_palette_is_applied_as_selected_variant(self):
        profile = copy.deepcopy(self.profiles[0])
        theme = next(item for item in profile["themes"] if item["id"] == profile["ui"]["defaultThemeId"])
        variant = profile["ui"]["defaultThemeVariant"]
        theme["variants"][variant]["accent"] = "#123456"
        decoded = decode_dossier_bundle(encode_dossier_bundle(profile))
        self.assertEqual(decoded["theme"]["palette"]["accent"], "#123456")

    def test_permission_masks_are_mapped_by_stable_legacy_index(self):
        profile = copy.deepcopy(self.profiles[0])
        decoded = decode_dossier_bundle(encode_dossier_bundle(profile))
        ranks = {item["legacyIndex"]: item["permissions"] for item in decoded["ranks"]}
        self.assertEqual(ranks[0], 0)
        self.assertEqual(ranks[2], 0x03)
        self.assertEqual(ranks[3], 0x0F)

    def test_encoding_is_deterministic_and_crc_is_stable(self):
        bundle = encode_dossier_bundle(self.profiles[0])
        self.assertEqual(bundle, encode_dossier_bundle(self.profiles[0]))
        self.assertEqual(bundle[:4], MAGIC)
        self.assertEqual(bundle[4], VERSION)
        self.assertEqual(bundle_crc32(bundle), bundle_crc32(bytes(bundle)))

    def test_profile_branding_is_bounded_and_utf8(self):
        profile = copy.deepcopy(self.profiles[0])
        profile["ui"]["branding"]["appTitle"] = "Командный ПДА «Горизонт»"
        profile["ui"]["branding"]["subtitle"] = "Сеть полевого управления"
        decoded = decode_dossier_bundle(encode_dossier_bundle(profile))
        self.assertEqual(decoded["appTitle"], "Командный ПДА «Горизонт»")
        self.assertEqual(decoded["subtitle"], "Сеть полевого управления")
        profile["ui"]["branding"]["appTitle"] = "x" * 81
        with self.assertRaises(ProfileError):
            encode_dossier_bundle(profile)

    def test_menu_metadata_round_trips_and_is_deployed_in_position_order(self):
        profile = copy.deepcopy(self.profiles[0])
        maps = next(item for item in profile["ui"]["homeSections"] if item["id"] == "maps")
        maps["position"] = 9
        maps["label"] = "Тактическая карта"
        maps["icon"] = "users"
        decoded = decode_dossier_bundle(encode_dossier_bundle(profile))
        deployed = next(item for item in decoded["homeSections"] if item["id"] == "maps")
        self.assertEqual(deployed["position"], 9)
        self.assertEqual(deployed["label"], "Тактическая карта")
        self.assertEqual(deployed["icon"], "users")
        self.assertEqual(decoded["homeSections"], sorted(decoded["homeSections"], key=lambda item: item["position"]))

    def test_menu_rejects_unimplemented_actions_and_system_settings(self):
        profile = copy.deepcopy(self.profiles[0])
        profile["ui"]["homeSections"][0]["id"] = "custom.editor"
        with self.assertRaises(ProfileError):
            encode_dossier_bundle(profile)
        profile = copy.deepcopy(self.profiles[0])
        profile["ui"]["homeSections"][0]["position"] = 6
        with self.assertRaises(ProfileError):
            encode_dossier_bundle(profile)

    def test_unknown_permission_is_rejected_instead_of_silently_dropped(self):
        profile = copy.deepcopy(self.profiles[0])
        profile["dossier"]["accessProfiles"][0]["permissions"].append("map.poi.teleport")
        with self.assertRaises(ProfileError):
            encode_dossier_bundle(profile)

    def test_invalid_stable_id_is_rejected_before_transfer(self):
        profile = copy.deepcopy(self.profiles[0])
        profile["dossier"]["rankOptions"][0]["id"] = "Bad Rank ID"
        with self.assertRaises(ProfileError):
            encode_dossier_bundle(profile)

    def test_duplicate_rank_index_is_rejected(self):
        profile = copy.deepcopy(self.profiles[0])
        profile["dossier"]["rankOptions"][1]["legacyIndex"] = profile["dossier"]["rankOptions"][0]["legacyIndex"]
        with self.assertRaises(ProfileError):
            encode_dossier_bundle(profile)

    def test_decoder_rejects_trailing_or_truncated_data(self):
        bundle = encode_dossier_bundle(self.profiles[0])
        with self.assertRaises(ProfileError):
            decode_dossier_bundle(bundle[:-1])
        with self.assertRaises(ProfileError):
            decode_dossier_bundle(bundle + b"\x00")

    def test_decoder_rejects_ids_longer_than_firmware_limit(self):
        bundle = bytearray(encode_dossier_bundle(self.profiles[0]))
        profile_len, title_len, subtitle_len = bundle[7], bundle[8], bundle[9]
        rank_offset = _rank_offset(bundle)
        bundle[rank_offset + 2] = 64
        with self.assertRaises(ProfileError):
            decode_dossier_bundle(bundle)

        bundle = bytearray(encode_dossier_bundle(self.profiles[0]))
        profile_len, title_len, subtitle_len = bundle[7], bundle[8], bundle[9]
        offset = _rank_offset(bundle)
        for _ in range(bundle[5]):
            offset += 4 + bundle[offset + 2] + bundle[offset + 3]
        bundle[offset + 1] = 64
        with self.assertRaises(ProfileError):
            decode_dossier_bundle(bundle)

    def test_decoder_rejects_control_characters_in_catalog_text(self):
        bundle = bytearray(encode_dossier_bundle(self.profiles[0]))
        profile_len, title_len, subtitle_len = bundle[7], bundle[8], bundle[9]
        rank_offset = _rank_offset(bundle)
        bundle[rank_offset + 4 + bundle[rank_offset + 2]] = 0x01
        with self.assertRaises(ProfileError):
            decode_dossier_bundle(bundle)

        bundle = bytearray(encode_dossier_bundle(self.profiles[0]))
        profile_len, title_len, subtitle_len = bundle[7], bundle[8], bundle[9]
        offset = _rank_offset(bundle)
        for _ in range(bundle[5]):
            offset += 4 + bundle[offset + 2] + bundle[offset + 3]
        group_id_len, group_label_len = bundle[offset + 1], bundle[offset + 2]
        bundle[offset + 4 + group_id_len + group_label_len] = 0x7F
        with self.assertRaises(ProfileError):
            decode_dossier_bundle(bundle)

    def test_crc_changes_when_bundle_changes(self):
        bundle = encode_dossier_bundle(self.profiles[0])
        changed = bytearray(bundle)
        changed[-1] ^= 1
        self.assertNotEqual(bundle_crc32(bundle), bundle_crc32(changed))


if __name__ == "__main__":
    unittest.main()
