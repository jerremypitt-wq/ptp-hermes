#include "germes/HzWalletJournal.h"
#include <assert.h>
#include <string.h>
using namespace HzWallet;
struct MemSlots final:WalletSlots {
 uint8_t bytes[2][kSnapshotBytes]{};size_t sizes[2]{};bool present[2]{};bool fail=false;
 Read read(uint8_t i,uint8_t*out,size_t cap,size_t&used)noexcept override{
  used=0;if(i>1)return Read::Error;if(!present[i])return Read::Missing;
  if(sizes[i]>cap)return Read::TooLarge;
  memcpy(out,bytes[i],sizes[i]);
  used=sizes[i];
  return Read::Found;
 }
 Write replace(uint8_t i,const uint8_t*p,size_t n)noexcept override{
  if(i>1||fail||n>kSnapshotBytes)return Write::Indeterminate;
  memcpy(bytes[i],p,n);sizes[i]=n;present[i]=true;return Write::Durable;
 }
};
struct Adapter final:DurableState {
 WalletJournal&j;explicit Adapter(WalletJournal&x):j(x){}
 Write commit(const State&s)noexcept override{return j.save(s)?Write::Durable:Write::Indeterminate;}
};
static TxId tx(uint8_t n){TxId x{};x.bytes[0]=n;return x;}
int main(){
 MemSlots fs;WalletJournal journal(fs);assert(journal.open()==WalletJournal::Status::Uninitialized);
 assert(journal.initialize(100,500));assert(journal.state().balance==500);
 Adapter senderAdapter(journal);Ledger sender(senderAdapter);assert(sender.load(journal.state()));
 assert(sender.prepareOutgoing(tx(1),200,120)==Result::Ok);
 assert(journal.state().sequence==2);
 WalletJournal afterRestart(fs);assert(afterRestart.open()==WalletJournal::Status::Ready);
 assert(afterRestart.state().balance==500&&afterRestart.state().entries[0].phase==Phase::Prepared);
 // Receiver has its own persistent store, as each PDA must.
 MemSlots receiverFs;WalletJournal receiverJournal(receiverFs);
 assert(receiverJournal.open()==WalletJournal::Status::Uninitialized&&receiverJournal.initialize(200,5));
 Adapter receiverAdapter(receiverJournal);Ledger receiver(receiverAdapter);assert(receiver.load(receiverJournal.state()));
 assert(receiver.acceptPrepare(tx(1),100,120)==Result::Ok);
 assert(receiver.acceptCommit(tx(1))==Result::Ok&&receiver.state().balance==125);
 assert(receiver.acceptCommit(tx(1))==Result::Duplicate&&receiver.state().balance==125);
 WalletJournal receiverRestart(receiverFs);assert(receiverRestart.open()==WalletJournal::Status::Ready);
 assert(receiverRestart.state().balance==125&&receiverRestart.state().entries[0].phase==Phase::Committed);
 // Codec rejects bit flips.
 uint8_t snapshot[kSnapshotBytes];size_t used=0;assert(encodeSnapshot(receiverRestart.state(),snapshot,sizeof(snapshot),used));
 State decoded{};assert(decodeSnapshot(snapshot,used,decoded)&&decoded.balance==125);
 snapshot[33]^=0x40;assert(!decodeSnapshot(snapshot,used,decoded));
 // Indeterminate slot write locks journal; never advertises candidate as saved.
 receiverFs.fail=true;State next=receiverRestart.state();next.balance++;
 assert(!receiverRestart.save(next)&&receiverRestart.status()==WalletJournal::Status::Uncertain);
 assert(receiverRestart.state().owner==0);
}
