#include "horizon/HzWalletJournal.h"
#include <array>
#include <assert.h>
#include <string.h>
using namespace HzWallet;
struct Store : DurableState {
 State disk{}; bool fail=false;
 std::vector<std::vector<uint8_t>> history;
 ArchiveRead readArchive(uint32_t owner, uint32_t index, Entry &entry) const noexcept override {
   if (index >= history.size()) return ArchiveRead::Missing;
   return decodeArchive(owner, index, history[index].data(), entry, history[index].size())
       ? ArchiveRead::Found : ArchiveRead::Fault;
 }
 ArchiveWrite archive(uint32_t owner, uint32_t index, const Entry &entry) noexcept override {
   if (index > history.size()) return ArchiveWrite::Fault;
   if (index == history.size()) history.emplace_back();
   auto &record = history[index];
   record.resize(kArchiveBytes);
   record.resize(encodeArchive(owner, index, entry, record.data()));
   return ArchiveWrite::Durable;
 }
 bool canArchive(uint32_t) const noexcept override { return true; }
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

 const auto reset = id(40);
 assert(b.replaceProfileBalance(reset, 0) == Result::NotReady);
 assert(b.acknowledgeIncoming(t) == Result::Ok);
 assert(b.replaceProfileBalance(reset, 0) == Result::Ok);
 assert(b.state().balance == 0 && b.state().archived == 1);
 assert(b.state().economy == kLegacyEconomy);
 assert(b.creditGrant(id(41), 88, 17, kLegacyEconomy) == Result::Ok);
 Ledger resumed(bStore);
 assert(resumed.load(bStore.disk));
 assert(resumed.replaceProfileBalance(reset, 0) == Result::Duplicate);
 assert(resumed.replaceProfileBalance(reset, 1) == Result::Conflict);
 assert(resumed.state().balance == 17);
}
