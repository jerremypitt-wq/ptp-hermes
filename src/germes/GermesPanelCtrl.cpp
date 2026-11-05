#include "germes_target.h"
// ПТП «Гермес» - управление панелью без LovyanGFX (см. GermesPanelCtrl.h).
#ifdef GERMES_UI

#include "germes/GermesBoard.h"
#include "germes/GermesPanelCtrl.h"
#include "germes/GermesDisplay.h"

#if defined(ARDUINO_ARCH_ESP32) || defined(ARCH_ESP32)
#include <Arduino.h>
#endif
#include "lvgl.h"

namespace GermesPanelCtrl {

int16_t width(void)
{
    // Логический размер = «натуральный» у профиля. Для 3.5" в книжной
    // ориентации стороны меняются местами - это видно по LVGL-дисплею,
    // поэтому спрашиваем его, если он уже создан.
    lv_display_t *d = lv_display_get_default();
    if (d && germesPanelReady())
        return (int16_t)lv_display_get_horizontal_resolution(d);
    return germesPanelWidth();
}

int16_t height(void)
{
    lv_display_t *d = lv_display_get_default();
    if (d && germesPanelReady())
        return (int16_t)lv_display_get_vertical_resolution(d);
    return germesPanelHeight();
}

bool ready(void)
{
    return germesPanelReady();
}

void setBrightness(uint8_t level)
{
    germesPanelSetBrightness(level);
}

uint8_t brightness(void)
{
    return germesPanelBrightness();
}

void backlight(bool on)
{
    germesPanelBacklight(on);
}

bool backlightOn(void)
{
    return germesPanelBacklightOn();
}

} // namespace GermesPanelCtrl

#endif // GERMES_UI
