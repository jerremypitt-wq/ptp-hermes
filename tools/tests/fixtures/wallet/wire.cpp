#include "horizon/HzWalletWire.h"
#include <assert.h>
using namespace HzWallet;
int main(){WirePacket p{};p.type=Message::Prepare;p.id.bytes[0]=4;p.sender=11;p.receiver=22;p.amount=333;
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
