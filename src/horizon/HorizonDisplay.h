#pragma once
#include "horizon_target.h"
// ПТК «Горизонт» - создание драйвера дисплея под три панели CrowPanel Advance.
//
// Почему всё LovyanGFX-зависимое живёт в HorizonDisplay.cpp: LovyanGFX
// объявляет глобальный `namespace fonts` (lgfx_fonts.hpp), а device-ui -
// глобальный массив `fonts[]` (generated/ui_320x240/fonts.h). В одной
// единице трансляции они не собираются. Поэтому сюда нельзя тащить
// ui.h/fonts.h и заголовки Горизонта, тянущие LVGL-шрифты.

#ifdef HORIZON_UI

#include <stdint.h>

#if defined(HORIZON_PANEL_35) && defined(HORIZON_PACKET_LINK)
#include "horizon/HzDisplay35.h"
bool horizonDisplayTrial(HzDisplay35::Mode mode);
#endif

class DisplayDriver;

// Создать драйвер под профиль платы. width/height - логический размер,
// который ждёт device-ui (с учётом выбранной ориентации).
DisplayDriver *horizonCreateDisplayDriver(uint16_t width, uint16_t height);

// Яркость/подсветка без LovyanGFX (см. HorizonPanelCtrl.h - там же смысл).
void horizonPanelSetBrightness(uint8_t level);
uint8_t horizonPanelBrightness(void);
void horizonPanelBacklight(bool on);
// Экран спит (подсветка погашена охранником сна в UI). Читается драйвером
// панели из потока LVGL: пока true, ни одно касание не уходит в LVGL -
// иначе палец, которым будят экран, успевает нажать невидимую кнопку.
bool horizonPanelAsleep(void);
// The touch driver only requests a wake. Service it from the UI task
// after checking the original inactivity deadline.
bool horizonPanelWakePending(void);
bool horizonPanelService(uint32_t now, bool timeoutDisabled);
bool horizonPanelBacklightOn(void);
// Логический размер панели, как его видит драйвер (для HorizonPanelCtrl).
int16_t horizonPanelWidth(void);
int16_t horizonPanelHeight(void);
bool horizonPanelReady(void);

// Только для 3.5" (SPI, поворот панели): на экране карты временно альбомная
// ориентация. На 5"/7" карта рисуется в текущей ориентации и поворот не нужен.
void horizonSetMapLandscape(DisplayDriver *driver, bool enabled);

#endif // HORIZON_UI
