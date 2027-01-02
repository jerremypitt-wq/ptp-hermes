#include "horizon/HzSx1262Rx.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

using Rx = HzSx1262Rx;

static HzSx1262RxConfig validConfig()
{
    HzSx1262RxConfig c;
    c.frequencyHz = 868825000; // synthetic host input, not a hardware/legal recommendation
    c.bandwidthHz = 250000;
    c.spreadingFactor = 11;
    c.codingRateDenominator = 5;
    c.preambleSymbols = 8;
    c.syncWord = 0x12;
    c.tcxoMillivolts = 3300;
    c.lowDataRateOptimize = HzSx1262RxConfig::Switch::Off;
    c.regulator = HzSx1262RxConfig::Regulator::DcDc;
    c.rfSwitch = HzSx1262RxConfig::RfSwitch::Dio2;
    return c;
}

struct Fake final : IHzSx1262RxDevice {
    enum class Op { None, Configure, Arm, Standby, Irq, Crc, Length, Payload, Status };
    static constexpr int16_t kError = -4321;
    Op failure = Op::None;
    HzSx1262RxIrq irq;
    bool hasCrc = true;
    size_t length = 3;
    uint8_t offset = 250;
    std::array<uint8_t, 255> payload{};
    std::vector<Op> calls;
    bool trace = true;
    bool receiving = false;
    Fake() { for (size_t i = 0; i < payload.size(); ++i) payload[i] = static_cast<uint8_t>(i ^ 0xa5); }
    int16_t step(Op op) {
        if (trace) calls.push_back(op);
        return failure == op ? kError : 0;
    }
    int16_t configure(const HzSx1262RxConfig &) override { return step(Op::Configure); }
    int16_t armSingle() override {
        const auto error = step(Op::Arm);
        if (!error) receiving = true;
        return error;
    }
    int16_t standby() override {
        const auto error = step(Op::Standby);
        if (!error) receiving = false;
        return error;
    }
    int16_t readIrq(HzSx1262RxIrq &out) override {
        const auto error = step(Op::Irq);
        out = irq; // simulate a backend that writes output even when failing
        return error;
    }
    int16_t payloadCrcPresent(bool &out) override {
        assert(!receiving);
        const auto error = step(Op::Crc);
        out = hasCrc;
        return error;
    }
    int16_t bufferInfo(size_t &outLength, uint8_t &outOffset) override {
        assert(!receiving);
        const auto error = step(Op::Length);
        outLength = length;
        outOffset = offset;
        return error;
    }
    int16_t readBuffer(uint8_t suppliedOffset, uint8_t *out, size_t n) override {
        assert(!receiving && suppliedOffset == offset && out && n > 0 && n <= payload.size());
        const auto error = step(Op::Payload);
        std::copy_n(payload.data(), n, out); // even on error the partial buffer must be cleared
        return error;
    }
    int16_t packetStatus(uint8_t out[3]) override {
        assert(!receiving && out);
        const auto error = step(Op::Status);
        out[0] = 42; out[1] = 43; out[2] = 44;
        return error;
    }
};

static void clean(const HzSx1262RxPacket &p)
{
    assert(p.length == 0);
    assert(std::all_of(p.bytes.begin(), p.bytes.end(), [](uint8_t x) { return x == 0; }));
    assert(std::all_of(p.rawPacketStatus.begin(), p.rawPacketStatus.end(), [](uint8_t x) { return x == 0; }));
}

static void configTests()
{
    const auto valid = validConfig();
    assert(Rx::validConfig(valid));
    assert(!Rx::validConfig(HzSx1262RxConfig{}));
    auto c = valid;
    c.frequencyHz = 149999999; assert(!Rx::validConfig(c));
    c.frequencyHz = 150000000; assert(Rx::validConfig(c));
    c.frequencyHz = 960000000; assert(Rx::validConfig(c));
    c.frequencyHz = 960000001; assert(!Rx::validConfig(c));
    c = valid; c.bandwidthHz = 125000; assert(Rx::validConfig(c));
    c.bandwidthHz = 500000; assert(Rx::validConfig(c));
    c.bandwidthHz = 249999; assert(!Rx::validConfig(c));
    c = valid; c.spreadingFactor = 6; assert(!Rx::validConfig(c));
    c.spreadingFactor = 7; assert(Rx::validConfig(c));
    c.spreadingFactor = 12; assert(Rx::validConfig(c));
    c.spreadingFactor = 13; assert(!Rx::validConfig(c));
    c = valid; c.codingRateDenominator = 4; assert(!Rx::validConfig(c));
    c.codingRateDenominator = 8; assert(Rx::validConfig(c));
    c.codingRateDenominator = 9; assert(!Rx::validConfig(c));
    c = valid; c.preambleSymbols = 7; assert(!Rx::validConfig(c));
    c.preambleSymbols = UINT16_MAX; assert(Rx::validConfig(c));
    c = valid; c.syncWord = 0; assert(Rx::validConfig(c));
    c.syncWord = 255; assert(Rx::validConfig(c));
    c.syncWord = 256; assert(!Rx::validConfig(c));
    for (uint16_t voltage : {0, 1600, 1700, 1800, 2200, 2400, 2700, 3000, 3300}) {
        c = valid; c.tcxoMillivolts = voltage; assert(Rx::validConfig(c));
    }
    for (uint16_t voltage : {1, 1500, 1650, 3301, UINT16_MAX}) {
        c = valid; c.tcxoMillivolts = voltage; assert(!Rx::validConfig(c));
    }
    c = valid; c.lowDataRateOptimize = HzSx1262RxConfig::Switch::Unspecified; assert(!Rx::validConfig(c));
    c.lowDataRateOptimize = static_cast<HzSx1262RxConfig::Switch>(255); assert(!Rx::validConfig(c));
    c = valid; c.regulator = HzSx1262RxConfig::Regulator::Unspecified; assert(!Rx::validConfig(c));
    c.regulator = static_cast<HzSx1262RxConfig::Regulator>(255); assert(!Rx::validConfig(c));
    c = valid; c.rfSwitch = HzSx1262RxConfig::RfSwitch::Unspecified; assert(!Rx::validConfig(c));
    c.rfSwitch = static_cast<HzSx1262RxConfig::RfSwitch>(255); assert(!Rx::validConfig(c));

    Fake f; Rx rx(f); HzSx1262RxPacket packet;
    assert(rx.begin(HzSx1262RxConfig{}) == Rx::Begin::InvalidConfig);
    assert(f.calls.empty() && rx.state() == Rx::State::Stopped);
    packet.bytes.fill(99);
    assert(rx.poll(packet) == Rx::Event::NotListening); clean(packet);
    assert(rx.stop() == Rx::Stop::AlreadyStopped && f.calls.empty());
}

static void packetAndFlagTests()
{
    Fake f; Rx rx(f); HzSx1262RxPacket p;
    assert(rx.begin(validConfig()) == Rx::Begin::Started);
    assert(rx.begin(validConfig()) == Rx::Begin::NotStopped);
    assert((f.calls == std::vector<Fake::Op>{Fake::Op::Configure, Fake::Op::Arm}));
    f.calls.clear();
    f.irq.headerValid = true; // not a terminal IRQ on its own
    p.bytes.fill(123);
    assert(rx.poll(p) == Rx::Event::Idle); clean(p);
    assert((f.calls == std::vector<Fake::Op>{Fake::Op::Irq}));

    for (size_t n : {size_t(1), size_t(2), size_t(254), size_t(255)}) {
        f.calls.clear(); f.length = n;
        f.irq = {}; f.irq.done = true; f.irq.headerValid = true;
        assert(rx.poll(p) == Rx::Event::Packet);
        assert(p.length == n && f.receiving);
        assert(std::equal(p.bytes.begin(), p.bytes.begin() + n, f.payload.begin()));
        assert(std::all_of(p.bytes.begin() + n, p.bytes.end(), [](uint8_t x) { return x == 0; }));
        assert((p.rawPacketStatus == std::array<uint8_t, 3>{42, 43, 44}));
        assert((f.calls == std::vector<Fake::Op>{Fake::Op::Irq, Fake::Op::Standby, Fake::Op::Crc,
                                                Fake::Op::Length, Fake::Op::Payload, Fake::Op::Status, Fake::Op::Arm}));
    }

    // Exhaust every combination of the five relevant flags and CRC presence.
    // Header errors take precedence, including contradictory valid+error IRQs.
    f.length = 3;
    for (unsigned bits = 0; bits < 32; ++bits) {
        for (unsigned crc = 0; crc < 2; ++crc) {
            f.irq.done = bits & 1; f.irq.headerValid = bits & 2; f.irq.headerError = bits & 4;
            f.irq.crcError = bits & 8; f.irq.timeout = bits & 16; f.hasCrc = crc;
            Rx::Event expected;
            if (!(bits & (1 | 4 | 8 | 16))) expected = Rx::Event::Idle;
            else if ((bits & 4) || ((bits & 1) && !(bits & 2))) expected = Rx::Event::DroppedHeader;
            else if (bits & 8) expected = Rx::Event::DroppedCrc;
            else if (bits & 16) expected = Rx::Event::Timeout;
            else if (!crc) expected = Rx::Event::DroppedNoCrc;
            else expected = Rx::Event::Packet;
            p.bytes.fill(0xff); p.rawPacketStatus.fill(0xff); p.length = 255;
            assert(rx.poll(p) == expected && rx.state() == Rx::State::Listening);
            if (expected != Rx::Event::Packet) clean(p); else assert(p.length == 3);
        }
    }
    f.irq = {}; f.irq.done = f.irq.headerValid = true; f.hasCrc = true;
    for (size_t n : {size_t(0), size_t(256), SIZE_MAX}) {
        f.length = n;
        assert(rx.poll(p) == Rx::Event::DroppedLength); clean(p);
    }
    assert(rx.stop() == Rx::Stop::Stopped);
    assert(rx.stop() == Rx::Stop::AlreadyStopped);
}

static void failureTests()
{
    for (auto failed : {Fake::Op::Configure, Fake::Op::Arm}) {
        Fake f; Rx rx(f); f.failure = failed;
        assert(rx.begin(validConfig()) == Rx::Begin::DeviceError);
        assert(rx.state() == Rx::State::Fault && rx.deviceError() == Fake::kError);
        assert(rx.errorStage() == (failed == Fake::Op::Configure ? Rx::Stage::Configure : Rx::Stage::Arm));
        const auto count = f.calls.size();
        HzSx1262RxPacket p; p.bytes.fill(0xff);
        assert(rx.poll(p) == Rx::Event::NotListening); clean(p);
        assert(rx.begin(validConfig()) == Rx::Begin::NotStopped && count == f.calls.size());
        f.failure = Fake::Op::Standby;
        assert(rx.stop() == Rx::Stop::DeviceError && rx.state() == Rx::State::Fault);
        assert(rx.errorStage() == Rx::Stage::Stop && rx.deviceError() == Fake::kError);
        f.failure = Fake::Op::None;
        assert(rx.stop() == Rx::Stop::Stopped && rx.errorStage() == Rx::Stage::None);
        assert(rx.begin(validConfig()) == Rx::Begin::Started);
        assert(rx.stop() == Rx::Stop::Stopped);
    }

    const std::array<std::pair<Fake::Op, Rx::Stage>, 7> errors = {{
        {Fake::Op::Irq, Rx::Stage::Irq}, {Fake::Op::Standby, Rx::Stage::Standby},
        {Fake::Op::Crc, Rx::Stage::HeaderCrc}, {Fake::Op::Length, Rx::Stage::Length},
        {Fake::Op::Payload, Rx::Stage::Payload}, {Fake::Op::Status, Rx::Stage::PacketStatus},
        {Fake::Op::Arm, Rx::Stage::Arm}
    }};
    for (const auto &test : errors) {
        Fake f; Rx rx(f); HzSx1262RxPacket p;
        assert(rx.begin(validConfig()) == Rx::Begin::Started);
        f.irq.done = f.irq.headerValid = true;
        f.failure = test.first;
        p.bytes.fill(0xff); p.rawPacketStatus.fill(0xff); p.length = 255;
        assert(rx.poll(p) == Rx::Event::DeviceError); clean(p);
        assert(rx.state() == Rx::State::Fault && rx.errorStage() == test.second && rx.deviceError() == Fake::kError);
        const auto count = f.calls.size();
        assert(rx.poll(p) == Rx::Event::NotListening && f.calls.size() == count);
        f.failure = Fake::Op::None;
        assert(rx.stop() == Rx::Stop::Stopped);
        assert(rx.begin(validConfig()) == Rx::Begin::Started);
        assert(rx.stop() == Rx::Stop::Stopped);
    }
}

static uint32_t rng(uint32_t &state) { state ^= state << 13; state ^= state >> 17; state ^= state << 5; return state; }

// Independent transition model, including failed calls on reachable paths.
static void randomizedModel()
{
    for (uint32_t seed = 1; seed <= 8; ++seed) {
        uint32_t random = seed * 0x9e3779b9U;
        Fake f; f.trace = false; Rx rx(f); HzSx1262RxPacket p;
        Rx::State state = Rx::State::Stopped;
        Rx::Stage stage = Rx::Stage::None;
        int16_t code = 0;
        for (unsigned i = 0; i < 25000; ++i) {
            const unsigned action = rng(random) % 3;
            const auto failure = static_cast<Fake::Op>(rng(random) % 9);
            f.failure = failure;
            if (action == 0) {
                auto c = validConfig();
                if ((rng(random) % 8) == 0) c.syncWord = 256;
                Rx::Begin expected;
                if (state != Rx::State::Stopped) expected = Rx::Begin::NotStopped;
                else if (!Rx::validConfig(c)) expected = Rx::Begin::InvalidConfig;
                else if (failure == Fake::Op::Configure || failure == Fake::Op::Arm) {
                    expected = Rx::Begin::DeviceError; state = Rx::State::Fault;
                    stage = failure == Fake::Op::Configure ? Rx::Stage::Configure : Rx::Stage::Arm;
                    code = Fake::kError;
                } else {
                    expected = Rx::Begin::Started; state = Rx::State::Listening; stage = Rx::Stage::None; code = 0;
                }
                assert(rx.begin(c) == expected);
            } else if (action == 1) {
                Rx::Stop expected;
                if (state == Rx::State::Stopped) expected = Rx::Stop::AlreadyStopped;
                else if (failure == Fake::Op::Standby) {
                    expected = Rx::Stop::DeviceError; state = Rx::State::Fault; stage = Rx::Stage::Stop; code = Fake::kError;
                } else {
                    expected = Rx::Stop::Stopped; state = Rx::State::Stopped; stage = Rx::Stage::None; code = 0;
                }
                assert(rx.stop() == expected);
            } else {
                const unsigned bits = rng(random) % 32;
                f.irq.done = bits & 1; f.irq.headerValid = bits & 2; f.irq.headerError = bits & 4;
                f.irq.crcError = bits & 8; f.irq.timeout = bits & 16;
                f.hasCrc = (rng(random) & 1) != 0;
                f.length = (rng(random) % 20 == 0) ? 0 : ((rng(random) % 20 == 0) ? 256 : 1 + rng(random) % 255);
                Rx::Event expected = Rx::Event::NotListening;
                Rx::Stage failedStage = Rx::Stage::None;
                if (state == Rx::State::Listening) {
                    if (failure == Fake::Op::Irq) failedStage = Rx::Stage::Irq;
                    else if (!(bits & (1 | 4 | 8 | 16))) expected = Rx::Event::Idle;
                    else if (failure == Fake::Op::Standby) failedStage = Rx::Stage::Standby;
                    else {
                        if ((bits & 4) || ((bits & 1) && !(bits & 2))) expected = Rx::Event::DroppedHeader;
                        else if (bits & 8) expected = Rx::Event::DroppedCrc;
                        else if (bits & 16) expected = Rx::Event::Timeout;
                        else if (failure == Fake::Op::Crc) failedStage = Rx::Stage::HeaderCrc;
                        else if (!f.hasCrc) expected = Rx::Event::DroppedNoCrc;
                        else if (failure == Fake::Op::Length) failedStage = Rx::Stage::Length;
                        else if (!f.length || f.length > 255) expected = Rx::Event::DroppedLength;
                        else if (failure == Fake::Op::Payload) failedStage = Rx::Stage::Payload;
                        else if (failure == Fake::Op::Status) failedStage = Rx::Stage::PacketStatus;
                        else expected = Rx::Event::Packet;
                        if (failedStage == Rx::Stage::None && failure == Fake::Op::Arm) failedStage = Rx::Stage::Arm;
                    }
                    if (failedStage != Rx::Stage::None) {
                        expected = Rx::Event::DeviceError; state = Rx::State::Fault; stage = failedStage; code = Fake::kError;
                    }
                }
                p.bytes.fill(0xff); p.rawPacketStatus.fill(0xff); p.length = 255;
                assert(rx.poll(p) == expected);
                if (expected == Rx::Event::Packet) {
                    assert(p.length == f.length && std::equal(p.bytes.begin(), p.bytes.begin() + p.length, f.payload.begin()));
                } else clean(p);
            }
            assert(rx.state() == state && rx.errorStage() == stage && rx.deviceError() == code);
        }
    }
    std::puts("200000 modelled RX operations across 8 seeds; synthetic device, no radio");
}

int main()
{
    configTests(); packetAndFlagTests(); failureTests(); randomizedModel();
    std::puts("bounded RX state and injected failures passed; no authentication or hardware");
}
