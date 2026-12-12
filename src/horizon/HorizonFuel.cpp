#include "horizon_target.h"
// ПТК «Горизонт» - топливомер MAX17048 на общей шине тача (см. HorizonFuel.h).
//
// Транзакции идут через lgfx::i2c - тот же порт, который поднял GT911.
// Своего Wire/битбэнга здесь быть не должно: в ПДА «Горизонт» отдельный
// владелец шины ломал тач и RTC, после перевода на lgfx конфликт ушёл.
#ifdef HORIZON_UI

#include "horizon/HorizonFuel.h"
#include "horizon/HorizonHardware.h"
#include "horizon/HorizonI2cBus.h"
#include "util/ILog.h"


namespace {
constexpr uint8_t kAddr = 0x36;
constexpr uint8_t kRegVcell = 0x02;   // 16 бит, 78.125 мкВ на единицу
constexpr uint8_t kRegSoc = 0x04;     // 16 бит, 1/256 %
constexpr uint8_t kRegVersion = 0x08; // 16 бит, 0/0xFFFF = чипа нет
constexpr uint8_t kRegCrate = 0x16;   // 16 бит, 0.208 %/час на единицу, знаковый

#if HORIZON_HAS_EXTERNAL_FUEL && !defined(ARCH_PORTDUINO)
// Чтение двух байт (MSB первым) с проверкой, что порт всё ещё наш:
// если пины порта переопределил кто-то другой - молча выходим, шину не трогаем.
bool readReg(uint8_t reg, uint16_t &out)
{
    uint8_t bytes[2] = {};
    if (!HorizonI2cBus::readRegister(kAddr, reg, bytes, sizeof(bytes)))
        return false;
    out = (uint16_t)((bytes[0] << 8) | bytes[1]);
    return true;
}
#endif
} // namespace

HorizonFuel &HorizonFuel::instance(void)
{
    static HorizonFuel fuel;
    return fuel;
}

bool HorizonFuel::read(uint8_t reg, uint16_t &out) const
{
#if !HORIZON_HAS_EXTERNAL_FUEL || defined(ARCH_PORTDUINO)
    (void)reg;
    (void)out;
    return false;
#else
    return readReg(reg, out);
#endif
}

bool HorizonFuel::begin(void)
{
    found = false;
    pct = -1;
    mv = -1;
    rate = 0.0f;
    rateOk = false;
#if !HORIZON_HAS_EXTERNAL_FUEL
    return false; // No bus probe and no missing-device warning on stock boards.
#endif
    uint16_t version = 0;
    // I2C-сканер подтверждает только ACK адреса; отдельно проверяем чтение VERSION.
    // У MAX17048 регистр VERSION должен вернуть ненулевое значение, не 0xFFFF.
    const bool versionRead = read(kRegVersion, version);
    if (versionRead && version != 0 && version != 0xFFFF) {
        found = true;
        ILOG_INFO("Horizon: MAX17048 на 0x%02X (VERSION=0x%04X, общая шина с тачем)",
                  kAddr, (unsigned)version);
    } else {
        ILOG_WARN("Horizon: MAX17048 не прошёл VERSION на 0x%02X (read=%u raw=0x%04X)",
                  kAddr, (unsigned)versionRead, (unsigned)version);
    }
    return found;
}

bool HorizonFuel::poll(void)
{
    // J13 module may be connected after boot or recover after a loose cable.
    // Re-probe on each scheduled poll instead of requiring a reboot.
    if (!found) {
        uint16_t version = 0;
        if (!read(kRegVersion, version) || version == 0 || version == 0xFFFF)
            return false;
        found = true;
        ILOG_INFO("Horizon: MAX17048 снова обнаружен на 0x%02X", kAddr);
    }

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

#endif // HORIZON_UI
