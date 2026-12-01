#pragma once
#include "germes_target.h"
// Optional external MAX17048/MAX17049, not a stock panel capability.
// Disabled by default: enable GERMES_EXTERNAL_MAX17048=1 only when fitted
// on the RGB panel's SDA15/SCL16 bus. Uses the same LGFX owner as STC/RTC.
// Missing/disabled measurement means unknown, never a fabricated percentage.

#ifdef GERMES_UI

#include <stdint.h>

class GermesFuel
{
  public:
    static GermesFuel &instance(void);

    // Найти чип на 0x36. false - его нет (не ошибка: путь через радио).
    bool begin(void);
    bool present(void) const { return found; }

    // Один опрос: процент (0..100) и напряжение (мВ, целое).
    // Возвращает false, если чипа нет или чтение не удалось.
    bool poll(void);
    int percent(void) const { return pct; }
    int milliVolts(void) const { return mv; }
    // Скорость изменения заряда, %/час (полезно в поле: «садится быстро»).
    float percentPerHour(void) const { return rate; }
    // CRATE ответил в последнем опросе (иначе rate недостоверен).
    bool rateKnown(void) const { return rateOk; }

  private:
    GermesFuel() = default;
    bool read(uint8_t reg, uint16_t &out) const;

    bool found = false;
    int pct = -1;
    int mv = -1;
    float rate = 0.0f;
    bool rateOk = false;

    GermesFuel(const GermesFuel &) = delete;
    GermesFuel &operator=(const GermesFuel &) = delete;
};

#endif // GERMES_UI
