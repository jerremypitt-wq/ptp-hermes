"""Recovery of installed 2.8.2 libdeps, including the real build hook. No hardware proof."""
from pathlib import Path
import hashlib
import importlib.util
import sys
import tempfile
import unittest
from unittest.mock import patch as mock_patch
ROOT=Path(__file__).resolve().parents[2]
def module(name):
 spec=importlib.util.spec_from_file_location(name,ROOT/'fw'/f'{name}.py')
 obj=importlib.util.module_from_spec(spec);spec.loader.exec_module(obj);return obj
patch=module('rgb_cache');manager=module('overlay')
SOURCE=(ROOT/'tools/tests/fixtures/rgb_cache/Bus_RGB.cpp').read_bytes()
class RgbRecovery(unittest.TestCase):
 def legacy_install(self,path,raw):
  path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(raw)
  # Only tests may recreate the retired release to exercise recovery.
  item=manager.prepare_managed(str(path),patch.SOURCE_HASH,patch.PATCHES)
  manager.apply_managed(item,False)
 def test_recover_clean_and_old_install_repeat_and_fail_closed(self):
  self.assertEqual(hashlib.sha256(SOURCE).hexdigest(),patch.SOURCE_HASH)
  for newline in (b'\n',b'\r\n'):
   with tempfile.TemporaryDirectory() as folder:
    root=Path(folder)/'LovyanGFX';path=root/patch.RELATIVE
    raw=SOURCE.replace(b'\n',newline)
    self.legacy_install(path,raw)
    self.assertEqual(patch.installed(folder),[root])
    for item in patch.prepare(root,manager):manager.revert_managed(item,False)
    self.assertEqual(path.read_bytes(),raw)
    self.assertFalse(Path(str(path)+'.stock-horizon').exists())
    for item in patch.prepare(root,manager):manager.revert_managed(item,False)
    self.assertEqual(path.read_bytes(),raw)
    with self.assertRaises(ValueError):patch.prepare(root,manager,revert=False)
    path.write_bytes(raw+b'// unknown source\n')
    with self.assertRaises(ValueError):patch.prepare(root,manager)
 def test_real_standalone_build_hook_restores_installed_library(self):
  class Env:
   def __init__(self,root,deps):self.root=root;self.deps=deps
   def subst(self,text):
    for old,new in (('$PROJECT_DIR',str(self.root)),('$PROJECT_LIBDEPS_DIR',str(self.deps)),('$PIOENV','elecrow-adv-50-horizon')):
     text=text.replace(old,new)
    return text
  with tempfile.TemporaryDirectory() as folder:
   deps=Path(folder);root=deps/'elecrow-adv-50-horizon'/'LovyanGFX';path=root/patch.RELATIVE
   self.legacy_install(path,SOURCE)
   # The unrelated text patch is a double; RGB discovery/validation/restore
   # and the production SCons hook are executed without copying their code.
   import types
   text=types.SimpleNamespace(installed=lambda _: [deps/'device-ui'],prepare=lambda *_: [])
   oldpath=sys.path[:]
   try:
    with mock_patch.dict(sys.modules,{'deviceui_text':text,'rgb_cache':patch}):
     namespace={'env':Env(ROOT,deps),'Import':lambda _:None}
     hook=(ROOT/'bin/patch_deviceui_text.py').read_text()
     exec(compile(hook,'patch_deviceui_text.py','exec'),namespace)
     self.assertEqual(path.read_bytes(),SOURCE)
     exec(compile(hook,'patch_deviceui_text.py','exec'),namespace)
     self.assertEqual(path.read_bytes(),SOURCE)
   finally:sys.path[:]=oldpath
 def test_rgb_profiles_no_longer_use_experimental_allocation(self):
  for panel in ('35','50','70'):
   source=(ROOT/f'variants/elecrow-adv-{panel}/config.h').read_text()
   self.assertNotIn('HorizonRgbAllocation',source)
  overlay=(ROOT/'fw/overlay.py').read_text()
  self.assertIn('for item in rgb_items:\n        revert_managed(item, args.dry_run)',overlay)
if __name__=='__main__':unittest.main()
