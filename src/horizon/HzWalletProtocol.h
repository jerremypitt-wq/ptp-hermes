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
 ProtocolResult receive(const WirePacket &packet,uint32_t radioFrom,uint32_t localNode,ProtocolReply &reply,
                        bool acceptNewPayments = true, uint32_t completedAt = 0) noexcept {
  reply=ProtocolReply{};
  if(!radioFrom||!localNode||packet.sender!=radioFrom||packet.receiver!=localNode||packet.sender==packet.receiver)
   return ProtocolResult::WrongPeer;
  if (!ledger_.ready() || ledger_.state().activeRadioNode() != localNode) return ProtocolResult::StorageUncertain;
  const uint32_t owner = ledger_.state().owner;
  if (radioFrom == owner) return ProtocolResult::WrongPeer;
  if (packet.economy != ledger_.state().economy) return ProtocolResult::WrongPeer;
  if (packet.type == Message::Probe || packet.type == Message::ProbeWithComment) {
   if (!acceptNewPayments || !ledger_.canReceiveNewPayment(packet.type == Message::ProbeWithComment)) return ProtocolResult::NoResponse;
   reply.packet = packet;
   reply.packet.type = packet.type == Message::Probe ? Message::ProbeReply : Message::ProbeWithCommentReply;
   reply.packet.sender = localNode;
   reply.packet.receiver = radioFrom;
   reply.send = true;
   return ProtocolResult::Handled;
  }
  if (packet.type == Message::ProbeReply || packet.type == Message::ProbeWithCommentReply) return ProtocolResult::NoResponse;
  const Entry *known=findEntry(ledger_.state(),packet.id);
  Entry archived{};
  if (!known && packet.type != Message::Prepare) {
   const auto result = ledger_.archivedEntry(packet.id, archived);
   if (result == ArchiveRead::Fault) return ProtocolResult::StorageUncertain;
   if (result == ArchiveRead::Found) return answerArchived(archived, owner, packet, reply);
  }
  if (known && known->phase == Phase::Granted) return ProtocolResult::WrongPeer;
  if(packet.type!=Message::Prepare) {
   if(!known||known->amount!=packet.amount)
    return ProtocolResult::WrongPeer;
   if((packet.type==Message::Ready||packet.type==Message::Receipt)&&
      (known->sender!=owner||known->receiver!=radioFrom))
    return ProtocolResult::WrongPeer;
   if((packet.type==Message::Commit||packet.type==Message::FinalAck)&&
      (known->receiver!=owner||known->sender!=radioFrom))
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
    result = ledger_.acceptPrepare(packet.id,packet.sender,packet.amount,packet.comment,&archived,acceptNewPayments);
    if (archived.phase != Phase::Empty) return answerArchived(archived, owner, packet, reply);
    if(result==Result::Ok||result==Result::Duplicate) {
     const Entry *entry=findEntry(ledger_.state(),packet.id);
     if (!entry) return ProtocolResult::StorageUncertain;
     if (entry->phase == Phase::Rejected) response = Message::Reject;
     else if (entry->phase == Phase::Committed || entry->phase == Phase::Settled) response = Message::Receipt;
     else response = Message::Ready;
    }
    break;
   case Message::Ready:
    // A settled sender has already persisted the receipt. Answer a delayed
    // READY directly, including when the original FINAL_ACK was lost.
    if (known->phase == Phase::Rejected || known->phase == Phase::Settled) {
     result = Result::Duplicate;
     response = known->phase == Phase::Settled ? Message::FinalAck : Message::Reject;
     break;
    }
    result=ledger_.markReady(packet.id);
    if(result==Result::Ok||result==Result::Duplicate) response=Message::Commit;
    break;
   case Message::Commit:
    result=ledger_.acceptCommit(packet.id);
    if(result==Result::Ok||result==Result::Duplicate) response=Message::Receipt;
    break;
   case Message::Receipt:
    result=ledger_.settleReceipt(packet.id, completedAt);
    if(result==Result::Ok||result==Result::Duplicate) response=Message::FinalAck;
    break;
   case Message::FinalAck:
    respond=false;
    result=ledger_.acknowledgeIncoming(packet.id, completedAt);
    break;
   case Message::Reject:
    respond=false;
    result = known->sender == owner ? ledger_.rejectOutgoing(packet.id, radioFrom)
                                      : ledger_.rejectIncoming(packet.id, radioFrom);
    break;
   case Message::StatusQuery: {
    const Entry *entry=findEntry(ledger_.state(),packet.id);
    if(!entry) { result=Result::NotReady; break; }
    if(entry->sender==owner) {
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
   reply.packet.amount=packet.amount;
   reply.packet.economy = packet.economy;
   reply.send=true;
  }
  if(result==Result::Ok||result==Result::Duplicate)
   return reply.send?ProtocolResult::Handled:ProtocolResult::NoResponse;
  return ProtocolResult::LedgerRejected;
 }
 bool makeRetryPacket(const Entry &entry,uint32_t localNode,WirePacket &out) const noexcept {
  if (!ledger_.ready() || ledger_.state().activeRadioNode() != localNode) return false;
  const uint32_t owner = ledger_.state().owner;
  uint32_t peer = 0;
  if (entry.sender == owner) {
   peer = entry.receiver;
   if (entry.phase == Phase::Prepared) out.type = Message::Prepare;
   else if (entry.phase == Phase::Ready) out.type = Message::StatusQuery;
   else return false;
  } else if (entry.receiver == owner) {
   peer = entry.sender;
   if (entry.phase == Phase::Prepared) out.type = Message::Ready;
   else if (entry.phase == Phase::Committed) out.type = Message::Receipt;
   else return false;
  }
  if (!peer || peer == localNode || peer == owner || !entry.amount) return false;
  out.id = entry.id;
  out.sender = localNode;
  out.receiver = peer;
  out.amount = entry.amount;
  out.economy = ledger_.state().economy;
  out.comment = out.type == Message::Prepare ? entry.comment : Comment{};
  return true;
 }
 bool nextRetryPacket(size_t &cursor, uint32_t localNode, WirePacket &out) const noexcept {
  return nextRetryPacket(cursor, localNode, out, [](const WirePacket &) { return true; });
 }
 template <typename Due>
 bool nextRetryPacket(size_t &cursor, uint32_t localNode, WirePacket &out, Due due) const noexcept {
  const size_t slots = ledger_.state().entries.size();
  for (size_t scanned = 0; scanned < slots; ++scanned) {
   const size_t index = cursor % slots;
   cursor = (index + 1) % slots;
   if (makeRetryPacket(ledger_.state().entries[index], localNode, out) && due(out)) return true;
  }
  return false;
 }
 private:
 static ProtocolResult answerArchived(const Entry &entry, uint32_t owner, const WirePacket &packet,
                                      ProtocolReply &reply) noexcept {
  const bool outgoing = entry.sender == owner && entry.receiver == packet.sender;
  const bool incoming = entry.receiver == owner && entry.sender == packet.sender;
  if ((!outgoing && !incoming) || entry.amount != packet.amount || entry.economy != packet.economy ||
      entry.phase == Phase::Granted || eventMarker(entry.phase) ||
      (packet.type == Message::Prepare && entry.comment != packet.comment))
   return ProtocolResult::WrongPeer;
  Message response = Message::Reject;
  if (outgoing) {
   if (packet.type == Message::Receipt || packet.type == Message::StatusQuery || packet.type == Message::Ready) {
    response = entry.phase == Phase::Settled ? Message::FinalAck : Message::Reject;
   } else {
    return ProtocolResult::NoResponse;
   }
  } else {
   if (packet.type != Message::Prepare && packet.type != Message::Commit && packet.type != Message::StatusQuery)
    return ProtocolResult::NoResponse;
   response = entry.phase == Phase::Settled ? Message::Receipt : Message::Reject;
  }
  reply.send = true;
  reply.packet = {response, packet.id, packet.receiver, packet.sender, packet.amount, packet.economy};
  return ProtocolResult::Handled;
 }
 Ledger &ledger_;
};
}
