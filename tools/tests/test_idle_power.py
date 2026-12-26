"""Run production time, presence and task scheduling paths with host clocks."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
VIEW = (ROOT / 'src/horizon/HorizonView.cpp').read_text(encoding='utf-8')


def method(name):
    start = VIEW.index('void HorizonView::' + name + '(')
    return VIEW[start:VIEW.index('\n}', start) + 2]


def check(source):
    with tempfile.TemporaryDirectory() as directory:
        binary = Path(directory) / 'idle'
        subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                        '-I', str(ROOT / 'src'), '-x', 'c++', '-', '-o', str(binary)],
                       input=source, text=True, check=True)
        subprocess.run([str(binary)], check=True)


class IdlePower(unittest.TestCase):
    def test_clock_file_budget_and_fallback(self):
        check(r"""
#include <cstdint>
#include <cassert>
#define ILOG_ERROR(...) ((void)0)
uint32_t tick=UINT32_MAX-40000, epoch=1800000000;
uint32_t millis(){return tick;}
struct HorizonConfig {
    unsigned writes=0; bool ok=true;
    static HorizonConfig &instance(){static HorizonConfig c;return c;}
    bool saveTime(uint32_t t, uint32_t m){assert(t==epoch && m==tick); ++writes;return ok;}
};
struct HorizonRtc {
    bool online=true; int drift=0; unsigned sets=0;
    static HorizonRtc &instance(){static HorizonRtc r;return r;}
    bool present(){return online;}
    uint32_t getEpoch(){return online ? epoch+drift : 0;}
    void setEpoch(uint32_t t){assert(t==epoch); ++sets;}
};
struct HorizonView {
    bool timeStale=false,clockBackupValid=false;
    uint32_t lastClockBackupMs=0;
    uint32_t getActTime(){return epoch;}
    void persistTime(bool periodic=false);
};
""" + method('persistTime') + r"""
int main(){
    HorizonView view;
    auto &rtc=HorizonRtc::instance();
    auto &fs=HorizonConfig::instance();
    auto step=[&](){tick+=15000;epoch+=15;view.persistTime(true);};
    for(int i=0;i<240;++i){rtc.drift=i%3-1;step();}
    assert(fs.writes==12 && rtc.sets==0);
    view.persistTime(); // explicit sync within a backup interval
    assert(fs.writes==13 && rtc.sets==1);
    rtc.drift=-3; step(); assert(fs.writes==14 && rtc.sets==2);
    rtc.online=false; step(); step(); assert(fs.writes==16 && rtc.sets==2);
    rtc.online=true;rtc.drift=0;view.timeStale=true;step();
    assert(fs.writes==17 && rtc.sets==2);
    view.timeStale=false;fs.ok=false;view.persistTime();
    fs.ok=true;step();assert(fs.writes==19 && rtc.sets==3);
    epoch=0;view.persistTime();assert(fs.writes==19);
}
""")

    def test_delayed_reply_coalesces_only_after_acceptance(self):
        check(r"""
#include "horizon/HzDossierBeaconGate.h"
#include "horizon/HzWalletPresence.h"
#include <cassert>
constexpr uint32_t kBeaconMinIntervalMs=5000;
struct HorizonConfig {
    bool walletEnabled=true,walletAcceptPayments=true;
    uint8_t generalCh=1;
    static HorizonConfig &instance(){static HorizonConfig c;return c;}
};
namespace HzWallet {
enum class BootResult { Ready };
struct Wallet {
    uint64_t economy=22;
    Wallet &ledger(){return *this;}
    Wallet &state(){return *this;}
    BootResult openRadio(uint32_t){return BootResult::Ready;}
};
Wallet &runtime(){static Wallet w;return w;}
struct Pressure {bool busy=false;bool defer(uint32_t){return busy;}};
Pressure &queuePressure(){static Pressure p;return p;}
}
struct Radio {
    unsigned sends=0;bool accept=false;
    bool broadcastPrivatePayload(uint8_t ch,uint8_t hops,const uint8_t *bytes,size_t len){
        uint64_t economy;bool discovery;
        assert(ch==1 && hops==3 && HzWallet::decodePresence(bytes,len,economy,discovery));
        assert(economy==22 && !discovery);
        ++sends;return accept;
    }
};
struct HorizonView {
    uint32_t ownNode=42,walletDiscoveryReplyAt=8000,lastWalletDiscoveryMs=0;
    bool advertisedWallet=false,walletDiscoveryRequested=false,gotLoRa=false;
    struct {uint8_t hop_limit=0;} lora;
    Radio radio, *radioTx=&radio;
    HzDossierBeaconGate walletPresenceGate;
    bool radioConnected(){return true;}
    void flushWalletPresence(uint32_t);
};
""" + method('flushWalletPresence') + r"""
int main(){
    HorizonView v;
    v.walletPresenceGate.request();
    HzWallet::queuePressure().busy=true;
    v.flushWalletPresence(100);
    assert(!v.radio.sends && v.walletDiscoveryReplyAt);
    HzWallet::queuePressure().busy=false;
    v.flushWalletPresence(200);
    assert(v.radio.sends==1 && v.walletDiscoveryReplyAt && v.walletPresenceGate.pending());
    v.radio.accept=true;
    v.flushWalletPresence(5199);assert(v.radio.sends==1);
    v.flushWalletPresence(5200);
    assert(v.radio.sends==2 && !v.walletDiscoveryReplyAt && !v.walletPresenceGate.pending());
    v.flushWalletPresence(12000);assert(v.radio.sends==2);
}
""")

    def test_idle_skips_repeated_probes_but_locks_in_sleep(self):
        ui = (ROOT / 'src/horizon/HorizonUI.cpp').read_text(encoding='utf-8')
        start = ui.index('    const auto &idleConfig', ui.index('void HorizonUI::tick('))
        check(r"""
#define HORIZON_PANEL_35
#include "horizon/HorizonSecurity.h"
#include <cassert>
struct HorizonConfig {
    bool lockEnabled=false;
    uint16_t timeoutSec=10, lockTimeoutSec=60;
    static HorizonConfig &instance(){static HorizonConfig cfg;return cfg;}
};
enum class Screen {MENU,LOCK};
Screen current=Screen::MENU;
unsigned checks=0, fingers=0, sleeps=0;
bool dark=false, held=false;
uint32_t lastTouchMs=0, elapsed=10000;
bool horizonPanelAsleep(){return dark;}
int lv_display_get_default(){return 1;}
uint32_t lv_display_get_inactive_time(int){++checks;return elapsed;}
bool fingerDown(){++fingers;return held;}
void showLock(){current=Screen::LOCK;}
void showSleepGuard(){++sleeps;dark=true;}
void hideSleepGuard(){dark=false;}
void run(uint32_t now){
""" + ui[start:ui.index('    // Keep ACK', start)] + r"""
}
int main(){
    run(10000);assert(dark && sleeps==1 && checks==1);
    for(unsigned i=1;i<=100;++i)run(10000+i*200);
    assert(sleeps==1 && checks==1 && !fingers);
    auto &cfg=HorizonConfig::instance();
    cfg.lockEnabled=true;elapsed=60000;
    run(60000);assert(dark && current==Screen::LOCK && fingers==1);
    run(60200);assert(checks==2 && fingers==1);
    cfg.timeoutSec=0;run(60400);assert(!dark && current==Screen::LOCK);
    current=Screen::MENU;held=true;run(62000);
    held=false;run(62200);assert(current==Screen::MENU);
    run(122000);assert(current==Screen::LOCK);
}
""")

    def test_tft_cadence(self):
        glue = (ROOT / 'fw/tftSetup_horizon.cpp').read_text(encoding='utf-8')
        start = glue.index('static void hz_tft_task_handler')
        check(r"""
#include <cassert>
using TickType_t=unsigned;
unsigned hz=1000;
bool sleeping=false, playing=false;
namespace HorizonUsbService {
bool active=false;
bool recentInput(){return active;}
}
bool horizonPanelAsleep(){return sleeping;}
struct HorizonSound {
    static HorizonSound instance(){return {};}
    bool busy(){return playing;}
};
unsigned calls=0;
struct HorizonView {
    static HorizonView instance(){return {};}
    void task_handler(){++calls;}
};
unsigned pdMS_TO_TICKS(unsigned ms){return ms*hz/1000;}
void vTaskDelay(unsigned ticks){throw ticks;}
""" + glue[start:glue.index('void tftSetup(', start)] + r"""
int main(){
    auto run=[](){try{hz_tft_task_handler(nullptr);}catch(unsigned t){return t;}return 0u;};
    assert(run()==5);
    sleeping=true;assert(run()==10);
    HorizonUsbService::active=true;assert(run()==5);
    HorizonUsbService::active=false;
    playing=true;assert(run()==5);
    hz=100;assert(run()==1);
    playing=false;assert(run()==1);
    assert(calls==6);
}
""")


if __name__ == '__main__':
    unittest.main()
