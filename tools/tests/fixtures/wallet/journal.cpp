#include "horizon/HzWalletJournal.h"
#include <assert.h>
#include <string.h>
using namespace HzWallet;
struct MemSlots final:WalletSlots {
 uint8_t bytes[2][kSnapshotBytes]{};
 size_t sizes[2]{};
 bool present[2]{};
 bool fail=false;
 Read read(uint8_t slot,uint8_t *out,size_t cap,size_t &used) noexcept override {
  used=0;
  if(slot>1) return Read::Error;
  if(!present[slot]) return Read::Missing;
  if(sizes[slot]>cap) return Read::TooLarge;
  memcpy(out,bytes[slot],sizes[slot]);
  used=sizes[slot];
  return Read::Found;
 }
 Write replace(uint8_t slot,const uint8_t *data,size_t size) noexcept override {
  if(slot>1||fail||size>kSnapshotBytes) return Write::Indeterminate;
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
int main() {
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
 memcpy(legacyFs.bytes[0]+28,current+36,kLegacySnapshotBytes-32);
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
}
