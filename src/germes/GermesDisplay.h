#pragma once
#include "germes_target.h"
// ПТК «Гермес» - создание драйвера дисплея под три панели CrowPanel Advance.
//
// Почему всё LovyanGFX-зависимое живёт в GermesDisplay.cpp: LovyanGFX
// объявляет глобальный `namespace fonts` (lgfx_fonts.hpp), а device-ui -
// глобальный массив `fonts[]` (generated/ui_320x240/fonts.h). В одной
// единице трансляции они не собираются. Поэтому сюда нельзя тащить
// ui.h/fonts.h и заголовки Гермеса, тянущие LVGL-шрифты.

#ifdef GERMES_UI

#include <stdint.h>

class DisplayDriver;

// Создать драйвер под профиль платы. width/height - логический размер,
// который ждёт device-ui (с учётом выбранной ориентации).
DisplayDriver *germesCreateDisplayDriver(uint16_t width, uint16_t height);

// Яркость/подсветка без LovyanGFX (см. GermesPanelCtrl.h - там же смысл).
void germesPanelSetBrightness(uint8_t level);
uint8_t germesPanelBrightness(void);
void germesPanelBacklight(bool on);
// Экран спит (подсветка погашена охранником сна в UI). Читается драйвером
// панели из потока LVGL: пока true, ни одно касание не уходит в LVGL -
// иначе палец, которым будят экран, успевает нажать невидимую кнопку.
bool germesPanelAsleep(void);
bool germesPanelBacklightOn(void);
// Логический размер панели, как его видит драйвер (для GermesPanelCtrl).
int16_t germesPanelWidth(void);
int16_t germesPanelHeight(void);
bool germesPanelReady(void);

// Только для 3.5" (SPI, поворот панели): на экране карты временно альбомная
// ориентация. На 5"/7" карта рисуется в текущей ориентации и поворот не нужен.
bool germesPanelIsSpi(void);
void germesSetMapLandscape(DisplayDriver *driver, bool enabled);

#endif // GERMES_UI
