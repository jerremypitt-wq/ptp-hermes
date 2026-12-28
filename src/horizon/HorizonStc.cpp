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
constexpr uint8_t k13AmpOff = 249;
constexpr uint8_t k13Touch = 250;
// V1.1: уровень 0x10 - максимум, 0x05 - выключено.
constexpr uint8_t k11Max = 0x10;
constexpr uint8_t k11Off = 0x05;
constexpr uint8_t k11BuzzOn = 0x15;
constexpr uint8_t k11BuzzOff = 0x16;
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
    // Only a real write confirms recovery. Do not retry for cached slider
    // events or duplicate scheduled attempts on the same tick.
    if (ok && ((ampOff.pending && !ampOff.left) || (buzzOff.pending && !buzzOff.left)))
        retryAudioOff(true);
    // A timeout may mean a lost ACK. A subsequent ON must not be suppressed.
    lastBriCommand = ok ? cmd : 255;
    return ok;
}

void HorizonStc::setAutoFamily(uint8_t mode)
{
    // 0 - авто, 1 - V1.1, 2 - V1.2+/V1.3+, 3 - без STC (V1.0)
    autoFam = mode;
}

bool HorizonStc::begin(void)
{
    // An ACK identifies the address, never the command set. Only an
    // explicit legacy setting may redirect audio to GPIO8.
    fam = autoFam == 3 ? FAMILY_GPIO : (autoFam == 1 ? FAMILY_11 : FAMILY_13);
    lastBriCommand = 255;
    enabled = true;
    rampLevel = 0;
    found = false;
    if (fam == FAMILY_GPIO) {
        ampOff = buzzOff = brightnessRetry = {};
        return false;
    }
    found = i2cAck(kAddr);
    if (!found)
        ILOG_WARN("Horizon: STC no ACK at 0x%02X", kAddr);
    // Initial default is 255. A second boot probe must preserve the value
    // already selected by the display driver.
    setBrightness(lastBri);
    return found;
}

bool HorizonStc::touchResetCycle(uint8_t tries)
{
#if HORIZON_PANEL_RGB
    // Только планшет: у 3.5" тач сбрасывается своим пином RST=48 и в STC
    // команды 250 нет.
    for (uint8_t i = 0; i < tries; i++) {
        // This is the only touch-enable path. Do not send STC commands
        // in GPIO mode or treat an earlier failed probe as permanent.
        if (fam == FAMILY_13) {
            if (!found) found = i2cAck(kAddr);
            if (found) send(k13Touch);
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

bool HorizonStc::applyBrightness(uint8_t value255)
{
    if (fam == FAMILY_GPIO) return true; // logical only in explicit legacy mode
    if (!found) return false;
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
        return sendBrightness(cmd);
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
        return sendBrightness(cmd);
    }
}

void HorizonStc::setBrightness(uint8_t percent255)
{
    rampLevel = 0;
    lastBri = percent255;
    if (!enabled) return;
    if (!found && fam != FAMILY_GPIO && brightnessRetry.pending && !brightnessRetry.left)
        found = i2cAck(kAddr);
    brightnessRetry.start(applyBrightness(percent255));
}

bool HorizonStc::backlight(bool on)
{
    // Keep user brightness independent of temporary power state.
    rampLevel = 0;
    enabled = false;
    brightnessRetry = {}; // panel sleep/wake has its own retry budget
    // A missing ACK at boot may have been transient. Do not rerun begin(),
    // which would light the panel at maximum brightness during sleep.
    if (!found && fam != FAMILY_GPIO) found = i2cAck(kAddr);
    // A reset may leave the STC sounding while its bus is unavailable.
    // After bounded retries, piggyback one more OFF on explicit panel I/O.
    if (found) retryAudioOff();
#if defined(HORIZON_PANEL_50) && defined(HORIZON_STC_PWM_DIMMING)
    // Only the hardware PWM variant. Don't block input or radio during wake.
    if (on && found && fam == FAMILY_13 && lastBri > 32) {
        if (!applyBrightness(32)) return false;
        rampLevel = 32;
        rampAt = millis() + 40u;
        rampFailures = 0;
        enabled = true;
        return true;
    }
#endif
    if (!applyBrightness(on ? lastBri : 0)) return false;
    enabled = on;
    return true;
}

void HorizonStc::Retry::start(bool ok)
{
    recoveryTried = false;
    pending = !ok;
    left = ok ? 0 : 3;
    if (!ok) next = millis() + 50u;
}

void HorizonStc::Retry::finish(bool ok, uint32_t now)
{
    if (ok) {
        *this = {};
    } else if (left) {
        --left;
        next = now + (left == 2 ? 200u : 800u);
    }
}

void HorizonStc::disableAmplifier()
{
    if (fam == FAMILY_GPIO) return;
    ampOff.start(send(fam == FAMILY_13 ? k13AmpOff : k11AmpOff));
    if (ampOff.pending) lastBriCommand = 255;
}

void HorizonStc::buzzer(bool on)
{
    if (fam == FAMILY_GPIO) return;
    if (!on) {
        buzzOff.start(send(fam == FAMILY_13 ? k13BuzzOff : k11BuzzOff));
        if (buzzOff.pending) lastBriCommand = 255;
    } else if (send(fam == FAMILY_13 ? k13BuzzOn : k11BuzzOn)) {
        buzzOff = {};
    }
}

void HorizonStc::retryAudioOff(bool recovered)
{
    // One extra chance on explicit panel I/O after exhausting the timed
    // retries. Do not restart the background budget on a persistent fault.
    const auto attempt = [this, recovered](Retry &off, uint8_t cmd) {
        if (!off.pending || (recovered && (off.left || off.recoveryTried))) return;
        off.recoveryTried = true;
        if (send(cmd)) off = {};
    };
    attempt(ampOff, fam == FAMILY_13 ? k13AmpOff : k11AmpOff);
    attempt(buzzOff, fam == FAMILY_13 ? k13BuzzOff : k11BuzzOff);
}

void HorizonStc::tick(uint32_t nowMs)
{
    const bool ampDue = ampOff.due(nowMs);
    const bool buzzDue = buzzOff.due(nowMs);
    const bool brightnessDue = brightnessRetry.due(nowMs);
    if (!found && (ampDue || buzzDue || brightnessDue)) found = i2cAck(kAddr);
    if (ampDue) ampOff.finish(send(fam == FAMILY_13 ? k13AmpOff : k11AmpOff), nowMs);
    if (brightnessDue) brightnessRetry.finish(applyBrightness(lastBri), nowMs);
    if (buzzDue) buzzOff.finish(send(fam == FAMILY_13 ? k13BuzzOff : k11BuzzOff), nowMs);
#if defined(HORIZON_PANEL_50) && defined(HORIZON_STC_PWM_DIMMING)
    if (rampLevel && int32_t(nowMs - rampAt) >= 0) {
        // At most one step per tick. OFF and manual brightness cancel the ramp.
        const uint8_t next = lastBri - rampLevel > 48 ? rampLevel + 48 : lastBri;
        if (applyBrightness(next)) {
            rampLevel = next < lastBri ? next : 0;
            rampFailures = 0;
            rampAt = nowMs + 40u;
        } else {
            if (++rampFailures >= 3) rampLevel = 0;
            rampAt = nowMs + 100u;
        }
    }
#endif
}

#endif // HORIZON_UI
