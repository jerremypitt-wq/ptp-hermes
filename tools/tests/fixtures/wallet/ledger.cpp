#include "horizon/HzWalletLedger.h"
#include <assert.h>
#include <string.h>
using namespace HzWallet;
struct Store : DurableState {
 State disk{}; bool fail=false;
 Write commit(const State &s) noexcept override {
   if(fail) return Write::Indeterminate;
   disk=s; return Write::Durable;
 }
};
static TxId id(uint8_t n) { TxId t{}; t.bytes[0]=n; return t; }
int main() {
 Store aStore,bStore; Ledger a(aStore),b(bStore);
 State as{}; as.owner=10; as.balance=1000; assert(a.load(as));
 State bs{}; bs.owner=20; bs.balance=20; assert(b.load(bs));
 auto t=id(1);
 assert(a.prepareOutgoing(t,20,250)==Result::Ok);
 assert(a.available()==750 && a.reserved()==250);
 assert(a.prepareOutgoing(t,20,250)==Result::Duplicate);
 assert(a.prepareOutgoing(t,20,251)==Result::Conflict);
 assert(b.acceptPrepare(t,10,250)==Result::Ok);
 assert(b.acceptPrepare(t,10,250)==Result::Duplicate);
 assert(b.acceptCommit(t)==Result::Ok && b.state().balance==270);
 assert(b.acceptCommit(t)==Result::Duplicate && b.state().balance==270);
 assert(a.markReady(t)==Result::Ok);
 assert(a.settleReceipt(t)==Result::Ok && a.state().balance==750);
 assert(a.settleReceipt(t)==Result::Duplicate && a.state().balance==750);
 auto bad=id(2);
 assert(a.prepareOutgoing(bad,20,751)==Result::Insufficient);
 auto uncertain=id(3); aStore.fail=true;
 assert(a.prepareOutgoing(uncertain,20,1)==Result::StorageUncertain);
 assert(!a.ready()); assert(a.prepareOutgoing(id(4),20,1)==Result::NotReady);
 // Storage uncertainty never changes the in-memory balance or pretends success.
 assert(a.state().balance==750);

 TxId grantId{};
 grantId.bytes[0] = 0xfe;
 const uint64_t beforeGrant = b.state().balance;
 assert(b.creditGrant(grantId, 88, 30, 2) == Result::Invalid);
 assert(b.creditGrant(grantId, 88, 30, kLegacyEconomy) == Result::Ok);
 assert(b.state().balance == beforeGrant + 30);
 assert(b.creditGrant(grantId, 88, 30, kLegacyEconomy) == Result::Duplicate);
 assert(b.creditGrant(grantId, 88, 31, kLegacyEconomy) == Result::Conflict);
 assert(b.acceptPrepare(grantId, 88, 30) == Result::Conflict);
 assert(b.state().balance == beforeGrant + 30);
}
