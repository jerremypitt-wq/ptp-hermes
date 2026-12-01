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
 void beginTransmission(int)=delete; int endTransmission()=delete;
 void write(uint8_t)=delete;
 void end()=delete; void begin(int,int,int)=delete;
};
inline WireStub Wire;
'''
LGFX='#pragma once\n#include <cstddef>\n#include <cstdint>\n#include <Wire.h>\nnamespace lgfx { namespace i2c {\nstruct Result { bool ok=true; int number=0;bool has_value()const{return ok;}int value()const{return number;} };\ninline int pinSda=15,pinScl=16,initCalls=0,writes=0,reads=0;inline bool failWrites=false;\ninline Result init(int,int sda,int scl){++initCalls;pinSda=sda;pinScl=scl;return {!Wire.fail,0};}\ninline Result getPinSDA(int){return {true,pinSda};}\ninline Result getPinSCL(int){return {true,pinScl};}\ninline Result transactionWrite(int,int,const uint8_t *data,uint8_t len,uint32_t){++writes;for(int i=0;i<len;++i)Wire.commands.push_back(data[i]);return {!Wire.fail && !failWrites,0};}\ninline Result transactionWriteRead(int,int,const uint8_t *,uint8_t,uint8_t *out,size_t len,uint32_t){++reads;for(size_t i=0;i<len;++i)out[i]=0;return {!Wire.fail,0};}\n}}\n'
MAIN=r'''
#include <Arduino.h>
#include <Wire.h>
#include "germes/GermesConfig.h"
#include "germes/GermesSound.h"
#include "germes/GermesStc.h"
#include "germes/GermesRtc.h"
#include "germes/GermesI2cBus.h"
#include <LovyanGFX.hpp>
#include <cassert>
GermesConfig &GermesConfig::instance(){static GermesConfig c;return c;}
int main(){
 auto &stc=GermesStc::instance();auto &sound=GermesSound::instance();
#if GERMES_PANEL_RGB
 assert(GermesI2cBus::begin());assert(GermesI2cBus::begin());assert(lgfx::i2c::initCalls==1);
 assert(stc.begin());
 auto &rtc=GermesRtc::instance();
 lgfx::i2c::failWrites=true;assert(!rtc.begin());
 lgfx::i2c::failWrites=false;assert(rtc.begin());
 assert(rtc.setEpoch(1700000000));assert(lgfx::i2c::reads>0);
 uint8_t byte=1;
 int writes=lgfx::i2c::writes;
 lgfx::i2c::pinSda=3;
 assert(!GermesI2cBus::begin());assert(!GermesI2cBus::write(0x30,&byte,1));
 assert(lgfx::i2c::writes==writes && lgfx::i2c::initCalls==1);
 lgfx::i2c::pinSda=15;
 assert(!GermesI2cBus::write(0x30,&byte,256));
 Wire.fail=true;assert(!rtc.setEpoch(1700000000));Wire.fail=false;
#else
 assert(!stc.begin());
#endif
 Wire.commands.clear();sound.init();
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
   (p/'Arduino.h').write_text(ARDUINO);(p/'Wire.h').write_text(WIRE);(p/'LovyanGFX.hpp').write_text(LGFX)
   (p/'util/ILog.h').write_text('#define ILOG_INFO(...) ((void)0)\n#define ILOG_ERROR(...) ((void)0)\n#define ILOG_WARN(...) ((void)0)\n')
   (p/'main.cpp').write_text(MAIN)
   for panel in ('35','50','70'):
    binary=p/('sound'+panel)
    subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror','-DARCH_ESP32','-DGERMES_PANEL_'+panel,'-I',str(p),'-I',str(ROOT/'src'),str(ROOT/'src/germes/GermesSound.cpp'),str(ROOT/'src/germes/GermesStc.cpp'),str(ROOT/'src/germes/GermesI2cBus.cpp'),str(ROOT/'src/germes/GermesRtc.cpp'),str(p/'main.cpp'),'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
if __name__=='__main__':unittest.main()
