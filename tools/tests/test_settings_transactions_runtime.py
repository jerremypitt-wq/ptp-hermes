"""Execute production settings callbacks with the real config declaration.

Filesystem, LVGL and radio are doubles here; see check_settings_lvgl.sh for
real LVGL lifecycle coverage. No device or power-cut claim.
"""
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


class SettingsTransactions(unittest.TestCase):
    def test_actual_callbacks_failure_then_retry(self):
        setup = (ROOT / 'src/horizon/HorizonSetupUI.cpp').read_text()
        source = r'''
#include "horizon/HorizonConfig.h"
#include "horizon/HorizonSecurity.h"
#include "horizon/HorizonStrings.h"
#include "horizon/HorizonBrand.h"
#include "horizon/HorizonLang.h"
#include "horizon/HorizonProfileRuntime.h"
#include <cassert>
#include <cstring>
#include <functional>
#include <string>
using namespace HorizonStrings;
static bool saveOk=false;
HorizonConfig &HorizonConfig::instance(){static HorizonConfig c;return c;}
bool HorizonConfig::save() const {return saveOk;}
std::string HorizonConfig::meshLongName(const char *) const {return std::string(callsign) + " [" + std::to_string(group) + "]";}
std::string HorizonConfig::meshShortName() const {return std::string(callsign).substr(0, 4);}
namespace HorizonProfileRuntime {
std::string characterRankKey() {
    const auto &cfg = HorizonConfig::instance();
    return cfg.characterRankId.empty() ? "rank." + std::to_string(cfg.rank) : cfg.characterRankId;
}
std::string characterGroupKey() {
    const auto &cfg = HorizonConfig::instance();
    return cfg.characterGroupId.empty() ? "group." + std::to_string(cfg.group) : cfg.characterGroupId;
}
std::vector<CharacterOption> characterRankOptions() {
    std::vector<CharacterOption> options;
    for (uint8_t i = 0; i < HorizonStrings::kRankCount; ++i)
        options.push_back({"rank." + std::to_string(i), "", i});
    return options;
}
std::vector<CharacterOption> characterGroupOptions() {
    std::vector<CharacterOption> options;
    for (uint8_t i = 0; i < HorizonStrings::kGroupCount; ++i)
        options.push_back({"group." + std::to_string(i), "", i});
    return options;
}
const char *characterGroupTag() { return nullptr; }
}
namespace HorizonStrings {
const TimeoutEntry kTimeouts[]={{"0",0},{"60",60},{"120",120}};
const uint8_t kTimeoutCount=3;
void copyUtf8(char *dst,size_t cap,const char *src){strncpy(dst,src,cap-1);dst[cap-1]=0;}
}
namespace HorizonLang {
static Lang active=Lang::RU;
void set(Lang l){active=l;}
}
struct Object {int value=0;void *data=nullptr;std::string text;bool checked=false;};
using lv_obj_t=Object;
struct lv_event_t {void *self;Object *target;};
static void *lv_event_get_user_data(lv_event_t *e){return e->self;}
static Object *lv_event_get_current_target(lv_event_t *e){return e->target;}
static void lv_dropdown_set_selected(Object *o,int value){o->value=value;}
static int lv_dropdown_get_selected(Object *o){return o->value;}
static int lv_slider_get_value(Object *o){return o->value;}
static const char *lv_textarea_get_text(Object *o){return o->text.c_str();}
constexpr int LV_STATE_CHECKED=1, LV_OBJ_FLAG_HIDDEN=2;
static bool lv_obj_is_valid(Object *o){return o!=nullptr;}
static void lv_obj_add_flag(Object *o,int){o->value=1;}
static void lv_obj_remove_flag(Object *o,int){o->value=0;}
static bool lv_obj_has_state(Object *o,int){return o->checked;}
static void lv_obj_add_state(Object *o,int){o->checked=true;}
static void lv_obj_remove_state(Object *o,int){o->checked=false;}
static uint32_t nowMs(){return 100;}
struct DisplayDriver {int changes=0;void setBrightness(uint8_t){++changes;}void setScreenTimeout(uint16_t){++changes;}};
struct meshtastic_Channel {bool has_settings=false;struct {char name[12]="";} settings;};
struct View {
    int owners=0,announces=0,refreshes=0,channels=0;DisplayDriver driver;
    bool applyOwnerFromDossier(){++owners;return true;}void announceDossier(){++announces;}
    void rebootNode(){}void refreshGroupContacts(){++refreshes;}
    const meshtastic_Channel *radioChannel(uint8_t){return nullptr;}
    void applyChannelSettings(uint8_t,const char *,uint8_t){++channels;}
    DisplayDriver *getDisplayDriver(){return &driver;}
};
static bool hasCustomKey(View *,uint8_t){return false;}
static int currentKeyIndex(View *,uint8_t){return 0;}
struct HorizonUI {
    enum class SetSel {LANG,LOCK,CHANNELS,DISPLAY_SETTINGS};
    View *view;explicit HorizonUI(View *v):view(v){}
    Object *lockTimeoutControls=nullptr;
    Object *editName=nullptr,*editCall=nullptr,*editRank=nullptr,*editGroup=nullptr;
    Object *setDetailCh=nullptr,*setDetailName=nullptr,*setDetailKey=nullptr;
    Object *setBrightness=nullptr,*setTimeout=nullptr,*setOrientation=nullptr,*setTheme=nullptr,*setVbatScale=nullptr;
    uint8_t setDetailKind=0;bool channelsDirty=false,displayDirty=true;
    uint32_t lastTouchMs=0;int screens=0,opens=0,toasts=0;
    std::function<void()> confirmed,cancelled;
    void toast(const char *,...){++toasts;}
    void askConfirm(const char *,const char *,std::function<void()> yes,std::function<void()> no={}){confirmed=yes;cancelled=no;}
    static bool setTwoPane(){return true;}
    void settingsOpen(SetSel){++opens;}void buildSettings(){++screens;}
    void showSettings(){++screens;}void showMaster(){++screens;}void showDossier(){++screens;}
    void saveDossier();void askLanguage();
    static void cbSetApplyBattery(lv_event_t *);static void cbSetApplyDisplay(lv_event_t *);
    static void cbSetApplyChannelDetail(lv_event_t *);static void cbLockToggle(lv_event_t *);static void cbLockTimeout(lv_event_t *);
};
'''
        names = ('saveDossier', 'askLanguage', 'cbSetApplyBattery',
                 'cbSetApplyDisplay', 'cbSetApplyChannelDetail', 'cbLockToggle', 'cbLockTimeout')
        source += '\n'.join(function(setup, 'HorizonUI::' + n) for n in names)
        source += r'''
int main(){
    View view;HorizonUI ui(&view);auto &cfg=HorizonConfig::instance();
    Object target;lv_event_t event{&ui,&target};
    Object name,call,rank,group;name.text="New";call.text="Call";rank.value=2;group.value=3;
    ui.editName=&name;ui.editCall=&call;ui.editRank=&rank;ui.editGroup=&group;
    strcpy(cfg.charName,"Old");strcpy(cfg.callsign,"OldCall");
    ui.saveDossier();assert(!strcmp(cfg.charName,"Old") && !strcmp(cfg.callsign,"OldCall"));
    assert(cfg.rank==0 && cfg.group==0 && view.owners==0 && !ui.confirmed);
    saveOk=true;ui.saveDossier();assert(!strcmp(cfg.charName,"New") && view.owners==0 && view.announces==1 && ui.confirmed);
    ui.confirmed();assert(view.owners==1);

    // Character name/rank do not participate in Meshtastic owner names.
    ui.confirmed={};name.text="Only character name";rank.value=3;
    ui.saveDossier();
    assert(view.owners==1 && view.announces==2 && !ui.confirmed);

    // Squad tag affects the long mesh name and therefore asks before set_owner.
    group.value=4;ui.saveDossier();
    assert(view.owners==1 && view.announces==3 && ui.confirmed);
    ui.confirmed();assert(view.owners==2);
    saveOk=false;ui.askLanguage();ui.confirmed();assert(cfg.lang==0 && HorizonLang::active==HorizonLang::Lang::RU);
    saveOk=true;ui.askLanguage();ui.confirmed();assert(cfg.lang==1 && HorizonLang::active==HorizonLang::Lang::EN);
    Object scale;scale.value=1100;ui.setVbatScale=&scale;saveOk=false;
    int screens=ui.screens;HorizonUI::cbSetApplyBattery(&event);assert(cfg.vbatScale==1000 && ui.screens==screens);
    saveOk=true;HorizonUI::cbSetApplyBattery(&event);assert(cfg.vbatScale==1100 && ui.screens==screens+1);
    target.value=3;saveOk=false;int opens=ui.opens;
    HorizonUI::cbLockTimeout(&event);assert(cfg.lockTimeoutSec==300 && ui.opens==opens);
    target.value=3;saveOk=true;HorizonUI::cbLockTimeout(&event);assert(cfg.lockTimeoutSec==600 && ui.opens==opens);
    Object lockTimeout;lockTimeout.value=1;ui.lockTimeoutControls=&lockTimeout;
    target.checked=true;saveOk=true;
    HorizonUI::cbLockToggle(&event);assert(!cfg.lockEnabled && !target.checked);
    strcpy(cfg.userPin,"9876");
    target.checked=true;saveOk=false;opens=ui.opens;
    HorizonUI::cbLockToggle(&event);assert(!cfg.lockEnabled && !target.checked && ui.opens==opens);
    target.checked=true;saveOk=true;HorizonUI::cbLockToggle(&event);assert(cfg.lockEnabled && ui.lastTouchMs==100 && lockTimeout.value==0);
    target.checked=false;HorizonUI::cbLockToggle(&event);assert(!cfg.lockEnabled && lockTimeout.value==1);
    Object channel,key;channel.value=3;key.value=0xff;ui.setDetailCh=&channel;ui.setDetailKey=&key;ui.setDetailKind=1;
    saveOk=false;HorizonUI::cbSetApplyChannelDetail(&event);
    assert(cfg.groupCh==1 && !view.refreshes && !view.channels && !ui.channelsDirty);
    saveOk=true;HorizonUI::cbSetApplyChannelDetail(&event);assert(cfg.groupCh==3 && view.refreshes==1 && view.channels==1);
#if defined(HORIZON_PANEL_35)
    assert(cfg.orientation == 1); // factory default is portrait
#else
    assert(cfg.orientation == 0);
#endif
    cfg.orientation = 0; // simulate an existing landscape setting before exercising rollback
    Object timeout,orientation;timeout.value=2;orientation.value=1;ui.setTimeout=&timeout;ui.setOrientation=&orientation;
    event.target=&timeout;
    saveOk=false;int changes=view.driver.changes;HorizonUI::cbSetApplyDisplay(&event);
    assert(cfg.timeoutSec==60 && cfg.orientation==0 && ui.displayDirty && view.driver.changes==changes);
    timeout.value=2;saveOk=true;HorizonUI::cbSetApplyDisplay(&event);
    assert(cfg.timeoutSec==120 && !ui.displayDirty && view.driver.changes==changes);
#if !HORIZON_PANEL_RGB
    event.target=&orientation;
    saveOk=true;HorizonUI::cbSetApplyDisplay(&event);
    assert(cfg.orientation==0 && ui.confirmed && orientation.value==0);
    saveOk=false;ui.confirmed();assert(cfg.orientation==0);
    saveOk=true;ui.confirmed();assert(cfg.orientation==1);
#endif
}
'''
        with tempfile.TemporaryDirectory(prefix='gm-settings-txn-') as directory:
            tmp = Path(directory)
            (tmp / 'main.cpp').write_text(source)
            for panel in ('35', '50'):
                flags = ['-std=c++17', '-Wall', '-Wextra', '-Werror', '-DHORIZON_PANEL_' + panel]
                if os.getenv('HORIZON_CHAT_SANITIZE') == '1':
                    flags += ['-O1', '-g', '-fno-pie', '-no-pie', '-fsanitize=address,undefined']
                subprocess.run(['g++', *flags, '-I', str(ROOT / 'src'), str(tmp / 'main.cpp'), '-o', str(tmp / 'test')], check=True)
                subprocess.run([str(tmp / 'test')], check=True)


if __name__ == '__main__':
    unittest.main()
