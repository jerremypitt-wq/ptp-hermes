#pragma once
#include "horizon/HzWalletLedger.h"

namespace HzWallet {

enum class PinDecision : uint8_t { Accepted, Required, Invalid, Locked };

class PinGate {
public:
    PinDecision verify(const char *candidate, const char *userPin, const char *masterPin,
                       uint32_t nowMs) noexcept {
        if (!*userPin && !*masterPin) return PinDecision::Required;
        if (failures_ >= kAttempts) {
            if (nowMs - lockedAt_ < kLockMs) return PinDecision::Locked;
            failures_ = 0;
        }
        const bool userMatch = matches(candidate, userPin);
        const bool masterMatch = matches(candidate, masterPin);
        if (!userMatch && !masterMatch) {
            if (++failures_ == kAttempts) lockedAt_ = nowMs;
            return PinDecision::Invalid;
        }
        failures_ = 0;
        return PinDecision::Accepted;
    }

private:
    static constexpr uint8_t kAttempts = 5;
    static constexpr uint32_t kLockMs = 30000;

    static bool matches(const char *candidate, const char *stored) noexcept {
        if (!candidate || !*stored) return false;
        const size_t candidateLen = strlen(candidate);
        const size_t storedLen = strlen(stored);
        if (candidateLen != storedLen || candidateLen > 8) return false;
        uint8_t difference = 0;
        for (size_t i = 0; i < storedLen; ++i)
            difference |= uint8_t(candidate[i] ^ stored[i]);
        return difference == 0;
    }

    uint8_t failures_ = 0;
    uint32_t lockedAt_ = 0;
};

} // namespace HzWallet
