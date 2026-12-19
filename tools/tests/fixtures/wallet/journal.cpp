#include "horizon/HzWalletStore.h"
#include <assert.h>
#include <string.h>
using namespace HzWallet;
struct MemSlots final:WalletSlots {
 uint8_t bytes[2][kSnapshotBytes+128]{};
 size_t sizes[2]{};
 bool present[2]{};
 bool fail=false;
 uint8_t history[2][kArchiveBytes]{};
 size_t historySize[2]{};
 size_t historyCount=0;
 ArchiveRead readArchive(uint32_t owner, uint32_t index, Entry &entry) const noexcept override {
  return index < historyCount && decodeArchive(owner,index,history[index],entry,historySize[index])
      ? ArchiveRead::Found : ArchiveRead::Fault;
 }
 bool canArchive(uint32_t index) const noexcept override { return index < 2; }
 ArchiveWrite archive(uint32_t owner, uint32_t index, const Entry &entry) noexcept override {
  if (!canArchive(index)) return ArchiveWrite::Full;
  historySize[index]=encodeArchive(owner,index,entry,history[index]);
  if (index >= historyCount) historyCount=index+1;
  return ArchiveWrite::Durable;
 }
 Read read(uint8_t slot,uint8_t *out,size_t cap,size_t &used) noexcept override {
  used=0;
  if(slot>1) return Read::Error;
  if(!present[slot]) return Read::Missing;
  if(sizes[slot]>cap) { used=sizes[slot]; return Read::TooLarge; }
  memcpy(out,bytes[slot],sizes[slot]);
  used=sizes[slot];
  return Read::Found;
 }
 Write replace(uint8_t slot,const uint8_t *data,size_t size) noexcept override {
  if(slot>1||fail||size>sizeof(bytes[slot])) return Write::Indeterminate;
  memcpy(bytes[slot],data,size);
  sizes[slot]=size;
  present[slot]=true;
  return Write::Durable;
 }
};
struct Adapter final:DurableState {
 WalletJournal &journal;
 explicit Adapter(WalletJournal &value):journal(value){}
 Write commit(const State &state) noexcept override {
  return journal.save(state)?Write::Durable:Write::Indeterminate;
 }
};
static TxId tx(uint8_t n) { TxId id{};id.bytes[0]=n;return id; }
static void testHistoryBoundary() {
 MemSlots fs;
 WalletJournal journal(fs);
 JournalStateAdapter adapter(journal);
 Ledger ledger(adapter);
 assert(bootWallet(journal,100,ledger)==BootResult::Ready);
 assert(checkResetJournal(journal,ledger)==Result::Ok);
 assert(ledger.acceptPrepare(tx(1),200,15)==Result::Ok);
 assert(checkResetJournal(journal,ledger)==Result::NotReady);
 WalletJournal cold(fs);
 JournalStateAdapter coldStore(cold);
 Ledger unloaded(coldStore);
 assert(checkResetJournal(cold,unloaded)==Result::NotReady);
 assert(cold.status()==WalletJournal::Status::Unopened);
 assert(ledger.clearHistory()==Result::NotReady && !fs.historyCount);
 assert(ledger.acceptCommit(tx(1))==Result::Ok);
 assert(ledger.clearHistory()==Result::NotReady);
 assert(checkResetJournal(cold,unloaded)==Result::NotReady);
 assert(ledger.acknowledgeIncoming(tx(1),123)==Result::Ok);
 assert(checkResetJournal(cold,unloaded)==Result::Ok);
 fs.bytes[0][0]^=1;
 assert(checkResetJournal(cold,unloaded)==Result::StorageUncertain);
 fs.bytes[0][0]^=1;
 fs.fail=true;
 assert(ledger.clearHistory()==Result::StorageUncertain);
 fs.fail=false;
 assert(bootWallet(journal,100,ledger)==BootResult::Ready);
 assert(!ledger.state().archived && ledger.state().balance==15);
 assert(ledger.clearHistory()==Result::Ok);
 assert(bootWallet(journal,100,ledger)==BootResult::Ready);
 const auto sequence=ledger.state().sequence;
 assert(ledger.state().historyStart==1 && !ledger.state().visibleArchiveCount());
 assert(ledger.clearHistory()==Result::Ok && ledger.state().sequence==sequence);
 assert(ledger.acceptPrepare(tx(1),200,15)==Result::Duplicate);
 assert(ledger.state().balance==15);
 assert(ledger.creditGrant(tx(2),99,7,kLegacyEconomy)==Result::Ok);
 assert(ledger.clearHistory()==Result::Ok);
 assert(ledger.creditGrant(tx(3),99,2,kLegacyEconomy)==Result::Ok);
 assert(ledger.clearHistory()==Result::Full);
 assert(bootWallet(journal,100,ledger)==BootResult::Ready);
 assert(ledger.state().historyStart==2 && ledger.state().balance==24);
 assert(ledger.creditGrant(tx(2),99,7,kLegacyEconomy)==Result::Duplicate);
}
int main() {
 testHistoryBoundary();
 MemSlots fs;
 WalletJournal journal(fs);
 assert(journal.open()==WalletJournal::Status::Uninitialized);
 assert(journal.initialize(100,500));
 assert(journal.state().balance==500);
 Adapter senderAdapter(journal);
 Ledger sender(senderAdapter);
 assert(sender.load(journal.state()));
 assert(sender.prepareOutgoing(tx(1),200,120)==Result::Ok);
 assert(journal.state().sequence==2);
 WalletJournal afterRestart(fs);
 assert(afterRestart.open()==WalletJournal::Status::Ready);
 assert(afterRestart.state().balance==500&&afterRestart.state().entries[0].phase==Phase::Prepared);
 MemSlots receiverFs;
 WalletJournal receiverJournal(receiverFs);
 assert(receiverJournal.open()==WalletJournal::Status::Uninitialized);
 assert(receiverJournal.initialize(200,5));
 Adapter receiverAdapter(receiverJournal);
 Ledger receiver(receiverAdapter);
 assert(receiver.load(receiverJournal.state()));
 assert(receiver.acceptPrepare(tx(1),100,120)==Result::Ok);
 assert(receiver.acceptCommit(tx(1))==Result::Ok&&receiver.state().balance==125);
 assert(receiver.acceptCommit(tx(1))==Result::Duplicate&&receiver.state().balance==125);
 WalletJournal receiverRestart(receiverFs);
 assert(receiverRestart.open()==WalletJournal::Status::Ready);
 assert(receiverRestart.state().balance==125&&receiverRestart.state().entries[0].phase==Phase::Committed);
 uint8_t snapshot[kSnapshotBytes]{};
 size_t used=0;
 assert(encodeSnapshot(receiverRestart.state(),snapshot,sizeof(snapshot),used));
 assert(used==kSnapshotBytes);
 State decoded{};
 assert(decodeSnapshot(snapshot,used,decoded)&&decoded.balance==125);
 snapshot[33]^=0x40;
 assert(!decodeSnapshot(snapshot,used,decoded));
 receiverFs.fail=true;
 State next=receiverRestart.state();
 next.balance++;
 assert(!receiverRestart.save(next)&&receiverRestart.status()==WalletJournal::Status::Uncertain);
 assert(receiverRestart.state().owner==0);

 // Load a v1 slot while preserving pending transfers and upgrade on first write.
 MemSlots legacyFs;
 uint8_t current[kSnapshotBytes]{};
 assert(encodeSnapshot(afterRestart.state(),current,sizeof(current),used));
 memcpy(legacyFs.bytes[0],current,28);
 put16(legacyFs.bytes[0]+4,1);
 memcpy(legacyFs.bytes[0]+28,current+48,kLegacySnapshotBytes-32);
 put32(legacyFs.bytes[0]+kLegacySnapshotBytes-4,
       crc32(legacyFs.bytes[0],kLegacySnapshotBytes-4));
 legacyFs.present[0]=true;
 legacyFs.sizes[0]=kLegacySnapshotBytes;
 WalletJournal legacy(legacyFs);
 assert(legacy.open()==WalletJournal::Status::Ready);
 assert(legacy.state().economy==kLegacyEconomy && legacy.state().balance==500);
 assert(legacy.state().entries[0].phase==Phase::Prepared && sameId(legacy.state().entries[0].id,tx(1)));
 Adapter migrationAdapter(legacy);
 Ledger migrated(migrationAdapter);
 assert(migrated.load(legacy.state())&&migrated.reserved()==120);
 legacyFs.fail=true;
 assert(migrated.markReady(tx(1))==Result::StorageUncertain);
 assert(legacy.open()==WalletJournal::Status::Ready && legacy.state().sequence==2);
 legacyFs.fail=false;
 assert(migrated.load(legacy.state())&&migrated.markReady(tx(1))==Result::Ok);
 assert(legacyFs.sizes[0]==kLegacySnapshotBytes && legacyFs.sizes[1]==kSnapshotBytes);
 assert(legacy.open()==WalletJournal::Status::Ready && legacy.state().sequence==3);
 assert(legacy.state().balance==500 && legacy.state().entries[0].phase==Phase::Ready);

 // Older IDs remain durable and idempotent beyond the hot snapshot capacity.
 MemSlots quotaFs;
 WalletJournal quotaJournal(quotaFs);
 JournalStateAdapter quotaAdapter(quotaJournal);
 Ledger quota(quotaAdapter);
 assert(bootWallet(quotaJournal,100,quota)==BootResult::Ready);
 for (size_t i=0;i<kLegacyTransactions;++i)
  assert(quota.creditGrant(tx(uint8_t(i+1)),99,1,kLegacyEconomy)==Result::Ok);
 quotaFs.fail=true;
 assert(quota.creditGrant(tx(50),99,1,kLegacyEconomy)==Result::StorageUncertain);
 assert(quotaFs.historyCount==1);
 quotaFs.fail=false;
 assert(bootWallet(quotaJournal,100,quota)==BootResult::Ready);
 assert(quota.state().archived==0 && quota.state().balance==kLegacyTransactions);
 assert(quota.creditGrant(tx(50),99,1,kLegacyEconomy)==Result::Ok);
 assert(quota.creditGrant(tx(51),99,1,kLegacyEconomy)==Result::Ok);
 assert(quota.state().archived==2 && quota.state().balance==kLegacyTransactions+2);
 assert(bootWallet(quotaJournal,100,quota)==BootResult::Ready);
 assert(quota.creditGrant(tx(1),99,1,kLegacyEconomy)==Result::Duplicate);
 assert(quota.creditGrant(tx(52),99,1,kLegacyEconomy)==Result::Full);
 assert(quota.state().balance==kLegacyTransactions+2);
 assert(quota.history(0,decoded.entries[0])==ArchiveRead::Found);
 assert(sameId(decoded.entries[0].id,tx(1)));
 quotaFs.history[1][12]^=1;
 assert(bootWallet(quotaJournal,100,quota)==BootResult::Corrupt);

 MemSlots eventFs;
 WalletJournal eventJournal(eventFs);
 JournalStateAdapter eventStore(eventJournal);
 Ledger eventLedger(eventStore);
 assert(bootWallet(eventJournal,100,eventLedger)==BootResult::Ready);
 assert(eventLedger.beginEvent(tx(70),99,42,true)==Result::Ok);
 assert(eventLedger.state().economy==42 && eventLedger.state().balance==0);
 assert(eventLedger.creditGrant(tx(71),99,50,42)==Result::Ok);
 assert(eventLedger.prepareOutgoing(tx(72),200,12)==Result::Ok);
 assert(eventLedger.beginEvent(tx(73),99,43,false)==Result::NotReady);
 assert(eventLedger.state().economy==42 && eventLedger.reserved()==12);
 assert(bootWallet(eventJournal,100,eventLedger)==BootResult::Ready);
 assert(eventLedger.beginEvent(tx(70),99,42,true)==Result::Duplicate);

 MemSlots resetFs;
 WalletJournal resetJournal(resetFs);
 JournalStateAdapter resetStore(resetJournal);
 Ledger resetLedger(resetStore);
 assert(bootWallet(resetJournal,100,resetLedger)==BootResult::Ready);
 assert(resetLedger.creditGrant(tx(81),99,70,kLegacyEconomy)==Result::Ok);
 assert(resetLedger.beginEvent(tx(82),99,43,false)==Result::Ok);
 assert(resetLedger.state().economy==43 && resetLedger.state().balance==0);
 Entry marker{};
 assert(resetLedger.history(1,marker)==ArchiveRead::Found);
 assert(marker.phase==Phase::EventReset && marker.economy==43 && marker.amount==70);

 struct VariableSlots final:WalletSlots {
  std::vector<uint8_t> slots[2];
  Read read(uint8_t slot, uint8_t *out, size_t cap, size_t &used) noexcept override {
   used=slots[slot].size();
   if (!used) return Read::Missing;
   if (used>cap) return Read::TooLarge;
   memcpy(out,slots[slot].data(),used);
   return Read::Found;
  }
  Write replace(uint8_t slot, const uint8_t *bytes, size_t size) noexcept override {
   slots[slot].assign(bytes,bytes+size);
   return Write::Durable;
  }
  bool canGrow() const noexcept override { return true; }
 };
 VariableSlots allVariable;
 WalletJournal allJournal(allVariable);
 JournalStateAdapter allStore(allJournal);
 Ledger allPending(allStore);
 assert(bootWallet(allJournal,100,allPending)==BootResult::Ready);
 for (size_t i=0;i<kLegacyTransactions+8;++i)
  assert(allPending.acceptPrepare(tx(uint8_t(i+1)),200,1)==Result::Ok);
 assert(bootWallet(allJournal,100,allPending)==BootResult::Ready);
 assert(allPending.state().entries.size()==kLegacyTransactions+8);
 assert(allPending.acceptCommit(tx(40))==Result::Ok);
 assert(allPending.acceptCommit(tx(40))==Result::Duplicate);
 assert(allPending.state().balance==1);

 assert(bootWallet(resetJournal,100,resetLedger,0x123456789abcu)==BootResult::Ready);
 assert(resetLedger.state().device==0x123456789abcu && resetLedger.state().economy==43);
 assert(bootWallet(resetJournal,100,resetLedger,0x123456789abdu)==BootResult::OwnerMismatch);
 assert(!resetLedger.ready());
 assert(bootWallet(allJournal,101,allPending,0x123456789abcu)==BootResult::OwnerMismatch);
 assert(!allPending.ready()); // A legacy journal has no proof for a new node.

 VariableSlots foreign;
 WalletJournal firstDevice(foreign);
 assert(firstDevice.open()==WalletJournal::Status::Uninitialized);
 assert(firstDevice.initialize(100,50,0x123456789abcu));
 State mixed=firstDevice.state();
 mixed.sequence++;
 mixed.device=0x123456789abdu;
 foreign.slots[1].resize(snapshotSize(mixed));
 assert(encodeSnapshot(mixed,foreign.slots[1].data(),foreign.slots[1].size(),used));
 assert(firstDevice.open()==WalletJournal::Status::Corrupt);
}
