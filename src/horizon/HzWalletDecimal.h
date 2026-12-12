#pragma once

#include <stdint.h>

namespace HzWallet {
inline const char *decimalText(uint64_t amount, char (&buffer)[21])
{
    char *digit = buffer + sizeof(buffer) - 1;
    *digit = '\0';
    do {
        *--digit = '0' + amount % 10;
        amount /= 10;
    } while (amount);
    return digit;
}

inline bool parseDecimal(const char *text, uint64_t &amount)
{
    if (!text || !*text) return false;
    uint64_t value = 0;
    for (; *text; ++text) {
        if (*text < '0' || *text > '9') return false;
        const unsigned digit = *text - '0';
        if (value > (UINT64_MAX - digit) / 10) return false;
        value = value * 10 + digit;
    }
    amount = value;
    return true;
}
}
