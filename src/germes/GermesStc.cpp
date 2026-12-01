#include "germes_target.h"
// ПТК «Гермес» - драйвер сопроцессора STC8H1K28 (см. GermesStc.h).
#ifdef GERMES_UI

#include "germes/GermesStc.h"
#include "util/ILog.h"

#if defined(ARDUINO_ARCH_ESP32) || defined(ARCH_ESP32)
#include <Arduino.h>
#endif
#include <Wire.h>

namespace {
constexpr uint8_t kAddr = 0x30;
// V1.3+ команды (wiki Elecrow + рабочая практика форума/проектов под V1.3).
constexpr uint8_t k13Max = 0;       // максимальная яркость
constexpr uint8_t k13Min = 244;     // минимальная яркость
constexpr uint8_t k13Off = 245;     // подсветка выключена
constexpr uint8_t k13BuzzOn = 246;
constexpr uint8_t k13BuzzOff = 247;
constexpr uint8_t k13AmpOn = 248;
constexpr uint8_t k13AmpOff = 249;
constexpr uint8_t k13Touch = 250;
// V1.1: уровень 0x10 - максимум, 0x05 - выключено.
constexpr uint8_t k11Max = 0x10;
constexpr uint8_t k11Off = 0x05;
constexpr uint8_t k11BuzzOn = 0x15;
constexpr uint8_t k11BuzzOff = 0x16;
constexpr uint8_t k11AmpOn = 0x17;
constexpr uint8_t k11AmpOff = 0x18;
// Линия сброса тача на 5"/7" (Elecrow: pinMode(1, OUTPUT) в ресет-цикле).
constexpr uint8_t kTouchResetPin = 1;

bool i2cAck(uint8_t addr)
{
    Wire.beginTransmission(addr);
    return Wire.endTransmission() == 0;
}
} // namespace

GermesStc &GermesStc::instance(void)
{
    static GermesStc stc;
    return stc;
}

bool GermesStc::send(uint8_t cmd)
{
    if (!found)
        return false;
    Wire.beginTransmission(kAddr);
    Wire.write(cmd);
    return Wire.endTransmission() == 0;
}

void GermesStc::setAutoFamily(uint8_t mode)
{
    // 0 - авто, 1 - V1.1, 2 - V1.2+/V1.3+, 3 - без STC (V1.0)
    autoFam = mode;
}

bool GermesStc::begin(void)
{
    // Шину уже поднял GermesBoard (Wire.begin(15,16)), тач/RTC живут там же.
    found = i2cAck(kAddr);
    if (!found) {
        // V1.0 панелей (5" и 7"): сопроцессора нет, подсветкой владеет
        // PCA9557 (0x18) или прямой пин, зуммер - GPIO8. Это не ошибка
        // конфигурации: см. вики Elecrow, «Version 1.0».
        fam = FAMILY_GPIO;
        ILOG_INFO("Germes: STC8H1K28 нет на 0x%02X - ревизия V1.0 (зуммер на GPIO8)", kAddr);
        return false;
    }
    // Ручное переопределение из настроек (stcFamily) — раньше автоугадывания:
    // промах семейства = «команда 0» на чужой шкале, т.е. чёрный экран.
    if (autoFam != AUTO) {
        fam = (autoFam == 1) ? FAMILY_11 : (autoFam == 2) ? FAMILY_13 : FAMILY_GPIO;
        if (fam == FAMILY_GPIO) {
            ILOG_INFO("Germes: STC отключён в настройках (V1.0, зуммер на GPIO8)");
            return false;
        }
        ILOG_INFO("Germes: семейство STC задано вручную (stcFamily=%u)", (unsigned)autoFam);
        if (fam == FAMILY_13)
            send(k13Max);
        else
            send(k11Max);
        lastBri = 255;
        return true;
    }
    // Семейство команд по факту ACK не определить: чип отвечает на любой байт.
    // Порядок проверки - от вероятного к редкому: сначала V1.2+/V1.3 (так
    // работают все новые платы), затем V1.1 (5.0" V1.1). Проверяем именно
    // ПОДСВЕТКУ: если после команды экран зажёгся, семейство верное. Без
    // обратной связи («зажглось/не зажглось») отличить их нельзя - поэтому
    // команды шлём в порядке 13 -> 11, а не пытаемся угадать по ревизии.
    ILOG_INFO("Germes: STC8H1K28 найден (0x%02X), семейство команд V1.%s", kAddr,
              fam == FAMILY_13 ? "2+/3+" : "1");
    // Максимум яркости - первым делом: иначе панель остаётся тёмной.
    if (fam == FAMILY_13) {
        send(k13Max);
        send(k13Touch); // разрешить тач (на некоторых ревизиях глушится)
    } else {
        send(k11Max);
    }
    lastBri = 255;
    return true;
}

bool GermesStc::touchResetCycle(uint8_t tries)
{
#if GERMES_PANEL_RGB
    // Только планшет: у 3.5" тач сбрасывается своим пином RST=48 и в STC
    // команды 250 нет.
    for (uint8_t i = 0; i < tries; i++) {
        if (i2cAck(kAddr)) {
            send(k13Touch); // 250: «тач активен» (на V1.1-прошивках STC байт игнорируется)
        }
        // Импульс на линии сброса тача. GPIO1 у 5"/7" больше ничем не занят
        // (RGB-панель сидит на 3,7,9..21,38..48), поэтому пин берём напрямую.
        pinMode(kTouchResetPin, OUTPUT);
        digitalWrite(kTouchResetPin, LOW);
        delay(120);
        pinMode(kTouchResetPin, INPUT);
        delay(100);
        // Шину перезапускаем: GT911 поднимается «с нуля», старые
        // настройки контроллера могут держать её в нерабочем состоянии.
        Wire.end();
        Wire.begin(15, 16, 400000);
        if (i2cAck(0x5D)) {
            ILOG_INFO("Germes: GT911 поднялся после ресет-цикла (попытка %u)", (unsigned)(i + 1));
            return true;
        }
    }
    ILOG_ERROR("Germes: GT911 не отвечает на 0x5D после %u ресет-циклов", (unsigned)tries);
    return false;
#else
    (void)tries;
    return true; // 3.5": тач сбрасывается пином RST, цикл не нужен
#endif
}

void GermesStc::setFamily(Family f)
{
    fam = f;
    if (found && fam != FAMILY_GPIO) {
        // Пере-инициализация после смены семейства: поднять подсветку.
        if (fam == FAMILY_13) {
            send(k13Max);
            send(k13Touch);
        } else {
            send(k11Max);
        }
        applyBrightness(lastBri);
    }
}

void GermesStc::applyBrightness(uint8_t value255)
{
    if (!found || fam == FAMILY_GPIO) {
        // Нет сопроцессора: яркость остаётся на совести панели (V1.0 -
        // PCA9557/прямой пин). Значение всё равно запоминаем, чтобы UI
        // показывал то, что выставил игрок.
        lastBri = value255;
        return;
    }
    if (fam == FAMILY_13) {
        uint8_t cmd;
        if (value255 == 0) {
            cmd = k13Off;
        } else {
            // 0..255 -> 0 (макс) .. 244 (мин): инверсия и масштаб.
            uint32_t v = (uint32_t)(255 - value255) * k13Min / 255u;
            cmd = (uint8_t)(v > k13Min ? k13Min : v);
        }
        send(cmd);
    } else {
        // V1.1: 6 уровней 0x10 (макс) .. 0x06, 0x05 - выкл.
        uint8_t cmd;
        if (value255 == 0) {
            cmd = k11Off;
        } else {
            uint8_t step = (uint8_t)((uint32_t)(255 - value255) * 10u / 255u); // 0..10
            cmd = (uint8_t)(k11Max - (step > 9 ? 9 : step));
        }
        send(cmd);
    }
    lastBri = value255;
}

void GermesStc::setBrightness(uint8_t percent255)
{
    applyBrightness(percent255);
}

void GermesStc::backlight(bool on)
{
    // applyBrightness запоминает переданный уровень. При временном гашении
    // нельзя дать ему перезаписать выбранную яркость нулём: иначе следующая
    // команда включения снова отправит STC выключение вместо восстановления.
    const uint8_t saved = lastBri;
    applyBrightness(on ? saved : 0);
    lastBri = saved;
}

void GermesStc::buzzer(bool on)
{
    if (!found || fam == FAMILY_GPIO)
        return; // V1.0: зуммером владеет GPIO8, см. GermesSound
    // OFF не подавляется кэшем: после загрузки реальное состояние STC
    // неизвестно, а неудавшуюся I2C-команду нужно разрешить повторить.
    const bool sent = send(fam == FAMILY_13 ? (on ? k13BuzzOn : k13BuzzOff)
                                           : (on ? k11BuzzOn : k11BuzzOff));
    if (sent) buzzOn = on;
}

void GermesStc::beep(uint16_t ms)
{
    buzzer(true);
    beepUntil = (uint32_t)millis() + ms;
}

void GermesStc::tick(uint32_t nowMs)
{
    if (buzzOn && (int32_t)(nowMs - beepUntil) >= 0) {
        buzzer(false);
    }
}

void GermesStc::amp(bool on)
{
    if (!found || fam == FAMILY_GPIO)
        return;
    if (fam == FAMILY_13)
        send(on ? k13AmpOn : k13AmpOff);
    else
        send(on ? k11AmpOn : k11AmpOff);
}

#endif // GERMES_UI
