// Actual LVGL, extracted actual settings lifecycle; data/builders are doubles.
#include <lvgl.h>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <functional>
#include "horizon/HorizonSecurity.h"
static uint32_t nowMs(){return 100;}
static bool twoPane=true;
// @METRICS@
// @METRICS_FN@
namespace HorizonBoard { using Metrics = ::Metrics; static Metrics metrics=metricsFor(800,480); const Metrics &ui() { return metrics; } }
static int gStatusH(){return HorizonBoard::ui().statusH;} static int gHeaderH(){return HorizonBoard::ui().headerH;}
static int gPad(){return HorizonBoard::ui().pad;}
static int gInputH(){return HorizonBoard::ui().inputH;}
static lv_color_t gmColor(uint32_t c){return lv_color_hex(c);}
struct HorizonPalette { uint32_t panel2=0x202830,border=0x405060,text=0xffffff,ok=0x40ff60; };
namespace HorizonIcon { enum Id { Battery, Radio }; }
struct HorizonTheme {
    static const HorizonPalette &current(){ static HorizonPalette p;return p; }
    static void styleHeader(lv_obj_t *){}
    static lv_obj_t *icon(lv_obj_t *parent,HorizonIcon::Id,int size,uint32_t) {
        auto *icon=lv_obj_create(parent);
        lv_obj_set_size(icon,size,size);
        return icon;
    }
    static void styleKeyboard(lv_obj_t *){}
    static void styleList(lv_obj_t *o) { lv_obj_set_style_pad_all(o,0,0); lv_obj_set_style_border_width(o,0,0); }
    static void styleButton(lv_obj_t *,bool) {}
    static void recolorTree(lv_obj_t *,const HorizonPalette &,uint8_t) {}
    static const lv_font_t *fontSmall(){return &lv_font_montserrat_14;}
    static const lv_font_t *fontNormal(){return &lv_font_montserrat_14;}
};
struct ToolView { bool scan=false,trace=false; void stopScan(){scan=false;} void stopTrace(){trace=false;} };
struct HorizonConfig { bool succeeds=true,silent=false,lockEnabled=false,walletEnabled=false; uint16_t lockTimeoutSec=300; char userPin[5]=""; int saves=0; uint8_t profileTheme=0,theme=0,soundSet=0,orientation=0; uint16_t timeoutSec=60; bool save(){++saves;return succeeds;} uint8_t brand=0; static HorizonConfig &instance(){static HorizonConfig c;return c;} };
struct HorizonBrand { enum class Id { A }; static const char *title(Id){return "brand";} };
namespace HorizonProfileRuntime {
struct Bundle { uint8_t themeCount; };
static Bundle installed{3};
static bool useInstalled = false;
static const Bundle *active() { return useInstalled ? &installed : nullptr; }
}

struct HorizonSound { enum {MESSAGE}; int plays=0; static HorizonSound &instance(){static HorizonSound s;return s;} void stop(){} void play(int){++plays;} };
class HorizonUI {
public:
// @ENUMS@
    int width=800,height=480; int W(){return width;} int H(){return height;}
    bool isPortrait(){return height>width;}
    Screen current=Screen::SETTINGS; bool chatIsChannel=false,kbdCaps=false,kbdShift=false; int kbdLayout=0,kbdPrevAlpha=1;
    lv_obj_t *chatList=nullptr,*chatInput=nullptr,*editName=nullptr,*editCall=nullptr;
    int16_t chatPaneX() const; void kbdShow(lv_obj_t *); void kbdHide();
    void kbdSetLayout(int){}
    lv_obj_t *scr=nullptr;
    SetSel setSel=SetSel::NONE;
// @FIELDS@
    bool displayDirty=false;
    static bool setTwoPane(){return twoPane;}
    void setNavBuild(); void setNavSelect(SetSel,bool=true); void settingsOpen(SetSel);
    void addSetBackRow(); lv_obj_t *setBody(bool reserveFooter=false);
    static void cbSetNav(lv_event_t *); static void cbSetExit(lv_event_t *){} static void cbSetBack(lv_event_t *){}
    Screen screenFor(SetSel);
    void openSetScreen(SetSel sel,const char *,const char *){
        lv_obj_clean(scr);setNav=setPane=setContent=setBackRow=setApplyBtn=nullptr;
        setBrightness=setTheme=setTimeout=setOrientation=nullptr;
        current=screenFor(sel);setSel=sel;
    }
    ToolView tools; ToolView *view=&tools; uint8_t toolSel=0;
    lv_obj_t *toolNav=nullptr,*toolPane=nullptr;
    lv_obj_t *detList=nullptr,*detSub=nullptr,*scanBig=nullptr,*scanPct=nullptr,*scanProg=nullptr;
    lv_obj_t *routeStatus=nullptr,*routeBox=nullptr,*statsList=nullptr,*statsSub=nullptr,*logList=nullptr;
    void beginToolScreen(Screen,const char *,const char *); lv_obj_t *ensureToolNav();
    void showMaster(); static void cbToolRow(lv_event_t *){}
    void clearScreen(Screen screen){
        lv_obj_clean(scr);current=screen;
        setNav=setPane=setContent=setBackRow=setApplyBtn=nullptr;
        setBrightness=setTheme=setTimeout=setOrientation=nullptr;toolNav=toolPane=nullptr;
    }
    lv_obj_t *stTime=nullptr,*stOnline=nullptr,*stUnread=nullptr,*stBattIcon=nullptr;
    lv_obj_t *stLinkIcon=nullptr,*stBatt=nullptr,*stLink=nullptr;
    lv_obj_t *addStatusBar(lv_obj_t *);
    const char *testBattery = "73%";
    void refreshStatus() { lv_label_set_text(stBatt, testBattery); lv_label_set_text(stLink, "MESH"); }
    void addNavHeader(lv_obj_t *,const char *,const char *){}
    int redraws=0,toasts=0;
    void toast(const char *){++toasts;}
    static void cbThemeChanged(lv_event_t *);
    static void cbSoundSet(lv_event_t *);
    static void cbSoundToggle(lv_event_t *);
    static void cbLockToggle(lv_event_t *);
    static void cbLockTimeout(lv_event_t *);
    uint32_t lastTouchMs=0;
    void showSettings(){
        ++redraws;clearScreen(Screen::SETTINGS);
        setNav=setPane=setContent=setTheme=setTimeout=setOrientation=nullptr;
        displayDirty=false; // production theme save already persisted live brightness
        setNavBuild();settingsOpen(SetSel::DISPLAY_SETTINGS);
        auto *body=lv_obj_get_child(setContent,0);
        setTimeout=lv_dropdown_create(body);lv_dropdown_set_options(setTimeout,"0\n30\n60\n120");
        setOrientation=lv_dropdown_create(body);lv_dropdown_set_options(setOrientation,"landscape\nportrait");
    }
    int pins=0;void askPin(const char *,std::function<void()> cb){++pins;cb();} void askBrand(){} void showMenu(){}
    void build(){ auto *b=setBody(); lv_label_set_text(lv_label_create(b),"settings body"); }
    bool dossierReturnToSettings=false;
    void buildDossier(){build();}
    void showDossier(){clearScreen(Screen::DOSSIER);buildDossier();}
    void buildSettings(){showSettings();}
    void buildSetDisplay(){build();} void buildSetTime(){build();} void buildSetSound(){build();}
    void buildSetAbout(){build();} void buildSetMaster(){build();} void buildSetLanguage(){build();}
    void buildSetChannels(){build();} void buildSetChannelDetail(){build();} void buildSetDevice(){build();}
    void buildSetBattery(){build();} void buildSetPin(){build();} void buildSetLock(){build();}
    void buildSetReset(){build();} void buildSetTools(){build();}
};
// @METHODS@
static unsigned objects(lv_obj_t *o){unsigned n=1;for(uint32_t i=0;i<lv_obj_get_child_count(o);++i)n+=objects(lv_obj_get_child(o,i));return n;}
int main(){
    lv_init();
    lv_display_t *display=lv_display_create(800,480);
    HorizonUI ui; ui.scr=lv_screen_active();
    lv_obj_set_style_pad_all(ui.scr,0,0);
    auto *status = ui.addStatusBar(ui.scr);
    lv_obj_update_layout(ui.scr);
    auto *batteryGroup = lv_obj_get_parent(ui.stBatt);
    assert(lv_obj_get_parent(ui.stBattIcon) == batteryGroup);
    assert(lv_obj_get_height(batteryGroup) >= lv_obj_get_height(ui.stBattIcon));
    assert(lv_obj_get_height(batteryGroup) >= lv_obj_get_height(ui.stBatt));
    assert(!strcmp(lv_label_get_text(ui.stBatt), "73%"));
    ui.testBattery = "--%";
    ui.refreshStatus();
    lv_obj_update_layout(ui.scr);
    assert(lv_obj_get_height(batteryGroup) > 0 && !strcmp(lv_label_get_text(ui.stBatt), "--%"));
    lv_obj_delete(status);

    ui.setNavBuild();
    for(unsigned i=0;i<1000;++i){
        for(auto sel:{HorizonUI::SetSel::DISPLAY_SETTINGS,HorizonUI::SetSel::TIME,HorizonUI::SetSel::SOUND,HorizonUI::SetSel::MASTER}){
            ui.settingsOpen(sel);lv_obj_update_layout(ui.scr);
            assert(lv_obj_is_valid(ui.setContent));
            assert(ui.setBackRow==nullptr);
            assert(lv_obj_get_child_count(ui.setContent)==1);
            assert(lv_obj_get_child_count(ui.setPane)==1);
            assert(objects(ui.scr)<55); // no accumulating orphan back rows/screens
            assert(lv_obj_get_x(ui.setPane)==240);
            assert(lv_obj_get_width(ui.setPane)==560);
            assert(lv_obj_get_height(ui.setContent)>0);
        }
    }
    // Actual theme callback on real LVGL dropdowns. It must not redraw
    // inside VALUE_CHANGED or apply pending timeout/orientation drafts.
    ui.showSettings();
    ui.setTheme=lv_dropdown_create(ui.setContent);
    lv_dropdown_set_options(ui.setTheme,"sand\ngraphite\nred\nolive");
    lv_obj_add_event_cb(ui.setTheme,HorizonUI::cbThemeChanged,LV_EVENT_VALUE_CHANGED,&ui);
    auto &cfg=HorizonConfig::instance();
    auto drain=[](){lv_tick_inc(10);lv_timer_handler();};
    lv_dropdown_set_selected(ui.setTimeout,3);lv_dropdown_set_selected(ui.setOrientation,1);
    cfg.succeeds=false;
    lv_dropdown_set_selected(ui.setTheme,1);
    lv_obj_send_event(ui.setTheme,LV_EVENT_VALUE_CHANGED,nullptr);
    assert(cfg.theme==0 && lv_dropdown_get_selected(ui.setTheme)==0);
    int redraws=ui.redraws;drain();assert(ui.redraws==redraws);
    cfg.succeeds=true;
    lv_dropdown_set_selected(ui.setTheme,2);
    lv_obj_send_event(ui.setTheme,LV_EVENT_VALUE_CHANGED,nullptr);
    assert(cfg.theme==2 && ui.redraws==redraws);
    assert(cfg.timeoutSec==60 && cfg.orientation==0);
    drain();assert(ui.redraws==redraws);
    assert(lv_dropdown_get_selected(ui.setTimeout)==3);
    assert(lv_dropdown_get_selected(ui.setOrientation)==1);
    auto *sameContent = ui.setContent;
    HorizonProfileRuntime::useInstalled = true;
    lv_dropdown_set_selected(ui.setTheme, 1);
    lv_obj_send_event(ui.setTheme, LV_EVENT_VALUE_CHANGED, nullptr);
    assert(cfg.theme == 2 && cfg.profileTheme == 1 && ui.setContent == sameContent);
    cfg.succeeds = false;
    lv_dropdown_set_selected(ui.setTheme, 2);
    lv_obj_send_event(ui.setTheme, LV_EVENT_VALUE_CHANGED, nullptr);
    assert(cfg.profileTheme == 1 && lv_dropdown_get_selected(ui.setTheme) == 1);
    cfg.succeeds = true;
    HorizonProfileRuntime::useInstalled = false;
    // Leaving the section before the async call must not pull us back.
    ui.setTheme=lv_dropdown_create(ui.setContent);
    lv_dropdown_set_options(ui.setTheme,"sand\ngraphite\nred\nolive");
    lv_obj_add_event_cb(ui.setTheme,HorizonUI::cbThemeChanged,LV_EVENT_VALUE_CHANGED,&ui);
    lv_dropdown_set_selected(ui.setTheme,3);
    lv_obj_send_event(ui.setTheme,LV_EVENT_VALUE_CHANGED,nullptr);
    ui.settingsOpen(HorizonUI::SetSel::SOUND);
    redraws=ui.redraws;drain();assert(ui.redraws==redraws && ui.setSel==HorizonUI::SetSel::SOUND);
    // Sound save failure: keep RAM, switch state and audible output unchanged.
    auto *sw=lv_switch_create(ui.setContent);
    lv_obj_add_event_cb(sw,HorizonUI::cbSoundToggle,LV_EVENT_VALUE_CHANGED,&ui);
    cfg.succeeds=false;lv_obj_add_state(sw,LV_STATE_CHECKED);
    lv_obj_send_event(sw,LV_EVENT_VALUE_CHANGED,nullptr);
    assert(!cfg.silent && !lv_obj_has_state(sw,LV_STATE_CHECKED));
    auto *button=lv_dropdown_create(ui.setContent);
    lv_dropdown_set_options(button,"triple\ndouble\nsingle");
    lv_obj_add_event_cb(button,HorizonUI::cbSoundSet,LV_EVENT_VALUE_CHANGED,&ui);
    auto *stableContent=ui.setContent;
    lv_dropdown_set_selected(button,2);
    lv_obj_send_event(button,LV_EVENT_VALUE_CHANGED,nullptr);
    assert(cfg.soundSet==0 && HorizonSound::instance().plays==0);
    assert(lv_dropdown_get_selected(button)==0);
    cfg.succeeds=true;lv_dropdown_set_selected(button,2);
    lv_obj_send_event(button,LV_EVENT_VALUE_CHANGED,nullptr);
    assert(cfg.soundSet==2 && HorizonSound::instance().plays==1);
    assert(ui.setContent==stableContent);
    ui.settingsOpen(HorizonUI::SetSel::LOCK);
    auto *lockSwitch=lv_switch_create(ui.setContent);
    lv_obj_add_event_cb(lockSwitch,HorizonUI::cbLockToggle,LV_EVENT_VALUE_CHANGED,&ui);
    auto *lockTimeout=lv_dropdown_create(ui.setContent);
    lv_dropdown_set_options(lockTimeout,"1\n2\n5\n10\n30");
    lv_obj_add_event_cb(lockTimeout,HorizonUI::cbLockTimeout,LV_EVENT_VALUE_CHANGED,&ui);
    stableContent=ui.setContent;
    for(int repeat=0;repeat<100;++repeat){
        cfg.succeeds=false;lv_obj_add_state(lockSwitch,LV_STATE_CHECKED);
        lv_obj_send_event(lockSwitch,LV_EVENT_VALUE_CHANGED,nullptr);
        assert(!cfg.lockEnabled && !lv_obj_has_state(lockSwitch,LV_STATE_CHECKED));
        lv_dropdown_set_selected(lockTimeout,3);
        lv_obj_send_event(lockTimeout,LV_EVENT_VALUE_CHANGED,nullptr);
        cfg.succeeds=true;lv_dropdown_set_selected(lockTimeout,3);
        lv_obj_send_event(lockTimeout,LV_EVENT_VALUE_CHANGED,nullptr);
        assert(cfg.lockTimeoutSec==600 && ui.setContent==stableContent);
    }
    auto *oldContent=ui.setContent;
    ui.displayDirty=true;HorizonConfig::instance().succeeds=false;
    ui.settingsOpen(HorizonUI::SetSel::SOUND);
    assert(ui.setContent==oldContent && ui.displayDirty);
    HorizonConfig::instance().succeeds=true;
    ui.settingsOpen(HorizonUI::SetSel::SOUND);
    assert(!ui.displayDirty && ui.setSel==HorizonUI::SetSel::SOUND);
    // The actual nav callback never asks again inside the open Master tree.
    ui.settingsOpen(HorizonUI::SetSel::MASTER);
    auto *masterButton=lv_obj_get_child(ui.setNav,0);
    lv_obj_send_event(masterButton,LV_EVENT_CLICKED,nullptr);
    assert(ui.pins==0);
    // Actual tool-shell ownership and return-to-Master methods. Content
    // builders and clearScreen are doubles; LVGL objects/deletion are real.
    for(int repeat=0;repeat<100;++repeat){
        ui.beginToolScreen(HorizonUI::Screen::SET_TOOLS,"tools","");ui.ensureToolNav();
        auto *nav=ui.toolNav,*pane=ui.toolPane;
        for(auto screen:{HorizonUI::Screen::TOOL_DETECTOR,HorizonUI::Screen::TOOL_SCAN,
                         HorizonUI::Screen::TOOL_ROUTE,HorizonUI::Screen::TOOL_STATS,
                         HorizonUI::Screen::TOOL_LOG}){
            ui.tools.scan=screen==HorizonUI::Screen::TOOL_SCAN;
            ui.tools.trace=screen==HorizonUI::Screen::TOOL_ROUTE;
            ui.beginToolScreen(screen,"ignored","");ui.ensureToolNav();
            assert(ui.toolNav==nav && ui.toolPane==pane);
            assert(ui.tools.scan==(screen==HorizonUI::Screen::TOOL_SCAN));
            assert(ui.tools.trace==(screen==HorizonUI::Screen::TOOL_ROUTE));
            lv_label_set_text(lv_label_create(pane),"tool content");
        }
        ui.showMaster();
        assert(ui.current==HorizonUI::Screen::SETTINGS && ui.setSel==HorizonUI::SetSel::MASTER);
        assert(lv_obj_is_valid(ui.setContent) && ui.toolNav==nullptr);
    }
    // Exercise the actual single-pane dispatch for formerly missing routes.
    twoPane=false;ui.width=480;ui.height=320;
    HorizonBoard::metrics=metricsFor(480,320);lv_display_set_resolution(display,480,320);
    for(int repeat=0;repeat<50;++repeat){
        for(auto sel:{HorizonUI::SetSel::CHANNELS,HorizonUI::SetSel::CHANNEL_DETAIL,
                      HorizonUI::SetSel::DEVICE,HorizonUI::SetSel::BATTERY,
                      HorizonUI::SetSel::PIN,HorizonUI::SetSel::RESET,HorizonUI::SetSel::TOOLS,
                      HorizonUI::SetSel::LOCK}){
            ui.settingsOpen(sel);lv_obj_update_layout(ui.scr);
            assert(ui.current==ui.screenFor(sel));
            assert(lv_obj_get_child_count(ui.scr)==1);
        }
    }
    twoPane=true;
    lv_obj_clean(ui.scr); ui.kbd=nullptr;
    for(auto size:{std::pair<int,int>{800,480},{480,320},{320,480}}){
        ui.width=size.first;ui.height=size.second;
        HorizonBoard::metrics=metricsFor(ui.width,ui.height);
        lv_display_set_resolution(display,ui.width,ui.height);
        for(bool channel:{false,true}){
            ui.chatIsChannel=channel;ui.current=HorizonUI::Screen::CHAT;
            ui.chatList=lv_obj_create(ui.scr);
            int x=ui.chatPaneX();
            assert(x==(ui.width==800 ? 240:0));
            for(int repeat=0;repeat<20;++repeat){
                ui.kbdShow(nullptr);lv_obj_update_layout(ui.scr);
                assert(lv_obj_get_x(ui.kbd)==0 && lv_obj_get_width(ui.kbd)==ui.width);
                assert(lv_obj_get_y(ui.kbd)>=0);
                assert(lv_obj_get_y(ui.kbd)+lv_obj_get_height(ui.kbd)==ui.height-gInputH());
                assert(lv_obj_get_x(ui.chatList)==x);
                assert(lv_obj_get_width(ui.chatList)==ui.width-x);
                assert(lv_obj_get_height(ui.chatList)>0);
                ui.kbdHide();lv_obj_update_layout(ui.scr);
                assert(lv_obj_get_x(ui.chatList)==x);
                assert(lv_obj_get_width(ui.chatList)==ui.width-x);
            }
            ui.chatInput = lv_textarea_create(ui.scr);
            ui.kbdLayout = 2;
            ui.kbdShow(ui.chatInput);
            assert(ui.kbdShift && ui.kbdLayout == ui.kbdPrevAlpha);
            lv_textarea_set_text(ui.chatInput, "Draft");
            ui.kbdHide();
            ui.kbdShow(ui.chatInput);
            assert(!ui.kbdShift && !strcmp(lv_textarea_get_text(ui.chatInput), "Draft"));
            ui.kbdHide();
            lv_obj_clean(ui.scr);ui.kbd=ui.chatList=ui.chatInput=nullptr;
        }
    }
    lv_display_delete(display);lv_deinit();
}
