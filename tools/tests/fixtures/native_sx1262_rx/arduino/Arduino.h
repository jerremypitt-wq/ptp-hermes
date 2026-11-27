#pragma once
// Minimal syntax-only double. This is NOT the ESP32 Arduino core or hardware.
#include <stddef.h>
#include <stdint.h>
#include <string.h>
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
struct FakeSerial { void begin(unsigned long) {} int printf(const char *, ...) { return 0; } };
extern FakeSerial Serial;
void delay(unsigned long);
