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
LGFX=r'''#pragma once
#include <cstddef>
#include <cstdint>
#include <Wire.h>
namespace lgfx { namespace i2c {
struct Result { bool ok=true; int number=0; bool has_value()const{return ok;} int value()const{return number;} int error()const{return 7;} };
inline int pinSda=15,pinScl=16,initCalls=0,writes=0,reads=0;
inline bool failWrites=false, fuelAbsent=true;
inline uint16_t soc=80*256+64;
inline uint32_t lastFrequency=0;
inline Result init(int,int sda,int scl){++initCalls;pinSda=sda;pinScl=scl;return {!Wire.fail,0};}
inline Result getPinSDA(int){return {true,pinSda};}
inline Result getPinSCL(int){return {true,pinScl};}
inline Result transactionWrite(int,int,const uint8_t *data,uint8_t len,uint32_t freq){
 ++writes;lastFrequency=freq;for(int i=0;i<len;++i)Wire.commands.push_back(data[i]);
 return {!Wire.fail && !failWrites,0};
}
inline Result transactionRead(int port,int address,uint8_t *out,uint8_t len,uint32_t freq){
 ++reads;lastFrequency=freq;
 if(Wire.fail || port!=0 || address!=0x54 || !len) return {false,0};
 for(unsigned i=0;i<len;++i) out[i]=uint8_t(i+1);
 return {true,0};
}
inline Result transactionWriteRead(int,int address,const uint8_t *reg,uint8_t,uint8_t *out,size_t len,uint32_t freq){
 ++reads;lastFrequency=freq;for(size_t i=0;i<len;++i)out[i]=0;
 if(address==0x36 && len==2){
  uint16_t value=*reg==0x02?51200:*reg==0x04?soc:*reg==0x16?0xfff6:0x0012;
  out[0]=value>>8;out[1]=value&255;
 }
 return {!Wire.fail && !(address==0x36 && fuelAbsent),0};
}
}}
'''
MAIN=r'''
#include <Arduino.h>
#include <Wire.h>
#include "horizon/HorizonConfig.h"
#include "horizon/HorizonSound.h"
#include "horizon/HorizonBacklight.h"
#include "horizon/HorizonStc.h"
#include "horizon/HorizonRtc.h"
#include "horizon/HorizonFuel.h"
#include "horizon/HorizonHardware.h"
#include "horizon/HorizonI2cBus.h"
#include <LovyanGFX.hpp>
#include <cassert>
HorizonConfig &HorizonConfig::instance(){static HorizonConfig c;return c;}
int main(){
 auto &stc=HorizonStc::instance();auto &sound=HorizonSound::instance();
#if HORIZON_PANEL_RGB
 assert(HorizonI2cBus::begin());assert(HorizonI2cBus::begin());assert(lgfx::i2c::initCalls==0);
 uint8_t gnss[120]={};
 assert(!HorizonI2cBus::read(0x54,nullptr,1));
 assert(!HorizonI2cBus::read(0x54,gnss,0));
 assert(!HorizonI2cBus::read(0x54,gnss,256));
 assert(lgfx::i2c::reads==0);
 assert(HorizonI2cBus::read(0x54,gnss,sizeof(gnss)));
 assert(gnss[0]==1 && gnss[119]==120 && lgfx::i2c::lastFrequency==400000);
 Wire.fail=true;assert(!HorizonI2cBus::read(0x54,gnss,4));Wire.fail=false;
 assert(lgfx::i2c::writes==0 && lgfx::i2c::initCalls==0 && lgfx::i2c::reads==2);
 assert(stc.begin());assert(lgfx::i2c::lastFrequency==100000);
 auto &rtc=HorizonRtc::instance();
 lgfx::i2c::failWrites=true;assert(!rtc.begin());
 lgfx::i2c::failWrites=false;assert(rtc.begin());
 assert(rtc.setEpoch(1700000000));assert(lgfx::i2c::reads>0);
 uint8_t byte=1;
 int writes=lgfx::i2c::writes;
 lgfx::i2c::pinSda=3;
 assert(!HorizonI2cBus::begin());assert(!HorizonI2cBus::write(0x30,&byte,1));
 assert(lgfx::i2c::writes==writes && lgfx::i2c::initCalls==0);
 lgfx::i2c::pinSda=15;
 assert(!HorizonI2cBus::write(0x30,&byte,256));
 Wire.fail=true;assert(!rtc.setEpoch(1700000000));Wire.fail=false;
 // Actual optional-gauge driver NACK followed by real STC commands. No
 // reinitialization/takeover is allowed between these transactions.
 int inits=lgfx::i2c::initCalls;
 int readsBefore=lgfx::i2c::reads;
 assert(!HorizonFuel::instance().begin());
#if HORIZON_HAS_EXTERNAL_FUEL
 assert(lgfx::i2c::reads==readsBefore+1);
#else
 assert(lgfx::i2c::reads==readsBefore); // Stock board does not probe imaginary fuel hardware.
#endif
 stc.disableAmplifier();assert(Wire.commands.back()==249);
 stc.buzzer(false);assert(Wire.commands.back()==247);
 assert(lgfx::i2c::lastFrequency==100000 && lgfx::i2c::initCalls==inits);
 assert(rtc.begin());
#else
 assert(!stc.begin());
#endif
#if HORIZON_HAS_EXTERNAL_FUEL
 assert(HorizonI2cBus::begin());
 auto &fuel=HorizonFuel::instance();
 lgfx::i2c::fuelAbsent=false;
 assert(fuel.poll() && fuel.percent()==80 && fuel.percent256()==80*256+64);
 assert(fuel.milliVolts()==4000 && fuel.rateKnown() && fuel.percentPerHour() < -2);
 lgfx::i2c::soc=80*256+63;
 assert(fuel.poll() && fuel.percent()==80 && fuel.percent256()==80*256+63);
 lgfx::i2c::soc=101*256;
 assert(fuel.poll() && fuel.percent()==100 && fuel.percent256()==100*256);
 lgfx::i2c::soc=0xffff;
 assert(fuel.poll() && fuel.percent()==-1 && fuel.percent256()==-1);
 lgfx::i2c::soc=80*256;
 assert(fuel.poll() && fuel.percent()==80);
 lgfx::i2c::fuelAbsent=true;
 assert(!fuel.poll() && !fuel.rateKnown() && fuel.percent256()==-1);
#endif
 Wire.commands.clear();sound.init();
#if HORIZON_PANEL_RGB
 assert(!gpioCalls && Wire.commands.back()==247);
 stc.buzzer(false);assert(Wire.commands.back()==247 && Wire.commands.size()==2);
 Wire.fail=true;stc.buzzer(true);Wire.fail=false;
 stc.buzzer(false);assert(Wire.commands.back()==247);
 Wire.commands.clear();
 for(int brightness=0;brightness<256;++brightness)stc.setBrightness(brightness);
 for(auto command:Wire.commands){
#if defined(HORIZON_PANEL_50) && !defined(HORIZON_STC_PWM_DIMMING)
  assert(command==0 || command==245); // Never start STC PWM in quiet mode.
#else
  assert(command<=245);
#endif
 }
 stc.setBrightness(100);stc.backlight(false);assert(Wire.commands.back()==245);
 stc.backlight(true);assert(stc.brightness()==100);
#if defined(HORIZON_PANEL_50) && defined(HORIZON_STC_PWM_DIMMING)
 assert(stc.needsTick());stc.tick(clockMs+=40);stc.tick(clockMs+=40);
 assert(!stc.needsTick() && Wire.commands.back()==(255-100)*244/255);
#endif
#if defined(HORIZON_PANEL_50) && !defined(HORIZON_STC_PWM_DIMMING)
 assert(Wire.commands.back()==0);
 auto beforeBrightnessWrites=Wire.commands.size();
 for(int level=1;level<256;++level)stc.setBrightness(level);
 assert(Wire.commands.size()==beforeBrightnessWrites); // RGB dimming never rewrites PWM.
 Wire.fail=true;stc.backlight(false);Wire.fail=false;
 stc.backlight(false);assert(Wire.commands.back()==245); // failed writes may retry.
 stc.backlight(true);assert(Wire.commands.back()==0);
#endif
#endif
 auto &cfg=HorizonConfig::instance();
 for(unsigned set=0;set<3;++set){
  cfg.silent=false;cfg.soundSet=set;sound.play(HorizonSound::MESSAGE);assert(sound.busy());
  for(unsigned n=0;n<12;++n){clockMs+=200;sound.tick();}
  assert(!sound.busy());
#if HORIZON_PANEL_RGB
  assert(Wire.commands.back()==247);
#endif
 }
 sound.play(HorizonSound::MESSAGE);cfg.silent=true;sound.tick();assert(!sound.busy());
 sound.stop();assert(!sound.busy());
#if HORIZON_PANEL_RGB
 assert(Wire.commands.back()==247 && !tones);
 cfg.silent=false;clockMs=UINT32_MAX-30;
 sound.play(HorizonSound::MESSAGE);Wire.fail=true;sound.stop();
 auto stopped=Wire.commands.size();
 assert(!sound.busy());
 for(unsigned i=0;i<50;i++) stc.tick(clockMs+i);
 assert(Wire.commands.size()==stopped);
 Wire.fail=false;stc.tick(clockMs+=50);
 assert(Wire.commands.size()==stopped+1 && Wire.commands.back()==247);
 Wire.fail=true;sound.stop();stopped=Wire.commands.size();
 for(int i=0;i<100;i++) stc.tick(clockMs+=50);
 assert(Wire.commands.size()==stopped+3);
 sound.stop();Wire.fail=false;sound.play(HorizonSound::DIRECT);
 stc.tick(clockMs+=55);
 assert(Wire.commands.back()==246);
 sound.stop();stc.tick(clockMs+=50);
 assert(Wire.commands.back()==247);
#if defined(HORIZON_PANEL_50) && defined(HORIZON_STC_PWM_DIMMING)
 stc.setBrightness(173);assert(stc.backlight(false));clockMs=UINT32_MAX-28;
 assert(stc.backlight(true));assert(stc.needsTick() && stc.brightness()==173);
 auto step=Wire.commands.size();
 assert(Wire.commands.back()==(255-32)*244/255);
 stc.tick(clockMs+39);assert(Wire.commands.size()==step);
 stc.tick(clockMs+=40);assert(Wire.commands.size()==step+1);
 stc.tick(clockMs+=500);stc.tick(clockMs);assert(Wire.commands.size()==step+2);
 stc.tick(clockMs+=40);assert(!stc.needsTick() && Wire.commands.back()==(255-173)*244/255);
 assert(stc.backlight(false) && stc.backlight(true));
 assert(stc.backlight(false));step=Wire.commands.size();
 stc.tick(clockMs+=500);assert(Wire.commands.size()==step && Wire.commands.back()==245);
 assert(stc.backlight(true));stc.setBrightness(89);stc.tick(clockMs+=500);
 assert(!stc.needsTick() && Wire.commands.back()==(255-89)*244/255);
 assert(stc.backlight(false) && stc.backlight(true));
 Wire.fail=true;step=Wire.commands.size();
 for(int i=0;i<10;i++)stc.tick(clockMs+=200);
 assert(!stc.needsTick() && Wire.commands.size()==step+3);
 Wire.fail=false;
#endif
 // The amplifier must still be disabled after a missed boot command.
 Wire.fail=true;clockMs=UINT32_MAX-19;
 stc.disableAmplifier();Wire.fail=false;
 const auto ampBefore=Wire.commands.size();
 stc.tick(clockMs+49);assert(Wire.commands.size()==ampBefore);
 stc.tick(clockMs+=50);
 assert(Wire.commands.size()==ampBefore+1 && Wire.commands.back()==249);
 stc.tick(clockMs+=5000);assert(Wire.commands.size()==ampBefore+1 && !stc.needsTick());
 stc.setAutoFamily(0);Wire.fail=true;assert(!stc.begin());Wire.fail=false;
 sound.init();assert(!gpioCalls && !tones); // A bus failure is NOT V1.0.
 assert(stc.needsTick());
 stc.buzzer(true); // no controller yet, keep pending OFF
 stc.tick(clockMs+=50);
 assert(!stc.needsTick() && stc.present() && Wire.commands.back()==247);
 Wire.fail=true;assert(!stc.begin());sound.init();
 for(int i=0;i<10;++i)stc.tick(clockMs+=900);
 assert(!stc.needsTick() && !stc.present());
 Wire.fail=false;
 assert(stc.backlight(false) && stc.present() && Wire.commands.back()==245);
 assert(Wire.commands.at(Wire.commands.size()-2)==247);
 // A late ACK must not replace the configured brightness with 255.
 Wire.fail=true;assert(!stc.begin());stc.setBrightness(97);Wire.fail=false;
 assert(stc.begin() && stc.brightness()==97);
 // One recovery probe per deadline for all boot commands. If the screen
 // goes to sleep, retry OFF commands only, never stale brightness.
 Wire.fail=true;assert(!stc.begin());stc.setBrightness(132);stc.disableAmplifier();sound.init();
 const auto probes=lgfx::i2c::writes;
 for(unsigned i=0;i<40;i++)stc.tick(clockMs+=100);
 assert(!stc.needsTick() && lgfx::i2c::writes==probes+3);
 Wire.fail=false;
 auto prior=Wire.commands.size();
 assert(stc.backlight(false));
 assert(Wire.commands.size()==prior+3 && Wire.commands.back()==245);
 assert((Wire.commands[prior]==247 && Wire.commands[prior+1]==249) ||
        (Wire.commands[prior]==249 && Wire.commands[prior+1]==247));
 stc.tick(clockMs+=5000);assert(Wire.commands.size()==prior+3);
 assert(stc.backlight(true));
 for(int i=0;i<8 && stc.needsTick();++i)stc.tick(clockMs+=100);
 assert(!stc.needsTick());
 Wire.fail=true;stc.disableAmplifier();stc.buzzer(false);Wire.fail=false;
 stc.buzzer(true);prior=Wire.commands.size();
 stc.tick(clockMs+=50);
 assert(Wire.commands.size()==prior+1 && Wire.commands.back()==249);
 stc.buzzer(false);
 // No screen timeout. A brightness command can be the first recovery I/O.
 stc.buzzer(true);
 Wire.fail=true;stc.buzzer(false);stc.disableAmplifier();
 for(unsigned i=0;i<5;++i)stc.tick(clockMs+=900);
 assert(!stc.needsTick());
 Wire.fail=false;prior=Wire.commands.size();
 stc.setBrightness(137);
 assert(Wire.commands.size()==prior+3 && Wire.commands[prior+1]==249 && Wire.commands.back()==247);
 // No cached software-dimming command may hide a lost bus.
 Wire.fail=true;assert(!stc.begin());stc.setBrightness(135);Wire.fail=false;
 stc.tick(clockMs+=50);
 assert(stc.present() && !stc.needsTick() && stc.brightness()==135);
 assert(Wire.commands.back()==(horizonQuietBacklight()?0:(255-135)*244/255));
 // A confirmed touch reset does not need a second enable command.
 Wire.commands.clear();assert(stc.begin());assert(stc.touchResetCycle(1));
 unsigned enables=0;for(auto cmd:Wire.commands)enables+=cmd==250;
 assert(enables==1);
 stc.setAutoFamily(3);Wire.commands.clear();
 assert(!stc.begin());stc.disableAmplifier();stc.buzzer(false);assert(stc.touchResetCycle(1));
 assert(Wire.commands.empty() && !stc.needsTick());
 stc.setAutoFamily(1);Wire.fail=true;assert(!stc.begin());Wire.fail=false;
 assert(stc.backlight(false) && Wire.commands.back()==0x05);
 assert(stc.backlight(true) && Wire.commands.back()!=0x05);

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
   for panel,external,pwm in [('50',1,True)]+[(panel,ext,False) for panel in ('35','50','70') for ext in (0,1)]:
    binary=p/('sound'+panel)
    subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror','-DARCH_ESP32','-DHORIZON_EXTERNAL_MAX17048='+str(external),'-DHORIZON_PANEL_'+panel,*(['-DHORIZON_STC_PWM_DIMMING'] if pwm else []),'-I',str(p),'-I',str(ROOT/'src'),str(ROOT/'src/horizon/HorizonSound.cpp'),str(ROOT/'src/horizon/HorizonStc.cpp'),str(ROOT/'src/horizon/HorizonI2cBus.cpp'),str(ROOT/'src/horizon/HorizonRtc.cpp'),str(ROOT/'src/horizon/HorizonFuel.cpp'),str(p/'main.cpp'),'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
if __name__=='__main__':unittest.main()
