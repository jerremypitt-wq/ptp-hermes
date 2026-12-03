#pragma once
#include "germes_target.h"
// ПТК «Гермес» - наблюдения за батареей по данным топливомера.
//
// Это НЕ счётчик циклов и НЕ паспортная ёмкость MAX17048 (в ней такого нет).
// Мы считаем то, что реально видели сами: сколько раз начиналась зарядка и
// разрядка, сколько секунд в каждой фазе прибор прожил, сколько процентов
// набрал и в каком диапазоне было напряжение. Всё, что пропущено (прибор
// выключен, шина не ответила, замер битый), честно не досчитывается -
// поэтому в подписи экрана стоит «наблюдения», а не «циклы».
#ifdef GERMES_UI

#include <stdint.h>

struct GmBatteryStats {
    uint32_t chargeStarts = 0;    // сколько раз начиналась зарядка
    uint32_t dischargeStarts = 0; // сколько раз начиналась разрядка
    uint32_t chargeSeconds = 0;   // всего секунд под зарядом
    uint32_t dischargeSeconds = 0;
    uint32_t charged256 = 0; // набрано SOC в 1/256 % (условные циклы = /25600)
    int minMv = 0;           // 0 - ещё не видели валидного замера
    int maxMv = 0;

    // Загрузить/сохранить. Файл маленький и пишется редко (переход фазы
    // или раз в 10 минут), чтобы не изнашивать LittleFS.
    void load(void);
    bool save(void);

    // Один замер. mv - напряжение (мВ, -1 нет данных), pct - заряд 0..100
    // (-1 нет), rateKnown - CRATE ответил в этом опросе, ratePerHour - %/час.
    // true - только когда фаза сменилась (момент, когда стоит писать файл).
    bool observe(int mv, int pct, bool rateKnown, float ratePerHour, uint32_t nowMs);
    bool dirty = false;

    // Для экрана «О приборе»: условные циклы целыми и десятыми.
    uint32_t cyclesDeci(void) const { return charged256 / 2560; }

  private:
    uint32_t lastMs = 0;
    int lastPct = 0;
    int phase = 0; // 1 - заряд, -1 - разряд, 0 - покой/нет данных
    bool lastValid = false;
};

#endif // GERMES_UI
