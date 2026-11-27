#pragma once

#include "germes/HzSx1262Rx.h"
#include <RadioLib.h>

#if !RADIOLIB_STATIC_ONLY
#error "The experimental RX adapter requires RadioLib to be built with RADIOLIB_STATIC_ONLY=1"
#endif
#if !RADIOLIB_SPI_PARANOID
#error "The experimental RX adapter requires RadioLib paranoid SPI checks"
#endif
// The largest raw RX-buffer transfer is two command bytes + one status byte
// + 255 bytes of data. RadioLib's static buffer size applies to every unit.
static_assert(RADIOLIB_STATIC_SPI_ARRAY_SIZE >= 258, "RadioLib static SPI buffer is too small for SX1262 RX");

// No board-specific pin preset is provided. These four values are the pins
// passed to RadioLib's Module; the external HAL owner configures SPI's SCK,
// MISO and MOSI, electrical power, chip select and any board-specific mux.
struct HzSx1262Pins {
    uint32_t cs = RADIOLIB_NC;
    uint32_t dio1 = RADIOLIB_NC;
    uint32_t reset = RADIOLIB_NC;
    uint32_t busy = RADIOLIB_NC;
};

// 'Coordinated' is a caller assertion, not a runtime check. It must cover
// radio, SPI controller, reset, IRQ, BUSY, CS and power/mux pins for the whole
// lifetime, including during begin()/stop() and recovery. Shared reset and
// display or other bus owners must be handled by the eventual board layer.
enum class HzSx1262Resources : uint8_t { Unspecified, Coordinated };

// Real, experimental adapter to the pinned RadioLib SX1262 API. It exposes no
// transmit operation, but this is not a sandbox: an independently accessible
// HAL or another radio owner could still send or reconfigure the chip.
// Constructor performs no I/O. RadioLib's begin() resets the radio and also
// programs PA parameters even though this adapter never starts TX. Some
// RadioLib initialization helpers do not propagate every SPI error and can
// block on BUSY; no complete fault detection or time bound is claimed.
// The HAL must outlive this object and use a coordinated SPI bus. RadioLib
// calls hal.init(), whose side effects depend on the supplied HAL. For Arduino
// a preinitialized explicit-SPI ArduinoHal is needed, not its default HAL.
// No board power-enable/mux or interrupt handler is provided here.
class HzSx1262RadioLibRx final : public IHzSx1262RxDevice
{
  public:
    // Adapter-specific error codes, separate from RadioLib's current status
    // codes. Treat any nonzero value as an error rather than relying on ranges.
    static constexpr int16_t kInvalidResources = -32000;
    static constexpr int16_t kInvalidConfig = -32001;
    static constexpr int16_t kNotConfigured = -32002;
    static constexpr int16_t kInvalidBuffer = -32003;
    static constexpr int16_t kOscillatorFallback = -32004;

    HzSx1262RadioLibRx(RadioLibHal &hal, const HzSx1262Pins &pins, HzSx1262Resources resources);
    HzSx1262RadioLibRx(const HzSx1262RadioLibRx &) = delete;
    HzSx1262RadioLibRx &operator=(const HzSx1262RadioLibRx &) = delete;
    HzSx1262RadioLibRx(HzSx1262RadioLibRx &&) = delete;
    HzSx1262RadioLibRx &operator=(HzSx1262RadioLibRx &&) = delete;

  private:
    int16_t configure(const HzSx1262RxConfig &config) override;
    int16_t armSingle() override;
    int16_t standby() override;
    int16_t readIrq(HzSx1262RxIrq &irq) override;
    int16_t payloadCrcPresent(bool &present) override;
    int16_t bufferInfo(size_t &length, uint8_t &offset) override;
    int16_t readBuffer(uint8_t offset, uint8_t *destination, size_t length) override;
    int16_t packetStatus(uint8_t status[3]) override;

    static bool validPins(const HzSx1262Pins &pins);
    HzSx1262Pins pins_;
    HzSx1262Resources resources_;
    Module module_;
    SX1262 radio_;
    bool touched_ = false;
    bool configured_ = false;
};
