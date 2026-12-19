#pragma once
#include <stdint.h>
#include <string.h>

namespace HorizonSecurity {

// Only existing master credentials may use the legacy 5–8 digit format.
inline bool validPinDigits(const char *pin, size_t maxDigits)
{
    if (!pin) return false;
    size_t n = 0;
    while (pin[n]) {
        if (n >= maxDigits || pin[n] < '0' || pin[n] > '9') return false;
        ++n;
    }
    return n >= 4;
}

inline bool validFourDigitPin(const char *pin)
{
    return validPinDigits(pin, 4);
}

inline bool matchesPin(const char *candidate, const char *stored, size_t maxDigits)
{
    if (!candidate || !validPinDigits(stored, maxDigits)) return false;
    const size_t length = strlen(stored);
    if (strlen(candidate) != length) return false;
    uint8_t difference = 0;
    for (size_t i = 0; i < length; ++i)
        difference |= uint8_t(candidate[i] ^ stored[i]);
    return difference == 0;
}

inline bool authorizeUser(const char *candidate, const char *user, const char *master)
{
    const bool userMatch = matchesPin(candidate, user, 4);
    const bool masterMatch = matchesPin(candidate, master, 8);
    return userMatch || masterMatch;
}

} // namespace HorizonSecurity
