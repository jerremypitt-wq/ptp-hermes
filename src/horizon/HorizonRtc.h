#pragma once
#include "horizon_target.h"
// ПТК «Горизонт» - часы реального времени BM8563 (PCF8563-совместимые) на I2C 0x51.
//
// На CrowPanel Advance 5"/7" стоит BM8563 с батарейкой CR1220 (схема V1.5:
// U4 = BM8563EMA на общей шине IO15/IO16). Для ПТК «Горизонт» часов не было
// вообще: время шло от millis() и после выключения помечалось неточным.
// Для планшетника это неприемлемо (метки сообщений, время игры, расписание
// выходов), поэтому часы - полноценный источник времени:
//   - при старте время читается из RTC, флаг «неточно» не поднимается;
//   - раз в 15 с проверяем ход RTC, корректируем только при расхождении;
//   - синхронизация от мастера и ручная установка пишут в RTC сразу.
// Если чип не отвечает, всё работает по-старому (millis + /horizon.time).

#ifdef HORIZON_UI

#include <stdint.h>

class HorizonRtc
{
  public:
    static HorizonRtc &instance(void);

    // Найти чип на 0x51. false - RTC нет, работаем без RTC.
    bool begin(void);
    bool present(void) const { return found; }
    // Батарейка села/часы сбиты (VL-флаг в регистре 0x02).
    bool voltageLow(void) const { return vl; }

    // epoch UTC (секунды). 0 - не прочитать/значение недостоверно.
    uint32_t getEpoch(void) const;
    bool setEpoch(uint32_t epoch);

    // Тик: писать время в чип не чаще periodMs (по умолчанию 15 с).
    void tick(uint32_t nowMs, uint32_t epoch, uint32_t periodMs = 15000);

  private:
    HorizonRtc() = default;
    bool readRegs(uint8_t reg, uint8_t *buf, uint8_t len) const;
    bool writeRegs(uint8_t reg, const uint8_t *buf, uint8_t len);

    bool found = false;
    bool vl = false;
    uint32_t lastWriteMs = 0;
    uint32_t lastWritten = 0;

    HorizonRtc(const HorizonRtc &) = delete;
    HorizonRtc &operator=(const HorizonRtc &) = delete;
};

#endif // HORIZON_UI
