#pragma once
#include "horizon_target.h"
#include <stddef.h>
#include <stdint.h>

// V1.3's STC owns the PWM timer; no documented ESP-side frequency command.
// Quiet mode keeps the LEDs at steady full output and dims RGB565 instead.
// It DOES NOT save backlight power. Define HORIZON_STC_PWM_DIMMING to opt out.
constexpr bool horizonQuietBacklight()
{
#if defined(HORIZON_PANEL_50) && !defined(HORIZON_STC_PWM_DIMMING)
    return true;
#else
    return false;
#endif
}

inline uint16_t horizonDim565(uint16_t pixel, uint8_t level)
{
    if (level == 255) return pixel;
    const uint32_t red = ((pixel >> 11) & 31u) * level / 255u;
    const uint32_t green = ((pixel >> 5) & 63u) * level / 255u;
    const uint32_t blue = (pixel & 31u) * level / 255u;
    return static_cast<uint16_t>((red << 11) | (green << 5) | blue);
}

// Work bytewise: LVGL may pass an unaligned RGB565 buffer.
inline void horizonDimPixels(uint8_t *pixels, size_t count, uint8_t level, bool swapped)
{
    if (level == 255) return;
    for (size_t i = 0; i < count; ++i, pixels += 2) {
        uint16_t p = swapped ? (uint16_t(pixels[0]) << 8) | pixels[1]
                             : (uint16_t(pixels[1]) << 8) | pixels[0];
        p = horizonDim565(p, level);
        pixels[swapped ? 0 : 1] = p >> 8;
        pixels[swapped ? 1 : 0] = p & 255;
    }
}
