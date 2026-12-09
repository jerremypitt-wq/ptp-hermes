#pragma once
// W2 composition: Ledger -> Journal -> WalletSlots. Production Slot adapter
// remains platform-specific; all money starts at zero on first wallet boot.
#include "horizon/HzWalletJournal.h"
namespace HzWallet {
class JournalStateAdapter final:public DurableState{
 public:explicit JournalStateAdapter(WalletJournal&j):journal_(j){}
 Write commit(const State&candidate)noexcept override{
  if(journal_.status()!=WalletJournal::Status::Ready||
     candidate.owner!=journal_.state().owner||!validState(candidate))
   return Write::Indeterminate;
  return journal_.save(candidate)?Write::Durable:Write::Indeterminate;
 }
 ArchiveRead readArchive(uint32_t owner, uint32_t index, Entry &entry) const noexcept override {
  return journal_.slots().readArchive(owner, index, entry);
 }
 bool canArchive(uint32_t index) const noexcept override { return journal_.slots().canArchive(index); }
 bool canGrow() const noexcept override { return journal_.slots().canGrow(); }
 ArchiveWrite archive(uint32_t owner, uint32_t index, const Entry &entry) noexcept override {
  return journal_.slots().archive(owner, index, entry);
 }
 private:WalletJournal&journal_;
};
enum class BootResult:uint8_t{Ready,NoOwner,IoError,Corrupt,Uncertain,OwnerMismatch,InitFailed,InvalidSnapshot};
inline BootResult bootWallet(WalletJournal&journal,uint32_t localNode,Ledger&ledger,uint64_t device=0)noexcept{
 if(!localNode)return BootResult::NoOwner;
 auto status=journal.open();
 if(status==WalletJournal::Status::Uninitialized){
  // Profile install cannot seed funds. First initialization always zero.
  if(!journal.initialize(localNode,0,device))return BootResult::InitFailed;
 }else if(status!=WalletJournal::Status::Ready){
  switch(status){
   case WalletJournal::Status::IoError:return BootResult::IoError;
   case WalletJournal::Status::Corrupt:return BootResult::Corrupt;
   case WalletJournal::Status::Uncertain:return BootResult::Uncertain;
   default:return BootResult::InvalidSnapshot;
  }
 }
 if (journal.state().owner != localNode ||
     (journal.state().device && journal.state().device != device)) return BootResult::OwnerMismatch;
 if (device && !journal.state().device) {
  State bound = journal.state();
  bound.device = device;
  if (!journal.save(bound)) return BootResult::Uncertain;
 }
 return ledger.load(journal.state())?BootResult::Ready:BootResult::InvalidSnapshot;
}
}
