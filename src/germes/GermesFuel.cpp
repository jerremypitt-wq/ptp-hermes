#include "germes_target.h"
// ПТК «Гермес» - топливомер MAX17048 на общей шине тача (см. GermesFuel.h).
//
// Транзакции идут через lgfx::i2c - тот же порт, который поднял GT911.
// Своего Wire/битбэнга здесь быть не должно: в ПДА «Горизонт» отдельный
// владелец шины ломал тач и RTC, после перевода на lgfx конфликт ушёл.
#ifdef GERMES_UI

#include "germes/GermesFuel.h"
#include "germes/GermesI2cBus.h"
#include "util/ILog.h"

#if defined(ARCH_PORTDUINO)
// На хосте I2C нет - все функции ниже возвращают «датчика нет».
#else
#include <LovyanGFX.hpp>
#endif

namespace {
constexpr uint8_t kAddr = 0x36;
constexpr uint8_t kRegVcell = 0x02;   // 16 бит, 78.125 мкВ на единицу
constexpr uint8_t kRegSoc = 0x04;     // 16 бит, 1/256 %
constexpr uint8_t kRegVersion = 0x08; // 16 бит, 0/0xFFFF = чипа нет
constexpr uint8_t kRegCrate = 0x16;   // 16 бит, 0.208 %/час на единицу, знаковый

#if !defined(ARCH_PORTDUINO)
// Чтение двух байт (MSB первым) с проверкой, что порт всё ещё наш:
// если пины порта переопределил кто-то другой - молча выходим, шину не трогаем.
bool readReg(uint8_t reg, uint16_t &out)
{
    auto sda = lgfx::i2c::getPinSDA(GermesI2cBus::kPort);
    auto scl = lgfx::i2c::getPinSCL(GermesI2cBus::kPort);
    if (!sda.has_value() || !scl.has_value() || sda.value() != GermesI2cBus::kSda ||
        scl.value() != GermesI2cBus::kScl)
        return false;
    uint8_t bytes[2] = {};
    if (!lgfx::i2c::transactionWriteRead(GermesI2cBus::kPort, kAddr, &reg, 1, bytes, sizeof(bytes),
                                         GermesI2cBus::kFuelFreq)
             .has_value())
        return false;
    out = (uint16_t)((bytes[0] << 8) | bytes[1]);
    return true;
}
#endif
} // namespace

GermesFuel &GermesFuel::instance(void)
{
    static GermesFuel fuel;
    return fuel;
}

bool GermesFuel::read(uint8_t reg, uint16_t &out) const
{
#if defined(ARCH_PORTDUINO)
    (void)reg;
    (void)out;
    return false;
#else
    return readReg(reg, out);
#endif
}

bool GermesFuel::begin(void)
{
    found = false;
    pct = -1;
    mv = -1;
    rate = 0.0f;
    rateOk = false;
    uint16_t version = 0;
    // VERSION отвечает 0x0011/0x0012 у настоящего чипа; 0 и 0xFFFF - пустая шина.
    if (read(kRegVersion, version) && version != 0 && version != 0xFFFF) {
        found = true;
        ILOG_INFO("Germes: MAX17048 на 0x%02X (общая шина с тачем)", kAddr);
    } else {
        ILOG_INFO("Germes: MAX17048 нет на 0x%02X (заряд - из телеметрии радио)", kAddr);
    }
    return found;
}

bool GermesFuel::poll(void)
{
    if (!found)
        return false;

    uint16_t rawV = 0, rawSoc = 0, rawRate = 0;
    bool okV = read(kRegVcell, rawV);
    bool okSoc = read(kRegSoc, rawSoc);

    // Проверяем рабочий диапазон MAX17048: пустую/залипшую шину не показываем
    // как «100%». При недостоверном замере оставляем -1, а не прошлое значение.
    int nextMv = -1;
    if (okV) {
        int value = (int)(((uint32_t)rawV * 5u + 32u) / 64u); // 78.125 мкВ/LSB -> мВ
        if (value >= 2500 && value <= 4500)
            nextMv = value;
    }
    int nextPct = -1;
    if (okSoc && rawSoc != 0xFFFF && nextMv > 0) {
        int value = ((int)rawSoc + 128) / 256;
        nextPct = value < 0 ? 0 : (value > 100 ? 100 : value);
    }

    if (nextMv < 0) {
        // Чип перестал отвечать валидно - на следующем опросе ищем заново.
        mv = -1;
        pct = -1;
        rate = 0.0f;
        rateOk = false;
        found = false;
        return false;
    }
    mv = nextMv;
    pct = nextPct;
    // CRATE: 0.208 %/час на единицу, знаковый 16-бит. Не ток и не ёмкость.
    if (read(kRegCrate, rawRate)) {
        rate = (float)(int16_t)rawRate * 0.208f;
        rateOk = true;
    } else {
        rateOk = false;
    }
    return true;
}

#endif // GERMES_UI
