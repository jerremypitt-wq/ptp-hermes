// Never compiled into the existing application. See HzSx1262RadioLibRx.h.
#if defined(HORIZON_SX1262_RX_EXPERIMENT)
#include "horizon/HzSx1262RadioLibRx.h"

HzSx1262RadioLibRx::HzSx1262RadioLibRx(RadioLibHal &hal, HzSx1262ResourceClaim &resources)
    : resources_(resources),
      module_(&hal, resources.plan().cs, resources.plan().dio1, resources.plan().reset, resources.plan().busy),
      radio_(&module_), bound_(resources.bind())
{
}

HzSx1262RadioLibRx::~HzSx1262RadioLibRx()
{
    // No hardware access in a destructor. Even a successful standby return is
    // not proof that the physical lines, HAL, power or chip are safe to share.
    if (bound_)
        resources_.unbind(!touched_ || lastStandbyReturnedSuccess_);
}

int16_t HzSx1262RadioLibRx::configure(const HzSx1262RxConfig &c)
{
    if (!bound_)
        return kInvalidResources;
    if (!HzSx1262Rx::validConfig(c))
        return kInvalidConfig;

    touched_ = true; // even a failed begin may already have touched GPIO/SPI
    lastStandbyReturnedSuccess_ = false;
    configured_ = false;
    const float tcxo = static_cast<float>(c.tcxoMillivolts) / 1000.0f;
    // RadioLib's SX1262::begin configures output power as part of setup; -9 is
    // an initialization parameter only. No TX/CAD/automatic ACK is started.
    int16_t error = radio_.begin(static_cast<float>(c.frequencyHz) / 1000000.0f,
                                 static_cast<float>(c.bandwidthHz) / 1000.0f,
                                 c.spreadingFactor, c.codingRateDenominator,
                                 static_cast<uint8_t>(c.syncWord), -9, c.preambleSymbols,
                                 tcxo, c.regulator == HzSx1262RxConfig::Regulator::Ldo);
    if (error != RADIOLIB_ERR_NONE)
        return error;
    // The pinned RadioLib can silently retry with an XTAL after a TCXO error.
    // Do not report the requested modem configuration as successfully applied.
    if (radio_.tcxoVoltage != tcxo)
        return kOscillatorFallback;
    error = radio_.setDio2AsRfSwitch(true);
    if (error != RADIOLIB_ERR_NONE)
        return error;
    error = radio_.explicitHeader();
    if (error != RADIOLIB_ERR_NONE)
        return error;
    error = radio_.setCRC(2);
    if (error != RADIOLIB_ERR_NONE)
        return error;
    error = radio_.invertIQ(false);
    if (error != RADIOLIB_ERR_NONE)
        return error;
    error = radio_.forceLDRO(c.lowDataRateOptimize == HzSx1262RxConfig::Switch::On);
    if (error != RADIOLIB_ERR_NONE)
        return error;
    configured_ = true;
    return RADIOLIB_ERR_NONE;
}

int16_t HzSx1262RadioLibRx::armSingle()
{
    if (!configured_)
        return kNotConfigured;
    const RadioLibIrqFlags_t flags = RADIOLIB_IRQ_RX_DEFAULT_FLAGS;
    // DIO1 may be used by a future board owner as a wake hint, but this layer
    // installs no handler and always reads the IRQ status in the owning task.
    const RadioLibIrqFlags_t mask = (1UL << RADIOLIB_IRQ_RX_DONE) | (1UL << RADIOLIB_IRQ_CRC_ERR) |
                                   (1UL << RADIOLIB_IRQ_HEADER_ERR) | (1UL << RADIOLIB_IRQ_TIMEOUT);
    lastStandbyReturnedSuccess_ = false;
    return radio_.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_NONE, flags, mask, 0);
}

int16_t HzSx1262RadioLibRx::standby()
{
    // If configuration was rejected before any I/O, do not access invalid pins.
    if (!touched_)
        return RADIOLIB_ERR_NONE;
    lastStandbyReturnedSuccess_ = false;
    const int16_t result = radio_.standby();
    lastStandbyReturnedSuccess_ = result == RADIOLIB_ERR_NONE;
    return result;
}

int16_t HzSx1262RadioLibRx::readIrq(HzSx1262RxIrq &irq)
{
    irq = HzSx1262RxIrq{};
    if (!configured_)
        return kNotConfigured;
    uint8_t data[2] = {};
    // RadioLib's getIrqFlags() discards the status of this SPI operation.
    lastStandbyReturnedSuccess_ = false;
    const int16_t error = module_.SPIreadStream(RADIOLIB_SX126X_CMD_GET_IRQ_STATUS, data, sizeof(data));
    if (error != RADIOLIB_ERR_NONE)
        return error;
    const uint16_t raw = static_cast<uint16_t>((static_cast<uint16_t>(data[0]) << 8) | data[1]);
    irq.done = (raw & RADIOLIB_SX126X_IRQ_RX_DONE) != 0;
    irq.headerValid = (raw & RADIOLIB_SX126X_IRQ_HEADER_VALID) != 0;
    irq.headerError = (raw & RADIOLIB_SX126X_IRQ_HEADER_ERR) != 0;
    irq.crcError = (raw & RADIOLIB_SX126X_IRQ_CRC_ERR) != 0;
    irq.timeout = (raw & RADIOLIB_SX126X_IRQ_TIMEOUT) != 0;
    return RADIOLIB_ERR_NONE;
}

int16_t HzSx1262RadioLibRx::payloadCrcPresent(bool &present)
{
    present = false;
    if (!configured_)
        return kNotConfigured;
    const uint16_t address = RADIOLIB_SX126X_REG_FREQ_ERROR_RX_CRC;
    const uint8_t command[] = {RADIOLIB_SX126X_CMD_READ_REGISTER,
                               static_cast<uint8_t>(address >> 8), static_cast<uint8_t>(address)};
    uint8_t value = 0;
    // Equivalent header CRC-present bit used by RadioLib's
    // getLoRaRxHeaderInfo(), but this call preserves the SPI status.
    lastStandbyReturnedSuccess_ = false;
    const int16_t error = module_.SPIreadStream(command, sizeof(command), &value, 1);
    if (error != RADIOLIB_ERR_NONE)
        return error;
    present = (value & 0x10U) != 0;
    return RADIOLIB_ERR_NONE;
}

int16_t HzSx1262RadioLibRx::bufferInfo(size_t &length, uint8_t &offset)
{
    length = 0;
    offset = 0;
    if (!configured_)
        return kNotConfigured;
    uint8_t data[2] = {};
    // getPacketLength() also discards SPI errors in the pinned RadioLib.
    lastStandbyReturnedSuccess_ = false;
    const int16_t error = module_.SPIreadStream(RADIOLIB_SX126X_CMD_GET_RX_BUFFER_STATUS, data, sizeof(data));
    if (error != RADIOLIB_ERR_NONE)
        return error;
    length = data[0];
    offset = data[1];
    return RADIOLIB_ERR_NONE;
}

int16_t HzSx1262RadioLibRx::readBuffer(uint8_t offset, uint8_t *destination, size_t length)
{
    if (!configured_)
        return kNotConfigured;
    if (!destination || length == 0 || length > 255)
        return kInvalidBuffer;

    // Do not rely on whether the device's 256-byte RAM wraps a single read.
    // With single RX + standby, neither half should be overwritten by RX.
    size_t first = 256U - static_cast<size_t>(offset);
    if (first > length)
        first = length;
    const uint8_t command[] = {RADIOLIB_SX126X_CMD_READ_BUFFER, offset};
    lastStandbyReturnedSuccess_ = false;
    int16_t error = module_.SPIreadStream(command, sizeof(command), destination, first);
    if (error != RADIOLIB_ERR_NONE || first == length)
        return error;
    const uint8_t wrapped[] = {RADIOLIB_SX126X_CMD_READ_BUFFER, 0};
    return module_.SPIreadStream(wrapped, sizeof(wrapped), destination + first, length - first);
}

int16_t HzSx1262RadioLibRx::packetStatus(uint8_t status[3])
{
    if (!configured_)
        return kNotConfigured;
    if (!status)
        return kInvalidBuffer;
    lastStandbyReturnedSuccess_ = false;
    return module_.SPIreadStream(RADIOLIB_SX126X_CMD_GET_PACKET_STATUS, status, 3);
}
#endif // HORIZON_SX1262_RX_EXPERIMENT
