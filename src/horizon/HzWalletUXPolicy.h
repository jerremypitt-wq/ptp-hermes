#pragma once
// W4 pure UX policy. PIN storage/verifier and LVGL callbacks must be wired by
// the application; PIN digits must never be passed to logging/transport.
#include "horizon/HzWalletLedger.h"
namespace HzWallet {
enum class SendGate:uint8_t{Allowed,SetPin,ConfirmPin,Insufficient,StorageUnavailable,InvalidAmount};
inline SendGate sendGate(bool walletEnabled,bool pinConfigured,bool requirePin,bool pinConfirmed,
                          bool ledgerReady,uint64_t amount,uint64_t available){
 if(!walletEnabled||!ledgerReady)return SendGate::StorageUnavailable;
 if(!amount||amount>kMaxBalance)return SendGate::InvalidAmount;
 if(amount>available)return SendGate::Insufficient;
 if(requirePin&&!pinConfigured)return SendGate::SetPin;
 if(requirePin&&!pinConfirmed)return SendGate::ConfirmPin;
 return SendGate::Allowed;
}
struct HistoryRow {uint32_t peer=0;int64_t delta=0;uint64_t txSequence=0;uint8_t state=0;};
inline bool historyNewestFirst(const HistoryRow&a,const HistoryRow&b){return a.txSequence>b.txSequence;}
inline bool validHistoryDelta(int64_t delta){return delta!=0&&delta!=INT64_MIN;}
}
