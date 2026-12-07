#!/usr/bin/env python3
import hashlib
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

ROOT=Path(__file__).resolve().parents[2]
import sys
if str(ROOT) not in sys.path:
    sys.path.insert(0,str(ROOT))

from tools.service_center import profile_store


class HorizonProfileStoreTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory()
        self.user_dir=Path(self.temp.name)/"profiles"
        self.user_dir.mkdir()
        self.source=ROOT/"profiles"/"examples"/"horizon-stalker.profile.json"
        with patch.object(profile_store,"USER_PROFILE_DIR",self.user_dir):
            self.profile=profile_store.new_profile_from(self.source,"store-test","Тестовый профиль")

    def tearDown(self):
        self.temp.cleanup()

    def test_saves_custom_bundle_and_copies_logo_with_hash(self):
        original=self.source.read_bytes()
        with patch.object(profile_store,"USER_PROFILE_DIR",self.user_dir):
            path=profile_store.save_user_profile(self.profile,source_path=self.source)
            self.assertTrue(path.is_file())
            data=json.loads(path.read_text(encoding="utf-8"))
            logo=data["startup"]["logo"]
            asset=(path.parent/Path(*Path(logo["path"]).parts))
            self.assertTrue(asset.is_file())
            self.assertEqual(hashlib.sha256(asset.read_bytes()).hexdigest(),logo["sha256"])
            loaded=profile_store.load_profile(path)
            self.assertEqual("store-test",loaded["id"])
        self.assertEqual(original,self.source.read_bytes(),"built-in profile must not be modified")

    def test_new_logo_is_copied_into_bundle(self):
        logo=Path(self.temp.name)/"custom.png"
        logo.write_bytes(b"test image bytes")
        with patch.object(profile_store,"USER_PROFILE_DIR",self.user_dir):
            path=profile_store.save_user_profile(self.profile,source_path=self.source,pending_logo=logo)
            data=json.loads(path.read_text(encoding="utf-8"))
            self.assertEqual("assets/custom.png",data["startup"]["logo"]["path"])
            self.assertEqual(hashlib.sha256(logo.read_bytes()).hexdigest(),data["startup"]["logo"]["sha256"])
            self.assertEqual(logo.read_bytes(),(path.parent/"assets"/"custom.png").read_bytes())

    def test_invalid_profile_id_is_rejected(self):
        self.profile["id"]="../outside"
        with patch.object(profile_store,"USER_PROFILE_DIR",self.user_dir):
            with self.assertRaises(profile_store.ProfileStoreError):
                profile_store.save_user_profile(self.profile,source_path=self.source)

    def test_invalid_asset_traversal_is_rejected(self):
        self.profile["startup"]["logo"]={"path":"../outside.png"}
        with patch.object(profile_store,"USER_PROFILE_DIR",self.user_dir):
            with self.assertRaises(profile_store.ProfileStoreError):
                profile_store.save_user_profile(self.profile,source_path=self.source)

    def test_profile_without_logo_saves_cleanly(self):
        hermes=profile_store.new_profile_from(ROOT/"profiles"/"examples"/"hermes-field.profile.json",
                                              "hermes-store-test","Hermes local copy")
        hermes["startup"]["logo"]=None
        with patch.object(profile_store,"USER_PROFILE_DIR",self.user_dir):
            path=profile_store.save_user_profile(hermes)
            self.assertTrue(path.is_file())
            self.assertIsNone(json.loads(path.read_text(encoding="utf-8"))["startup"]["logo"])


if __name__=="__main__":
    unittest.main()
