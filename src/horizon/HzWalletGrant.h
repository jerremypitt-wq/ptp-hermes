#pragma once
// W5 administrative grant boundary. Signature implementation must use a
// reviewed Ed25519 backend and organizer public key; never trust USB/profile
// provenance. GrantStore::commit must atomically persist balance, grant ID,
// issuer, amount and audit sequence.
#include "horizon/HzWalletLedger.h"
#include <stdint.h>
#include <string.h>
namespace HzWallet {
struct GrantId{uint8_t bytes[16]{};};
struct Grant{GrantId id{};uint32_t recipient=0;uint64_t amount=0;uint32_t issuer=0;uint64_t issuedAt=0;uint8_t signature[64]{};uint64_t economy=kLegacyEconomy;};
enum class GrantResult:uint8_t{Applied,Duplicate,Invalid,WrongRecipient,Unauthorized,Overflow,StorageFailure};
class GrantVerifier{public:virtual ~GrantVerifier()=default;virtual bool verify(const Grant&g)const noexcept=0;};
class GrantStore{public:virtual ~GrantStore()=default;virtual bool contains(const GrantId&id)const noexcept=0;virtual bool applyAndAudit(const Grant&g)noexcept=0;virtual uint64_t balance()const noexcept=0;};
// Canonical little-endian signing message: domain separator + fixed fields.
// Excludes signature bytes; all signers/verifiers must use these exact bytes.
static constexpr size_t kGrantSigningBytes=8+16+4+8+4+8+8;
inline size_t encodeGrantSigningBytes(const Grant&g,uint8_t*out,size_t cap){
 if(!out||cap<kGrantSigningBytes)return 0;
 const uint8_t domain[8]={'H','Z','W','G','R','A','N','T'};
 memcpy(out,domain,8);memcpy(out+8,g.id.bytes,16);
 for(int i=0;i<4;i++)out[24+i]=uint8_t(g.recipient>>(8*i));
 for(int i=0;i<8;i++)out[28+i]=uint8_t(g.amount>>(8*i));
 for(int i=0;i<4;i++)out[36+i]=uint8_t(g.issuer>>(8*i));
 for(int i=0;i<8;i++)out[40+i]=uint8_t(g.issuedAt>>(8*i));
 for(int i=0;i<8;i++)out[48+i]=uint8_t(g.economy>>(8*i));
 return kGrantSigningBytes;
}
inline bool validGrant(const Grant&g){uint8_t any=0;for(uint8_t b:g.id.bytes)any|=b;return any&&g.recipient&&g.issuer&&g.amount&&g.amount<=kMaxBalance&&g.issuedAt&&g.economy;}
inline GrantResult applyGrant(const Grant&g,uint32_t localNode,const GrantVerifier&verifier,GrantStore&store)noexcept{
 if(!validGrant(g))return GrantResult::Invalid;
 if(g.recipient!=localNode)return GrantResult::WrongRecipient;
 if(!verifier.verify(g))return GrantResult::Unauthorized;
 if(store.contains(g.id))return GrantResult::Duplicate;
 if(g.amount>kMaxBalance-store.balance())return GrantResult::Overflow;
 return store.applyAndAudit(g)?GrantResult::Applied:GrantResult::StorageFailure;
}
}
