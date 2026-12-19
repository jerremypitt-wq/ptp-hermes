#pragma once
#include "horizon_target.h"

#ifdef HORIZON_UI
#include <stddef.h>
#include <stdint.h>

// Общие правила чтения пользовательских текстовых файлов на LittleFS/Portduino.
namespace HorizonFileParsing {

// Прочитать ВСЮ строку: длинную или содержащую NUL отвергнуть целиком,
// включая остаток до LF. Строка из ровно N-1 байт при этом допустима; после
// неё нельзя случайно проглотить следующую запись. CRLF и последний ряд без
// LF принимаются. Поток ограничен размером буфера, а не размером файла.
template <typename Stream, size_t N> bool readLine(Stream &f, char (&line)[N])
{
    static_assert(N > 1, "line buffer must have room for data and NUL");
    size_t n = 0;
    bool valid = true;
    bool extraTrailingCR = false;
    while (f.available()) {
        int c = f.read();
        if (c < 0) {
            valid = false;
            break;
        }
        if (c == '\n')
            break;
        if (c == 0)
            valid = false;
        if (n < N - 1)
            line[n++] = static_cast<char>(c);
        else if (c == '\r' && !extraTrailingCR)
            // Буфер полон данными: разрешить завершающий CR в CRLF (или
            // перед EOF), но не считать его частью ёмкости записи.
            extraTrailingCR = true;
        else
            valid = false; // после лишнего CR возможен только LF/EOF
    }
    line[n] = '\0';
    while (n && line[n - 1] == '\r')
        line[--n] = '\0';
    return valid;
}

// Целое без знака на [first,last): только цифры указанного основания и
// проверка до умножения. На 32- и 64-битном хосте результат одинаковый.
inline bool parseUnsigned(const char *first, const char *last, unsigned base, uint32_t &out)
{
    if (!first || !last || first >= last || (base != 10 && base != 16))
        return false;
    uint32_t value = 0;
    for (const char *p = first; p < last; ++p) {
        unsigned digit;
        if (*p >= '0' && *p <= '9')
            digit = static_cast<unsigned>(*p - '0');
        else if (base == 16 && *p >= 'a' && *p <= 'f')
            digit = static_cast<unsigned>(*p - 'a') + 10;
        else if (base == 16 && *p >= 'A' && *p <= 'F')
            digit = static_cast<unsigned>(*p - 'A') + 10;
        else
            return false;
        if (digit >= base || value > (UINT32_MAX - digit) / base)
            return false;
        value = value * base + digit;
    }
    out = value;
    return true;
}
} // namespace HorizonFileParsing
#endif // HORIZON_UI
