#pragma once
#include "horizon_target.h"
// ПТК «Горизонт» - сопроцессор STC8H1K28 (I2C 0x30) на CrowPanel Advance 5"/7".
//
// Зачем он нужен: на ревизиях V1.2+ подсветка, зуммер, усилитель и сброс
// тача уехали с GPIO ESP32 в отдельный микроконтроллер. Без него панель
// светит чёрным, зуммер молчит, а GT911 не сбрасывается. Прямых GPIO у
// ESP32 для этих цепей нет - только команды по I2C.
//
// Протокол (сверено с wiki Elecrow «Version update points» 5.0" и 7.0",
// схемой V1.5, где STC сидит на IO15/IO16 вместе с тачем, RTC и J13).
//
// ВАЖНО: у 5" и 7" НУМЕРАЦИЯ РЕВИЗИЙ РАЗНАЯ, хотя железо делает одно и то же.
// Сверено по вики Elecrow (октябрь 2026):
//   5.0" : V1.0 - PCA9557 (подсветка) + GPIO8 (зуммер);
//          V1.1 - STC, яркость 0x05(выкл)…0x10(макс), зуммер 0x15/0x16,
//                 усилитель 0x17/0x18;
//          V1.2+ - STC, яркость 0(макс)…244(мин), 245 выкл, зуммер 246/247,
//                 усилитель 248/249.
//   7.0" : V1.0 - PCA9557 + GPIO8;  V1.2 - STC в схеме «0x05…0x10» и
//          зуммер уже 246/247 (вики описывает так);  V1.3+ - шкала 0…244.
//          V1.4/V1.5 - только кнопки/шелкография, протокол как у 1.3.
//
// Наш выбор для новых плат (V1.3+/V1.2 5") - FAMILY_13; если панель не
// требует V1.1, FAMILY_11 задаётся явно в настройках без перебора. Ошибиться дорого: на чужой
// команде панель просто не отреагирует, но и это выглядит как «подсветка
// не зажглась». ACK не определяет семейство; AUTO использует V1.2+/V1.3.
//
// Все команды — один байт без номера регистра. I2C принадлежит общему
// LGFX backend; этот драйвер не вызывает Wire.begin/end.

#ifdef HORIZON_UI

#include <stdint.h>

class HorizonStc
{
  public:
    enum Family : uint8_t {
        FAMILY_13 = 0, // V1.2+/V1.3+: 0..244 яркость, 245 off, 246/247 buzzer, 248/249 amp
        FAMILY_11 = 1, // V1.1 (5.0"): 0x05..0x10 яркость, 0x15/0x16 buzzer, 0x17/0x18 amp
        FAMILY_GPIO = 2, // V1.0 обеих панелей: зуммер НЕ через STC, а на GPIO8
    };

    static HorizonStc &instance(void);

    // Ресет-цикл тача GT911 — ОБЯЗАТЕЛЬНО до создания драйвера панели.
    //
    // Elecrow в официальном уроке (4.3/5.0/7.0 PlatformIO, LVGL_Light_Control)
    // делает так: в цикле, пока на шине нет 0x30 И 0x5D, шлёт в STC байт 250
    // и дёргает GPIO1 (pinMode(1,OUTPUT) -> LOW -> 120 мс -> INPUT -> 100 мс).
    // Без этого GT911 после холодного старта не отвечает - экран светится,
    // а тач «мёртвый». Порядок нельзя менять: сначала 250 (разрешение работы
    // тача в FAMILY_13), потом импульс и сканирование без перезапуска шины.
    // В FAMILY_11 и GPIO отправку 250 пропускаем.
    // Возвращает true, если 0x5D найдётся на шине.
    bool touchResetCycle(uint8_t tries = 5);

    // Инициализация проверяет ACK на 0x30 и применяет целевую яркость. ACK не
    // определяет семейство: AUTO использует V1.2+/V1.3, override — настройку.
    // Если 0x30 молчит, не считаем это определением ревизии. GPIO8
    // разрешён только явным legacy stcFamily=3 (см. HorizonSound).
    // При отсутствии ACK остаёмся на выбранном протоколе. Режим
    // без STC допустим только при явном выборе stcFamily=3.
    bool begin(void);
    // Предпочтение из настроек (HorizonConfig::stcFamily): 0 - авто,
    // 1 - FAMILY_11, 2 - FAMILY_13, 3 - FAMILY_GPIO. Вызывать ДО begin().
    void setAutoFamily(uint8_t mode);
    bool present(void) const { return found; }
    Family family(void) const { return fam; }

    // Яркость 0..255 -> шкала STC. 0 = выключить подсветку.
    void setBrightness(uint8_t percent255);
    uint8_t brightness(void) const { return lastBri; }

    // Подсветка физически (экран «спит», но прибор продолжает жить).
    bool backlight(bool on);

    // Пассивный пьезо-зуммер за STC: включаем/выключаем, длительность
    // выдерживает вызывающий (tone() тут недоступен - пина нет).
    void buzzer(bool on);
    void tick(uint32_t nowMs);
    bool needsTick() const { return buzzOff.left || ampOff.left || brightnessRetry.left || rampLevel; }
    void disableAmplifier();

  private:
    // Independent deadlines. A new tone cancels only its own pending OFF.
    struct Retry {
        uint32_t next = 0;
        uint8_t left = 0;
        bool pending = false, recoveryTried = false;
        bool due(uint32_t now) const { return left && int32_t(now - next) >= 0; }
        void start(bool ok);
        void finish(bool ok, uint32_t now);
    };
    void retryAudioOff(bool recovered = false);
    HorizonStc() = default;
    bool send(uint8_t cmd);
    bool sendBrightness(uint8_t cmd);
    bool applyBrightness(uint8_t value255);

    bool found = false;
    Family fam = FAMILY_13;
    // Режим из настроек: AUTO — V1.2+/V1.3 по умолчанию (ACK не определяет протокол).
    static constexpr uint8_t AUTO = 0;
    uint8_t autoFam = AUTO;
    bool enabled = true;
    uint8_t lastBri = 255;
    uint8_t lastBriCommand = 255; // unknown, not a valid brightness command
    Retry buzzOff, ampOff, brightnessRetry;
    uint8_t rampLevel = 0;
#if defined(HORIZON_PANEL_50) && defined(HORIZON_STC_PWM_DIMMING)
    uint8_t rampFailures = 0;
    uint32_t rampAt = 0;
#endif

    HorizonStc(const HorizonStc &) = delete;
    HorizonStc &operator=(const HorizonStc &) = delete;
};

#endif // HORIZON_UI
