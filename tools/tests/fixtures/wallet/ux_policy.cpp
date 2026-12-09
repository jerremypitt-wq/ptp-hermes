#include "horizon/HzWalletUXPolicy.h"
#include <assert.h>
using namespace HzWallet;
int main(){assert(sendGate(true,false,true,false,true,10,50)==SendGate::SetPin);
 assert(sendGate(true,true,true,false,true,10,50)==SendGate::ConfirmPin);
 assert(sendGate(true,true,true,true,true,51,50)==SendGate::Insufficient);
 assert(sendGate(true,true,false,false,true,10,50)==SendGate::Allowed);
 assert(sendGate(true,true,false,false,false,10,50)==SendGate::StorageUnavailable);
 HistoryRow a{1,1,7,0},b{1,-1,2,0};assert(historyNewestFirst(a,b));assert(!validHistoryDelta(0));
}
