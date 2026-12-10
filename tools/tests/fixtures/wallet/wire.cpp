#include "horizon/HzWalletWire.h"
#include "horizon/HzWalletPresence.h"
#include <assert.h>
using namespace HzWallet;
static void testPresence()
{
    uint8_t bytes[kPresenceWireSize]{};
    uint64_t economy = 0;
    bool request = false;
    encodePresence(bytes, 42, true);
    assert(decodePresence(bytes, sizeof(bytes), economy, request) && economy == 42 && request);
    assert(!decodePresence(bytes, sizeof(bytes) - 1, economy, request));
    bytes[sizeof(kPresenceMagic)] = 2;
    assert(!decodePresence(bytes, sizeof(bytes), economy, request));
    encodePresence(bytes, 0, false);
    assert(decodePresence(bytes, sizeof(bytes), economy, request) && economy == 0 && !request);

    RecipientDirectory directory;
    constexpr uint32_t seen = UINT32_MAX - 100;
    directory.observe(11, 42, seen);
    directory.observe(22, 43, seen);
    directory.observe(0, 42, seen);
    directory.observe(UINT32_MAX, 42, seen);
    unsigned count = 0;
    directory.visit(42, seen + 400u, [&](uint32_t node) { assert(node == 11); ++count; });
    assert(count == 1 && directory.contains(11, 42, seen + 400u));
    assert(!directory.contains(22, 42, seen + 400u));
    assert(!directory.contains(11, 42, seen + kPresenceLifetimeMs));
    directory.observe(11, 0, seen + 500u);
    assert(!directory.contains(11, 42, seen + 500u));
    assert(directory.contains(22, 43, seen + 500u));
    for (uint32_t node = 100; node < 100 + kPresenceCapacity; ++node)
        directory.observe(node, 42, node + 1000u);
    assert(!directory.contains(22, 43, 1200u));
    assert(directory.contains(100, 42, 1200u));
}
int main(){testPresence();WirePacket p{};p.type=Message::Prepare;p.id.bytes[0]=4;p.sender=11;p.receiver=22;p.amount=333;
 uint8_t b[kWireBytes]{};size_t n=0;assert(encodeWire(p,b,sizeof(b),n)&&n==kLegacyWireBytes);
 WirePacket q{};assert(decodeWire(b,n,q)&&q.amount==333&&q.sender==11&&sameId(q.id,p.id));
 b[27]^=1;assert(!decodeWire(b,n,q));assert(!decodeWire(b,n-1,q));
 p.amount=0;assert(!encodeWire(p,b,sizeof(b),n));p.amount=1;p.sender=p.receiver;assert(!encodeWire(p,b,sizeof(b),n));
 p.sender=11;p.receiver=22;p.type=Message::StatusQuery;p.amount=0;assert(!encodeWire(p,b,sizeof(b),n));
 p.amount=1;assert(encodeWire(p,b,sizeof(b),n));b[25]=0; b[26]=0;b[27]=0;b[28]=0;b[29]=0;b[30]=0;b[31]=0;b[32]=0;b[33]=0; // zero the encoded amount
 // Recompute CRC so the semantic amount check, not CRC, rejects the frame.
 wirePut32(b+34,wireCrc(b,34));assert(!decodeWire(b,n,q));
 p.type=Message::Probe;p.amount=0;assert(encodeWire(p,b,sizeof(b),n));
 assert(decodeWire(b,n,q)&&q.type==Message::Probe&&q.amount==0);
 p.type=Message::ProbeReply;p.amount=1;assert(!encodeWire(p,b,sizeof(b),n));
 p.amount=0;assert(encodeWire(p,b,sizeof(b),n)&&decodeWire(b,n,q));
 assert(matchesProbeReply(q,p.id,11,22,11));
 assert(!matchesProbeReply(q,p.id,11,22,99));
 assert(!matchesProbeReply(q,p.id,11,99,11));
 TxId oldNonce=p.id;oldNonce.bytes[1]=7;
 assert(!matchesProbeReply(q,oldNonce,11,22,11));
 p.economy=UINT64_C(0x48213bdd8123bb41);
 assert(encodeWire(p,b,sizeof(b),n)&&n==kWireBytes&&decodeWire(b,n,q)&&q.economy==p.economy);
 p.economy=0;assert(!encodeWire(p,b,sizeof(b),n));
}
