#include "horizon/HzWalletProtocol.h"
#include "horizon/HzWalletStore.h"
#include <assert.h>
#include <cstdio>
#include <string.h>
using namespace HzWallet;
struct MemSlots:WalletSlots{
 static constexpr size_t capacity = kSnapshotBytes + kRadioNodeSnapshotBytes +
                                    kCommentSnapshotOverhead + kCommentSnapshotRecord + 2 + kTimeSnapshotRecord;
 uint8_t data[2][capacity]{};size_t size[2]{};bool has[2]{};
 Read read(uint8_t i,uint8_t*out,size_t cap,size_t&n)noexcept override{n=0;if(i>1)return Read::Error;if(!has[i])return Read::Missing;if(size[i]>cap){n=size[i];return Read::TooLarge;}memcpy(out,data[i],size[i]);n=size[i];return Read::Found;}
 Write replace(uint8_t i,const uint8_t*p,size_t n)noexcept override{if(i>1||n>capacity)return Write::Indeterminate;memcpy(data[i],p,n);size[i]=n;has[i]=true;return Write::Durable;}
 uint8_t history[4][kArchiveBytes]{};
 size_t historySize[4]{};
 size_t historyCount=0;
 bool canArchive(uint32_t index) const noexcept override { return index < 4; }
 ArchiveWrite archive(uint32_t owner, uint32_t index, const Entry &entry) noexcept override {
  if (!canArchive(index)) return ArchiveWrite::Full;
  historySize[index]=encodeArchive(owner,index,entry,history[index]);
  if (index >= historyCount) historyCount=index+1;
  return ArchiveWrite::Durable;
 }
 ArchiveRead readArchive(uint32_t owner, uint32_t index, Entry &entry) const noexcept override {
  return index < historyCount && decodeArchive(owner,index,history[index],entry,historySize[index])
      ? ArchiveRead::Found : ArchiveRead::Fault;
 }

};
static TxId tx(){TxId id{};id.bytes[0]=0xA7;id.bytes[15]=0x42;return id;}
static WirePacket msg(Message t,uint32_t s,uint32_t r,uint64_t a=55){WirePacket p{};p.type=t;p.id=tx();p.sender=s;p.receiver=r;p.amount=a;return p;}
static void singleArchivePass() {
 struct Archive : DurableState {
  mutable unsigned reads=0;
  unsigned writes=0, fault=UINT32_MAX;
  Write commit(const State &) noexcept override {++writes;return Write::Durable;}
  ArchiveRead readArchive(uint32_t owner,uint32_t index,Entry &out) const noexcept override {
   ++reads;
   if (index==fault) return ArchiveRead::Fault;
   TxId id{};id.bytes[0]=uint8_t(index+1);
   out=Entry{id,100,owner,55,Phase::Settled};
   return ArchiveRead::Found;
  }
 } files;
 State s; s.owner=200; s.archived=128;
 Ledger ledger(files);assert(ledger.load(s));
 Protocol transport(ledger);ProtocolReply reply{};
 auto p=msg(Message::Prepare,100,200);
 // Unreadable records can hide a prior credit. Never acknowledge or reject a new transfer on uncertainty.
 files.fault=73;
 assert(transport.receive(p,100,200,reply)==ProtocolResult::StorageUncertain);
 assert(!reply.send && files.writes==0);
 files.fault=UINT32_MAX;
 assert(transport.receive(p,100,200,reply,false)==ProtocolResult::LedgerRejected);
 assert(reply.send && reply.packet.type==Message::Reject && !files.writes);
 auto previous=p;
 previous.id={};previous.id.bytes[0]=1;
 for (bool enabled : {false,true}) {
  assert(transport.receive(previous,100,200,reply,enabled)==ProtocolResult::Handled);
  assert(reply.send && reply.packet.type==Message::Receipt && !files.writes);
 }
 previous.amount++;
 assert(transport.receive(previous,100,200,reply)==ProtocolResult::WrongPeer && !reply.send);
 files.reads=0;
 assert(transport.receive(p,100,200,reply)==ProtocolResult::Handled);
 assert(reply.send && reply.packet.type==Message::Ready && files.writes==1);
 std::fprintf(stderr,"PREPARE: %u reads of %u archived records\n",files.reads,s.archived);
 assert(files.reads==s.archived);
 files.reads=0;
 assert(transport.receive(p,100,200,reply,false)==ProtocolResult::Handled);
 assert(reply.packet.type==Message::Ready && !files.reads && files.writes==1);
 p.type=Message::Commit;
 assert(transport.receive(p,100,200,reply)==ProtocolResult::Handled && ledger.state().balance==55);
 assert(transport.receive(p,100,200,reply)==ProtocolResult::Handled && ledger.state().balance==55);
 assert(reply.packet.type==Message::Receipt && !files.reads && files.writes==2);
}
int main(){
 singleArchivePass();
 MemSlots sa,sb;WalletJournal ja(sa),jb(sb);JournalStateAdapter da(ja),db(jb);Ledger sender(da),receiver(db);
 assert(bootWallet(ja,0,sender)==BootResult::NoOwner);
 assert(bootWallet(ja,100,sender)==BootResult::Ready&&sender.state().balance==0);
 assert(bootWallet(jb,200,receiver)==BootResult::Ready&&receiver.state().balance==0);
 // Test fixture injects organizer-provisioned funds only into a seeded state
 // to exercise transfers; production grants use the separate W5 grant path.
 State funded=sender.state();funded.balance=500;assert(ja.save(funded));assert(sender.load(ja.state()));
 constexpr uint32_t senderTime = 1796901600;
 constexpr uint32_t receiverTime = senderTime + 20;
 Protocol a(sender),b(receiver);ProtocolReply reply{};WirePacket inbound{};
 inbound=msg(Message::Probe,100,200,0);
 assert(b.receive(inbound,100,200,reply,false)==ProtocolResult::NoResponse&&!reply.send);
 assert(b.receive(inbound,100,200,reply)==ProtocolResult::Handled);
 assert(reply.packet.type==Message::ProbeReply&&reply.packet.receiver==100&&sameId(reply.packet.id,inbound.id));
 assert(receiver.state().balance==0&&receiver.state().entries[0].phase==Phase::Empty);
 inbound.economy=42;
 assert(b.receive(inbound,100,200,reply)==ProtocolResult::WrongPeer&&!reply.send);
 inbound=msg(Message::ProbeWithComment,100,200,0);
 assert(b.receive(inbound,100,200,reply)==ProtocolResult::Handled);
 assert(matchesProbeReply(reply.packet,inbound.id,200,100,200,true));
 Comment comment{};
 strcpy(comment.data(),"Оплата");
 assert(sender.prepareOutgoing(tx(),200,55,comment,true)==Result::Ok);
 assert(sender.available()==445 && sender.state().entries[0].phase==Phase::Probing);
 assert(bootWallet(ja,100,sender)==BootResult::Ready && sender.reserved()==55);
 WirePacket blocked{};
 assert(!a.makeRetryPacket(sender.state().entries[0],100,blocked));
 assert(sender.markReady(tx())==Result::NotReady);
 assert(sender.confirmProbe(tx())==Result::Ok);
 assert(sender.confirmProbe(tx())==Result::NotReady);
 inbound=msg(Message::Ready,777,100);assert(a.receive(inbound,777,100,reply)==ProtocolResult::WrongPeer);
 inbound=msg(Message::Ready,200,100,56);assert(a.receive(inbound,200,100,reply)==ProtocolResult::WrongPeer);
 assert(sender.state().entries[0].phase==Phase::Prepared);
 WirePacket p{};
 assert(a.makeRetryPacket(sender.state().entries[0],100,p)&&p.comment==comment);
 uint8_t bytes[kMaxWireBytes]{};
 size_t length=0;
 assert(encodeWire(p,bytes,sizeof(bytes),length)&&length==kMaxWireBytes);
 assert(decodeWire(bytes,length,inbound)&&inbound.comment==comment);
 assert(b.receive(inbound,100,200,reply)==ProtocolResult::Handled&&reply.packet.type==Message::Ready);
 assert(receiver.state().entries[0].comment==comment);
 inbound.comment[0]='X';
 ProtocolReply rejected{};
 assert(b.receive(inbound,100,200,rejected)==ProtocolResult::LedgerRejected&&!rejected.send);
 inbound=reply.packet;assert(a.receive(inbound,200,100,reply)==ProtocolResult::Handled&&reply.packet.type==Message::Commit);
 inbound=reply.packet;assert(b.receive(inbound,100,200,reply)==ProtocolResult::Handled&&reply.packet.type==Message::Receipt);
 inbound=reply.packet;assert(a.receive(inbound,200,100,reply,true,senderTime)==ProtocolResult::Handled&&reply.packet.type==Message::FinalAck);
 assert(sender.state().balance==445&&receiver.state().balance==55);
 assert(sender.state().entries[0].completedAt==senderTime);
 assert(receiver.state().entries[0].completedAt==0);
 // The original FINAL_ACK was lost. A late READY must not restart COMMIT.
 const auto settledSequence=sender.state().sequence;
 inbound=msg(Message::Ready,200,100);
 assert(a.receive(inbound,200,100,reply)==ProtocolResult::Handled && reply.send);
 assert(reply.packet.type==Message::FinalAck && sender.state().sequence==settledSequence);
 inbound=msg(Message::Ready,200,100,54);
 assert(a.receive(inbound,200,100,reply)==ProtocolResult::WrongPeer && !reply.send);
 assert(sender.cancelProbes()==Result::Ok && sender.state().entries[0].phase==Phase::Settled);
 inbound=msg(Message::Commit,100,200);assert(b.receive(inbound,100,200,reply)==ProtocolResult::Handled&&receiver.state().balance==55);
 inbound=msg(Message::Prepare,999,200);assert(b.receive(inbound,100,200,reply)==ProtocolResult::WrongPeer);

 // A status query must not let a sender skip READY and cause a receiver credit.
 MemSlots sc;WalletJournal jc(sc);JournalStateAdapter dc(jc);Ledger pendingSender(dc);
 assert(bootWallet(jc,300,pendingSender)==BootResult::Ready);
 State pendingFunded=pendingSender.state();pendingFunded.balance=100;assert(jc.save(pendingFunded));assert(pendingSender.load(jc.state()));
 assert(pendingSender.prepareOutgoing(tx(),400,20)==Result::Ok);
 Protocol pendingProtocol(pendingSender);
 inbound=msg(Message::StatusQuery,400,300,20);
 assert(pendingProtocol.receive(inbound,400,300,reply)==ProtocolResult::NoResponse&&!reply.send);
 assert(pendingSender.state().entries[0].phase==Phase::Prepared);
 assert(pendingSender.state().balance==100);
 WirePacket retry{};
 assert(pendingProtocol.makeRetryPacket(pendingSender.state().entries[0],300,retry));
 assert(retry.type==Message::Prepare&&retry.receiver==400&&retry.amount==20);
 assert(pendingSender.markReady(tx())==Result::Ok);
 assert(pendingProtocol.makeRetryPacket(pendingSender.state().entries[0],300,retry));
 assert(retry.type==Message::StatusQuery);

 // Authenticated peer rejection releases the outgoing reservation durably.
 MemSlots sd;WalletJournal jd(sd);JournalStateAdapter dd(jd);Ledger rejectedSender(dd);
 assert(bootWallet(jd,500,rejectedSender)==BootResult::Ready);
 State rejectedFunded=rejectedSender.state();rejectedFunded.balance=100;assert(jd.save(rejectedFunded));assert(rejectedSender.load(jd.state()));
 assert(rejectedSender.prepareOutgoing(tx(),600,25)==Result::Ok);
 Protocol rejectedProtocol(rejectedSender);
 inbound=msg(Message::Reject,600,500,25);
 assert(rejectedProtocol.receive(inbound,600,500,reply)==ProtocolResult::NoResponse);
 assert(rejectedSender.state().entries[0].phase==Phase::Rejected);
 assert(rejectedSender.available()==100);
 assert(rejectedProtocol.receive(inbound,600,500,reply)==ProtocolResult::NoResponse);
 assert(rejectedSender.available()==100);

 // Receiver status query replays READY/RECEIPT from durable phase, amount-bound.
 inbound=msg(Message::StatusQuery,100,200,55);
 assert(b.receive(inbound,100,200,reply)==ProtocolResult::Handled&&reply.packet.type==Message::Receipt);
 inbound=msg(Message::StatusQuery,100,200,54);
 assert(b.receive(inbound,100,200,reply)==ProtocolResult::WrongPeer&&!reply.send);

 // If the original FINAL_ACK was lost, receiver recovery sends RECEIPT again.
 size_t cursor = 0;
 assert(b.nextRetryPacket(cursor, 200, retry));
 assert(retry.type == Message::Receipt && retry.receiver == 100);
 assert(a.receive(retry,200,100,reply,true,senderTime+1)==ProtocolResult::Handled);
 inbound = reply.packet;
 assert(b.receive(inbound,100,200,reply,true,receiverTime)==ProtocolResult::NoResponse);
 assert(b.receive(inbound,100,200,reply,true,receiverTime+1)==ProtocolResult::NoResponse);
 assert(!b.nextRetryPacket(cursor,200,retry));
 assert(sender.state().balance == 445 && receiver.state().balance == 55);
 assert(bootWallet(ja,100,sender)==BootResult::Ready&&sender.state().entries[0].comment==comment);
 assert(bootWallet(jb,200,receiver)==BootResult::Ready&&receiver.state().entries[0].comment==comment);
 uint8_t archive[kArchiveBytes]{};
 const Entry &original=receiver.state().entries[0];
 assert(sender.state().entries[0].completedAt==senderTime);
 assert(original.completedAt==receiverTime);
 assert(encodeArchive(200,0,original,archive)==kArchiveBytes);
 Entry restored{};
 assert(decodeArchive(200,0,archive,restored,kArchiveBytes)&&restored.comment==comment&&restored.completedAt==receiverTime);
 archive[53]^=1;
 assert(!decodeArchive(200,0,archive,restored,kArchiveBytes));

 Entry prior = original;
 prior.completedAt = 0;
 assert(encodeArchive(200,0,prior,archive)==kCommentArchiveBytes);
 assert(decodeArchive(200,0,archive,restored,kCommentArchiveBytes) && restored.completedAt==0);
 // A second probe has its own ID and a failed probe releases only its reservation.
 TxId second=tx(); second.bytes[1]=1;
 auto probe=msg(Message::Probe,100,200,0);
 probe.id=second;
 assert(sender.prepareOutgoing(second,200,10,{},true)==Result::Ok);
 assert(sender.available()==435);
 assert(b.receive(probe,100,200,reply)==ProtocolResult::Handled);
 assert(matchesProbeReply(reply.packet,second,200,100,200,false));
 assert(!matchesProbeReply(reply.packet,tx(),200,100,200,false));
 assert(bootWallet(ja,100,sender)==BootResult::Ready);
 assert(sender.cancelProbes()==Result::Ok && sender.available()==445);
 assert(sender.state().entries[1].phase==Phase::Rejected);
 assert(sender.confirmProbe(second)==Result::NotReady);
 assert(bootWallet(ja,100,sender)==BootResult::Ready && sender.available()==445);

 // A late PREPARE after rejection cannot leave a permanent incoming reservation.
 MemSlots se; WalletJournal je(se); JournalStateAdapter de(je); Ledger delayedReceiver(de);
 assert(bootWallet(je,600,delayedReceiver)==BootResult::Ready);
 Protocol delayedProtocol(delayedReceiver);
 inbound = msg(Message::Prepare,500,600,25);
 assert(delayedProtocol.receive(inbound,500,600,reply)==ProtocolResult::Handled);
 assert(delayedProtocol.nextRetryPacket(cursor,600,retry));
 assert(retry.type==Message::Ready);
 assert(rejectedProtocol.receive(retry,600,500,reply)==ProtocolResult::Handled);
 assert(reply.packet.type==Message::Reject);
 inbound = reply.packet;
 assert(delayedProtocol.receive(inbound,500,600,reply)==ProtocolResult::NoResponse);
 assert(delayedReceiver.state().entries[0].phase==Phase::Rejected);
 inbound = msg(Message::Prepare,500,600,25);
 assert(delayedProtocol.receive(inbound,500,600,reply)==ProtocolResult::Handled);
 assert(reply.packet.type==Message::Reject);
 assert(delayedReceiver.state().balance==0);

 // Move terminal entries to flash on both PDAs, then replay a radio receipt.
 for (size_t n=0;n<kLegacyTransactions;++n) {
  TxId grant{};
  grant.bytes[0]=uint8_t(n+1);
  assert(sender.creditGrant(grant,99,1,kLegacyEconomy)==Result::Ok);
  assert(receiver.creditGrant(grant,99,1,kLegacyEconomy)==Result::Ok);
 }
 assert(sender.state().archived==2 && receiver.state().archived==1);
 assert(bootWallet(ja,100,sender)==BootResult::Ready && bootWallet(jb,200,receiver)==BootResult::Ready);
 const uint64_t senderBalance=sender.state().balance, receiverBalance=receiver.state().balance;
 inbound=msg(Message::Ready,200,100);
 assert(a.receive(inbound,200,100,reply)==ProtocolResult::Handled && reply.packet.type==Message::FinalAck);
 inbound=reply.packet;
 assert(b.receive(inbound,100,200,reply)==ProtocolResult::NoResponse && !reply.send);
 inbound=msg(Message::Commit,100,200);
 assert(b.receive(inbound,100,200,reply)==ProtocolResult::Handled&&reply.packet.type==Message::Receipt);
 inbound=reply.packet;
 assert(a.receive(inbound,200,100,reply)==ProtocolResult::Handled&&reply.packet.type==Message::FinalAck);
 assert(sender.state().balance==senderBalance && receiver.state().balance==receiverBalance);

 // The same two physical PDAs get new radio nodes. Preserve old records and
 // accept wallet frames only for the confirmed current address.
 constexpr uint64_t deviceA = 0x123456789abcu, deviceB = 0x123456789abdu;
 assert(bootWallet(ja,100,sender,deviceA)==BootResult::Ready);
 assert(bootWallet(jb,200,receiver,deviceB)==BootResult::Ready);
 assert(bootWallet(ja,101,sender,deviceA)==BootResult::Ready);
 assert(bootWallet(jb,201,receiver,deviceB)==BootResult::Ready);
 assert(sender.state().owner==100 && receiver.state().owner==200);
 assert(sender.setRadioNode(101)==Result::Ok && receiver.setRadioNode(201)==Result::Ok);
 assert(sender.history(0,restored)==ArchiveRead::Found && restored.sender==100 && restored.comment==comment);
 assert(receiver.history(0,restored)==ArchiveRead::Found && restored.receiver==200 && restored.comment==comment);
 inbound=msg(Message::Probe,101,200,0);
 assert(b.receive(inbound,101,201,reply)==ProtocolResult::WrongPeer);
 assert(b.receive(inbound,101,200,reply)==ProtocolResult::StorageUncertain);
 inbound=msg(Message::Probe,101,201,0);
 assert(b.receive(inbound,101,201,reply)==ProtocolResult::Handled && reply.packet.sender==201);
 assert(bootWallet(jb,201,receiver,deviceA)==BootResult::OwnerMismatch && !receiver.ready());
 assert(bootWallet(jb,201,receiver,deviceB)==BootResult::Ready && receiver.state().activeRadioNode()==201);
 assert(receiver.state().balance==receiverBalance && receiver.state().archived==1);
 assert(receiver.replaceProfileBalance(tx(),0)==Result::Conflict);
 TxId resetId{}; resetId.bytes[0]=0xfa;
 assert(receiver.replaceProfileBalance(resetId,0)==Result::Ok);
 assert(receiver.replaceProfileBalance(resetId,0)==Result::Duplicate);

 // Do not move an in-flight transfer to a different authenticated address.
 TxId moved{}; moved.bytes[0]=0xfd;
 assert(sender.prepareOutgoing(moved,201,9)==Result::Ok);
 assert(sender.setRadioNode(102)==Result::NotReady);
 assert(sender.checkProfileBalance(resetId,0)==Result::NotReady);
 assert(bootWallet(ja,102,sender,deviceA)==BootResult::Ready);
 assert(sender.state().activeRadioNode()==101 && sender.state().balance==senderBalance);
 assert(!a.nextRetryPacket(cursor,102,retry) && a.nextRetryPacket(cursor,101,retry));
 assert(retry.sender==101 && retry.receiver==201 && sameId(retry.id,moved));
 assert(b.receive(retry,101,201,reply)==ProtocolResult::Handled);
 inbound=reply.packet;assert(a.receive(inbound,201,101,reply)==ProtocolResult::Handled);
 inbound=reply.packet;assert(b.receive(inbound,101,201,reply)==ProtocolResult::Handled);
 inbound=reply.packet;assert(a.receive(inbound,201,101,reply)==ProtocolResult::Handled);
 inbound=reply.packet;assert(b.receive(inbound,101,201,reply)==ProtocolResult::NoResponse);
 assert(sender.state().balance==senderBalance-9 && receiver.state().balance==9);

 // Complete another transfer on the same pair with a fresh probe ID.
 TxId repeat{}; repeat.bytes[0]=0xfe;
 assert(sender.prepareOutgoing(repeat,201,4,{},true)==Result::Ok);
 inbound=msg(Message::Probe,101,201,0);
 inbound.id=repeat;
 assert(b.receive(inbound,101,201,reply)==ProtocolResult::Handled);
 assert(matchesProbeReply(reply.packet,repeat,201,101,201,false));
 assert(!matchesProbeReply(reply.packet,moved,201,101,201,false));
 assert(sender.confirmProbe(repeat)==Result::Ok);
 inbound=msg(Message::Prepare,101,201,4);
 inbound.id=repeat;
 assert(b.receive(inbound,101,201,reply)==ProtocolResult::Handled);
 inbound=reply.packet;assert(a.receive(inbound,201,101,reply)==ProtocolResult::Handled);
 inbound=reply.packet;assert(b.receive(inbound,101,201,reply)==ProtocolResult::Handled);
 inbound=reply.packet;assert(a.receive(inbound,201,101,reply)==ProtocolResult::Handled);
 inbound=reply.packet;assert(b.receive(inbound,101,201,reply)==ProtocolResult::NoResponse);
 assert(sender.state().balance==senderBalance-13 && receiver.state().balance==13);
}
