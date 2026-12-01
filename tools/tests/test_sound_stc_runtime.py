"""Real sound/STC implementations with captured I2C/GPIO, not hardware proof."""
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]
ARDUINO=r'''#pragma once
#include <cstdint>
inline uint32_t clockMs=0;
inline unsigned gpioCalls=0,tones=0,offCalls=0;
constexpr int OUTPUT=1,INPUT=0,LOW=0;
inline uint32_t millis(){return clockMs;}
inline void delay(unsigned ms){clockMs+=ms;}
inline void pinMode(int,int){++gpioCalls;}
inline void digitalWrite(int,int){++gpioCalls;}
inline void tone(int,unsigned){++tones;}
inline void noTone(int){++offCalls;}
'''
WIRE=r'''#pragma once
#include <cstdint>
#include <vector>
struct WireStub {
 std::vector<uint8_t> commands;bool fail=false;
 void beginTransmission(int){} int endTransmission(){return fail ? 1 : 0;}
 void write(uint8_t c){commands.push_back(c);}
 void end(){} void begin(int,int,int){}
};
inline WireStub Wire;
'''
MAIN=r'''
#include <Arduino.h>
#include <Wire.h>
#include "germes/GermesConfig.h"
#include "germes/GermesSound.h"
#include "germes/GermesStc.h"
#include <cassert>
GermesConfig &GermesConfig::instance(){static GermesConfig c;return c;}
int main(){
 auto &stc=GermesStc::instance();auto &sound=GermesSound::instance();
 assert(stc.begin());Wire.commands.clear();sound.init();
#if GERMES_PANEL_RGB
 assert(!gpioCalls && Wire.commands.back()==247);
 stc.buzzer(false);assert(Wire.commands.back()==247 && Wire.commands.size()==2);
 Wire.fail=true;stc.buzzer(true);Wire.fail=false;
 stc.buzzer(false);assert(Wire.commands.back()==247);
 Wire.commands.clear();
 for(int brightness=0;brightness<256;++brightness)stc.setBrightness(brightness);
 for(auto command:Wire.commands)assert(command<=245);
#endif
 auto &cfg=GermesConfig::instance();
 for(unsigned set=0;set<3;++set){
  cfg.silent=false;cfg.soundSet=set;sound.play(GermesSound::MESSAGE);assert(sound.busy());
  for(unsigned n=0;n<12;++n){clockMs+=200;sound.tick();}
  assert(!sound.busy());
#if GERMES_PANEL_RGB
  assert(Wire.commands.back()==247);
#endif
 }
 sound.play(GermesSound::MESSAGE);cfg.silent=true;sound.tick();assert(!sound.busy());
 sound.stop();assert(!sound.busy());
#if GERMES_PANEL_RGB
 assert(Wire.commands.back()==247 && !tones);
#else
 assert(tones && offCalls);
#endif
}
'''
class SoundStc(unittest.TestCase):
 def test_sound_stop_and_brightness_commands(self):
  with tempfile.TemporaryDirectory() as folder:
   p=Path(folder);(p/'util').mkdir()
   (p/'Arduino.h').write_text(ARDUINO);(p/'Wire.h').write_text(WIRE)
   (p/'util/ILog.h').write_text('#define ILOG_INFO(...) ((void)0)\n#define ILOG_ERROR(...) ((void)0)\n')
   (p/'main.cpp').write_text(MAIN)
   for panel in ('35','50','70'):
    binary=p/('sound'+panel)
    subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror','-DARCH_ESP32','-DGERMES_PANEL_'+panel,'-I',str(p),'-I',str(ROOT/'src'),str(ROOT/'src/germes/GermesSound.cpp'),str(ROOT/'src/germes/GermesStc.cpp'),str(p/'main.cpp'),'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
if __name__=='__main__':unittest.main()
