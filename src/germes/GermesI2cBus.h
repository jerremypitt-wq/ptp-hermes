#pragma once
#include <cstdint>
#include <cstddef>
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
// Поэтому STC, RTC и топливомер делают транзакции через lgfx::i2c.
namespace GermesI2cBus {
// Один backend для GT911, STC, RTC и топливомера; не смешивать его
// транзакции с Wire.beginTransmission на работающем порту тача.
bool begin();
bool probe(uint8_t address);
bool write(uint8_t address, const uint8_t *data, size_t size);
bool readRegister(uint8_t address, uint8_t reg, uint8_t *data, size_t size);
constexpr int kPort = 0; // lgfx-порт: тот же, что у GT911 (Wire на 15/16)
constexpr int kSda = 15;
constexpr int kScl = 16;
constexpr uint32_t kTouchFreq = 400000; // GT911 (драйвер тача)
constexpr uint32_t kPeripheralFreq = 100000; // STC/RTC/MAX: как Wire в примерах Elecrow
constexpr uint32_t kFuelFreq = 100000;  // MAX17048 спокойнее на 100 кГц
} // namespace GermesI2cBus
