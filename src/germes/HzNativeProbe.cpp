// Build-only native diagnostic seed, deliberately excluded from normal builds.
// It does not start a radio, mount storage, use keys, display a UI or send data.
#if defined(GERMES_NATIVE_PROBE)
#if defined(GERMES_UI) || defined(GERMES_PACKET_LINK)
#error "Native diagnostic probe must not be combined with a production UI/radio build"
#endif

#include <Arduino.h>
#include "germes/HzMeshRelay.h"

// These IDs/times/bytes exist only in this synthetic local self-test. They are
// not provisioned identities, packets, secrets, an on-air format, or an ACK.
static HzMeshRelay<2, 8> relay(2);

void setup()
{
    Serial.begin(115200);
    uint8_t synthetic[] = {0x41, 0x42};
    HzRelayFrame input;
    input.header.source = 1;
    input.header.destination = 3;
    input.header.packetId = 42;
    input.header.hopLimit = 2;
    input.header.relayAllowed = true;
    input.bytes = synthetic;
    input.size = sizeof(synthetic);

    bool ok = relay.receiveAuthenticated(input, 0, 0) == HzMeshRelayCore::Admission::Queued;
    synthetic[0] = 0; // demonstrate that the queued bytes are owned by the core
    HzRelayOffer offer;
    ok = (relay.poll(49, offer) == HzMeshRelayCore::Poll::Waiting) && ok;
    const bool ready = relay.poll(50, offer) == HzMeshRelayCore::Poll::Ready;
    ok = ready && offer.bytes && offer.size == 2 && offer.bytes[0] == 0x41 && offer.header.hops == 1 && ok;
    if (ready)
        ok = (relay.finish(offer.ticket, HzMeshRelayCore::Outcome::Rejected, 50) == HzMeshRelayCore::Finish::Done) && ok;
    ok = (relay.queued() == 0) && ok;

    Serial.printf("GERMES NATIVE DIAGNOSTIC relay-selftest=%s; NO UI, NO RADIO, NO STORAGE\n",
                  ok ? "PASS" : "FAIL");
}

void loop()
{
    delay(1000);
}
#endif // GERMES_NATIVE_PROBE
