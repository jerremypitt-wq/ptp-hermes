// Real LVGL, layout, metrics, style and icon. Stub only surrounding navigation,
// radio and list data, so a click cannot use any real hardware.
#include "horizon/HorizonBoard.h"
#include "horizon/HorizonTheme.h"
#include "horizon/HzPageBody.h"
#include "horizon/HorizonConfig.h"
#include "horizon/HorizonProfileRuntime.h"
#include "horizon/IHzNodeSource.h"
#include "horizon/HzNodeActivity.h"
#include <algorithm>
#include <vector>
#include <cassert>
#include <cstdio>
#include <string>
HorizonConfig &HorizonConfig::instance(){static HorizonConfig c;return c;}
const HzDossierProfileBundle::Bundle *HorizonProfileRuntime::active(){return nullptr;}
static int16_t w, h;
int16_t W(){return w;}
int16_t H(){return h;}
namespace HorizonBoard {
// @METRICS@
const Metrics &ui(){return uiFor(w,h);}
}
int16_t gStatusH(){return HorizonBoard::ui().statusH;}
int16_t gHeaderH(){return HorizonBoard::ui().headerH;}
enum class Screen {CONTACTS};
struct HorizonConvo { unsigned unread; };
struct Identity { char callsign[24]; };
bool HorizonConfig::isFavorite(uint32_t) const {return false;}
#define gsnprintf snprintf
#include "horizon/HorizonMap.h"
bool GmMapStore::isTombstoned(const char *) const {return false;}
size_t GmMapStore::sharedCount() const {return 50;}
struct GmMapUi {
    bool filterOpen=false, fType[5]={}, fShared=true, fPriv=true;
    int viewH=h, tab=0;
    lv_obj_t *filterPanel=nullptr, *filterRows[7]={};
};
bool pointTypeEnabled(GmMapStore &,int){return true;}
const char *pointLabel(GmMapStore &,int){return "Объект";}
struct View {
    GmMapStore points;
    unsigned queries=0, pushes=0;
    bool master=false;
    GmMapStore &getMapStore(){return points;}
    bool radioConnected(){return true;}
    bool mapCanPublish(){return master;}
    bool mapRequestRefresh(){++queries;return true;}
    bool mapPublishChanges(){++pushes;return true;}
    unsigned count=16;
    void refreshGroupContacts(){}
    HzNodeActivity nodeActivity() const { return {2000000,1199}; }
    uint32_t getMyNodeNum() const {return 1;}
    template<class F> void forEachNode(F f){
        for(unsigned i=0;i<count;++i){
            HzNodeInfo node{};
            node.id=i+10;node.hasContactName=true;node.lastHeard=2000000-i;
            f(node);
        }
    }
    bool isGroupContact(uint32_t) const {return true;}
    const char *nodeShortName(uint32_t) const {return "B";}
    const char *displayName(uint32_t) const {return "Beta";}
    bool findNode(uint32_t,HzNodeInfo&) const {return false;}
    View &getStore(){return *this;}
    const Identity *findDossier(uint32_t){return nullptr;}
    const HorizonConvo *findDmConvo(uint32_t){return nullptr;}
    unsigned requests=0;
    const char *requestContactRefresh(){return ++requests==1 ? nullptr : "Радио занято";}
};
struct HorizonUI {
    View fake, *view=&fake;
    GmMapUi mapStorage, *mapUi=&mapStorage;
    void sectionLabel(lv_obj_t *obj,const char *label){lv_label_set_text(lv_label_create(obj),label);}
    void mapBuildFilterPanel();
    static void cbMapFilterRow(lv_event_t*){}
    static void cbMapFilterReset(lv_event_t*){}
    lv_obj_t *scr=lv_screen_active(), *contactsList=nullptr, *contactsFavLabel=nullptr, *contactPane=nullptr;
    unsigned contactsFilter=2, cardNode=42;
    bool mapPickMode=false,cardInline=false;
    std::string last;
    void toast(const char *msg){last=msg;}
    void clearScreen(Screen){lv_obj_clean(scr);HorizonTheme::styleScreen(scr);}
    lv_obj_t *body = nullptr;
    lv_obj_t *pageRoot(){return body ? body : scr;}
    void addStatusBar(lv_obj_t*){
        if (HorizonBoard::ui().compact) body = hzMakePageBody(scr, gStatusH(), H());
    }
    void addNavHeader(lv_obj_t*,const char*,const char*){}
    const char *profileSectionTitle(const char*,const char *name){return name;}
    static void cbFilter(lv_event_t*){}
    void buildContactCardInto(lv_obj_t*,uint32_t){}
    Screen current=Screen::CONTACTS;
    HzContactRefresh contactsRefresh;
    // @ROWS@
    static void cbContact(lv_event_t*){}
    static void cbContactGo(lv_event_t*){}
    void addNodeStorageNotices(lv_obj_t*){}
    void fmtLastHeard(uint32_t,uint32_t,char *text,size_t n){snprintf(text,n,"сейчас");}
    void rebuildContactsList();
    void buildContacts();
};
// @CONTACTS@
int main(){
    lv_init();
    for(auto size : {std::pair<int,int>{480,320},{320,480},{800,480},{480,800}}){
        w=size.first;h=size.second;
        auto *display=lv_display_create(w,h);
        lv_display_set_default(display);
        for(int n=0;n<10;++n){
            HorizonConfig::instance().theme=n;
            HorizonUI ui;
            ui.mapPickMode=n%2;
            ui.cardInline=HorizonBoard::ui().twoPane && !ui.mapPickMode;
            ui.buildContacts();
            lv_obj_update_layout(ui.scr);
            auto *filters=lv_obj_get_parent(lv_obj_get_parent(ui.contactsFavLabel));
            lv_area_t controls,list,button;
            lv_obj_get_coords(filters,&controls);
            lv_obj_get_coords(ui.contactsList,&list);
            for(unsigned k=0;k<4;++k){
                lv_area_t tab;
                lv_obj_get_coords(lv_obj_get_child(filters,k),&tab);
                if(tab.y2>controls.y2)std::fprintf(stderr,"%dx%d tab %u bottom=%d filter bottom=%d\n",w,h,k,tab.y2,controls.y2);
                assert(tab.y2<=controls.y2 && tab.x2<w && tab.y2<list.y1);
            }
            auto *refresh=lv_obj_get_child_by_type(ui.pageRoot(),0,&lv_button_class);
            assert(refresh && lv_obj_has_flag(refresh,LV_OBJ_FLAG_CLICKABLE));
            lv_obj_get_coords(refresh,&button);
            assert(button.x1>=0 && button.x1<=10 && button.y2<h && h-button.y2<=10);
            assert(button.y1>list.y2 && button.x2<list.x2 && button.x2-button.x1>=37);
            assert(button.y2-button.y1>=35 && list.y2-list.y1>=2*54);
            auto *canvas=lv_obj_get_child(refresh,0);
            assert(canvas && lv_obj_check_type(canvas,&lv_canvas_class) && !lv_obj_has_flag(canvas,LV_OBJ_FLAG_CLICKABLE));
            lv_obj_add_state(refresh,LV_STATE_PRESSED);
            lv_tick_inc(400);lv_anim_refr_now();
            assert(!lv_color_eq(lv_obj_get_style_image_recolor(canvas,LV_PART_MAIN),
                                lv_obj_get_style_bg_color(refresh,LV_PART_MAIN)));
            lv_obj_remove_state(refresh,LV_STATE_PRESSED);
            const auto *mask=lv_canvas_get_draw_buf(canvas);
            const int s=mask->header.w;
            assert(s>=24 && mask->header.h==unsigned(s));
            const auto alpha=[&](int x,int y){return mask->data[(s*y/100)*mask->header.stride+s*x/100];};
            assert(alpha(50,50)<10 && alpha(15,50)>64 && alpha(50,85)>64 && alpha(50,15)>64);
            assert(alpha(84,34)>64 && alpha(65,35)>64 && alpha(84,14)>64 && alpha(86,49)<16);
            lv_obj_scroll_to_y(ui.contactsList,76,LV_ANIM_OFF);
            lv_obj_update_layout(ui.scr);
            const auto scroll=lv_obj_get_scroll_y(ui.contactsList);
            assert(scroll>0);
            lv_obj_send_event(refresh,LV_EVENT_CLICKED,nullptr);
            assert(ui.fake.requests==1 && !ui.last.empty() && ui.contactsFilter==2 && ui.cardNode==42);
            assert(ui.mapPickMode==bool(n%2) && lv_obj_get_scroll_y(ui.contactsList)==scroll);
            ++ui.fake.count;
            ui.rebuildContactsList();
            lv_obj_update_layout(ui.scr);
            assert(ui.contactRows.size()==17 && lv_obj_get_scroll_y(ui.contactsList)==scroll);
            ui.fake.count=0;
            ui.rebuildContactsList();
            lv_obj_update_layout(ui.scr);
            assert(!lv_obj_get_scroll_y(ui.contactsList));
            lv_obj_send_event(refresh,LV_EVENT_CLICKED,nullptr);
            assert(ui.fake.requests==2 && ui.last=="Радио занято");
            if(ui.contactPane)assert(lv_obj_get_x(ui.contactPane)>button.x2 && lv_obj_get_height(ui.contactPane)>lv_obj_get_height(ui.contactsList));
            lv_obj_clean(ui.scr);
            // Use the panel's real font family only at its supported resolutions.
            if (bool(HORIZON_PANEL_RGB)==(std::max(w,h)==800)) for(bool master:{false,true}){
                ui.fake.master=master;
                ui.mapBuildFilterPanel();
                auto *panel=ui.mapUi->filterPanel;
                lv_obj_update_layout(ui.scr);
                lv_obj_scroll_to_view(lv_obj_get_child(panel,-1),LV_ANIM_OFF);
                lv_obj_update_layout(ui.scr);
                int found=0;
                for(unsigned i=0;i<lv_obj_get_child_count(panel);++i){
                    auto *b=lv_obj_get_child(panel,i);
                    if(!lv_obj_check_type(b,&lv_button_class))continue;
                    auto *l=lv_obj_get_child(b,0);
                    std::string text=lv_label_get_text(l);
                    const bool publish=text=="Разослать изменения";
                    if(!publish && text!="Обновить точки")continue;
                    assert(!publish || master);
                    assert(i+((master&&!publish)?2:1)==lv_obj_get_child_count(panel));
                    assert(lv_obj_get_height(b)>=30 && lv_obj_get_height(b)<=38);
                    lv_area_t a{},label{},clip{};
                    lv_obj_get_coords(b,&a);lv_obj_get_coords(l,&label);lv_obj_get_coords(panel,&clip);
                    if(master) std::fprintf(stderr,"filter %dx%d theme %d: %s %dx%d, label %dx%d\n",
                        w,h,n,text.c_str(),a.x2-a.x1+1,a.y2-a.y1+1,label.x2-label.x1+1,label.y2-label.y1+1);
                    assert(label.x1>a.x1 && label.x2<a.x2 && label.y1>a.y1 && label.y2<a.y2);
                    assert(a.y1>=clip.y1 && a.y2<=clip.y2 && a.x1>=clip.x1 && a.x2<=clip.x2);
                    assert(clip.y2<h && clip.x2<w);
                    lv_obj_send_event(b,LV_EVENT_CLICKED,nullptr);
                    ++found;
                }
                assert(found==(master?2:1) && ui.fake.queries==(master?2u:1u) && ui.fake.pushes==unsigned(master));
            }
            if(!n)std::printf("%dx%d list bottom=%d button=(%d,%d)..(%d,%d) icon=%d\n",w,h,list.y2,button.x1,button.y1,button.x2,button.y2,s);
        }
        lv_display_delete(display);
    }
    lv_deinit();
}
