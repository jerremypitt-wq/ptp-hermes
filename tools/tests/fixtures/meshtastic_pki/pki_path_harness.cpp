// Actual Horizon adapter + pinned Meshtastic send/encode function bodies.
// nanopb encodes the real generated Data schema. Client, log, NodeDB, channels,
// crypto and platform/lock are fakes: this is NOT an encryption or radio test.
#include "horizon/HorizonMeshtasticRadio.h"
#include "meshtastic/deviceonly.pb.h"
#include "pb_encode.h"
#include <cassert>
#include <cstdint>
#include <cstring>
#include <string>
#include <strings.h>

#define DATA_PAYLOAD_LEN meshtastic_Constants_DATA_PAYLOAD_LEN
#define ILOG_DEBUG(...) ((void)0)
#define LOG_DEBUG(...) ((void)0)
#define LOG_TRACE(...) ((void)0)
#define LOG_INFO(...) ((void)0)
#define LOG_WARN(...) ((void)0)
#define LOG_ERROR(...) ((void)0)

// @PINNED_VIEWCONTROLLER_SEND@

#define MAX_LORA_PAYLOAD_LEN 255
#define MESHTASTIC_HEADER_LENGTH 16
#define MESHTASTIC_PKC_OVERHEAD 12
#define MESHTASTIC_AEAD_OVERHEAD 12
#define MAX_NUM_CHANNELS 8
#define BITFIELD_OK_TO_MQTT_SHIFT 0
#define BITFIELD_WANT_RESPONSE_SHIFT 1
#define ARCH_PORTDUINO 0
#define XEDDSA_SIGNATURE_SIZE 64

namespace concurrency {
struct Lock {};
struct LockGuard { explicit LockGuard(Lock *) {} };
} // namespace concurrency
static concurrency::Lock lock;
static concurrency::Lock *cryptLock = &lock;

using ChannelIndex = uint8_t;
struct CryptoKey { uint8_t bytes[32]{}; int8_t length = 16; };
struct FakeChannels {
    static constexpr const char *serialChannel = "serial";
    static constexpr const char *gpioChannel = "gpio";
    const char *name = "ordinary";
    bool aead = false, valid = true;
    unsigned activationCalls = 0;
    const char *getName(ChannelIndex) const { return name; }
    int16_t getHash(ChannelIndex) const { return valid ? 42 : -1; }
    int16_t setActiveByIndex(ChannelIndex) { ++activationCalls; return valid ? 42 : -1; }
    bool isAEADEnabled(ChannelIndex) const { return aead; }
    CryptoKey getKey(ChannelIndex) const { return {}; }
};
using Channels = FakeChannels;
static FakeChannels channels;

struct FakeNodeDB {
    bool present = true;
    unsigned copies = 0;
    bool copyPublicKey(uint32_t, meshtastic_NodeInfoLite_public_key_t &out)
    {
        ++copies;
        if (!present) return false;
        out.size = 32;
        std::memset(out.bytes, 0x55, sizeof(out.bytes));
        return true;
    }
};
static FakeNodeDB db;
#if !MESHTASTIC_EXCLUDE_PKI
static FakeNodeDB *nodeDB = &db;
#endif

struct FakeCrypto {
    bool pkcResult = true;
    unsigned pkcCalls = 0, channelCalls = 0, aeadCalls = 0, signCalls = 0;
    bool getPendingPublicKey(uint32_t, meshtastic_NodeInfoLite_public_key_t &) { return false; }
    bool xeddsa_sign(uint32_t, uint32_t, uint32_t, const meshtastic_Data *, uint8_t *signature)
    {
        ++signCalls;
        std::memset(signature, 0xD5, XEDDSA_SIGNATURE_SIZE); // NOT a real signature
        return true;
    }
    bool encryptCurve25519(uint32_t, uint32_t, meshtastic_NodeInfoLite_public_key_t,
                           uint64_t, size_t size, const uint8_t *, uint8_t *out)
    {
        ++pkcCalls;
        if (!pkcResult) return false;
        std::memset(out, 0xC3, size + MESHTASTIC_PKC_OVERHEAD); // NOT encryption
        return true;
    }
    bool encryptPacketCCM(const CryptoKey &, uint32_t, uint32_t, uint64_t, size_t size,
                          const uint8_t *, uint8_t *out)
    {
        ++aeadCalls;
        std::memset(out, 0xA4, size + MESHTASTIC_AEAD_OVERHEAD); // NOT encryption
        return true;
    }
    void encryptPacket(uint32_t, uint64_t, size_t, uint8_t *) { ++channelCalls; }
};
static FakeCrypto engine;
static FakeCrypto *crypto = &engine;

struct FakeConfig {
    struct { bool config_ok_to_mqtt = false; } lora;
    struct { struct { size_t size = 32; } private_key; } security;
};
static FakeConfig config;
struct FakeOwner { bool is_licensed = false; };
static FakeOwner owner;
static uint8_t bytes[MAX_LORA_PAYLOAD_LEN + 1]{};
static bool isBroadcast(uint32_t to) { return to == 0xFFFFFFFFu; }
static uint32_t getFrom(const meshtastic_MeshPacket *p) { return p->from ? p->from : 7; }
static bool isFromUs(const meshtastic_MeshPacket *p) { return getFrom(p) == 7; }
static bool memfll(const uint8_t *p, uint8_t value, size_t size)
{
    for (size_t i = 0; i < size; ++i) if (p[i] != value) return false;
    return true;
}
static size_t pb_encode_to_bytes(uint8_t *out, size_t capacity, const pb_msgdesc_t *schema, const void *message)
{
    pb_ostream_t stream = pb_ostream_from_buffer(out, capacity);
    return pb_encode(&stream, schema, message) ? stream.bytes_written : 0;
}

#if !MESHTASTIC_EXCLUDE_PKI && !MESHTASTIC_EXCLUDE_XEDDSA
// @PINNED_SIGNED_DATA_FITS@
#endif
#if !MESHTASTIC_EXCLUDE_PKI
// @PINNED_WOULD_ENCRYPT@
// @PINNED_ACK_FALLBACK@
#endif
// @PINNED_PERHAPS_ENCODE@

class TestAdapter : public GmMeshtasticController {
  public:
    void connect(FakeClient &value) { client = &value; }
    NodeRecord &peer(uint32_t id) { return meshtasticNodes().entries[id]; }
    unsigned logWrites() const { return log.writes; }
};

static void resetRadio()
{
    channels = FakeChannels{};
    db = FakeNodeDB{};
    engine = FakeCrypto{};
    config = FakeConfig{};
    owner = FakeOwner{};
    std::memset(bytes, 0, sizeof(bytes));
}

static void assertNoChannelFallback(const meshtastic_MeshPacket &outgoing, meshtastic_Routing_Error expected)
{
    meshtastic_MeshPacket packet = outgoing;
    assert(perhapsEncode(&packet) == expected);
    assert(engine.channelCalls == 0 && engine.aeadCalls == 0 && channels.activationCalls == 0);
}

int main()
{
    TestAdapter adapter;
    FakeClient client;
    adapter.connect(client);
    const HzTextOptions opts{3, 4, 1700000000u, 0xABCDEF01u};

    // None of the rejected paths even reaches the real ViewController send.
    assert(adapter.sendDirectText(42, opts, "unknown") == HzTxResult::Rejected);
    assert(adapter.sendDirectText(0, opts, "zero") == HzTxResult::Rejected);
    assert(adapter.sendDirectText(0xFFFFFFFFu, opts, "all") == HzTxResult::Rejected);
    NodeRecord &peer = adapter.peer(42);
    peer.hasKey = true; peer.user.publicKeySize = 32;
    assert(adapter.sendDirectText(42, opts, "no user") == HzTxResult::Rejected);
    peer.hasUser = true; peer.user.publicKeySize = 31;
    assert(adapter.sendDirectText(42, opts, "partial") == HzTxResult::Rejected);
    peer.user.publicKeySize = 32; peer.hasBadKey = true;
    assert(adapter.sendDirectText(42, opts, "bad") == HzTxResult::Rejected);
    assert(client.calls == 0 && adapter.logWrites() == 0);
    peer.hasBadKey = false;

    // The real device-ui code builds the real generated ToRadio/MeshPacket.
    assert(adapter.sendDirectText(42, opts, "private") == HzTxResult::Unknown);
    assert(client.calls == 1 && adapter.logWrites() == 1);
    assert(client.last.which_payload_variant == meshtastic_ToRadio_packet_tag);
    const meshtastic_MeshPacket outgoing = client.last.packet;
    assert(outgoing.to == 42 && outgoing.channel == 3 && outgoing.id == opts.requestId);
    assert(outgoing.which_payload_variant == meshtastic_MeshPacket_decoded_tag);
    assert(outgoing.decoded.portnum == meshtastic_PortNum_TEXT_MESSAGE_APP && outgoing.pki_encrypted);
    assert(outgoing.decoded.payload.size == 7 && std::memcmp(outgoing.decoded.payload.bytes, "private", 7) == 0);
    assert(outgoing.want_ack);

    // Client refusal is not exposed by the void upstream sendTextMessage API.
    // Unknown MUST NOT be described as queued or delivered.
    client.accept = false;
    assert(adapter.sendDirectText(42, opts, "failed client") == HzTxResult::Unknown);
    assert(client.calls == 2 && adapter.logWrites() == 1);
    client.accept = true;

#if MESHTASTIC_EXCLUDE_PKI
    resetRadio();
    assertNoChannelFallback(outgoing, meshtastic_Routing_Error_PKI_FAILED);
#else
    resetRadio();
    db.present = false; // экранная база знает только размер, радио может не знать ключ
    assertNoChannelFallback(outgoing, meshtastic_Routing_Error_PKI_SEND_FAIL_PUBLIC_KEY);
    assert(engine.pkcCalls == 0);

    resetRadio(); owner.is_licensed = true; // upstream ham mode disables PKC
    assertNoChannelFallback(outgoing, meshtastic_Routing_Error_PKI_FAILED);
    assert(engine.pkcCalls == 0);

    resetRadio(); config.security.private_key.size = 0;
    assertNoChannelFallback(outgoing, meshtastic_Routing_Error_PKI_FAILED);
    assert(engine.pkcCalls == 0);

    resetRadio(); engine.pkcResult = false;
    assertNoChannelFallback(outgoing, meshtastic_Routing_Error_PKI_FAILED);
    assert(engine.pkcCalls == 1);

    resetRadio();
    meshtastic_MeshPacket mismatched = outgoing;
    mismatched.public_key.size = 32;
    std::memset(mismatched.public_key.bytes, 0x33, 32);
    assertNoChannelFallback(mismatched, meshtastic_Routing_Error_PKI_FAILED);
    assert(engine.pkcCalls == 0);

    // Explicit PKI overrides the serial/gpio channel exclusions. The crypto
    // double reports success; the resulting bytes are NOT real ciphertext.
    for (const char *name : {"ordinary", "serial", "gpio"}) {
        resetRadio(); channels.name = name;
        meshtastic_MeshPacket packet = outgoing;
        assert(perhapsEncode(&packet) == meshtastic_Routing_Error_NONE);
        assert(packet.which_payload_variant == meshtastic_MeshPacket_encrypted_tag && packet.pki_encrypted);
        assert(packet.channel == 0 && engine.pkcCalls == 1 && engine.channelCalls == 0 &&
               engine.aeadCalls == 0 && engine.signCalls == 0 && channels.activationCalls == 0);
    }

    // The adapter accepts 232 bytes but PKC overhead may exceed the radio
    // frame. The real router must reject instead of falling back to channel.
    std::string longText(232, 'x');
    assert(adapter.sendDirectText(42, opts, longText.c_str()) == HzTxResult::Unknown);
    resetRadio();
    assertNoChannelFallback(client.last.packet, meshtastic_Routing_Error_TOO_LARGE);
    assert(engine.pkcCalls == 0);

    // Every representable outgoing text length: accepted by the UI adapter
    // does not imply it fits the radio. Neither outcome may select a channel.
    unsigned encoded = 0, oversized = 0;
    for (size_t length = 0; length < meshtastic_Constants_DATA_PAYLOAD_LEN; ++length) {
        std::string text(length, 'x');
        assert(adapter.sendDirectText(42, opts, text.c_str()) == HzTxResult::Unknown);
        assert(client.last.packet.pki_encrypted && client.last.packet.decoded.payload.size == length);
        resetRadio();
        meshtastic_MeshPacket packet = client.last.packet;
        const auto result = perhapsEncode(&packet);
        assert(result == meshtastic_Routing_Error_NONE || result == meshtastic_Routing_Error_TOO_LARGE);
        assert(engine.channelCalls == 0 && engine.aeadCalls == 0 && engine.signCalls == 0 &&
               channels.activationCalls == 0);
        if (result == meshtastic_Routing_Error_NONE) {
            ++encoded;
            assert(engine.pkcCalls == 1 && packet.pki_encrypted &&
                   packet.which_payload_variant == meshtastic_MeshPacket_encrypted_tag);
        } else {
            ++oversized;
            assert(engine.pkcCalls == 0);
        }
    }
    assert(encoded > 0 && oversized > 0);

    // Negative control: without the PKI flag, this same upstream router would
    // encode a licensed-mode unicast on the channel. Never send this in product.
    resetRadio(); owner.is_licensed = true;
    meshtastic_MeshPacket downgrade = outgoing;
    downgrade.pki_encrypted = false;
    assert(perhapsEncode(&downgrade) == meshtastic_Routing_Error_NONE);
    assert(engine.channelCalls == 1 && channels.activationCalls == 1 && engine.pkcCalls == 0);
#endif

    // Broadcast stays a channel message; the restriction is only on DMs.
    assert(adapter.sendChannelText(opts, "broadcast") == HzTxResult::Unknown);
    assert(client.last.packet.to == 0xFFFFFFFFu && !client.last.packet.pki_encrypted);
    resetRadio();
    meshtastic_MeshPacket broadcast = client.last.packet;
    assert(perhapsEncode(&broadcast) == meshtastic_Routing_Error_NONE);
    assert(engine.channelCalls == 1 && channels.activationCalls == 1);
}
