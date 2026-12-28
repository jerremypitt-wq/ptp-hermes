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

    def test_periodic_beacons_spread_without_delaying_presence_or_retries(self):
        check(r"""
#include "horizon/HzDossierBeaconGate.h"
#include "horizon/HzWalletPresence.h"
#include <cassert>
#include <cstdio>
int main(){
    constexpr uint32_t period = 900000;
    static_assert(HzPeriodicAnnouncements::intervalMs == period);
    static_assert(period < HzWallet::kPresenceLifetimeMs);
    // Simultaneous boots, including millis() wrap. Each regular packet
    // follows the immediate startup announcements within 15 minutes.
    unsigned buckets[901]{},peak=0,occupied=0;
    const uint32_t boot=UINT32_MAX-35000;
    for(uint32_t node=1;node<=64;++node) {
        HzPeriodicAnnouncements schedule;
        HzDossierBeaconGate dossier,wallet;
        schedule.tick(boot-1000000,0,dossier,wallet);
        schedule.tick(boot, node, dossier, wallet);
        assert(!dossier.pending() && !wallet.pending());
        dossier.request(); wallet.request();
        assert(dossier.due(boot,5000) && wallet.due(boot,5000));
        dossier.noteAttempt(boot,true); wallet.noteAttempt(boot,true);
        unsigned first=0,second=0;
        for(unsigned t=830000;t<=period;t+=10) {
            schedule.tick(boot+t,node,dossier,wallet);
            if(dossier.pending()){
                assert(!first && dossier.due(boot+t,5000));
                first=t;
                dossier.noteAttempt(boot+t,true);
                if(!buckets[t/1000]++) ++occupied;
                if(buckets[t/1000]>peak) peak=buckets[t/1000];
            }
            if(wallet.pending()){
                assert(!second && wallet.due(boot+t,5000));
                second=t;
                wallet.noteAttempt(boot+t,true);
            }
        }
        assert(first>=830000 && second==first+10000 && second<=period);
        schedule.tick(boot+first+period-1,node,dossier,wallet);
        assert(!dossier.pending() && !wallet.pending());
        schedule.tick(boot+first+period,node,dossier,wallet);
        assert(dossier.pending() && !wallet.pending());
        dossier.noteAttempt(boot+first+period,false);
        schedule.tick(boot+second+period,node,dossier,wallet);
        assert(dossier.due(boot+second+period,5000) && wallet.due(boot+second+period,5000));
        dossier.noteAttempt(boot+second+period,true);
        wallet.noteAttempt(boot+second+period,true);
        // A manual announcement just before the next timer covers that
        // slot only. A genuine new change must still get through.
        dossier.request();
        dossier.noteAttempt(boot+first+2*period-1000,true);
        schedule.tick(boot+first+2*period,node,dossier,wallet);
        assert(!dossier.pending() && !wallet.pending());
        dossier.request();
        assert(!dossier.due(boot+first+2*period,5000));
        assert(dossier.due(boot+first+2*period+4000,5000));
        // A late tick merges a pending announcement without erasing a retry.
        wallet.request();
        wallet.noteAttempt(boot+second+2*period-1,false);
        schedule.tick(boot+second+2*period,node,dossier,wallet);
        assert(wallet.pending() && !wallet.due(boot+second+2*period,5000));
        assert(wallet.due(boot+second+2*period+4999,5000));
    }
    std::printf("64 nodes: %u different seconds, peak %u dossier requests/s\n",occupied,peak);
    assert(occupied>=30 && peak<=5);
}
""")

    def test_delayed_reply_coalesces_only_after_acceptance(self):
        check(r"""
#include "horizon/HzDossierBeaconGate.h"
#include "horizon/HzWalletPresence.h"
#include <cassert>
constexpr uint32_t kBeaconMinIntervalMs=5000;
#include "horizon/HorizonActivity.h"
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
    unsigned sends=0;bool accept=false;uint64_t expected=22;
    bool broadcastPrivatePayload(uint8_t ch,uint8_t hops,const uint8_t *bytes,size_t len){
        uint64_t economy;bool discovery;
        assert(ch==1 && hops==3 && HzWallet::decodePresence(bytes,len,economy,discovery));
        assert(economy==expected && !discovery);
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
    struct {void clear(){}} walletRecipients,poiRx_;
    struct {} poiRefresh;
    void discardRadioCaches(bool networkChanged = true);
    void flushWalletPresence(uint32_t);
};
""" + method('discardRadioCaches') + method('flushWalletPresence') + r"""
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
    v.flushWalletPresence(12000);assert(v.radio.sends==2 && horizonActivity().presenceAccepted==1);
    // Disabled receiving. A queued withdrawal must survive local NodeDB reset.
    HorizonConfig::instance().walletAcceptPayments=false;
    v.walletPresenceGate.request();
    v.walletPresenceGate.requestForNetwork();
    v.radio.expected=0;
    HzWallet::queuePressure().busy=true;
    v.flushWalletPresence(12100);
    v.discardRadioCaches(false);
    HzWallet::queuePressure().busy=false;
    v.flushWalletPresence(12200);
    assert(v.radio.sends==3 && !v.advertisedWallet && !v.walletPresenceGate.pending());
    v.flushWalletPresence(19000);assert(v.radio.sends==3);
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
bool dark=false, held=false, tap=false;
bool horizonPanelService(uint32_t, bool disabled){return tap || disabled;}
uint32_t lastTouchMs=0, elapsed=10000;
bool horizonPanelAsleep(){return dark;}
int lv_display_get_default(){return 1;}
uint32_t lv_display_get_inactive_time(int){++checks;return elapsed;}
bool fingerDown(){++fingers;return held;}
void showLock(){current=Screen::LOCK;}
void showSleepGuard(){++sleeps;dark=true;}
void hideSleepGuard(){assert(!tap || current==Screen::LOCK);dark=false;tap=false;elapsed=0;}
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
    elapsed=60000;run(122000);assert(current==Screen::LOCK);
    // Wake on the lock deadline, before the next periodic tick.
    current=Screen::MENU;cfg.timeoutSec=10;dark=true;
    elapsed=59999;lastTouchMs=UINT32_MAX-59950;
    run(48);assert(current==Screen::MENU && dark);
    elapsed=60000;tap=true;run(49);
    assert(current==Screen::LOCK && !dark && !tap);
}
""")

    def test_incoming_chat_does_not_render_or_mark_read_before_wake(self):
        ui = (ROOT / 'src/horizon/HorizonUI.cpp').read_text(encoding='utf-8')
        start = ui.index('void HorizonUI::onMessage(')
        end = ui.index('\n}', start) + 2
        dirty = ui.index('        if (view->takeMsgsDirty())', ui.index('void HorizonUI::tick('))
        flush = ui[dirty:ui.index('        // На детекторе', dirty)]
        check(r"""
#include <cassert>
#include <cstdint>
#include <cstring>
enum class Screen { CHAT, OPENCHATS, LOCK };
bool dark=true;
bool horizonPanelAsleep(){return dark;}
bool isMappedChannel(uint8_t ch){return ch==1;}
bool gmPoiLinkId(const char *,char *){return false;}
void copyUtf8(char *out,unsigned,const char *s){strcpy(out,s);}
bool lv_obj_is_valid(int){return false;}
void lv_obj_add_flag(int,int){}
constexpr int LV_OBJ_FLAG_CLICKABLE=0;
struct HorizonConvo {unsigned rev=0;};
struct HorizonStore {
    unsigned reads=0,dmRev=0;
    HorizonConvo c;
    HorizonConvo &channelConvo(int){return c;}
    HorizonConvo &dmConvo(int){return c;}
    HorizonConvo *findChannelConvo(int){return &c;}
    HorizonConvo *findDmConvo(int){return &c;}
    void markRead(HorizonConvo&){++reads;}
};
struct View {
    bool dirty=false;
    HorizonStore st;
    HorizonStore &getStore(){return st;}
    uint32_t getMyNodeNum(){return 23;}
    bool takeMsgsDirty(){bool d=dirty;dirty=false;return d;}
    void pokeMsgsDirty(){dirty=true;}
    const char *displayName(uint32_t){return "name";}
    const char *channelLabel(uint8_t){return "channel";}
};
struct HorizonUI {
    View storage,*view=&storage;
    Screen current=Screen::CHAT;
    bool chatIsChannel=false,refreshAfterSleep=false,toastHasTarget=false,toastIsChannel=false;
    unsigned chatPeer=42,chatCh=1,chatRevShown=0,openRevShown=0,builds=0,paints=0,toastPeer=0,toastCh=0;
    int toastBtn=0;
    void onMessage(uint32_t,uint32_t,uint8_t,const char*,uint32_t);
    void appendChatBubble(uint32_t,const char*,uint32_t,bool){++paints;}
    void onMapPoint(const char*,const char*,bool){++paints;}
    void refreshStatus(){++paints;}
    void refreshMenuBadges(){++paints;}
    bool fingerDown(){return false;}
    void buildOpenChats(){++paints;}
    void rebuildChatList(){++builds;chatRevShown=storage.st.c.rev;storage.st.markRead(storage.st.c);}
    void toast(const char*,...){++paints;}
    void flush(){
""" + flush + r"""
    }
};
""" + ui[start:end] + r"""
int main(){
    HorizonUI ui;
    for(int i=0;i<100;++i){
        ++ui.storage.st.c.rev;ui.storage.dirty=true;
        ui.onMessage(42,23,1,"dm",i);
        ui.onMessage(42,0xffffffff,1,"channel",i);
    }
    assert(!ui.paints && !ui.storage.st.reads && ui.storage.dirty);
    dark=false;
    ui.refreshAfterSleep=true;
    ui.onMessage(42,23,1,"wake",100);
    assert(!ui.paints && !ui.storage.st.reads);
    ui.refreshAfterSleep=false;
    ui.flush();ui.flush();
    assert(ui.builds==1 && ui.storage.st.reads==1);
    ui.onMessage(42,23,1,"active",101);
    assert(ui.storage.st.reads==2);
    ui.current=Screen::LOCK;
    ui.onMessage(42,23,1,"locked",102);
    assert(ui.storage.st.reads==2);
}
""")

    def test_service_toasts_wait_for_valid_wake_only(self):
        ui = (ROOT / 'src/horizon/HorizonUI.cpp').read_text(encoding='utf-8')
        def extract(name):
            start = ui.index('void HorizonUI::' + name + '(')
            return ui[start:ui.index('\n}', start) + 2]
        check(r"""
#include <cassert>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <string>
#define gvsnprintf vsnprintf
enum class Screen { LOCK, MENU };
bool dark=false, bus=true;
bool horizonPanelAsleep(){return dark;}
namespace HorizonPanelCtrl {void backlight(bool on){dark=!on || !bus;}}
uint32_t t=0;
uint32_t nowMs(){return t;}
bool lv_obj_is_valid(int){return true;}
enum { LV_OBJ_FLAG_HIDDEN };
bool hidden=false;
void lv_obj_add_flag(int,int){hidden=true;}
struct HorizonUI {
    Screen current=Screen::MENU;
    bool walletWasAsleep=false, refreshAfterSleep=false;
    int toastBtn=1, paints=0;
    char sleepToast[220]{};
    uint32_t toastUntil=0;
    std::string last;
    void toast(const char*,...);
    void showSleepGuard();
    void hideSleepGuard();
    void showToastText(const char *text){++paints;last=text;hidden=false;}
};
""" + extract('toast') + extract('showSleepGuard') + extract('hideSleepGuard') + r"""
int main(){
    HorizonUI ui;
    ui.toast("awake");assert(ui.paints==1);
    ui.showSleepGuard();assert(hidden && dark);
    t=UINT32_MAX-900;
    for(int i=1;i<=20;i++)ui.toast("event %d",i);
    auto expiry=ui.toastUntil;
    bus=false;t+=1000;
    ui.hideSleepGuard();assert(dark && ui.paints==1);
    bus=true;t+=100;
    ui.hideSleepGuard();
    assert(!dark && ui.paints==2 && ui.last=="event 20" && ui.toastUntil==expiry);
    ui.showSleepGuard();ui.toast("expired");t+=2300;
    ui.hideSleepGuard();assert(ui.paints==2 && hidden);
    ui.showSleepGuard();ui.toast("private");ui.current=Screen::LOCK;
    ui.hideSleepGuard();assert(ui.paints==2 && !ui.sleepToast[0]);
}
""")

    def test_tft_cadence(self):
        glue = (ROOT / 'fw/tftSetup_horizon.cpp').read_text(encoding='utf-8')
        start = glue.index('static void hz_tft_task_handler')
        check(r"""
#include <cassert>
#include "horizon/HorizonActivity.h"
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
    assert(calls==6 && horizonActivity().loops==6 && horizonActivity().sleepLoops==5);
}
""")


if __name__ == '__main__':
    unittest.main()
