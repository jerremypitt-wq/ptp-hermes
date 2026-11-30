#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cstdio>
#include <deque>
#include <string>
#include <cassert>
#define IRAM_ATTR
inline uint64_t clockUs=0;
inline unsigned watchdogStarts=0;
inline void enableLoopWDT() { ++watchdogStarts; }
inline void delay(unsigned ms) { clockUs+=uint64_t(ms)*1000; }
struct FakeSerial {
    std::deque<char> input;
    void begin(unsigned) {}
    int available() const { return int(input.size()); }
    int read() { char c=input.front(); input.pop_front(); return c; }
    void println(const char *) {}
    template<typename... T> void printf(const char *, T...) {}
    void push(const std::string &s) { for(char c:s) input.push_back(c); }
};
inline FakeSerial Serial;
struct FakeESP { uint64_t getEfuseMac() const { return 0x1234; } };
inline FakeESP ESP;
// Additional declarations for syntax checks of actual RadioLib Arduino headers.
#define PROGMEM
#define pgm_read_byte(x) (*(const uint8_t *)(x))
#define pgm_read_dword(x) (*(const uint32_t *)(x))
#define INPUT 0
#define OUTPUT 1
#define LOW 0
#define HIGH 1
#define RISING 2
#define FALLING 3
#define DEC 10
class String {};
class __FlashStringHelper;
