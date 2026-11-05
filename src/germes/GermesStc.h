#pragma once
#include "germes_target.h"
// ПТП «Гермес» - сопроцессор STC8H1K28 (I2C 0x30) на CrowPanel Advance 5"/7".
//
// Зачем он нужен: на ревизиях V1.2+ подсветка, зуммер, усилитель и сброс
// тача уехали с GPIO ESP32 в отдельный микроконтроллер. Без него панель
// светит чёрным, зуммер молчит, а GT911 не сбрасывается. Прямых GPIO у
// ESP32 для этих цепей нет - только команды по I2C.
//
// Протокол (сверено с wiki Elecrow «Version update points» и схемой V1.5,
// где STC сидит на IO15/IO16 вместе с тачем, RTC и разъёмом J13):
//   V1.1 (5" V1.0/V1.1, 7" V1.0):  0x05 выкл ... 0x10 макс (сначала 0x10!),
//                                  0x15/0x16 зуммер, 0x17/0x18 усилитель.
//   V1.2:                          яркость 0 (макс) ... 245 (выкл).
//   V1.3+ (наш случай):            0 (макс) ... 244 (мин), 245 выкл подсветку,
//                                  246/247 зуммер вкл/выкл, 248/249 усилитель,
//                                  250 - команда «тач активен».
// В прошивке есть переключатель семейства команд: если панель не отвечает
// на V1.3 (или ревизия старая), включается V1.1-режим из настроек.
//
// Все команды - ОДИН байт в регистр устройства, без номера регистра.
// I2C-шину держим снаружи (та же шина у тача и RTC): драйвер только
// формирует байты, а Wire.begin делает GermesBoard.

#ifdef GERMES_UI

#include <stdint.h>

class GermesStc
{
  public:
    enum Family : uint8_t {
        FAMILY_13 = 0, // V1.3+: 0..244 яркость, 245 off, 246/247 buzzer, 248/249 amp, 250 touch
        FAMILY_11 = 1, // V1.1: 0x10..0x05 яркость, 0x15/0x16 buzzer, 0x17/0x18 amp
    };

    static GermesStc &instance(void);

    // Инициализация: перебирает 0x30 на шине, определяет семейство команд
    // (по факту ACK, а не по ревизии платы), поднимает подсветку на максимум.
    // Возвращает false, если сопроцессор не отвечает вообще (тогда включаем
    // режим «без STC»: подсветка остаётся той, что поднял загрузчик, а
    // яркость в настройках работает как программное затемнение).
    bool begin(void);
    bool present(void) const { return found; }
    Family family(void) const { return fam; }
    void setFamily(Family f);

    // Яркость 0..255 -> шкала STC. 0 = выключить подсветку.
    void setBrightness(uint8_t percent255);
    uint8_t brightness(void) const { return lastBri; }

    // Подсветка физически (экран «спит», но прибор продолжает жить).
    void backlight(bool on);

    // Пассивный пьезо-зуммер за STC: включаем/выключаем, длительность
    // выдерживает вызывающий (tone() тут недоступен - пина нет).
    void buzzer(bool on);
    void beep(uint16_t ms);
    void tick(uint32_t nowMs); // гасит зуммер по времени (из task_handler)

    // Усилитель NS4168 на плате (J15) - для будущего голосового канала.
    void amp(bool on);

  private:
    GermesStc() = default;
    bool send(uint8_t cmd);
    void applyBrightness(uint8_t value255);

    bool found = false;
    Family fam = FAMILY_13;
    uint8_t lastBri = 255;
    uint32_t beepUntil = 0;
    bool buzzOn = false;

    GermesStc(const GermesStc &) = delete;
    GermesStc &operator=(const GermesStc &) = delete;
};

#endif // GERMES_UI
