#pragma once
// ПТК «Горизонт» - сгенерированные шрифты планшета (5"/7", 800x480).
//
// Montserrat-Medium, 4 bpp, диапазоны: ASCII, Latin-1, кириллица (U+0400..045F,
// включая Ё/ё), типографика «»—–…№ и стрелки. Эмодзи-набора нет сознательно:
// значки Горизонта - векторные (HorizonIcon), они не зависят от шрифта.
//
// Перегенерация: bin/gen_fonts.sh (нужен node + lv_font_conv). Файлы
// объявляются как const lv_font_t, поэтому в .c лежит ровно определение.
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

// Matrix: DejaVu Sans Mono, license and source in assets/fonts.
extern const lv_font_t ui_font_matrix_12;
extern const lv_font_t ui_font_matrix_14;
extern const lv_font_t ui_font_matrix_16;
extern const lv_font_t ui_font_matrix_20;
extern const lv_font_t ui_font_matrix_bold_20;
extern const lv_font_t ui_font_matrix_26;
extern const lv_font_t ui_font_matrix_32;

extern const lv_font_t ui_font_gm_16;
extern const lv_font_t ui_font_gm_20;
extern const lv_font_t ui_font_gm_bold_20;
extern const lv_font_t ui_font_gm_26;
extern const lv_font_t ui_font_gm_32;
extern const lv_font_t ui_font_gm_40;

#ifdef __cplusplus
}
#endif
