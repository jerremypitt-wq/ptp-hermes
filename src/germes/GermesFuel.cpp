#include "germes_target.h"
// ПТП «Гермес» - топливомер MAX17048 (см. GermesFuel.h).
#ifdef GERMES_UI

#include "germes/GermesFuel.h"
#include "util/ILog.h"
#include <Wire.h>

namespace {
constexpr uint8_t kAddr = 0x36;
constexpr uint8_t kRegVcell = 0x02;  // 16 бит, 78.125 мкВ на единицу
constexpr uint8_t kRegSoc = 0x04;    // 16 бит, 1/256 %
constexpr uint8_t kRegCrate = 0x16;  // 16 бит, 0.208 %/час на единицу, знаковый
} // namespace

GermesFuel &GermesFuel::instance(void)
{
    static GermesFuel fuel;
    return fuel;
}

bool GermesFuel::read(uint8_t reg, uint16_t &out) const
{
    Wire.beginTransmission(kAddr);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0)
        return false;
    if (Wire.requestFrom((int)kAddr, 2) != 2)
        return false;
    int hi = Wire.read();
    int lo = Wire.read();
    if (hi < 0 || lo < 0)
        return false;
    out = (uint16_t)((hi << 8) | lo);
    return true;
}

bool GermesFuel::begin(void)
{
    uint16_t v = 0;
    found = read(kRegVcell, v);
    if (found) {
        ILOG_INFO("Germes: MAX17048 найден на 0x%02X (%u мВ)", kAddr, (unsigned)((uint32_t)v * 125u / 1600u));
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
    // Напряжение: 78.125 мкВ/ед -> мВ = raw * 78.125 / 1000 = raw / 12.8.
    if (read(kRegVcell, rawV)) {
        mv = (int)(((uint32_t)rawV * 125u) / 1600u);
    }
    // SOC: 1/256 % -> % = raw / 256. Выше 100 не бывает, но чип может врать.
    if (read(kRegSoc, rawSoc)) {
        int p = (int)(rawSoc >> 8);
        int frac = (int)(rawSoc & 0xFF);
        pct = p + (frac >= 128 ? 1 : 0);
        if (pct < 0)
            pct = 0;
        if (pct > 100)
            pct = 100;
    }
    // CRATE: 0.208 %/час на единицу, знаковый 16-бит.
    if (read(kRegCrate, rawRate)) {
        int16_t signedRate = (int16_t)rawRate;
        rate = (float)signedRate * 0.208f;
    }
    return mv >= 0;
}

#endif // GERMES_UI
