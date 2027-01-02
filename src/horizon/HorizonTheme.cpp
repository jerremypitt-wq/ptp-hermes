#include "horizon_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Горизонт» - палитры и стили.
#ifdef HORIZON_UI

#include "horizon/HorizonProfileRuntime.h"
#include <cstring>
#include "horizon/HorizonTheme.h"
#include "horizon/HorizonConfig.h"
#include <initializer_list>

namespace {
const HorizonPalette kPalettes[] = {
    // Жёлтый — единый моноширинный терминал.
    {.bg = 0x0D0D0D,
     .panel = 0x141414,
     .panel2 = 0x080808,
     .border = 0x808038,
     .accent = 0xFFFF00,
     .accentText = 0x080808,
     .text = 0xFFFF00,
     .textDim = 0xC6C67B,
     .incoming = 0x181818,
     .outgoing = 0x202020,
     .danger = 0xAD3434,
     .dangerText = 0xFFFFFF,
     .dangerFg = 0xFFAAAA,
     .ok = 0xFFFF00,
     .headerBg = 0x0D0D0D,
     .tileEnd = 0x141414},
    // Белый — единый моноширинный терминал.
    {.bg = 0x0D0D0D,
     .panel = 0x141414,
     .panel2 = 0x080808,
     .border = 0x808080,
     .accent = 0xFFFFFF,
     .accentText = 0x080808,
     .text = 0xFFFFFF,
     .textDim = 0xBDBDBD,
     .incoming = 0x181818,
     .outgoing = 0x202020,
     .danger = 0xAD3434,
     .dangerText = 0xFFFFFF,
     .dangerFg = 0xFFAAAA,
     .ok = 0xFFFFFF,
     .headerBg = 0x0D0D0D,
     .tileEnd = 0x141414},
    // Красный — единый моноширинный терминал.
    {.bg = 0x0D0D0D,
     .panel = 0x141414,
     .panel2 = 0x080808,
     .border = 0x944646,
     .accent = 0xFF5959,
     .accentText = 0x080808,
     .text = 0xFF5959,
     .textDim = 0xECA3A3,
     .incoming = 0x181818,
     .outgoing = 0x202020,
     .danger = 0xAD3434,
     .dangerText = 0xFFFFFF,
     .dangerFg = 0xFFAAAA,
     .ok = 0xFF5959,
     .headerBg = 0x0D0D0D,
     .tileEnd = 0x141414},
    // Голубой — единый моноширинный терминал.
    {.bg = 0x0D0D0D,
     .panel = 0x141414,
     .panel2 = 0x080808,
     .border = 0x347480,
     .accent = 0x00E5FF,
     .accentText = 0x080808,
     .text = 0x00E5FF,
     .textDim = 0x83BCC7,
     .incoming = 0x181818,
     .outgoing = 0x202020,
     .danger = 0xAD3434,
     .dangerText = 0xFFFFFF,
     .dangerFg = 0xFFAAAA,
     .ok = 0x00E5FF,
     .headerBg = 0x0D0D0D,
     .tileEnd = 0x141414},
    // Matrix — единый моноширинный терминал.
    {.bg = 0x0D0D0D,
     .panel = 0x141414,
     .panel2 = 0x080808,
     .border = 0x276937,
     .accent = 0x00FF41,
     .accentText = 0x080808,
     .text = 0x00FF41,
     .textDim = 0x76B986,
     .incoming = 0x181818,
     .outgoing = 0x202020,
     .danger = 0xAD3434,
     .dangerText = 0xFFFFFF,
     .dangerFg = 0xFFAAAA,
     .ok = 0x00FF41,
     .headerBg = 0x0D0D0D,
     .tileEnd = 0x141414},
};
const HorizonPalette kHermesPalettes[] = {
    {0x10151B, 0x1B242E, 0x111A23, 0x455463, 0xFFFF00, 0x080808, 0xE7EDF3, 0xAAB7C4, 0x202C37, 0x293B48, 0xAD3434, 0xFFFFFF, 0xFFAAAA, 0x86D99B, 0x151F29, 0x1B242E},
    {0x10151B, 0x1B242E, 0x111A23, 0x455463, 0xFFFFFF, 0x080808, 0xE7EDF3, 0xAAB7C4, 0x202C37, 0x293B48, 0xAD3434, 0xFFFFFF, 0xFFAAAA, 0x86D99B, 0x151F29, 0x1B242E},
    {0x10151B, 0x1B242E, 0x111A23, 0x455463, 0xFF5959, 0x080808, 0xE7EDF3, 0xAAB7C4, 0x202C37, 0x293B48, 0xAD3434, 0xFFFFFF, 0xFFAAAA, 0x86D99B, 0x151F29, 0x1B242E},
    {0x10151B, 0x1B242E, 0x111A23, 0x455463, 0x00E5FF, 0x080808, 0xE7EDF3, 0xAAB7C4, 0x202C37, 0x293B48, 0xAD3434, 0xFFFFFF, 0xFFAAAA, 0x86D99B, 0x151F29, 0x1B242E},
    {0x10151B, 0x1B242E, 0x111A23, 0x455463, 0x00FF41, 0x080808, 0xE7EDF3, 0xAAB7C4, 0x202C37, 0x293B48, 0xAD3434, 0xFFFFFF, 0xFFAAAA, 0x86D99B, 0x151F29, 0x1B242E},
};
} // namespace

const HorizonPalette &HorizonTheme::palette(uint8_t id)
{
    if (id >= 10) id = MATRIX;
    return id < 5 ? kPalettes[id] : kHermesPalettes[id - 5];
}

bool HorizonTheme::isMatrix(void)
{
    return currentAppearance() < 5;
}

uint8_t HorizonTheme::currentAppearance() { return HorizonConfig::instance().theme; }

const lv_font_t *HorizonTheme::fontFor(uint8_t appearance, unsigned size)
{
    if (appearance >= 5) {
#if HORIZON_PANEL_RGB
        switch (size) {
        case 20: return &ui_font_gm_20;
        case 26: return &ui_font_gm_26;
        case 32: return &ui_font_gm_32;
        default: return &ui_font_gm_16;
        }
#else
        switch (size) {
        case 12: return &ui_font_montserrat_12;
        case 14: return &ui_font_montserrat_14;
        case 20: return &ui_font_montserrat_20;
        default: return &ui_font_montserrat_16;
        }
#endif
    }
    switch (size) {
    case 12: return &ui_font_matrix_12;
    case 14: return &ui_font_matrix_14;
    case 20: return &ui_font_matrix_20;
    case 26: return &ui_font_matrix_26;
    case 32: return &ui_font_matrix_32;
    default: return &ui_font_matrix_16;
    }
}

const HorizonPalette &HorizonTheme::current(void)
{
    const auto *profile = HorizonProfileRuntime::active();
    if (profile && profile->hasPalette) {
        static HorizonPalette installed;
        static_assert(sizeof(installed) == sizeof(profile->palette), "HZDP palette layout mismatch");
        const uint8_t index = HorizonConfig::instance().profileTheme;
        const auto *colors = profile->themeCount
            ? profile->themes[index < profile->themeCount ? index : 0].palette : profile->palette;
        std::memcpy(&installed, colors, sizeof(installed));
        return installed;
    }
    return palette(HorizonConfig::instance().theme);
}

void HorizonTheme::recolorTree(lv_obj_t *root, uint8_t previousTheme)
{
    recolorTree(root, palette(previousTheme), previousTheme);
}

void HorizonTheme::recolorTree(lv_obj_t *root, const HorizonPalette &old, uint8_t previousTheme)
{
    // Геометрия общая; цвета и локальные шрифты меняются без удаления
    // экрана, dropdown, прокрутки и фокуса.
    const HorizonPalette &next = current();
    const uint32_t from[] = {old.bg, old.panel, old.panel2, old.border, old.accent,
        old.accentText, old.text, old.textDim, old.incoming, old.outgoing,
        old.danger, old.dangerText, old.dangerFg, old.ok, old.headerBg, old.tileEnd};
    const uint32_t to[] = {next.bg, next.panel, next.panel2, next.border, next.accent,
        next.accentText, next.text, next.textDim, next.incoming, next.outgoing,
        next.danger, next.dangerText, next.dangerFg, next.ok, next.headerBg, next.tileEnd};
    const lv_style_prop_t props[] = {LV_STYLE_BG_COLOR, LV_STYLE_TEXT_COLOR,
        LV_STYLE_BORDER_COLOR, LV_STYLE_IMAGE_RECOLOR};
    const lv_part_t parts[] = {LV_PART_MAIN, LV_PART_ITEMS, LV_PART_INDICATOR,
        LV_PART_KNOB, LV_PART_CURSOR, LV_PART_SELECTED, LV_PART_TEXTAREA_PLACEHOLDER};
    for (lv_part_t part : parts) {
        for (lv_style_prop_t prop : props) {
            // Only replace explicit styles. Inherited/default styles must stay
            // inherited; copying computed values would freeze pressed states.
            const lv_state_t states[] = {LV_STATE_DEFAULT, LV_STATE_PRESSED, LV_STATE_CHECKED};
            for (lv_state_t state : states) {
                const lv_style_selector_t selector = (lv_style_selector_t)part | state;
                lv_style_value_t value;
                if (lv_obj_get_local_style_prop(root, prop, &value, selector) != LV_STYLE_RES_FOUND)
                    continue;
                // White error text stays white even when leaving White theme.
                if (prop == LV_STYLE_TEXT_COLOR && lv_color_eq(value.color, gmColor(old.dangerText)) &&
                    lv_color_eq(lv_obj_get_style_bg_color(root, part), gmColor(old.danger)))
                    continue;
                if (prop == LV_STYLE_TEXT_COLOR) {
                    const uint32_t textFrom[] = {old.accentText, old.text, old.textDim, old.dangerFg, old.accent, old.ok};
                    const uint32_t textTo[] = {next.accentText, next.text, next.textDim, next.dangerFg, next.accent, next.ok};
                    for (unsigned i=0; i<6; ++i) {
                        if (lv_color_eq(value.color, gmColor(textFrom[i]))) {
                            value.color=gmColor(textTo[i]);
                            lv_obj_set_local_style_prop(root, prop, value, selector);
                            break;
                        }
                    }
                    continue;
                }
                for (unsigned i = 0; i < sizeof(from)/sizeof(from[0]); ++i) {
                    if (lv_color_eq(value.color, gmColor(from[i]))) {
                        value.color = gmColor(to[i]);
                        lv_obj_set_local_style_prop(root, prop, value, selector);
                        break;
                    }
                }
            }
        }
    }
    if ((previousTheme < 5) != isMatrix()) {
        for (lv_part_t part : parts) {
            lv_style_value_t value;
            if (lv_obj_get_local_style_prop(root, LV_STYLE_TEXT_FONT, &value, part) == LV_STYLE_RES_FOUND) {
                if (value.ptr == (previousTheme < 5 ? &ui_font_matrix_bold_20 : &ui_font_gm_bold_20)) {
                    lv_obj_set_style_text_font(root, chatChannelFont(), part);
                    continue;
                }
                #if HORIZON_PANEL_RGB
                for (unsigned size : {16u, 20u, 26u, 32u}) {
#else
                for (unsigned size : {12u, 14u, 16u, 20u}) {
#endif
                    if (value.ptr == fontFor(previousTheme, size)) {
                        lv_obj_set_style_text_font(root, fontFor(currentAppearance(), size), part);
                        break;
                    }
                }
            }
        }
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(root); ++i)
        recolorTree(lv_obj_get_child(root, i), old, previousTheme);
}

void HorizonTheme::styleScreen(lv_obj_t *obj)
{
    const HorizonPalette &p = current();
    lv_obj_set_style_bg_color(obj, gmColor(p.bg), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_text_color(obj, gmColor(p.text), LV_PART_MAIN);
    lv_obj_set_style_text_font(obj, fontNormal(), LV_PART_MAIN);
    lv_obj_set_style_pad_all(obj, 0, LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(obj, 0, LV_PART_MAIN);
}

void HorizonTheme::stylePanel(lv_obj_t *obj)
{
    const HorizonPalette &p = current();
    lv_obj_set_style_bg_color(obj, gmColor(p.panel), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(obj, gmColor(p.border), LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(obj, 0, LV_PART_MAIN);
    lv_obj_set_style_text_color(obj, gmColor(p.text), LV_PART_MAIN);
    lv_obj_set_style_text_font(obj, fontNormal(), LV_PART_MAIN);
}

void HorizonTheme::styleField(lv_obj_t *obj)
{
    const HorizonPalette &p = current();
    lv_obj_set_style_bg_color(obj, gmColor(p.panel2), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(obj, gmColor(p.border), LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(obj, 0, LV_PART_MAIN);
    // Однострочные поля и кнопки списков: скроллбару тут не место.
    lv_obj_set_scrollbar_mode(obj, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_text_color(obj, gmColor(p.text), LV_PART_MAIN);
    lv_obj_set_style_text_font(obj, fontNormal(), LV_PART_MAIN);
    // курсор/выделение textarea
    lv_obj_set_style_bg_color(obj, gmColor(p.accent), LV_PART_CURSOR);
    lv_obj_set_style_bg_color(obj, gmColor(p.accent), LV_PART_SELECTED);
    lv_obj_set_style_text_color(obj, gmColor(p.accentText), LV_PART_SELECTED);
}

const lv_font_t *HorizonTheme::chatChannelFont(void)
{
    return isMatrix() ? &ui_font_matrix_bold_20 : &ui_font_gm_bold_20;
}

void HorizonTheme::styleChatInput(lv_obj_t *obj, int32_t height)
{
    styleField(obj);
    lv_textarea_set_one_line(obj, true);
    lv_obj_set_height(obj, height);
    lv_obj_set_scroll_dir(obj, LV_DIR_HOR);

    // LVGL paints the placeholder from the textarea and text from a child label.
    // Use the same font and origin for both, with one full line inside the border.
    const auto *font = fontNormal();
    auto *label = lv_textarea_get_label(obj);
    lv_obj_set_style_text_font(label, font, LV_PART_MAIN);
    lv_obj_set_style_text_font(obj, font, LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_text_line_space(label, 0, LV_PART_MAIN);
    lv_obj_set_style_text_line_space(obj, 0, LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_pad_ver(label, 0, LV_PART_MAIN);
    const unsigned size = HORIZON_PANEL_RGB ? 16 : 14;
    const int32_t matrixHeight = lv_font_get_line_height(fontFor(0, size));
    const int32_t hermesHeight = lv_font_get_line_height(fontFor(5, size));
    const int32_t maxLineHeight = matrixHeight > hermesHeight ? matrixHeight : hermesHeight;
    const int32_t room = height - maxLineHeight - 2 * lv_obj_get_style_border_width(obj, LV_PART_MAIN);
    const int32_t padding = room > 0 ? room : 0;
    lv_obj_set_style_pad_top(obj, padding / 2, LV_PART_MAIN);
    lv_obj_set_style_pad_bottom(obj, padding - padding / 2, LV_PART_MAIN);
}

void HorizonTheme::styleButton(lv_obj_t *obj, bool accent)
{
    const HorizonPalette &p = current();
    if (accent) {
        lv_obj_set_style_bg_color(obj, gmColor(p.accent), LV_PART_MAIN);
        lv_obj_set_style_text_color(obj, gmColor(p.accentText), LV_PART_MAIN);
        lv_obj_set_style_border_width(obj, 0, LV_PART_MAIN);
    } else {
        lv_obj_set_style_bg_color(obj, gmColor(p.panel), LV_PART_MAIN);
        lv_obj_set_style_text_color(obj, gmColor(p.text), LV_PART_MAIN);
        lv_obj_set_style_border_color(obj, gmColor(p.border), LV_PART_MAIN);
        lv_obj_set_style_border_width(obj, 1, LV_PART_MAIN);
    }
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(obj, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(obj, 0, LV_PART_MAIN);
    lv_obj_set_style_text_font(obj, fontNormal(), LV_PART_MAIN);
    // нажатое состояние - инверсия
    lv_style_selector_t pressed = (lv_style_selector_t)LV_PART_MAIN | LV_STATE_PRESSED; // GCC14: enum|enum разных типов
    lv_obj_set_style_bg_color(obj, gmColor(accent ? p.panel : p.accent), pressed);
    lv_obj_set_style_text_color(obj, gmColor(accent ? p.accent : p.accentText), pressed);
    lv_obj_set_style_border_color(obj, gmColor(p.accent), pressed);
    lv_obj_set_style_border_width(obj, accent ? 2 : 1, pressed);
}

void HorizonTheme::styleAttentionButton(lv_obj_t *obj)
{
    styleButton(obj, false);
    lv_obj_set_style_border_color(obj, gmColor(current().accent), LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, 3, LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, 3, (lv_style_selector_t)LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_border_side(obj, LV_BORDER_SIDE_FULL, LV_PART_MAIN);
}

void HorizonTheme::styleDangerButton(lv_obj_t *obj)
{
    const HorizonPalette &p = current();
    // Не полагаться только на цвет: толстая рамка различима и в красной теме.
    lv_obj_set_style_bg_color(obj, gmColor(p.panel), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_text_color(obj, gmColor(p.dangerFg), LV_PART_MAIN);
    lv_obj_set_style_border_color(obj, gmColor(p.dangerFg), LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, 3, LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, 3, (lv_style_selector_t)LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_border_side(obj, LV_BORDER_SIDE_FULL, LV_PART_MAIN);
    lv_obj_set_style_radius(obj, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(obj, 0, LV_PART_MAIN);
    lv_obj_set_style_text_font(obj, fontNormal(), LV_PART_MAIN);
    const lv_style_selector_t pressed = (lv_style_selector_t)LV_PART_MAIN | LV_STATE_PRESSED;
    lv_obj_set_style_bg_color(obj, gmColor(p.danger), pressed);
    lv_obj_set_style_text_color(obj, gmColor(p.dangerText), pressed);
}

void HorizonTheme::styleTile(lv_obj_t *obj)
{
    const HorizonPalette &p = current();
    // Плитки однотонные, без градиента.
    lv_obj_set_style_bg_color(obj, gmColor(p.panel), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    // акцентная верхняя кромка «под прибор»
    lv_obj_set_style_border_color(obj, gmColor(p.border), LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, 1, LV_PART_MAIN);
    lv_obj_set_style_border_side(obj, (lv_border_side_t)(LV_BORDER_SIDE_FULL & ~LV_BORDER_SIDE_TOP), LV_PART_MAIN);
    lv_obj_set_style_radius(obj, 0, LV_PART_MAIN);
    lv_obj_set_style_text_color(obj, gmColor(p.text), LV_PART_MAIN);
    lv_obj_set_style_shadow_width(obj, 0, LV_PART_MAIN);
}

void HorizonTheme::styleHeader(lv_obj_t *obj)
{
    const HorizonPalette &p = current();
    lv_obj_set_style_bg_color(obj, gmColor(p.headerBg), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(obj, gmColor(p.accent), LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, 2, LV_PART_MAIN);
    lv_obj_set_style_border_side(obj, LV_BORDER_SIDE_BOTTOM, LV_PART_MAIN);
    lv_obj_set_style_radius(obj, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(obj, 4, LV_PART_MAIN);
    lv_obj_set_style_text_color(obj, gmColor(p.text), LV_PART_MAIN);
    lv_obj_set_style_text_font(obj, fontNormal(), LV_PART_MAIN);
}

void HorizonTheme::styleLabel(lv_obj_t *obj, bool dim)
{
    const HorizonPalette &p = current();
    lv_obj_set_style_text_color(obj, gmColor(dim ? p.textDim : p.text), LV_PART_MAIN);
    lv_obj_set_style_text_font(obj, fontNormal(), LV_PART_MAIN);
}

void HorizonTheme::styleList(lv_obj_t *obj)
{
    const HorizonPalette &p = current();
    lv_obj_set_style_bg_color(obj, gmColor(p.bg), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(obj, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(obj, 2, LV_PART_MAIN);
    lv_obj_set_style_text_color(obj, gmColor(p.text), LV_PART_MAIN);
    lv_obj_set_style_text_font(obj, fontNormal(), LV_PART_MAIN);
}

void HorizonTheme::styleKeyboard(lv_obj_t *obj)
{
    const HorizonPalette &p = current();
    lv_obj_set_style_bg_color(obj, gmColor(p.headerBg), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(obj, gmColor(p.accent), LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, 2, LV_PART_MAIN);
    lv_obj_set_style_border_side(obj, LV_BORDER_SIDE_TOP, LV_PART_MAIN);
    lv_obj_set_style_radius(obj, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(obj, 3, LV_PART_MAIN);
    lv_obj_set_style_pad_row(obj, 3, LV_PART_MAIN);
    lv_obj_set_style_pad_column(obj, 3, LV_PART_MAIN);
    // кнопки матрицы
    lv_obj_set_style_bg_color(obj, gmColor(p.panel), LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_border_color(obj, gmColor(p.border), LV_PART_ITEMS);
    lv_obj_set_style_border_width(obj, 1, LV_PART_ITEMS);
    lv_obj_set_style_radius(obj, 0, LV_PART_ITEMS);
    lv_obj_set_style_text_color(obj, gmColor(p.text), LV_PART_ITEMS);
    lv_obj_set_style_text_font(obj, fontNormal(), LV_PART_ITEMS);
}

#endif // HORIZON_UI
