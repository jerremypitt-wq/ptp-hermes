#include "germes/HzWalletWire.h"
#include <assert.h>
using namespace HzWallet;
int main(){WirePacket p{};p.type=Message::Prepare;p.id.bytes[0]=4;p.sender=11;p.receiver=22;p.amount=333;
 uint8_t b[kWireBytes]{};size_t n=0;assert(encodeWire(p,b,sizeof(b),n)&&n==kWireBytes);
 WirePacket q{};assert(decodeWire(b,n,q)&&q.amount==333&&q.sender==11&&sameId(q.id,p.id));
 b[27]^=1;assert(!decodeWire(b,n,q));assert(!decodeWire(b,n-1,q));
 p.amount=0;assert(!encodeWire(p,b,sizeof(b),n));p.amount=1;p.sender=p.receiver;assert(!encodeWire(p,b,sizeof(b),n));
}
