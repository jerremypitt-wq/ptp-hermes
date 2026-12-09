#include "horizon/HzWalletProtocol.h"
#include "horizon/HzWalletStore.h"
#include <assert.h>
#include <string.h>
using namespace HzWallet;
struct MemSlots:WalletSlots{
 uint8_t data[2][kSnapshotBytes]{};size_t size[2]{};bool has[2]{};
 Read read(uint8_t i,uint8_t*out,size_t cap,size_t&n)noexcept override{n=0;if(i>1)return Read::Error;if(!has[i])return Read::Missing;if(size[i]>cap)return Read::TooLarge;memcpy(out,data[i],size[i]);n=size[i];return Read::Found;}
 Write replace(uint8_t i,const uint8_t*p,size_t n)noexcept override{if(i>1||n>kSnapshotBytes)return Write::Indeterminate;memcpy(data[i],p,n);size[i]=n;has[i]=true;return Write::Durable;}
 uint8_t history[2][kArchiveBytes]{};
 size_t historyCount=0;
 bool canArchive(uint32_t index) const noexcept override { return index < 2; }
 ArchiveWrite archive(uint32_t owner, uint32_t index, const Entry &entry) noexcept override {
  if (!canArchive(index)) return ArchiveWrite::Full;
  encodeArchive(owner,index,entry,history[index]);
  if (index >= historyCount) historyCount=index+1;
  return ArchiveWrite::Durable;
 }
 ArchiveRead readArchive(uint32_t owner, uint32_t index, Entry &entry) const noexcept override {
  return index < historyCount && decodeArchive(owner,index,history[index],entry)
      ? ArchiveRead::Found : ArchiveRead::Fault;
 }

};
static TxId tx(){TxId id{};id.bytes[0]=0xA7;id.bytes[15]=0x42;return id;}
static WirePacket msg(Message t,uint32_t s,uint32_t r,uint64_t a=55){WirePacket p{};p.type=t;p.id=tx();p.sender=s;p.receiver=r;p.amount=a;return p;}
int main(){
 MemSlots sa,sb;WalletJournal ja(sa),jb(sb);JournalStateAdapter da(ja),db(jb);Ledger sender(da),receiver(db);
 assert(bootWallet(ja,0,sender)==BootResult::NoOwner);
 assert(bootWallet(ja,100,sender)==BootResult::Ready&&sender.state().balance==0);
 assert(bootWallet(jb,200,receiver)==BootResult::Ready&&receiver.state().balance==0);
 // Test fixture injects organizer-provisioned funds only into a seeded state
 // to exercise transfers; production grants use the separate W5 grant path.
 State funded=sender.state();funded.balance=500;assert(ja.save(funded));assert(sender.load(ja.state()));
 Protocol a(sender),b(receiver);ProtocolReply reply{};WirePacket inbound{};
 inbound=msg(Message::Probe,100,200,0);
 assert(b.receive(inbound,100,200,reply,false)==ProtocolResult::NoResponse&&!reply.send);
 assert(b.receive(inbound,100,200,reply)==ProtocolResult::Handled);
 assert(reply.packet.type==Message::ProbeReply&&reply.packet.receiver==100&&sameId(reply.packet.id,inbound.id));
 assert(receiver.state().balance==0&&receiver.state().entries[0].phase==Phase::Empty);
 inbound.economy=42;
 assert(b.receive(inbound,100,200,reply)==ProtocolResult::WrongPeer&&!reply.send);
 assert(sender.prepareOutgoing(tx(),200,55)==Result::Ok);
 inbound=msg(Message::Ready,777,100);assert(a.receive(inbound,777,100,reply)==ProtocolResult::WrongPeer);
 inbound=msg(Message::Ready,200,100,56);assert(a.receive(inbound,200,100,reply)==ProtocolResult::WrongPeer);
 assert(sender.state().entries[0].phase==Phase::Prepared);
 auto p=msg(Message::Prepare,100,200);assert(b.receive(p,100,200,reply)==ProtocolResult::Handled&&reply.packet.type==Message::Ready);
 inbound=reply.packet;assert(a.receive(inbound,200,100,reply)==ProtocolResult::Handled&&reply.packet.type==Message::Commit);
 inbound=reply.packet;assert(b.receive(inbound,100,200,reply)==ProtocolResult::Handled&&reply.packet.type==Message::Receipt);
 inbound=reply.packet;assert(a.receive(inbound,200,100,reply)==ProtocolResult::Handled&&reply.packet.type==Message::FinalAck);
 assert(sender.state().balance==445&&receiver.state().balance==55);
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
 assert(a.receive(retry,200,100,reply)==ProtocolResult::Handled);
 inbound = reply.packet;
 assert(b.receive(inbound,100,200,reply)==ProtocolResult::NoResponse);
 assert(!b.nextRetryPacket(cursor,200,retry));
 assert(sender.state().balance == 445 && receiver.state().balance == 55);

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
 assert(sender.state().archived==1 && receiver.state().archived==1);
 assert(bootWallet(ja,100,sender)==BootResult::Ready && bootWallet(jb,200,receiver)==BootResult::Ready);
 const uint64_t senderBalance=sender.state().balance, receiverBalance=receiver.state().balance;
 inbound=msg(Message::Commit,100,200);
 assert(b.receive(inbound,100,200,reply)==ProtocolResult::Handled&&reply.packet.type==Message::Receipt);
 inbound=reply.packet;
 assert(a.receive(inbound,200,100,reply)==ProtocolResult::Handled&&reply.packet.type==Message::FinalAck);
 assert(sender.state().balance==senderBalance && receiver.state().balance==receiverBalance);
}
