#pragma once
#define FSPI 0
#define MSBFIRST 1
#define SPI_MODE0 0
struct SPISettings { SPISettings(unsigned, int, int) {} };
struct SPIClass { explicit SPIClass(int) {} void begin(int sck,int miso,int mosi,int cs) { assert(sck==5 && miso==4 && mosi==6 && cs==0); } };
extern SPIClass SPI;
