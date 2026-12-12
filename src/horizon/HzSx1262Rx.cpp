// Deliberately empty in all existing application and firmware builds.
#if defined(HORIZON_SX1262_RX_EXPERIMENT)
#include "horizon/HzSx1262Rx.h"

bool HzSx1262Rx::validConfig(const HzSx1262RxConfig &c)
{
    if (c.frequencyHz < 150000000UL || c.frequencyHz > 960000000UL ||
        (c.bandwidthHz != 125000UL && c.bandwidthHz != 250000UL && c.bandwidthHz != 500000UL) ||
        c.spreadingFactor < 7 || c.spreadingFactor > 12 ||
        c.codingRateDenominator < 5 || c.codingRateDenominator > 8 ||
        c.preambleSymbols < 8 || c.syncWord > 255)
        return false;

    switch (c.tcxoMillivolts) {
    case 0: case 1600: case 1700: case 1800: case 2200:
    case 2400: case 2700: case 3000: case 3300:
        break;
    default:
        return false;
    }
    return (c.lowDataRateOptimize == HzSx1262RxConfig::Switch::Off ||
            c.lowDataRateOptimize == HzSx1262RxConfig::Switch::On) &&
           (c.regulator == HzSx1262RxConfig::Regulator::Ldo ||
            c.regulator == HzSx1262RxConfig::Regulator::DcDc) &&
           c.rfSwitch == HzSx1262RxConfig::RfSwitch::Dio2;
}

void HzSx1262Rx::fault(Stage stage, int16_t error)
{
    state_ = State::Fault;
    errorStage_ = stage;
    deviceError_ = error;
}

HzSx1262Rx::Begin HzSx1262Rx::begin(const HzSx1262RxConfig &config)
{
    if (state_ != State::Stopped)
        return Begin::NotStopped;
    if (!validConfig(config))
        return Begin::InvalidConfig; // no hardware access

    errorStage_ = Stage::None;
    deviceError_ = 0;
    int16_t error = device_.configure(config);
    if (error != 0) {
        fault(Stage::Configure, error);
        return Begin::DeviceError;
    }
    error = device_.armSingle();
    if (error != 0) {
        fault(Stage::Arm, error);
        return Begin::DeviceError;
    }
    state_ = State::Listening;
    return Begin::Started;
}

HzSx1262Rx::Stop HzSx1262Rx::stop()
{
    if (state_ == State::Stopped)
        return Stop::AlreadyStopped;
    const int16_t error = device_.standby();
    if (error != 0) {
        fault(Stage::Stop, error);
        return Stop::DeviceError;
    }
    state_ = State::Stopped;
    errorStage_ = Stage::None;
    deviceError_ = 0;
    return Stop::Stopped;
}

HzSx1262Rx::Event HzSx1262Rx::fail(Stage stage, int16_t error, HzSx1262RxPacket &packet)
{
    packet = HzSx1262RxPacket{};
    fault(stage, error);
    return Event::DeviceError;
}

HzSx1262Rx::Event HzSx1262Rx::rearm(Event event, HzSx1262RxPacket &packet)
{
    const int16_t error = device_.armSingle();
    if (error != 0)
        return fail(Stage::Arm, error, packet);
    return event;
}

HzSx1262Rx::Event HzSx1262Rx::poll(HzSx1262RxPacket &packet)
{
    packet = HzSx1262RxPacket{};
    if (state_ != State::Listening)
        return Event::NotListening;

    HzSx1262RxIrq irq;
    int16_t error = device_.readIrq(irq);
    if (error != 0)
        return fail(Stage::Irq, error, packet);
    if (!irq.done && !irq.headerError && !irq.crcError && !irq.timeout)
        return Event::Idle;

    // Freeze even on an error IRQ. This is deliberately done before reading
    // the header or buffer; it may discard a packet already being received.
    error = device_.standby();
    if (error != 0)
        return fail(Stage::Standby, error, packet);

    // Conflicting flags fail closed; never deliver a partly decoded packet.
    if (irq.headerError || (irq.done && !irq.headerValid))
        return rearm(Event::DroppedHeader, packet);
    if (irq.crcError)
        return rearm(Event::DroppedCrc, packet);
    if (irq.timeout)
        return rearm(Event::Timeout, packet);

    // In explicit-header LoRa, the sender may announce that its payload has
    // no CRC even if the local modem has CRC enabled. Check the received header.
    bool hasCrc = false;
    error = device_.payloadCrcPresent(hasCrc);
    if (error != 0)
        return fail(Stage::HeaderCrc, error, packet);
    if (!hasCrc)
        return rearm(Event::DroppedNoCrc, packet);

    size_t length = 0;
    uint8_t offset = 0;
    error = device_.bufferInfo(length, offset);
    if (error != 0)
        return fail(Stage::Length, error, packet);
    if (length == 0 || length > packet.bytes.size())
        return rearm(Event::DroppedLength, packet);

    error = device_.readBuffer(offset, packet.bytes.data(), length);
    if (error != 0)
        return fail(Stage::Payload, error, packet);
    error = device_.packetStatus(packet.rawPacketStatus.data());
    if (error != 0)
        return fail(Stage::PacketStatus, error, packet);
    packet.length = length;
    return rearm(Event::Packet, packet);
}
#endif // HORIZON_SX1262_RX_EXPERIMENT
