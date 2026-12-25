import hashlib, json, queue, sys, tempfile, unittest, zipfile
from pathlib import Path
from unittest.mock import patch
ROOT=Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path: sys.path.insert(0,str(ROOT))
from tools.service_center.horizon_profiles import (ACCESS_PERMISSION_BITS,ACCESS_PERMISSION_LABELS,ProfileError,add_dossier_option,add_theme,builtin_profiles,delete_custom_profile,export_profile,import_profile,list_custom_profiles,rename_dossier_option,rename_theme,remove_dossier_option,remove_theme,save_profile,update_access_profile,update_theme_palette,set_wallet_options,validate_profile)
from tools.service_center.device_service import DeviceWorker,QueueWriter,resolve_serial_port
class PermissionMatrixTests(unittest.TestCase):
    def test_profile_permissions_have_firmware_bit_mapping(self):
        self.assertEqual(ACCESS_PERMISSION_BITS, {
            "chat.announcements.send": 1,
            "map.poi.publish.global": 2,
            "map.poi.edit.any": 4,
            "map.poi.delete.any": 8,
        })
        self.assertEqual(set(ACCESS_PERMISSION_LABELS), set(ACCESS_PERMISSION_BITS))


class ProfileStoreTests(unittest.TestCase):
 def setUp(self):
  self.profiles=builtin_profiles(); self.profile=self.profiles[0]
 def test_builtins_and_fixed_settings(self):
  self.assertEqual({p["profileId"] for p in self.profiles},{"builtin.hermes","builtin.horizon"})
  for p in self.profiles: self.assertEqual(p["ui"]["fixedOsSection"]["id"],"os.settings")

 def test_builtin_profiles_keep_distinct_product_identities(self):
  by_id={profile["profileId"]:profile for profile in self.profiles}
  self.assertEqual(by_id["builtin.hermes"]["name"],"Гермес")
  self.assertEqual(by_id["builtin.hermes"]["boot"]["profileName"],"ПТК «Гермес»")
  self.assertEqual(by_id["builtin.hermes"]["ui"]["branding"]["appTitle"],"ПТК «Гермес»")
  self.assertIn("ПТК «Гермес»",by_id["builtin.hermes"]["description"])
  self.assertEqual(by_id["builtin.horizon"]["name"],"Горизонт")
  self.assertEqual(by_id["builtin.horizon"]["boot"]["profileName"],"ПДА «ГОРИЗОНТ»")
  self.assertNotEqual(by_id["builtin.hermes"]["name"],by_id["builtin.horizon"]["name"])
 def test_fixed_settings_immutable(self):
  bad=json.loads(json.dumps(self.profile)); bad["ui"]["fixedOsSection"]["removable"]=True
  with self.assertRaises(ProfileError): validate_profile(bad)
 def test_fixed_section_not_in_editable_menu(self):
  bad=json.loads(json.dumps(self.profile)); bad["ui"]["homeSections"].append({"id":"os.settings","label":"Настройки","icon":"settings","position":6})
  with self.assertRaises(ProfileError): validate_profile(bad)
 def test_fixed_settings_menu_slot_is_reserved(self):
  bad=json.loads(json.dumps(self.profile)); bad["ui"]["homeSections"][0]["position"]=6
  with self.assertRaises(ProfileError): validate_profile(bad)

 def test_radio_channel_schema_is_bounded(self):
  bad=json.loads(json.dumps(self.profile)); bad["network"]["channels"]=[{"index":0,"name":"main","role":"primary","keyMode":"none"}]
  self.assertEqual(validate_profile(bad)["network"]["channels"][0]["index"],0)
  bad["network"]["channels"].append({"index":0,"name":"duplicate","role":"secondary","keyMode":"none"})
  with self.assertRaises(ProfileError): validate_profile(bad)
  bad=json.loads(json.dumps(self.profile)); bad["network"]["channels"]=[{"index":0,"name":"main","role":[],"keyMode":"none"}]
  with self.assertRaises(ProfileError): validate_profile(bad)

 def test_network_hop_limit_is_bounded(self):
  bad=json.loads(json.dumps(self.profile)); bad["network"]["initialSetup"]["hopLimit"]=99
  with self.assertRaises(ProfileError): validate_profile(bad)
 def test_profile_nesting_is_bounded(self):
  bad=json.loads(json.dumps(self.profile)); nested={}; cursor=nested
  for _ in range(70): cursor["next"]={}; cursor=cursor["next"]
  bad["metadata"] = nested
  with self.assertRaises(ProfileError): validate_profile(bad)

 def test_no_board_binding(self):
  bad=json.loads(json.dumps(self.profile)); bad["ui"]["boardId"]="board"
  with self.assertRaises(ProfileError): validate_profile(bad)
 def test_dossier_defaults_reference_known_rank_and_group(self):
  bad=json.loads(json.dumps(self.profile)); bad["dossier"]["defaults"]["rankId"]="rank.missing"
  with self.assertRaises(ProfileError): validate_profile(bad)
  bad=json.loads(json.dumps(self.profile)); bad["dossier"]["defaults"]["groupId"]="group.missing"
  with self.assertRaises(ProfileError): validate_profile(bad)
 def test_builtin_dossier_defaults_match_profile_options(self):
  for profile in self.profiles:
   dossier=profile["dossier"]; defaults=dossier["defaults"]
   self.assertIn(defaults["rankId"],{item["id"] for item in dossier["rankOptions"]})
   self.assertIn(defaults["groupId"],{item["id"] for item in dossier["groupOptions"]})
   self.assertLessEqual(len(defaults["callsign"]),39)
   self.assertLessEqual(len(defaults["characterName"]),39)

 def test_dossier_option_ids_labels_and_legacy_indices_are_unique(self):
  bad=json.loads(json.dumps(self.profile)); bad["dossier"]["rankOptions"][1]["id"]=bad["dossier"]["rankOptions"][0]["id"]
  with self.assertRaises(ProfileError): validate_profile(bad)
  bad=json.loads(json.dumps(self.profile)); bad["dossier"]["groupOptions"][1]["tag"]=bad["dossier"]["groupOptions"][0]["tag"]
  with self.assertRaises(ProfileError): validate_profile(bad)
  bad=json.loads(json.dumps(self.profile)); bad["dossier"]["accessProfiles"][0]["legacyRankIndex"]=99
  with self.assertRaises(ProfileError): validate_profile(bad)
  bad=json.loads(json.dumps(self.profile)); bad["dossier"]["accessProfiles"][0]["permissions"]=[{}]
  with self.assertRaises(ProfileError): validate_profile(bad)

 def test_dossier_editor_preserves_legacy_indices_and_ids(self):
  p=json.loads(json.dumps(self.profile)); old=p["dossier"]["rankOptions"][0]
  renamed=rename_dossier_option(p,"rank",old["id"],"Новое звание")
  self.assertEqual(renamed["dossier"]["rankOptions"][0]["id"],old["id"])
  self.assertEqual(renamed["dossier"]["rankOptions"][0]["legacyIndex"],old["legacyIndex"])
  added=add_dossier_option(renamed,"rank","Дополнительное звание")
  new=added["dossier"]["rankOptions"][-1]
  self.assertEqual(new["legacyIndex"],max(x["legacyIndex"] for x in p["dossier"]["rankOptions"])+1)
  self.assertNotIn(new["legacyIndex"],{x["legacyIndex"] for x in p["dossier"]["rankOptions"]})

 def test_access_profile_editor_updates_existing_and_creates_custom_rank(self):
  rank=self.profile["dossier"]["rankOptions"][2]
  existing=next(x for x in self.profile["dossier"]["accessProfiles"] if x["legacyRankIndex"]==rank["legacyIndex"])
  original_id=existing["id"]
  updated=update_access_profile(self.profile,rank["legacyIndex"],"Офицер связи",["chat.announcements.send","map.poi.delete.any","custom.audit.flag"])
  changed=next(x for x in updated["dossier"]["accessProfiles"] if x["legacyRankIndex"]==rank["legacyIndex"])
  self.assertEqual(changed["id"],original_id)
  self.assertEqual(changed["name"],"Офицер связи")
  self.assertEqual(changed["permissions"],["chat.announcements.send","map.poi.delete.any","custom.audit.flag"])
  self.assertEqual(updated["dossier"]["permissionMigration"],"customized")
  custom=add_dossier_option(self.profile,"rank","Штабист")
  new_rank=custom["dossier"]["rankOptions"][-1]
  custom=update_access_profile(custom,new_rank["id"],"Штабист",["map.poi.publish.global"])
  created=next(x for x in custom["dossier"]["accessProfiles"] if x["legacyRankIndex"]==new_rank["legacyIndex"])
  self.assertEqual(created["rankId"],new_rank["id"])
  renamed=rename_dossier_option(custom,"rank",new_rank["id"],"Связист")
  renamed["dossier"]["rankOptions"].reverse()
  self.assertIn(created,validate_profile(renamed)["dossier"]["accessProfiles"])
  invalid=json.loads(json.dumps(renamed))
  access=next(x for x in invalid["dossier"]["accessProfiles"] if x.get("rankId")==new_rank["id"])
  access["rankId"]="rank.somewhere.else"
  with self.assertRaises(ProfileError): validate_profile(invalid)
  self.assertEqual(created["id"],f"access.rank.{new_rank['legacyIndex']}")
  self.assertEqual(created["permissions"],["map.poi.publish.global"])

 def test_access_profile_rank_mapping_must_be_unique(self):
  bad=json.loads(json.dumps(self.profile))
  duplicate=json.loads(json.dumps(bad["dossier"]["accessProfiles"][0]))
  duplicate["id"]="access.duplicate"
  bad["dossier"]["accessProfiles"].append(duplicate)
  with self.assertRaises(ProfileError): validate_profile(bad)

 def test_access_profile_editor_rejects_unknown_rank_and_duplicate_permissions(self):
  with self.assertRaises(ProfileError):
   update_access_profile(self.profile,255,"Нет такого звания",[])
  rank=self.profile["dossier"]["rankOptions"][0]
  with self.assertRaises(ProfileError):
   update_access_profile(self.profile,rank["legacyIndex"],"Рядовой",["chat.announcements.send","chat.announcements.send"])
  with self.assertRaises(ProfileError):
   update_access_profile(self.profile,rank["legacyIndex"]," ",[])

 def test_dossier_editor_blocks_referenced_rank_and_default_deletion(self):
  p=json.loads(json.dumps(self.profile)); rank=p["dossier"]["rankOptions"][0]
  with self.assertRaises(ProfileError): remove_dossier_option(p,"rank",rank["id"])
  p["dossier"]["defaults"]["rankId"]=p["dossier"]["rankOptions"][-1]["id"]
  with self.assertRaises(ProfileError): remove_dossier_option(p,"rank",p["dossier"]["rankOptions"][-1]["id"])

 def test_group_catalog_is_capped_at_fifteen_and_keys_are_profile_scoped(self):
  p=json.loads(json.dumps(self.profile)); groups=p["dossier"]["groupOptions"]
  for n in range(10,15):
   p=add_dossier_option(p,"group",f"Подразделение {n+1}",f"G{n+1}")
  self.assertEqual(len(p["dossier"]["groupOptions"]),15)
  last=p["dossier"]["groupOptions"][-1]
  self.assertTrue(last["id"].startswith("group.custom."))
  with self.assertRaises(ProfileError): add_dossier_option(p,"group","Шестнадцатая","G16")
  bad=json.loads(json.dumps(p)); bad["dossier"]["groupOptions"].append(dict(last,id="group.extra.16",legacyIndex=16,label="Extra",tag="X16"))
  with self.assertRaises(ProfileError): validate_profile(bad)

 def test_builtin_group_ids_do_not_alias_across_different_catalogs(self):
  hermes,horizon=self.profiles
  hids={g["id"] for g in hermes["dossier"]["groupOptions"]}
  zids={g["id"] for g in horizon["dossier"]["groupOptions"]}
  self.assertTrue(hids.isdisjoint(zids))
  self.assertEqual({r["id"] for r in hermes["dossier"]["rankOptions"]},
                   {r["id"] for r in horizon["dossier"]["rankOptions"]})

 def test_dossier_editor_group_tag_and_duplicate_validation(self):
  p=json.loads(json.dumps(self.profile)); first=p["dossier"]["groupOptions"][0]
  edited=rename_dossier_option(p,"group",first["id"],"Новое подразделение","NEW")
  self.assertEqual(edited["dossier"]["groupOptions"][0]["tag"],"NEW")
  with self.assertRaises(ProfileError): add_dossier_option(edited,"group","Ещё одно","NEW")
  with self.assertRaises(ProfileError): rename_dossier_option(edited,"group",first["id"],"Новое подразделение","")

 def test_wallet_profile_toggle_and_currency_settings(self):
  disabled=set_wallet_options(self.profile,False)
  self.assertFalse(disabled["wallet"]["enabled"])
  enabled=set_wallet_options(self.profile,True,"Жетон",0)
  self.assertEqual(enabled["wallet"],{"enabled":True,"currencyLabel":"Жетон","decimalPlaces":0,
                                     "startingBalance":0,"applyStartingBalance":False})
  # Legacy profile without wallet field remains valid and is interpreted as disabled.
  legacy=json.loads(json.dumps(self.profile)); legacy.pop("wallet",None)
  self.assertEqual(validate_profile(legacy)["profileId"],self.profile["profileId"])

 def test_currency_forms_are_paired_and_bounded(self):
  forms=["талера","талеров"]
  p=set_wallet_options(self.profile,True,"талер",currency_forms=forms)
  forms.clear()
  self.assertEqual(validate_profile(p)["wallet"]["currencyForms"],["талера","талеров"])
  for bad in ([],["т"],["т",""],["x|y","z"],["x"*17,"y"],["a","b","c"],"xy",[12,15]):
   with self.assertRaises(ProfileError): set_wallet_options(self.profile,True,"т",currency_forms=bad)

 def test_wallet_profile_rejects_bad_values(self):
  for wallet in ({"enabled":1},{"enabled":True,"currencyLabel":""},
                 {"enabled":False,"decimalPlaces":True},
                 {"enabled":False,"unexpected":True}):
   bad=json.loads(json.dumps(self.profile)); bad["wallet"]=wallet
   with self.subTest(wallet=wallet), self.assertRaises(ProfileError): validate_profile(bad)
  with self.assertRaises(ProfileError): set_wallet_options(self.profile,1)
  with self.assertRaises(ProfileError): set_wallet_options(self.profile,True,"Жетон",2)
  with self.assertRaises(ProfileError): set_wallet_options(self.profile,True,"КР\nwalletEnabled=1")
 def test_schema_state_and_migration_enum_types_are_checked(self):
  for field,value in (("schemaVersion",True),("profileState",[])):
   bad=json.loads(json.dumps(self.profile)); bad[field]=value
   with self.subTest(field=field), self.assertRaises(ProfileError): validate_profile(bad)
  bad=json.loads(json.dumps(self.profile)); bad["dossier"]["permissionMigration"]=[]
  with self.assertRaises(ProfileError): validate_profile(bad)

 def test_malformed_nested_types_raise_profile_error_not_type_error(self):
  mutations=[
   lambda p:p["dossier"]["defaults"].update(rankId=[]),
   lambda p:p["dossier"]["defaults"].update(groupId={}),
   lambda p:p["ui"].update(defaultThemeVariant=[]),
   lambda p:p["themes"][0].update(defaultVariant=[]),
   lambda p:p["themes"][0].update(id=[]),
  ]
  for mutate in mutations:
   bad=json.loads(json.dumps(self.profile)); mutate(bad)
   with self.subTest(mutate=mutate), self.assertRaises(ProfileError): validate_profile(bad)

 def test_theme_default_variant_and_palette_are_validated(self):
  bad=json.loads(json.dumps(self.profile)); bad["ui"]["defaultThemeVariant"]="missing"
  with self.assertRaises(ProfileError): validate_profile(bad)
  bad=json.loads(json.dumps(self.profile)); bad["themes"][0]["variants"]["broken"]={"bg":"not-a-color"}
  with self.assertRaises(ProfileError): validate_profile(bad)


 def test_theme_create_rename_palette_and_delete(self):
  p=json.loads(json.dumps(self.profile))
  original=p["themes"][0]
  p=add_theme(p,"Полевой графит",original["id"])
  created=p["themes"][-1]
  self.assertEqual(created["name"],"Полевой графит")
  self.assertEqual(created["variants"],original["variants"])
  p=rename_theme(p,created["id"],"Технический")
  self.assertEqual(p["themes"][-1]["name"],"Технический")
  variant=next(iter(created["variants"]))
  p=update_theme_palette(p,created["id"],variant,{"bg":"#010203","accent":"#AABBCC","text":"#DDEEFF"})
  palette=p["themes"][-1]["variants"][variant]
  self.assertEqual((palette["bg"],palette["accent"],palette["text"]),("#010203","#AABBCC","#DDEEFF"))
  p=remove_theme(p,created["id"])
  self.assertNotIn(created["id"],{item["id"] for item in p["themes"]})

 def test_theme_operations_protect_last_theme_and_default(self):
  p=json.loads(json.dumps(self.profile))
  first=p["themes"][0]
  p["themes"]=[first]
  p["ui"]["defaultThemeId"]=first["id"]
  p["ui"]["defaultThemeVariant"]=next(iter(first["variants"]))
  with self.assertRaises(ProfileError): remove_theme(p,first["id"])
  p=add_theme(p,"Временная",first["id"])
  added=p["themes"][-1]
  p["ui"]["defaultThemeId"]=added["id"]
  p["ui"]["defaultThemeVariant"]=next(iter(added["variants"]))
  p=remove_theme(p,added["id"])
  self.assertEqual(p["ui"]["defaultThemeId"],first["id"])
  with self.assertRaises(ProfileError): rename_theme(p,first["id"]," ")

 def test_profile_typography_is_bounded_to_supported_cyrillic_families(self):
  p=json.loads(json.dumps(self.profile))
  p["ui"]["typography"]={"fontFamily":"consolas"}
  self.assertEqual(validate_profile(p)["ui"]["typography"]["fontFamily"],"consolas")
  p["ui"]["typography"]={"fontFamily":"not-a-font"}
  with self.assertRaises(ProfileError): validate_profile(p)
  p=json.loads(json.dumps(self.profile))
  p["ui"]["typography"]={"fontFamily":123}
  with self.assertRaises(ProfileError): validate_profile(p)

 def test_asset_metadata_paths_and_hashes_are_validated(self):
  bad=json.loads(json.dumps(self.profile)); bad["assets"]=[{"id":"logo","path":"../outside","mediaType":"image/png"}]
  with self.assertRaises(ProfileError): validate_profile(bad)
  bad=json.loads(json.dumps(self.profile)); bad["assets"]=[{"id":"logo","path":"logo.png","mediaType":"image/png","sha256":"not-a-hash"}]
  with self.assertRaises(ProfileError): validate_profile(bad)
  bad=json.loads(json.dumps(self.profile)); bad["assets"]=[{"id":"logo","path":"logo.png","mediaType":"image/png"},{"id":"logo","path":"other.png","mediaType":"image/png"}]
  with self.assertRaises(ProfileError): validate_profile(bad)

 def test_dossier_default_text_is_bounded(self):
  bad=json.loads(json.dumps(self.profile)); bad["dossier"]["defaults"]["callsign"]="x"*40
  with self.assertRaises(ProfileError): validate_profile(bad)
  bad=json.loads(json.dumps(self.profile)); bad["dossier"]["defaults"]["characterName"]="x"*40
  with self.assertRaises(ProfileError): validate_profile(bad)

 def test_builtin_profiles_resolve_from_frozen_bundle_root(self):
  with tempfile.TemporaryDirectory() as tmp:
   root=Path(tmp); target=root/"profiles/builtin"; target.mkdir(parents=True)
   source=Path(__file__).resolve().parents[2]/"profiles/builtin"
   for name in ("hermes.json","horizon.json"):
    (target/name).write_bytes((source/name).read_bytes())
   with patch("tools.service_center.horizon_profiles.sys._MEIPASS",str(root),create=True):
    loaded=builtin_profiles()
   self.assertEqual({p["profileId"] for p in loaded},{"builtin.hermes","builtin.horizon"})

 def test_asset_paths_reject_windows_reserved_and_control_names(self):
  for path in ("CON/logo.png","folder./logo.png","bad\x00name.png","bad?.png"):
   bad=json.loads(json.dumps(self.profile)); bad["assets"]=[{"id":"logo","path":path,"mediaType":"image/png"}]
   with self.subTest(path=repr(path)), self.assertRaises(ProfileError): validate_profile(bad)
  bad=json.loads(json.dumps(self.profile)); bad["assets"]=[
   {"id":"a","path":"Logo.png","mediaType":"image/png"},
   {"id":"b","path":"logo.PNG","mediaType":"image/png"},
  ]
  with self.assertRaises(ProfileError): validate_profile(bad)

 def test_package_roundtrip(self):
  with tempfile.TemporaryDirectory() as tmp:
   root=Path(tmp); out=export_profile(self.profile,root/"profile"); got=import_profile(out,root/"imported")
   self.assertEqual(got["profileId"],self.profile["profileId"]); self.assertTrue((root/"imported/profile.json").exists())
 def test_import_refuses_existing_destination_without_mutation(self):
  with tempfile.TemporaryDirectory() as tmp:
   root=Path(tmp); package=export_profile(self.profile,root/"profile")
   destination=root/"existing"; destination.mkdir(); sentinel=destination/"keep.txt"; sentinel.write_text("keep")
   with self.assertRaises(ProfileError): import_profile(package,destination)
   self.assertEqual(sentinel.read_text(),"keep")

 def test_export_never_overwrites_source_asset(self):
  with tempfile.TemporaryDirectory() as tmp:
   root=Path(tmp); source=root/"same.hprofile"; source.write_bytes(b"asset-source")
   profile=json.loads(json.dumps(self.profile)); profile["assets"]=[{"id":"same","path":"same.hprofile","mediaType":"application/octet-stream","sha256":hashlib.sha256(b"asset-source").hexdigest()}]
   with self.assertRaises(ProfileError): export_profile(profile,source,root)
   self.assertEqual(source.read_bytes(),b"asset-source")

 def test_custom_profile_save_enforces_profile_file_size(self):
  with tempfile.TemporaryDirectory() as tmp:
   large=json.loads(json.dumps(self.profile)); large["metadata"]="x"*(2*1024*1024)
   with self.assertRaises(ProfileError): save_profile(large,Path(tmp)/"large.json")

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

class DeviceServiceTests(unittest.TestCase):
 def test_queue_writer_forwards_text(self):
  events=queue.Queue(); writer=QueueWriter(events)
  self.assertEqual(writer.write("device log"),10)
  self.assertEqual(events.get_nowait(),("log","device log"))

 def test_worker_restores_process_streams_before_done(self):
  events=queue.Queue(); original_stdout=sys.stdout; original_stderr=sys.stderr
  class Worker(DeviceWorker):
   def go(self):
    self.events.put(("stage","running"))
    print("worker output")
    return True,"ok"
  worker=Worker(events); worker.start(); worker.join(timeout=5)
  self.assertFalse(worker.is_alive())
  self.assertIs(sys.stdout,original_stdout); self.assertIs(sys.stderr,original_stderr)
  result=[]
  while not events.empty(): result.append(events.get_nowait())
  self.assertEqual(result[0],("stage","running"))
  self.assertIn(("log","worker output"),result)
  self.assertEqual(result[-1],("done",True,"ok"))

 def test_worker_exception_reports_failure_and_restores_streams(self):
  events=queue.Queue(); original_stdout=sys.stdout; original_stderr=sys.stderr
  class Worker(DeviceWorker):
   def go(self): raise ValueError("device rejected operation")
  worker=Worker(events); worker.start(); worker.join(timeout=5)
  self.assertFalse(worker.is_alive())
  self.assertIs(sys.stdout,original_stdout); self.assertIs(sys.stderr,original_stderr)
  result=[]
  while not events.empty(): result.append(events.get_nowait())
  self.assertTrue(any(event[0]=="log" and "ValueError" in event[1] for event in result))
  self.assertEqual(result[-1],("done",False,"device rejected operation"))

 def test_shared_port_resolver_preserves_vid(self):
  ports=[type("Port",(),{"device":"COM8","vid":0x303A})()]
  port,vid,note=resolve_serial_port(
   "Авто","Авто",lambda:(ports,None),lambda found:(found[0].device,"auto"),
   lambda _choice:None)
  self.assertEqual((port,vid,note),("COM8",0x303A,"auto"))
  port,vid,note=resolve_serial_port(
   "COM9 [1A86:7523]","Авто",lambda:([],None),lambda _found:(None,"unused"),
   lambda _choice:0x1A86)
  self.assertEqual((port,vid,note),("COM9",0x1A86,""))
  with self.assertRaises(ValueError):
   resolve_serial_port("Авто","Авто",lambda:([],None),lambda _found:(None,"none"),lambda _choice:None)
  with self.assertRaises(ValueError):
   resolve_serial_port("Авто","Авто",lambda:(None,"enumeration failed"),lambda _found:(None,""),lambda _choice:None)

if __name__=="__main__": unittest.main()
