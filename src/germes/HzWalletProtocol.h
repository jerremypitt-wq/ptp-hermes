#pragma once
// W3 state-machine bridge between validated wallet wire packets and durable W2
// ledger. Caller must verify transport authentication and bind radioFrom to
// packet.sender before invoking. Responses are sent only after ledger returns.
#include "germes/HzWalletWire.h"
namespace HzWallet {
enum class ProtocolResult:uint8_t{Handled,Malformed,WrongPeer,LedgerRejected,StorageUncertain,NoResponse};
struct ProtocolReply{bool send=false;WirePacket packet{};};
inline const Entry* findEntry(const State&s,const TxId&id){
 for(const Entry&e:s.entries)if(e.phase!=Phase::Empty&&sameId(e.id,id))return &e;
 return nullptr;
}
class Protocol {
 public:
 explicit Protocol(Ledger&ledger):ledger_(ledger){}
 ProtocolResult receive(const WirePacket&p,uint32_t radioFrom,uint32_t localNode,ProtocolReply&reply)noexcept{
  reply=ProtocolReply{};
  if(!radioFrom||!localNode||p.sender!=radioFrom||p.receiver!=localNode||p.sender==p.receiver)
   return ProtocolResult::WrongPeer;
  const Entry*known=findEntry(ledger_.state(),p.id);
  // Every phase after PREPARE is bound to the previously persisted peer and
  // exact amount. A radio-authenticated but unrelated node cannot advance it.
  if(p.type!=Message::Prepare){
   if(!known||(p.type!=Message::StatusQuery&&known->amount!=p.amount))return ProtocolResult::WrongPeer;
   if((p.type==Message::Ready||p.type==Message::Receipt)&&
      (known->sender!=localNode||known->receiver!=radioFrom))return ProtocolResult::WrongPeer;
   if((p.type==Message::Commit||p.type==Message::FinalAck)&&
      (known->receiver!=localNode||known->sender!=radioFrom))return ProtocolResult::WrongPeer;
   if(p.type==Message::StatusQuery&&known->sender!=radioFrom&&known->receiver!=radioFrom)
      return ProtocolResult::WrongPeer;
  }
  Result r=Result::Invalid;Message response=Message::Reject;bool respond=true;
  switch(p.type){
   case Message::Prepare:
    r=ledger_.acceptPrepare(p.id,p.sender,p.amount);
    if(r==Result::Ok||r==Result::Duplicate){
     const Entry*e=findEntry(ledger_.state(),p.id);
     response=(e&&(e->phase==Phase::Committed||e->phase==Phase::Settled))?Message::Receipt:Message::Ready;
    }break;
   case Message::Ready:
    r=ledger_.markReady(p.id);
    if(r==Result::Ok||r==Result::Duplicate){response=Message::Commit;}break;
   case Message::Commit:
    r=ledger_.acceptCommit(p.id);
    if(r==Result::Ok||r==Result::Duplicate){response=Message::Receipt;}break;
   case Message::Receipt:
    r=ledger_.settleReceipt(p.id);
    if(r==Result::Ok||r==Result::Duplicate){response=Message::FinalAck;}break;
   case Message::FinalAck:
    respond=false;r=Result::Duplicate;break;
   case Message::StatusQuery:{
    const Entry*e=findEntry(ledger_.state(),p.id);
    if(!e){r=Result::NotReady;break;}
    if(e->sender==localNode){
     response=(e->phase==Phase::Settled)?Message::FinalAck:Message::Commit;
    }else{
     response=(e->phase==Phase::Committed||e->phase==Phase::Settled)?Message::Receipt:Message::Ready;
    }
    r=Result::Ok;break;
   }
   case Message::Reject:respond=false;r=Result::Duplicate;break;
   default:return ProtocolResult::Malformed;
  }
  if(r==Result::StorageUncertain||!ledger_.ready())return ProtocolResult::StorageUncertain;
  if(r!=Result::Ok&&r!=Result::Duplicate){
   if(!respond)return ProtocolResult::LedgerRejected;
   response=Message::Reject;
  }
  if(respond){
   reply.packet.type=response;reply.packet.id=p.id;reply.packet.sender=localNode;reply.packet.receiver=radioFrom;reply.packet.amount=known?known->amount:p.amount;reply.send=true;
  }
  return (r==Result::Ok||r==Result::Duplicate)?(reply.send?ProtocolResult::Handled:ProtocolResult::NoResponse):ProtocolResult::LedgerRejected;
 }
 private:Ledger&ledger_;
};
}
