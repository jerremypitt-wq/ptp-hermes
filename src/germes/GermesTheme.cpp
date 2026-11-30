#include "germes_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Гермес» - палитры и стили.
#ifdef GERMES_UI

#include "germes/GermesTheme.h"
#include "germes/GermesConfig.h"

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
} // namespace

const GermesPalette &GermesTheme::palette(uint8_t id)
{
    if (id >= (uint8_t)(sizeof(kPalettes) / sizeof(kPalettes[0])))
        id = MATRIX;
    return kPalettes[id];
}

bool GermesTheme::isMatrix(void)
{
    return GermesConfig::instance().theme == MATRIX;
}

const GermesPalette &GermesTheme::current(void)
{
    return palette(GermesConfig::instance().theme);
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
