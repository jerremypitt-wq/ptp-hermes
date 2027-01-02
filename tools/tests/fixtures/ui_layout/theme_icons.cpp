// Real production palettes, button styles, font selection and icon rasterizer.
#include "horizon/HorizonTheme.h"
#include "horizon/HorizonChatNav.h"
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

static void checkChatNav(lv_obj_t *screen)
{
    for (bool direct : {false, true}) {
        for (unsigned unread : {0u, 5u, 123u}) {
            const std::string longText = direct ? "ШШШШШШШШШШШШШШШШШШШШШШШШШШШШШШШШ"
                                                : "Широкая строка без переноса и длинный остаток сообщения";
            auto *row = lv_button_create(screen);
            HorizonTheme::styleButton(row, direct);
            lv_obj_set_size(row, 228, 51);
            lv_obj_set_style_pad_hor(row, 3, LV_PART_MAIN);
            lv_obj_set_style_pad_ver(row, 0, LV_PART_MAIN);
            horizonChatNavText(row, 51, 6, "Длинное название канала", longText.c_str(), direct, direct, unread);
            lv_obj_update_layout(row);
            auto *title = lv_obj_get_child(row, -2);
            auto *preview = lv_obj_get_child(row, -1);
            const std::string shown = lv_label_get_text(preview);
            const auto *font = HorizonTheme::fontSmall();
            assert(shown.size() < longText.size() && shown.size() > 3 && shown.substr(shown.size() - 3) == "...");
            assert(longText.compare(0, shown.size() - 3, shown, 0, shown.size() - 3) == 0);
            assert(lv_obj_get_height(preview) == lv_font_get_line_height(font));
            assert(lv_text_get_width(shown.c_str(), shown.size(), font, 0) <= lv_obj_get_content_width(preview));
            lv_area_t a{}, b{}, bounds{};
            lv_obj_get_coords(title, &a);
            lv_obj_get_coords(preview, &b);
            lv_obj_get_coords(row, &bounds);
            assert(a.y1 >= bounds.y1 && a.y2 < b.y1 && b.y2 <= bounds.y2);
            if (unread) {
                lv_area_t badge{}, content{};
                lv_obj_get_coords(lv_obj_get_child(row, 0), &badge);
                lv_obj_get_content_coords(preview, &content);
                assert(content.x2 < badge.x1);
            }
            lv_obj_delete(row);
        }
    }
    auto *row = lv_button_create(screen);
    lv_obj_set_size(row, 228, 51);
    horizonChatNavText(row, 51, 6, "Тест", "Ёж\nна\tсвязи", false, false, 0);
    lv_obj_update_layout(row);
    assert(std::string(lv_label_get_text(lv_obj_get_child(row, -1))) == "Ёж на связи");
    lv_obj_delete(row);
}

static void checkChatInput(lv_obj_t *screen, int width)
{
    auto *input = lv_textarea_create(screen);
    HorizonTheme::styleChatInput(input, 38);
    lv_obj_set_width(input, width);
    lv_textarea_set_placeholder_text(input, "Сообщение...");
    lv_obj_add_state(input, LV_STATE_FOCUSED);
    auto *label = lv_textarea_get_label(input);
    lv_obj_update_layout(screen);
    lv_area_t field{}, before{};
    lv_obj_get_coords(input, &field);
    lv_obj_get_coords(label, &before);
    const auto *font = HorizonTheme::fontNormal();
    assert(lv_obj_get_style_text_font(label, LV_PART_MAIN) == font);
    assert(lv_obj_get_style_text_font(input, LV_PART_TEXTAREA_PLACEHOLDER) == font);
    assert(before.y1 == field.y1 + lv_obj_get_style_border_width(input, LV_PART_MAIN) +
                       lv_obj_get_style_pad_top(input, LV_PART_MAIN));
    for (unsigned repeat = 0; repeat < 20; ++repeat) {
        for (const char *symbol : {"Ё", "g", "Ж", "9", "y", " "}) {
            lv_textarea_add_text(input, symbol);
            lv_obj_update_layout(screen);
            lv_tick_inc(20);
            lv_anim_refr_now();
            lv_area_t after{};
            lv_obj_get_coords(label, &after);
            assert(after.y1 == before.y1 && lv_obj_get_scroll_y(input) == 0);
        }
    }
    lv_textarea_delete_char(input);
    lv_textarea_set_text(input, "");
    lv_obj_update_layout(screen);
    lv_area_t after{};
    lv_obj_get_coords(label, &after);
    assert(after.y1 == before.y1 && lv_obj_get_scroll_y(input) == 0);
    lv_obj_delete(input);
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
        const auto *title = HorizonTheme::chatChannelFont();
        assert(title == (theme < 5 ? &ui_font_matrix_bold_20 : &ui_font_gm_bold_20));
        for (uint32_t character : {0x401u, 0x416u, 0x451u, 0x41u, 0x39u}) {
            lv_font_glyph_dsc_t glyph{};
            assert(lv_font_get_glyph_dsc(title, &glyph, character, 0) && !glyph.is_placeholder);
        }
        checkChatNav(screen);
        for (int width : {192, 336, 462})
            checkChatInput(screen, width);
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
        for(int size:{22,24,28,34}){
            for(uint8_t id=0;id<HorizonIcon::Count;++id){
                std::vector<uint8_t> mask(size*size);
                assert(horizonIconRasterDump(id,mask.data(),size));
                unsigned visible=0;
                for(auto alpha:mask)if(alpha>64)++visible;
                assert(visible>10 && visible<(unsigned)(size*size*3/4));
                if (id == HorizonIcon::Home) {
                    // Roof peak, left wall, lintel and open door.
                    auto at = [&](int x, int y) { return mask[(size*y/100)*size + size*x/100]; };
                    assert(at(50, 11) > 64 && at(20, 65) > 64 && at(50, 58) > 64);
                    assert(at(50, 80) == 0 && at(50, 34) == 0);
                }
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
    for (int pixels : {22, 34}) {
        for (auto id : {HorizonIcon::GeneralChat, HorizonIcon::SquadChat, HorizonIcon::Announce,
                        HorizonIcon::Contacts, HorizonIcon::Chats, HorizonIcon::Dossier,
                        HorizonIcon::Settings, HorizonIcon::Maps, HorizonIcon::Wallet}) {
            std::vector<std::vector<uint8_t>> samples;
            for (uint8_t style = 1; style <= 3; ++style) {
                auto *icon = HorizonTheme::icon(screen, id, pixels, HorizonTheme::current().accent, style);
                const auto *mask = lv_canvas_get_draw_buf(icon)->data;
                samples.emplace_back(mask, mask + pixels * pixels);
                unsigned visible = 0;
                for (auto alpha : samples.back()) if (alpha >= 128) ++visible;
                assert(visible >= unsigned(pixels * pixels / 16) && visible < unsigned(pixels * pixels * 3 / 4));
                lv_obj_delete(icon);
            }
            assert(samples[0] != samples[1] && samples[0] != samples[2] && samples[1] != samples[2]);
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
