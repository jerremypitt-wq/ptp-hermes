#include "horizon/HorizonMeshtasticRx.h"
#include <cassert>
#include <cstdint>
#include <cstring>

struct Sink : IHzRadioRx {
    int texts = 0, payloads = 0;
    uint32_t from = 0, to = 0, channel = 0;
    const char *text = nullptr;
    const uint8_t *bytes = nullptr;
    size_t size = 0;
    bool restored = false, recognized = false, authenticated = false;
    void onRadioText(HzRxText &msg) override {
        ++texts; from = msg.from; to = msg.to; channel = msg.channel;
        text = msg.text; restored = msg.restored; msg.timestamp += 7;
    }
    bool onRadioPrivatePayload(const HzRxPrivatePayload &p) override {
        ++payloads; from = p.from; to = p.to; channel = p.channel; bytes = p.bytes; size = p.size; authenticated = p.authenticated;
        return recognized;
    }
    HzNodeWriteResult onRadioNode(const HzRxNodeUpdate &) override { return HzNodeWriteResult::Unavailable; }
    void onRadioNodeRemoved(uint32_t) override {}
    void onRadioPosition(const HzRxPosition &) override {}
    void onRadioMetrics(const HzRxDeviceMetrics &) override {}
    void onRadioSignal(uint32_t, int32_t, float) override {}
    void onRadioHops(uint32_t, uint8_t) override {}
    void onRadioHeard(uint32_t) override {}
};

int main()
{
    Sink sink;
    uint32_t timestamp = 50;
    const char text[] = "hello";
    GmMeshtasticRx::text(sink, 1, 2, 3, text, timestamp, true, {});
    assert(sink.texts == 1 && sink.from == 1 && sink.to == 2 && sink.channel == 3 && sink.text == text);
    assert(sink.restored && timestamp == 57);
    GmMeshtasticRx::text(sink, 4, 5, 6, nullptr, timestamp, false, {});
    assert(sink.texts == 2 && !sink.restored && sink.text == nullptr && timestamp == 64);

    meshtastic_MeshPacket p;
    p.from = 10; p.to = 20; p.channel = 0x12345678u;
    p.which_payload_variant = meshtastic_MeshPacket_encrypted_tag;
    p.decoded.portnum = meshtastic_PortNum_PRIVATE_APP;
    p.decoded.payload.size = 8;
    assert(!GmMeshtasticRx::privatePayload(sink, p) && sink.payloads == 0);
    p.which_payload_variant = meshtastic_MeshPacket_decoded_tag;
    p.decoded.portnum = meshtastic_PortNum_TEXT_MESSAGE_APP;
    assert(!GmMeshtasticRx::privatePayload(sink, p) && sink.payloads == 0);
    p.decoded.portnum = meshtastic_PortNum_PRIVATE_APP;
    p.decoded.payload.size = sizeof(p.decoded.payload.bytes) + 1;
    assert(!GmMeshtasticRx::privatePayload(sink, p) && sink.payloads == 0);
    for (size_t n = 0; n <= sizeof(p.decoded.payload.bytes); ++n) {
        p.decoded.payload.size = n;
        sink.recognized = (n % 2) != 0;
        assert(GmMeshtasticRx::privatePayload(sink, p) == sink.recognized);
        assert(sink.payloads == static_cast<int>(n + 1));
        assert(sink.from == 10 && sink.to == 20 && sink.channel == 0x12345678u);
        assert(sink.bytes == p.decoded.payload.bytes && sink.size == n);
    }
    p.decoded.payload.size = 1;
    sink.recognized = true;
    assert(GmMeshtasticRx::privatePayload(sink, p, true));
    assert(sink.authenticated);
    assert(GmMeshtasticRx::privatePayload(sink, p, false));
    assert(!sink.authenticated);
}
