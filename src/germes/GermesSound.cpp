#include "germes_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Гермес» - звук уведомлений.
//
// Два разных пути, потому что железо разное:
//   3.5"           - пассивный пьезо на GPIO8 ESP32: tone()/noTone();
//   5"/7" V1.2+    - зуммером владеет STC8H1K28 (пина у ESP32 нет), мелодия
//                    сводится к последовательности вкл/выкл команды в 0x30;
//   5"/7" V1.0     - зуммер тоже на GPIO8 (вики Elecrow: «BUZZER IO8»), а
//                    STC ещё нет. Определяем по факту: если 0x30 молчит,
//                    GermesStc отдаёт FAMILY_GPIO и мы играем через tone().
//
// Отсюда контракт мелодии: набор шагов {частота, мс}, где частота 0 - пауза.
// На планшете частота не передаётся (STC пищалка однотонная), но ритм
// сохраняется - «ди-ди-даа» узнаётся и там, и там; различать наборы
// (тройной/двойной/одиночный) по ритму можно на обеих платах.
#ifdef GERMES_UI

#include "germes/GermesSound.h"
#include "germes/GermesConfig.h"
#include "germes/GermesStc.h"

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
const GermesSound::ToneStep kSetTripleMsg[] = {
    {784, 100}, {0, 30}, {784, 100}, {0, 30}, {1568, 150}, {0, 0}};
const GermesSound::ToneStep kSetTripleDm[] = {
    {784, 90}, {0, 30}, {784, 90}, {0, 30}, {1568, 120}, {0, 0}};
// «Двойной»: та же высота, что у одиночного (1568 Гц), пауза короткая.
const GermesSound::ToneStep kSetDoubleMsg[] = {{1568, 100}, {0, 30}, {1568, 100}, {0, 0}};
const GermesSound::ToneStep kSetDoubleDm[] = {
    {1568, 90}, {0, 30}, {1568, 90}, {0, 30}, {1568, 140}, {0, 0}};
const GermesSound::ToneStep kSetSingleMsg[] = {{1568, 200}, {0, 0}};
const GermesSound::ToneStep kSetSingleDm[] = {{1568, 110}, {0, 0}};
const GermesSound::ToneStep *const kSets[GermesSound::kSetCount][2] = {
    {kSetTripleMsg, kSetTripleDm}, {kSetDoubleMsg, kSetDoubleDm}, {kSetSingleMsg, kSetSingleDm}};

#if defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
// Зуммер на пине ESP32 нужен и 3.5" (всегда), и 5"/7" ревизии V1.0
// (там STC ещё нет и зуммер висит на GPIO8 - вики Elecrow, «Version 1.0»).
bool gmUseGpioBuzzer(void)
{
#if GERMES_PANEL_RGB
    return GermesStc::instance().family() == GermesStc::FAMILY_GPIO;
#else
    return true;
#endif
}
#endif

void gmToneOn(uint16_t freq)
{
#if GERMES_PANEL_RGB
    if (!gmUseGpioBuzzer()) {
        // Планшет V1.2+: зуммер за STC (команда 246), частота не передаётся.
        GermesStc::instance().buzzer(true);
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
#if GERMES_PANEL_RGB
    if (!gmUseGpioBuzzer()) {
        GermesStc::instance().buzzer(false);
        return;
    }
#endif
#if defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
    noTone(kBeepPin);
#endif
}

void gmApplyStep(const GermesSound::ToneStep &st)
{
    if (st.freq > 0)
        gmToneOn(st.freq);
    else
        gmToneOff();
}
} // namespace

GermesSound &GermesSound::instance(void)
{
    static GermesSound s;
    return s;
}

void GermesSound::init(void)
{
    // Оба пути глушим всегда: лишняя команда стоит один байт по I2C, а
    // «пищит при загрузке» - реальный сценарий после сброса, когда состояние
    // сопроцессора (или пина) неизвестно.
#if GERMES_PANEL_RGB
    GermesStc::instance().buzzer(false);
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

void GermesSound::stop(void)
{
    steps = nullptr;
    pos = 0;
    gmToneOff();
}

void GermesSound::play(Pattern p)
{
    if (GermesConfig::instance().silent)
        return; // бесшумный режим: ни звука
    uint8_t s = GermesConfig::instance().soundSet;
    if (s >= kSetCount)
        s = 0;
    steps = kSets[s][p == DIRECT ? 1 : 0];
    pos = 0;
    stepUntil = millis() + steps[0].ms;
    gmApplyStep(steps[0]);
}

void GermesSound::tick(void)
{
    if (GermesConfig::instance().silent) {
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

#endif // GERMES_UI
