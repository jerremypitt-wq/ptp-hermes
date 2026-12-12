#include "horizon/HzWalletUXPolicy.h"
#include <assert.h>

using namespace HzWallet;

int main()
{
    PinGate gate;
    assert(gate.verify("0000", "", "", 1) == PinDecision::Required);
    assert(gate.verify("0042", "0042", "12345678", 2) == PinDecision::Accepted);
    assert(gate.verify("12345678", "0042", "12345678", 3) == PinDecision::Accepted);
    assert(gate.verify("42", "0042", "", 4) == PinDecision::Invalid);

    PinGate lock;
    const uint32_t start = UINT32_MAX - 100;
    for (unsigned attempt = 0; attempt < 5; ++attempt)
        assert(lock.verify("1111", "0042", "9876", start) == PinDecision::Invalid);
    assert(lock.verify("0042", "0042", "9876", start + 29999) == PinDecision::Locked);
    assert(lock.verify("9876", "0042", "9876", start + 30000) == PinDecision::Accepted);
    assert(lock.verify("0042", "0042", "9876", start + 30001) == PinDecision::Accepted);
}
