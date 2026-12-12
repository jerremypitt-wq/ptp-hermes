#pragma once

#include "horizon/HzSx1262ResourceGuard.h"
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

// The software plan and RadioLib must agree on the sentinel for an absent pin.
static_assert(HzResourceKey::kUnknown == RADIOLIB_NC, "RadioLib pin sentinel changed");

// Real, experimental adapter to the pinned RadioLib SX1262 API. It exposes no
// transmit operation, but this is not a sandbox: an independently accessible
// HAL or another radio owner could still send or reconfigure the chip.
// Constructor performs no I/O. RadioLib's begin() resets the radio and also
// programs PA parameters even though this adapter never starts TX. Some
// RadioLib initialization helpers do not propagate every SPI error and can
// block on BUSY; no complete fault detection or time bound is claimed.
// Requires a previously acquired, unbound software claim; its plan supplies
// the module pins. A failed/double binding rejects configure before I/O. The
// claim and registry must outlive this object. The registry is cooperative:
// it cannot detect missing owners, verify the HAL's SPI/pins, enforce physical
// exclusivity, initialize power/mux or provide a lock. RadioLib calls hal.init(),
// whose side effects depend on the supplied HAL. The HAL must outlive this
// object. For Arduino a preinitialized explicit-SPI ArduinoHal is needed, not
// its default HAL. There is no board-specific power control or ISR here.
// Call Rx::stop() and check success before destruction. The destructor does
// not touch hardware or release the claim; if no later standby has returned
// success after hardware I/O, it quarantines the claim for the registry lifetime.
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

    HzSx1262RadioLibRx(RadioLibHal &hal, HzSx1262ResourceClaim &resources);
    ~HzSx1262RadioLibRx() override;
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

    HzSx1262ResourceClaim &resources_;
    Module module_;
    SX1262 radio_;
    bool bound_ = false;
    bool touched_ = false;
    bool lastStandbyReturnedSuccess_ = false;
    bool configured_ = false;
};
