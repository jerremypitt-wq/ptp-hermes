#include "germes_target.h"
// ПТП «Гермес» - драйвер сопроцессора STC8H1K28 (см. GermesStc.h).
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

bool GermesStc::begin(void)
{
    // Шину уже поднял GermesBoard (Wire.begin(15,16)), тач/RTC живут там же.
    found = i2cAck(kAddr);
    if (!found) {
        ILOG_ERROR("Germes: STC8H1K28 не отвечает на 0x%02X (нет подсветки/зуммера)", kAddr);
        return false;
    }
    ILOG_INFO("Germes: STC8H1K28 найден (0x%02X), семейство команд V1.%s", kAddr,
              fam == FAMILY_13 ? "3+" : "1");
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

void GermesStc::setFamily(Family f)
{
    fam = f;
    if (found) {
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
    if (!found) {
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
    applyBrightness(on ? lastBri : 0);
}

void GermesStc::buzzer(bool on)
{
    if (!found || buzzOn == on)
        return;
    buzzOn = on;
    if (fam == FAMILY_13)
        send(on ? k13BuzzOn : k13BuzzOff);
    else
        send(on ? k11BuzzOn : k11BuzzOff);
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
    if (!found)
        return;
    if (fam == FAMILY_13)
        send(on ? k13AmpOn : k13AmpOff);
    else
        send(on ? k11AmpOn : k11AmpOff);
}

#endif // GERMES_UI
