#include "horizon_target.h"
// ПТК «Горизонт» - драйвер сопроцессора STC8H1K28 (см. HorizonStc.h).
#ifdef HORIZON_UI

#include "horizon/HorizonStc.h"
#include "horizon/HorizonBacklight.h"
#include "util/ILog.h"

#if defined(ARDUINO_ARCH_ESP32) || defined(ARCH_ESP32)
#include <Arduino.h>
#endif
#include "horizon/HorizonI2cBus.h"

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
    return HorizonI2cBus::probe(addr);
}
} // namespace

HorizonStc &HorizonStc::instance(void)
{
    static HorizonStc stc;
    return stc;
}

bool HorizonStc::send(uint8_t cmd)
{
    if (!found)
        return false;
    if (HorizonI2cBus::write(kAddr, &cmd, 1)) return true;
    ILOG_ERROR("Horizon: STC command 0x%02X failed", cmd);
    return false;
}

bool HorizonStc::sendBrightness(uint8_t cmd)
{
    // Software dimming must not repeatedly rewrite the STC timer on slider events.
    // Only cache confirmed writes; sleep, family changes and begin invalidate it.
    if (horizonQuietBacklight() && lastBriCommand == cmd) return true;
    const bool ok = send(cmd);
    if (ok) lastBriCommand = cmd;
    return ok;
}

void HorizonStc::setAutoFamily(uint8_t mode)
{
    // 0 - авто, 1 - V1.1, 2 - V1.2+/V1.3+, 3 - без STC (V1.0)
    autoFam = mode;
}

bool HorizonStc::begin(void)
{
    // Шину уже поднял общий lgfx-backend, тач/RTC живут там же.
    lastBriCommand = 255;
    found = i2cAck(kAddr);
    if (!found) {
        // No ACK cannot identify the board revision. Never switch a V1.3
        // panel to GPIO8 audio just because its shared bus failed. Legacy
        // V1.0 GPIO mode requires an explicit stcFamily=3 configuration.
        fam = (autoFam == 3) ? FAMILY_GPIO : FAMILY_13;
        ILOG_WARN("Horizon: STC no ACK at 0x%02X; bus failure or board without STC (revision unknown)", kAddr);
        return false;
    }
    // Ручное переопределение из настроек (stcFamily) — раньше автоугадывания:
    // промах семейства = «команда 0» на чужой шкале, т.е. чёрный экран.
    if (autoFam != AUTO) {
        fam = (autoFam == 1) ? FAMILY_11 : (autoFam == 2) ? FAMILY_13 : FAMILY_GPIO;
        if (fam == FAMILY_GPIO) {
            ILOG_INFO("Horizon: STC отключён в настройках (V1.0, зуммер на GPIO8)");
            return false;
        }
        ILOG_INFO("Horizon: семейство STC задано вручную (stcFamily=%u)", (unsigned)autoFam);
        if (fam == FAMILY_13)
            sendBrightness(k13Max);
        else
            sendBrightness(k11Max);
        lastBri = 255;
        return true;
    }
    // ACK подтверждает адрес, но не версию протокола. AUTO использует
    // V1.2+/V1.3; V1.1 выбирается явной настройкой, без слепого перебора.
    ILOG_INFO("Horizon: STC8H1K28 найден (0x%02X), семейство команд V1.%s", kAddr,
              fam == FAMILY_13 ? "2+/3+" : "1");
    // Максимум яркости - первым делом: иначе панель остаётся тёмной.
    if (fam == FAMILY_13) {
        sendBrightness(k13Max);
        send(k13Touch); // разрешить тач (на некоторых ревизиях глушится)
    } else {
        sendBrightness(k11Max);
    }
    lastBri = 255;
    return true;
}

bool HorizonStc::touchResetCycle(uint8_t tries)
{
#if HORIZON_PANEL_RGB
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
        // Сброшен только GT911; шина остаётся у общего backend.
        // Контроллер принадлежит lgfx::i2c: не менять его через Wire.
        if (i2cAck(0x5D)) {
            ILOG_INFO("Horizon: GT911 поднялся после ресет-цикла (попытка %u)", (unsigned)(i + 1));
            return true;
        }
    }
    ILOG_ERROR("Horizon: GT911 не отвечает на 0x5D после %u ресет-циклов", (unsigned)tries);
    return false;
#else
    (void)tries;
    return true; // 3.5": тач сбрасывается пином RST, цикл не нужен
#endif
}

void HorizonStc::setFamily(Family f)
{
    lastBriCommand = 255;
    fam = f;
    if (found && fam != FAMILY_GPIO) {
        // Пере-инициализация после смены семейства: поднять подсветку.
        if (fam == FAMILY_13) {
            sendBrightness(k13Max);
            send(k13Touch);
        } else {
            sendBrightness(k11Max);
        }
        applyBrightness(lastBri);
    }
}

void HorizonStc::applyBrightness(uint8_t value255)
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
        // Quiet5: leave STC PWM at constant maximum; UI dims RGB pixels.
        if (horizonQuietBacklight() && value255 != 0) cmd = k13Max;
        sendBrightness(cmd);
    } else {
        // V1.1: 6 уровней 0x10 (макс) .. 0x06, 0x05 - выкл.
        uint8_t cmd;
        if (value255 == 0) {
            cmd = k11Off;
        } else {
            uint8_t step = (uint8_t)((uint32_t)(255 - value255) * 10u / 255u); // 0..10
            cmd = (uint8_t)(k11Max - (step > 9 ? 9 : step));
        }
        if (horizonQuietBacklight() && value255 != 0) cmd = k11Max;
        sendBrightness(cmd);
    }
    lastBri = value255;
}

void HorizonStc::setBrightness(uint8_t percent255)
{
    applyBrightness(percent255);
}

void HorizonStc::backlight(bool on)
{
    // applyBrightness запоминает переданный уровень. При временном гашении
    // нельзя дать ему перезаписать выбранную яркость нулём: иначе следующая
    // команда включения снова отправит STC выключение вместо восстановления.
    const uint8_t saved = lastBri;
    applyBrightness(on ? saved : 0);
    lastBri = saved;
}

void HorizonStc::buzzer(bool on)
{
    if (!found || fam == FAMILY_GPIO)
        return; // V1.0: зуммером владеет GPIO8, см. HorizonSound
    // OFF не подавляется кэшем: после загрузки реальное состояние STC
    // неизвестно, а неудавшуюся I2C-команду нужно разрешить повторить.
    const bool sent = send(fam == FAMILY_13 ? (on ? k13BuzzOn : k13BuzzOff)
                                           : (on ? k11BuzzOn : k11BuzzOff));
    if (sent) buzzOn = on;
}

void HorizonStc::beep(uint16_t ms)
{
    buzzer(true);
    beepUntil = (uint32_t)millis() + ms;
}

void HorizonStc::tick(uint32_t nowMs)
{
    if (buzzOn && (int32_t)(nowMs - beepUntil) >= 0) {
        buzzer(false);
    }
}

void HorizonStc::amp(bool on)
{
    if (!found || fam == FAMILY_GPIO)
        return;
    if (fam == FAMILY_13)
        send(on ? k13AmpOn : k13AmpOff);
    else
        send(on ? k11AmpOn : k11AmpOff);
}

#endif // HORIZON_UI
