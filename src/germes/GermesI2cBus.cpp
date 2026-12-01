#include "germes_target.h"
#ifdef GERMES_UI
#include "germes/GermesI2cBus.h"
#if GERMES_PANEL_RGB && (defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32))
#include <LovyanGFX.hpp>
namespace {
bool bound = false;
bool matchingPins()
{
    auto sda=lgfx::i2c::getPinSDA(GermesI2cBus::kPort);
    auto scl=lgfx::i2c::getPinSCL(GermesI2cBus::kPort);
    return sda.has_value() && scl.has_value() && sda.value()==GermesI2cBus::kSda && scl.value()==GermesI2cBus::kScl;
}
}
#endif
namespace GermesI2cBus {
bool begin()
{
#if GERMES_PANEL_RGB && (defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32))
    if (bound) return matchingPins(); // Не перезапускать живой контроллер тача.
    bound=lgfx::i2c::init(kPort,kSda,kScl).has_value();
    return bound;
#else
    return false;
#endif
}
bool write(uint8_t address,const uint8_t *data,size_t size)
{
#if GERMES_PANEL_RGB && (defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32))
    if (!bound || !matchingPins() || size>255 || (size && !data)) return false;
    return lgfx::i2c::transactionWrite(kPort,address,data,(uint8_t)size,kTouchFreq).has_value();
#else
    (void)address;(void)data;(void)size;return false;
#endif
}
bool probe(uint8_t address) { return write(address,nullptr,0); }
bool readRegister(uint8_t address,uint8_t reg,uint8_t *data,size_t size)
{
#if GERMES_PANEL_RGB && (defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32))
    if (!bound || !matchingPins() || !data || !size) return false;
    return lgfx::i2c::transactionWriteRead(kPort,address,&reg,1,data,size,kTouchFreq).has_value();
#else
    (void)address;(void)reg;(void)data;(void)size;return false;
#endif
}
}
#endif
