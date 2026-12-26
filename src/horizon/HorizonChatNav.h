#pragma once

#include "horizon/HorizonTheme.h"
#include <cstdio>
#include <cstring>
#include <string>

// Text in the two-pane chat picker shares a row with an icon and an
// optional unread count. LVGL dots require both a bounded width and height.
inline void horizonChatNavText(lv_obj_t *button, int32_t left, int32_t gap, const char *title,
                               const char *message, bool direct, bool selected, uint32_t unread)
{
    const auto &palette = HorizonTheme::current();
    const auto *small = HorizonTheme::fontSmall();
    const auto *heading = direct ? small : HorizonTheme::chatChannelFont();
    int32_t right = 2;
    if (unread) {
        char count[12];
        const int length = std::snprintf(count, sizeof(count), "%u", unsigned(unread));
        auto *badge = lv_label_create(button);
        lv_obj_set_style_text_font(badge, small, LV_PART_MAIN);
        lv_obj_set_style_text_letter_space(badge, 0, LV_PART_MAIN);
        lv_obj_set_style_bg_color(badge, gmColor(palette.danger), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_text_color(badge, gmColor(palette.dangerText), LV_PART_MAIN);
        lv_obj_set_style_radius(badge, 9, LV_PART_MAIN);
        lv_obj_set_style_pad_hor(badge, 5, LV_PART_MAIN);
        lv_label_set_text(badge, count);
        lv_obj_align(badge, LV_ALIGN_RIGHT_MID, -right, 0);
        right += lv_text_get_width(count, length, small, 0) + 10 + gap;
    }

    auto line = [&](const char *text, const lv_font_t *font, int32_t y) {
        auto *label = lv_label_create(button);
        lv_obj_set_style_text_font(label, font, LV_PART_MAIN);
        lv_obj_set_size(label, lv_pct(100), lv_font_get_line_height(font));
        lv_obj_set_style_pad_left(label, left, LV_PART_MAIN);
        lv_obj_set_style_pad_right(label, right, LV_PART_MAIN);
        lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
        lv_label_set_text(label, text);
        lv_obj_align(label, LV_ALIGN_LEFT_MID, 0, y);
        return label;
    };

    std::string flattened;
    if (message && std::strpbrk(message, "\n\r\t")) {
        flattened = message;
        for (char &ch : flattened)
            if (ch == '\n' || ch == '\r' || ch == '\t') ch = ' ';
        message = flattened.c_str();
    }
    const int32_t titleH = lv_font_get_line_height(heading);
    const int32_t previewH = message && *message ? lv_font_get_line_height(small) : 0;
    line(title, heading, -previewH / 2);
    if (previewH) {
        auto *label = line(message, small, (titleH + 1) / 2);
        lv_obj_set_style_text_color(label, gmColor(selected ? palette.accentText : palette.textDim), LV_PART_MAIN);
    }
}
