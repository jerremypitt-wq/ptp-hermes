#pragma once
#include "horizon_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Горизонт» / CFT «Hermes» - обёртки перевода для транспорта строк.
//
// Подключать ПОСЛЕ lvgl.h и <stdio.h>, но ДО кода экрана: макросы ниже
// подменяют текстовые функции на их переведённые версии. Благодаря этому
// экраны пишут русский литерал, а на английском он выводится по таблице
// HorizonLang - без правки каждой строки и без второй копии интерфейса.
//
// Что переводится автоматически:
//   lv_label_set_text / _fmt            - надписи;
//   lv_dropdown_set_options             - списки (построчно, см. gmTr);
//   lv_textarea_set_placeholder_text    - подсказки в полях ввода;
//   lv_textarea_set_text                - предзаполненный текст;
//   snprintf / vsnprintf                - собранные строки («Замер 2/8»).

#ifdef HORIZON_UI

#include <stdarg.h>
#include <stdio.h>

#include "horizon/HorizonLang.h"

// Перевод + форматирование в буфер вызывающего. Возвращает значение
// vsnprintf (число символов без учёта '\0').
int gmVSPrintf(char *buf, size_t cap, const char *fmt, va_list ap);

// --- надписи ---
#define lv_label_set_text(obj, text) lv_label_set_text(obj, gmTr(text))
#define lv_textarea_set_placeholder_text(obj, text) lv_textarea_set_placeholder_text(obj, gmTr(text))
#define lv_textarea_set_text(obj, text) lv_textarea_set_text(obj, gmTr(text))

// Форматирование происходит в настоящей вариадической функции. Вызывать
// va_start из макроса в обычной функции нельзя: -fsyntax-only не обнаружит
// ошибку, но реальная компиляция не создаст объектный файл.
void gmLabelFmt(lv_obj_t *obj, const char *fmt, ...);
#define lv_label_set_text_fmt(obj, ...) gmLabelFmt((obj), __VA_ARGS__)

// --- списки ---
#define lv_dropdown_set_options(obj, options) lv_dropdown_set_options(obj, gmTr(options))

// --- собранные строки ---
// Новые имена, а не подмена snprintf: так обёртка не ломает объявления
// snprintf в системных заголовках и работает одинаково для всех экранов.
//   gsnprintf(buf, cap, "Замер %u/%u", a, b);
// Обёртка переводит ТОЛЬКО строку формата.
#define gsnprintf(buf, cap, fmt, ...) (snprintf)((buf), (cap), gmTr(fmt), ##__VA_ARGS__)
#define gvsnprintf(buf, cap, fmt, ap) (vsnprintf)((buf), (cap), gmTr(fmt), (ap))

#endif // HORIZON_UI
