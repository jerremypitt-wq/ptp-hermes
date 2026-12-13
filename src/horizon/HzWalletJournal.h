#pragma once
// W2 wallet snapshot codec + dual-slot journal policy.
// Hardware filesystem adapter is intentionally separate: Slot::Durable must
// mean atomic replacement and power-loss durability, not merely write success.
#include "horizon/HzWalletLedger.h"
#include <string.h>

namespace HzWallet {
static constexpr uint32_t kJournalMagic = UINT32_C(0x31575A48); // HZW1 LE
static constexpr uint16_t kJournalVersion = 9;
static constexpr size_t kLegacySnapshotBytes = 28 + kLegacyTransactions * 33 + 4;
static constexpr size_t kEconomySnapshotBytes = kLegacySnapshotBytes + 8;
static constexpr size_t kSnapshotBytes = kSnapshotOverheadBytes + kLegacyTransactions * kSnapshotEntryBytes;
static constexpr size_t kLegacyArchiveBytes = 49;
static constexpr size_t kOldArchiveBytes = 57;
static constexpr size_t kTimedArchiveBytes = kArchiveChargeBytes;
static constexpr size_t kCommentArchiveBytes = kOldArchiveBytes + kCommentBytes;
static constexpr size_t kArchiveBytes = kTimedArchiveBytes + kCommentBytes;
static constexpr size_t kArchiveQuotaBytes = kWalletQuotaBytes;
static constexpr size_t kMaxSnapshotBytes = kWalletQuotaBytes / 3;
// Leave room for metadata as in-flight legacy transfers settle near quota.
static constexpr size_t kMaxEncodedSnapshotBytes =
    kMaxSnapshotBytes + 14 + kTimeSnapshotRecord * (kMaxSnapshotBytes / kSnapshotEntryBytes);
static constexpr uint32_t kLegacyArchiveMagic = UINT32_C(0x31415a48);
static constexpr uint32_t kOldArchiveMagic = UINT32_C(0x32415a48);
static constexpr uint32_t kCommentArchiveMagic = UINT32_C(0x33415a48);
static constexpr uint32_t kTimedArchiveMagic = UINT32_C(0x34415a48);

inline void put16(uint8_t *p,uint16_t v){p[0]=uint8_t(v);p[1]=uint8_t(v>>8);}
inline void put32(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=uint8_t(v>>(8*i));}
inline void put64(uint8_t *p,uint64_t v){for(unsigned i=0;i<8;i++)p[i]=uint8_t(v>>(8*i));}
inline uint16_t get16(const uint8_t*p){return uint16_t(p[0])|uint16_t(p[1])<<8;}
inline uint32_t get32(const uint8_t*p){uint32_t v=0;for(unsigned i=0;i<4;i++)v|=uint32_t(p[i])<<(8*i);return v;}
inline uint64_t get64(const uint8_t*p){uint64_t v=0;for(unsigned i=0;i<8;i++)v|=uint64_t(p[i])<<(8*i);return v;}
inline uint32_t crc32(const uint8_t*p,size_t n){
 uint32_t c=UINT32_MAX;for(size_t i=0;i<n;i++){c^=p[i];for(unsigned b=0;b<8;b++)c=(c>>1)^((c&1)?UINT32_C(0xedb88320):0);}return c^UINT32_MAX;
}
inline bool archiveFits(uint32_t index) noexcept {
 return uint64_t(index + UINT64_C(1)) * kArchiveChargeBytes <= kArchiveQuotaBytes;
}
inline size_t encodeArchive(uint32_t owner, uint32_t index, const Entry &entry, uint8_t *bytes) noexcept {
 const bool timed = entry.completedAt != 0;
 const bool commented = entry.comment[0] != 0;
 const size_t size = (timed ? kTimedArchiveBytes : kOldArchiveBytes) + (commented ? kCommentBytes : 0);
 put32(bytes, timed ? kTimedArchiveMagic : commented ? kCommentArchiveMagic : kOldArchiveMagic);
 put32(bytes+4, owner);
 put32(bytes+8, index);
 bytes[12] = static_cast<uint8_t>(entry.phase);
 memcpy(bytes+13, entry.id.bytes, kIdBytes);
 put32(bytes+29, entry.sender);
 put32(bytes+33, entry.receiver);
 put64(bytes+37, entry.amount);
 put64(bytes+45, entry.economy);
 if (timed) put32(bytes+53, entry.completedAt);
 if (commented) memcpy(bytes+(timed ? 57 : 53), entry.comment.data(), kCommentBytes);
 put32(bytes+size-4, crc32(bytes,size-4));
 return size;
}
inline bool decodeArchive(uint32_t owner, uint32_t index, const uint8_t *bytes, Entry &entry,
                          size_t size) noexcept {
 const bool timed = size == kTimedArchiveBytes || size == kArchiveBytes;
 const bool commented = size == kCommentArchiveBytes || size == kArchiveBytes;
 const bool legacy = size == kLegacyArchiveBytes;
 if (!timed && !commented && !legacy && size != kOldArchiveBytes) return false;
 const uint32_t expectedMagic = timed ? kTimedArchiveMagic : commented ? kCommentArchiveMagic :
                                legacy ? kLegacyArchiveMagic : kOldArchiveMagic;
 if (get32(bytes) != expectedMagic ||
     get32(bytes+4) != owner || get32(bytes+8) != index ||
     get32(bytes+size-4) != crc32(bytes,size-4)) return false;
 Entry decoded{};
 decoded.phase = Phase(bytes[12]);
 memcpy(decoded.id.bytes,bytes+13,kIdBytes);
 decoded.sender = get32(bytes+29);
 decoded.receiver = get32(bytes+33);
 decoded.amount = get64(bytes+37);
 decoded.economy = legacy ? kLegacyEconomy : get64(bytes+45);
 if (timed) decoded.completedAt = get32(bytes+53);
 if (commented) memcpy(decoded.comment.data(), bytes+(timed ? 57 : 53), kCommentBytes);
 if (!validComment(decoded.comment) || (commented && !decoded.comment[0]) ||
     (timed && (!decoded.completedAt || decoded.phase != Phase::Settled))) return false;
 uint8_t idBits = 0;
 for (uint8_t b : decoded.id.bytes) idBits |= b;
 const bool profileBalance = decoded.phase == Phase::ProfileBalance;
 const bool administrative = decoded.phase == Phase::Granted || eventMarker(decoded.phase) || profileBalance;
 if (!terminal(decoded.phase) || !idBits || !decoded.sender || !decoded.receiver || !decoded.economy ||
     (!profileBalance && !eventMarker(decoded.phase) && !decoded.amount) || decoded.amount > kMaxBalance ||
     (administrative && decoded.receiver != owner) ||
     (profileBalance && (legacy || decoded.sender != owner)) ||
     (!administrative && decoded.sender == decoded.receiver) ||
     (decoded.sender != owner && decoded.receiver != owner)) return false;
 entry = decoded;
 return true;
}
inline bool validState(const State&s){
 if (s.historyStart > s.archived) return false;
 if (s.radioNode && (!s.device || s.radioNode == s.owner || s.radioNode == UINT32_MAX)) return false;
 if (s.archivedCommentBytes % kCommentBytes || s.archivedCommentBytes / kCommentBytes > s.archived) return false;
 if(!s.owner||!s.economy||s.balance>kMaxBalance|| (s.archived && uint64_t(s.archived) * kLegacyArchiveBytes > kArchiveQuotaBytes))return false;
 uint64_t reserve=0, incoming=0;
 if (s.entries.size() < kLegacyTransactions ||
     s.entries.size() > (kMaxSnapshotBytes - kSnapshotOverheadBytes) / kSnapshotEntryBytes) return false;
 for(size_t i=0;i<s.entries.size();i++){
  const Entry&e=s.entries[i];
  if (!validComment(e.comment) || (e.completedAt && e.phase!=Phase::Settled)) return false;
  if(e.phase==Phase::Empty)continue;
  uint8_t nonzero=0;for(uint8_t b:e.id.bytes)nonzero|=b;
  if(!nonzero||!e.sender||!e.receiver||(e.sender==e.receiver&&e.phase!=Phase::Granted)||!e.amount||e.amount>kMaxBalance)return false;
  if((e.phase<Phase::Prepared||e.phase>Phase::Granted) &&
     (e.phase!=Phase::Probing||e.sender!=s.owner))return false;
  if(e.sender!=s.owner&&e.receiver!=s.owner)return false;
  if(e.phase==Phase::Granted&&e.receiver!=s.owner)return false;
  if(e.sender==s.owner&&e.phase==Phase::Committed)return false;
  if(e.receiver==s.owner&&e.phase==Phase::Ready)return false;
  if(e.receiver==s.owner&&e.phase==Phase::Prepared){
   if(e.amount>kMaxBalance-s.balance-incoming)return false;
   incoming+=e.amount;
  }
  for(size_t j=0;j<i;j++)if(s.entries[j].phase!=Phase::Empty&&sameId(e.id,s.entries[j].id))return false;
  if(e.sender==s.owner&&(e.phase==Phase::Prepared||e.phase==Phase::Ready||e.phase==Phase::Probing)){
   if(e.amount>kMaxBalance-reserve)return false;
   reserve+=e.amount;
  }
 }
 return reserve<=s.balance;
}
inline bool encodeSnapshot(const State&s,uint8_t*out,size_t cap,size_t&used){
 const size_t size = snapshotSize(s);
 const bool extended = size != kSnapshotOverheadBytes + s.entries.size() * kSnapshotEntryBytes;
 const bool current = needsCurrentSnapshot(s);
 used=0;if(!out||cap<size||size>(current ? kMaxEncodedSnapshotBytes : kMaxSnapshotBytes)||!validState(s))return false;
 memset(out,0,size);put32(out,kJournalMagic);put16(out+4,s.historyStart ? 9 : current ? 8 : s.radioNode ? 7 : extended ? 6 : 5);
 put16(out+6,uint16_t(s.entries.size()));put32(out+8,s.owner);put64(out+12,s.balance);put64(out+20,s.sequence);
 put64(out+28,s.economy);
 put32(out+36,s.archived);
 put64(out+40,s.device);
 size_t pos=48;
 if (s.radioNode || current) {
  put32(out+pos,s.radioNode);
  pos += kRadioNodeSnapshotBytes;
 }
 for(const Entry&e:s.entries){
  out[pos++]=uint8_t(e.phase);memcpy(out+pos,e.id.bytes,kIdBytes);pos+=kIdBytes;
  put32(out+pos,e.sender);pos+=4;put32(out+pos,e.receiver);pos+=4;put64(out+pos,e.amount);pos+=8;
 }
 if (extended) {
  put32(out+pos,s.archivedCommentBytes);
  pos += kCommentSnapshotOverhead;
  if (s.historyStart) { put32(out+pos,s.historyStart); pos += 4; }
  if (current) {
   const size_t countPosition = pos;
   pos += 2;
   uint16_t times = 0;
   for (size_t i = 0; i < s.entries.size(); ++i) {
    if (!s.entries[i].completedAt) continue;
    put16(out+pos,uint16_t(i));
    put32(out+pos+2,s.entries[i].completedAt);
    pos += kTimeSnapshotRecord;
    ++times;
   }
   put16(out+countPosition,times);
  }
  for (size_t i = 0; i < s.entries.size(); ++i) {
   const Entry &entry = s.entries[i];
   if (!entry.comment[0]) continue;
   put16(out+pos,uint16_t(i));
   memcpy(out+pos+2,entry.comment.data(),entry.comment.size());
   pos += kCommentSnapshotRecord;
  }
 }
 put32(out+pos,crc32(out,pos));used=pos+4;return used==size;
}
inline bool decodeSnapshot(const uint8_t*in,size_t n,State&out){
 if (!in || n < kLegacySnapshotBytes || n > kMaxEncodedSnapshotBytes || get32(in) != kJournalMagic)
  return false;
 const uint16_t version = get16(in+4);
 const size_t count = get16(in+6);
 if (version < 1 || version > kJournalVersion || count < kLegacyTransactions ||
     (version < 8 && n > kMaxSnapshotBytes) ||
     count > (kMaxSnapshotBytes - 44) / kSnapshotEntryBytes ||
     (version < 4 && count != kLegacyTransactions)) return false;
 const size_t overhead = version == 1 ? 32 : (version == 2 ? 40 : (version < 5 ? 44 : kSnapshotOverheadBytes)) +
     (version >= 7 ? kRadioNodeSnapshotBytes : 0);
 const size_t base = overhead + count * kSnapshotEntryBytes;
 const size_t minMetadata = version < 6 ? 0 : kCommentSnapshotOverhead + (version >= 8 ? 2 : 0) + (version >= 9 ? 4 : 0);
 if (version < 6 ? n != base : n < base + minMetadata) return false;
 if (get32(in+n-4) != crc32(in,n-4)) return false;
 State s{};s.owner=get32(in+8);s.balance=get64(in+12);s.sequence=get64(in+20);
 s.economy = version == 1 ? kLegacyEconomy : get64(in+28);
 s.archived = version >= 3 ? get32(in+36) : 0;
 s.device = version >= 5 ? get64(in+40) : 0;
 if (version >= 7) {
  s.radioNode = get32(in+48);
  if (version == 7 && !s.radioNode) return false;
 }
 s.entries.resize(count);
 size_t pos = overhead - 4;
 for(Entry&e:s.entries){
  e.phase=Phase(in[pos++]);
  if (version < 8 && e.phase == Phase::Probing) return false;
  memcpy(e.id.bytes,in+pos,kIdBytes);pos+=kIdBytes;
  e.sender=get32(in+pos);pos+=4;e.receiver=get32(in+pos);pos+=4;e.amount=get64(in+pos);pos+=8;
 }
 if (version >= 6) {
  s.archivedCommentBytes = get32(in+pos);
  pos += kCommentSnapshotOverhead;
  if (version >= 9) {
   s.historyStart = get32(in+pos);
   if (!s.historyStart || s.historyStart > s.archived) return false;
   pos += 4;
  }
  if (version >= 8) {
   const size_t times = get16(in+pos);
   pos += 2;
   if (times > count || times * kTimeSnapshotRecord > n-4-pos) return false;
   for (size_t t = 0; t < times; ++t) {
    const size_t i = get16(in+pos);
    const uint32_t time = get32(in+pos+2);
    if (i >= count || !time || s.entries[i].completedAt || s.entries[i].phase != Phase::Settled)
     return false;
    s.entries[i].completedAt = time;
    pos += kTimeSnapshotRecord;
   }
  }
  if ((n-4-pos) % kCommentSnapshotRecord) return false;
  for (; pos < n-4; pos += kCommentSnapshotRecord) {
   const size_t i = get16(in+pos);
   if (i >= s.entries.size() || s.entries[i].phase == Phase::Empty || s.entries[i].comment[0] || !in[pos+2])
    return false;
   memcpy(s.entries[i].comment.data(),in+pos+2,kCommentBytes);
  }
 }
 if(!validState(s))return false;
 out=std::move(s);
 return true;
}
class WalletSlots {
public:
 enum class Read:uint8_t{Found,Missing,Error,TooLarge};
 enum class Write:uint8_t{Durable,Indeterminate};
 virtual ~WalletSlots()=default;
 virtual Read read(uint8_t slot,uint8_t*dst,size_t cap,size_t&used)noexcept=0;
 virtual Write replace(uint8_t slot,const uint8_t*data,size_t size)noexcept=0;
 virtual ArchiveRead readArchive(uint32_t, uint32_t, Entry &) const noexcept { return ArchiveRead::Fault; }
 virtual bool canArchive(uint32_t) const noexcept { return false; }
 virtual bool canGrow() const noexcept { return false; }
 virtual ArchiveWrite archive(uint32_t, uint32_t, const Entry &) noexcept { return ArchiveWrite::Full; }
};
class WalletJournal {
public:
 enum class Status:uint8_t{Unopened,Ready,Uninitialized,Corrupt,IoError,TooLarge,Uncertain};
 explicit WalletJournal(WalletSlots&s):slots_(s){}
 Status open()noexcept{
  State a{},b{};bool va=false,vb=false;uint64_t sa=0,sb=0;
  auto ra=readOne(0,a,va,sa),rb=readOne(1,b,vb,sb);
  if(ra==WalletSlots::Read::Error||rb==WalletSlots::Read::Error)return fail(Status::IoError);
  if(ra==WalletSlots::Read::TooLarge||rb==WalletSlots::Read::TooLarge)return fail(Status::TooLarge);
  if((ra==WalletSlots::Read::Found&&!va)||(rb==WalletSlots::Read::Found&&!vb))return fail(Status::Corrupt);
  if(!va&&!vb){if(ra==WalletSlots::Read::Missing&&rb==WalletSlots::Read::Missing)return fail(Status::Uninitialized);return fail(Status::Corrupt);}
  if (va && vb && (sa == sb || a.owner != b.owner ||
                  (a.device && b.device && a.device != b.device))) return fail(Status::Corrupt);
  state_=(!vb||(va&&sa>sb))?std::move(a):std::move(b);
  Entry last{};
  if (state_.archived && slots_.readArchive(state_.owner,state_.archived-1,last)!=ArchiveRead::Found)
   return fail(Status::Corrupt);
  active_=(!vb||(va&&sa>sb))?0:1;status_=Status::Ready;return status_;
 }
 // Explicit first initialization only; never use as a recovery/reset command.
 bool initialize(uint32_t owner,uint64_t initialBalance,uint64_t device=0)noexcept{
  if(status_!=Status::Uninitialized||!owner||initialBalance>kMaxBalance)return false;
  State s{};s.owner=owner;s.balance=initialBalance;s.sequence=1;s.device=device;
  uint8_t bytes[kSnapshotBytes];size_t n=0;if(!encodeSnapshot(s,bytes,sizeof(bytes),n))return false;
  if(slots_.replace(0,bytes,n)!=WalletSlots::Write::Durable)return fail(Status::Uncertain),false;
  state_=s;active_=0;status_=Status::Ready;return true;
 }
 WalletSlots &slots() noexcept { return slots_; }
 const State&state()const noexcept{return state_;}
 Status status()const noexcept{return status_;}
 bool save(const State&candidate)noexcept{
  if(status_!=Status::Ready||candidate.owner!=state_.owner||(state_.device&&candidate.device!=state_.device)||state_.sequence==UINT64_MAX)return false;
  State next=candidate;next.sequence=state_.sequence+1;
  std::vector<uint8_t> bytes(snapshotSize(next));
  size_t n=0;if(!encodeSnapshot(next,bytes.data(),bytes.size(),n))return false;
  uint8_t target=uint8_t(1-active_);
  if(slots_.replace(target,bytes.data(),n)!=WalletSlots::Write::Durable)return fail(Status::Uncertain),false;
  state_=std::move(next);active_=target;return true;
 }
private:
 WalletSlots::Read readOne(uint8_t slot,State&out,bool&valid,uint64_t&seq)noexcept{
  uint8_t bytes[kSnapshotBytes];size_t n=0;auto r=slots_.read(slot,bytes,sizeof(bytes),n);
  if(r==WalletSlots::Read::Found) {
   valid=decodeSnapshot(bytes,n,out);
  } else if (r==WalletSlots::Read::TooLarge && n>sizeof(bytes) && n<=kMaxEncodedSnapshotBytes) {
   std::vector<uint8_t> expanded(n);
   r=slots_.read(slot,expanded.data(),expanded.size(),n);
   if (r == WalletSlots::Read::Found) valid=decodeSnapshot(expanded.data(),n,out);
  }
  if(valid)seq=out.sequence;
  return r;
 }
 Status fail(Status s)noexcept{state_=State{};status_=s;return s;}
 WalletSlots&slots_;State state_{};uint8_t active_=0;Status status_=Status::Unopened;
};
} // namespace HzWallet
