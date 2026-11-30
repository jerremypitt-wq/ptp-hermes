#include "germes_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Гермес» - палитры и стили.
#ifdef GERMES_UI

#include "germes/GermesTheme.h"
#include "germes/GermesConfig.h"

namespace {
const GermesPalette kPalettes[] = {
    // Песок — приборная панель
    {.bg = 0x0D100F,
     .panel = 0x191F1B,
     .panel2 = 0x121713,
     .border = 0x65755E,
     .accent = 0xF1C568,
     .accentText = 0x11150E,
     .text = 0xF4EFDC,
     .textDim = 0xC5C6AE,
     .incoming = 0x253127,
     .outgoing = 0x383421,
     .danger = 0xAD3434,
     .dangerText = 0xFFFFFF,
     .dangerFg = 0xFFAA9E,
     .ok = 0xB4D68A,
     .headerBg = 0x20291F,
     .tileEnd = 0x222C23},
    // Графит — холодный графит
    {.bg = 0x0B121B,
     .panel = 0x152330,
     .panel2 = 0x101C28,
     .border = 0x597A91,
     .accent = 0x88CBEA,
     .accentText = 0x08141D,
     .text = 0xE5F2FA,
     .textDim = 0xB0C7D7,
     .incoming = 0x1B3041,
     .outgoing = 0x243E54,
     .danger = 0xAD3434,
     .dangerText = 0xFFFFFF,
     .dangerFg = 0xFFAA9E,
     .ok = 0x91D5BE,
     .headerBg = 0x182B3B,
     .tileEnd = 0x1B3041},
    // Красный — без светлых поверхностей
    {.bg = 0x160C0D,
     .panel = 0x291719,
     .panel2 = 0x201113,
     .border = 0x95636A,
     .accent = 0xF3A2A5,
     .accentText = 0x210D10,
     .text = 0xF9DEDA,
     .textDim = 0xD7B0AD,
     .incoming = 0x361F22,
     .outgoing = 0x49272B,
     .danger = 0xAD3434,
     .dangerText = 0xFFFFFF,
     .dangerFg = 0xFFAA9E,
     .ok = 0xD4CB9D,
     .headerBg = 0x321B1F,
     .tileEnd = 0x361F22},
    // Олива — олива и песок
    {.bg = 0x10160F,
     .panel = 0x202A1B,
     .panel2 = 0x182115,
     .border = 0x738262,
     .accent = 0xC9D994,
     .accentText = 0x151C0E,
     .text = 0xEBF0D8,
     .textDim = 0xBAC6A5,
     .incoming = 0x2B3825,
     .outgoing = 0x39482D,
     .danger = 0xAD3434,
     .dangerText = 0xFFFFFF,
     .dangerFg = 0xFFAA9E,
     .ok = 0xBEDD99,
     .headerBg = 0x293622,
     .tileEnd = 0x2B3825},
    // Matrix — моноширинный терминал, без градиентов и теней.
    {.bg = 0x0D0D0D,
     .panel = 0x111A13,
     .panel2 = 0x080C09,
     .border = 0x276937,
     .accent = 0x00FF41,
     .accentText = 0x080C09,
     .text = 0x00FF41,
     .textDim = 0x76B986,
     .incoming = 0x102417,
     .outgoing = 0x12331C,
     .danger = 0xAD3434,
     .dangerText = 0xFFFFFF,
     .dangerFg = 0xFFAA9E,
     .ok = 0x00FF41,
     .headerBg = 0x0D0D0D,
     .tileEnd = 0x111A13},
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
    lv_obj_set_style_radius(obj, isMatrix() ? 0 : 4, LV_PART_MAIN);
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
    lv_obj_set_style_radius(obj, isMatrix() ? 0 : 3, LV_PART_MAIN);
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
    lv_obj_set_style_radius(obj, isMatrix() ? 0 : 4, LV_PART_MAIN);
    lv_obj_set_style_text_font(obj, fontNormal(), LV_PART_MAIN);
    // нажатое состояние - инверсия
    lv_style_selector_t pressed = (lv_style_selector_t)LV_PART_MAIN | LV_STATE_PRESSED; // GCC14: enum|enum разных типов
    lv_obj_set_style_bg_color(obj, gmColor(accent ? p.text : p.accent), pressed);
    lv_obj_set_style_text_color(obj, gmColor(accent ? p.panel : p.accentText), pressed);
}

void GermesTheme::styleDangerButton(lv_obj_t *obj)
{
    const GermesPalette &p = current();
    lv_obj_set_style_bg_color(obj, gmColor(p.danger), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_text_color(obj, gmColor(p.dangerText), LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(obj, isMatrix() ? 0 : 4, LV_PART_MAIN);
    lv_obj_set_style_text_font(obj, fontNormal(), LV_PART_MAIN);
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
    lv_obj_set_style_radius(obj, isMatrix() ? 0 : 6, LV_PART_MAIN);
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
    lv_obj_set_style_radius(obj, isMatrix() ? 0 : 3, LV_PART_ITEMS);
    lv_obj_set_style_text_color(obj, gmColor(p.text), LV_PART_ITEMS);
    lv_obj_set_style_text_font(obj, fontNormal(), LV_PART_ITEMS);
}

#endif // GERMES_UI
