#pragma once
#include "horizon_target.h"
// Optional external MAX17048/MAX17049, not a stock panel capability.
// Enabled in the 3.5-inch J13 profile; RGB 5/7-inch panels remain opt-in.
// J13: SCL=GPIO16, SDA=GPIO15, 3V3, GND. Shares LGFX I2C with GT911/RTC.
// Missing/disabled measurement means unknown, never a fabricated percentage.

#ifdef HORIZON_UI

#include <stdint.h>

class HorizonFuel
{
  public:
    static HorizonFuel &instance(void);

    // Найти чип на 0x36. false - его нет (не ошибка: путь через радио).
    bool begin(void);
    bool present(void) const { return found; }

    // Один опрос: процент (0..100) и напряжение (мВ, целое).
    // Возвращает false, если чипа нет или чтение не удалось.
    bool poll(bool withRate = true);
    // Keep the fractional SOC for comparing adjacent samples (1/256 %).
    static int roundedPercent(int soc256) { return soc256 < 0 ? -1 : (soc256 + 128) / 256; }
    int percent(void) const { return roundedPercent(soc); }
    int percent256(void) const { return soc; }
    int milliVolts(void) const { return mv; }
    // Скорость изменения заряда, %/час (полезно в поле: «садится быстро»).
    float percentPerHour(void) const { return rate; }
    // CRATE ответил в последнем опросе (иначе rate недостоверен).
    bool rateKnown(void) const { return rateOk; }
    uint32_t readErrors() const { return failures; }

  private:
    HorizonFuel() = default;
    bool read(uint8_t reg, uint16_t &out);
    uint32_t failures = 0;

    bool found = false;
    int soc = -1;
    int mv = -1;
    float rate = 0.0f;
    bool rateOk = false;

    HorizonFuel(const HorizonFuel &) = delete;
    HorizonFuel &operator=(const HorizonFuel &) = delete;
};

#endif // HORIZON_UI
