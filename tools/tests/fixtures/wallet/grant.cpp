#include "horizon/HzWalletGrant.h"
#include <assert.h>
using namespace HzWallet;
struct V:GrantVerifier{bool yes=true;bool verify(const Grant&)const noexcept override{return yes;}};
struct S:GrantStore{GrantId last{};uint64_t bal=0;bool saved=false;bool contains(const GrantId&i)const noexcept override{return saved&&memcmp(last.bytes,i.bytes,16)==0;}
 bool applyAndAudit(const Grant&g)noexcept override{last=g.id;bal+=g.amount;saved=true;return true;}uint64_t balance()const noexcept override{return bal;}};
int main(){Grant g{};g.id.bytes[0]=9;g.recipient=2;g.amount=40;g.issuer=8;g.issuedAt=123;V v;S s;uint8_t canonical[kGrantSigningBytes]{};assert(encodeGrantSigningBytes(g,canonical,sizeof(canonical))==kGrantSigningBytes);assert(canonical[0]=='H'&&canonical[8]==9&&canonical[24]==2&&canonical[28]==40);auto copy=g;copy.amount++;uint8_t altered[kGrantSigningBytes]{};encodeGrantSigningBytes(copy,altered,sizeof(altered));assert(memcmp(canonical,altered,sizeof(canonical))!=0);
 assert(applyGrant(g,2,v,s)==GrantResult::Applied&&s.bal==40);
 assert(applyGrant(g,2,v,s)==GrantResult::Duplicate&&s.bal==40);
 g.id.bytes[0]=10;v.yes=false;assert(applyGrant(g,2,v,s)==GrantResult::Unauthorized);
 v.yes=true;assert(applyGrant(g,3,v,s)==GrantResult::WrongRecipient);
 g.amount=kMaxBalance;assert(applyGrant(g,2,v,s)==GrantResult::Overflow);
}
