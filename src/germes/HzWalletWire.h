#pragma once
// W3 transport contract. Packet authentication/encryption is provided by the
// existing radio transport; this codec only validates wallet payload framing.
#include "germes/HzWalletLedger.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>
namespace HzWallet {
static constexpr uint8_t kWireVersion=1;
static constexpr size_t kWireBytes=1+1+16+4+4+8+4;
enum class Message:uint8_t{Prepare=1,Ready=2,Commit=3,Receipt=4,FinalAck=5,Reject=6,StatusQuery=7};
struct WirePacket { Message type=Message::Prepare; TxId id{}; uint32_t sender=0,receiver=0; uint64_t amount=0; uint32_t checksum=0; };
inline uint32_t wireCrc(const uint8_t*p,size_t n){uint32_t c=UINT32_MAX;for(size_t i=0;i<n;i++){c^=p[i];for(int b=0;b<8;b++)c=(c>>1)^((c&1)?UINT32_C(0xedb88320):0);}return c^UINT32_MAX;}
inline void wirePut32(uint8_t*p,uint32_t v){for(int i=0;i<4;i++)p[i]=uint8_t(v>>(8*i));}
inline uint32_t wireGet32(const uint8_t*p){return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);}
inline void wirePut64(uint8_t*p,uint64_t v){for(int i=0;i<8;i++)p[i]=uint8_t(v>>(8*i));}
inline uint64_t wireGet64(const uint8_t*p){uint64_t v=0;for(int i=0;i<8;i++)v|=uint64_t(p[i])<<(8*i);return v;}
inline bool validMessage(uint8_t t){return t>=uint8_t(Message::Prepare)&&t<=uint8_t(Message::StatusQuery);}
inline bool encodeWire(const WirePacket&p,uint8_t*out,size_t cap,size_t&used){
 used=0;uint8_t idOr=0;for(auto b:p.id.bytes)idOr|=b;
 if(!out||cap<kWireBytes||!validMessage(uint8_t(p.type))||!idOr||!p.sender||!p.receiver||p.sender==p.receiver)return false;
 if((p.type==Message::Prepare||p.type==Message::Commit)&&(!p.amount||p.amount>kMaxBalance))return false;
 out[0]=kWireVersion;out[1]=uint8_t(p.type);memcpy(out+2,p.id.bytes,16);wirePut32(out+18,p.sender);wirePut32(out+22,p.receiver);wirePut64(out+26,p.amount);wirePut32(out+34,wireCrc(out,34));used=kWireBytes;return true;
}
inline bool decodeWire(const uint8_t*in,size_t n,WirePacket&out){
 if(!in||n!=kWireBytes||in[0]!=kWireVersion||!validMessage(in[1])||wireGet32(in+34)!=wireCrc(in,34))return false;
 WirePacket p{};p.type=Message(in[1]);memcpy(p.id.bytes,in+2,16);p.sender=wireGet32(in+18);p.receiver=wireGet32(in+22);p.amount=wireGet64(in+26);
 uint8_t idOr=0;for(auto b:p.id.bytes)idOr|=b;
 if(!idOr||!p.sender||!p.receiver||p.sender==p.receiver||((p.type==Message::Prepare||p.type==Message::Commit)&&(!p.amount||p.amount>kMaxBalance)))return false;
 out=p;return true;
}
}
