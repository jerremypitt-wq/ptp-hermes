#include "horizon/HorizonMeshtasticRadio.h"
#include "horizon/HorizonTimeSync.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>

static_assert(!std::is_copy_constructible<GmMeshtasticController>::value, "controller must not be copied");
static_assert(!std::is_copy_assignable<GmMeshtasticController>::value, "controller must not be copied");
static_assert(!std::is_move_constructible<GmMeshtasticController>::value, "controller address must stay stable");
static_assert(!std::is_move_assignable<GmMeshtasticController>::value, "controller address must stay stable");

class RecordingController : public GmMeshtasticController
{
  public:
    uint32_t to = 0, timestamp = 0, requestId = 0;
    uint8_t channel = 0, hopLimit = 0;
    bool usePkc = false, wantRsp = false, rawResult = true;
    meshtastic_PortNum port = meshtastic_PortNum_PRIVATE_APP;
    size_t rawLen = 0;
    int texts = 0, raw = 0, clears = 0;
    std::array<unsigned char, meshtastic_Constants_DATA_PAYLOAD_LEN> bytes{};
    std::string text;
    NodeStore &testNodes() { return meshtasticNodes(); }

    void sendTextMessage(uint32_t t, uint8_t ch, uint8_t hop, uint32_t ts, uint32_t req,
                         bool pkc, const char *msg) override
    {
        ++texts;
        to = t; channel = ch; hopLimit = hop; timestamp = ts; requestId = req; usePkc = pkc;
        text = msg;
        // Реальный ViewController::send считывает весь буфер, а не strlen.
        std::copy(msg, msg + bytes.size(), bytes.begin());
    }

    void removeTextMessages(uint32_t from, uint32_t dest, uint8_t ch) override
    {
        assert(from == 0 && dest == 0 && ch == 0);
        ++clears;
    }

  protected:
    bool send(uint32_t t, uint8_t ch, uint8_t hop, uint32_t req, meshtastic_PortNum p, bool response,
              bool pkc, const unsigned char *payload, size_t len) override
    {
        ++raw;
        to = t; channel = ch; hopLimit = hop; requestId = req; port = p; wantRsp = response; usePkc = pkc;
        rawLen = len;
        std::copy(payload, payload + bytes.size(), bytes.begin());
        return rawResult;
    }
};

static void testTimeCodec()
{
    uint8_t buf[10]{};
    uint32_t value = 17;
    assert(!HzTimeSync::decode(nullptr, 8, value) && value == 17);
    HzTimeSync::encode(0xA1B2C3D4u, buf);
    const uint8_t expected[] = {'G', 'M', 'T', '1', 0xD4, 0xC3, 0xB2, 0xA1};
    assert(std::memcmp(buf, expected, 8) == 0);
    for (size_t len = 0; len < 8; ++len) {
        assert(!HzTimeSync::decode(buf, len, value));
        assert(value == 17);
    }
    assert(HzTimeSync::decode(buf, sizeof(buf), value) && value == 0xA1B2C3D4u);
    buf[0] = 'X';
    value = 19;
    assert(!HzTimeSync::decode(buf, sizeof(buf), value) && value == 19);
    for (uint32_t v : {0u, 1u, 1704067200u, 2082758400u, 0xFFFFFFFFu}) {
        HzTimeSync::encode(v, buf);
        assert(HzTimeSync::decode(buf, 8, value) && value == v);
    }
}

static void testAdapter()
{
    RecordingController adapter;
    IHzRadioTx &radio = adapter;
    HzTextOptions opt{3, 4, 1704067200u, 123};
    // Пустой NodeStore уже принадлежит контроллеру. Личка без подходящих
    // сведений в экранном кэше не передаётся нижнему уровню.
    assert(adapter.nodeCount() == 0);
    std::string utf8 = "Привет, Горизонт!";
    assert(radio.sendChannelText(opt, utf8.c_str()) == HzTxResult::Unknown);
    assert(adapter.texts == 1 && adapter.to == 0xFFFFFFFFu && !adapter.usePkc);
    assert(adapter.channel == 3 && adapter.hopLimit == 4 && adapter.timestamp == 1704067200u &&
           adapter.requestId == 123 && adapter.text == utf8);
    for (size_t i = utf8.size(); i < adapter.bytes.size(); ++i)
        assert(adapter.bytes[i] == 0);

    NodeStore &store = adapter.testNodes();
    assert(radio.sendDirectText(42, opt, "unknown") == HzTxResult::Rejected);
    assert(radio.sendDirectText(0, opt, "zero") == HzTxResult::Rejected);
    assert(radio.sendDirectText(0xFFFFFFFFu, opt, "broadcast") == HzTxResult::Rejected);
    assert(adapter.texts == 1);
    NodeRecord &peer = store.entries[42];
    assert(radio.sendDirectText(42, opt, "no key") == HzTxResult::Rejected);
    peer.hasKey = true; // сведения о пользователе и длине отсутствуют
    assert(radio.sendDirectText(42, opt, "no user") == HzTxResult::Rejected);
    peer.hasUser = true;
    for (uint8_t size : {uint8_t(0), uint8_t(1), uint8_t(31), uint8_t(33)}) {
        peer.user.publicKeySize = size;
        assert(radio.sendDirectText(42, opt, "incomplete key") == HzTxResult::Rejected);
    }
    assert(adapter.texts == 1);
    peer.user.publicKeySize = 32;
    assert(radio.sendDirectText(42, opt, "known") == HzTxResult::Unknown);
    assert(adapter.texts == 2 && adapter.to == 42 && adapter.usePkc);
    peer.hasBadKey = true;
    assert(radio.sendDirectText(42, opt, "bad key") == HzTxResult::Rejected);
    peer.hasKey = false;
    peer.hasBadKey = false;
    assert(radio.sendDirectText(42, opt, "no key") == HzTxResult::Rejected);
    peer.hasKey = true;
    assert(radio.sendDirectText(42, opt, nullptr) == HzTxResult::Rejected);
    assert(adapter.texts == 2);
    std::string max(meshtastic_Constants_DATA_PAYLOAD_LEN - 1, 'x');
    assert(radio.sendChannelText(opt, max.c_str()) == HzTxResult::Unknown);
    assert(adapter.texts == 3 && adapter.text == max && !adapter.usePkc);
    max.push_back('y');
    assert(radio.sendChannelText(opt, max.c_str()) == HzTxResult::Rejected);
    assert(adapter.texts == 3); // журнал требует длину меньше DATA_PAYLOAD_LEN

    assert(radio.broadcastTime(6, 2, 0x01020304u));
    assert(adapter.raw == 1 && adapter.to == 0xFFFFFFFFu && adapter.channel == 6 && adapter.hopLimit == 2);
    assert(adapter.requestId == 0 && adapter.port == meshtastic_PortNum_PRIVATE_APP && !adapter.wantRsp &&
           !adapter.usePkc && adapter.rawLen == HzTimeSync::kSize);
    const uint8_t expected[] = {'G', 'M', 'T', '1', 4, 3, 2, 1};
    assert(std::equal(expected, expected + sizeof(expected), adapter.bytes.begin()));
    for (size_t i = sizeof(expected); i < adapter.bytes.size(); ++i)
        assert(adapter.bytes[i] == 0);
    adapter.rawResult = false;
    assert(!radio.broadcastTime(1, 3, 99));
    assert(adapter.raw == 2);
    assert(radio.clearMessageHistory());
    assert(adapter.log.clears == 1);
    adapter.log.failure = true;
    assert(!radio.clearMessageHistory() && adapter.log.clears == 2);
    assert(adapter.clears == 0); // void API cannot report failed removal
}

static void testNodeSource()
{
    RecordingController adapter;
    const IHzNodeSource &source = adapter;
    HzNodeInfo node;
    node.id = 77;
    assert(!source.findNode(1, node) && node.id == 0 && node.longName[0] == '\0');
    assert(source.nodeCount() == 0);
    int visits = 0;
    struct Context { int *visits; } context{&visits};
    auto visit = [](const void *ctx, const HzNodeInfo &) {
        ++*static_cast<const Context *>(ctx)->visits;
    };
    source.visitNodes(&context, visit);
    assert(visits == 0);

    NodeStore &store = adapter.testNodes();
    NodeRecord &record = store.entries[123];
    std::strcpy(record.user.long_name, "Alpha");
    std::strcpy(record.user.short_name, "A1");
    record.user.hw_model = TestHardware;
    record.hasUser = true;
    record.lastHeard = 1704067200;
    record.rssi = -111; record.snr = -3.5f;
    record.hopsAway = 2; record.channel = 7;
    store.entries[456].signalDisplay = NodeSignalDisplayKind::Hops;
    assert(source.nodeCount() == 2);
    assert(source.findNode(123, node));
    assert(node.id == 123 && node.lastHeard == 1704067200 && node.rssi == -111 && node.snr == -3.5f);
    assert(node.hopsAway == 2 && node.channel == 7 && node.hasUser && node.hasContactName && node.hasSignal);
    assert(std::strcmp(node.longName, "Alpha") == 0 && std::strcmp(node.shortName, "A1") == 0);
    record.hasUser = false;
    assert(source.findNode(123, node) && !node.hasContactName);
    record.hasUser = true; record.user.hw_model = meshtastic_HardwareModel_UNSET;
    assert(source.findNode(123, node) && !node.hasContactName);
    record.user.hw_model = TestHardware; record.user.long_name[0] = '\0';
    assert(source.findNode(123, node) && !node.hasContactName);
    std::strcpy(record.user.long_name, "Alpha");
    assert(source.findNode(123, node) && node.hasContactName);
    // RSSI != 0 is the same legacy visibility rule even when display=None.
    record.rssi = 0;
    assert(source.findNode(123, node) && !node.hasSignal);
    assert(source.findNode(456, node) && node.hasSignal && !node.hasUser && !node.hasContactName);
    source.visitNodes(&context, visit);
    assert(visits == 2);
    source.visitNodes(&context, nullptr);
    assert(visits == 2);
    store.entries.erase(123);
    assert(!source.findNode(123, node) && node.id == 0 && node.longName[0] == '\0');
    assert(source.nodeCount() == 1);
}

int main()
{
    testTimeCodec();
    testAdapter();
    testNodeSource();
}
