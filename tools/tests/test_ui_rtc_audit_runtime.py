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
    def test_splash_elapsed_and_lock(self):
        ui = (ROOT / 'src/horizon/HorizonUI.cpp').read_text(encoding="utf-8")
        view = (ROOT / 'src/horizon/HorizonView.cpp').read_text(encoding="utf-8")
        start = ui.index('    if (current == Screen::BOOT) {', ui.index('void HorizonUI::tick('))
        end = ui.index('\n    }', start) + 6
        source = r"""
#include <cassert>
#include <cstdint>
#define ILOG_INFO(...) ((void)0)
#define LV_ANIM_OFF 0
void lv_label_set_text(int,const char*){}
void lv_bar_set_value(int,int,int){}
bool lv_obj_is_valid(int){return true;}
struct HorizonConfig {
    bool lockEnabled=true, bad=false;
    static HorizonConfig &instance(){static HorizonConfig cfg;return cfg;}
    bool loadFailed() const {return bad;}
};
struct HorizonView {
    bool configComplete=false, messagesRestored=false;
    bool radioConnected() const {return false;}
    bool bootReady() const;
};
""" + function(view, "HorizonView::bootReady") + r"""
enum class Screen { BOOT, LOCK, MENU };
Screen current=Screen::BOOT;
void showMenu(){current=Screen::MENU;}
void showLock(){current=Screen::LOCK;}
uint32_t bootMs=UINT32_MAX-800;
int bootBar=1,bootStatus=1;
void tick(HorizonView *view,uint32_t now){
""" + ui[start:end] + r"""
}
int main(){
    HorizonView v;
    tick(&v,bootMs+13999);assert(current==Screen::BOOT);
    auto &config=HorizonConfig::instance();
    config.bad=true;
    tick(&v,bootMs+15000);assert(current==Screen::BOOT);
    config.bad=false;
    tick(&v,bootMs+15001);assert(current==Screen::LOCK);
    config.lockEnabled=false;
    current=Screen::BOOT;
    v.configComplete=true;
    tick(&v,bootMs+2000);assert(current==Screen::BOOT);
    v.messagesRestored=true;
    tick(&v,bootMs+2001);assert(current==Screen::MENU);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)/"splash.cpp"
            path.write_text(source, encoding="utf-8")
            exe = Path(tmp)/"splash.exe"
            subprocess.run(["g++", "-std=c++17", str(path), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)

    def test_advance35_rtc_and_optional_fuel_share_touch_i2c(self):
        board = (ROOT / 'src/horizon/HorizonBoard.cpp').read_text(encoding='utf-8')
        bus_h = (ROOT / 'src/horizon/HorizonI2cBus.h').read_text(encoding='utf-8')
        bus_cpp = (ROOT / 'src/horizon/HorizonI2cBus.cpp').read_text(encoding='utf-8')
        view = (ROOT / 'src/horizon/HorizonView.cpp').read_text(encoding='utf-8')
        self.assertIn('constexpr int kPort = 1;', bus_h)
        self.assertIn('if (matchingPins())', bus_cpp)
        self.assertIn('HorizonI2cBus::begin()', board)
        bus_start = view.index('if (boardI2cReady) {')
        bus_end = view.index(chr(10) + '    }', bus_start)
        shared_bus_init = view[bus_start:bus_end]
        self.assertIn('HorizonRtc::instance().begin();', shared_bus_init)
        self.assertIn('HorizonFuel::instance().begin();', shared_bus_init)
        self.assertRegex(view, r'#if HORIZON_PANEL_RGB\s+HorizonStc::instance\(\)\.disableAmplifier\(\);\s+#endif')

    def test_actual_calendar_bcd_and_full_node_ids(self):
        rtc = (ROOT / 'src/horizon/HorizonRtc.cpp').read_text()
        chat = (ROOT / 'src/horizon/HorizonChatUI.cpp').read_text()
        setup = (ROOT / 'src/horizon/HorizonSetupUI.cpp').read_text()
        source = r'''
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cassert>
#include <cctype>
#include <string>
struct HorizonRtc {
    bool found=true; uint8_t regs[7]={};
    bool readRegs(uint8_t, uint8_t *out, uint8_t size) const {memcpy(out,regs,size);return true;}
    uint32_t getEpoch() const;
};
constexpr uint8_t kRegSec=2,kVL=0x80;
struct Object { void *data=nullptr; std::string text; };
using lv_obj_t=Object;
struct lv_event_t { void *self; Object *target; };
static void *lv_event_get_user_data(lv_event_t *e) {return e->self;}
static Object *lv_event_get_current_target(lv_event_t *e) {return e->target;}
static void *lv_obj_get_user_data(Object *o) {return o->data;}
static const char *lv_textarea_get_text(Object *o) {return o->text.c_str();}
struct HorizonConfig {
    char masterPin[9]="8888";bool succeeds=false;
    static HorizonConfig &instance(){static HorizonConfig c;return c;}
    bool checkPin(const char *p) const {return strcmp(p,masterPin)==0;}
    void setPin(const char *p){strcpy(masterPin,p);}
    bool save(){return succeeds;}
};
struct HorizonUI {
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
        source += '\n'.join(function(rtc, n) for n in ('bcd2bin', 'toEpoch', 'HorizonRtc::getEpoch'))
        source += '\n'.join(function(chat, n) for n in ('HorizonUI::cbChatNav', 'HorizonUI::cbChatNavDm'))
        source += function(setup, 'HorizonUI::cbSetApplyPin')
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
    HorizonRtc rtc;
    uint8_t valid[]={0x00,0x00,0x00,0x29,0x04,0x02,0x24};
    memcpy(rtc.regs,valid,7);assert(rtc.getEpoch()==1709164800);
    rtc.regs[0]=0x1a;assert(!rtc.getEpoch()); // invalid BCD that used to become 20 seconds
    memcpy(rtc.regs,valid,7);rtc.regs[3]=0x31;assert(!rtc.getEpoch());
    memcpy(rtc.regs,valid,7);rtc.regs[0]=0x80;assert(!rtc.getEpoch());
    HorizonUI ui;Object object;lv_event_t e{&ui,&object};
    uint32_t ids[]={1,0x7fffffff,0x80000000,0xdeadbeef,0xfffffffe};
    for(auto id:ids) {
        object.data=(void *)(uintptr_t)id;
        HorizonUI::cbChatNavDm(&e);assert(ui.peer==id && ui.channel==-1);
    }
    object.data=(void *)(uintptr_t)7;HorizonUI::cbChatNav(&e);assert(ui.channel==7);
    Object oldPin,newPin,confirm;
    oldPin.text="8888";newPin.text=confirm.text="1234";
    ui.pinOld=&oldPin;ui.pinNew1=&newPin;ui.pinNew2=&confirm;
    HorizonUI::cbSetApplyPin(&e);assert(HorizonConfig::instance().checkPin("8888"));
    HorizonConfig::instance().succeeds=true;
    HorizonUI::cbSetApplyPin(&e);assert(HorizonConfig::instance().checkPin("1234"));
}
'''
        with tempfile.TemporaryDirectory() as directory:
            tmp = Path(directory)
            (tmp/'main.cpp').write_text(source)
            flags = ['-std=c++17', '-Wall', '-Wextra', '-Werror']
            if os.getenv('HORIZON_CHAT_SANITIZE') == '1':
                flags += ['-O1', '-g', '-fno-pie', '-no-pie', '-fsanitize=address,undefined']
            subprocess.run(['g++', *flags, str(tmp/'main.cpp'), '-o', str(tmp/'test')], check=True)
            subprocess.run([str(tmp/'test')], check=True)

if __name__ == '__main__':
    unittest.main()
