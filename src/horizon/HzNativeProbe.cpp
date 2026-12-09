// Build-only native diagnostic seed, deliberately excluded from normal builds.
// It does not start a radio, mount storage, use keys, display a UI or send data.
#if defined(HORIZON_NATIVE_PROBE)
#if defined(HORIZON_UI) || defined(HORIZON_PACKET_LINK)
#error "Native diagnostic probe must not be combined with a production UI/radio build"
#endif

#include <Arduino.h>
#include "horizon/HzLoRaAirtime.h"
#include "horizon/HzMeshRelay.h"
#include "horizon/HzReplayWindow.h"
#include "horizon/HzNativeIngress.h"
#include "horizon/HzSequenceLease.h"
#include "horizon/HzSequenceRecordStore.h"
#include "horizon/HzTxAirtimeBudget.h"

// These IDs/times/bytes exist only in this synthetic local self-test. They are
// not provisioned identities, packets, secrets, an on-air format, or an ACK.
static HzMeshRelay<2, 8> relay(2);
// Fictional values for a local-only test; not a legal or radio configuration.
static HzTxAirtimeBudget<2> budget(1000000, 500000);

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

    HzLoRaAirtimeParams modulation;
    modulation.bandwidthHz = 250000;
    modulation.spreadingFactor = 11;
    modulation.codingRateDenominator = 5;
    modulation.preambleSymbols = 8;
    modulation.header = HzLoRaAirtimeParams::Header::Explicit;
    modulation.crc = HzLoRaAirtimeParams::Switch::On;
    modulation.lowDataRateOptimize = HzLoRaAirtimeParams::Switch::Off;
    uint64_t packetUs = 0, ticket = 0;
    bool airtimeOk = HzLoRaAirtime::estimateUs(modulation, 10, packetUs) && packetUs == 247808;
    airtimeOk = (budget.begin(0) == HzTxAirtimeBudgetCore::Start::Started) && airtimeOk;
    airtimeOk = (budget.request(0, packetUs, ticket) == HzTxAirtimeBudgetCore::Request::Cooling) && airtimeOk;
    const bool granted = budget.request(1000000, packetUs, ticket) == HzTxAirtimeBudgetCore::Request::Granted;
    airtimeOk = granted && airtimeOk;
    if (granted)
        airtimeOk = (budget.finish(ticket, HzTxAirtimeBudgetCore::Outcome::Emitted, packetUs, 1247808) ==
                     HzTxAirtimeBudgetCore::Finish::Done) && airtimeOk;
    airtimeOk = (budget.request(1247808, 300000, ticket) == HzTxAirtimeBudgetCore::Request::BudgetExceeded) &&
                airtimeOk;

    // Synthetic session provisioning is ONLY a local policy test. There is
    // no authenticated packet or authorized production session in this probe.
    HzReplayWindow<2> replay;
    using Replay = HzReplayWindow<2>;
    bool replayOk = replay.provision(1, 99) == Replay::Provision::Added;
    replayOk = (replay.acceptVerified(1, 99, 65) == Replay::Result::Accepted) && replayOk;
    replayOk = (replay.acceptVerified(1, 99, 65) == Replay::Result::Duplicate) && replayOk;
    replayOk = (replay.acceptVerified(1, 99, 2) == Replay::Result::Accepted) && replayOk;
    replayOk = (replay.acceptVerified(1, 99, 1) == Replay::Result::TooOld) && replayOk;
    replayOk = (replay.acceptVerified(1, 100, 66) == Replay::Result::WrongSession) && replayOk;

    // The diagnostic has NO real verifier; the only implementation refuses
    // everything. This demonstrates fail-closed wiring, not authentication.
    struct DenyVerifier final : IHzNativePacketVerifier {
        bool open(const uint8_t *, size_t, HzNativeOpenedPacket &) noexcept override { return false; }
    } deny;
    HzNativeIngress<2> ingress(2, deny);
    HzNativeOpenedPacket opened;
    const bool ingressOk = ingress.receive(synthetic, sizeof(synthetic), opened) ==
                           HzNativeIngress<2>::Result::AuthenticationFailed;

    // No persistent backend exists here: refuse initialization rather than
    // inventing a reusable sequence/session after boot.
    struct DenyRecord final : IHzAtomicSequenceRecord {
        bool read(uint8_t *, size_t, size_t &) noexcept override { return false; }
        Write replace(const uint8_t *, size_t) noexcept override { return Write::Indeterminate; }
    } denyRecord;
    HzSequenceRecordStore denyStore(denyRecord);
    HzSequenceLease sequence(denyStore);
    uint64_t number = 123;
    const bool sequenceOk = sequence.begin(1, 99, 8) == HzSequenceLease::Start::StoreError &&
                            sequence.next(number) == HzSequenceLease::Next::Fault && number == 0;

    Serial.printf("HORIZON NATIVE DIAGNOSTIC relay-selftest=%s airtime-selftest=%s replay-selftest=%s ingress-deny-selftest=%s sequence-deny-selftest=%s; NO UI, NO RADIO, NO STORAGE\n",
                  ok ? "PASS" : "FAIL", airtimeOk ? "PASS" : "FAIL", replayOk ? "PASS" : "FAIL", ingressOk ? "PASS" : "FAIL", sequenceOk ? "PASS" : "FAIL");
}

void loop()
{
    delay(1000);
}
#endif // HORIZON_NATIVE_PROBE
