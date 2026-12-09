// Тестовый каркас для реальных методов HorizonView.cpp, вставляемых скриптом.
#include "horizon/IHzRadioTx.h"
#include "horizon/HorizonMeshtasticRx.h"
#include "horizon/HorizonTimeSync.h"
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#define ILOG_INFO(...) ((void)0)
#define ILOG_WARN(...) do { if (false) std::printf(__VA_ARGS__); } while (0)
#define HZ_NO_LINK "no link"
constexpr int c_max_channels = 8;
constexpr uint32_t kTimeSyncMinEpoch = 1704067200;
constexpr uint32_t kTimeSyncMaxEpoch = 2082758400;
constexpr uint8_t kHzSendOk = 0, kHzSendPending = 1, kHzSendFailed = 2;
uint32_t millis() { return 12345; }

struct Event {
    bool direct;
    uint32_t peer;
    HzTextOptions options;
    std::string text;
};
struct RecordingRadio : IHzRadioTx {
    std::vector<Event> events;
    bool timeResult = true;
    HzTxResult textResult = HzTxResult::Unknown;
    int timeCalls = 0, clearCalls = 0;
    uint8_t timeChannel = 0, timeHop = 0;
    uint32_t timeEpoch = 0;
    HzTxResult sendChannelText(const HzTextOptions &opts, const char *text) override
    {
        events.push_back({false, 0xFFFFFFFFu, opts, text});
        return textResult;
    }
    HzTxResult sendDirectText(uint32_t peer, const HzTextOptions &opts, const char *text) override
    {
        events.push_back({true, peer, opts, text});
        return textResult;
    }
    bool broadcastTime(uint8_t ch, uint8_t hop, uint32_t epoch) override
    {
        ++timeCalls; timeChannel = ch; timeHop = hop; timeEpoch = epoch;
        return timeResult;
    }
    void clearMessageHistory() override { ++clearCalls; }
    bool configureOwnerNames(uint32_t, const char *, const char *) override { return false; }
};

struct ResponseHandler { enum { TextMessageRequest = 1 }; };
struct FakeRequests {
    uint32_t next = 100;
    std::vector<uint32_t> targets, removed;
    uint32_t addRequest(uint32_t target, int, void *, void *) { targets.push_back(target); return next++; }
    void removeRequest(uint32_t id) { removed.push_back(id); }
};
struct FakeStore {
    uint32_t from = 0, to = 0, tracked = 0;
    uint8_t channel = 0, status = 0;
    std::string text;
    int added = 0, failed = 0;
    void addMessage(uint32_t f, uint32_t t, uint8_t ch, uint32_t, const char *s, bool, uint8_t state,
                    uint32_t req = 0)
    {
        ++added; from = f; to = t; channel = ch; status = state; tracked = req; text = s;
    }
    void markTextDelivered(uint32_t, bool) { ++failed; }
};
struct HorizonUI {
    std::vector<std::string> toasts;
    template <typename... T> void toast(const char *fmt, T...) { toasts.emplace_back(fmt); }
    static void fmtDate(uint32_t, char *dst, size_t cap) { snprintf(dst, cap, "date"); }
    static void fmtTime(uint32_t, char *dst, size_t cap) { snprintf(dst, cap, "time"); }
};
struct HorizonConfig {
    uint8_t generalCh = 5;
    bool walletEnabled = false;
    static HorizonConfig &instance() { static HorizonConfig cfg; return cfg; }
};
namespace HzWallet {
struct WirePacket {};
enum class BootResult : uint8_t { Ready, NoOwner, IoError, Corrupt, Uncertain, OwnerMismatch };
struct ProtocolReply { bool send = false; WirePacket packet{}; };
enum class ProtocolResult : uint8_t { Handled, Malformed, WrongPeer, LedgerRejected, StorageUncertain, NoResponse };
struct Protocol {
    ProtocolResult receive(const WirePacket &, uint32_t, uint32_t, ProtocolReply &) { return ProtocolResult::NoResponse; }
};
struct Runtime {
    BootResult open(uint32_t) { return BootResult::IoError; }
    Protocol &protocol() { return protocol_; }
    Protocol protocol_{};
};
inline Runtime &runtime() { static Runtime value; return value; }
inline bool decodeWire(const uint8_t *, size_t, WirePacket &) { return true; }
inline bool encodeWire(const WirePacket &, uint8_t *, size_t, size_t &) { return false; }
}

class HorizonView : public IHzRadioRx
{
  public:
    IHzRadioTx *radioTx = nullptr;
    HorizonUI *ui = nullptr;
    FakeRequests requests;
    FakeStore store;
    uint32_t ownNode = 7, now = 1704067200u;
    bool connected = true, gotLoRa = false, timeStale = false, msgsDirty = false;
    int online = 1, timeSets = 0;
    struct { uint32_t hop_limit = 0; } lora;
    struct GmPendingText { uint32_t reqId = 0, sentMs = 0; };
    std::vector<GmPendingText> pendingTexts;
    uint32_t getActTime() const { return now; }
    bool radioConnected() const { return connected; }
    uint32_t onlineCount() const { return online; }
    uint8_t nodeChannel(uint32_t) const { return 4; }
    uint8_t nodeHopLimit(uint32_t) const { return 2; }
    void setManualTime(uint32_t v) { now = v; ++timeSets; }
    const char *displayName(uint32_t) const { return "peer"; }
    void clearTransportHistory();
    HzTxResult sendChannelRaw(uint8_t, const char *);
    void sendChannelMessage(uint8_t, const char *);
    void broadcastTimeSync();
    bool handleTimeSync(const meshtastic_MeshPacket &);
    bool onRadioPrivatePayload(const HzRxPrivatePayload &) override;
    void onRadioText(HzRxText &) override {}
    HzNodeWriteResult onRadioNode(const HzRxNodeUpdate &) override { return HzNodeWriteResult::Unavailable; }
    void onRadioNodeRemoved(uint32_t) override {}
    void onRadioPosition(const HzRxPosition &) override {}
    void onRadioMetrics(const HzRxDeviceMetrics &) override {}
    void onRadioSignal(uint32_t, int32_t, float) override {}
    void onRadioHops(uint32_t, uint8_t) override {}
    void onRadioHeard(uint32_t) override {}
    bool handleTimeSyncPayload(uint32_t, const uint8_t *, size_t);
    bool mapSendDmRaw(uint32_t, uint8_t, const char *);
    void sendDirectMessage(uint32_t, const char *);
};

// @ACTUAL_METHODS@

int main()
{
    RecordingRadio radio;
    HorizonUI ui;
    HorizonView view;
    view.radioTx = &radio;
    view.ui = &ui;
    view.clearTransportHistory();
    assert(radio.clearCalls == 1);

    view.sendChannelRaw(1, nullptr);
    view.sendChannelRaw(1, "");
    assert(radio.events.empty() && view.requests.targets.empty());
    std::string utf8(229, 'a'); utf8 += "\xD0\xAF"; // кириллица на границе 230 байт
    view.sendChannelRaw(2, utf8.c_str());
    assert(radio.events.size() == 1);
    const Event &channel = radio.events.back();
    assert(!channel.direct && channel.peer == 0xFFFFFFFFu && channel.text == std::string(229, 'a'));
    assert(channel.options.channel == 2 && channel.options.hopLimit == 3 &&
           channel.options.timestamp == view.now && channel.options.requestId == 100);
    assert(view.requests.targets.back() == 2);
    view.gotLoRa = true; view.lora.hop_limit = 6;
    view.sendChannelMessage(3, "general");
    assert(radio.events.back().options.hopLimit == 6 && radio.events.back().options.requestId == 101);
    assert(view.store.added == 1 && view.store.from == 7 && view.store.to == 0xFFFFFFFFu &&
           view.store.channel == 3 && view.store.text == "general" && view.store.status == kHzSendOk);

    view.sendDirectMessage(0, "ignored");
    view.sendDirectMessage(0xFFFFFFFFu, "ignored");
    assert(radio.events.size() == 2);
    view.sendDirectMessage(42, utf8.c_str());
    const Event &dm = radio.events.back();
    assert(dm.direct && dm.peer == 42 && dm.options.channel == 4 && dm.options.hopLimit == 2 &&
           dm.options.requestId == 102 && dm.text == std::string(229, 'a'));
    assert(view.store.to == 42 && view.store.status == kHzSendPending && view.store.tracked == 102);
    assert(view.pendingTexts.size() == 1 && view.pendingTexts[0].reqId == 102);
    view.online = 0;
    view.sendDirectMessage(43, "no peers");
    assert(view.store.status == kHzSendFailed && view.requests.removed.back() == 103);
    view.connected = false;
    assert(!view.mapSendDmRaw(42, 6, "point"));
    view.connected = true;
    assert(view.mapSendDmRaw(42, 6, "point"));
    assert(radio.events.back().direct && radio.events.back().peer == 42 &&
           radio.events.back().options.channel == 6 && radio.events.back().options.requestId == 104);

    // Если будущий закрытый бэкенд отказал (например, нет ключа), UI не
    // сообщает об успешной отправке и не оставляет ложную заявку на ACK.
    radio.textResult = HzTxResult::Rejected;
    view.online = 1;
    view.sendChannelMessage(1, "not submitted");
    assert(view.store.status == kHzSendFailed && view.requests.removed.back() == 105);
    view.sendDirectMessage(42, "no key");
    assert(view.store.status == kHzSendFailed && view.store.tracked == 0 &&
           view.pendingTexts.size() == 1 && view.requests.removed.back() == 106);
    assert(ui.toasts.back() == "Личное сообщение не отправлено");
    assert(!view.mapSendDmRaw(42, 6, "point"));
    assert(view.requests.removed.back() == 107);
    radio.textResult = HzTxResult::Queued;
    assert(view.mapSendDmRaw(42, 6, "point")); // очередь — ещё не доставка
    assert(radio.events.back().options.requestId == 108);

    view.broadcastTimeSync();
    assert(radio.timeCalls == 1 && radio.timeChannel == 5 && radio.timeHop == 6 && radio.timeEpoch == view.now);
    assert(ui.toasts.back() == "Время разослано");
    radio.timeResult = false;
    view.broadcastTimeSync();
    assert(radio.timeCalls == 2 && ui.toasts.back() == HZ_NO_LINK);
    view.timeStale = true;
    view.broadcastTimeSync();
    assert(radio.timeCalls == 2 && ui.toasts.back() == "Сначала установите время");
    view.timeStale = false; view.connected = false;
    view.broadcastTimeSync();
    assert(radio.timeCalls == 2 && ui.toasts.back() == HZ_NO_LINK);
    view.connected = true;

    meshtastic_MeshPacket packet;
    packet.from = 42; packet.which_payload_variant = meshtastic_MeshPacket_decoded_tag;
    packet.decoded.portnum = meshtastic_PortNum_PRIVATE_APP;
    packet.decoded.payload.size = HzTimeSync::kSize;
    HzTimeSync::encode(kTimeSyncMinEpoch + 100, packet.decoded.payload.bytes);
    assert(view.handleTimeSync(packet));
    assert(view.timeSets == 1 && view.now == kTimeSyncMinEpoch + 100);
    packet.from = view.ownNode;
    assert(view.handleTimeSync(packet) && view.timeSets == 1); // эхо
    packet.from = 42;
    HzTimeSync::encode(kTimeSyncMaxEpoch, packet.decoded.payload.bytes);
    assert(view.handleTimeSync(packet) && view.timeSets == 1); // верхняя граница исключена
    HzTimeSync::encode(kTimeSyncMinEpoch - 1, packet.decoded.payload.bytes);
    assert(view.handleTimeSync(packet) && view.timeSets == 1);
    packet.decoded.payload.size = 7;
    assert(!view.handleTimeSync(packet));
    packet.decoded.payload.size = 8; packet.decoded.payload.bytes[0] = 'X';
    assert(!view.handleTimeSync(packet));
    HzTimeSync::encode(kTimeSyncMinEpoch, packet.decoded.payload.bytes);
    packet.decoded.portnum = meshtastic_PortNum_TEXT_MESSAGE_APP;
    assert(!view.handleTimeSync(packet)); // другой порт не считается временем
    packet.decoded.portnum = meshtastic_PortNum_PRIVATE_APP;
    packet.decoded.payload.size = sizeof(packet.decoded.payload.bytes) + 1;
    assert(!view.handleTimeSync(packet)); // недопустимая длина
    packet.decoded.payload.size = 8;
    packet.which_payload_variant = meshtastic_MeshPacket_encrypted_tag;
    assert(!view.handleTimeSync(packet)); // не читать decoded из чужого union
}
