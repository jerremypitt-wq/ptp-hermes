"""Execute the real pinned system-buzzer source; Hermes STC audio is tested separately."""
from pathlib import Path
import gzip
import hashlib
import importlib.util
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('system_buzz_overlay',ROOT/'fw/overlay.py')
overlay=importlib.util.module_from_spec(spec);spec.loader.exec_module(overlay)
STUB=r'''#pragma once
#include <cstdint>
constexpr int meshtastic_Config_DeviceConfig_BuzzerMode_DISABLED=1;
constexpr int meshtastic_Config_DeviceConfig_BuzzerMode_NOTIFICATIONS_ONLY=2;
struct Config {struct {int buzzer_mode=0;int buzzer_gpio=0;}device;};
inline Config config;
inline int tones=0,delays=0;
inline void tone(int,int,int){++tones;}
extern "C" inline void delay(uint32_t){++delays;}
'''
MAIN=r'''
#include "configuration.h"
#include <cassert>
void playStartMelody();void playShutdownMelody();void playBeep();void playGPSEnableBeep();
int main(){
 for(int gpio:{0,8,3,19,20}){
  config.device.buzzer_gpio=gpio;config.device.buzzer_mode=0;tones=delays=0;
  playStartMelody();playShutdownMelody();playBeep();playGPSEnableBeep();
#ifdef HORIZON_PANEL_50
  assert(tones==0 && delays==0 && config.device.buzzer_gpio==gpio);
#else
  assert(tones>0 && delays>0);
#endif
 }
}
'''
class SystemBuzz(unittest.TestCase):
 def test_real_system_audio_cannot_take_radio_or_rgb_pins(self):
  original=gzip.decompress((ROOT/'tools/tests/fixtures/overlay/buzz.cpp.gz').read_bytes())
  self.assertEqual(hashlib.sha256(original).hexdigest(),overlay.BUZZ_SHA256)
  with tempfile.TemporaryDirectory() as d:
   p=Path(d);cpp=p/'buzz.cpp';cpp.write_bytes(original)
   for _ in range(2):overlay.apply_managed(overlay.prepare_managed(str(cpp),overlay.BUZZ_SHA256,overlay.BUZZ_PATCHES),False)
   (p/'NodeDB.h').write_text('#pragma once\n')
   (p/'buzz.h').write_text('#pragma once\n')
   (p/'configuration.h').write_text(STUB)
   (p/'main.cpp').write_text('#include <initializer_list>\n'+MAIN)
   for panel in ('35','50','70'):
    exe=p/('buzz'+panel)
    subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror','-DARCH_ESP32','-DPIN_BUZZER=8','-DHORIZON_PANEL_'+panel,'-I',str(p),str(cpp),str(p/'main.cpp'),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
   overlay.revert_managed(overlay.prepare_managed(str(cpp),overlay.BUZZ_SHA256,overlay.BUZZ_PATCHES,revert=True),False)
   self.assertEqual(cpp.read_bytes(),original)
 def test_overlay_cli_protects_the_real_system_audio(self):
  from test_overlay_storage import make_fw,run_overlay
  original=gzip.decompress((ROOT/'tools/tests/fixtures/overlay/buzz.cpp.gz').read_bytes())
  with tempfile.TemporaryDirectory() as d:
   fw=make_fw(Path(d)/'fw');cpp=fw/'src/buzz/buzz.cpp';cpp.parent.mkdir();cpp.write_bytes(original)
   for _ in range(2):
    result=run_overlay(fw,'--panel','50','--env','elecrow-adv-50-horizon')
    self.assertEqual(result.returncode,0,result.stdout+result.stderr)
    self.assertIn(b'saved buzzer_gpio must never take',cpp.read_bytes())
   result=run_overlay(fw,'--panel','50','--env','elecrow-adv-50-horizon','--revert')
   self.assertEqual(result.returncode,0,result.stdout+result.stderr)
   self.assertEqual(cpp.read_bytes(),original)
if __name__=='__main__':unittest.main()
