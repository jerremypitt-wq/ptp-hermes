#pragma once
// variants/elecrow-adv-70/config.h — плата Elecrow CrowPanel Advance 7.0"
// для репозитория ПТП «Гермес».
//
// Дисплей: RGB-панель 800x480 (фреймбуфер в PSRAM)
// Тач:     GT911 (I2C, 0x5D, общая шина платы SDA15/SCL16)
// Подсветка/зуммер/усилитель/сброс тача: STC8H1K28 (I2C, 0x30)
// RTC:     BM8563 (0x51), батарейка CR1220
//
// ПИНЫ И ТАЙМИНГИ - из официального LovyanGFX_Driver.h Elecrow для серии
// Advance 5.0/7.0 и из стокового варианта Meshtastic elecrow_panel; схема
// V1.5 подтверждает разводку слота J9+J8/J11.
//
// РАДИО (SX1262 в слоте при DIP S0/S1 = 01) — пины сверены с upstream
// Meshtastic `variants/esp32s3/elecrow_panel/variant.h`, ветка
// CROW_SELECT == 2 (4.3"/5.0"/7.0"): SCK 5, MISO 4, MOSI 6, NSS/CS 0,
// NRESET 19, DIO1 20, BUSY(DIO2) 2 (+ SX126X_DIO2_AS_RF_SWITCH,
// SX126X_DIO3_TCXO_VOLTAGE 3.3). Прошивка радио правок не требует: у env
// elecrow-adv1-43-50-70-tft те же значения.
// ВНИМАНИЕ: CS - это IO0, а НЕ IO8; IO8 здесь зуммер, а раскладка слота
// малых панелей (CS0/SCK10/MISO9/MOSI3) для 5"/7" не действует.
//
// ПРОВЕРИТЬ ПО ПРИБОРУ: частота пиксель-клока. В коде 14 МГц (как в стоковом
// MUI для этой панели), у вендора в уроках 18 МГц, в старом примере 21 МГц —
// при мерцании/сдвиге картинки поднять через GERMES_RGB_FREQ_WRITE.
//
// Этот файл инклудится явно там, где нужен класс панели (только
// src/germes/GermesDisplay.cpp). Глобальный -include НЕ используется:
// он втыкал бы LovyanGFX в каждую единицу трансляции и ломал LDF.
// C++-код спрятан за #ifdef __cplusplus, чтобы не ломать Си-файлы.

#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include "germes/GermesRgbAllocation.h"
// RGB-панель и параллельная шина: в LovyanGFX они отдельными заголовками
// (в общий LovyanGFX.hpp не входят, чтобы не тянуть их на все платформы).
#include <lgfx/v1/platforms/esp32s3/Bus_RGB.hpp>
#include <lgfx/v1/platforms/esp32s3/Panel_RGB.hpp>

#if defined(GERMES_UI)
// Определена в src/germes/GermesDisplay.cpp; нужна на 3.5" для книжной
// ориентации. На 5"/7" панель всегда альбомная, но символ объявлен ради
// единообразия кода панелей.
bool germesIsPortrait(void);
#endif

// Класс с тем же именем, что и у вендорского примера, но собранный под
// Hermes: без TCA9534 (PCA9557 был только на ревизиях до V1.2, подсветкой
// с V1.2 владеет STC8H1K28), без Light - яркость идёт в STC командой по I2C.
class LGFX_ELECROW_ADV_70 : public lgfx::LGFX_Device, public GermesRgbAllocation
{
    lgfx::Bus_RGB _bus;
    lgfx::Panel_RGB _panel;
    lgfx::Touch_GT911 _touch;

  public:
    // Панель альбомная: 800x480 в любом случае (поворот не поддерживается -
    // RGB-панель на этих платах физически ландшафтная).
    uint16_t screenWidth = 800;
    uint16_t screenHeight = 480;

    // «Натуральный» размер панели (до поворота): используется метриками UI.
    static constexpr uint16_t kNativeW = 800;
    static constexpr uint16_t kNativeH = 480;

    bool hasButton(void) { return false; }

    LGFX_ELECROW_ADV_70(void)
    {
        {
            auto cfg = _panel.config();
            cfg.memory_width = 800;
            cfg.memory_height = 480;
            cfg.panel_width = 800;
            cfg.panel_height = 480;
            cfg.offset_x = 0;
            cfg.offset_y = 0;
            cfg.offset_rotation = 0;
            _panel.config(cfg);
        }
        {
            auto cfg = _panel.config_detail();
            cfg.use_psram = 1; // кадр 800x480x2 = 750 КБ, только PSRAM
            _panel.config_detail(cfg);
        }
        {
            auto cfg = _bus.config();
            cfg.panel = &_panel;
            cfg.pin_d0 = 21;
            cfg.pin_d1 = 47;
            cfg.pin_d2 = 48;
            cfg.pin_d3 = 45;
            cfg.pin_d4 = 38;
            cfg.pin_d5 = 9;
            cfg.pin_d6 = 10;
            cfg.pin_d7 = 11;
            cfg.pin_d8 = 12;
            cfg.pin_d9 = 13;
            cfg.pin_d10 = 14;
            cfg.pin_d11 = 7;
            cfg.pin_d12 = 17;
            cfg.pin_d13 = 18;
            cfg.pin_d14 = 3;
            cfg.pin_d15 = 46;
            cfg.pin_henable = 42; // DE
            cfg.pin_vsync = 41;
            cfg.pin_hsync = 40;
            cfg.pin_pclk = 39;
#ifndef GERMES_RGB_FREQ_WRITE
#define GERMES_RGB_FREQ_WRITE 14000000
#endif
            cfg.freq_write = GERMES_RGB_FREQ_WRITE;
            cfg.hsync_polarity = 0;
            cfg.hsync_front_porch = 8;
            cfg.hsync_pulse_width = 4;
            cfg.hsync_back_porch = 8;
            cfg.vsync_polarity = 0;
            cfg.vsync_front_porch = 8;
            cfg.vsync_pulse_width = 4;
            cfg.vsync_back_porch = 8;
            cfg.pclk_idle_high = 1;
            _bus.config(cfg);
        }
        _panel.setBus(&_bus);

        { // GT911 на общей шине платы; INT/RST не разведены на ESP32 -
          // сброс тача делает STC8H1K28 (TP_RST = P1.7).
            auto cfg = _touch.config();
            cfg.x_min = 0;
            cfg.x_max = 800;
            cfg.y_min = 0;
            cfg.y_max = 480;
            cfg.pin_int = -1;
            cfg.pin_rst = -1;
            cfg.bus_shared = true;
            cfg.offset_rotation = 0;
            cfg.i2c_port = 0; // Arduino Wire: SDA15/SCL16
            cfg.i2c_addr = 0x5D;
            cfg.pin_sda = 15;
            cfg.pin_scl = 16;
            cfg.freq = 400000;
            _touch.config(cfg);
            _panel.setTouch(&_touch);
        }
        setPanel(&_panel);
    }
    // Light НЕ подключается: подсветкой владеет STC8H1K28 (GermesStc),
    // иначе device-ui погасит панель мимо STC и экран не вернётся.
};
#endif // __cplusplus
