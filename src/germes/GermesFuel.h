#pragma once
#include "germes_target.h"
// ПТК «Гермес» - топливомер MAX17048/MAX17049 на свободном I2C-разъёме J13.
//
// Почему отдельный чип, а не делитель как на 3.5": на CrowPanel Advance 5"/7"
// GPIO17/18 заняты линиями RGB-панели, а разъёма J15 (с которого на 3.5"
// снимался VBAT) здесь нет - он стал разъёмом динамика. Прямого АЦП-канала
// на батарею у ESP32 не осталось: TP4059 отдаёт только CHRG/DONE, и те
// заведены в STC8H1K28 (P1.4/P1.3), а не в ESP32.
//
// Штатный путь получить заряд - телеметрия Meshtastic от собственного радио
// (она приходит сама). Но в поле планшетник часто работает без эфира, а
// «сколько осталось» командиру нужно всегда. Поэтому:
//   - если на J13 припаян MAX17048 (0x36) - берём точные % и мВ с него;
//   - иначе показываем телеметрию радио, а без радио - «--».
// Адрес 0x36 не конфликтует с тачем (0x5D), STC (0x30) и RTC (0x51).
//
// ШИНА: MAX17048 висит на той же шине, что тач, STC и RTC (SDA15/SCL16),
// и опрашивается транзакциями LovyanGFX, а не своим Wire() - см. GermesI2cBus.h.
// Отдельный владелец шины ломает тач (опыт ПДА «Горизонт», 1.15.2).
// На 5"/7" P4 (будущая плата) MAX переезжает на внешний I2C-разъём 45/46.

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
