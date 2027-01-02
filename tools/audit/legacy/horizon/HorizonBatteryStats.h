#pragma once
#include "horizon_target.h"
// Наблюдаемая статистика MAX17048. Это не счётчик физических циклов:
// микросхема сообщает SOC/напряжение и приблизительную скорость, но не ток.
#ifdef HORIZON_UI
#include <stdint.h>

struct GmBatteryStats {
    uint32_t chargeStarts = 0;
    uint32_t dischargeStarts = 0;
    uint32_t chargeSeconds = 0;
    uint32_t dischargeSeconds = 0;
    uint32_t charged256 = 0;
    int minMv = 0;
    int maxMv = 0;

    // Текущая сессия разряда. Время считается только между валидными
    // измерениями в одной фазе; паузы и выключение не дорисовываются.
    bool sessionActive = false;
    uint32_t sessionSeconds = 0;
    int sessionStartPct = -1;
    int sessionEndPct = -1;
    int sessionStartMv = 0;
    int sessionMinMv = 0;
    int sessionMaxMv = 0;

    // Последняя завершённая или прерванная сессия.
    uint32_t sessions = 0;
    uint32_t lastSessionSeconds = 0;
    int lastSessionStartPct = -1;
    int lastSessionEndPct = -1;
    int lastSessionMinMv = 0;
    int lastSessionMaxMv = 0;
    bool lastSessionIncomplete = false;

    // Boot-local counters only. A runtime reset or a checkpoint must never
    // erase the evidence of a gap or add a write to GMBAT2.
    struct Diagnostics {
        uint64_t spanMs = 0, dischargeMs = 0, pauseMs = 0, recoveredMs = 0;
        uint32_t polls = 0, invalid = 0, noRate = 0, gaps = 0;
        uint32_t reversals = 0, rejected = 0, saves = 0, failures = 0;
        uint32_t cadence[4]{}; // raw SOC moved after 1, 2, 3 or >=4 polls
        uint64_t unknownMs() const { return spanMs - dischargeMs - pauseMs; }
    };
    const Diagnostics &diagnostics() const { return stats; }

    bool dirty = false;
    bool persistenceBlocked = false;
    bool saveFailed = false;
    bool checkpointDue(uint32_t nowMs, uint32_t lastSaveMs, bool transition) const;
    void load(void);
    bool save(void);
    bool resetRuntime();
    enum class State : uint8_t { Paused, UsbHost, Charging, Discharging };
    State state() const { return observed; }
    bool observe(int mv, int soc256, bool rateKnown, float ratePerHour, uint32_t nowMs, bool usbHost);
    uint32_t cyclesDeci(void) const { return charged256 / 2560; }
    // Минуты до безопасного остатка 10%; -1 если скорость пока неизвестна.
    int remainingMinutes(int pct, bool rateKnown, float ratePerHour) const;

  private:
    Diagnostics stats;
    bool pendingCharge = false;
    uint8_t unchanged = 0;
    int8_t lastSign = 0;
    uint32_t lastMs = 0;
    uint32_t plateauMs = 0; // RAM only, awaiting a confirmed fall in raw SOC
    uint16_t remainderMs = 0;
    bool firstInterval = true;
    State observed = State::Paused;
    int lastSoc256 = -1;
    int lastMv = 0;
    int phase = 0; // 1 заряд, -1 разряд, 0 покой/нет достоверной фазы
    bool lastValid = false;
    void finishSession(bool incomplete);
};
#endif // HORIZON_UI
