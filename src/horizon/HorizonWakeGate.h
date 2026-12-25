#pragma once
#include "horizon_target.h"
// ПТК «Горизонт» - пропуск касания-пробуждения ДО LVGL.
//
// Зачем отдельный класс, если есть охранник сна в UI: охранник работает
// ПОСЛЕ LVGL. Палец, которым командир будит погасший экран, успевает нажать
// кнопку под ним - а на погашенном экране командир не видит, что нажимает.
// Поэтому решение «это пробуждение или работа» принимается на уровне чтения
// тача (HorizonDisplay), и во сне LVGL не получает ни одного касания.
//
// Времена подобраны под GT911 на 5"/7": один тап 35-250 мс, пауза после
// хвата 300 мс (рука уходит), 40 мс подтверждения отпускания (у GT911
// бывают однокадровые провалы в ноль), сдвиг не больше 14 px.
#ifdef HORIZON_UI

#include <stdint.h>

class HorizonWakeGate
{
  public:
    static constexpr uint32_t kMinTapMs = 35;
    static constexpr uint32_t kMaxTapMs = 250;
    static constexpr uint32_t kQuietMs = 300;  // после хвата ждём, пока рука уйдёт
    static constexpr uint32_t kReleaseMs = 40; // два опроса без пальцев: отсечь провал GT911
    static constexpr int32_t kMaxMovePx = 14;

    void reset(void) { state = State::Idle; }

    // true выдаётся РОВНО ОДИН РАЗ и только на отпускании одиночного тапа.
    // Два и больше пальцев, долгое касание или движение отменяют попытку
    // целиком - до полного отпускания всех пальцев.
    bool sample(uint32_t now, uint8_t fingers, int32_t x = 0, int32_t y = 0)
    {
        if (state == State::Waking)
            return false;
        if (state == State::Rejected) {
            if (fingers == 0) {
                state = State::Quiet;
                quietFrom = now;
            }
            return false;
        }
        if (state == State::Quiet) {
            if (fingers) {
                quietFrom = now; // нужна непрерывная пауза без пальцев
                return false;
            }
            if (now - quietFrom < kQuietMs)
                return false;
            state = State::Idle;
        }
        if (state == State::ReleasePending) {
            if (fingers) {
                // Не просыпаться между пальцами одной руки: иначе второе
                // касание становится «первым» для уже разбуженного экрана.
                state = State::Rejected;
                return false;
            }
            if (now - releaseFrom >= kReleaseMs) {
                state = State::Waking;
                return true;
            }
            return false;
        }
        if (fingers > 1) {
            state = State::Rejected;
            return false;
        }
        if (state == State::Idle) {
            if (fingers == 1) {
                state = State::Candidate;
                start = now;
                startX = x;
                startY = y;
            }
            return false;
        }
        // Candidate: палец ещё на стекле.
        if (fingers == 1) {
            int32_t dx = x > startX ? x - startX : startX - x;
            int32_t dy = y > startY ? y - startY : startY - y;
            if (now - start > kMaxTapMs || dx > kMaxMovePx || dy > kMaxMovePx)
                state = State::Rejected;
            return false;
        }
        const uint32_t elapsed = now - start;
        if (elapsed >= kMinTapMs && elapsed <= kMaxTapMs) {
            state = State::ReleasePending;
            releaseFrom = now;
            return false;
        }
        state = State::Quiet;
        quietFrom = now;
        return false;
    }

  private:
    enum class State : uint8_t { Idle, Candidate, ReleasePending, Rejected, Quiet, Waking };
    State state = State::Idle;
    uint32_t start = 0;
    uint32_t quietFrom = 0;
    uint32_t releaseFrom = 0;
    int32_t startX = 0;
    int32_t startY = 0;
};

#endif // HORIZON_UI
