#include "germes_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Гермес» - палитры и стили.
#ifdef GERMES_UI

#include "germes/GermesTheme.h"
#include "germes/GermesConfig.h"
#include "germes/HzDossierProfileRuntime.h"
#include <initializer_list>

namespace {
const GermesPalette kPalettes[] = {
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
const GermesPalette kHermesPalettes[] = {
    {0x10151B, 0x1B242E, 0x111A23, 0x455463, 0xFFFF00, 0x080808, 0xE7EDF3, 0xAAB7C4, 0x202C37, 0x293B48, 0xAD3434, 0xFFFFFF, 0xFFAAAA, 0x86D99B, 0x151F29, 0x1B242E},
    {0x10151B, 0x1B242E, 0x111A23, 0x455463, 0xFFFFFF, 0x080808, 0xE7EDF3, 0xAAB7C4, 0x202C37, 0x293B48, 0xAD3434, 0xFFFFFF, 0xFFAAAA, 0x86D99B, 0x151F29, 0x1B242E},
    {0x10151B, 0x1B242E, 0x111A23, 0x455463, 0xFF5959, 0x080808, 0xE7EDF3, 0xAAB7C4, 0x202C37, 0x293B48, 0xAD3434, 0xFFFFFF, 0xFFAAAA, 0x86D99B, 0x151F29, 0x1B242E},
    {0x10151B, 0x1B242E, 0x111A23, 0x455463, 0x00E5FF, 0x080808, 0xE7EDF3, 0xAAB7C4, 0x202C37, 0x293B48, 0xAD3434, 0xFFFFFF, 0xFFAAAA, 0x86D99B, 0x151F29, 0x1B242E},
    {0x10151B, 0x1B242E, 0x111A23, 0x455463, 0x00FF41, 0x080808, 0xE7EDF3, 0xAAB7C4, 0x202C37, 0x293B48, 0xAD3434, 0xFFFFFF, 0xFFAAAA, 0x86D99B, 0x151F29, 0x1B242E},
};
} // namespace

const GermesPalette &GermesTheme::palette(uint8_t id)
{
    if (id >= 10) id = MATRIX;
    return id < 5 ? kPalettes[id] : kHermesPalettes[id - 5];
}

bool GermesTheme::isMatrix(void)
{
    return currentAppearance() < 5;
}

uint8_t GermesTheme::currentAppearance() { return GermesConfig::instance().theme; }

const lv_font_t *GermesTheme::fontFor(uint8_t appearance, unsigned size)
{
    if (appearance >= 5) {
#if GERMES_PANEL_RGB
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

const GermesPalette &GermesTheme::current(void)
{
    const GermesPalette &base = palette(GermesConfig::instance().theme);
    const uint32_t *custom = HzDossierProfileRuntime::paletteOverride();
    if (!custom) return base;
    static GermesPalette runtimePalette;
    runtimePalette = base;
    runtimePalette.bg = custom[0];
    runtimePalette.panel = custom[1];
    runtimePalette.panel2 = custom[2];
    runtimePalette.border = custom[3];
    runtimePalette.accent = custom[4];
    runtimePalette.accentText = custom[5];
    runtimePalette.text = custom[6];
    runtimePalette.textDim = custom[7];
    runtimePalette.incoming = custom[8];
    runtimePalette.outgoing = custom[9];
    runtimePalette.danger = custom[10];
    runtimePalette.dangerText = custom[11];
    runtimePalette.dangerFg = custom[12];
    runtimePalette.ok = custom[13];
    runtimePalette.headerBg = custom[14];
    runtimePalette.tileEnd = custom[15];
    return runtimePalette;
}

void GermesTheme::recolorTree(lv_obj_t *root, uint8_t previousTheme)
{
    // Геометрия общая; цвета и локальные шрифты меняются без удаления
    // экрана, dropdown, прокрутки и фокуса.
    const GermesPalette &old = palette(previousTheme), &next = current();
    const uint32_t from[] = {old.bg, old.panel, old.panel2, old.border, old.accent,
        old.accentText, old.text, old.textDim, old.incoming, old.outgoing,
        old.danger, old.dangerText, old.dangerFg, old.ok, old.headerBg, old.tileEnd};
    const uint32_t to[] = {next.bg, next.panel, next.panel2, next.border, next.accent,
        next.accentText, next.text, next.textDim, next.incoming, next.outgoing,
        next.danger, next.dangerText, next.dangerFg, next.ok, next.headerBg, next.tileEnd};
    const lv_style_prop_t props[] = {LV_STYLE_BG_COLOR, LV_STYLE_TEXT_COLOR,
        LV_STYLE_BORDER_COLOR, LV_STYLE_IMAGE_RECOLOR};
    const lv_part_t parts[] = {LV_PART_MAIN, LV_PART_ITEMS, LV_PART_INDICATOR,
        LV_PART_KNOB, LV_PART_CURSOR, LV_PART_SELECTED};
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
                #if GERMES_PANEL_RGB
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
        recolorTree(lv_obj_get_child(root, i), previousTheme);
}

void GermesTheme::styleScreen(lv_obj_t *obj)
{
    const GermesPalette &p = current();
    lv_obj_set_style_bg_color(obj, gmColor(p.bg), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_text_color(obj, gmColor(p.text), LV_PART_MAIN);
    lv_obj_set_style_text_font(obj, fontNormal(), LV_PART_MAIN);
    lv_obj_set_style_pad_all(obj, 0, LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(obj, 0, LV_PART_MAIN);
}

void GermesTheme::stylePanel(lv_obj_t *obj)
{
    const GermesPalette &p = current();
    lv_obj_set_style_bg_color(obj, gmColor(p.panel), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(obj, gmColor(p.border), LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(obj, 0, LV_PART_MAIN);
    lv_obj_set_style_text_color(obj, gmColor(p.text), LV_PART_MAIN);
    lv_obj_set_style_text_font(obj, fontNormal(), LV_PART_MAIN);
}

void GermesTheme::styleField(lv_obj_t *obj)
{
    const GermesPalette &p = current();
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

void GermesTheme::styleButton(lv_obj_t *obj, bool accent)
{
    const GermesPalette &p = current();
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

void GermesTheme::styleAttentionButton(lv_obj_t *obj)
{
    styleButton(obj, false);
    lv_obj_set_style_border_color(obj, gmColor(current().accent), LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, 3, LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, 3, (lv_style_selector_t)LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_border_side(obj, LV_BORDER_SIDE_FULL, LV_PART_MAIN);
}

void GermesTheme::styleDangerButton(lv_obj_t *obj)
{
    const GermesPalette &p = current();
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

void GermesTheme::styleTile(lv_obj_t *obj)
{
    const GermesPalette &p = current();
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

void GermesTheme::styleHeader(lv_obj_t *obj)
{
    const GermesPalette &p = current();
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

void GermesTheme::styleLabel(lv_obj_t *obj, bool dim)
{
    const GermesPalette &p = current();
    lv_obj_set_style_text_color(obj, gmColor(dim ? p.textDim : p.text), LV_PART_MAIN);
    lv_obj_set_style_text_font(obj, fontNormal(), LV_PART_MAIN);
}

void GermesTheme::styleList(lv_obj_t *obj)
{
    const GermesPalette &p = current();
    lv_obj_set_style_bg_color(obj, gmColor(p.bg), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(obj, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(obj, 2, LV_PART_MAIN);
    lv_obj_set_style_text_color(obj, gmColor(p.text), LV_PART_MAIN);
    lv_obj_set_style_text_font(obj, fontNormal(), LV_PART_MAIN);
}

void GermesTheme::styleKeyboard(lv_obj_t *obj)
{
    const GermesPalette &p = current();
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

#endif // GERMES_UI
