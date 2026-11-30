#pragma once
#include "germes_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Гермес» - цветовые темы и хелперы стилей LVGL.

#ifdef GERMES_UI

#if defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
#include <Arduino.h> // раньше lvgl.h: IRAM_ATTR для LV_ATTRIBUTE_FAST_MEM
#endif

#include "lvgl.h"
#include "fonts/gm_fonts.h"
#include <stdint.h>

// Шрифты. На RGB-панелях (5"/7", 800x480) - Montserrat с кириллицей.
// Рабочие ступени: 16/16/20/26/32; 40 оставлен в ресурсах для совместимости.
// Шрифты ПТП (ui_font_montserrat_12/14/16/20 из device-ui) содержат
// эмодзи только в 12/14 и рассчитаны на 480x320 - на 800x480 они читаются
// как мелкий шрифт, поэтому на планшете берём крупные, а эмодзи-плитки
// заменяем на векторные значки (GermesIcon).
#if GERMES_PANEL_RGB
#include "fonts/gm_fonts.h"
#else
#include "fonts.h"
#endif


// GermesIcon::Id объявлен в GermesStrings.h (там же - лексика и порядок
// плиток меню); включаем его ДО класса, которому он нужен по подписи.
#include "germes/GermesStrings.h"

struct GermesPalette {
    uint32_t bg;          // фон экрана
    uint32_t panel;       // фон панелей
    uint32_t panel2;      // фон вложенных панелей/полей ввода
    uint32_t border;      // рамки
    uint32_t accent;      // акцент (заголовки, кнопки, бейджи)
    uint32_t accentText;  // текст на акценте
    uint32_t text;        // основной текст
    uint32_t textDim;     // приглушённый текст
    uint32_t incoming;    // пузыри входящих
    uint32_t outgoing;    // пузыри исходящих
    uint32_t danger;      // опасность/удаление
    uint32_t dangerText;  // контрастный текст на фоне danger
    uint32_t dangerFg;    // светлый цвет предупреждений на тёмных поверхностях
    uint32_t ok;          // успех/онлайн
    uint32_t headerBg;    // фон верхней панели
    uint32_t tileEnd;     // второй цвет градиента плиток
};

class GermesTheme
{
  public:
    enum Id : uint8_t {
        NIGHT_DARK = 0, // янтарный приборный
        COMMAND = 1,    // холодный штабной
        RED_NIGHT = 2,  // красный ночной
        MATRIX = 4,     // основная тема, моноширинный терминал
        FIELD = 3,      // полевой оливковый
    };

    static const GermesPalette &palette(uint8_t id);
    static const GermesPalette &current(void);
    static bool isMatrix(void);

    // Применить базовый стиль к экрану/панели/кнопке/полю
    static void styleScreen(lv_obj_t *obj);
    static void stylePanel(lv_obj_t *obj);
    static void styleField(lv_obj_t *obj);
    static void styleButton(lv_obj_t *obj, bool accent);
    static void styleDangerButton(lv_obj_t *obj);
    static void styleTile(lv_obj_t *obj);
    static void styleHeader(lv_obj_t *obj);
    static void styleLabel(lv_obj_t *obj, bool dim);
    static void styleList(lv_obj_t *obj);
    static void styleKeyboard(lv_obj_t *obj);

    // Векторный значок: A8-маска, нарисованная кодом (GermesIcon.cpp), и
    // реколор в указанный цвет. Возвращает объект размером size x size,
    // который можно ставить в флекс/грид/центрировать как обычный виджет.
    // Значок владеет своей маской: буфер освобождается при удалении объекта.
    static lv_obj_t *icon(lv_obj_t *parent, GermesIcon::Id id, int16_t size, uint32_t color);

    // Matrix — DejaVu Sans Mono с кириллицей на всех панелях.
    // Остальные темы сохраняют прежние размеры и шрифты device-ui.
#if GERMES_PANEL_RGB
    static const lv_font_t *fontSmall(void) { return isMatrix() ? &ui_font_matrix_16 : &ui_font_gm_16; }   // подписи, дим-текст
    static const lv_font_t *fontNormal(void) { return isMatrix() ? &ui_font_matrix_16 : &ui_font_gm_16; }  // основной текст
    static const lv_font_t *fontMedium(void) { return isMatrix() ? &ui_font_matrix_20 : &ui_font_gm_20; }  // заголовки экранов
    static const lv_font_t *fontBig(void) { return isMatrix() ? &ui_font_matrix_26 : &ui_font_gm_26; }     // крупные цифры, кнопки
    static const lv_font_t *fontHuge(void) { return isMatrix() ? &ui_font_matrix_32 : &ui_font_gm_32; }    // заставка, счётчики
#else
    static const lv_font_t *fontSmall(void) { return isMatrix() ? &ui_font_matrix_12 : &ui_font_montserrat_12; }
    static const lv_font_t *fontNormal(void) { return isMatrix() ? &ui_font_matrix_14 : &ui_font_montserrat_14; }
    static const lv_font_t *fontMedium(void) { return isMatrix() ? &ui_font_matrix_16 : &ui_font_montserrat_16; }
    static const lv_font_t *fontBig(void) { return isMatrix() ? &ui_font_matrix_20 : &ui_font_montserrat_20; }
    static const lv_font_t *fontHuge(void) { return isMatrix() ? &ui_font_matrix_20 : &ui_font_montserrat_20; }
#endif
};

inline lv_color_t gmColor(uint32_t hex)
{
    return lv_color_hex(hex);
}

#endif // GERMES_UI
