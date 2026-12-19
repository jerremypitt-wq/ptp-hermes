#include "horizon_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Горизонт» - звук уведомлений.
//
// Два разных пути, потому что железо разное:
//   3.5"           - пассивный пьезо на GPIO8 ESP32: tone()/noTone();
//   5"/7" V1.2+    - зуммером владеет STC8H1K28 (пина у ESP32 нет), мелодия
//                    сводится к последовательности вкл/выкл команды в 0x30;
//   5"/7" V1.0     - зуммер тоже на GPIO8 (вики Elecrow: «BUZZER IO8»), а
//                    STC ещё нет. Требуется явный legacy stcFamily=3;
//                    молчание I2C не разрешает автоматически включать GPIO8.
//
// Отсюда контракт мелодии: набор шагов {частота, мс}, где частота 0 - пауза.
// На планшете частота не передаётся (STC пищалка однотонная), но ритм
// сохраняется - «ди-ди-даа» узнаётся и там, и там; различать наборы
// (тройной/двойной/одиночный) по ритму можно на обеих платах.
#ifdef HORIZON_UI

#include "horizon/HorizonSound.h"
#include "horizon/HorizonConfig.h"
#include "horizon/HorizonStc.h"

#if defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
#include <Arduino.h>
#endif

namespace {
// Зуммер CrowPanel Advance 3.5 (B1) на GPIO8 через Q4, активный HIGH.
// На 5"/7" этот пин не используется: зуммером владеет STC (см. шапку файла).
constexpr uint8_t kBeepPin = 8;

// Мелодии наборов [набор][MESSAGE/DIRECT]: {частота Гц, мс}, {0,0} - конец.
// «Тройной»: два низких (Соль2, 784 Гц) + высокий на уровне одиночного
// (Соль3, 1568 Гц). Паузы короткие (30 мс) - стучит, а не тянет.
const HorizonSound::ToneStep kSetTripleMsg[] = {
    {784, 100}, {0, 30}, {784, 100}, {0, 30}, {1568, 150}, {0, 0}};
const HorizonSound::ToneStep kSetTripleDm[] = {
    {784, 90}, {0, 30}, {784, 90}, {0, 30}, {1568, 120}, {0, 0}};
// «Двойной»: та же высота, что у одиночного (1568 Гц), пауза короткая.
const HorizonSound::ToneStep kSetDoubleMsg[] = {{1568, 100}, {0, 30}, {1568, 100}, {0, 0}};
const HorizonSound::ToneStep kSetDoubleDm[] = {
    {1568, 90}, {0, 30}, {1568, 90}, {0, 30}, {1568, 140}, {0, 0}};
const HorizonSound::ToneStep kSetSingleMsg[] = {{1568, 200}, {0, 0}};
const HorizonSound::ToneStep kSetSingleDm[] = {{1568, 110}, {0, 0}};
const HorizonSound::ToneStep *const kSets[HorizonSound::kSetCount][2] = {
    {kSetTripleMsg, kSetTripleDm}, {kSetDoubleMsg, kSetDoubleDm}, {kSetSingleMsg, kSetSingleDm}};

#if defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
// Зуммер на пине ESP32 нужен и 3.5" (всегда), и 5"/7" ревизии V1.0
// (там STC ещё нет и зуммер висит на GPIO8 - вики Elecrow, «Version 1.0»).
bool gmUseGpioBuzzer(void)
{
#if HORIZON_PANEL_RGB
    return HorizonStc::instance().family() == HorizonStc::FAMILY_GPIO;
#else
    return true;
#endif
}
#endif

void gmToneOn(uint16_t freq)
{
#if HORIZON_PANEL_RGB
    if (!gmUseGpioBuzzer()) {
        // Планшет V1.2+: зуммер за STC (команда 246), частота не передаётся.
        HorizonStc::instance().buzzer(true);
        return;
    }
#endif
#if defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
    tone(kBeepPin, freq);
#else
    (void)freq;
#endif
}

void gmToneOff(void)
{
#if HORIZON_PANEL_RGB
    if (!gmUseGpioBuzzer()) {
        HorizonStc::instance().buzzer(false);
        return;
    }
#endif
#if defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
    noTone(kBeepPin);
#endif
}

void gmApplyStep(const HorizonSound::ToneStep &st)
{
    if (st.freq > 0)
        gmToneOn(st.freq);
    else
        gmToneOff();
}
} // namespace

HorizonSound &HorizonSound::instance(void)
{
    static HorizonSound s;
    return s;
}

void HorizonSound::init(void)
{
    // Оба пути глушим всегда: лишняя команда стоит один байт по I2C, а
    // «пищит при загрузке» - реальный сценарий после сброса, когда состояние
    // сопроцессора (или пина) неизвестно.
#if HORIZON_PANEL_RGB
    HorizonStc::instance().buzzer(false);
#endif
#if defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
    if (gmUseGpioBuzzer()) {
        pinMode(kBeepPin, OUTPUT);
        digitalWrite(kBeepPin, LOW);
    }
#endif
    steps = nullptr;
    pos = 0;
}

void HorizonSound::stop(void)
{
    steps = nullptr;
    pos = 0;
    gmToneOff();
}

void HorizonSound::play(Pattern p)
{
    if (HorizonConfig::instance().silent)
        return; // бесшумный режим: ни звука
    uint8_t s = HorizonConfig::instance().soundSet;
    if (s >= kSetCount)
        s = 0;
    steps = kSets[s][p == DIRECT ? 1 : 0];
    pos = 0;
    stepUntil = millis() + steps[0].ms;
    gmApplyStep(steps[0]);
}

void HorizonSound::tick(void)
{
    if (HorizonConfig::instance().silent) {
        if (steps) stop();
        return;
    }
    if (!steps)
        return;
    uint32_t now = millis();
    if ((int32_t)(now - stepUntil) < 0)
        return;
    pos++;
    if (steps[pos].ms == 0) {
        steps = nullptr;
        gmToneOff();
        return;
    }
    stepUntil = now + steps[pos].ms;
    gmApplyStep(steps[pos]);
}

#endif // HORIZON_UI
