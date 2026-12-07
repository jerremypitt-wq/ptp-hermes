import hashlib, json, tempfile, unittest, zipfile
from pathlib import Path
from tools.service_center.horizon_profiles import ProfileError,builtin_profiles,delete_custom_profile,export_profile,import_profile,list_custom_profiles,save_profile,validate_profile
class ProfileStoreTests(unittest.TestCase):
 def setUp(self):
  self.profiles=builtin_profiles(); self.profile=self.profiles[0]
 def test_builtins_and_fixed_settings(self):
  self.assertEqual({p["profileId"] for p in self.profiles},{"builtin.hermes","builtin.horizon"})
  for p in self.profiles: self.assertEqual(p["ui"]["fixedOsSection"]["id"],"os.settings")
 def test_fixed_settings_immutable(self):
  bad=json.loads(json.dumps(self.profile)); bad["ui"]["fixedOsSection"]["removable"]=True
  with self.assertRaises(ProfileError): validate_profile(bad)
 def test_fixed_section_not_in_editable_menu(self):
  bad=json.loads(json.dumps(self.profile)); bad["ui"]["homeSections"].append({"id":"os.settings","label":"Настройки","icon":"settings","position":6})
  with self.assertRaises(ProfileError): validate_profile(bad)
 def test_network_hop_limit_is_bounded(self):
  bad=json.loads(json.dumps(self.profile)); bad["network"]["initialSetup"]["hopLimit"]=99
  with self.assertRaises(ProfileError): validate_profile(bad)
 def test_no_board_binding(self):
  bad=json.loads(json.dumps(self.profile)); bad["ui"]["boardId"]="board"
  with self.assertRaises(ProfileError): validate_profile(bad)
 def test_package_roundtrip(self):
  with tempfile.TemporaryDirectory() as tmp:
   root=Path(tmp); out=export_profile(self.profile,root/"profile"); got=import_profile(out,root/"imported")
   self.assertEqual(got["profileId"],self.profile["profileId"]); self.assertTrue((root/"imported/profile.json").exists())
 def test_asset_hash_roundtrip(self):
  with tempfile.TemporaryDirectory() as tmp:
   root=Path(tmp); src=root/"src"; (src/"logos").mkdir(parents=True); data=b"logo-bytes"; (src/"logos/logo.bin").write_bytes(data)
   p=json.loads(json.dumps(self.profile)); p["assets"]=[{"id":"logo.main","path":"logos/logo.bin","mediaType":"application/octet-stream","sha256":hashlib.sha256(data).hexdigest()}]
   package=export_profile(p,root/"profile",src); import_profile(package,root/"out")
   self.assertEqual((root/"out/assets/logos/logo.bin").read_bytes(),data)
 def test_hash_mismatch(self):
  with tempfile.TemporaryDirectory() as tmp:
   root=Path(tmp); (root/"src").mkdir(); (root/"src/logo").write_bytes(b"bad")
   p=json.loads(json.dumps(self.profile)); p["assets"]=[{"id":"logo","path":"logo","mediaType":"application/octet-stream","sha256":"0"*64}]
   with self.assertRaises(ProfileError): export_profile(p,root/"profile",root/"src")
 def test_custom_profile_save_list_delete(self):
  with tempfile.TemporaryDirectory() as tmp:
   root=Path(tmp)/"custom"; path=save_profile(self.profile,root/"my-profile")
   self.assertEqual(len(list_custom_profiles(root)),1)
   delete_custom_profile(path,root)
   self.assertEqual(list_custom_profiles(root),[])
 def test_cannot_delete_outside_custom_directory(self):
  with tempfile.TemporaryDirectory() as tmp:
   root=Path(tmp)/"custom"; root.mkdir()
   outside=Path(tmp)/"outside.json"; outside.write_text("{}")
   with self.assertRaises(ProfileError): delete_custom_profile(outside,root)
 def test_zip_slip(self):
  with tempfile.TemporaryDirectory() as tmp:
   package=Path(tmp)/"bad.hprofile"
   with zipfile.ZipFile(package,"w") as z: z.writestr("../escape","bad")
   with self.assertRaises(ProfileError): import_profile(package,Path(tmp)/"out")
if __name__=="__main__": unittest.main()
