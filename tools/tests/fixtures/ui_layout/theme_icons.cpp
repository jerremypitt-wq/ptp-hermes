// Real production palettes, button styles, font selection and icon rasterizer.
#include "germes/GermesTheme.h"
#include "germes/GermesConfig.h"
#include "germes/HzDossierProfileRuntime.h"
#include <cassert>
#include <cstdio>
#include <vector>
GermesConfig &GermesConfig::instance(){static GermesConfig c;return c;}
bool germesIconRasterDump(uint8_t, uint8_t *, int);
namespace {
bool useProfilePalette = false;
const uint32_t profilePalette[16] = {
  0x010203,0x111213,0x212223,0x313233,0x414243,0x515253,
  0x616263,0x717273,0x818283,0x919293,0xA1A2A3,0xB1B2B3,
  0xC1C2C3,0xD1D2D3,0xE1E2E3,0xF1F2F3
};
}
const uint32_t *HzDossierProfileRuntime::paletteOverride() {
  return useProfilePalette ? profilePalette : nullptr;
}
int main(int argc,char **argv){
    lv_init();
    auto *display=lv_display_create(800,480);
    auto *screen=lv_screen_active();
    for(uint8_t theme=0;theme<10;++theme){
        GermesConfig::instance().theme=theme;
        GermesTheme::styleScreen(screen);
        assert(GermesTheme::fontNormal()==(theme<5 ? &ui_font_matrix_16 : &ui_font_gm_16));
        assert(lv_obj_get_style_bg_color(screen,0).red==(theme<5 ? 13 : 16));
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
    // Every palette pair is applied without replacing objects or geometry.
    for(uint8_t old=0;old<10;++old)for(uint8_t next=0;next<10;++next){
        GermesConfig::instance().theme=old;
        auto *button=lv_button_create(screen);
        GermesTheme::styleButton(button,true);
        lv_obj_set_size(button,300,42);lv_obj_set_pos(button,40,80);
        auto *label=lv_label_create(button);lv_label_set_text(label,"theme");
        GermesConfig::instance().theme=next;
        GermesTheme::recolorTree(button,old);
        lv_obj_update_layout(screen);
        assert(lv_obj_get_style_text_font(button,0)==GermesTheme::fontNormal());
        assert(lv_color_eq(lv_obj_get_style_text_color(button,0),gmColor(GermesTheme::current().accentText)));
        assert(lv_obj_is_valid(label) && lv_obj_get_width(button)==300);
        assert(lv_color_eq(lv_obj_get_style_bg_color(button,0),gmColor(GermesTheme::current().accent)));
        lv_obj_delete(button);
    }
    useProfilePalette = true;
    GermesConfig::instance().theme = 6;
    const auto &profile = GermesTheme::current();
    assert(profile.bg == profilePalette[0] && profile.accent == profilePalette[4]);
    assert(profile.tileEnd == profilePalette[15]);
    assert(GermesTheme::fontNormal() == &ui_font_gm_16);
    useProfilePalette = false;
    lv_display_delete(display);
    lv_deinit();
}
