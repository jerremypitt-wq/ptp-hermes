// Actual LVGL, extracted actual settings lifecycle; data/builders are doubles.
#include <lvgl.h>
#include <cassert>
#include <cstdint>
#include <functional>
// @METRICS@
// @METRICS_FN@
namespace GermesBoard { using Metrics = ::Metrics; static Metrics metrics=metricsFor(800,480); const Metrics &ui() { return metrics; } }
static int gStatusH(){return GermesBoard::ui().statusH;} static int gHeaderH(){return GermesBoard::ui().headerH;}
static int gInputH(){return GermesBoard::ui().inputH;}
static lv_color_t gmColor(uint32_t c){return lv_color_hex(c);}
struct Palette { uint32_t panel2=0x202830,border=0x405060,text=0xffffff; };
struct GermesTheme {
    static const Palette &current(){ static Palette p;return p; }
    static void styleKeyboard(lv_obj_t *){}
    static void styleList(lv_obj_t *o) { lv_obj_set_style_pad_all(o,0,0); lv_obj_set_style_border_width(o,0,0); }
    static void styleButton(lv_obj_t *,bool) {}
    static const lv_font_t *fontSmall(){return &lv_font_montserrat_14;}
    static const lv_font_t *fontNormal(){return &lv_font_montserrat_14;}
};
struct GermesConfig { uint8_t brand=0; static GermesConfig &instance(){static GermesConfig c;return c;} };
struct GermesBrand { enum class Id { A }; static const char *title(Id){return "brand";} };
class GermesUI {
public:
// @ENUMS@
    int width=800,height=480; int W(){return width;} int H(){return height;}
    bool isPortrait(){return height>width;}
    Screen current=Screen::SETTINGS; bool chatIsChannel=false,kbdCaps=false; int kbdLayout=0;
    lv_obj_t *chatList=nullptr;
    int16_t chatPaneX() const; void kbdShow(lv_obj_t *); void kbdHide();
    void kbdSetLayout(int){}
    lv_obj_t *scr=nullptr;
    SetSel setSel=SetSel::NONE;
// @FIELDS@
    bool displayDirty=false;
    static bool setTwoPane(){return true;}
    void setNavBuild(); void setNavSelect(SetSel,bool=true); void settingsOpen(SetSel);
    void addSetBackRow(); lv_obj_t *setBody();
    static void cbSetNav(lv_event_t *){} static void cbSetExit(lv_event_t *){} static void cbSetBack(lv_event_t *){}
    Screen screenFor(SetSel){return Screen::SETTINGS;}
    void openSetScreen(SetSel,const char *,const char *){}
    void askPin(const char *,std::function<void()> cb){cb();} void askBrand(){} void showMenu(){}
    void build(){ auto *b=setBody(); lv_label_set_text(lv_label_create(b),"settings body"); }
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
    GermesUI ui; ui.scr=lv_screen_active();
    lv_obj_set_style_pad_all(ui.scr,0,0);
    ui.setNavBuild();
    for(unsigned i=0;i<1000;++i){
        for(auto sel:{GermesUI::SetSel::DISPLAY_SETTINGS,GermesUI::SetSel::TIME,GermesUI::SetSel::LANG,GermesUI::SetSel::SOUND,GermesUI::SetSel::MASTER}){
            ui.settingsOpen(sel);lv_obj_update_layout(ui.scr);
            assert(lv_obj_is_valid(ui.setContent));
            assert(ui.setBackRow==nullptr);
            assert(lv_obj_get_child_count(ui.setContent)==1);
            assert(lv_obj_get_child_count(ui.setPane)==1);
            assert(objects(ui.scr)<45); // no accumulating orphan back rows/screens
            assert(lv_obj_get_x(ui.setPane)==240);
            assert(lv_obj_get_width(ui.setPane)==560);
            assert(lv_obj_get_height(ui.setContent)>0);
        }
    }
    lv_obj_clean(ui.scr); ui.kbd=nullptr;
    for(auto size:{std::pair<int,int>{800,480},{480,320},{320,480}}){
        ui.width=size.first;ui.height=size.second;
        GermesBoard::metrics=metricsFor(ui.width,ui.height);
        lv_display_set_resolution(display,ui.width,ui.height);
        for(bool channel:{false,true}){
            ui.chatIsChannel=channel;ui.current=GermesUI::Screen::CHAT;
            ui.chatList=lv_obj_create(ui.scr);
            int x=ui.chatPaneX();
            assert(x==(ui.width==800 && !channel ? 240:0));
            for(int repeat=0;repeat<20;++repeat){
                ui.kbdShow(nullptr);lv_obj_update_layout(ui.scr);
                assert(lv_obj_get_x(ui.kbd)==x);
                assert(lv_obj_get_x(ui.kbd)+lv_obj_get_width(ui.kbd)==ui.width);
                assert(lv_obj_get_y(ui.kbd)>=0);
                assert(lv_obj_get_y(ui.kbd)+lv_obj_get_height(ui.kbd)==ui.height-gInputH());
                assert(lv_obj_get_x(ui.chatList)==x);
                assert(lv_obj_get_width(ui.chatList)==ui.width-x);
                assert(lv_obj_get_height(ui.chatList)>0);
                ui.kbdHide();lv_obj_update_layout(ui.scr);
                assert(lv_obj_get_x(ui.chatList)==x);
                assert(lv_obj_get_width(ui.chatList)==ui.width-x);
            }
            lv_obj_clean(ui.scr);ui.kbd=ui.chatList=nullptr;
        }
    }
    lv_display_delete(display);lv_deinit();
}
