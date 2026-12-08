"""Run extracted production RTC/calendar and nav callbacks with platform doubles."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[2]
def function(source, name):
    start = source.index(name + '(')
    start = source.rfind('\n', 0, start) + 1
    return source[start:source.index('\n}\n', start) + 3]

class UiRtcAudit(unittest.TestCase):
    def test_advance35_rtc_and_optional_fuel_share_touch_i2c(self):
        board = (ROOT / 'src/germes/GermesBoard.cpp').read_text(encoding='utf-8')
        bus_h = (ROOT / 'src/germes/GermesI2cBus.h').read_text(encoding='utf-8')
        bus_cpp = (ROOT / 'src/germes/GermesI2cBus.cpp').read_text(encoding='utf-8')
        view = (ROOT / 'src/germes/GermesView.cpp').read_text(encoding='utf-8')
        self.assertIn('constexpr int kPort = 1;', bus_h)
        self.assertIn('if (matchingPins())', bus_cpp)
        self.assertIn('GermesI2cBus::begin()', board)
        bus_start = view.index('if (boardI2cReady) {')
        bus_end = view.index(chr(10) + '    }', bus_start)
        shared_bus_init = view[bus_start:bus_end]
        self.assertIn('GermesRtc::instance().begin();', shared_bus_init)
        self.assertIn('GermesFuel::instance().begin();', shared_bus_init)
        self.assertRegex(view, r'#if GERMES_PANEL_RGB\s+GermesStc::instance\(\).amp\(false\);\s+#endif')

    def test_actual_calendar_bcd_and_full_node_ids(self):
        rtc = (ROOT / 'src/germes/GermesRtc.cpp').read_text()
        chat = (ROOT / 'src/germes/GermesChatUI.cpp').read_text()
        setup = (ROOT / 'src/germes/GermesSetupUI.cpp').read_text()
        source = r'''
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cassert>
#include <cctype>
#include <string>
#define ILOG_ERROR(...) ((void)0)
struct GermesRtc {
    bool found=true, vl=false, readOk=true, writeOk=true, beginOk=true;
    uint8_t regs[7]={};
    unsigned begins=0;
    uint32_t lastWritten=0, lastWriteMs=0, lastCheckMs=0;
    bool begin() { ++begins; found=beginOk; if(found) vl=(regs[0]&0x80)!=0; return found; }
    bool readRegs(uint8_t, uint8_t *out, uint8_t size) const {
        if (!readOk)
            return false;
        memcpy(out, regs, size);
        return true;
    }
    bool writeRegs(uint8_t reg,const uint8_t *data,uint8_t size) {
        if(!writeOk || reg<2 || (size_t)(reg-2)+size>sizeof(regs)) return false;
        memcpy(regs+reg-2,data,size); return true;
    }
    uint32_t getEpoch();
    bool setEpoch(uint32_t);
    void tick(uint32_t,uint32_t,uint32_t);
};
constexpr uint8_t kRegSec=2,kVL=0x80;
struct Object { void *data=nullptr; std::string text; };
using lv_obj_t=Object;
struct lv_event_t { void *self; Object *target; };
static void *lv_event_get_user_data(lv_event_t *e) {return e->self;}
static Object *lv_event_get_current_target(lv_event_t *e) {return e->target;}
static void *lv_obj_get_user_data(Object *o) {return o->data;}
static const char *lv_textarea_get_text(Object *o) {return o->text.c_str();}
struct GermesConfig {
    char masterPin[9]="8888";bool succeeds=false;
    static GermesConfig &instance(){static GermesConfig c;return c;}
    bool checkPin(const char *p) const {return strcmp(p,masterPin)==0;}
    void setPin(const char *p){strcpy(masterPin,p);}
    bool save(){return succeeds;}
};
struct GermesUI {
    uint32_t peer=0; int channel=-1;
    Object *pinOld=nullptr,*pinNew1=nullptr,*pinNew2=nullptr;
    void toast(const char *){} void showMaster(){}
    static void cbSetApplyPin(lv_event_t *);
    void showChatDm(uint32_t p) {peer=p;}
    void showChatChannel(uint8_t c) {channel=c;}
    static void cbChatNav(lv_event_t *);
    static void cbChatNavDm(lv_event_t *);
};
'''
        source += '\n'.join(function(rtc, n) for n in ('bcd2bin', 'bin2bcd', 'validBcd', 'toEpoch', 'fromEpoch', 'GermesRtc::getEpoch', 'GermesRtc::setEpoch', 'GermesRtc::tick'))
        source += '\n'.join(function(chat, n) for n in ('GermesUI::cbChatNav', 'GermesUI::cbChatNavDm'))
        source += function(setup, 'GermesUI::cbSetApplyPin')
        source += r'''
int main() {
    uint32_t epoch=42;
    assert(!toEpoch(2026,2,29,0,0,0,epoch) && epoch==42);
    assert(!toEpoch(2024,2,31,0,0,0,epoch));
    assert(toEpoch(2024,2,29,0,0,0,epoch) && epoch==1709164800);
    assert(!toEpoch(2100,2,29,0,0,0,epoch));
    assert(!toEpoch(2026,4,31,0,0,0,epoch));
    assert(!toEpoch(2026,11,5,-1,0,0,epoch));
    assert(!toEpoch(2026,11,5,0,-1,0,epoch));
    assert(!toEpoch(2026,11,5,0,0,-1,epoch));
    GermesRtc rtc;
    uint8_t valid[]={0x00,0x00,0x00,0x29,0x04,0x02,0x24};
    memcpy(rtc.regs,valid,7);assert(rtc.getEpoch()==1709164800);
    rtc.regs[0]=0x1a;assert(!rtc.getEpoch()); // invalid BCD that used to become 20 seconds
    memcpy(rtc.regs,valid,7);rtc.regs[3]=0x31;assert(!rtc.getEpoch());
    memcpy(rtc.regs,valid,7);rtc.regs[0]=0x80;assert(!rtc.getEpoch());
    memcpy(rtc.regs,valid,7);rtc.regs[5]=0x82;assert(!rtc.getEpoch()); // unsupported 1900s century
    // The RTC is rediscovered after the shared bus recovers.
    memcpy(rtc.regs,valid,7);rtc.found=false;rtc.begins=0;
    assert(rtc.getEpoch()==1709164800 && rtc.begins==1 && rtc.found);
    rtc.readOk=false;assert(rtc.getEpoch()==0 && !rtc.found);
    rtc.readOk=true;assert(rtc.getEpoch()==1709164800 && rtc.begins==2 && rtc.found);
    // Setting time must be read back; a failed write is never reported as success.
    assert(rtc.setEpoch(1709164800) && rtc.lastWritten==1709164800);
    rtc.writeOk=false;assert(!rtc.setEpoch(1709164860));
    assert(!rtc.setEpoch(0));
    // A VL flag overrides both the unchanged-epoch and normal write-interval guards.
    rtc.writeOk=true;rtc.found=true;rtc.vl=true;rtc.regs[0]|=0x80;rtc.lastWritten=1709164800;rtc.lastWriteMs=1000;
    rtc.tick(1500,1709164800,10000);
    assert(!rtc.vl && rtc.lastWriteMs==1500 && rtc.getEpoch()==1709164800);
    // Tick also retries device discovery after a bus/read failure.
    rtc.found=false;rtc.beginOk=true;rtc.vl=true;rtc.regs[0]|=0x80;rtc.begins=0;rtc.lastWriteMs=2000;
    rtc.tick(2500,1709164800,10000);
    assert(rtc.found && rtc.begins==1 && !rtc.vl && rtc.lastWriteMs==2500);
    GermesUI ui;Object object;lv_event_t e{&ui,&object};
    uint32_t ids[]={1,0x7fffffff,0x80000000,0xdeadbeef,0xfffffffe};
    for(auto id:ids) {
        object.data=(void *)(uintptr_t)id;
        GermesUI::cbChatNavDm(&e);assert(ui.peer==id && ui.channel==-1);
    }
    object.data=(void *)(uintptr_t)7;GermesUI::cbChatNav(&e);assert(ui.channel==7);
    Object oldPin,newPin,confirm;
    oldPin.text="8888";newPin.text=confirm.text="1234";
    ui.pinOld=&oldPin;ui.pinNew1=&newPin;ui.pinNew2=&confirm;
    GermesUI::cbSetApplyPin(&e);assert(GermesConfig::instance().checkPin("8888"));
    GermesConfig::instance().succeeds=true;
    GermesUI::cbSetApplyPin(&e);assert(GermesConfig::instance().checkPin("1234"));
}
'''
        with tempfile.TemporaryDirectory() as directory:
            tmp = Path(directory)
            (tmp/'main.cpp').write_text(source)
            flags = ['-std=c++17', '-Wall', '-Wextra', '-Werror']
            if os.getenv('GERMES_CHAT_SANITIZE') == '1':
                flags += ['-O1', '-g', '-fno-pie', '-no-pie', '-fsanitize=address,undefined']
            subprocess.run(['g++', *flags, str(tmp/'main.cpp'), '-o', str(tmp/'test')], check=True)
            subprocess.run([str(tmp/'test')], check=True)

if __name__ == '__main__':
    unittest.main()
