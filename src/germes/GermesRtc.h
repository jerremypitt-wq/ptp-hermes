#pragma once
#include "germes_target.h"
// ПТК «Гермес» - часы реального времени BM8563 (PCF8563-совместимые) на I2C 0x51.
//
// На CrowPanel Advance 5"/7" стоит BM8563 с батарейкой CR1220 (схема V1.5:
// U4 = BM8563EMA на общей шине IO15/IO16). Для ПТК «Гермес» часов не было
// вообще: время шло от millis() и после выключения помечалось неточным.
// Для планшетника это неприемлемо (метки сообщений, время игры, расписание
// выходов), поэтому часы - полноценный источник времени:
//   - при старте время читается из RTC, флаг «неточно» не поднимается;
//   - каждый тик UI (раз в 15 с, как и раньше) время пишется в RTC;
//   - синхронизация от мастера и ручная установка пишут в RTC сразу.
// Если чип не отвечает, всё работает по-старому (millis + /germes.time).

#ifdef GERMES_UI

#include <stdint.h>

class GermesRtc
{
  public:
    static GermesRtc &instance(void);

    // Найти чип на 0x51. false - RTC нет, работаем без RTC.
    bool begin(void);
    bool present(void) const { return found; }
    // Батарейка села/часы сбиты (VL-флаг в регистре 0x02).
    bool voltageLow(void) const { return vl; }

    // epoch UTC (секунды). 0 - не прочитать/значение недостоверно.
    uint32_t getEpoch(void);
    bool setEpoch(uint32_t epoch);

    // Тик: писать не чаще periodMs (15 с), кроме обнаруженной потери времени (VL).
    void tick(uint32_t nowMs, uint32_t epoch, uint32_t periodMs = 15000);

  private:
    GermesRtc() = default;
    bool readRegs(uint8_t reg, uint8_t *buf, uint8_t len) const;
    bool writeRegs(uint8_t reg, const uint8_t *buf, uint8_t len);

    bool found = false;
    bool vl = false;
    uint32_t lastWriteMs = 0;
    uint32_t lastCheckMs = 0;
    uint32_t lastWritten = 0;

    GermesRtc(const GermesRtc &) = delete;
    GermesRtc &operator=(const GermesRtc &) = delete;
};

#endif // GERMES_UI
