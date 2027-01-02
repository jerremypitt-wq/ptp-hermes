#pragma once
#include <cstdint>
#include <cstddef>
// ПТК «Горизонт» - I2C для RTC и периферии CrowPanel Advance.
//
// На каждой панели RTC и touch разделяют SDA15/SCL16: GT911 (0x5D/0x14), RTC BM8563 (0x51).
// MAX17048 (0x36) подключается на J13 у 3.5; на RGB 5/7 остается опциональным.
// Инициализацией владеет драйвер тача (LovyanGFX) - см. variants/*/config.h,
// cfg.i2c_port = 0, SDA15/SCL16.
//
// Почему это отдельный заголовок: MAX17048 нельзя читать своим Wire() или
// битбэнгом - второй владелец шины ломает тач (проверено в ПДА «Горизонт»:
// перевод MAX на транзакции LovyanGFX убрал конфликт с GT911 и RTC).
// Поэтому STC, RTC и топливомер делают транзакции через lgfx::i2c.
namespace HorizonI2cBus {
// Один backend для GT911, STC, RTC и топливомера; не смешивать его
// транзакции с Wire.beginTransmission на работающем порту тача.
bool begin();
bool probe(uint8_t address);
bool write(uint8_t address, const uint8_t *data, size_t size);
bool read(uint8_t address, uint8_t *data, size_t size);
bool readRegister(uint8_t address, uint8_t reg, uint8_t *data, size_t size);
// На 3.5" GT911 настроен на LGFX I2C port 1; используем ту же шину.
// На RGB-панелях тач работает на port 0.
#if defined(HORIZON_PANEL_35)
constexpr int kPort = 1;
#else
constexpr int kPort = 0;
#endif
constexpr int kSda = 15;
constexpr int kScl = 16;
constexpr uint32_t kTouchFreq = 400000; // GT911 (драйвер тача)
constexpr uint32_t kPeripheralFreq = 100000; // STC/RTC/MAX: как Wire в примерах Elecrow
constexpr uint32_t kFuelFreq = 100000;  // MAX17048 спокойнее на 100 кГц
} // namespace HorizonI2cBus
