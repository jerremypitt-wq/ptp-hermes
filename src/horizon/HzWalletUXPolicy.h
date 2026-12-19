#pragma once
#include "horizon/HorizonPin.h"
#include "horizon/HzWalletLedger.h"

namespace HzWallet {

enum class PinDecision : uint8_t { Accepted, Required, Invalid, Locked };

class PinGate {
public:
    PinDecision verify(const char *candidate, const char *userPin, const char *masterPin,
                       uint32_t nowMs) noexcept {
        if ((!userPin || !*userPin) && (!masterPin || !*masterPin)) return PinDecision::Required;
        if (failures_ >= kAttempts) {
            if (nowMs - lockedAt_ < kLockMs) return PinDecision::Locked;
            failures_ = 0;
        }
        if (!HorizonSecurity::authorizeUser(candidate, userPin, masterPin)) {
            if (++failures_ == kAttempts) lockedAt_ = nowMs;
            return PinDecision::Invalid;
        }
        failures_ = 0;
        return PinDecision::Accepted;
    }

private:
    static constexpr uint8_t kAttempts = 5;
    static constexpr uint32_t kLockMs = 30000;

    uint8_t failures_ = 0;
    uint32_t lockedAt_ = 0;
};

} // namespace HzWallet
