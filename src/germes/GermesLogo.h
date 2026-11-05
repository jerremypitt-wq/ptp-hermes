#pragma once
#include "germes_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// Логотип заставки ПТП «Гермес» (сгенерировано bin/make_logo.py, не править).
#ifdef GERMES_UI
#include "lvgl.h"
#ifdef __cplusplus
extern "C" {
#endif
extern const lv_image_dsc_t gmLogo;
#ifdef __cplusplus
}
#endif
#endif // GERMES_UI
