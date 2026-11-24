#pragma once
// ПТК «Гермес» - общая шина I2C планшета CrowPanel Advance 5"/7".
//
// На плате всё висит на одной шине: тач GT911 (0x5D), STC8 (0x30),
// RTC BM8563 (0x51) и, опционально, топливомер MAX17048 (0x36).
// Инициализацией владеет драйвер тача (LovyanGFX) - см. variants/*/config.h,
// cfg.i2c_port = 0, SDA15/SCL16.
//
// Почему это отдельный заголовок: MAX17048 нельзя читать своим Wire() или
// битбэнгом - второй владелец шины ломает тач (проверено в ПДА «Горизонт»:
// перевод MAX на транзакции LovyanGFX убрал конфликт с GT911 и RTC).
// Поэтому топливомер делает транзакции через lgfx::i2c, а не через Wire.
namespace GermesI2cBus {
constexpr int kPort = 0; // lgfx-порт: тот же, что у GT911 (Wire на 15/16)
constexpr int kSda = 15;
constexpr int kScl = 16;
constexpr uint32_t kTouchFreq = 400000; // тач/STC/RTC
constexpr uint32_t kFuelFreq = 100000;  // MAX17048 спокойнее на 100 кГц
} // namespace GermesI2cBus
