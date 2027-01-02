// This is a deliberately partial software model of SX1262 SPI. It exercises
// the real pinned RadioLib and our adapter; it is NOT an RF or hardware test.
#include "horizon/HzSx1262RadioLibRx.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

using Rx = HzSx1262Rx;

struct SimHal final : RadioLibHal {
    struct Transaction { std::vector<uint8_t> out; };
    static constexpr uint32_t kCs = 10, kIrq = 11, kReset = 12, kBusy = 13;
    std::vector<Transaction> transactions;
    std::array<uint8_t, 65536> registers{};
    std::array<uint8_t, 256> ram{};
    std::array<uint8_t, 3> status{{180, 249, 177}};
    uint16_t irqFlags = 0, deviceErrors = 0;
    uint8_t length = 0, offset = 0, packetType = 0;
    bool listening = false, busyStuck = false, xoscOnFailure = false;
    uint64_t nowUs = 0;
    int pinCalls = 0, initCalls = 0;
    int failCommand = -1, failRemaining = 0;
    unsigned maxTransfer = 0;

    SimHal() : RadioLibHal(0, 1, 0, 1, 2, 3) { resetModel(); }
    void resetModel() {
        transactions.clear(); registers.fill(0); ram.fill(0);
        const char version[] = "SX1261";
        std::copy_n(reinterpret_cast<const uint8_t *>(version), sizeof(version) - 1,
                    registers.begin() + RADIOLIB_SX126X_REG_VERSION_STRING);
        irqFlags = deviceErrors = 0; length = offset = packetType = 0;
        listening = busyStuck = xoscOnFailure = false;
        nowUs = 0; pinCalls = initCalls = 0; failCommand = -1; failRemaining = 0; maxTransfer = 0;
    }
    void pinMode(uint32_t, uint32_t) override { ++pinCalls; }
    void digitalWrite(uint32_t, uint32_t) override { ++pinCalls; }
    uint32_t digitalRead(uint32_t pin) override { return pin == kBusy && busyStuck ? 1 : 0; }
    void attachInterrupt(uint32_t, void (*)(void), uint32_t) override { assert(false && "adapter must not attach an ISR"); }
    void detachInterrupt(uint32_t) override { assert(false && "adapter must not attach an ISR"); }
    void delay(RadioLibTime_t ms) override { nowUs += 1000ULL * ms; }
    void delayMicroseconds(RadioLibTime_t us) override { nowUs += us; }
    RadioLibTime_t millis() override { return static_cast<RadioLibTime_t>(nowUs / 1000); }
    RadioLibTime_t micros() override { return static_cast<RadioLibTime_t>(nowUs); }
    long pulseIn(uint32_t, uint32_t, RadioLibTime_t) override { return 0; }
    void spiBegin() override { assert(false && "external SPI is owned by caller"); }
    void spiEnd() override { assert(false && "external SPI is owned by caller"); }
    void init() override { ++initCalls; }
    void spiBeginTransaction() override {}
    void spiEndTransaction() override {}
    void yield() override { nowUs += 1000; }

    void spiTransfer(uint8_t *out, size_t n, uint8_t *in) override {
        assert(n && out && in);
        transactions.push_back({std::vector<uint8_t>(out, out + n)});
        maxTransfer = std::max(maxTransfer, static_cast<unsigned>(n));
        std::fill_n(in, n, uint8_t(0));
        if (n > 1) in[1] = 0x22; // a non-error chip status (STDBY_RC, data available)
        const uint8_t cmd = out[0];
        if (failCommand == cmd && --failRemaining == 0) {
            if (n > 1) in[1] = RADIOLIB_SX126X_STATUS_CMD_FAILED;
            if (xoscOnFailure) deviceErrors |= RADIOLIB_SX126X_XOSC_START_ERR;
            failCommand = -1;
            return;
        }
        switch (cmd) {
        case RADIOLIB_SX126X_CMD_READ_REGISTER: {
            assert(n >= 4);
            const auto addr = static_cast<uint16_t>((uint16_t(out[1]) << 8) | out[2]);
            for (size_t i = 4; i < n; ++i) in[i] = registers[(addr + i - 4) & 0xffffU];
            break;
        }
        case RADIOLIB_SX126X_CMD_WRITE_REGISTER: {
            assert(n >= 3);
            const auto addr = static_cast<uint16_t>((uint16_t(out[1]) << 8) | out[2]);
            for (size_t i = 3; i < n; ++i) registers[(addr + i - 3) & 0xffffU] = out[i];
            break;
        }
        case RADIOLIB_SX126X_CMD_SET_PACKET_TYPE: assert(n >= 2); packetType = out[1]; break;
        case RADIOLIB_SX126X_CMD_GET_PACKET_TYPE: assert(n >= 3); in[2] = packetType; break;
        case RADIOLIB_SX126X_CMD_GET_STATUS: if (n >= 3) in[2] = 0x22; break;
        case RADIOLIB_SX126X_CMD_GET_IRQ_STATUS:
            assert(n >= 4); in[2] = static_cast<uint8_t>(irqFlags >> 8); in[3] = static_cast<uint8_t>(irqFlags); break;
        case RADIOLIB_SX126X_CMD_CLEAR_IRQ_STATUS:
            assert(n >= 3); irqFlags &= ~static_cast<uint16_t>((uint16_t(out[1]) << 8) | out[2]); break;
        case RADIOLIB_SX126X_CMD_GET_RX_BUFFER_STATUS:
            assert(n >= 4); in[2] = length; in[3] = offset; break;
        case RADIOLIB_SX126X_CMD_READ_BUFFER:
            assert(n >= 4);
            for (size_t i = 3; i < n; ++i) in[i] = ram[(out[1] + i - 3) & 0xffU];
            break;
        case RADIOLIB_SX126X_CMD_GET_PACKET_STATUS:
            assert(n >= 5); std::copy(status.begin(), status.end(), in + 2); break;
        case RADIOLIB_SX126X_CMD_GET_DEVICE_ERRORS:
            assert(n >= 4); in[2] = static_cast<uint8_t>(deviceErrors >> 8); in[3] = static_cast<uint8_t>(deviceErrors); break;
        case RADIOLIB_SX126X_CMD_CLEAR_DEVICE_ERRORS: deviceErrors = 0; break;
        case RADIOLIB_SX126X_CMD_SET_STANDBY: listening = false; break;
        case RADIOLIB_SX126X_CMD_SET_RX:
            assert(n == 4 && out[1] == 0 && out[2] == 0 && out[3] == 0); // RX single, no timeout
            listening = true; break;
        default: break;
        }
    }

    void inject(uint8_t len, uint8_t start, bool crc = true) {
        assert(listening);
        length = len; offset = start; listening = false; // simulated completion of single RX
        irqFlags = RADIOLIB_SX126X_IRQ_RX_DONE | RADIOLIB_SX126X_IRQ_HEADER_VALID;
        registers[RADIOLIB_SX126X_REG_FREQ_ERROR_RX_CRC] = crc ? 0x10 : 0;
        for (unsigned i = 0; i < len; ++i) ram[(start + i) & 0xffU] = static_cast<uint8_t>(i ^ 0xa5);
    }
    void failOn(uint8_t cmd, int occurrence = 1) { failCommand = cmd; failRemaining = occurrence; }
    size_t count(uint8_t cmd) const {
        return std::count_if(transactions.begin(), transactions.end(), [cmd](const Transaction &t) { return t.out[0] == cmd; });
    }
    const std::vector<uint8_t> &last(uint8_t cmd) const {
        auto found = std::find_if(transactions.rbegin(), transactions.rend(), [cmd](const Transaction &t) { return t.out[0] == cmd; });
        assert(found != transactions.rend());
        return found->out;
    }
    void noTransmit() const {
        for (uint8_t cmd : {RADIOLIB_SX126X_CMD_SET_TX, RADIOLIB_SX126X_CMD_SET_TX_CONTINUOUS_WAVE,
                            RADIOLIB_SX126X_CMD_SET_TX_INFINITE_PREAMBLE, RADIOLIB_SX126X_CMD_WRITE_BUFFER,
                            RADIOLIB_SX126X_CMD_SET_CAD}) assert(count(cmd) == 0);
    }
};

// Synthetic IDs only; this is not a board profile or a statement about wiring.
static HzSx1262ResourcePlan radioPlan()
{
    HzSx1262ResourcePlan p;
    p.cs = SimHal::kCs; p.dio1 = SimHal::kIrq; p.reset = SimHal::kReset; p.busy = SimHal::kBusy;
    p.sck = 20; p.miso = 21; p.mosi = 22; p.spiController = 3; p.powerDomain = 1;
    p.power = HzSx1262ResourcePlan::Power::GpioControlled; p.powerGpio = 23;
    p.inventory = HzSx1262ResourcePlan::Inventory::AssertedComplete;
    return p;
}
struct SimResources {
    HzExclusiveResources registry;
    HzSx1262ResourceClaim claim;
    SimResources() {
        HzExclusiveResources::Conflict conflict;
        assert(claim.acquire(registry, radioPlan(), nullptr, 0, conflict) == HzExclusiveResources::Acquire::Acquired);
        assert(!conflict.found);
    }
};
static HzSx1262RxConfig config()
{
    HzSx1262RxConfig c;
    c.frequencyHz = 868825000; c.bandwidthHz = 250000; c.spreadingFactor = 11;
    c.codingRateDenominator = 5; c.preambleSymbols = 8; c.syncWord = 0x12; c.tcxoMillivolts = 3300;
    c.lowDataRateOptimize = HzSx1262RxConfig::Switch::Off;
    c.regulator = HzSx1262RxConfig::Regulator::DcDc;
    c.rfSwitch = HzSx1262RxConfig::RfSwitch::Dio2;
    return c;
}
static void empty(const HzSx1262RxPacket &p) {
    assert(p.length == 0 && std::all_of(p.bytes.begin(), p.bytes.end(), [](uint8_t x) { return x == 0; }));
    assert(std::all_of(p.rawPacketStatus.begin(), p.rawPacketStatus.end(), [](uint8_t x) { return x == 0; }));
}
static void expectData(const HzSx1262RxPacket &p, size_t n, const SimHal &hal) {
    assert(p.length == n && p.rawPacketStatus == hal.status);
    for (size_t i = 0; i < n; ++i) assert(p.bytes[i] == static_cast<uint8_t>(i ^ 0xa5));
    for (size_t i = n; i < p.bytes.size(); ++i) assert(p.bytes[i] == 0);
}
static void expectFrequency(const SimHal &hal, uint32_t requestedHz) {
    const auto &cmd = hal.last(RADIOLIB_SX126X_CMD_SET_RF_FREQUENCY);
    assert(cmd.size() == 5);
    const uint32_t raw = (uint32_t(cmd[1]) << 24) | (uint32_t(cmd[2]) << 16) | (uint32_t(cmd[3]) << 8) | cmd[4];
    const uint64_t hz = (uint64_t(raw) * 32000000ULL + (1ULL << 24)) >> 25;
    const uint64_t delta = hz > requestedHz ? hz - requestedHz : requestedHz - hz;
    assert(delta <= 100); // approximate RadioLib float conversion, NOT RF calibration
}

static void invalidResources(SimHal &hal)
{
    using A = HzExclusiveResources::Acquire;
    for (int invalid = 0; invalid < 13; ++invalid) {
        hal.resetModel(); auto p = radioPlan();
        HzExclusiveResources registry;
        HzExclusiveResources::Claim other;
        HzExclusiveResources::Conflict conflict;
        HzSx1262ResourceClaim claim;
        if (invalid == 0) p.cs = RADIOLIB_NC;
        if (invalid == 1) p.reset = p.cs;
        if (invalid == 2) p.busy = p.dio1;
        if (invalid == 3) p.dio1 = RADIOLIB_NC;
        if (invalid == 4) p.power = HzSx1262ResourcePlan::Power::Unspecified;
        if (invalid == 5) p.sck = p.miso;
        if (invalid == 6) p.mosi = RADIOLIB_NC;
        if (invalid == 7) p.spiController = RADIOLIB_NC;
        if (invalid == 8) p.powerDomain = RADIOLIB_NC;
        if (invalid == 9) p.powerGpio = p.busy;
        if (invalid == 10) p.powerGpio = RADIOLIB_NC;
        if (invalid == 12) p.inventory = HzSx1262ResourcePlan::Inventory::Unspecified;
        if (invalid == 11) {
            const auto displayReset = HzResourceKey::gpio(p.reset);
            assert(registry.acquire(other, &displayReset, 1, conflict) == A::Acquired);
        }
        auto result = claim.acquire(registry, p, nullptr, 0, conflict);
        assert(result == (invalid == 11 ? A::Conflict : A::Invalid));
        assert(conflict.found == (invalid == 11));
        assert(claim.state() == HzSx1262ResourceClaim::State::Empty);
        HzSx1262RadioLibRx device(hal, claim); Rx rx(device);
        assert(hal.transactions.empty() && !hal.pinCalls && !hal.initCalls);
        assert(rx.begin(config()) == Rx::Begin::DeviceError);
        assert(rx.errorStage() == Rx::Stage::Configure && rx.deviceError() == HzSx1262RadioLibRx::kInvalidResources);
        assert(hal.transactions.empty() && !hal.pinCalls && !hal.initCalls);
        assert(rx.stop() == Rx::Stop::Stopped);
        assert(hal.transactions.empty() && !hal.pinCalls && !hal.initCalls);
    }
}

static void resourceLifecycle(SimHal &hal)
{
    using A = HzExclusiveResources::Acquire;
    using State = HzSx1262ResourceClaim::State;
    using Release = HzSx1262ResourceClaim::Release;
    using Safe = HzSx1262ResourceClaim::SafeToRelease;
    const auto reset = HzResourceKey::gpio(SimHal::kReset);
    HzExclusiveResources::Conflict conflict;

    // A second adapter cannot bind the same reservation. Releasing it is
    // forbidden throughout the first adapter's lifetime, even after stop().
    hal.resetModel();
    {
        SimResources r; HzExclusiveResources::Claim display;
        {
            HzSx1262RadioLibRx first(hal, r.claim), second(hal, r.claim);
            Rx rx(first), other(second);
            assert(r.claim.state() == State::Bound);
            assert(other.begin(config()) == Rx::Begin::DeviceError);
            assert(other.deviceError() == HzSx1262RadioLibRx::kInvalidResources);
            assert(other.stop() == Rx::Stop::Stopped);
            assert(hal.transactions.empty() && !hal.pinCalls && !hal.initCalls);
            assert(rx.begin(config()) == Rx::Begin::Started);
            assert(r.claim.release(Safe::ExternallyMadeSafe) == Release::Bound);
            assert(r.registry.acquire(display, &reset, 1, conflict) == A::Conflict && conflict.found);
            assert(rx.stop() == Rx::Stop::Stopped);
            assert(r.claim.release(Safe::ExternallyMadeSafe) == Release::Bound);
        }
        assert(r.claim.state() == State::Held);
        assert(r.claim.release(Safe::Unspecified) == Release::NotAcknowledged);
        assert(r.registry.acquire(display, &reset, 1, conflict) == A::Conflict);
        assert(r.claim.release(Safe::ExternallyMadeSafe) == Release::Released);
        assert(r.registry.acquire(display, &reset, 1, conflict) == A::Acquired);
        assert(r.registry.release(display));
    }
    hal.noTransmit();

    // A claim acquired after construction cannot retroactively bind an
    // adapter constructed with an empty plan (which captured invalid pins).
    hal.resetModel();
    {
        HzExclusiveResources registry; HzSx1262ResourceClaim claim;
        {
            HzSx1262RadioLibRx device(hal, claim); Rx rx(device);
            assert(claim.acquire(registry, radioPlan(), nullptr, 0, conflict) == A::Acquired);
            assert(rx.begin(config()) == Rx::Begin::DeviceError);
            assert(rx.deviceError() == HzSx1262RadioLibRx::kInvalidResources);
            assert(rx.stop() == Rx::Stop::Stopped);
            assert(hal.transactions.empty() && !hal.pinCalls && !hal.initCalls);
        }
        assert(claim.state() == State::Held);
        assert(claim.release(Safe::ExternallyMadeSafe) == Release::Released);
    }

    // A failed stop can be retried while the same adapter is still bound.
    hal.resetModel();
    {
        SimResources r;
        {
            HzSx1262RadioLibRx device(hal, r.claim); Rx rx(device);
            assert(rx.begin(config()) == Rx::Begin::Started);
            hal.busyStuck = true;
            assert(rx.stop() == Rx::Stop::DeviceError);
            assert(r.claim.release(Safe::ExternallyMadeSafe) == Release::Bound);
            hal.busyStuck = false;
            assert(rx.stop() == Rx::Stop::Stopped);
        }
        assert(r.claim.state() == State::Held);
        assert(r.claim.release(Safe::ExternallyMadeSafe) == Release::Released);
    }
    hal.noTransmit();

    // No implicit hardware I/O or release from the adapter destructor. A
    // running or unsuccessfully stopped radio remains software-quarantined.
    for (bool failStop : {false, true}) {
        hal.resetModel();
        SimResources r; HzExclusiveResources::Claim competitor;
        size_t beforeDestructor = 0; int pinsBeforeDestructor = 0;
        {
            HzSx1262RadioLibRx device(hal, r.claim); Rx rx(device);
            assert(rx.begin(config()) == Rx::Begin::Started);
            if (failStop) {
                hal.busyStuck = true;
                assert(rx.stop() == Rx::Stop::DeviceError);
                assert(rx.errorStage() == Rx::Stage::Stop);
                hal.busyStuck = false;
            }
            beforeDestructor = hal.transactions.size();
            pinsBeforeDestructor = hal.pinCalls;
        }
        assert(hal.transactions.size() == beforeDestructor && hal.pinCalls == pinsBeforeDestructor);
        assert(r.claim.state() == State::Quarantined);
        assert(r.claim.release(Safe::ExternallyMadeSafe) == Release::Quarantined);
        assert(r.registry.acquire(competitor, &reset, 1, conflict) == A::Conflict && conflict.found);
        hal.noTransmit();
    }

    // Any later chip operation invalidates the last successful standby return,
    // even a read: a new explicit successful stop is needed before destruction.
    hal.resetModel();
    {
        SimResources r;
        {
            HzSx1262RadioLibRx device(hal, r.claim); Rx rx(device);
            assert(rx.begin(config()) == Rx::Begin::Started);
            assert(rx.stop() == Rx::Stop::Stopped);
            HzSx1262RxIrq irq;
            assert(static_cast<IHzSx1262RxDevice &>(device).readIrq(irq) == 0);
        }
        assert(r.claim.state() == State::Quarantined);
    }
    hal.noTransmit();

    // Constructing and destroying an unused adapter does not touch hardware.
    hal.resetModel();
    {
        SimResources r;
        { HzSx1262RadioLibRx device(hal, r.claim); }
        assert(r.claim.state() == State::Held);
        assert(r.claim.release(Safe::ExternallyMadeSafe) == Release::Released);
        assert(hal.transactions.empty() && !hal.pinCalls && !hal.initCalls);
    }
}

static void packetsAndBounds(SimHal &hal)
{
    hal.resetModel(); SimResources resources; HzSx1262RadioLibRx device(hal, resources.claim); Rx rx(device);
    assert(rx.begin(config()) == Rx::Begin::Started && hal.listening);
    assert(hal.initCalls == 1 && hal.count(RADIOLIB_SX126X_CMD_SET_RX) == 1);
    expectFrequency(hal, 868825000);
    assert(hal.count(RADIOLIB_SX126X_CMD_SET_TX_PARAMS) > 0); // library setup, not TX
    // Verify actual encoded RadioLib commands, not just a mock API call.
    assert((hal.last(RADIOLIB_SX126X_CMD_SET_MODULATION_PARAMS) == std::vector<uint8_t>{
        RADIOLIB_SX126X_CMD_SET_MODULATION_PARAMS, 11, RADIOLIB_SX126X_LORA_BW_250_0, 1, 0}));
    assert((hal.last(RADIOLIB_SX126X_CMD_SET_PACKET_PARAMS) == std::vector<uint8_t>{
        RADIOLIB_SX126X_CMD_SET_PACKET_PARAMS, 0, 8, RADIOLIB_SX126X_LORA_HEADER_EXPLICIT,
        255, RADIOLIB_SX126X_LORA_CRC_ON, RADIOLIB_SX126X_LORA_IQ_STANDARD}));
    assert((hal.last(RADIOLIB_SX126X_CMD_SET_DIO2_AS_RF_SWITCH_CTRL) ==
            std::vector<uint8_t>{RADIOLIB_SX126X_CMD_SET_DIO2_AS_RF_SWITCH_CTRL, 1}));
    assert(hal.last(RADIOLIB_SX126X_CMD_SET_DIO3_AS_TCXO_CTRL)[1] == RADIOLIB_SX126X_DIO3_OUTPUT_3_3);
    assert((hal.last(RADIOLIB_SX126X_CMD_SET_REGULATOR_MODE) ==
            std::vector<uint8_t>{RADIOLIB_SX126X_CMD_SET_REGULATOR_MODE, RADIOLIB_SX126X_REGULATOR_DC_DC}));
    const auto &irq = hal.last(RADIOLIB_SX126X_CMD_SET_DIO_IRQ_PARAMS);
    assert(irq.size() == 9);
    const uint16_t all = RADIOLIB_SX126X_IRQ_RX_DONE | RADIOLIB_SX126X_IRQ_HEADER_VALID |
                         RADIOLIB_SX126X_IRQ_HEADER_ERR | RADIOLIB_SX126X_IRQ_CRC_ERR | RADIOLIB_SX126X_IRQ_TIMEOUT;
    const uint16_t wake = all & ~RADIOLIB_SX126X_IRQ_HEADER_VALID;
    assert((uint16_t(irq[1]) << 8 | irq[2]) == all && (uint16_t(irq[3]) << 8 | irq[4]) == wake);
    HzSx1262RxPacket p;
    assert(rx.poll(p) == Rx::Event::Idle); empty(p);
    for (auto item : {std::pair<uint8_t, uint8_t>{1, 0}, {255, 0}, {255, 250}, {8, 253}}) {
        hal.inject(item.first, item.second);
        const auto buffersBefore = hal.count(RADIOLIB_SX126X_CMD_GET_RX_BUFFER_STATUS);
        const auto readsBefore = hal.count(RADIOLIB_SX126X_CMD_READ_BUFFER);
        assert(rx.poll(p) == Rx::Event::Packet && hal.listening);
        expectData(p, item.first, hal);
        assert(hal.count(RADIOLIB_SX126X_CMD_GET_RX_BUFFER_STATUS) == buffersBefore + 1);
        const size_t expectedReads = size_t(item.first) > 256U - item.second ? 2 : 1;
        assert(hal.count(RADIOLIB_SX126X_CMD_READ_BUFFER) == readsBefore + expectedReads);
    }
    // A full 255-byte read uses a 258-byte SPI transfer including header/status.
    assert(hal.maxTransfer >= 258);
    hal.inject(4, 0, false);
    auto readsBefore = hal.count(RADIOLIB_SX126X_CMD_READ_BUFFER);
    assert(rx.poll(p) == Rx::Event::DroppedNoCrc); empty(p);
    assert(hal.count(RADIOLIB_SX126X_CMD_READ_BUFFER) == readsBefore);
    hal.inject(4, 0);
    hal.irqFlags |= RADIOLIB_SX126X_IRQ_CRC_ERR;
    assert(rx.poll(p) == Rx::Event::DroppedCrc); empty(p);
    hal.inject(4, 0);
    hal.irqFlags |= RADIOLIB_SX126X_IRQ_HEADER_ERR;
    assert(rx.poll(p) == Rx::Event::DroppedHeader); empty(p);
    hal.inject(0, 0);
    assert(rx.poll(p) == Rx::Event::DroppedLength); empty(p);
    hal.irqFlags = RADIOLIB_SX126X_IRQ_TIMEOUT;
    assert(rx.poll(p) == Rx::Event::Timeout && hal.listening); empty(p);
    hal.irqFlags = RADIOLIB_SX126X_IRQ_RX_DONE; // no valid header
    assert(rx.poll(p) == Rx::Event::DroppedHeader && hal.listening); empty(p);
    assert(rx.stop() == Rx::Stop::Stopped && !hal.listening);
    // The concrete adapter also rejects bad buffer arguments if the RX seam is
    // used directly, without attempting a transaction. 256 is never a packet.
    IHzSx1262RxDevice &seam = device;
    uint8_t bytes[255] = {};
    const auto count = hal.transactions.size();
    assert(seam.readBuffer(0, nullptr, 1) == HzSx1262RadioLibRx::kInvalidBuffer);
    assert(seam.readBuffer(0, bytes, 0) == HzSx1262RadioLibRx::kInvalidBuffer);
    assert(seam.readBuffer(0, bytes, 256) == HzSx1262RadioLibRx::kInvalidBuffer);
    assert(seam.packetStatus(nullptr) == HzSx1262RadioLibRx::kInvalidBuffer);
    assert(hal.transactions.size() == count);
    hal.noTransmit();
}

static void explicitConfiguration(SimHal &hal)
{
    hal.resetModel(); auto c = config();
    c.frequencyHz = 430000000; c.bandwidthHz = 125000; c.spreadingFactor = 12;
    c.codingRateDenominator = 8; c.preambleSymbols = 12; c.syncWord = 0;
    c.tcxoMillivolts = 0; c.lowDataRateOptimize = HzSx1262RxConfig::Switch::On;
    c.regulator = HzSx1262RxConfig::Regulator::Ldo;
    SimResources resources; HzSx1262RadioLibRx device(hal, resources.claim); Rx rx(device);
    assert(rx.begin(c) == Rx::Begin::Started);
    expectFrequency(hal, 430000000);
    assert((hal.last(RADIOLIB_SX126X_CMD_SET_MODULATION_PARAMS) == std::vector<uint8_t>{
        RADIOLIB_SX126X_CMD_SET_MODULATION_PARAMS, 12, RADIOLIB_SX126X_LORA_BW_125_0, 4, 1}));
    assert((hal.last(RADIOLIB_SX126X_CMD_SET_PACKET_PARAMS) == std::vector<uint8_t>{
        RADIOLIB_SX126X_CMD_SET_PACKET_PARAMS, 0, 12, RADIOLIB_SX126X_LORA_HEADER_EXPLICIT,
        255, RADIOLIB_SX126X_LORA_CRC_ON, RADIOLIB_SX126X_LORA_IQ_STANDARD}));
    assert((hal.last(RADIOLIB_SX126X_CMD_SET_REGULATOR_MODE) ==
            std::vector<uint8_t>{RADIOLIB_SX126X_CMD_SET_REGULATOR_MODE, RADIOLIB_SX126X_REGULATOR_LDO}));
    assert(hal.count(RADIOLIB_SX126X_CMD_SET_DIO3_AS_TCXO_CTRL) == 0);
    assert(hal.registers[RADIOLIB_SX126X_REG_LORA_SYNC_WORD_MSB] == 0x04);
    assert(hal.registers[RADIOLIB_SX126X_REG_LORA_SYNC_WORD_MSB + 1] == 0x04);
    assert(rx.stop() == Rx::Stop::Stopped);
    hal.noTransmit();
}

static void oscillatorFallback(SimHal &hal)
{
    hal.resetModel();
    hal.xoscOnFailure = true;
    // Model the RadioLib fallback path: TCXO startup fails, then an XTAL
    // configuration succeeds. This must not masquerade as the requested 3.3 V.
    hal.failOn(RADIOLIB_SX126X_CMD_SET_PACKET_TYPE);
    SimResources resources; HzSx1262RadioLibRx device(hal, resources.claim); Rx rx(device);
    assert(rx.begin(config()) == Rx::Begin::DeviceError);
    assert(rx.errorStage() == Rx::Stage::Configure && rx.deviceError() == HzSx1262RadioLibRx::kOscillatorFallback);
    assert(hal.count(RADIOLIB_SX126X_CMD_SET_RX) == 0 && !hal.listening);
    assert(rx.stop() == Rx::Stop::Stopped);
    hal.noTransmit();
}

static void errors(SimHal &hal)
{
    const std::array<std::pair<uint8_t, Rx::Stage>, 7> tests = {{
        {RADIOLIB_SX126X_CMD_GET_IRQ_STATUS, Rx::Stage::Irq},
        {RADIOLIB_SX126X_CMD_SET_STANDBY, Rx::Stage::Standby},
        {RADIOLIB_SX126X_CMD_READ_REGISTER, Rx::Stage::HeaderCrc},
        {RADIOLIB_SX126X_CMD_GET_RX_BUFFER_STATUS, Rx::Stage::Length},
        {RADIOLIB_SX126X_CMD_READ_BUFFER, Rx::Stage::Payload},
        {RADIOLIB_SX126X_CMD_GET_PACKET_STATUS, Rx::Stage::PacketStatus},
        {RADIOLIB_SX126X_CMD_SET_RX, Rx::Stage::Arm}
    }};
    for (const auto &test : tests) {
        hal.resetModel(); SimResources resources; HzSx1262RadioLibRx device(hal, resources.claim); Rx rx(device);
        assert(rx.begin(config()) == Rx::Begin::Started);
        hal.inject(20, 250);
        // For a wrapping payload fail on the second read: even the successful
        // first half must never be exposed when the next transaction fails.
        hal.failOn(test.first, test.first == RADIOLIB_SX126X_CMD_READ_BUFFER ? 2 : 1);
        HzSx1262RxPacket p; p.bytes.fill(0xee); p.rawPacketStatus.fill(0xff); p.length = 255;
        assert(rx.poll(p) == Rx::Event::DeviceError); empty(p);
        assert(rx.state() == Rx::State::Fault && rx.errorStage() == test.second && rx.deviceError() != 0);
        const auto count = hal.transactions.size();
        assert(rx.poll(p) == Rx::Event::NotListening && count == hal.transactions.size());
        assert(rx.stop() == Rx::Stop::Stopped);
        assert(rx.begin(config()) == Rx::Begin::Started);
        assert(rx.stop() == Rx::Stop::Stopped);
        hal.noTransmit();
    }
    hal.resetModel(); SimResources resources; HzSx1262RadioLibRx device(hal, resources.claim); Rx rx(device);
    assert(rx.begin(config()) == Rx::Begin::Started);
    hal.busyStuck = true;
    HzSx1262RxPacket p;
    assert(rx.poll(p) == Rx::Event::DeviceError && rx.errorStage() == Rx::Stage::Irq);
    assert(rx.deviceError() == RADIOLIB_ERR_SPI_CMD_TIMEOUT); empty(p);
    hal.busyStuck = false;
    assert(rx.stop() == Rx::Stop::Stopped);
    hal.noTransmit();
}

int main()
{
    // RadioLib stores its first HAL for a global timestamp; keep it alive for
    // the entire process rather than leaving that pointer aimed at a dead fake.
    SimHal hal;
    invalidResources(hal); resourceLifecycle(hal); packetsAndBounds(hal);
    explicitConfiguration(hal); oscillatorFallback(hal); errors(hal);
    std::puts("pinned RadioLib + synthetic SPI model: RX only, resource lifecycle, IRQ/CRC, wrapped 255-byte buffers and faults passed; no hardware");
}
