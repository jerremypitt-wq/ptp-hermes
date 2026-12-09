// Real production palettes, button styles, font selection and icon rasterizer.
#include "horizon/HorizonTheme.h"
#include "horizon/HorizonConfig.h"
#include "horizon/HorizonProfileRuntime.h"
#include <cassert>
#include <cstdio>
#include <vector>
HorizonConfig &HorizonConfig::instance(){static HorizonConfig c;return c;}
namespace {
HzDossierProfileBundle::Bundle profile{};
bool profileInstalled = false;
}

const HzDossierProfileBundle::Bundle *HorizonProfileRuntime::active()
{
    return profileInstalled ? &profile : nullptr;
}

bool horizonIconRasterDump(uint8_t, uint8_t *, int);
int main(int argc,char **argv){
    lv_init();
    auto *display=lv_display_create(800,480);
    auto *screen=lv_screen_active();
    for(uint8_t theme=0;theme<10;++theme){
        HorizonConfig::instance().theme=theme;
        HorizonTheme::styleScreen(screen);
        assert(HorizonTheme::fontNormal()==(theme<5 ? &ui_font_matrix_16 : &ui_font_gm_16));
        assert(lv_obj_get_style_bg_color(screen,0).red==(theme<5 ? 13 : 16));
        auto *button=lv_button_create(screen);
        HorizonTheme::styleDangerButton(button);
        assert(lv_obj_get_style_border_width(button,0)==3);
        assert(lv_obj_get_style_radius(button,0)==0);
        assert(lv_obj_get_style_shadow_width(button,0)==0);
        lv_obj_add_state(button,LV_STATE_PRESSED);
        assert(lv_obj_get_style_border_width(button,0)==3);
        lv_obj_remove_state(button,LV_STATE_PRESSED);
        HorizonTheme::styleAttentionButton(button);
        assert(lv_obj_get_style_border_width(button,0)==3);
        lv_obj_add_state(button,LV_STATE_PRESSED);
        assert(lv_obj_get_style_border_width(button,0)==3);
        lv_obj_delete(button);
        for(int size:{22,24,34}){
            for(uint8_t id=0;id<HorizonIcon::Count;++id){
                std::vector<uint8_t> mask(size*size);
                assert(horizonIconRasterDump(id,mask.data(),size));
                unsigned visible=0;
                for(auto alpha:mask)if(alpha>64)++visible;
                assert(visible>10 && visible<(unsigned)(size*size*3/4));
                auto *icon=HorizonTheme::icon(screen,(HorizonIcon::Id)id,size,HorizonTheme::current().accent);
                assert(!lv_obj_has_flag(icon,LV_OBJ_FLAG_CLICKABLE));
                lv_obj_delete(icon); // release the allocated A8 mask under ASan
                if(argc>1 && theme==0 && size==34){
                    char path[512];snprintf(path,sizeof(path),"%s/icon-%u.pgm",argv[1],id);
                    FILE *file=fopen(path,"wb");assert(file);
                    fprintf(file,"P5\n%d %d\n255\n",size,size);
                    assert(fwrite(mask.data(),1,mask.size(),file)==mask.size());fclose(file);
                }
            }
        }
    }
    profile.hasPalette = true;
    profile.palette[0] = 0x123456;
    profile.palette[4] = 0xabcdef;
    profileInstalled = true;
    HorizonTheme::styleScreen(screen);
    assert(lv_color_eq(lv_obj_get_style_bg_color(screen, 0), gmColor(0x123456)));
    assert(HorizonTheme::current().accent == 0xabcdef);
    profileInstalled = false;
    // Every palette pair is applied without replacing objects or geometry.
    for(uint8_t old=0;old<10;++old)for(uint8_t next=0;next<10;++next){
        HorizonConfig::instance().theme=old;
        auto *button=lv_button_create(screen);
        HorizonTheme::styleButton(button,true);
        lv_obj_set_size(button,300,42);lv_obj_set_pos(button,40,80);
        auto *label=lv_label_create(button);lv_label_set_text(label,"theme");
        HorizonConfig::instance().theme=next;
        HorizonTheme::recolorTree(button,old);
        lv_obj_update_layout(screen);
        assert(lv_obj_get_style_text_font(button,0)==HorizonTheme::fontNormal());
        assert(lv_color_eq(lv_obj_get_style_text_color(button,0),gmColor(HorizonTheme::current().accentText)));
        assert(lv_obj_is_valid(label) && lv_obj_get_width(button)==300);
        assert(lv_color_eq(lv_obj_get_style_bg_color(button,0),gmColor(HorizonTheme::current().accent)));
        lv_obj_delete(button);
    }
    lv_display_delete(display);
    lv_deinit();
}
