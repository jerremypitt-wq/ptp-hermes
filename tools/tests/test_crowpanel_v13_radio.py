"""Compile the exact upstream variant plus the managed V1.3 pin correction."""
from pathlib import Path
import hashlib
import importlib.util
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('radio_overlay',ROOT/'fw/overlay.py')
overlay=importlib.util.module_from_spec(spec);spec.loader.exec_module(overlay)

class RadioPins(unittest.TestCase):
 def test_exact_variant_upgrade_revert_and_pin_matrix(self):
  original=(ROOT/'tools/tests/fixtures/overlay/elecrow_variant.h').read_bytes()
  self.assertEqual(hashlib.sha256(original).hexdigest(),overlay.RADIO_VARIANT_SHA256)
  with tempfile.TemporaryDirectory() as d:
   p=Path(d);header=p/'variant.h';header.write_bytes(original)
   for _ in range(2):
    overlay.apply_managed(overlay.prepare_managed(str(header),overlay.RADIO_VARIANT_SHA256,overlay.RADIO_VARIANT_PATCHES),False)
   for panel,crow,legacy,cs,busy in [('50',2,False,8,2),('50',2,True,0,2),('70',2,False,0,2),('35',1,False,0,46)]:
    code='#include "variant.h"\n'
    for name,value in [('LORA_CS',cs),('SX126X_CS',cs),('LORA_DIO2',busy),('SX126X_BUSY',busy),('LORA_SCK',10 if crow==1 else 5),('LORA_RESET',2 if crow==1 else 19),('LORA_DIO1',1 if crow==1 else 20)]:
     code+=f'static_assert({name}=={value},"{name}");\n'
    code+='static_assert(HAS_GPS=='+('0' if panel in ('35','50') else '1')+',"GPS slot ownership");\n'
    if panel=='50': code+='#ifdef PIN_BUZZER\n#error GPIO8 cannot be both buzzer and radio CS\n#endif\n'
    cpp=p/'pins.cpp';cpp.write_text(code)
    cmd=['g++','-std=c++17','-Werror','-fsyntax-only',f'-DCROW_SELECT={crow}',f'-DHORIZON_PANEL_{panel}',str(cpp)]
    if legacy:cmd.append('-DHORIZON_RADIO_LEGACY_PINOUT')
    subprocess.run(cmd,check=True)
   overlay.revert_managed(overlay.prepare_managed(str(header),overlay.RADIO_VARIANT_SHA256,overlay.RADIO_VARIANT_PATCHES,revert=True),False)
   self.assertEqual(header.read_bytes(),original)
 def test_overlay_cli_reaches_firmware_variant(self):
  from test_overlay_storage import make_fw,run_overlay
  with tempfile.TemporaryDirectory() as d:
   fw=make_fw(Path(d)/'fw')
   header=fw/'variants/esp32s3/elecrow_panel/variant.h';header.parent.mkdir(parents=True)
   original=(ROOT/'tools/tests/fixtures/overlay/elecrow_variant.h').read_bytes();header.write_bytes(original)
   result=run_overlay(fw)
   self.assertEqual(result.returncode,0,result.stdout+result.stderr)
   self.assertIn(b'#define LORA_CS 8',header.read_bytes())
   result=run_overlay(fw,'--revert')
   self.assertEqual(result.returncode,0,result.stdout+result.stderr)
   self.assertEqual(header.read_bytes(),original)
 def test_upgrade_previous_wrong_pin_patch(self):
  original=(ROOT/'tools/tests/fixtures/overlay/elecrow_variant.h').read_bytes()
  with tempfile.TemporaryDirectory() as d:
   header=Path(d)/'variant.h';header.write_bytes(original)
   overlay.apply_managed(overlay.prepare_managed(str(header),overlay.RADIO_VARIANT_SHA256,overlay.PREVIOUS_RADIO_VARIANT_PATCHES),False)
   overlay.apply_managed(overlay.prepare_managed(str(header),overlay.RADIO_VARIANT_SHA256,overlay.RADIO_VARIANT_PATCHES,previous=(overlay.PREVIOUS_RADIO_VARIANT_PATCHES,overlay.RADIO_FACTORY_V1_PATCHES)),False)
   self.assertIn(b'#define LORA_CS 8',header.read_bytes())
   self.assertNotIn(b'#define LORA_DIO2 8',header.read_bytes())
   overlay.revert_managed(overlay.prepare_managed(str(header),overlay.RADIO_VARIANT_SHA256,overlay.RADIO_VARIANT_PATCHES,revert=True),False)
   self.assertEqual(header.read_bytes(),original)
 def test_unknown_variant_refused(self):
  with tempfile.TemporaryDirectory() as d:
   p=Path(d)/'variant.h';p.write_text('// unknown board\n')
   with self.assertRaises(ValueError):overlay.prepare_managed(str(p),overlay.RADIO_VARIANT_SHA256,overlay.RADIO_VARIANT_PATCHES)
if __name__=='__main__':unittest.main()
