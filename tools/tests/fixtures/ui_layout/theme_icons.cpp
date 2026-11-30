// Real production palettes, button styles, font selection and icon rasterizer.
#include "germes/GermesTheme.h"
#include "germes/GermesConfig.h"
#include <cassert>
#include <cstdio>
#include <vector>
GermesConfig &GermesConfig::instance(){static GermesConfig c;return c;}
bool germesIconRasterDump(uint8_t, uint8_t *, int);
int main(int argc,char **argv){
    lv_init();
    auto *display=lv_display_create(800,480);
    auto *screen=lv_screen_active();
    for(uint8_t theme=0;theme<GermesStrings::kThemeCount;++theme){
        GermesConfig::instance().theme=theme;
        GermesTheme::styleScreen(screen);
        assert(GermesTheme::fontNormal()==&ui_font_matrix_16);
        assert(lv_obj_get_style_bg_color(screen,0).red==13);
        auto *button=lv_button_create(screen);
        GermesTheme::styleDangerButton(button);
        assert(lv_obj_get_style_border_width(button,0)==3);
        assert(lv_obj_get_style_radius(button,0)==0);
        assert(lv_obj_get_style_shadow_width(button,0)==0);
        lv_obj_add_state(button,LV_STATE_PRESSED);
        assert(lv_obj_get_style_border_width(button,0)==3);
        lv_obj_remove_state(button,LV_STATE_PRESSED);
        GermesTheme::styleAttentionButton(button);
        assert(lv_obj_get_style_border_width(button,0)==3);
        lv_obj_add_state(button,LV_STATE_PRESSED);
        assert(lv_obj_get_style_border_width(button,0)==3);
        lv_obj_delete(button);
        for(int size:{22,24,34}){
            for(uint8_t id=0;id<GermesIcon::Count;++id){
                std::vector<uint8_t> mask(size*size);
                assert(germesIconRasterDump(id,mask.data(),size));
                unsigned visible=0;
                for(auto alpha:mask)if(alpha>64)++visible;
                assert(visible>10 && visible<(unsigned)(size*size*3/4));
                auto *icon=GermesTheme::icon(screen,(GermesIcon::Id)id,size,GermesTheme::current().accent);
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
    lv_display_delete(display);
    lv_deinit();
}
