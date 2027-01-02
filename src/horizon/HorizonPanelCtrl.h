#pragma once
#include "horizon_target.h"
// ПТК «Горизонт» - управление панелью (подсветка, сон) без LovyanGFX.
//
// Зачем отдельный файл: LovyanGFX объявляет глобальный `namespace fonts`,
// который конфликтует с глобальным массивом `fonts[]` из device-ui. Поэтому
// LovyanGFX живёт ТОЛЬКО в HorizonDisplay.cpp, а остальной код (настройки,
// UI, вид) должен уметь гасить/зажигать экран и знать разрешение - через
// этот тонкий интерфейс без lgfx-типов.

#ifdef HORIZON_UI

#include <stdint.h>

namespace HorizonPanelCtrl {

// Логический размер текущей панели (с учётом выбранной ориентации).
// До инициализации драйвера отдаёт размер из профиля платы.
int16_t width(void);
int16_t height(void);
// Полное гашение/зажигание экрана (сон по таймауту).
void backlight(bool on);

} // namespace HorizonPanelCtrl

#endif // HORIZON_UI
