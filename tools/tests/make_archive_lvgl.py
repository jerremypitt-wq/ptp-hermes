"""Generate an LVGL test with production archive widgets, store and simulated flash."""
from pathlib import Path
import sys

root = Path(__file__).resolve().parents[2]
src = (root / "src/horizon/HorizonChatUI.cpp").read_text()
methods = src[src.index("void HorizonUI::openArchive("):src.index("void HorizonUI::cbOpenChat(")]
Path(sys.argv[1]).write_text(r'''
#include <lvgl.h>
#include "PortduinoFS.h"
#include "horizon/HorizonStore.h"
#include <cassert>
#include <cstdio>
#include <cstring>

fs::FS PortduinoFS;
int gStatusH(){return 24;}
int gHeaderH(){return 44;}
lv_color_t gmColor(uint32_t c){return lv_color_hex(c);}
const char *gmTr(const char *text){return text;}
struct HorizonTheme {
    uint32_t accent = 0x11ffff;
    static const HorizonTheme &current(){static HorizonTheme p;return p;}
    static void styleList(lv_obj_t *){}
    static void styleButton(lv_obj_t *,bool){}
    static const lv_font_t *fontSmall(){return LV_FONT_DEFAULT;}
};
struct View {
    HorizonStore store;
    HorizonStore &getStore(){return store;}
};
struct HorizonUI {
    enum class Screen { DM_ARCHIVE };
    View *view;
    lv_obj_t *scr = lv_screen_active(), *archiveList = nullptr;
    HzArchivePage archive;
    uint32_t archiveDirectoryCursor = 0, selected = 0;
    bool archiveDirectoryReverse = false;
    int W(){return lv_display_get_horizontal_resolution(nullptr);}
    int H(){return lv_display_get_vertical_resolution(nullptr);}
    void clearScreen(Screen){lv_obj_clean(scr);}
    lv_obj_t *pageRoot(){return scr;}
    void addStatusBar(lv_obj_t *){}
    void addNavHeader(lv_obj_t *,const char *,const char *){}
    void showChatDm(uint32_t peer){selected=peer;}
    void formatSender(uint32_t node,char *out,size_t cap){snprintf(out,cap,"peer %u",node);}
    void fmtTime(uint32_t,char *out,size_t cap){snprintf(out,cap,"12:00");}
    void fmtDate(uint32_t,char *out,size_t cap){snprintf(out,cap,"12.12.2026");}
    void openArchive(uint32_t, uint32_t=0, bool=false);
    void pollArchive();
    void finish(){
        unsigned ticks=0;
        while(archiveList && ticks++ < 100) pollArchive();
        assert(!archiveList && archive.state==HzArchivePage::State::Ready);
        lv_obj_update_layout(scr);
        auto list=lv_obj_get_child(scr,0);
        for(unsigned i=1;i<lv_obj_get_child_count(scr);i++) {
            auto control=lv_obj_get_child(scr,i);
            assert(lv_obj_get_y(control)>=lv_obj_get_y(list)+lv_obj_get_height(list));
            assert(lv_obj_get_x(control)>=0 && lv_obj_get_x(control)+lv_obj_get_width(control)<=W());
        }
    }
    void click(int i){lv_obj_send_event(lv_obj_get_child(scr,i),LV_EVENT_CLICKED,nullptr);}
};
''' + methods + r'''
int main(){
    lv_init();
    View view;
    auto &store=view.store;
    store.setMyNode(1);
    for(unsigned id=2;id<=26;id++) store.addMessage(id,1,0,100,"one",true);
    for(unsigned i=0;i<70;i++) store.addMessage(14,1,0,i,"100% ready",true);
    const auto unread=store.unreadTotal();
    for(auto wh:{std::pair<int,int>{320,480},{480,320},{800,480}}) {
        auto display=lv_display_create(wh.first,wh.second);
        lv_display_set_default(display);
        HorizonUI ui{};
        ui.view=&view;
        ui.openArchive(0);
        ui.finish();
        assert(ui.archive.rows.front().key==2);
        ui.click(1);
        ui.finish();
        assert(ui.archive.rows.front().key==14);
        lv_obj_send_event(lv_obj_get_child(lv_obj_get_child(ui.scr,0),0),LV_EVENT_CLICKED,nullptr);
        ui.finish();
        assert(ui.archive.peer==14 && ui.archive.rows.size()==12);
        auto text=lv_obj_get_child(lv_obj_get_child(ui.scr,0),1);
        assert(!strcmp(lv_label_get_text(text),"100% ready"));
        const auto first=ui.archive.rows.front().key;
        ui.click(1);
        ui.finish();
        assert(ui.archive.previous && ui.archive.next && ui.archive.rows.front().key<first);
        ui.click(1);
        ui.finish();
        assert(ui.archive.rows.front().key==first);
        ui.click(2);
        assert(ui.selected==14 && store.unreadTotal()==unread);
        lv_display_delete(display);
    }
    lv_deinit();
}
''')
