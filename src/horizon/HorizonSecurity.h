#pragma once
#include "horizon_target.h"
// ПТК «Горизонт» - правила PIN-блокировки экрана.
//
// Это НЕ шифрование хранилища: PIN закрывает интерфейс от случайного или
// чужого пальца, пока прибор лежит в машине/палатке. Файлы на LittleFS
// остаются открытыми - так же, как у мастер-пароля, который мы уже держим.
//
// Логика вынесена в заголовок отдельно от UI: её проверяют хост-тестами,
// а сами экраны (LOCK и ввод PIN) только вызывают решения, принятые здесь.
#ifdef HORIZON_UI

#include <stdint.h>
#include <string.h>

namespace HorizonSecurity {

// PIN ровно 4 цифры, включая ведущие нули.
inline bool validFourDigitPin(const char *pin)
{
    if (!pin || strlen(pin) != 4)
        return false;
    for (int i = 0; i < 4; ++i)
        if (pin[i] < '0' || pin[i] > '9')
            return false;
    return true;
}

// Пора запирать? Таймер блокировки НЕ связан с таймаутом подсветки: экран
// может гаснуть через минуту, а запор - через пять. Пока палец на стекле,
// не запираем даже после истечения срока (иначе запор срабатывает в момент
// отпускания и «съедает» нажатие).
inline bool shouldLock(bool enabled, uint16_t timeoutSec, uint32_t inactiveMs, bool fingerPressed)
{
    return enabled && timeoutSec > 0 && !fingerPressed && inactiveMs >= (uint32_t)timeoutSec * 1000u;
}

// Допустимые значения таймаута для меню: грубая сетка, чтобы в поле не
// выбирать «347 секунд». Возвращает ближайшее допустимое.
inline uint16_t normalizeLockTimeout(int sec)
{
    static const uint16_t kSteps[] = {60, 120, 300, 600, 1800};
    uint16_t best = 300;
    int bestDelta = 1 << 30;
    for (uint16_t s : kSteps) {
        int d = (int)s - sec;
        if (d < 0)
            d = -d;
        if (d < bestDelta) {
            bestDelta = d;
            best = s;
        }
    }
    return best;
}

} // namespace HorizonSecurity

#endif // HORIZON_UI
