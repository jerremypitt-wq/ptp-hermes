#pragma once

#if !defined(HORIZON_SX1262_RX_EXPERIMENT)
#error "The experimental SX1262 RX layer must be enabled explicitly"
#endif
#if defined(HORIZON_UI) || defined(HORIZON_PACKET_LINK) || defined(HORIZON_NATIVE_PROBE)
#error "The experimental SX1262 RX layer cannot be combined with current firmware or the radio-free probe"
#endif

#include <array>
#include <stddef.h>
#include <stdint.h>

// Only the subset needed for an initial LoRa experiment: explicit header,
// normal IQ, short-interleaved CR and a REQUIRED payload CRC. No defaults for
// a frequency, network, sync word, oscillator, regulator or LDRO are implied.
// In particular, this is not a regional or legal radio configuration.
struct HzSx1262RxConfig {
    enum class Switch : uint8_t { Unspecified, Off, On };
    enum class Regulator : uint8_t { Unspecified, Ldo, DcDc };
    enum class RfSwitch : uint8_t { Unspecified, Dio2 };

    uint32_t frequencyHz = 0;             // 150..960 MHz; float conversion in RadioLib is approximate
    uint32_t bandwidthHz = 0;             // 125000, 250000, 500000 only
    uint8_t spreadingFactor = 0;          // SF7..SF12
    uint8_t codingRateDenominator = 0;    // 5..8 => 4/5..4/8
    uint16_t preambleSymbols = 0;         // at least 8
    uint16_t syncWord = 256;              // explicitly supply 0..255, including 0 if desired
    uint16_t tcxoMillivolts = UINT16_MAX; // 0 = crystal; otherwise supported DIO3 TCXO voltage
    Switch lowDataRateOptimize = Switch::Unspecified;
    Regulator regulator = Regulator::Unspecified;
    RfSwitch rfSwitch = RfSwitch::Unspecified; // only a DIO2-controlled RF switch is supported
};

// Internal, normalized IRQ snapshot, not a packet or an authentication result.
struct HzSx1262RxIrq {
    bool done = false;
    bool headerValid = false;
    bool headerError = false;
    bool crcError = false;
    bool timeout = false;
};

// RX-only seam. Implementations must stop the receiver before buffer reads,
// validate every transaction, copy no more than length bytes, and return 0
// only on success. Hardware state may be unknown after *any* failure. The
// caller must provide exclusive, serialized access for the device's lifetime.
// No operation in this interface sends, acknowledges, decodes or authenticates.
class IHzSx1262RxDevice
{
  public:
    virtual ~IHzSx1262RxDevice() = default;
    virtual int16_t configure(const HzSx1262RxConfig &config) = 0;
    virtual int16_t armSingle() = 0;
    virtual int16_t standby() = 0;
    virtual int16_t readIrq(HzSx1262RxIrq &irq) = 0;
    virtual int16_t payloadCrcPresent(bool &present) = 0;
    virtual int16_t bufferInfo(size_t &length, uint8_t &offset) = 0;
    virtual int16_t readBuffer(uint8_t offset, uint8_t *destination, size_t length) = 0;
    virtual int16_t packetStatus(uint8_t status[3]) = 0;
};

// A raw physical packet. CRC is error detection, NOT authentication: never
// pass these bytes to receiveAuthenticated(), a relay, UI or persistent store
// without a separately designed codec, identity checks and replay protection.
struct HzSx1262RxPacket {
    std::array<uint8_t, 255> bytes{};
    size_t length = 0;
    // Uninterpreted SX126x GetPacketStatus bytes. Their physical meaning and
    // calibration require validation on the actual radio and modulation.
    std::array<uint8_t, 3> rawPacketStatus{};
};

// Experimental, single-owner/polling state machine. No heap or callbacks;
// NOT thread/ISR safe. All calls, including stop and destruction of the device,
// must be serialized by the caller. Destruction does NOT stop the hardware;
// call stop() and handle any failure before releasing resources. Poll
// regularly: there is no packet queue. In single RX mode each packet/error
// incurs a blind gap until re-arming.
// A failed chip operation enters Fault, clears the output, and never retries
// automatically. Explicit stop() is required before a fresh begin(). A stop
// failure means hardware state is UNKNOWN; it does not prove the radio stopped.
// 'Listening' records successful commands only; it is not a hardware health
// check, nor a guarantee that packets cannot be lost.
class HzSx1262Rx
{
  public:
    enum class State : uint8_t { Stopped, Listening, Fault };
    enum class Begin : uint8_t { Started, InvalidConfig, NotStopped, DeviceError };
    enum class Stop : uint8_t { Stopped, AlreadyStopped, DeviceError };
    enum class Event : uint8_t {
        Idle, Packet, DroppedHeader, DroppedCrc, DroppedNoCrc, DroppedLength,
        Timeout, NotListening, DeviceError
    };
    enum class Stage : uint8_t {
        None, Configure, Arm, Irq, Standby, HeaderCrc, Length, Payload, PacketStatus, Stop
    };

    explicit HzSx1262Rx(IHzSx1262RxDevice &device) : device_(device) {}
    HzSx1262Rx(const HzSx1262Rx &) = delete;
    HzSx1262Rx &operator=(const HzSx1262Rx &) = delete;
    HzSx1262Rx(HzSx1262Rx &&) = delete;
    HzSx1262Rx &operator=(HzSx1262Rx &&) = delete;

    static bool validConfig(const HzSx1262RxConfig &config);
    Begin begin(const HzSx1262RxConfig &config);
    Stop stop();
    // Clears the whole output on entry and on any later error. A Packet is
    // returned only after all reads AND the next arm succeed; ownership of
    // the copy belongs to the caller. On all other events length is zero.
    Event poll(HzSx1262RxPacket &packet);

    State state() const { return state_; }
    Stage errorStage() const { return errorStage_; }
    int16_t deviceError() const { return deviceError_; }

  private:
    void fault(Stage stage, int16_t error);
    Event fail(Stage stage, int16_t error, HzSx1262RxPacket &packet);
    Event rearm(Event event, HzSx1262RxPacket &packet);

    IHzSx1262RxDevice &device_;
    State state_ = State::Stopped;
    Stage errorStage_ = Stage::None;
    int16_t deviceError_ = 0;
};
