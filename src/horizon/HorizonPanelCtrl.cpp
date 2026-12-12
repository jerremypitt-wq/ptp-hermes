#include "horizon_target.h"
// ПТК «Горизонт» - управление панелью без LovyanGFX (см. HorizonPanelCtrl.h).
#ifdef HORIZON_UI

#include "horizon/HorizonBoard.h"
#include "horizon/HorizonPanelCtrl.h"
#include "horizon/HorizonDisplay.h"

#if defined(ARDUINO_ARCH_ESP32) || defined(ARCH_ESP32)
#include <Arduino.h>
#endif
#include "lvgl.h"

namespace HorizonPanelCtrl {

int16_t width(void)
{
    // Логический размер = «натуральный» у профиля. Для 3.5" в книжной
    // ориентации стороны меняются местами - это видно по LVGL-дисплею,
    // поэтому спрашиваем его, если он уже создан.
    lv_display_t *d = lv_display_get_default();
    if (d && horizonPanelReady())
        return (int16_t)lv_display_get_horizontal_resolution(d);
    return horizonPanelWidth();
}

int16_t height(void)
{
    lv_display_t *d = lv_display_get_default();
    if (d && horizonPanelReady())
        return (int16_t)lv_display_get_vertical_resolution(d);
    return horizonPanelHeight();
}

bool ready(void)
{
    return horizonPanelReady();
}

void setBrightness(uint8_t level)
{
    horizonPanelSetBrightness(level);
}

uint8_t brightness(void)
{
    return horizonPanelBrightness();
}

void backlight(bool on)
{
    horizonPanelBacklight(on);
}

bool backlightOn(void)
{
    return horizonPanelBacklightOn();
}

} // namespace HorizonPanelCtrl

#endif // HORIZON_UI
