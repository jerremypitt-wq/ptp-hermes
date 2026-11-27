#pragma once
// Only enough for RadioLib Arduino header parsing; not a functioning SPI bus.
#include <stdint.h>
#define MSBFIRST 1
#define SPI_MODE0 0
class SPISettings { public: SPISettings(uint32_t = 0, uint8_t = 0, uint8_t = 0) {} };
class SPIClass {};
extern SPIClass SPI;
