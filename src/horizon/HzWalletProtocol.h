#pragma once
#include "horizon/HzWalletWire.h"
namespace HzWallet {
enum class ProtocolResult : uint8_t { Handled, Malformed, WrongPeer, LedgerRejected, StorageUncertain, NoResponse };
struct ProtocolReply { bool send=false; WirePacket packet{}; };
inline const Entry *findEntry(const State &state,const TxId &id) {
 for(const Entry &entry:state.entries) {
  if(entry.phase!=Phase::Empty&&sameId(entry.id,id)) return &entry;
 }
 return nullptr;
}
class Protocol {
 public:
 explicit Protocol(Ledger &ledger):ledger_(ledger) {}
 ProtocolResult receive(const WirePacket &packet,uint32_t radioFrom,uint32_t localNode,ProtocolReply &reply) noexcept {
  reply=ProtocolReply{};
  if(!radioFrom||!localNode||packet.sender!=radioFrom||packet.receiver!=localNode||packet.sender==packet.receiver)
   return ProtocolResult::WrongPeer;
  const Entry *known=findEntry(ledger_.state(),packet.id);
  if(packet.type!=Message::Prepare) {
   if(!known||known->amount!=packet.amount)
    return ProtocolResult::WrongPeer;
   if((packet.type==Message::Ready||packet.type==Message::Receipt)&&
      (known->sender!=localNode||known->receiver!=radioFrom))
    return ProtocolResult::WrongPeer;
   if((packet.type==Message::Commit||packet.type==Message::FinalAck)&&
      (known->receiver!=localNode||known->sender!=radioFrom))
    return ProtocolResult::WrongPeer;
   if(packet.type==Message::StatusQuery&&known->sender!=radioFrom&&known->receiver!=radioFrom)
    return ProtocolResult::WrongPeer;
   if(packet.type==Message::Reject&&known->sender!=radioFrom&&known->receiver!=radioFrom)
    return ProtocolResult::WrongPeer;
  }
  Result result=Result::Invalid;
  Message response=Message::Reject;
  bool respond=true;
  switch(packet.type) {
   case Message::Prepare:
    result=ledger_.acceptPrepare(packet.id,packet.sender,packet.amount);
    if(result==Result::Ok||result==Result::Duplicate) {
     const Entry *entry=findEntry(ledger_.state(),packet.id);
     response=(entry&&(entry->phase==Phase::Committed||entry->phase==Phase::Settled))
       ?Message::Receipt:Message::Ready;
    }
    break;
   case Message::Ready:
    result=ledger_.markReady(packet.id);
    if(result==Result::Ok||result==Result::Duplicate) response=Message::Commit;
    break;
   case Message::Commit:
    result=ledger_.acceptCommit(packet.id);
    if(result==Result::Ok||result==Result::Duplicate) response=Message::Receipt;
    break;
   case Message::Receipt:
    result=ledger_.settleReceipt(packet.id);
    if(result==Result::Ok||result==Result::Duplicate) response=Message::FinalAck;
    break;
   case Message::FinalAck:
    respond=false;
    result=ledger_.acknowledgeIncoming(packet.id);
    break;
   case Message::Reject:
    respond=false;
    result=ledger_.rejectOutgoing(packet.id,radioFrom);
    break;
   case Message::StatusQuery: {
    const Entry *entry=findEntry(ledger_.state(),packet.id);
    if(!entry) { result=Result::NotReady; break; }
    if(entry->sender==localNode) {
     if(entry->phase==Phase::Settled) response=Message::FinalAck;
     else if(entry->phase==Phase::Ready) response=Message::Commit;
     else if(entry->phase==Phase::Rejected) response=Message::Reject;
     else respond=false; // PREPARED sender has not received READY: never trigger COMMIT.
    } else {
     if(entry->phase==Phase::Committed||entry->phase==Phase::Settled) response=Message::Receipt;
     else if(entry->phase==Phase::Prepared) response=Message::Ready;
     else if(entry->phase==Phase::Rejected) response=Message::Reject;
     else respond=false;
    }
    result=Result::Ok;
    break;
   }
   default:
    return ProtocolResult::Malformed;
  }
  if(result==Result::StorageUncertain||!ledger_.ready()) return ProtocolResult::StorageUncertain;
  if(result!=Result::Ok&&result!=Result::Duplicate) {
   // Only an initial PREPARE can be refused without implying that
   // a previously accepted COMMIT did not credit the recipient.
   if(!respond || packet.type!=Message::Prepare || known)
    return ProtocolResult::LedgerRejected;
   response=Message::Reject;
  }
  if(respond) {
   reply.packet.type=response;
   reply.packet.id=packet.id;
   reply.packet.sender=localNode;
   reply.packet.receiver=radioFrom;
   reply.packet.amount=known?known->amount:packet.amount;
   reply.send=true;
  }
  if(result==Result::Ok||result==Result::Duplicate)
   return reply.send?ProtocolResult::Handled:ProtocolResult::NoResponse;
  return ProtocolResult::LedgerRejected;
 }
 bool makeRetryPacket(const Entry &entry,uint32_t localNode,WirePacket &out) const noexcept {
  if(entry.sender!=localNode||!entry.receiver||!entry.amount) return false;
  if(entry.phase==Phase::Prepared) out.type=Message::Prepare;
  else if(entry.phase==Phase::Ready) out.type=Message::StatusQuery;
  else return false;
  out.id=entry.id;out.sender=localNode;out.receiver=entry.receiver;out.amount=entry.amount;
  return true;
 }
 private:
 Ledger &ledger_;
};
}
