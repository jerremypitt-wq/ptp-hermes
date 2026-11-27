#pragma once
#include <cstdarg>
#include <cstdio>

// Only the serial/delay subset used by the build-only diagnostic seed.
struct FakeSerial {
    unsigned long baud = 0;
    char output[512]{};
    void begin(unsigned long value) { baud = value; }
    int printf(const char *format, ...)
    {
        va_list args;
        va_start(args, format);
        const int n = std::vsnprintf(output, sizeof(output), format, args);
        va_end(args);
        return n;
    }
};
extern FakeSerial Serial;
void delay(unsigned long ms);
