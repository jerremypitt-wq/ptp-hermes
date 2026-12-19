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
// Профиль панели уже известен (дрова создан) - можно доверять width/height.
bool ready(void);

// Яркость 0..255. На 5"/7" уходит в STC8H1K28 (HorizonStc), на 3.5" - в
// LovyanGFX Light_PWM. 0 = подсветка погашена.
void setBrightness(uint8_t level);
uint8_t brightness(void);

// Полное гашение/зажигание экрана (сон по таймауту).
void backlight(bool on);
bool backlightOn(void);

} // namespace HorizonPanelCtrl

#endif // HORIZON_UI
