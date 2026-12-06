#include "germes_target.h"
#ifdef GERMES_UI
#include "germes/GermesI2cBus.h"
#include "util/ILog.h"
#if (defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32))
#include <LovyanGFX.hpp>
namespace {
bool bound = false;
bool matchingPins()
{
    auto sda = lgfx::i2c::getPinSDA(GermesI2cBus::kPort);
    auto scl = lgfx::i2c::getPinSCL(GermesI2cBus::kPort);
    return sda.has_value() && scl.has_value() && sda.value() == GermesI2cBus::kSda &&
           scl.value() == GermesI2cBus::kScl;
}
bool ready(uint8_t address)
{
    (void)address; // Some release log configurations compile diagnostics out.
    if (bound && matchingPins()) return true;
    ILOG_ERROR("Germes: I2C rejected addr=0x%02X bound=%u (expected SDA15/SCL16)", address, (unsigned)bound);
    return false;
}
}
#endif
namespace GermesI2cBus {
bool begin()
{
#if (defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32))
    if (bound) return matchingPins();
    // Display/touch may have initialized this LGFX I2C port already.
    // Reuse it when pins match; never restart the active GT911 bus.
    if (matchingPins()) {
        bound = true;
        return true;
    }
    bound = lgfx::i2c::init(kPort, kSda, kScl).has_value();
    return bound;
#else
    return false;
#endif
}
bool write(uint8_t address, const uint8_t *data, size_t size)
{
#if GERMES_PANEL_RGB && (defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32))
    if (size > 255 || (size && !data) || !ready(address)) return false;
    // GT911 uses 400 kHz in its own driver. Board-controller transactions
    // use the 100 kHz Wire default of Elecrow's V1.2/V1.3 examples instead.
    auto result = lgfx::i2c::transactionWrite(kPort, address, data, (uint8_t)size, kPeripheralFreq);
    if (!result.has_value() && size) {
        ILOG_ERROR("Germes: I2C write addr=0x%02X byte=0x%02X len=%u hz=%u lgfx_error=%u",
                   address, data[0], (unsigned)size, (unsigned)kPeripheralFreq, (unsigned)result.error());
    }
    return result.has_value();
#else
    (void)address; (void)data; (void)size; return false;
#endif
}
bool probe(uint8_t address) { return write(address, nullptr, 0); }
bool readRegister(uint8_t address, uint8_t reg, uint8_t *data, size_t size)
{
#if GERMES_PANEL_RGB && (defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32))
    if (!data || !size || !ready(address)) return false;
    return lgfx::i2c::transactionWriteRead(kPort, address, &reg, 1, data, size, kPeripheralFreq).has_value();
#else
    (void)address; (void)reg; (void)data; (void)size; return false;
#endif
}
}
#endif
