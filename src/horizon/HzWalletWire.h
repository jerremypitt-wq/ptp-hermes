#pragma once
// Wallet payload framing only. CRC detects accidental damage; it is NOT
// authentication. The caller must enforce Meshtastic transport trust/PKI.
#include "horizon/HzWalletLedger.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>
namespace HzWallet {
static constexpr uint8_t kWireVersion=2;
static constexpr size_t kLegacyWireBytes=38;
static constexpr size_t kWireBytes=kLegacyWireBytes+8;
static constexpr size_t kMaxWireBytes=kWireBytes+kCommentBytes;
enum class Message:uint8_t { Prepare=1,Ready=2,Commit=3,Receipt=4,FinalAck=5,Reject=6,StatusQuery=7, Probe=8, ProbeReply=9, ProbeWithComment=10, ProbeWithCommentReply=11 };
struct WirePacket { Message type=Message::Prepare; TxId id{}; uint32_t sender=0,receiver=0; uint64_t amount=0; uint64_t economy=kLegacyEconomy; Comment comment{}; };
inline bool matchesProbeReply(const WirePacket &reply, const TxId &nonce,
                              uint32_t peer, uint32_t owner, uint32_t radioFrom, bool withComment = false) noexcept {
 return reply.type == (withComment ? Message::ProbeWithCommentReply : Message::ProbeReply) && peer && peer == radioFrom &&
        reply.sender == peer && reply.receiver == owner && sameId(reply.id, nonce);
}
inline uint32_t wireCrc(const uint8_t *data,size_t size) {
 uint32_t crc=UINT32_MAX;
 for(size_t i=0;i<size;i++) {
  crc^=data[i];
  for(int bit=0;bit<8;bit++) crc=(crc>>1)^((crc&1)?UINT32_C(0xedb88320):0);
 }
 return crc^UINT32_MAX;
}
inline void wirePut32(uint8_t *p,uint32_t v) { for(int i=0;i<4;i++) p[i]=uint8_t(v>>(8*i)); }
inline uint32_t wireGet32(const uint8_t *p) {
 return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);
}
inline void wirePut64(uint8_t *p,uint64_t v) { for(int i=0;i<8;i++) p[i]=uint8_t(v>>(8*i)); }
inline uint64_t wireGet64(const uint8_t *p) {
 uint64_t value=0;
 for(int i=0;i<8;i++) value|=uint64_t(p[i])<<(8*i);
 return value;
}
inline bool validMessage(uint8_t type) {
 return type>=uint8_t(Message::Prepare)&&type<=uint8_t(Message::ProbeWithCommentReply);
}
inline bool validWireAmount(Message type, uint64_t amount) {
 if (type == Message::Probe || type == Message::ProbeReply ||
     type == Message::ProbeWithComment || type == Message::ProbeWithCommentReply) return amount == 0;
 return amount && amount <= kMaxBalance;
}
inline bool encodeWire(const WirePacket &packet,uint8_t *out,size_t capacity,size_t &used) {
 used=0;
 uint8_t idBits=0;
 for(uint8_t byte:packet.id.bytes) idBits|=byte;
 const bool extended = packet.comment[0] != 0;
 const bool legacy = !extended && packet.economy == kLegacyEconomy;
 const size_t size = extended ? kMaxWireBytes : legacy ? kLegacyWireBytes : kWireBytes;
 if (!validComment(packet.comment) || (extended && packet.type != Message::Prepare)) return false;
 if(!out||capacity<size||!packet.economy||!validMessage(uint8_t(packet.type))||!idBits||
    !packet.sender||!packet.receiver||packet.sender==packet.receiver) return false;
 if(!validWireAmount(packet.type, packet.amount)) return false;
 out[0]=extended ? 3 : legacy ? 1 : kWireVersion;
 out[1]=uint8_t(packet.type);
 memcpy(out+2,packet.id.bytes,16);
 wirePut32(out+18,packet.sender);
 wirePut32(out+22,packet.receiver);
 wirePut64(out+26,packet.amount);
 if (!legacy) wirePut64(out+34, packet.economy);
 if (extended) memcpy(out+42,packet.comment.data(),packet.comment.size());
 wirePut32(out+size-4,wireCrc(out,size-4));
 used=size;
 return true;
}
inline bool decodeWire(const uint8_t *in,size_t size,WirePacket &out) {
 if (!in || (size != kMaxWireBytes && size != kWireBytes && size != kLegacyWireBytes)) return false;
 const bool extended = size == kMaxWireBytes;
 const bool legacy = size == kLegacyWireBytes;
 if (in[0] != (extended ? 3 : legacy ? 1 : kWireVersion) || !validMessage(in[1]) ||
     wireGet32(in+size-4)!=wireCrc(in,size-4)) return false;
 WirePacket packet{};
 packet.type=Message(in[1]);
 memcpy(packet.id.bytes,in+2,16);
 packet.sender=wireGet32(in+18);
 packet.receiver=wireGet32(in+22);
 packet.amount=wireGet64(in+26);
 packet.economy=legacy ? kLegacyEconomy : wireGet64(in+34);
 if (extended) {
  memcpy(packet.comment.data(),in+42,packet.comment.size());
  if (packet.type != Message::Prepare || !packet.comment[0] || !validComment(packet.comment)) return false;
 }
 uint8_t idBits=0;
 for(uint8_t byte:packet.id.bytes) idBits|=byte;
 if(!idBits||!packet.economy||!packet.sender||!packet.receiver||packet.sender==packet.receiver||
    !validWireAmount(packet.type, packet.amount)) return false;
 out=packet;
 return true;
}
}
